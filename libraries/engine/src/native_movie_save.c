/* Licensed under the MIT License. */
#include "mm/native_movie_save.h"
#include "mm/movie_save.h"
#include "mm/native_stage.h"
#include "mm/string_wire.h"
#include <stdlib.h>
#include <string.h>

typedef struct NativeMovieSaveStage
{
    MMNativeStage *directory;
    MMNativeFilename filename;
    MMFilenameValue name;
} NativeMovieSaveStage;

static void close_stage(void *context)
{
    NativeMovieSaveStage *stage = context;
    mm_native_stage_close(stage->directory);
    free(stage);
}

static int stage_path(void *context, const MMBlockFileServices *files, void *target, MMMovieSavePath *out)
{
    const MMNativeMovieSavePaths *paths = context;
    const MMFilenameValue *destination = target;
    NativeMovieSaveStage *stage = malloc(sizeof(*stage));
    MMNativePathChar native[MM_STRING_MAX + 1];
    int status;
    if (!stage)
        return 0;
    stage->directory = mm_native_stage_open_movie(files, mm_native_filename_path(destination),
                                                 native, MM_STRING_MAX + 1, &status);
    stage->name = mm_native_filename_view(&stage->filename);
    if (!stage->directory ||
        !mm_native_filename_build(&stage->name, native, destination ? destination->state->type : paths->temporary_type))
    {
        close_stage(stage);
        return 0;
    }
    out->name = &stage->name;
    out->owner = stage;
    out->release = close_stage;
    return 1;
}

static int path_read_only(void *context, void *path)
{
    MMNativePathInfo info;
    (void)context;
    return mm_native_path_info(mm_native_filename_path(path), &info) == MM_NATIVE_FOUND && info.read_only;
}

static void copy_filename(void *context, void *output, const void *input)
{
    (void)context;
    mm_filename_owned_copy(output, input, 1, NULL);
}

static int vmm_filename(const MMFilenameValue *name)
{
    return name && name->state && name->state->type == MM_SAVE_BUNDLE;
}

static int is_vmm(void *path)
{
    return vmm_filename(path);
}

MMNativeMovieSaveNameStatus mm_native_movie_save_names(const MMFilenameValue *working,
    const MMFilenameValue *destination, MMNativeMovieSaveNames *out)
{
    MMNativeMovieSaveNames names = {0};
    if (!working || !vmm_filename(destination))
        return MM_NATIVE_MOVIE_SAVE_NEEDS_VMM;
    if (!mm_native_filename_utf8(working, names.working, sizeof(names.working)) ||
        !mm_native_filename_utf8(destination, names.destination, sizeof(names.destination)))
        return MM_NATIVE_MOVIE_SAVE_INVALID_NAME;
    *out = names;
    return MM_NATIVE_MOVIE_SAVE_NAMES_OK;
}

void mm_native_movie_save_bind_paths(MMNativeMovieSavePaths *paths, MMNativeFilename *container,
                                     MMI32 temporary_type, MMMovieSaveServices *services)
{
    memset(&paths->archive_scratch, 0, sizeof(paths->archive_scratch));
    paths->scratch = mm_native_filename_view(&paths->archive_scratch);
    paths->container = mm_native_filename_view(container);
    paths->temporary_type = temporary_type;
    services->stage_context = paths;
    services->stage_path = stage_path;
    services->archive_scratch = &paths->scratch;
    services->read_only = path_read_only;
    services->container_name = &paths->container;
    services->copy_filename = copy_filename;
    services->is_vmm = is_vmm;
}
