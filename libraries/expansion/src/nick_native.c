/* Licensed under the MIT License. */
#include "nick_native_paths.h"
#include "mm/native_archive_file.h"
#include "mm/native_path.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

MMPrivateArchiveProfile mm_nick_native_profile(void)
{
#ifdef MAC
    const int mac = 1;
#else
    const int mac = 0;
#endif
#ifdef CHUNK_BIG_INDEX
    const int expanded = 1;
#else
    const int expanded = 0;
#endif
#ifdef DEBUG
    const int trash_unused = 1;
#else
    const int trash_unused = 0;
#endif
    /* Canonical labels are narrow on both ANSI and Unicode builds. */
    return mm_native_archive_platform_profile(mac, 0, expanded, trash_unused);
}

static char *archive_path(const MMNickNativePaths *paths, MMNickPathKind kind, const char *name)
{
    switch (kind)
    {
    case MM_NICK_DISC_PATH:
    case MM_NICK_PACK_PATH:
        return mm_stock_path_utf8(paths->source, name);
    case MM_NICK_BASE_PATH:
        return mm_stock_path_utf8("", paths->secondary);
    case MM_NICK_OUTPUT_PATH:
        return mm_stock_path_utf8(paths->output, name);
    case MM_NICK_REFERENCE_PATH:
        return mm_stock_path_utf8(paths->secondary, name);
    case MM_NICK_NO_PATH:
    case MM_NICK_DISC_LEAF:
        break;
    }
    return mm_stock_path_utf8("", name);
}

static void set_error(MMNickNativeError *error, MMNickNativeResult result, char *path, int native_error)
{
    if (error->result != MM_NICK_NATIVE_OK)
    {
        free(path);
        return;
    }
    error->result = result;
    error->path = path;
    error->native_error = native_error;
}

static int has_disc_file(void *context, const char *name)
{
    MMNickNativePaths *paths = context;
    char *path = archive_path(paths, MM_NICK_DISC_PATH, name);
    int error, status;
    if (!path)
    {
        set_error(paths->error, MM_NICK_NATIVE_MEMORY, NULL, 0);
        return 0;
    }
    status = mm_native_path_is_regular_utf8(path, &error);
    if (status < 0)
        set_error(paths->error, MM_NICK_NATIVE_STATUS, path, error);
    else
        free(path);
    return status > 0;
}

static MMPrivateArchive *open_absolute(MMNickNativeError *issue, char *path, int mode,
                                      const MMPrivateArchiveProfile *profile)
{
    char *absolute, *legacy;
    MMPrivateArchive *file = NULL;
    int error;
#ifdef _WIN32
    if (!*path)
    {
        /* On Windows the legacy absolute-path operation leaves an empty path empty. */
        free(path);
        return NULL;
    }
#endif
    absolute = mm_native_absolute_path_utf8_result(path, &error);
    if (!absolute)
    {
        set_error(issue, MM_NICK_NATIVE_ABSOLUTE, path, error);
        return NULL;
    }
    free(path);
    legacy = mm_native_legacy_path_utf8(absolute, &error);
    if (!legacy)
        set_error(issue, MM_NICK_NATIVE_ENCODING, NULL, error);
    else if (strlen(legacy) > MM_STRING_MAX)
        set_error(issue, MM_NICK_NATIVE_PATH_LIMIT, NULL, 0);
    else
    {
#ifdef UNICODE
        file = mm_native_private_archive_open_utf8(absolute, mode, profile);
#else
        file = mm_native_private_archive_open(legacy, mode, profile);
#endif
    }
    free(legacy);
    free(absolute);
    return file;
}

static MMPrivateArchive *open_archive(void *context, MMNickPathKind kind, const char *name,
                                     const MMPrivateArchiveProfile *profile)
{
    MMNickNativePaths *paths = context;
    const int writing = kind == MM_NICK_OUTPUT_PATH;
    char *path = archive_path(paths, kind, name);
    int status, error;
    if (!path)
    {
        set_error(paths->error, MM_NICK_NATIVE_MEMORY, NULL, 0);
        return NULL;
    }
    if (writing)
    {
        status = mm_native_path_exists_utf8(path, &error);
        if (status)
        {
            set_error(paths->error, status < 0 ? MM_NICK_NATIVE_STATUS : MM_NICK_NATIVE_OUTPUT_EXISTS, path, error);
            return NULL;
        }
    }
    return open_absolute(paths->error, path, writing ? MM_PRIVATE_ARCHIVE_CREATE : MM_PRIVATE_ARCHIVE_READ, profile);
}

MMNickReconstructionHost mm_nick_native_host(MMNickNativePaths *paths)
{
    MMNickReconstructionHost host = {NULL, has_disc_file, open_archive};
    host.context = paths;
    return host;
}

void mm_nick_native_capture_error(MMNickNativePaths *paths, const MMNickReconstructionError *issue)
{
    char *path = NULL;
    if (paths->error->result != MM_NICK_NATIVE_OK)
        return;
    if (issue->path != MM_NICK_NO_PATH)
    {
        path = archive_path(paths, issue->path, issue->name);
        if (!path)
        {
            set_error(paths->error, MM_NICK_NATIVE_MEMORY, NULL, 0);
            return;
        }
    }
    set_error(paths->error, MM_NICK_NATIVE_RECONSTRUCTION, path, 0);
    paths->error->message = issue->message;
}

