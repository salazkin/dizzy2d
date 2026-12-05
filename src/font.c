#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"

#ifdef _WIN32
#include <windows.h>
#endif
#include "glad/gl.h"
#include "internal.h"
#include <math.h>
#include <stdio.h>

#define ATLAS_START 512
#define ATLAS_MAX 4096
#define PADDING 1       // empty pixels around a glyph, so neighbours don't bleed into it

struct dz_font {
    stbtt_fontinfo info;
    uint8_t *file;
    float size;
    dz_glyph *glyphs;   // by glyph index
};

// One atlas for all fonts. A glyph is drawn into it the first time a label needs it,
// at the size it has on screen, so text is sharp at any pixel density.
static struct {
    dz_texture texture;
    int size;
    int x, y, row;      // where the next glyph goes, and the height of its row
    int generation;     // counts resets; glyphs and labels of an older generation are redone
} atlas;

static const char *system_fonts[] = {
#if defined(_WIN32)
    "C:/Windows/Fonts/segoeui.ttf",
    "C:/Windows/Fonts/arial.ttf",
#elif defined(__APPLE__)
    "/System/Library/Fonts/Helvetica.ttc",
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "/System/Library/Fonts/SFNS.ttf",
#else
    "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
    "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/noto/NotoSans-Regular.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
#endif
};

static uint8_t *read_file(const char *path) {
#ifdef _WIN32
    wchar_t wide[1024];
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wide, 1024);
    FILE *file = _wfopen(wide, L"rb");
#else
    FILE *file = fopen(path, "rb");
#endif
    if (!file) return NULL;

    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    fseek(file, 0, SEEK_SET);
    uint8_t *data = malloc(size);
    fread(data, 1, size, file);
    fclose(file);
    return data;
}

static void atlas_reset(int size) {
    uint8_t *empty = calloc(size, size);
    texture_upload(&atlas.texture, size, size, 1, empty);
    free(empty);

    atlas.size = size;
    atlas.x = atlas.y = PADDING;
    atlas.row = 0;
    atlas.generation++;
}

// finds room for a bitmap at atlas.x, atlas.y
static bool atlas_place(int width, int height) {
    if (atlas.x + width + PADDING > atlas.size) {
        atlas.x = PADDING;
        atlas.y += atlas.row;
        atlas.row = 0;
    }
    return atlas.x + width + PADDING <= atlas.size && atlas.y + height + PADDING <= atlas.size;
}

static float pixel_scale(const dz_font *font) {
    return stbtt_ScaleForMappingEmToPixels(&font->info, font->size * dz_scale());
}

static void draw_glyph(dz_font *font, dz_glyph *glyph) {
    int index = (int)(glyph - font->glyphs), advance, x0, y0, x1, y1;
    float scale = pixel_scale(font);
    stbtt_GetGlyphHMetrics(&font->info, index, &advance, NULL);
    stbtt_GetGlyphBitmapBox(&font->info, index, scale, scale, &x0, &y0, &x1, &y1);
    int width = x1 - x0, height = y1 - y0;

    // a full atlas starts over twice the size
    bool placed = atlas_place(width, height);
    while (!placed && atlas.size < ATLAS_MAX) {
        atlas_reset(atlas.size * 2);
        placed = atlas_place(width, height);
    }
    if (!placed) width = height = 0;

    *glyph = (dz_glyph){atlas.generation, atlas.x, atlas.y, width, height, x0, y0, advance * scale};
    if (!width || !height) return;

    uint8_t *bitmap = malloc(width * height);
    stbtt_MakeGlyphBitmap(&font->info, bitmap, width, height, width, scale, scale, index);
    glBindTexture(GL_TEXTURE_2D, atlas.texture.id);
    glTexSubImage2D(GL_TEXTURE_2D, 0, atlas.x, atlas.y, width, height, GL_RED, GL_UNSIGNED_BYTE, bitmap);
    free(bitmap);

    atlas.x += width + PADDING;
    if (atlas.row < height + PADDING) atlas.row = height + PADDING;
}

