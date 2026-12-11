#include "media_prepare.h"
#include "mm/file_diagnostics.h"
#include "mm/native_iso_diagnostics.h"
#include "mm/stock_iso_diagnostics.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

typedef struct MediaHost
{
    char *preferences;
    char *owned_error;
    const char *error;
} MediaHost;

static void remember_error(MediaHost *host, const char *error)
{
    if (!host->error)
        host->error = error;
}

static void remember_owned_error(MediaHost *host, char *error)
{
    if (host->error)
        free(error);
    else
    {
        host->owned_error = error;
        host->error = error ? error : mm_diagnostic_memory_error();
    }
}

static void file_error(void *context, MarcusMediaFileError operation, const char *path, int error)
{
    MediaHost *host = context;
    switch (operation)
    {
    case MARCUS_MEDIA_FILE_STATUS:
        remember_owned_error(host, mm_file_status_error(path, error));
        return;
    case MARCUS_MEDIA_FILE_CANONICAL:
        remember_owned_error(host, mm_file_canonical_error(path, error));
        return;
    case MARCUS_MEDIA_FILE_SIZE:
    case MARCUS_MEDIA_FILE_TIME:
        remember_owned_error(host, mm_file_metadata_error(path, error, operation == MARCUS_MEDIA_FILE_SIZE));
        return;
    }
    remember_error(host, "Cannot read Marcus media");
}

static const char *preference_directory(void *context)
{
    MediaHost *host = context;
    SDL_free(host->preferences);
    host->preferences = SDL_GetPrefPath("3DMMForever", "Marcus");
    if (!host->preferences)
        remember_error(host, "Cannot find the private Marcus media cache");
    return host->preferences;
}

static void base_error(void *context, const MMNativeIsoCacheRequest *request, MMNativeIsoCachePrepareResult result,
                       const MMNativeIsoCachePrepareFailure *failure)
{
    remember_owned_error(context, mm_native_iso_cache_error(request, result, failure));
}

static void scan_error(void *context, const char *directory, MMNativeScanOperation operation, const char *leaf,
                       int code)
{
    static const char *const operations[] = {
        "symlink_status", "directory_iterator::directory_iterator", "directory_iterator::operator++",
        "symlink_status", "encode filename"
    };
    char *joined = leaf ? mm_native_child_path_utf8(directory, leaf) : NULL;
    char *message = leaf && !joined ? NULL : mm_file_path_error(operations[operation], code, leaf ? joined : directory, NULL);
    free(joined);
    remember_owned_error(context, message);
}

static void path_error(void *context, MarcusMediaPackPathOperation operation, const char *path, int code)
{
#ifdef _WIN32
    static const char *const operations[] = {"canonical", "create_directory", "exists"};
#else
    static const char *const operations[] = {"canonical", "create_directory", "status"};
#endif
    remember_owned_error(context, mm_file_path_error(operations[operation], code, path, NULL));
}

static void import_iso_error(void *context, const MMStockIsoSource *source, const char *output,
                             MMStockIsoResult result, const MMStockIsoImportError *error)
{
    remember_owned_error(context, mm_stock_iso_error_message(source, output, result, error));
}

static void pack_message(MediaHost *host, const char *prefix, const MMStockExpansionDefinition *pack, const char *suffix)
{
    const char *parts[3];
    parts[0] = prefix;
    parts[1] = pack->label;
    parts[2] = suffix;
    remember_owned_error(host, mm_diagnostic_join(parts, 3));
}

static void installer_error(void *context, const MMStockExpansionDefinition *pack, const char *archive,
                            MarcusInstallerResult result, int size_error)
{
    MediaHost *host = context;
    switch (result)
    {
    case MARCUS_INSTALLER_OK:
        break;
    case MARCUS_INSTALLER_FILE_SIZE:
        remember_owned_error(host, mm_file_metadata_error(archive, size_error, 1));
        break;
    case MARCUS_INSTALLER_SIZE:
        remember_error(host, "The expansion ZIP is too large or empty");
        break;
    case MARCUS_INSTALLER_MEMORY:
        remember_error(host, mm_diagnostic_memory_error());
        break;
    case MARCUS_INSTALLER_READ:
        remember_error(host, "Cannot read the expansion ZIP");
        break;
    case MARCUS_INSTALLER_ZIP:
        remember_error(host, "Cannot open the expansion ZIP");
        break;
    case MARCUS_INSTALLER_MEMBER:
        remember_error(host, "The expansion ZIP is missing a valid installer payload");
        break;
    case MARCUS_INSTALLER_EXTRACT:
        remember_error(host, "Cannot read the installer payload from the expansion ZIP");
        break;
    case MARCUS_INSTALLER_FINISH:
        remember_error(host, "Cannot write the private installer payload");
        break;
    case MARCUS_INSTALLER_PROCESS_UNAVAILABLE:
        pack_message(host, "Install 7-Zip to read the ", pack, " ZIP");
        break;
    case MARCUS_INSTALLER_PROCESS_FAILED:
        pack_message(host, "7-Zip could not read the ", pack, " installer");
        break;
    }
}

