/* Licensed under the MIT License. */
#ifndef MM_ENGINE_PIXEL_ACCESS_H
#define MM_ENGINE_PIXEL_ACCESS_H
#include "pixel_storage.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMPixelAccess
{
    MMI32 locks;
    MMU32 draw_epoch;
} MMPixelAccess;

typedef void (*MMPixelFlush)(void);

/* A zeroed port starts unlocked with no pending draw. A rejected operation
 * leaves the count intact so the host can report the diagnostic. */
int mm_pixel_access_lock(MMPixelAccess *);
int mm_pixel_access_unlock(MMPixelAccess *);

/* The host starts its queue epoch at one and advances it after each flush. */
void mm_pixel_access_before_cpu(const MMPixelAccess *, MMU32 epoch, int unconditional, MMPixelFlush);

/* Mirror storage is borrowed from the native backend and spans the entire
 * buffer, including row padding. A null mirror or an empty owner has no copy. */
void mm_pixel_mirror_upload(const MMPixelBuffer *, void *mirror, MMPixelFlush);
void mm_pixel_mirror_read(const MMPixelBuffer *, const void *mirror);

/* Drain and import an owned port's mirror. A borrowed port records the
 * queued draw unless the host requests an immediate diagnostic flush. */
void mm_pixel_access_finish_draw(MMPixelAccess *, MMU32 epoch, int unconditional,
                                 const MMPixelBuffer *owner, const void *mirror, MMPixelFlush);

#ifdef __cplusplus
}
#endif
#endif
