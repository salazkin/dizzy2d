#define GLAD_GL_IMPLEMENTATION
#include "glad/gl.h"

#include "internal.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

// A frame is made in three steps:
//   collect   walk the tree and list what to draw, in order
//   write     transform everything on the list into vertices, on all cores
//   submit    send the list to the gpu, batching neighbours that share a texture

enum { DRAW, SCISSOR, STENCIL_PUSH, STENCIL_POP };

typedef struct {
    int type;
    dz_node *node;
    const dz_geometry *geometry;    // what to write into the vertex buffer, if anything
    dz_rect clip;
    int vertex_start, index_start;
} command;

typedef struct {
    float x, y, u, v;
    uint8_t tint[4];
    float alpha;
} vertex;

static struct {
    dz_node *stage;
    dz_texture *white;
    float background[3];
    GLuint program;
    GLint ratio;
    GLint offset;
    GLuint vao, vbo, ebo;

    command *commands;
    vertex *vertices;
    uint32_t *indices;
    int command_count, command_capacity;
    int vertex_count, vertex_capacity;
    int index_count, index_capacity;

    // active render target transform for scissor computation
    float rt_x, rt_y, rt_w, rt_h;
    int rt_pw, rt_ph;
    bool rt_flip_y;
} r;

static const char *vertex_shader =
    "#version 330 core\n"
    "uniform vec2 uRatio;"
    "uniform vec2 uOffset;"
    "layout(location = 0) in vec2 aPos;"
    "layout(location = 1) in vec2 aTex;"
    "layout(location = 2) in vec4 aTint;"
    "layout(location = 3) in float aAlpha;"
    "out vec2 vTex;"
    "out vec4 vTint;"
    "out float vAlpha;"
    "void main() {"
    "    gl_Position = vec4(aPos * uRatio + uOffset, 0.0, 1.0);"
    "    vTex = aTex;"
    "    vTint = aTint;"
    "    vAlpha = aAlpha;"
    "}";

// colors are premultiplied by alpha, in textures and on the way out
static const char *fragment_shader =
    "#version 330 core\n"
    "uniform sampler2D uImage;"
    "in vec2 vTex;"
    "in vec4 vTint;"
    "in float vAlpha;"
    "out vec4 color;"
    "void main() {"
    "    vec4 texel = texture(uImage, vTex);"
    "    color = vec4(mix(texel.rgb, vTint.rgb * texel.a, vTint.a), texel.a) * vAlpha;"
    "}";

static const GLenum blend_modes[][2] = {
    [DZ_BLEND_NORMAL] = {GL_ONE, GL_ONE_MINUS_SRC_ALPHA},
    [DZ_BLEND_ADD] = {GL_ONE, GL_ONE},
    [DZ_BLEND_MULTIPLY] = {GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA},
};

static GLuint compile(GLenum type, const char *source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);

    char log[512] = "";
    glGetShaderInfoLog(shader, sizeof(log), NULL, log);
    if (log[0]) fprintf(stderr, "dizzy2d: %s\n", log);
    return shader;
}

void renderer_init(void) {
    r.program = glCreateProgram();
    glAttachShader(r.program, compile(GL_VERTEX_SHADER, vertex_shader));
    glAttachShader(r.program, compile(GL_FRAGMENT_SHADER, fragment_shader));
    glLinkProgram(r.program);
    glUseProgram(r.program);
    r.ratio = glGetUniformLocation(r.program, "uRatio");
    r.offset = glGetUniformLocation(r.program, "uOffset");

    GLuint buffers[2];
    glGenVertexArrays(1, &r.vao);
    glGenBuffers(2, buffers);
    r.vbo = buffers[0];
    r.ebo = buffers[1];
    glBindVertexArray(r.vao);
    glBindBuffer(GL_ARRAY_BUFFER, r.vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r.ebo);

    for (int i = 0; i < 4; i++) glEnableVertexAttribArray(i);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)offsetof(vertex, x));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)offsetof(vertex, u));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(vertex), (void *)offsetof(vertex, tint));
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(vertex), (void *)offsetof(vertex, alpha));

    glEnable(GL_BLEND);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_STENCIL_TEST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    r.white = dz_texture_create((uint8_t[]){255, 255, 255, 255}, 1, 1);
    r.stage = dz_container_create();
}

void renderer_shutdown(void) {
    dz_node_destroy(r.stage);
    dz_texture_destroy(r.white);
    free(r.commands);
    free(r.vertices);
    free(r.indices);
    memset(&r, 0, sizeof(r));
}