static void pack_error(void *context, const MMStockExpansionDefinition *pack, MarcusMediaPackResult result, int error)
{
    MediaHost *host = context;
    switch (result)
    {
    case MARCUS_MEDIA_PACK_OK:
    case MARCUS_MEDIA_PACK_MEMORY:
    case MARCUS_MEDIA_PACK_HOST_ERROR:
        break;
    case MARCUS_MEDIA_PACK_NO_STAGE:
        remember_error(host, "Cannot create a private expansion staging directory");
        break;
    case MARCUS_MEDIA_PACK_INCOMPLETE:
        pack_message(host, "The selected ", pack, " media is missing expansion archives");
        break;
    case MARCUS_MEDIA_PACK_PUBLISH_ERROR:
    {
        char *native = mm_file_system_error("", error);
        const char *parts[4];
        parts[0] = "Cannot publish ";
        parts[1] = pack->label;
        parts[2] = " media: ";
        parts[3] = native;
        remember_owned_error(host, native ? mm_diagnostic_join(parts, 4) : NULL);
        free(native);
        break;
    }
    }
}

static int names_equal(const char *left, const char *right)
{
    return SDL_strcasecmp(left, right) == 0;
}

static const char *media_error(MarcusMediaResult result, const MediaHost *host)
{
    switch (result)
    {
    case MARCUS_MEDIA_READY:
    case MARCUS_MEDIA_SKIPPED:
        return NULL;
    case MARCUS_MEDIA_OPTION_CONFLICT:
        return "Select either --expansion-zip or both --nick-iso and --nick-fixups";
    case MARCUS_MEDIA_NEEDS_BASE:
        return "Select a base game with --iso";
    case MARCUS_MEDIA_HOST_ERROR:
        return host->error ? host->error : "Cannot prepare Marcus media";
    case MARCUS_MEDIA_PATH_LIMIT:
        return "A Marcus media path is too long";
    case MARCUS_MEDIA_MEMORY:
        return mm_diagnostic_memory_error();
    case MARCUS_MEDIA_MARK_ERROR:
        return "Cannot mark the VFS media root";
    }
    return "Cannot prepare Marcus media";
}

int marcus_prepare_media(const MarcusMediaOptions *options, const char *workspace,
                         char *resources, size_t resources_size, char *content, size_t content_size,
                         char *description, size_t description_size, char *error, size_t error_size)
{
    const char *executable = SDL_GetBasePath();
    MediaHost host = {0};
    MarcusMediaOutput output;
    MarcusMediaPackFiles packs = {NULL, scan_error, names_equal, import_iso_error, marcus_install_community_pack_sdl,
                                  installer_error, SDL_Delay, path_error};
    MarcusMediaServices services = {0};
    const char *message;
    int success;
    output.resources = resources;
    output.resources_size = resources_size;
    output.content = content;
    output.content_size = content_size;
    output.description = description;
    output.description_size = description_size;
    packs.context = &host;
    services.context = &host;
    services.beside = executable ? executable : "";
    services.workspace = workspace;
    services.cache_clock = mm_file_cache_clock();
    services.iso_clock = mm_native_iso_cache_clock();
    services.file_error = file_error;
    services.preference_directory = preference_directory;
    services.base_error = base_error;
    services.pack_files = &packs;
    services.prepare_pack = marcus_prepare_media_pack_files;
    services.pack_error = pack_error;
    message = media_error(marcus_prepare_media_inputs(options, &output, &services), &host);
    success = message == NULL;
    if (!success && error_size)
        SDL_strlcpy(error, message, error_size);
    free(host.owned_error);
    SDL_free(host.preferences);
    return success;
}
