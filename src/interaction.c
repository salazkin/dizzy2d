#include "internal.h"

#define MAX_EVENTS 256

typedef struct {
    dz_node *node;
    dz_rect clip;       // what the upright rect masks around it leave of the stage
    bool masked;        // a turned rect or a mesh masks it too
} area;

// The renderer lists every interactive container as it draws, so areas are in draw order
// and hit tests run against exactly what is on screen.
static struct {
    area *areas;
    int count, capacity;

    float x, y;                 // pointer
    dz_node *hovered, *pressed;

    dz_event events[MAX_EVENTS];
    unsigned read, written;
} input = {.x = -1, .y = -1};

void interaction_clear(void) {
    input.count = 0;
}

void interaction_add(dz_node *container, dz_rect clip, bool masked) {
    input.areas = grow(input.areas, &input.capacity, input.count + 1, sizeof(area));
    input.areas[input.count++] = (area){container, clip, masked};
}

// the node is going away
void interaction_forget(dz_node *node) {
    input.count = 0;    // areas come back with the next frame
    if (input.hovered == node) input.hovered = NULL;
    if (input.pressed == node) input.pressed = NULL;
    for (unsigned i = input.read; i != input.written; i++)
        if (input.events[i % MAX_EVENTS].target == node) input.events[i % MAX_EVENTS].target = NULL;
}

static bool in_rect(dz_rect rect, float x, float y) {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.w && y < rect.y + rect.h;
}

static bool in_shape(const dz_node *container, float x, float y) {
    dz_rect shape = container->hit_area;
    if (!matrix_to_local(&container->world, x, y, &x, &y)) return false;

    if (container->hit == HIT_CIRCLE) return (x - shape.x) * (x - shape.x) + (y - shape.y) * (y - shape.y) <= shape.w * shape.w;
    return in_rect(shape, x, y);
}

// which side of the line through a and b the point is on: the sign tells
static float side(const float *a, const float *b, float x, float y) {
    return (a[0] - x) * (b[1] - y) - (a[1] - y) * (b[0] - x);
}

// inside a triangle the point is on the same side of all three edges
static bool in_triangle(const float *a, const float *b, const float *c, float x, float y) {
    float ab = side(a, b, x, y), bc = side(b, c, x, y), ca = side(c, a, x, y);
    return (ab < 0 || bc < 0 || ca < 0) != (ab > 0 || bc > 0 || ca > 0);
}

// the box around the mask answers first: outside it is outside, and a rect mask is its box.
// Only a mesh mask goes on to its triangles.
static bool in_mask(const dz_node *container, float x, float y) {
    const dz_geometry *mesh = &container->mask_mesh;
    if (!matrix_to_local(&container->world, x, y, &x, &y)) return false;
    if (!in_rect(container->mask_rect, x, y)) return false;
    if (container->mask == MASK_RECT) return true;

    for (int i = 0; i + 2 < mesh->index_count; i += 3) {
        const uint32_t *corner = &mesh->indices[i];
        if (in_triangle(&mesh->xy[corner[0] * 2], &mesh->xy[corner[1] * 2], &mesh->xy[corner[2] * 2], x, y)) return true;
    }
    return false;
}

// What a mask hides can't be touched. The tests run from cheap to costly: the clip is one rect
// for all the upright rect masks at once, then comes the shape, and that is all for most areas.
// Only one under a turned rect or a mesh walks up to its masks, its own included.
static bool contains(const area *a, float x, float y) {
    if (!in_rect(a->clip, x, y) || !in_shape(a->node, x, y)) return false;
    if (!a->masked) return true;

    for (const dz_node *node = a->node; node; node = node->parent)
        if (node->mask && !in_mask(node, x, y)) return false;
    return true;
}

// From the top down: the first area that is hit is the one drawn last, and the search ends there.
// One core on purpose. Turning an area down takes nanoseconds, waking threads takes far longer.
dz_node *dz_hit_test(float x, float y) {
    for (int i = input.count - 1; i >= 0; i--)
        if (contains(&input.areas[i], x, y)) return input.areas[i].node;
    return NULL;
}

// events without a target of their own go to whatever is under the pointer
void interaction_emit(dz_event event) {
    if (!event.target) event.target = input.hovered;
    event.x = input.x;
    event.y = input.y;

    input.events[input.written++ % MAX_EVENTS] = event;
    if (input.written - input.read > MAX_EVENTS) input.read = input.written - MAX_EVENTS;   // the oldest is lost
}

bool dz_poll_event(dz_event *event) {
    if (input.read == input.written) return false;
    *event = input.events[input.read++ % MAX_EVENTS];
    return true;
}

// runs every frame too: the scene can move under a pointer that stays still
void interaction_refresh(void) {
    dz_node *target = dz_hit_test(input.x, input.y);
    if (target == input.hovered) return;

    if (input.hovered) interaction_emit((dz_event){DZ_POINTER_LEAVE, input.hovered});
    input.hovered = target;
    if (target) interaction_emit((dz_event){DZ_POINTER_ENTER, target});
}

void interaction_move(float x, float y, int mods) {
    input.x = x;
    input.y = y;
    interaction_refresh();
    // a drag stays with the node it started on
    interaction_emit((dz_event){DZ_POINTER_MOVE, input.pressed, .mods = mods});
}

void interaction_leave(void) {
    input.x = input.y = -1;
    interaction_refresh();
}

void interaction_button(int button, bool down, int mods) {
    if (down) {
        input.pressed = input.hovered;
        interaction_emit((dz_event){DZ_POINTER_DOWN, .code = button, .mods = mods});
        return;
    }
    interaction_emit((dz_event){DZ_POINTER_UP, input.pressed, .code = button, .mods = mods});
    if (input.pressed && input.pressed == input.hovered) interaction_emit((dz_event){DZ_CLICK, .code = button, .mods = mods});
    input.pressed = NULL;
}
