/* Licensed under the MIT License. */
#ifndef MARCUS_MOVIE_STAGE_H
#define MARCUS_MOVIE_STAGE_H
#include "mm/movie_publish.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MARCUS_WORKING_MOVIE, MARCUS_WORKING_BOARD, MARCUS_WORKING_TIMING, MARCUS_WORKING_PREVIEW, MARCUS_WORKING_POSTER,
       MARCUS_WORKING_CONTENT };
typedef MMMovieStageResult MarcusStageReserve(void *, const char *directory, const char *leaf);

/* Only OK transfers ownership. A null stamp uses the platform clock. A leaf
 * override supplies a flat filename for a format selected by the caller. */
int marcus_stage_reserve(int kind, const char *stamp, const char *leaf_override, MarcusStageReserve *, void *context);

#ifdef __cplusplus
}
#endif
#endif
