#ifndef MM_ENGINE_KIDSPACE_VIDEO_H
#define MM_ENGINE_KIDSPACE_VIDEO_H
#include "types.h"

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

#ifdef __cplusplus
}
#endif
#endif
