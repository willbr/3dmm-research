/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FONT_FACE_CACHE_H
#define MM_ENGINE_FONT_FACE_CACHE_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMFontFaceKey
{
    MMI32 family, pixels;
    MMU32 style;
    void *native; /* A native request uses only its borrowed handle. */
} MMFontFaceKey;

typedef struct MMFontFaceCache
{
    MMFontFaceKey key;
    void *face;
    void (*release)(void *);
} MMFontFaceCache;

typedef struct MMFontFaceProvider
{
    void *context;
    void *(*open)(void *, const MMFontFaceKey *);
    void (*release)(void *);
} MMFontFaceProvider;

/* Start with a zeroed cache. Portable keys compare family, size and style.
 * A miss opens a new owned face before releasing the old one. Failure returns
 * NULL and retains the old face and key. Callbacks must not reenter or throw. */
void *mm_font_face_cache_select(MMFontFaceCache *, const MMFontFaceKey *, const MMFontFaceProvider *);
void mm_font_face_cache_clear(MMFontFaceCache *);

#ifdef __cplusplus
}
#endif
#endif
