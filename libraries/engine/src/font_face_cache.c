/* Licensed under the MIT License. */
#include "mm/font_face_cache.h"
#include <stddef.h>

void *mm_font_face_cache_select(MMFontFaceCache *cache, const MMFontFaceKey *key,
                                const MMFontFaceProvider *provider)
{
    void *face;
    if (cache->face && cache->key.native == key->native &&
        (key->native || (cache->key.family == key->family && cache->key.pixels == key->pixels &&
                         cache->key.style == key->style)))
        return cache->face;
    face = provider->open(provider->context, key);
    if (!face)
        return NULL;
    if (cache->face)
        cache->release(cache->face);
    cache->key = *key;
    cache->face = face;
    cache->release = provider->release;
    return face;
}

void mm_font_face_cache_clear(MMFontFaceCache *cache)
{
    static const MMFontFaceCache empty = {{0, 0, 0, NULL}, NULL, NULL};
    if (cache->face)
        cache->release(cache->face);
    *cache = empty;
}