static int validate_narrow_path(const char *path, MMNickNativeError *error)
{
#ifdef _WIN32
    char *legacy;
    int native_error;
    if (!*path)
        return 1;
    legacy = mm_native_legacy_path_utf8(path, &native_error);
    if (!legacy)
    {
        set_error(error, MM_NICK_NATIVE_ENCODING, NULL, native_error);
        return 0;
    }
    free(legacy);
#else
    (void)path;
    (void)error;
#endif
    return 1;
}

static void init_paths(MMNickNativePaths *paths, const char *source, const char *base, const char *output,
                       MMNickNativeError *error)
{
    memset(error, 0, sizeof(*error));
    paths->source = source;
    paths->secondary = base;
    paths->output = output;
    paths->error = error;
}

static int check_output_directory(const char *output, const char *occupied, MMNickNativeError *error)
{
    int native_error, scanning;
    const int stage = mm_native_directory_is_empty_utf8(output, &native_error, &scanning);
    if (stage > 0)
        return 1;
    if (!stage)
    {
        set_error(error, MM_NICK_NATIVE_STAGE_OCCUPIED, NULL, 0);
        error->message = occupied;
    }
    else
    {
        char *path = mm_stock_path_utf8("", output);
        if (!path)
            set_error(error, MM_NICK_NATIVE_MEMORY, NULL, 0);
        else
            set_error(error, scanning ? MM_NICK_NATIVE_STAGE_SCAN : MM_NICK_NATIVE_STATUS, path, native_error);
    }
    return 0;
}

int mm_nick_native_convert_utf8(const char *source, const char *base, const char *output,
                              MMNickReconstructionStats *stats, MMNickNativeError *error)
{
    MMNickNativePaths paths;
    MMNickReconstructionHost host;
    MMPrivateArchiveProfile profile;
    MMNickReconstructionStats scratch;
    MMNickReconstructionError issue;
    init_paths(&paths, source, base, output, error);
    if (!stats)
        stats = &scratch;
    memset(stats, 0, sizeof(*stats));
    if (!validate_narrow_path(source, error) || !validate_narrow_path(base, error) ||
        !validate_narrow_path(output, error) ||
        !check_output_directory(output, "Conversion output must be an existing empty directory", error))
        return 0;
    host = mm_nick_native_host(&paths);
    profile = mm_nick_native_profile();
    if (mm_nick_reconstruct(&host, &profile, stats, &issue))
        return 1;
    mm_nick_native_capture_error(&paths, &issue);
    return 0;
}

int mm_nick_native_stream_state_utf8(const char *source, MMNickStateSink write, void *context,
                                    MMNickNativeError *error)
{
    MMNickNativePaths paths;
    MMNickReconstructionHost host;
    MMPrivateArchiveProfile profile;
    MMNickReconstructionError issue;
    init_paths(&paths, source, "", "", error);
    if (!validate_narrow_path(source, error))
        return 0;
    host = mm_nick_native_host(&paths);
    profile = mm_nick_native_profile();
    if (mm_nick_write_state(&host, &profile, write, context, &issue))
        return 1;
    mm_nick_native_capture_error(&paths, &issue);
    return 0;
}

typedef struct MMNickImageExport
{
    const char *directory;
    MMNickImageVisitor visit;
    void *context;
    MMNickNativeError *error;
} MMNickImageExport;

static int write_image(void *context, const char *name, const void *bytes, MMU32 length)
{
    MMNickNativePaths *paths = context;
    char *path = mm_stock_path_utf8(paths->output, name);
    int done;
    if (!path)
    {
        set_error(paths->error, MM_NICK_NATIVE_MEMORY, NULL, 0);
        return 0;
    }
    done = mm_stock_write_path_utf8(path, bytes, length);
    free(path);
    return done;
}

static int visit_image(void *context, const char *name)
{
    MMNickImageExport *output = context;
    return validate_narrow_path(name, output->error) && output->visit(output->context, name);
}

static void image_scan_error(void *context, MMNativeScanOperation operation, const char *leaf, int native_error)
{
    MMNickImageExport *output = context;
    char *path;
    (void)leaf;
    if (operation == MM_NATIVE_SCAN_NAME)
    {
        set_error(output->error, MM_NICK_NATIVE_ENCODING, NULL, native_error);
        return;
    }
    path = mm_stock_path_utf8("", output->directory);
    if (!path)
        set_error(output->error, MM_NICK_NATIVE_MEMORY, NULL, 0);
    else
        set_error(output->error, operation == MM_NATIVE_SCAN_NEXT ? MM_NICK_NATIVE_LIST_NEXT : MM_NICK_NATIVE_LIST_OPEN,
                  path, native_error);
}

int mm_nick_native_export_images_utf8(const char *source, const char *output, MMNickImageVisitor visit,
                                     void *context, MMNickNativeError *error)
{
    MMNickNativePaths paths;
    MMNickReconstructionHost host;
    MMPrivateArchiveProfile profile;
    MMNickReconstructionError issue;
    MMNickImageExport exported;
    int result;
    init_paths(&paths, source, "", output, error);
    if (!validate_narrow_path(source, error) || !validate_narrow_path(output, error) ||
        !check_output_directory(output, "Output must be an existing empty directory", error))
        return -1;
    host = mm_nick_native_host(&paths);
    profile = mm_nick_native_profile();
    if (!mm_nick_export_images(&host, &profile, write_image, &paths, &issue))
    {
        mm_nick_native_capture_error(&paths, &issue);
        return -1;
    }
    if (!visit)
        return 1;
    exported.directory = output;
    exported.visit = visit;
    exported.context = context;
    exported.error = error;
    result = mm_native_visit_entries_utf8(output, visit_image, image_scan_error, &exported);
    return error->result == MM_NICK_NATIVE_OK ? result : -1;
}
