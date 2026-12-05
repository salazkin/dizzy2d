#include "internal.h"
#include <math.h>

// m, then parent: where a child ends up once its parent is transformed too
dz_matrix matrix_multiply(const dz_matrix *m, const dz_matrix *parent) {
    return (dz_matrix){
        m->a * parent->a + m->b * parent->c,
        m->a * parent->b + m->b * parent->d,
        m->c * parent->a + m->d * parent->c,
        m->c * parent->b + m->d * parent->d,
        m->tx * parent->a + m->ty * parent->c + parent->tx,
        m->tx * parent->b + m->ty * parent->d + parent->ty,
    };
}

// stage point to the space of m; false when m is squashed flat
bool matrix_to_local(const dz_matrix *m, float x, float y, float *local_x, float *local_y) {
    float det = m->a * m->d - m->b * m->c;
    if (det == 0) return false;
    x -= m->tx;
    y -= m->ty;
    *local_x = (x * m->d - y * m->c) / det;
    *local_y = (y * m->a - x * m->b) / det;
    return true;
}

// the upright box around a transformed rect
dz_rect matrix_bounds(const dz_matrix *m, dz_rect rect) {
    float x = rect.x * m->a + rect.y * m->c + m->tx;
    float y = rect.x * m->b + rect.y * m->d + m->ty;
    float wx = rect.w * m->a, wy = rect.w * m->b;
    float hx = rect.h * m->c, hy = rect.h * m->d;

    float min_x = x + fminf(0, wx) + fminf(0, hx);
    float min_y = y + fminf(0, wy) + fminf(0, hy);
    float max_x = x + fmaxf(0, wx) + fmaxf(0, hx);
    float max_y = y + fmaxf(0, wy) + fmaxf(0, hy);
    return (dz_rect){min_x, min_y, max_x - min_x, max_y - min_y};
}

dz_rect rect_intersect(dz_rect a, dz_rect b) {
    float x = fmaxf(a.x, b.x), y = fmaxf(a.y, b.y);
    float right = fminf(a.x + a.w, b.x + b.w), bottom = fminf(a.y + a.h, b.y + b.h);
    return (dz_rect){x, y, fmaxf(0, right - x), fmaxf(0, bottom - y)};
}