const dz_glyph *font_glyph(dz_font *font, uint32_t character) {
    dz_glyph *glyph = &font->glyphs[stbtt_FindGlyphIndex(&font->info, (int)character)];
    if (glyph->generation != atlas.generation) draw_glyph(font, glyph);
    return glyph;
}

float font_kerning(dz_font *font, const dz_glyph *left, const dz_glyph *right) {
    return stbtt_GetGlyphKernAdvance(&font->info, (int)(left - font->glyphs), (int)(right - font->glyphs)) * pixel_scale(font);
}

// in pixels
void font_metrics(dz_font *font, float *ascent, float *line_height) {
    int up, down, gap;
    stbtt_GetFontVMetrics(&font->info, &up, &down, &gap);
    *ascent = roundf(up * pixel_scale(font));
    *line_height = roundf((up - down + gap) * pixel_scale(font));
}

dz_texture *font_atlas(void) {
    return &atlas.texture;
}

int font_generation(void) {
    return atlas.generation;
}

// the pixel density changed: every glyph has to be drawn again
void font_reset(void) {
    if (atlas.size) atlas_reset(atlas.size);
}

void font_shutdown(void) {
    glDeleteTextures(1, &atlas.texture.id);
    atlas.texture.id = 0;
    atlas.size = 0;
}

static dz_font *try_init_font(uint8_t *file, int face_index, float size) {
    if (!file) return NULL;
    dz_font *font = calloc(1, sizeof(dz_font));
    int num_fonts = stbtt_GetNumberOfFonts(file);
    int idx = (face_index >= 0 && (num_fonts <= 0 || face_index < num_fonts)) ? face_index : 0;
    int offset = stbtt_GetFontOffsetForIndex(file, idx);
    if (offset < 0 && idx != 0) offset = stbtt_GetFontOffsetForIndex(file, 0);
    if (offset < 0 || !stbtt_InitFont(&font->info, file, offset)) {
        free(file);
        free(font);
        return NULL;
    }
    font->file = file;
    font->size = size;
    font->glyphs = calloc(font->info.numGlyphs, sizeof(dz_glyph));
    if (!atlas.size && glGenTextures) atlas_reset(ATLAS_START);
    return font;
}

dz_font *dz_font_load_face(const char *path, int face_index, float size) {
    if (path) return try_init_font(read_file(path), face_index, size);
    for (int i = 0; i < (int)(sizeof(system_fonts) / sizeof(*system_fonts)); i++) {
        dz_font *font = try_init_font(read_file(system_fonts[i]), 0, size);
        if (font) return font;
    }
    return NULL;
}

dz_font *dz_font_load(const char *path, float size) {
    return dz_font_load_face(path, 0, size);
}

void dz_font_destroy(dz_font *font) {
    if (!font) return;
    free(font->file);
    free(font->glyphs);
    free(font);
}

static uint32_t next_utf8(const char **text) {
    const uint8_t *bytes = (const uint8_t *)*text;
    int length = bytes[0] < 0x80 ? 1 : bytes[0] < 0xe0 ? 2 : bytes[0] < 0xf0 ? 3 : 4;
    uint32_t ch = length == 1 ? bytes[0] : bytes[0] & (0xff >> (length + 1));
    int i = 1;
    for (; i < length && (bytes[i] & 0xc0) == 0x80; i++)
        ch = (ch << 6) | (bytes[i] & 0x3f);
    *text += i;
    return ch;
}

