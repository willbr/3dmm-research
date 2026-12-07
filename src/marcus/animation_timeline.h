#ifndef MARCUS_ANIMATION_TIMELINE_H
#define MARCUS_ANIMATION_TIMELINE_H

#include "player.h"
#include "mm/collection_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewFrameTimeline;

typedef struct MarcusAnimationCache
{
    MMCollectionStorage storage;
    MMU32 count;
} MarcusAnimationCache;

typedef struct MarcusAnimationError { char message[1024]; } MarcusAnimationError;
typedef int MarcusAnimationRead(void *, int object, struct MMPreviewFrameTimeline **, MarcusAnimationError *);
enum { MARCUS_ANIMATION_CACHE_MEMORY = -6 };

void marcus_animation_cache_init(MarcusAnimationCache *);
void marcus_animation_cache_clear(MarcusAnimationCache *);
void marcus_animation_cache_dispose(MarcusAnimationCache *);
/* Borrow the snapshot and diagnostics until the cache is cleared. Evaluation
 * results are cached by object. Text and cache allocation errors are retried. */
int marcus_animation_cache_get(MarcusAnimationCache *, int object, void *, MarcusAnimationRead *,
                               const struct MMPreviewFrameTimeline **, const char **message);
void marcus_animation_rows_info(const struct MMPreviewFrameTimeline *, MarcusAnimationInfo *);
int marcus_animation_rows_span(const struct MMPreviewFrameTimeline *, int index, MarcusActionSpan *);
int marcus_animation_rows_event(const struct MMPreviewFrameTimeline *, int index, MarcusAnimationEvent *);

#ifdef __cplusplus
}
#endif
#endif
