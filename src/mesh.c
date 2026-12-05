#include "internal.h"
#include <math.h>
#include <string.h>

void geometry_resize(dz_geometry *geometry, int vertex_count, int index_count) {
    geometry->xy = realloc(geometry->xy, vertex_count * 2 * sizeof(float));
    geometry->uv = realloc(geometry->uv, vertex_count * 2 * sizeof(float));
    geometry->indices = realloc(geometry->indices, index_count * sizeof(uint32_t));
    geometry->vertex_count = vertex_count;
    geometry->index_count = index_count;
}

void geometry_set(dz_geometry *geometry, const float *xy, const float *uv, int vertex_count, const uint16_t *indices, int index_count) {
    if (!indices) index_count = vertex_count > 2 ? (vertex_count - 2) * 3 : 0;
    geometry_resize(geometry, vertex_count, index_count);

    if (vertex_count > 0) {
        memcpy(geometry->xy, xy, vertex_count * 2 * sizeof(float));
        if (uv) memcpy(geometry->uv, uv, vertex_count * 2 * sizeof(float));
        else memset(geometry->uv, 0, vertex_count * 2 * sizeof(float));
    }

    // no indices: a fan of triangles around the first vertex fills a convex outline
    for (int i = 0; i < index_count; i++)
        geometry->indices[i] = indices ? (uint32_t)indices[i] : (uint32_t)(i % 3 ? i / 3 + i % 3 : 0);
}

void geometry_set_u32(dz_geometry *geometry, const float *xy, const float *uv, int vertex_count, const uint32_t *indices, int index_count) {
    if (!indices) index_count = vertex_count > 2 ? (vertex_count - 2) * 3 : 0;
    geometry_resize(geometry, vertex_count, index_count);

    if (vertex_count > 0) {
        memcpy(geometry->xy, xy, vertex_count * 2 * sizeof(float));
        if (uv) memcpy(geometry->uv, uv, vertex_count * 2 * sizeof(float));
        else memset(geometry->uv, 0, vertex_count * 2 * sizeof(float));
    }

    if (indices && index_count > 0) {
        memcpy(geometry->indices, indices, index_count * sizeof(uint32_t));
    } else {
        for (int i = 0; i < index_count; i++)
            geometry->indices[i] = (uint32_t)(i % 3 ? i / 3 + i % 3 : 0);
    }
}

void geometry_free(dz_geometry *geometry) {
    free(geometry->xy);
    free(geometry->uv);
    free(geometry->indices);
}

// the box around all the vertices
dz_rect geometry_bounds(const dz_geometry *geometry) {
    if (!geometry->vertex_count) return (dz_rect){0};
    float left = geometry->xy[0], top = geometry->xy[1], right = left, bottom = top;

    for (int i = 1; i < geometry->vertex_count; i++) {
        float x = geometry->xy[i * 2], y = geometry->xy[i * 2 + 1];
        left = fminf(left, x);
        top = fminf(top, y);
        right = fmaxf(right, x);
        bottom = fmaxf(bottom, y);
    }
    return (dz_rect){left, top, right - left, bottom - top};
}

dz_node *dz_mesh_create(dz_texture *texture) {
    dz_node *mesh = node_create(DZ_MESH);
    dz_mesh_set_texture(mesh, texture);
    return mesh;
}

void dz_mesh_set_texture(dz_node *mesh, dz_texture *texture) {
    mesh->texture = texture ? texture : renderer_white();
}

void dz_mesh_set_geometry(dz_node *mesh, const float *xy, const float *uv, int vertex_count, const uint16_t *indices, int index_count) {
    geometry_set(&mesh->geometry, xy, uv, vertex_count, indices, index_count);
}

void dz_mesh_set_geometry_u32(dz_node *mesh, const float *xy, const float *uv, int vertex_count, const uint32_t *indices, int index_count) {
    geometry_set_u32(&mesh->geometry, xy, uv, vertex_count, indices, index_count);
}
