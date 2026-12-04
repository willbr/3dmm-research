#include "mm/native_movie_publish.h"
#include "mm/native_files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct MovieStage
{
    const char *destination;
    char *directory, *candidate, *inner;
    size_t parent_bytes;
    MMU32 stamp;
    unsigned attempt;
    void *context;
    int (*write)(void *, const char *, const char *);
} MovieStage;

/* The leaf components are ASCII and the unchanged prefix belongs to the
 * destination. Reserve the directory exclusively before any writer uses it. */
static MMMovieStageResult reserve(void *context)
{
    MovieStage *stage = context;
    int status;
    sprintf(stage->directory + stage->parent_bytes, ".3dmm-save-%08lx-%02u",
            (unsigned long)stage->stamp, stage->attempt++);
    status = mm_native_directory_create_exclusive_utf8(stage->directory);
    if (status != MM_NATIVE_DIRECTORY_CREATED)
        return status == MM_NATIVE_DIRECTORY_EXISTS ? MM_MOVIE_STAGE_COLLISION : MM_MOVIE_STAGE_ERROR;
    sprintf(stage->candidate, "%s%cmovie.tmp", stage->directory, mm_native_separator());
    sprintf(stage->inner, "%s%cmovie.3mm", stage->directory, mm_native_separator());
    return MM_MOVIE_STAGE_OK;
}

static int write(void *context)
{
    MovieStage *stage = context;
    return stage->write(stage->context, stage->candidate, stage->inner);
}

static int replace(void *context)
{
    const MovieStage *stage = context;
    return mm_native_path_replace_utf8(stage->candidate, stage->destination);
}

static void discard(void *context)
{
    const MovieStage *stage = context;
    mm_native_path_delete_utf8(stage->candidate);
    mm_native_path_delete_utf8(stage->inner);
    mm_native_directory_remove_utf8(stage->directory);
}

MMMoviePublishResult mm_native_movie_publish_utf8(const char *destination, void *context,
    int (*write_candidate)(void *, const char *, const char *))
{
    MovieStage stage = {0};
    MMMoviePublishServices services = {NULL, reserve, write, replace, discard};
    const char *p;
    char *paths;
    size_t capacity;
    MMMoviePublishResult result;
    if (!destination || !*destination || !write_candidate)
        return MM_MOVIE_PUBLISH_STAGE_FAILED;
    for (p = destination; *p; ++p)
        if (mm_native_is_separator(*p))
            stage.parent_bytes = (size_t)(p - destination) + 1;
#ifdef _WIN32
    if (!stage.parent_bytes && destination[0] && destination[1] == ':')
        stage.parent_bytes = 2;
#endif
    if (stage.parent_bytes > (size_t)-1 / 3 - sizeof(".3dmm-save-00000000-00/movie.3mm"))
        return MM_MOVIE_PUBLISH_STAGE_FAILED;
    capacity = stage.parent_bytes + sizeof(".3dmm-save-00000000-00/movie.3mm");
    paths = malloc(3 * capacity);
    if (!paths)
        return MM_MOVIE_PUBLISH_STAGE_FAILED;
    stage.directory = paths;
    stage.candidate = paths + capacity;
    stage.inner = paths + 2 * capacity;
    memcpy(stage.directory, destination, stage.parent_bytes);
    stage.destination = destination;
    stage.stamp = (MMU32)time(NULL) ^ (MMU32)clock();
    stage.context = context;
    stage.write = write_candidate;
    services.context = &stage;
    result = mm_movie_publish_save(&services);
    free(paths);
    return result;
}
