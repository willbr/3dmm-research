/* Licensed under the MIT License. */
#include "mm/native_content.h"
#include "mm/native_iso_discovery.h"
#include "mm/string_value.h"
#include <stdlib.h>
#include <string.h>

int mm_native_iso_set_request(MMNativeIsoStartup *startup, const void *path, size_t length, unsigned unit)
{
    const size_t max_size = (size_t)-1;
    char *copy = NULL;
    if (length)
    {
        if (!path || (unit != 1 && unit != 2) || length >= max_size / unit)
            return 0;
        copy = malloc((length + 1) * unit);
        if (!copy)
            return 0;
        memcpy(copy, path, length * unit);
        memset(copy + length * unit, 0, unit);
    }
    free(startup->command_line);
    startup->command_line = copy;
    startup->command_unit = copy ? unit : 0;
    return 1;
}

int mm_native_iso_has_request(const MMNativeIsoStartup *startup, MMSourceIsoEnvironment *environment, void *context)
{
    return mm_source_select_iso_input(startup->command_line != NULL, 0, environment, context).kind !=
           MM_SOURCE_ISO_INPUT_NONE;
}

void mm_native_iso_startup_clear(MMNativeIsoStartup *startup)
{
    mm_native_iso_set_request(startup, NULL, 0, 0);
    mm_native_iso_cache_prepared_clear(&startup->published);
}

static MMNativeIsoBootstrapResult discover_iso_path(const MMNativeIsoBootstrap *host, char **image)
{
    const char *executable = host->directory(host->context, MM_NATIVE_ISO_EXECUTABLE_DIRECTORY);
    const char *current = host->directory(host->context, MM_NATIVE_ISO_WORKING_DIRECTORY);
    if (!current)
        return MM_NATIVE_ISO_BOOTSTRAP_WORKING_DIRECTORY;
    switch (mm_native_discover_iso(executable, current, image))
    {
    case MM_SOURCE_ISO_NONE: return MM_NATIVE_ISO_BOOTSTRAP_NONE;
    case MM_SOURCE_ISO_FOUND: return MM_NATIVE_ISO_BOOTSTRAP_READY;
    case MM_SOURCE_ISO_AMBIGUOUS: return MM_NATIVE_ISO_BOOTSTRAP_AMBIGUOUS;
    case MM_SOURCE_ISO_ERROR: return MM_NATIVE_ISO_BOOTSTRAP_DISCOVERY;
    }
    return MM_NATIVE_ISO_BOOTSTRAP_DISCOVERY;
}

static MMNativeIsoBootstrapResult select_iso_path(const MMNativeIsoStartup *startup, const MMNativeIsoBootstrap *host,
                                                  int automatic, char **image, int *native_error)
{
    const MMSourceIsoInput input =
        mm_source_select_iso_input(startup->command_line != NULL, automatic, host->environment, host->context);
    switch (input.kind)
    {
    case MM_SOURCE_ISO_INPUT_NONE:
        return MM_NATIVE_ISO_BOOTSTRAP_NONE;
    case MM_SOURCE_ISO_INPUT_COMMAND_LINE:
        *image = mm_native_path_to_utf8(startup->command_line, startup->command_unit, native_error);
        if (!*image)
            return MM_NATIVE_ISO_BOOTSTRAP_ENCODING;
        return **image ? MM_NATIVE_ISO_BOOTSTRAP_READY : MM_NATIVE_ISO_BOOTSTRAP_NONE;
    case MM_SOURCE_ISO_INPUT_ENVIRONMENT:
        *image = mm_native_child_path_utf8("", input.environment_path);
        return *image ? MM_NATIVE_ISO_BOOTSTRAP_READY : MM_NATIVE_ISO_BOOTSTRAP_MEMORY;
    case MM_SOURCE_ISO_INPUT_DISCOVERY:
        return discover_iso_path(host, image);
    }
    return MM_NATIVE_ISO_BOOTSTRAP_NONE;
}

static MMNativeIsoBootstrapResult select_iso_cache(const MMNativeIsoBootstrap *host, char **cache)
{
    const char *configured = host->environment(host->context, "THREEDMM_CACHE_DIR");
    if (configured && *configured)
    {
        if (!mm_native_path_is_absolute_utf8(configured))
            return MM_NATIVE_ISO_BOOTSTRAP_CACHE_OVERRIDE;
        *cache = mm_native_child_path_utf8("", configured);
    }
    else
    {
        const char *preferences = host->directory(host->context, MM_NATIVE_ISO_PREFERENCE_DIRECTORY);
        if (!preferences)
            return MM_NATIVE_ISO_BOOTSTRAP_PREFERENCE_DIRECTORY;
        *cache = mm_native_child_path_utf8(preferences, "iso-cache");
    }
    return *cache ? MM_NATIVE_ISO_BOOTSTRAP_READY : MM_NATIVE_ISO_BOOTSTRAP_MEMORY;
}

