/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_iso.h"
#include "embedded_midi.h"
#include "mm/file_diagnostics.h"
#include "mm/native_content.h"
#include "mm/native_iso_diagnostics.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct StudioIsoBootstrap
{
    char *directory;
    MMIsoCacheSupplement supplements[STUDIO_ISO_ASSET_CAPACITY];
} StudioIsoBootstrap;

static MMNativeIsoStartup startup;
static int cleanup_registered;

static void clear_startup(void)
{
    mm_native_iso_startup_clear(&startup);
}

static int register_cleanup(void)
{
    if (!cleanup_registered)
        cleanup_registered = atexit(clear_startup) == 0;
    return cleanup_registered;
}

static const char *read_environment(void *context, const char *name)
{
    (void)context;
    return SDL_getenv(name);
}

static const char *read_directory(void *context, MMNativeIsoDirectory kind)
{
    StudioIsoBootstrap *host = context;
    if (kind == MM_NATIVE_ISO_EXECUTABLE_DIRECTORY)
        return SDL_GetBasePath();
    SDL_free(host->directory);
    host->directory = kind == MM_NATIVE_ISO_WORKING_DIRECTORY ? SDL_GetCurrentDirectory()
                                                              : SDL_GetPrefPath("3DMMForever", "Studio");
    return host->directory;
}

static int read_supplements(void *context, const MMIsoCacheSupplement **files, size_t *count)
{
    StudioIsoBootstrap *host = context;
    const size_t loaded = studio_bundled_iso_assets(host->supplements);
    if (!loaded)
    {
        fprintf(stderr, "ISO content error: The bundled MIDI instrument bank is missing\n");
        return 0;
    }
    *files = host->supplements;
    *count = loaded;
    return 1;
}

static int set_asset(void *context, const char *variable, const char *path)
{
    (void)context;
    /* Font discovery reads the process environment. SDL MIDI reads SDL's copy. */
    if (SDL_setenv_unsafe(variable, path, 1) != 0 ||
        !SDL_SetEnvironmentVariable(SDL_GetEnvironment(), variable, path, true))
    {
        fprintf(stderr, "ISO content error: Cannot configure %s\n", variable);
        return 0;
    }
    return 1;
}

static void report_error(char *message)
{
    fprintf(stderr, "ISO content error: %s\n", message ? message : mm_diagnostic_memory_error());
    free(message);
}

static void report_prepare_error(void *context, const MMNativeIsoCacheRequest *request,
                                 MMNativeIsoCachePrepareResult result, const MMNativeIsoCachePrepareFailure *failure)
{
    (void)context;
    report_error(mm_native_iso_cache_error(request, result, failure));
}

static void report_asset_error(void *context, const char *path, int error)
{
    (void)context;
    report_error(mm_native_iso_asset_error(path, error));
}

int studio_iso_set_request(const void *path, size_t length, unsigned unit)
{
    return register_cleanup() && mm_native_iso_set_request(&startup, path, length, unit);
}

MMNativeIsoStatus studio_iso_status(void)
{
    return mm_native_iso_status(&startup);
}

static int report_result(MMNativeIsoBootstrapResult result, int native_error)
{
    const char *message = "Cannot prepare ISO cache";
    switch (result)
    {
    case MM_NATIVE_ISO_BOOTSTRAP_NONE:
        return 0;
    case MM_NATIVE_ISO_BOOTSTRAP_READY:
    {
        const MMNativeIsoStatus status = studio_iso_status();
        fprintf(stderr, "ISO content: %s (%s cache)\n", status.image, status.reused ? "reused" : "created");
        return 1;
    }
    case MM_NATIVE_ISO_BOOTSTRAP_ENCODING:
        report_error(mm_native_iso_encoding_error(native_error));
        return -1;
    case MM_NATIVE_ISO_BOOTSTRAP_WORKING_DIRECTORY:
        fprintf(stderr, "ISO content error: Cannot resolve the current directory: %s\n", SDL_GetError());
        return -1;
    case MM_NATIVE_ISO_BOOTSTRAP_AMBIGUOUS:
        message = "More than one ISO was found; select one with --iso PATH";
        break;
    case MM_NATIVE_ISO_BOOTSTRAP_DISCOVERY:
        message = "Cannot discover an ISO image";
        break;
    case MM_NATIVE_ISO_BOOTSTRAP_CACHE_OVERRIDE:
        message = "THREEDMM_CACHE_DIR must be an absolute path";
        break;
    case MM_NATIVE_ISO_BOOTSTRAP_PREFERENCE_DIRECTORY:
        message = "Cannot find a writable application cache directory";
        break;
    case MM_NATIVE_ISO_BOOTSTRAP_ROOT_ENCODING:
        message = "The ISO cache path is not representable by this build";
        break;
    case MM_NATIVE_ISO_BOOTSTRAP_ROOT_INVALID:
        message = "ISO cache path exceeds Studio's 255-character path limit; set THREEDMM_CACHE_DIR";
        break;
    case MM_NATIVE_ISO_BOOTSTRAP_MEMORY:
        report_error(NULL);
        return -1;
    case MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR:
        return -1;
    }
    fprintf(stderr, "ISO content error: %s\n", message);
    return -1;
}

static int has_request(void *context)
{
    return mm_native_iso_has_request(&startup, read_environment, context);
}

static int prepare(void *context, int automatic, const MMStringValue *output)
{
    StudioIsoBootstrap host;
    MMNativeIsoBootstrap services = {0};
    MMNativeIsoBootstrapResult result;
    int native_error, status;
    (void)context;
    if (!register_cleanup())
        return report_result(MM_NATIVE_ISO_BOOTSTRAP_MEMORY, 0);
    host.directory = NULL;
    services.context = &host;
    services.environment = read_environment;
    services.directory = read_directory;
    services.file_clock = mm_native_iso_cache_clock();
    services.supplements = read_supplements;
    services.prepare_error = report_prepare_error;
    services.set_asset = set_asset;
    services.asset_error = report_asset_error;
    result = mm_native_bootstrap_iso(&startup, automatic, &services, output, &native_error);
    status = report_result(result, native_error);
    SDL_free(host.directory);
    return status;
}

static int configured_root(void *context, const MMStringValue *output)
{
    (void)context;
    return mm_native_read_configured_root(output);
}

const MMSourceRootMedia studio_iso_root_media = {NULL, has_request, prepare, configured_root};
