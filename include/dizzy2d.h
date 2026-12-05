// dizzy2d: a tiny 2D scene graph renderer on OpenGL 3.3.
//
//   stage
//   └─ container     the only node with children; can mask them and take pointer input
//      ├─ sprite     textured quad
//      ├─ mesh       textured triangles
//      └─ label      text
//
// Positions are in points, origin top left, y down. Angles are in degrees.
// Colors are 0xRRGGBB. Strings are UTF-8.
// Call everything from the thread that called dz_init.

#ifndef DIZZY2D_H
#define DIZZY2D_H

#include <stdbool.h>
#include <stdint.h>

#define DZ_VERSION_MAJOR 1
#define DZ_VERSION_MINOR 0
#define DZ_VERSION_PATCH 0
#define DZ_VERSION "1.0.0-alpha"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct dz_node dz_node;
typedef struct dz_texture dz_texture;
typedef struct dz_font dz_font;

enum { DZ_BLEND_NORMAL, DZ_BLEND_ADD, DZ_BLEND_MULTIPLY };
enum { DZ_ALIGN_LEFT, DZ_ALIGN_CENTER, DZ_ALIGN_RIGHT };

enum {
    DZ_CURSOR_ARROW,
    DZ_CURSOR_CROSSHAIR,
    DZ_CURSOR_HAND,
    DZ_CURSOR_IBEAM,
    DZ_CURSOR_HRESIZE,
    DZ_CURSOR_VRESIZE,
    DZ_CURSOR_NWSE,
    DZ_CURSOR_NESW,
    DZ_CURSOR_MOVE,
};

enum {
    DZ_POINTER_ENTER,
    DZ_POINTER_LEAVE,
    DZ_POINTER_MOVE,
    DZ_POINTER_DOWN,
    DZ_POINTER_UP,
    DZ_CLICK,       // pressed and released on the same target
    DZ_SCROLL,
    DZ_KEY_DOWN,
    DZ_KEY_UP,
    DZ_TEXT,        // a typed character
    DZ_RESIZE,
    DZ_DROP_FILE,   // file(s) dropped onto the window; fetch via dz_poll_dropped_file
};

typedef struct dz_event {
    int type;
    dz_node *target;    // topmost interactive container under the pointer, NULL when there is none
    float x, y;         // pointer on the stage
    float dx, dy;       // scroll amount
    int code;           // mouse button, key (GLFW key code) or typed unicode character
    int mods;           // shift 1, ctrl 2, alt 4, super 8
} dz_event;

// window

typedef struct dz_window_state {
    int x, y;           // normal (restored) window position in OS screen coordinates
    int width, height;  // normal (restored) window client size in OS screen coordinates
    bool has_pos;       // false when position is unavailable (e.g. Wayland)
    bool maximized;
} dz_window_state;

bool  dz_init(int width, int height, const char *title);
void  dz_run(void (*frame)(float dt, void *user), void *user);      // returns when the window is closed
void  dz_quit(void);
void  dz_shutdown(void);

bool  dz_window_get_state(dz_window_state *out);
void  dz_window_restore_state(const dz_window_state *state);

float dz_width(void);
float dz_height(void);
float dz_scale(void);                                               // pixels per point
void  dz_set_background(uint32_t color);
void  dz_set_title(const char *title);
void  dz_set_cursor(int cursor);
// A cursor from a straight RGBA image, `hot_x`/`hot_y` its click point. Returns its id for
// dz_set_cursor, or -1. Up to 16 of them; they last until dz_shutdown.
int   dz_cursor_create(const unsigned char *rgba, int width, int height, int hot_x, int hot_y);
bool  dz_poll_dropped_file(char *buf, int buf_size);
const char *dz_clipboard_text(void);    // UTF-8, NULL when empty; valid until the next clipboard call
void  dz_set_clipboard_text(const char *text);

// offscreen rendering (writes straight RGBA8 pixels, top-down, transparent background)
bool  dz_render_to_rgba(dz_node *root, float x, float y, float w, float h, int pixel_w, int pixel_h, uint8_t *out_rgba);

// interaction

bool     dz_poll_event(dz_event *event);
dz_node *dz_hit_test(float x, float y);

// resources: destroy the nodes that use one before destroying it

dz_texture *dz_texture_load(const char *path);
dz_texture *dz_texture_load_memory(const uint8_t *bytes, int len);
dz_texture *dz_texture_create(const uint8_t *rgba, int width, int height);
void        dz_texture_update_premul(dz_texture *texture, const uint8_t *rgba_premul, int width, int height);
void        dz_texture_update_premul_region(dz_texture *texture, const uint8_t *rgba_premul, int width, int height,
                                            int x, int y, int w, int h);
void        dz_texture_destroy(dz_texture *texture);
int         dz_texture_width(const dz_texture *texture);
int         dz_texture_height(const dz_texture *texture);

