/* Licensed under the MIT License. */
#include "mm/font_catalog.h"
#include "mm/text.h"
#include <stdlib.h>
#include <string.h>

static MMU32 pixel_distance(MMI32 actual, MMI32 requested)
{
    return actual < requested ? (MMU32)requested - (MMU32)actual : (MMU32)actual - (MMU32)requested;
}

static unsigned char fold(unsigned char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (unsigned char)(ch + ('a' - 'A')) : ch;
}

static int compare_family(const char *left, size_t left_length, const char *right, size_t right_length)
{
    const size_t common = left_length < right_length ? left_length : right_length;
    size_t i;
    int order;
    for (i = 0; i < common; ++i)
    {
        order = fold((unsigned char)left[i]) - fold((unsigned char)right[i]);
        if (order)
            return order;
    }
    return left_length < right_length ? -1 : left_length != right_length;
}

static MMU32 style_penalty(int actual, int requested)
{
    if (!!actual == !!requested)
        return 0;
    return actual ? 4 : 1;
}

int mm_font_catalog_select(const MMFontCatalogSource *source, const char *family, size_t length, MMI32 pixels,
                           int bold, int italic, size_t *selected)
{
    MMFontCatalogFace face;
    MMU32 style, distance, score, best_score = (MMU32)-1;
    size_t i, best = 0;
    if (!length || pixels < 1 || pixels > 32767)
        return 0;
    for (i = 0; i < source->count; ++i)
    {
        source->face(source->context, i, &face);
        if (face.family_length != length || compare_family(face.family, face.family_length, family, length))
            continue;
        /* Prefer a requested style over synthesis and avoid unrequested style.
         * Outline faces have no size penalty. Unsigned subtraction covers
         * the full signed bitmap height without overflowing the score. */
        style = style_penalty(face.bold, bold) + style_penalty(face.italic, italic);
        distance = 0;
        if (face.bitmap_pixels)
            distance = pixel_distance(face.bitmap_pixels, pixels);
        score = style * 65536UL + distance;
        if (score < best_score)
        {
            best = i;
            best_score = score;
        }
    }
    if (best_score == (MMU32)-1)
        return 0;
    *selected = best;
    return 1;
}

typedef struct FamilyCandidate
{
    MMFontCatalogFace face;
    size_t index;
} FamilyCandidate;

static int compare_candidates(const void *a, const void *b)
{
    const FamilyCandidate *left = a, *right = b;
    const int family = compare_family(left->face.family, left->face.family_length,
                                     right->face.family, right->face.family_length);
    int style;
    if (family)
        return family;
    style = (!!left->face.bold + !!left->face.italic) - (!!right->face.bold + !!right->face.italic);
    if (style)
        return style;
    return left->index < right->index ? -1 : left->index != right->index;
}

int mm_font_catalog_families(const MMFontCatalogSource *source, int include_bitmaps, int (*visit)(void *, size_t),
                             void *context)
{
    FamilyCandidate *candidates;
    size_t count = 0, i;
    int ok = 1;
    if (!source->count)
        return 1;
    if (source->count > (size_t)-1 / sizeof(*candidates))
        return 0;
    candidates = malloc(source->count * sizeof(*candidates));
    if (!candidates)
        return 0;
    for (i = 0; i < source->count; ++i)
    {
        source->face(source->context, i, &candidates[count].face);
        if (include_bitmaps || !candidates[count].face.bitmap_pixels)
            candidates[count++].index = i;
    }
    qsort(candidates, count, sizeof(*candidates), compare_candidates);
    for (i = 0; i < count && ok; ++i)
        if (!i || compare_family(candidates[i - 1].face.family, candidates[i - 1].face.family_length,
                                 candidates[i].face.family, candidates[i].face.family_length))
            ok = visit(context, candidates[i].index);
    free(candidates);
    return ok;
}

size_t mm_font_bitmap_strike(MMI32 pixels, size_t count, const void *context, MMI32 (*height)(const void *, size_t))
{
    size_t i, best = count;
    MMU32 distance, closest = (MMU32)-1;
    if (pixels < 1 || pixels > 32767)
        return count;
    for (i = 0; i < count; ++i)
    {
        distance = pixel_distance(height(context, i), pixels);
        if (distance < closest)
        {
            best = i;
            closest = distance;
        }
    }
    return best;
}

/* Reject empty or embedded-zero names before sending anything to the sink.
 * Preserve the legacy replacement rule for individual unpaired surrogates. */
static int prepare_family_units(unsigned short *units, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i)
    {
        if (!units[i])
            return 0;
        if (units[i] >= 0xd800 && units[i] <= 0xdfff)
        {
            if (units[i] <= 0xdbff && i + 1 < count && units[i + 1] >= 0xdc00 && units[i + 1] <= 0xdfff)
                ++i;
            else
                units[i] = 0xfffd;
        }
    }
    return 1;
}

static int emit_family(const MMFontNameRecord *name, void *context, int (*write)(void *, const char *, size_t))
{
    unsigned short scratch[128], *units = scratch;
    const size_t count = mm_text_utf16(NULL, name->bytes, name->length, MM_TEXT_UTF16_BE, NULL, 0);
    int result = 0;
    if (!count)
        return 0;
    if (count > sizeof(scratch) / sizeof(*scratch))
    {
        units = malloc(count * sizeof(*units));
        if (!units)
            return -1;
    }
    mm_text_utf16(NULL, name->bytes, name->length, MM_TEXT_UTF16_BE, units, count);
    if (prepare_family_units(units, count))
        result = mm_text_encode_utf8(units, count, context, write) == 1 ? 1 : -1;
    if (units != scratch)
        free(units);
    return result;
}

int mm_font_legacy_family(const MMFontFaceNames *source, void *context, int (*write)(void *, const char *, size_t))
{
    MMFontNameRecord name;
    size_t i;
    int result;
    /* Name ID 1 keeps distinct legacy families such as Arial Narrow. */
    for (i = 0; i < source->count; ++i)
    {
        if (!source->read(source->context, i, &name) || name.name != 1 || name.platform != 3 ||
            name.language != 0x409 || (name.encoding != 1 && name.encoding != 10))
            continue;
        result = emit_family(&name, context, write);
        if (result)
            return result > 0;
    }
    return !source->fallback || !source->fallback[0] || write(context, source->fallback, strlen(source->fallback)) > 0;
}
