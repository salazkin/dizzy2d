#ifndef DIZZY2D_INTERNAL_H
#define DIZZY2D_INTERNAL_H

#include "dizzy2d.h"
#include <stdlib.h>

enum { DZ_CONTAINER, DZ_SPRITE, DZ_MESH, DZ_LABEL };
enum { MASK_NONE, MASK_RECT, MASK_MESH };
enum { HIT_NONE, HIT_RECT, HIT_CIRCLE };

typedef struct { float a, b, c, d, tx, ty; } dz_matrix;
typedef struct { float x, y, w, h; } dz_rect;

// triangles in the node's own space
typedef struct {
    float *xy, *uv;
    uint32_t *indices;
    int vertex_count, index_count;
} dz_geometry;

struct dz_texture {
    unsigned id;
    int width, height;
};

typedef struct {
    int generation;     // atlas generation it was drawn into
    int x, y, w, h;     // place in the atlas, pixels
    int left, top;      // from the pen to the corner of the bitmap
    float advance;
} dz_glyph;

// What the renderer reads every frame comes first, so it sits together in memory.
struct dz_node {
    int kind;
    bool visible;
    dz_node *parent;
    float alpha, world_alpha;
    dz_matrix local, world;     // world is refreshed by the renderer every frame

    // sprite, mesh and label all draw as a textured mesh
    dz_texture *texture;
    dz_geometry geometry;
    uint8_t tint[4];            // r, g, b, amount
    int blend;

    float scale_x, scale_y, skew_x, skew_y;     // local is made of these and the position

    // container
    dz_node **children;
    int child_count, child_capacity;
    int mask;
    dz_geometry mask_mesh;      // every mask is triangles, a rect mask is two
    dz_rect mask_rect;          // the box around them: all there is to a rect mask
    int hit;
    dz_rect hit_area;           // a circle keeps its radius in w

    // sprite
    dz_rect frame;
    float anchor_x, anchor_y;   // label too

    // label
    dz_font *font;
    char *text;
    int align;
    float wrap, width, height;
    int generation;             // atlas generation the geometry was built for, 0: rebuild
};

// makes room for count items
static inline void *grow(void *items, int *capacity, int count, size_t size) {
    if (count <= *capacity) return items;
    *capacity = count > *capacity * 2 ? count : *capacity * 2;
    return realloc(items, *capacity * size);
}

// transform.c
dz_matrix matrix_multiply(const dz_matrix *m, const dz_matrix *parent);
bool      matrix_to_local(const dz_matrix *m, float x, float y, float *local_x, float *local_y);
dz_rect   matrix_bounds(const dz_matrix *m, dz_rect rect);
dz_rect   rect_intersect(dz_rect a, dz_rect b);

// node.c
dz_node *node_create(int kind);
void     node_update_world(dz_node *node);

// mesh.c
void geometry_resize(dz_geometry *geometry, int vertex_count, int index_count);
void geometry_set(dz_geometry *geometry, const float *xy, const float *uv, int vertex_count, const uint16_t *indices, int index_count);
void geometry_set_u32(dz_geometry *geometry, const float *xy, const float *uv, int vertex_count, const uint32_t *indices, int index_count);
void geometry_free(dz_geometry *geometry);
dz_rect geometry_bounds(const dz_geometry *geometry);

// texture.c
void texture_upload(dz_texture *texture, int width, int height, int channels, const uint8_t *pixels);

// font.c
const dz_glyph *font_glyph(dz_font *font, uint32_t character);
float       font_kerning(dz_font *font, const dz_glyph *left, const dz_glyph *right);
void        font_metrics(dz_font *font, float *ascent, float *line_height);
dz_texture *font_atlas(void);
int         font_generation(void);
void        font_reset(void);
void        font_shutdown(void);

// label.c
void label_update(dz_node *label);

// renderer.c
void        renderer_init(void);
void        renderer_draw(void);
void        renderer_shutdown(void);
dz_texture *renderer_white(void);

// interaction.c
void interaction_clear(void);
void interaction_add(dz_node *container, dz_rect clip, bool masked);
void interaction_forget(dz_node *node);
void interaction_refresh(void);
void interaction_move(float x, float y, int mods);
void interaction_leave(void);
void interaction_button(int button, bool down, int mods);
void interaction_emit(dz_event event);

// parallel.c
void parallel_start(void);
void parallel_stop(void);
void parallel(int count, void (*job)(int from, int to, void *context), void *context);

#endif