static float *measure_line_widths(dz_font *font, const char *text, float scale, float letter_spacing,
                                  int *out_lines, float *out_max_width) {
    int n_lines = 1;
    for (const char *p = text; *p; p++) {
        if (*p == '\n') n_lines++;
    }
    float *widths = calloc((size_t)n_lines, sizeof(float));
    float pen_x = 0.0f;
    float max_w = 0.0f;
    int line = 0;
    int prev_glyph = -1;

    for (const char *p = text; *p;) {
        uint32_t ch = next_utf8(&p);
        if (ch == '\n') {
            widths[line] = pen_x > 0.0f ? pen_x : 0.0f;
            if (widths[line] > max_w) max_w = widths[line];
            line++;
            pen_x = 0.0f;
            prev_glyph = -1;
            continue;
        }
        int glyph = stbtt_FindGlyphIndex(&font->info, (int)ch);
        if (prev_glyph >= 0) {
            pen_x += stbtt_GetGlyphKernAdvance(&font->info, prev_glyph, glyph) * scale + letter_spacing;
        }
        prev_glyph = glyph;
        int advance = 0;
        stbtt_GetGlyphHMetrics(&font->info, glyph, &advance, NULL);
        pen_x += advance * scale;
    }
    widths[line] = pen_x > 0.0f ? pen_x : 0.0f;
    if (widths[line] > max_w) max_w = widths[line];

    *out_lines = n_lines;
    *out_max_width = max_w;
    return widths;
}

dz_outline_cmd *dz_font_text_outline_ex(dz_font *font, const char *text, float letter_spacing,
                                        float line_height_mult, int align, int *out_count) {
    *out_count = 0;
    if (!font || !text) return NULL;
    if (align < DZ_ALIGN_LEFT || align > DZ_ALIGN_RIGHT) align = DZ_ALIGN_LEFT;

    float scale = stbtt_ScaleForMappingEmToPixels(&font->info, font->size);
    int up, down, gap;
    stbtt_GetFontVMetrics(&font->info, &up, &down, &gap);
    float ascent = up * scale;
    float natural_lh = (up - down + gap) * scale;
    float line_height = (line_height_mult > 0.0f) ? (font->size * line_height_mult) : natural_lh;

    int n_lines = 0;
    float max_w = 0.0f;
    float *line_widths = NULL;
    if (align != DZ_ALIGN_LEFT) {
        line_widths = measure_line_widths(font, text, scale, letter_spacing, &n_lines, &max_w);
    }

    dz_outline_cmd *cmds = NULL;
    int count = 0, capacity = 0;

    float pen_x = 0.0f;
    int line = 0;
    int prev_glyph = -1;
    float align_factor = (align == DZ_ALIGN_CENTER) ? 0.5f : (align == DZ_ALIGN_RIGHT ? 1.0f : 0.0f);

    for (const char *p = text; *p;) {
        uint32_t ch = next_utf8(&p);
        if (ch == '\n') {
            line++;
            pen_x = 0.0f;
            prev_glyph = -1;
            continue;
        }
        int glyph = stbtt_FindGlyphIndex(&font->info, (int)ch);
        if (prev_glyph >= 0) {
            pen_x += stbtt_GetGlyphKernAdvance(&font->info, prev_glyph, glyph) * scale + letter_spacing;
        }
        prev_glyph = glyph;

        float x_off = (line_widths && line < n_lines) ? (max_w - line_widths[line]) * align_factor : 0.0f;
        float gx = x_off + pen_x;
        float base_y = line * line_height + ascent;
        stbtt_vertex *verts = NULL;
        int nverts = stbtt_GetGlyphShape(&font->info, glyph, &verts);
        if (nverts > 0 && verts) {
            cmds = grow(cmds, &capacity, count + nverts, sizeof(dz_outline_cmd));
            for (int i = 0; i < nverts; i++) {
                stbtt_vertex v = verts[i];
                dz_outline_cmd cmd = {0};
                cmd.x = gx + v.x * scale;
                cmd.y = base_y - v.y * scale;
                cmd.cx = gx + v.cx * scale;
                cmd.cy = base_y - v.cy * scale;
                cmd.cx1 = gx + v.cx1 * scale;
                cmd.cy1 = base_y - v.cy1 * scale;
                if (v.type == STBTT_vmove) cmd.type = 0;
                else if (v.type == STBTT_vline) cmd.type = 1;
                else if (v.type == STBTT_vcurve) cmd.type = 2;
                else if (v.type == STBTT_vcubic) cmd.type = 3;
                else continue;
                cmds[count++] = cmd;
            }
            stbtt_FreeShape(&font->info, verts);
        }

        int advance = 0;
        stbtt_GetGlyphHMetrics(&font->info, glyph, &advance, NULL);
        pen_x += advance * scale;
    }

    free(line_widths);
    *out_count = count;
    return cmds;
}

