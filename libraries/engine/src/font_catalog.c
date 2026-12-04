/* Licensed under the MIT License. */
#include "mm/font_catalog.h"
#include <stdlib.h>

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
            distance = face.bitmap_pixels < pixels ? (MMU32)pixels - (MMU32)face.bitmap_pixels
                                                   : (MMU32)face.bitmap_pixels - (MMU32)pixels;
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
