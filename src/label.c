#include "internal.h"
#include <math.h>
#include <string.h>

#define MAX_LETTERS 16000   // four vertices each, and indices are 16 bit

static const int quad[] = {0, 1, 2, 0, 2, 3};   // two triangles

typedef struct {
    const dz_glyph *glyph;
    float x;                // pen position in its line, pixels
    int line;
} letter;

// reads one utf-8 character and moves past it
static uint32_t next_character(const char **text) {
    const uint8_t *bytes = (const uint8_t *)*text;
    int length = bytes[0] < 0x80 ? 1 : bytes[0] < 0xe0 ? 2 : bytes[0] < 0xf0 ? 3 : 4;
    uint32_t character = length == 1 ? bytes[0] : bytes[0] & (0xff >> (length + 1));

    int i = 1;
    for (; i < length && (bytes[i] & 0xc0) == 0x80; i++)
        character = character << 6 | (bytes[i] & 0x3f);
    *text += i;
    return character;
}

// Lays the text out and turns it into a quad per glyph. Everything is measured in pixels and
// rounded to whole ones, then scaled back to points: glyphs that sit on the pixel grid stay sharp.
void label_update(dz_node *label) {
    if (!label->font || label->generation == font_generation()) return;
    label->generation = font_generation();
    label->texture = font_atlas();

    float scale = dz_scale(), ascent, line_height;
    font_metrics(label->font, &ascent, &line_height);

    int length = (int)strlen(label->text);
    int capacity = length < MAX_LETTERS ? length : MAX_LETTERS;
    letter *letters = malloc(capacity * sizeof(letter));
    float *widths = calloc(length + 1, sizeof(float));      // of each line

    // place letters on lines, wrapping whole words
    int count = 0, line = 0;
    int line_start = 0, word_start = 0;
    float pen = 0, wrap = label->wrap * scale;
    const dz_glyph *previous = NULL;

    for (const char *text = label->text; *text && count < capacity;) {
        uint32_t character = next_character(&text);
        if (character == '\n') {
            line++;
            pen = 0;
            line_start = word_start = count;
            previous = NULL;
            continue;
        }

        const dz_glyph *glyph = font_glyph(label->font, character);
        if (previous) pen += font_kerning(label->font, previous, glyph);
        previous = glyph;

        if (wrap > 0 && character != ' ' && pen + glyph->advance > wrap && word_start > line_start) {
            float shift = word_start < count ? letters[word_start].x : pen;
            line++;
            for (int i = word_start; i < count; i++) {
                letters[i].x -= shift;
                letters[i].line = line;
            }
            pen -= shift;
            line_start = word_start;
        }

        letters[count++] = (letter){glyph, pen, line};
        pen += glyph->advance;
        if (character == ' ') word_start = count;
    }

    // measure; spaces have no bitmap, so the ones at the end of a line don't count
    float width = 0, height = (line + 1) * line_height;
    for (int i = 0; i < count; i++) {
        const letter *l = &letters[i];
        if (l->glyph->w) widths[l->line] = fmaxf(widths[l->line], l->x + l->glyph->advance);
        width = fmaxf(width, widths[l->line]);
    }
    label->width = width / scale;
    label->height = height / scale;

    // lines are aligned inside the wrap width, or inside the longest line
    float box = wrap > 0 ? wrap : width;
    float left = -roundf(box * label->anchor_x), top = -roundf(height * label->anchor_y);
    float atlas = (float)font_atlas()->width;

    dz_geometry *geometry = &label->geometry;
    geometry_resize(geometry, count * 4, count * 6);
    int quads = 0;

    for (int i = 0; i < count; i++) {
        const letter *l = &letters[i];
        const dz_glyph *glyph = l->glyph;
        if (!glyph->w) continue;

        float indent = (box - widths[l->line]) * label->align / 2;
        float x = left + roundf(indent + l->x) + glyph->left;
        float y = top + l->line * line_height + ascent + glyph->top;
        float x0 = x / scale, x1 = (x + glyph->w) / scale;
        float y0 = y / scale, y1 = (y + glyph->h) / scale;
        float u0 = glyph->x / atlas, u1 = (glyph->x + glyph->w) / atlas;
        float v0 = glyph->y / atlas, v1 = (glyph->y + glyph->h) / atlas;

        float xy[] = {x0, y0, x1, y0, x1, y1, x0, y1};
        float uv[] = {u0, v0, u1, v0, u1, v1, u0, v1};
        memcpy(&geometry->xy[quads * 8], xy, sizeof(xy));
        memcpy(&geometry->uv[quads * 8], uv, sizeof(uv));

        for (int i = 0; i < 6; i++)
            geometry->indices[quads * 6 + i] = (uint32_t)(quads * 4 + quad[i]);
        quads++;
    }
    geometry->vertex_count = quads * 4;
    geometry->index_count = quads * 6;

    free(letters);
    free(widths);
}

dz_node *dz_label_create(dz_font *font, const char *text) {
    dz_node *label = node_create(DZ_LABEL);
    label->font = font;
    dz_label_set_color(label, 0xffffff);
    dz_label_set_text(label, text);
    return label;
}

void dz_label_set_text(dz_node *label, const char *text) {
    free(label->text);
    label->text = strcpy(malloc(strlen(text) + 1), text);
    label->generation = 0;
}

void dz_label_set_font(dz_node *label, dz_font *font) {
    label->font = font;
    label->generation = 0;
}

void dz_label_set_color(dz_node *label, uint32_t color) {
    dz_node_set_tint(label, color, 1);
}

void dz_label_set_align(dz_node *label, int align) {
    label->align = align;
    label->generation = 0;
}

void dz_label_set_wrap(dz_node *label, float width) {
    label->wrap = width;
    label->generation = 0;
}

void dz_label_set_anchor(dz_node *label, float x, float y) {
    label->anchor_x = x;
    label->anchor_y = y;
    label->generation = 0;
}

float dz_label_width(dz_node *label) {
    label_update(label);
    return label->width;
}

float dz_label_height(dz_node *label) {
    label_update(label);
    return label->height;
}
