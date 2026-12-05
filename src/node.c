#include "internal.h"
#include <math.h>
#include <string.h>

#define RADIANS (3.14159265f / 180)

dz_node *node_create(int kind) {
    dz_node *node = calloc(1, sizeof(dz_node));
    node->kind = kind;
    node->local = node->world = (dz_matrix){1, 0, 0, 1, 0, 0};
    node->scale_x = node->scale_y = 1;
    node->alpha = node->world_alpha = 1;
    node->visible = true;
    return node;
}

static void update_local(dz_node *node) {
    node->local.a = node->scale_x * cosf(node->skew_y);
    node->local.b = node->scale_x * sinf(node->skew_y);
    node->local.c = node->scale_y * -sinf(node->skew_x);
    node->local.d = node->scale_y * cosf(node->skew_x);
}

void node_update_world(dz_node *node) {
    const dz_node *parent = node->parent;
    node->world = parent ? matrix_multiply(&node->local, &parent->world) : node->local;
    node->world_alpha = parent ? node->alpha * parent->world_alpha : node->alpha;
}

void dz_node_destroy(dz_node *node) {
    dz_node_remove(node);
    while (node->child_count) dz_node_destroy(node->children[node->child_count - 1]);
    interaction_forget(node);
    geometry_free(&node->geometry);
    geometry_free(&node->mask_mesh);
    free(node->children);
    free(node->text);
    free(node);
}

void dz_node_remove(dz_node *node) {
    dz_node *parent = node->parent;
    if (!parent) return;

    int i = 0;
    while (parent->children[i] != node) i++;
    parent->child_count--;
    memmove(&parent->children[i], &parent->children[i + 1], (parent->child_count - i) * sizeof(dz_node *));
    node->parent = NULL;
}

void dz_node_set_position(dz_node *node, float x, float y) {
    node->local.tx = x;
    node->local.ty = y;
}

void dz_node_set_scale(dz_node *node, float x, float y) {
    node->scale_x = x;
    node->scale_y = y;
    update_local(node);
}

void dz_node_set_skew(dz_node *node, float x, float y) {
    node->skew_x = x * RADIANS;
    node->skew_y = y * RADIANS;
    update_local(node);
}

void dz_node_set_rotation(dz_node *node, float degrees) {
    dz_node_set_skew(node, degrees, degrees);
}

void dz_node_set_alpha(dz_node *node, float alpha) {
    node->alpha = fminf(1, fmaxf(0, alpha));
}

void dz_node_set_visible(dz_node *node, bool visible) {
    node->visible = visible;
}

// blends the texture's color toward the given one; amount 1 replaces it
void dz_node_set_tint(dz_node *node, uint32_t color, float amount) {
    node->tint[0] = (uint8_t)(color >> 16);
    node->tint[1] = (uint8_t)(color >> 8);
    node->tint[2] = (uint8_t)color;
    node->tint[3] = (uint8_t)(fminf(1, fmaxf(0, amount)) * 255);
}

void dz_node_set_blend(dz_node *node, int blend) {
    node->blend = blend >= DZ_BLEND_NORMAL && blend <= DZ_BLEND_MULTIPLY ? blend : DZ_BLEND_NORMAL;
}

float dz_node_x(const dz_node *node) {
    return node->local.tx;
}

float dz_node_y(const dz_node *node) {
    return node->local.ty;
}
