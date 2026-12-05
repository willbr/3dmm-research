/* Text runs moved from Kauai font_freetype.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/freetype_face.h"
#include <stdlib.h>
#include <string.h>

typedef struct RunGlyph
{
    MMGlyphPosition position;
    MMGlyphMask mask;
} RunGlyph;

typedef struct RunGlyphs
{
    RunGlyph *data;
    size_t count, capacity;
    RunGlyph scratch[16];
} RunGlyphs;

typedef struct RunDecoder
{
    MMFreeTypeFace *face;
    MMGlyphLayout *layout;
    RunGlyphs *glyphs;
} RunDecoder;

static int grow_glyphs(RunGlyphs *glyphs)
{
    const size_t limit = (size_t)-1 / sizeof(*glyphs->data);
    size_t capacity;
    RunGlyph *data;
    if (glyphs->capacity == limit)
        return 0;
    capacity = glyphs->capacity <= limit / 2 ? glyphs->capacity * 2 : limit;
    if (glyphs->data == glyphs->scratch)
    {
        data = malloc(capacity * sizeof(*data));
        if (data)
            memcpy(data, glyphs->scratch, glyphs->count * sizeof(*data));
    }
    else
        data = realloc(glyphs->data, capacity * sizeof(*data));
    if (!data)
        return 0;
    glyphs->data = data;
    glyphs->capacity = capacity;
    return 1;
}

static int decode_glyph(void *context, MMU32 character)
{
    RunDecoder *decoder = context;
    RunGlyphs *glyphs = decoder->glyphs;
    RunGlyph *glyph;
    if (!glyphs)
        return mm_freetype_glyph(decoder->face, character, decoder->layout, NULL, NULL);
    if (glyphs->count == glyphs->capacity && !grow_glyphs(glyphs))
        return 0;
    glyph = glyphs->data + glyphs->count;
    glyph->mask.coverage = NULL;
    glyph->mask.width = glyph->mask.height = 0;
    if (!mm_freetype_glyph(decoder->face, character, decoder->layout, &glyph->position, &glyph->mask))
        return 0;
    ++glyphs->count;
    return 1;
}

static int decode_run(MMFreeTypeFace *face, const MMTextHost *host, const MMFreeTypeText *text,
                      MMFreeTypeRun *run, RunGlyphs *glyphs)
{
    RunDecoder decoder;
    decoder.face = face;
    decoder.layout = &run->layout;
    decoder.glyphs = glyphs;
    mm_freetype_begin_run(face, run);
    return mm_text_host_characters(host, text->data, text->count, text->unit, run->byte_charmap, &decoder, decode_glyph);
}

static void positioned_glyph(const void *context, size_t index, MMPositionedGlyph *glyph)
{
    const RunGlyph *data = context;
    glyph->x = data[index].position.x;
    glyph->y = data[index].position.y;
    glyph->mask = &data[index].mask;
}

int mm_freetype_measure(MMFreeTypeFace *face, const MMTextHost *host, const MMFreeTypeText *text, MMFreeTypeMetrics *out)
{
    MMFreeTypeRun run;
    const int ok = decode_run(face, host, text, &run, NULL);
    out->cell = run.cell;
    out->advance = ok ? run.layout.pen : 0;
    return ok;
}

int mm_freetype_rasterize(MMFreeTypeFace *face, const MMTextHost *host, const MMFreeTypeText *text, int opaque,
                          int underline, MMGlyphBounds *out, void *context,
                          int (*allocate)(void *, size_t, int, MMGlyphPlanes *))
{
    MMFreeTypeRun run;
    MMGlyphRun composition;
    RunGlyphs glyphs;
    size_t i;
    int ok;
    glyphs.data = glyphs.scratch;
    glyphs.count = 0;
    glyphs.capacity = sizeof(glyphs.scratch) / sizeof(*glyphs.scratch);
    ok = decode_run(face, host, text, &run, &glyphs);
    if (ok)
    {
        composition.advance = run.layout.pen;
        composition.ascent = run.cell.ascent;
        composition.cell_height = run.cell.cell_height;
        composition.opaque = opaque;
        composition.underline = underline;
        composition.count = glyphs.count;
        composition.context = glyphs.data;
        composition.glyph = positioned_glyph;
        ok = mm_glyph_run_compose(&composition, out, context, allocate);
    }
    for (i = 0; i < glyphs.count; ++i)
        mm_glyph_mask_clear(&glyphs.data[i].mask);
    if (glyphs.data != glyphs.scratch)
        free(glyphs.data);
    return ok;
}

int mm_freetype_rasterize_owned(MMFreeTypeFace *face, const MMTextHost *host, const MMFreeTypeText *text,
                                int opaque, int underline, MMFontMaskBuffer *out)
{
    mm_font_mask_clear(out);
    if (mm_freetype_rasterize(face, host, text, opaque, underline, &out->bounds, out, mm_font_mask_allocate))
        return 1;
    mm_font_mask_clear(out);
    return 0;
}