// Decodes PNG/JPG bytes in memory to straight RGBA8; free result with dz_free().
uint8_t    *dz_image_decode_memory(const uint8_t *bytes, int len, int *out_w, int *out_h);

typedef struct dz_outline_cmd {
    int type;           // 0: move, 1: line, 2: quad, 3: cubic
    float x, y;
    float cx, cy;
    float cx1, cy1;
} dz_outline_cmd;

dz_font *dz_font_load(const char *path, float size);                // NULL path: the system interface font
dz_font *dz_font_load_face(const char *path, int face_index, float size);
void     dz_font_destroy(dz_font *font);
dz_outline_cmd *dz_font_text_outline(dz_font *font, const char *text, int *out_count);
// Like dz_font_text_outline with extra char spacing (letter_spacing), line height multiplier
// (<= 0 uses font natural line height), and horizontal alignment (DZ_ALIGN_LEFT/CENTER/RIGHT).
dz_outline_cmd *dz_font_text_outline_ex(dz_font *font, const char *text, float letter_spacing,
                                        float line_height_mult, int align, int *out_count);
// Where a caret goes, in the same space as dz_font_text_outline: the pen x before each
// character and after the last one (one per character + 1); '\n' starts a line at x = 0.
// Writes at most `max` values and returns how many there are in all.
int      dz_font_caret_positions(dz_font *font, const char *text, float *out_x, int max);
int      dz_font_caret_positions_ex(dz_font *font, const char *text, float letter_spacing,
                                    int align, float *out_x, int max);
// Ascent above the baseline, descent below it (negative), and baseline-to-baseline distance.
void     dz_font_line_metrics(dz_font *font, float *ascent, float *descent, float *line_height);
void     dz_free(void *ptr);

// node: what containers, sprites, meshes and labels have in common

dz_node *dz_stage(void);
void  dz_node_destroy(dz_node *node);                               // children go with it
void  dz_node_remove(dz_node *node);                                // takes it off its parent
void  dz_node_set_position(dz_node *node, float x, float y);
void  dz_node_set_scale(dz_node *node, float x, float y);
void  dz_node_set_skew(dz_node *node, float x, float y);
void  dz_node_set_rotation(dz_node *node, float degrees);
void  dz_node_set_alpha(dz_node *node, float alpha);
void  dz_node_set_visible(dz_node *node, bool visible);
void  dz_node_set_tint(dz_node *node, uint32_t color, float amount);
void  dz_node_set_blend(dz_node *node, int blend);
float dz_node_x(const dz_node *node);
float dz_node_y(const dz_node *node);

// container: masks of both kinds nest in any order. A mask hides what is outside it from the
// pointer too: the hit areas inside it, and the container's own.

dz_node *dz_container_create(void);
void  dz_container_add(dz_node *container, dz_node *child);         // on top of the other children
void  dz_container_insert(dz_node *container, dz_node *child, int index);
void  dz_container_set_mask_rect(dz_node *container, float x, float y, float width, float height);
void  dz_container_set_mask_mesh(dz_node *container, const float *xy, int vertex_count, const uint16_t *indices, int index_count);
void  dz_container_clear_mask(dz_node *container);
void  dz_container_set_hit_rect(dz_node *container, float x, float y, float width, float height);
void  dz_container_set_hit_circle(dz_node *container, float x, float y, float radius);
void  dz_container_clear_hit(dz_node *container);

// sprite: no texture makes a solid quad, color it with tint and size it with set_size

dz_node *dz_sprite_create(dz_texture *texture);
void  dz_sprite_set_texture(dz_node *sprite, dz_texture *texture);
void  dz_sprite_set_frame(dz_node *sprite, float x, float y, float width, float height);
void  dz_sprite_set_anchor(dz_node *sprite, float x, float y);
void  dz_sprite_set_size(dz_node *sprite, float width, float height);

// mesh: xy and uv hold two floats per vertex, uv runs 0..1.
// NULL indices: the vertices are the outline of a convex polygon.

dz_node *dz_mesh_create(dz_texture *texture);
void  dz_mesh_set_texture(dz_node *mesh, dz_texture *texture);
void  dz_mesh_set_geometry(dz_node *mesh, const float *xy, const float *uv, int vertex_count, const uint16_t *indices, int index_count);
void  dz_mesh_set_geometry_u32(dz_node *mesh, const float *xy, const float *uv, int vertex_count, const uint32_t *indices, int index_count);

// label

dz_node *dz_label_create(dz_font *font, const char *text);
void  dz_label_set_text(dz_node *label, const char *text);
void  dz_label_set_font(dz_node *label, dz_font *font);
void  dz_label_set_color(dz_node *label, uint32_t color);
void  dz_label_set_align(dz_node *label, int align);
void  dz_label_set_wrap(dz_node *label, float width);               // 0: lines break only at '\n'
void  dz_label_set_anchor(dz_node *label, float x, float y);
float dz_label_width(dz_node *label);
float dz_label_height(dz_node *label);

#ifdef __cplusplus
}
#endif

#endif
