#ifndef MARCUS_BACKGROUND_PREVIEW_HOST_H
#define MARCUS_BACKGROUND_PREVIEW_HOST_H

#include "preview_process.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusBackgroundPreviewCache
{
    void *context;
    const char *key;
    int (*load)(void *, unsigned long chunk, MarcusPreviewReply *, char *error, size_t capacity);
    int (*store)(void *, unsigned long chunk, const MarcusPreviewPacket *, char *error, size_t capacity);
    void (*release)(void *);
} MarcusBackgroundPreviewCache;

/* Prepare on the owner thread. The worker borrows the cache until joined.
 * Load returns 1 for a hit, 0 for a miss, or -1 with a diagnostic on error.
 * Store returns 0 with a diagnostic on error. Callbacks do not unwind. */
int marcus_background_preview_cache_prepare(const char *resources, const char *content, MarcusBackgroundPreviewCache *);

#ifdef __cplusplus
}
#endif
#endif
