#ifndef MM_ENGINE_KIDSPACE_VIDEO_H
#define MM_ENGINE_KIDSPACE_VIDEO_H
#include "pixel_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMResourceCache;
struct MMStringWire;

enum MMKidspaceVideoStatus
{
    MM_KIDSPACE_VIDEO_BAD_NAME = -1,
    MM_KIDSPACE_VIDEO_UNAVAILABLE = 0,
    MM_KIDSPACE_VIDEO_READY = 1
};

typedef struct MMKidspaceVideo
{
    void *player;
    MMI32 width, height;
    int windowed;
    MMI32 suspend_depth;
    int play_on_resume;
} MMKidspaceVideo;

typedef struct MMKidspaceVideoServices
{
    void *context;
    int (*find_file)(void *context);
    void *(*open)(void *context, int windowed);
    int (*size)(void *context, void *player, MMI32 *width, MMI32 *height);
    void (*release)(void *context, void *player);
} MMKidspaceVideoServices;

/* Decode into the caller's counted filename before finding the file.
 * The cache lends its payload only during decoding. On success the caller
 * receives an owned player. A failed load leaves the result intact. */
enum MMKidspaceVideoStatus mm_kidspace_video_load(struct MMResourceCache *, MMU32 type, MMU32 number,
                                                const struct MMStringWire *filename,
                                                const MMKidspaceVideoServices *, MMKidspaceVideo *);

typedef struct MMKidspaceVideoPlaybackServices
{
    /* Negative results report a host error. Size, stop and window publish
     * positive results on success. Playing and play also report false. */
    int (*size)(void *context, void *player, MMI32 *width, MMI32 *height);
    int (*playing)(void *context, void *player);
    int (*play)(void *context, void *player, const MMPixelRect *);
    int (*stop)(void *context, void *player);
    int (*window)(void *context, void *player, const MMPixelRect *);
    void (*release)(void *context, void *player);
} MMKidspaceVideoPlaybackServices;

/* Zero restores the live player's natural size on that axis. */
int mm_kidspace_video_resize(MMKidspaceVideo *, MMI32 width, MMI32 height,
                             const MMKidspaceVideoPlaybackServices *, void *context);
void mm_kidspace_video_bounds(const MMKidspaceVideo *, MMPixelRect *);
int mm_kidspace_video_hit(const MMKidspaceVideo *, MMI32 x, MMI32 y);
int mm_kidspace_video_playing(const MMKidspaceVideo *, const MMKidspaceVideoPlaybackServices *, void *context);
int mm_kidspace_video_play(const MMKidspaceVideo *, const MMKidspaceVideoPlaybackServices *, void *context);
/* Stop on the first suspension and hide windowed players. Restart on the
 * resume that returns the balance to zero if playback was active. */
int mm_kidspace_video_suspend(MMKidspaceVideo *, const MMKidspaceVideoPlaybackServices *, void *context);
int mm_kidspace_video_resume(MMKidspaceVideo *, const MMKidspaceVideoPlaybackServices *, void *context);
void mm_kidspace_video_dispose(MMKidspaceVideo *, const MMKidspaceVideoPlaybackServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