static MMNativeIsoBootstrapResult prepare_iso_cache(const MMNativeIsoBootstrap *host, const char *image,
                                                    const char *cache, MMNativeIsoCachePrepared *prepared)
{
    MMNativeIsoCacheRequest request = {0};
    MMNativeIsoCachePrepareFailure failure;
    MMNativeIsoCachePrepareResult result;
    request.image = image;
    request.parent = cache;
    request.file_clock = host->file_clock;
    request.reject_empty_image = host->file_clock == MM_FILE_CLOCK_GNU_NANOSECONDS;
    if (host->supplements && !host->supplements(host->context, &request.supplements, &request.supplement_count))
        return MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR;
    result = host->prepare ? host->prepare(host->context, &request, prepared, &failure)
                           : mm_native_iso_cache_prepare(&request, prepared, &failure);
    if (result != MM_NATIVE_ISO_CACHE_PREPARED)
        host->prepare_error(host->context, &request, result, &failure);
    free(failure.source);
    free(failure.output.path);
    return result == MM_NATIVE_ISO_CACHE_PREPARED ? MM_NATIVE_ISO_BOOTSTRAP_READY : MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR;
}

static MMNativeIsoBootstrapResult configure_iso_asset(const MMNativeIsoBootstrap *host, const char *product,
                                                       const char *variable, const char *relative_path)
{
    MMNativeIsoBootstrapResult result = MM_NATIVE_ISO_BOOTSTRAP_READY;
    const char *configured = host->environment(host->context, variable);
    MMFilePathResult asset;
    char *path = NULL;
    int error;
    if (configured && *configured)
        return result;
    asset = mm_native_iso_cache_asset_path(product, relative_path, &path, &error);
    if (asset == MM_FILE_PATH_MEMORY)
        return MM_NATIVE_ISO_BOOTSTRAP_MEMORY;
    if (asset == MM_FILE_PATH_STATUS_ERROR)
    {
        host->asset_error(host->context, path, error);
        result = MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR;
    }
    else if (asset == MM_FILE_PATH_FOUND && !host->set_asset(host->context, variable, path))
        result = MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR;
    free(path);
    return result;
}

static MMNativeIsoBootstrapResult publish_iso(const MMNativeIsoBootstrap *host, MMNativeIsoCachePrepared *prepared,
                                              MMNativeIsoCachePrepared *published, const MMStringValue *output)
{
    unsigned short root_buffer[MM_STOCK_CONTENT_ROOT_LIMIT + 2];
    MMStringValue root = {NULL, 0, NULL, NULL};
    MMNativeContentRootResult converted;
    MMNativeIsoBootstrapResult result;
    if (!output || !output->buffer)
        return MM_NATIVE_ISO_BOOTSTRAP_ROOT_INVALID;
    root.buffer = root_buffer;
    root.unit = output->unit;
    converted = mm_native_content_root_utf8(prepared->product, &root);
    if (converted == MM_NATIVE_CONTENT_ROOT_ENCODING)
        return MM_NATIVE_ISO_BOOTSTRAP_ROOT_ENCODING;
    if (converted != MM_NATIVE_CONTENT_ROOT_READY)
        return MM_NATIVE_ISO_BOOTSTRAP_ROOT_INVALID;
    result = configure_iso_asset(host, prepared->product, "KAUAI_SOUNDFONT", "assets/GeneralUserGS.sf2");
    if (result == MM_NATIVE_ISO_BOOTSTRAP_READY)
        result = configure_iso_asset(host, prepared->product, "KAUAI_FONT_PATH", "fonts");
    if (result == MM_NATIVE_ISO_BOOTSTRAP_READY)
    {
        const MMNativeIsoCachePrepared previous = *published;
        *published = *prepared;
        *prepared = previous;
        mm_string_value_copy(output, root.buffer);
    }
    return result;
}

MMNativeIsoStatus mm_native_iso_status(const MMNativeIsoStartup *startup)
{
    const MMNativeIsoCachePrepared *published = &startup->published;
    MMNativeIsoStatus view;
    view.image = published->source ? published->source : "";
    view.root = published->product ? published->product : "";
    view.used = published->product != NULL;
    view.reused = published->reused != 0;
    return view;
}

MMNativeIsoBootstrapResult mm_native_bootstrap_iso(MMNativeIsoStartup *startup, int automatic,
                                                   const MMNativeIsoBootstrap *host, const MMStringValue *output,
                                                   int *native_error)
{
    MMNativeIsoCachePrepared prepared = {0};
    char *image = NULL, *cache = NULL;
    MMNativeIsoBootstrapResult result;
    if (native_error)
        *native_error = 0;
    result = select_iso_path(startup, host, automatic, &image, native_error);
    if (result == MM_NATIVE_ISO_BOOTSTRAP_READY)
    {
        result = select_iso_cache(host, &cache);
        if (result == MM_NATIVE_ISO_BOOTSTRAP_READY)
            result = prepare_iso_cache(host, image, cache, &prepared);
    }
    free(cache);
    free(image);
    if (result == MM_NATIVE_ISO_BOOTSTRAP_READY)
        result = publish_iso(host, &prepared, &startup->published, output);
    mm_native_iso_cache_prepared_clear(&prepared);
    return result;
}
