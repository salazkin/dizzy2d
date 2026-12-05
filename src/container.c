#include "internal.h"
#include <string.h>

dz_node *dz_container_create(void) {
    return node_create(DZ_CONTAINER);
}

void dz_container_add(dz_node *container, dz_node *child) {
    dz_container_insert(container, child, container->child_count);
}

void dz_container_insert(dz_node *container, dz_node *child, int index) {
    if (container->kind != DZ_CONTAINER) return;
    for (dz_node *node = container; node; node = node->parent)
        if (node == child) return;      // a node can't sit inside itself

    dz_node_remove(child);
    int count = container->child_count;
    if (index < 0) index = 0;
    if (index > count) index = count;

    container->children = grow(container->children, &container->child_capacity, count + 1, sizeof(dz_node *));
    memmove(&container->children[index + 1], &container->children[index], (count - index) * sizeof(dz_node *));
    container->children[index] = child;
    container->child_count++;
    child->parent = container;
}

// children show only inside the rect. It is the fast mask: clipping and hit tests need just the
// rect while it is upright on screen, and the quad only once it is turned
void dz_container_set_mask_rect(dz_node *container, float x, float y, float width, float height) {
    float corners[] = {x, y, x + width, y, x + width, y + height, x, y + height};
    dz_container_set_mask_mesh(container, corners, 4, NULL, 0);
    container->mask = MASK_RECT;
}

// children show only inside the triangles
void dz_container_set_mask_mesh(dz_node *container, const float *xy, int vertex_count, const uint16_t *indices, int index_count) {
    container->mask = MASK_MESH;
    geometry_set(&container->mask_mesh, xy, NULL, vertex_count, indices, index_count);
    container->mask_rect = geometry_bounds(&container->mask_mesh);
}

void dz_container_clear_mask(dz_node *container) {
    container->mask = MASK_NONE;
}

void dz_container_set_hit_rect(dz_node *container, float x, float y, float width, float height) {
    container->hit = HIT_RECT;
    container->hit_area = (dz_rect){x, y, width, height};
}

void dz_container_set_hit_circle(dz_node *container, float x, float y, float radius) {
    container->hit = HIT_CIRCLE;
    container->hit_area = (dz_rect){x, y, radius, radius};
}

void dz_container_clear_hit(dz_node *container) {
    container->hit = HIT_NONE;
}