dz_node *dz_stage(void) {
    return r.stage;
}

dz_texture *renderer_white(void) {
    return r.white;
}

void dz_set_background(uint32_t color) {
    r.background[0] = (color >> 16 & 0xff) / 255.0f;
    r.background[1] = (color >> 8 & 0xff) / 255.0f;
    r.background[2] = (color & 0xff) / 255.0f;
}

static int push(int type, dz_node *node, const dz_geometry *geometry, dz_rect clip) {
    r.commands = grow(r.commands, &r.command_capacity, r.command_count + 1, sizeof(command));
    r.commands[r.command_count] = (command){type, node, geometry, clip, r.vertex_count, r.index_count};
    if (geometry) {
        r.vertex_count += geometry->vertex_count;
        r.index_count += geometry->index_count;
    }
    return r.command_count++;
}

// Masks of both kinds nest in any order. A rect mask that is upright on screen clips with the
// scissor, which costs nothing. Turned or skewed it is drawn into the stencil, like a mesh mask.
// clip is the scissor rect the node is drawn with: the upright rect masks above it, intersected.
// stenciled tells that a stencil mask is above it too.
static void collect(dz_node *node, dz_rect clip, bool stenciled, bool record_interaction) {
    if (!node->visible) return;

    if (node->kind != DZ_CONTAINER) {
        if (node->kind == DZ_LABEL) label_update(node);
        if (node->geometry.index_count) push(DRAW, node, &node->geometry, clip);
        return;
    }

    node_update_world(node);

    bool upright = node->world.b == 0 && node->world.c == 0;
    bool by_scissor = node->mask == MASK_RECT && upright;
    bool by_stencil = node->mask && !by_scissor;

    dz_rect inside = clip;
    int mask = 0;
    if (by_scissor) {
        inside = rect_intersect(clip, matrix_bounds(&node->world, node->mask_rect));
        push(SCISSOR, node, NULL, inside);
    }
    if (by_stencil) {
        mask = push(STENCIL_PUSH, node, &node->mask_mesh, clip);
        stenciled = true;
    }
    if (record_interaction && node->hit) interaction_add(node, inside, stenciled);    // a container's own mask cuts its hit area too

    for (int i = 0; i < node->child_count; i++) collect(node->children[i], inside, stenciled, record_interaction);

    if (by_scissor) push(SCISSOR, node, NULL, clip);
    if (by_stencil) {
        int unmask = push(STENCIL_POP, node, NULL, clip);   // draws the same triangles again to erase them
        r.commands[unmask].index_start = r.commands[mask].index_start;
    }
}

static void write_vertices(int from, int to, void *context) {
    for (int i = from; i < to; i++) {
        const command *cmd = &r.commands[i];
        const dz_geometry *geometry = cmd->geometry;
        if (!geometry) continue;

        // containers got their world transform while collecting; sprites, meshes and labels get it here
        dz_node *node = cmd->node;
        if (cmd->type == DRAW) node_update_world(node);
        if (node->kind == DZ_LABEL) {
            node->world.tx = roundf(node->world.tx * dz_scale()) / dz_scale();      // keeps glyphs on whole pixels
            node->world.ty = roundf(node->world.ty * dz_scale()) / dz_scale();
        }

        const dz_matrix *m = &node->world;
        vertex *out = &r.vertices[cmd->vertex_start];
        uint32_t *index = &r.indices[cmd->index_start];

        for (int j = 0; j < geometry->vertex_count; j++, out++) {
            float x = geometry->xy[j * 2], y = geometry->xy[j * 2 + 1];
            out->x = x * m->a + y * m->c + m->tx;
            out->y = x * m->b + y * m->d + m->ty;
            out->u = geometry->uv[j * 2];
            out->v = geometry->uv[j * 2 + 1];
            memcpy(out->tint, node->tint, sizeof(out->tint));
            out->alpha = node->world_alpha;
        }
        for (int j = 0; j < geometry->index_count; j++) index[j] = cmd->vertex_start + geometry->indices[j];
    }
}

static void draw(int start, int end) {
    if (end > start) glDrawElements(GL_TRIANGLES, end - start, GL_UNSIGNED_INT, (void *)(start * sizeof(uint32_t)));
}

