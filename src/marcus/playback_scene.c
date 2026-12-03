#include "playback_scene.h"
#include <limits.h>

int marcus_playback_scene_timing_range(const MarcusScene *scene, MMMovieTimingRange *range)
{
#if ULONG_MAX > 0xffffffffUL
    if (scene->chunk > 0xffffffffUL || scene->first_frame < (-2147483647L - 1) ||
        scene->first_frame > 2147483647L || scene->last_frame < (-2147483647L - 1) ||
        scene->last_frame > 2147483647L)
        return 0;
#endif
    range->chunk = (MMU32)scene->chunk;
    range->first = (MMI32)scene->first_frame;
    range->last = (MMI32)scene->last_frame;
    return 1;
}
