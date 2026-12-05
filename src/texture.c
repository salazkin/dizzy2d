#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_WINDOWS_UTF8
#include "stb_image.h"

#include "glad/gl.h"
#include "internal.h"

// 4 channels: premultiplied rgba. 1 channel: coverage, read back as white with that alpha
void texture_upload(dz_texture *texture, int width, int height, int channels, const uint8_t *pixels) {
    if (!texture->id) glGenTextures(1, &texture->id);
    texture->width = width;
    texture->height = height;

    glBindTexture(GL_TEXTURE_2D, texture->id);
    glTexImage2D(GL_TEXTURE_2D, 0, channels == 1 ? GL_R8 : GL_RGBA8, width, height, 0, channels == 1 ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (channels == 1) glTexParameteriv(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_RGBA, (GLint[]){GL_RED, GL_RED, GL_RED, GL_RED});
}

dz_texture *dz_texture_create(const uint8_t *rgba, int width, int height) {
    uint8_t *pixels = malloc(width * height * 4);
    for (int i = 0; i < width * height * 4; i += 4) {
        int alpha = rgba[i + 3];
        pixels[i] = (uint8_t)(rgba[i] * alpha / 255);
        pixels[i + 1] = (uint8_t)(rgba[i + 1] * alpha / 255);
        pixels[i + 2] = (uint8_t)(rgba[i + 2] * alpha / 255);
        pixels[i + 3] = (uint8_t)alpha;
    }

    dz_texture *texture = calloc(1, sizeof(dz_texture));
    texture_upload(texture, width, height, 4, pixels);
    free(pixels);
    return texture;
}

dz_texture *dz_texture_load(const char *path) {
    int width, height;
    uint8_t *rgba = stbi_load(path, &width, &height, NULL, 4);
    if (!rgba) return NULL;

    dz_texture *texture = dz_texture_create(rgba, width, height);
    stbi_image_free(rgba);
    return texture;
}

dz_texture *dz_texture_load_memory(const uint8_t *bytes, int len) {
    int width, height;
    uint8_t *rgba = stbi_load_from_memory(bytes, len, &width, &height, NULL, 4);
    if (!rgba) return NULL;

    dz_texture *texture = dz_texture_create(rgba, width, height);
    stbi_image_free(rgba);
    return texture;
}

void dz_texture_update_premul(dz_texture *texture, const uint8_t *rgba_premul, int width, int height) {
    if (!texture || !rgba_premul || width <= 0 || height <= 0) return;
    glBindTexture(GL_TEXTURE_2D, texture->id);
    if (texture->width == width && texture->height == height) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba_premul);
    } else {
        texture_upload(texture, width, height, 4, rgba_premul);
    }
}

// Only the rectangle x, y, w, h of a width x height image changed: upload just that part
void dz_texture_update_premul_region(dz_texture *texture, const uint8_t *rgba_premul, int width, int height,
                                     int x, int y, int w, int h) {
    if (!texture || !rgba_premul || width <= 0 || height <= 0) return;
    if (texture->width != width || texture->height != height) {
        dz_texture_update_premul(texture, rgba_premul, width, height);
        return;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > width) w = width - x;
    if (y + h > height) h = height - y;
    if (w <= 0 || h <= 0) return;
    glBindTexture(GL_TEXTURE_2D, texture->id);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, width);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                    rgba_premul + ((size_t)y * (size_t)width + (size_t)x) * 4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

uint8_t *dz_image_decode_memory(const uint8_t *bytes, int len, int *out_w, int *out_h) {
    if (!bytes || len <= 0) return NULL;
    int w = 0, h = 0;
    uint8_t *rgba = stbi_load_from_memory(bytes, len, &w, &h, NULL, 4);
    if (!rgba) return NULL;
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    return rgba;
}

void dz_texture_destroy(dz_texture *texture) {
    glDeleteTextures(1, &texture->id);
    free(texture);
}

int dz_texture_width(const dz_texture *texture) {
    return texture->width;
}

int dz_texture_height(const dz_texture *texture) {
    return texture->height;
}