static void scissor(dz_rect clip) {
    float sx = (float)r.rt_pw / r.rt_w;
    float sy = (float)r.rt_ph / r.rt_h;
    int left = (int)roundf((clip.x - r.rt_x) * sx);
    int right = (int)roundf((clip.x + clip.w - r.rt_x) * sx);
    int bottom, top;
    if (r.rt_flip_y) {
        bottom = (int)roundf((r.rt_y + r.rt_h - clip.y - clip.h) * sy);
        top = (int)roundf((r.rt_y + r.rt_h - clip.y) * sy);
    } else {
        bottom = (int)roundf((clip.y - r.rt_y) * sy);
        top = (int)roundf((clip.y + clip.h - r.rt_y) * sy);
    }
    if (left < 0) left = 0;
    if (bottom < 0) bottom = 0;
    if (right > r.rt_pw) right = r.rt_pw;
    if (top > r.rt_ph) top = r.rt_ph;
    int w = right - left, h = top - bottom;
    glScissor(left, bottom, w > 0 ? w : 0, h > 0 ? h : 0);
}

// Stencil masks nest. Each one raises the stencil by one inside its shape, and only inside the
// masks above it; content passes where the stencil equals the number of masks around it.
static void stencil(const command *cmd, int level, GLenum operation) {
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glStencilFunc(GL_EQUAL, level, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, operation);
    draw(cmd->index_start, cmd->index_start + cmd->node->mask_mesh.index_count);

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilFunc(GL_EQUAL, operation == GL_INCR ? level + 1 : level - 1, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
}

static void submit(void) {
    const dz_texture *texture = NULL;
    int blend = -1;
    int level = 0;              // how many stencil masks deep
    int start = 0, end = 0;     // the batch: a run of indices drawn in one call

    for (int i = 0; i < r.command_count; i++) {
        const command *cmd = &r.commands[i];
        const dz_node *node = cmd->node;
        bool batches = cmd->type == DRAW && node->texture == texture && node->blend == blend && cmd->index_start == end;

        if (!batches) {
            draw(start, end);
            start = end = cmd->index_start;
        }
        switch (cmd->type) {
        case DRAW:
            if (!batches) {
                texture = node->texture;
                blend = node->blend;
                glBindTexture(GL_TEXTURE_2D, texture->id);
                glBlendFunc(blend_modes[blend][0], blend_modes[blend][1]);
            }
            end += node->geometry.index_count;
            break;
        case SCISSOR:
            scissor(cmd->clip);
            break;
        case STENCIL_PUSH:
            stencil(cmd, level++, GL_INCR);
            break;
        case STENCIL_POP:
            stencil(cmd, level--, GL_DECR);
            break;
        }
    }
    draw(start, end);
}

void renderer_draw(void) {
    dz_rect screen = {0, 0, dz_width(), dz_height()};

    // a label can outgrow the glyph atlas while it is collected; then every label needs another go
    int generation;
    do {
        generation = font_generation();
        r.command_count = r.vertex_count = r.index_count = 0;
        interaction_clear();
        collect(r.stage, screen, false, true);
    } while (generation != font_generation());

    r.vertices = grow(r.vertices, &r.vertex_capacity, r.vertex_count, sizeof(vertex));
    r.indices = grow(r.indices, &r.index_capacity, r.index_count, sizeof(uint32_t));
    parallel(r.command_count, write_vertices, NULL);

    r.rt_x = 0; r.rt_y = 0; r.rt_w = screen.w; r.rt_h = screen.h;
    r.rt_pw = (int)roundf(screen.w * dz_scale());
    r.rt_ph = (int)roundf(screen.h * dz_scale());
    r.rt_flip_y = true;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, r.rt_pw, r.rt_ph);
    scissor(screen);
    glStencilFunc(GL_EQUAL, 0, 0xff);
    glClearColor(r.background[0], r.background[1], r.background[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    glUseProgram(r.program);
    glBindVertexArray(r.vao);
    glBindBuffer(GL_ARRAY_BUFFER, r.vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r.ebo);
    glUniform2f(r.ratio, 2 / screen.w, -2 / screen.h);
    glUniform2f(r.offset, -1.0f, 1.0f);
    glBufferData(GL_ARRAY_BUFFER, r.vertex_count * sizeof(vertex), r.vertices, GL_STREAM_DRAW);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, r.index_count * sizeof(uint32_t), r.indices, GL_STREAM_DRAW);
    submit();
}

bool dz_render_to_rgba(dz_node *root, float x, float y, float w, float h, int pixel_w, int pixel_h, uint8_t *out_rgba) {
    if (!root || w <= 0 || h <= 0 || pixel_w <= 0 || pixel_h <= 0 || !out_rgba) return false;

    GLuint msaa_fbo = 0, msaa_color = 0, msaa_ds = 0;
    GLuint res_fbo = 0, res_color = 0;

    glGenFramebuffers(1, &msaa_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, msaa_fbo);

    glGenRenderbuffers(1, &msaa_color);
    glBindRenderbuffer(GL_RENDERBUFFER, msaa_color);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, pixel_w, pixel_h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, msaa_color);

    glGenRenderbuffers(1, &msaa_ds);
    glBindRenderbuffer(GL_RENDERBUFFER, msaa_ds);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH24_STENCIL8, pixel_w, pixel_h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, msaa_ds);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteRenderbuffers(1, &msaa_color);
        glDeleteRenderbuffers(1, &msaa_ds);
        glDeleteFramebuffers(1, &msaa_fbo);
        return false;
    }

    glGenFramebuffers(1, &res_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, res_fbo);
    glGenRenderbuffers(1, &res_color);
    glBindRenderbuffer(GL_RENDERBUFFER, res_color);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, pixel_w, pixel_h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, res_color);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteRenderbuffers(1, &msaa_color);
        glDeleteRenderbuffers(1, &msaa_ds);
        glDeleteFramebuffers(1, &msaa_fbo);
        glDeleteRenderbuffers(1, &res_color);
        glDeleteFramebuffers(1, &res_fbo);
        return false;
    }

    // Collect & write vertices for root
    dz_rect region = {x, y, w, h};
    int generation;
    do {
        generation = font_generation();
        r.command_count = r.vertex_count = r.index_count = 0;
        collect(root, region, false, false);
    } while (generation != font_generation());

    r.vertices = grow(r.vertices, &r.vertex_capacity, r.vertex_count, sizeof(vertex));
    r.indices = grow(r.indices, &r.index_capacity, r.index_count, sizeof(uint32_t));
    parallel(r.command_count, write_vertices, NULL);

    r.rt_x = x; r.rt_y = y; r.rt_w = w; r.rt_h = h;
    r.rt_pw = pixel_w; r.rt_ph = pixel_h;
    r.rt_flip_y = false;

    glBindFramebuffer(GL_FRAMEBUFFER, msaa_fbo);
    glViewport(0, 0, pixel_w, pixel_h);
    glScissor(0, 0, pixel_w, pixel_h);
    glStencilFunc(GL_EQUAL, 0, 0xff);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    glUseProgram(r.program);
    glBindVertexArray(r.vao);
    glBindBuffer(GL_ARRAY_BUFFER, r.vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, r.ebo);
    // Map [x, x+w] -> [-1, 1] and [y, y+h] -> [-1, 1] so glReadPixels reads top-down!
    glUniform2f(r.ratio, 2.0f / w, 2.0f / h);
    glUniform2f(r.offset, -1.0f - 2.0f * x / w, -1.0f - 2.0f * y / h);
    glBufferData(GL_ARRAY_BUFFER, r.vertex_count * sizeof(vertex), r.vertices, GL_STREAM_DRAW);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, r.index_count * sizeof(uint32_t), r.indices, GL_STREAM_DRAW);
    submit();

    glBindFramebuffer(GL_READ_FRAMEBUFFER, msaa_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, res_fbo);
    glBlitFramebuffer(0, 0, pixel_w, pixel_h, 0, 0, pixel_w, pixel_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    glBindFramebuffer(GL_FRAMEBUFFER, res_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, pixel_w, pixel_h, GL_RGBA, GL_UNSIGNED_BYTE, out_rgba);

    // Un-premultiply RGB so output is standard straight RGBA8
    int total = pixel_w * pixel_h * 4;
    for (int i = 0; i < total; i += 4) {
        uint8_t a = out_rgba[i + 3];
        if (a > 0 && a < 255) {
            int rr = (out_rgba[i] * 255 + a / 2) / a;
            int gg = (out_rgba[i + 1] * 255 + a / 2) / a;
            int bb = (out_rgba[i + 2] * 255 + a / 2) / a;
            out_rgba[i] = (uint8_t)(rr > 255 ? 255 : rr);
            out_rgba[i + 1] = (uint8_t)(gg > 255 ? 255 : gg);
            out_rgba[i + 2] = (uint8_t)(bb > 255 ? 255 : bb);
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteRenderbuffers(1, &msaa_color);
    glDeleteRenderbuffers(1, &msaa_ds);
    glDeleteFramebuffers(1, &msaa_fbo);
    glDeleteRenderbuffers(1, &res_color);
    glDeleteFramebuffers(1, &res_fbo);
    return true;
}
