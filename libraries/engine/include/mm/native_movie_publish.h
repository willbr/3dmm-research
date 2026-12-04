#ifndef MM_ENGINE_NATIVE_MOVIE_PUBLISH_H
#define MM_ENGINE_NATIVE_MOVIE_PUBLISH_H

#include "movie_publish.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The callback can write the candidate and an optional inner movie in the
 * same private directory. It must close both before returning. The publisher
 * replaces the destination only after a successful write and removes both
 * staging paths on exit. Paths are UTF-8. */
MMMoviePublishResult mm_native_movie_publish_utf8(const char *destination, void *,
    int (*write)(void *, const char *candidate, const char *inner_movie));

#ifdef __cplusplus
}
#endif
#endif
