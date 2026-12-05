#include "internal.h"

// a sprite is a mesh of one quad, cut from the texture by the frame
static void update_mesh(dz_node *sprite) {
    dz_rect frame = sprite->frame;
    float x = -frame.w * sprite->anchor_x;
    float y = -frame.h * sprite->anchor_y;
    float u0 = frame.x / sprite->texture->width, u1 = (frame.x + frame.w) / sprite->texture->width;
    float v0 = frame.y / sprite->texture->height, v1 = (frame.y + frame.h) / sprite->texture->height;

    float xy[] = {x, y, x + frame.w, y, x + frame.w, y + frame.h, x, y + frame.h};
    float uv[] = {u0, v0, u1, v0, u1, v1, u0, v1};
    geometry_set(&sprite->geometry, xy, uv, 4, NULL, 0);
}

dz_node *dz_sprite_create(dz_texture *texture) {
    dz_node *sprite = node_create(DZ_SPRITE);
    dz_sprite_set_texture(sprite, texture);
    return sprite;
}

// no texture: a white pixel, which makes the sprite a solid quad
void dz_sprite_set_texture(dz_node *sprite, dz_texture *texture) {
    sprite->texture = texture ? texture : renderer_white();
    dz_sprite_set_frame(sprite, 0, 0, (float)sprite->texture->width, (float)sprite->texture->height);
}

void dz_sprite_set_frame(dz_node *sprite, float x, float y, float width, float height) {
    sprite->frame = (dz_rect){x, y, width, height};
    update_mesh(sprite);
}

void dz_sprite_set_anchor(dz_node *sprite, float x, float y) {
    sprite->anchor_x = x;
    sprite->anchor_y = y;
    update_mesh(sprite);
}

void dz_sprite_set_size(dz_node *sprite, float width, float height) {
    dz_node_set_scale(sprite, width / sprite->frame.w, height / sprite->frame.h);
}