dz_outline_cmd *dz_font_text_outline(dz_font *font, const char *text, int *out_count) {
    return dz_font_text_outline_ex(font, text, 0.0f, 0.0f, DZ_ALIGN_LEFT, out_count);
}

int dz_font_caret_positions_ex(dz_font *font, const char *text, float letter_spacing,
                               int align, float *out_x, int max) {
    if (!font || !text) return 0;
    if (align < DZ_ALIGN_LEFT || align > DZ_ALIGN_RIGHT) align = DZ_ALIGN_LEFT;

    float scale = stbtt_ScaleForMappingEmToPixels(&font->info, font->size);
    int n_lines = 0;
    float max_w = 0.0f;
    float *line_widths = NULL;
    if (align != DZ_ALIGN_LEFT) {
        line_widths = measure_line_widths(font, text, scale, letter_spacing, &n_lines, &max_w);
    }
    float align_factor = (align == DZ_ALIGN_CENTER) ? 0.5f : (align == DZ_ALIGN_RIGHT ? 1.0f : 0.0f);

    float pen_x = 0.0f;
    int line = 0;
    int prev_glyph = -1;
    int count = 0;

    for (const char *p = text; *p;) {
        uint32_t ch = next_utf8(&p);
        float x_off = (line_widths && line < n_lines) ? (max_w - line_widths[line]) * align_factor : 0.0f;
        if (ch == '\n') {
            if (count < max) out_x[count] = x_off + pen_x;
            count++;
            line++;
            pen_x = 0.0f;
            prev_glyph = -1;
            continue;
        }
        int glyph = stbtt_FindGlyphIndex(&font->info, (int)ch);
        if (prev_glyph >= 0) {
            pen_x += stbtt_GetGlyphKernAdvance(&font->info, prev_glyph, glyph) * scale + letter_spacing;
        }
        prev_glyph = glyph;
        if (count < max) out_x[count] = x_off + pen_x;
        count++;
        int advance = 0;
        stbtt_GetGlyphHMetrics(&font->info, glyph, &advance, NULL);
        pen_x += advance * scale;
    }
    float x_off = (line_widths && line < n_lines) ? (max_w - line_widths[line]) * align_factor : 0.0f;
    if (count < max) out_x[count] = x_off + pen_x;
    free(line_widths);
    return count + 1;
}

int dz_font_caret_positions(dz_font *font, const char *text, float *out_x, int max) {
    return dz_font_caret_positions_ex(font, text, 0.0f, DZ_ALIGN_LEFT, out_x, max);
}

void dz_font_line_metrics(dz_font *font, float *ascent, float *descent, float *line_height) {
    float a = 0.0f, d = 0.0f, h = 0.0f;
    if (font) {
        float scale = stbtt_ScaleForMappingEmToPixels(&font->info, font->size);
        int up, down, gap;
        stbtt_GetFontVMetrics(&font->info, &up, &down, &gap);
        a = up * scale;
        d = down * scale;
        h = (up - down + gap) * scale;
    }
    if (ascent) *ascent = a;
    if (descent) *descent = d;
    if (line_height) *line_height = h;
}

void dz_free(void *ptr) {
    free(ptr);
}
