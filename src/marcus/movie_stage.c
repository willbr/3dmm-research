/* Licensed under the MIT License. */
#include "movie_stage.h"
#include <SDL3/SDL.h>

int marcus_stage_reserve(int kind, const char *stamp, const char *leaf_override, MarcusStageReserve *reserve,
                         void *context)
{
    const char *prefix = "marcus-edit-", *leaf = "movie.3mm";
    char directory[64], clock_stamp[32];
    int attempt, length;
    MMMovieStageResult result;

    if (kind == MARCUS_WORKING_BOARD)
    {
        prefix = "marcus-board-";
        leaf = "background.3cn";
    }
    else if (kind == MARCUS_WORKING_TIMING)
    {
        prefix = "marcus-timing-";
        leaf = "timing.bin";
    }
    else if (kind == MARCUS_WORKING_PREVIEW)
    {
        prefix = "marcus-preview-";
        leaf = "scene.bin";
    }
    else if (kind == MARCUS_WORKING_POSTER)
        prefix = "marcus-movie-";
    else if (kind == MARCUS_WORKING_CONTENT)
        prefix = "marcus-content-";

    if (!stamp)
    {
        length = SDL_snprintf(clock_stamp, sizeof(clock_stamp), "%" SDL_PRIu64, SDL_GetPerformanceCounter());
        if (length < 0 || (size_t)length >= sizeof(clock_stamp))
            return 0;
        stamp = clock_stamp;
    }
    if (leaf_override)
        leaf = leaf_override;
    for (attempt = 0; attempt < 100; ++attempt)
    {
        length = SDL_snprintf(directory, sizeof(directory), "%s%s-%d", prefix, stamp, attempt);
        if (length < 0 || (size_t)length >= sizeof(directory))
            return 0;
        result = reserve(context, directory, leaf);
        if (result != MM_MOVIE_STAGE_COLLISION)
            return result == MM_MOVIE_STAGE_OK;
    }
    return 0;
}
