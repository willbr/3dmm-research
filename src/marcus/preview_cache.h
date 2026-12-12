#ifndef MARCUS_PREVIEW_CACHE_H
#define MARCUS_PREVIEW_CACHE_H
#include "preview_process.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusPreviewCache MarcusPreviewCache;

/* Snapshot the ordered UTF-8 source identities, including the preview helper.
 * Missing sources or an empty directory disable disk caching. A limit of zero
 * leaves the directory unbounded. Inputs are borrowed for the call. */
MarcusPreviewCache *marcus_preview_cache_create(const char *directory, const char *const *sources,
                                               size_t count, size_t file_limit);
MarcusPreviewCache *marcus_preview_cache_for_content(const char *folder, const char *resources,
                                                    const char *archive, size_t file_limit);
void marcus_preview_cache_destroy(MarcusPreviewCache *);
const char *marcus_preview_cache_key(const MarcusPreviewCache *);

/* A cache miss leaves the reply unchanged. Cache publication is best effort. */
int marcus_preview_cache_load(const MarcusPreviewCache *, unsigned long chunk, MarcusPreviewReply *);
void marcus_preview_cache_store(const MarcusPreviewCache *, unsigned long chunk, const MarcusPreviewPacket *);

#ifdef __cplusplus
}
#endif
#endif
