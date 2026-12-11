/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_iso.h"
#include "iso_cache_host.hpp"
#include "embedded_midi.h"
#include "mm/file_identity.hpp"
#include <SDL3/SDL.h>
#include <cstdio>
#include <exception>
#include <memory>
#include <new>
#include <stdexcept>
#include <system_error>
namespace StudioContent
{
namespace
{
struct ISOStartup
{
    MMNativeIsoStartup state{};
    ~ISOStartup() { mm_native_iso_startup_clear(&state); }
} startup;

const char *Environment(void *, const char *name) noexcept
{
    return SDL_getenv(name);
}
struct Bootstrap
{
    std::unique_ptr<char, decltype(&SDL_free)> directory{nullptr, SDL_free};
    MMIsoCacheSupplement supplements[STUDIO_ISO_ASSET_CAPACITY];
    std::exception_ptr error;

    template <class Operation> static int Run(void *context, Operation operation) noexcept
    {
        auto &host = *static_cast<Bootstrap *>(context);
        try { return operation(host); }
        catch (...) { host.error = std::current_exception(); return 0; }
    }

    static const char *Directory(void *context, MMNativeIsoDirectory kind) noexcept
    {
        auto &host = *static_cast<Bootstrap *>(context);
        if (kind == MM_NATIVE_ISO_EXECUTABLE_DIRECTORY)
            return SDL_GetBasePath();
        host.directory.reset(kind == MM_NATIVE_ISO_WORKING_DIRECTORY ? SDL_GetCurrentDirectory()
                             : SDL_GetPrefPath("3DMMForever", "Studio"));
        return host.directory.get();
    }

    static int Supplements(void *context, const MMIsoCacheSupplement **files, std::size_t *count)
    {
        return Run(context, [&](auto &host) {
            const auto loaded = studio_bundled_iso_assets(host.supplements);
            if (!loaded)
                throw std::runtime_error("The bundled MIDI instrument bank is missing");
            *files = host.supplements;
            *count = loaded;
            return 1;
        });
    }

    static void PrepareError(void *context, const MMNativeIsoCacheRequest *request,
                             MMNativeIsoCachePrepareResult result, const MMNativeIsoCachePrepareFailure *failure)
    {
        Run(context, [&](auto &) -> int {
            StudioISO::FailPrepare(result, *failure, request->image, request->parent);
        });
    }

    static void AssetError(void *context, const char *path, int error)
    {
        Run(context, [&](auto &) -> int { StudioISO::FailPathStatus(path, error); });
    }

    static int SetAsset(void *context, const char *variable, const char *path)
    {
        return Run(context, [&](auto &) {
            // Font discovery reads the process environment; SDL MIDI reads SDL's copy.
            if (SDL_setenv_unsafe(variable, path, 1) != 0 ||
                !SDL_SetEnvironmentVariable(SDL_GetEnvironment(), variable, path, true))
                throw std::runtime_error(std::string("Cannot configure ") + variable);
            return 1;
        });
    }
};
} // namespace
void SetISORequest(const void *path, std::size_t length, unsigned unit)
{
    if (!mm_native_iso_set_request(&startup.state, path, length, unit))
        throw std::bad_alloc();
}
bool HasISORequest()
{
    return mm_native_iso_has_request(&startup.state, Environment, nullptr) != 0;
}
MMNativeIsoStatus CurrentISO()
{
    return mm_native_iso_status(&startup.state);
}
int PrepareISO(bool automaticDiscovery, const MMStringValue *root)
{
    try
    {
        Bootstrap host;
        const MMNativeIsoBootstrap services{&host, Environment, Bootstrap::Directory, MM::ISOFileClock,
            Bootstrap::Supplements, nullptr, Bootstrap::PrepareError, Bootstrap::SetAsset, Bootstrap::AssetError};
        int nativeError;
        switch (mm_native_bootstrap_iso(&startup.state, automaticDiscovery, &services, root, &nativeError))
        {
        case MM_NATIVE_ISO_BOOTSTRAP_NONE:
            return 0;
        case MM_NATIVE_ISO_BOOTSTRAP_READY:
        {
            const auto status = CurrentISO();
            std::fprintf(stderr, "ISO content: %s (%s cache)\n", status.image, status.reused ? "reused" : "created");
            return 1;
        }
        case MM_NATIVE_ISO_BOOTSTRAP_ENCODING:
            throw std::system_error(MM::NativeFileError(nativeError), "Cannot encode the ISO path");
        case MM_NATIVE_ISO_BOOTSTRAP_WORKING_DIRECTORY:
            throw std::runtime_error(std::string("Cannot resolve the current directory: ") + SDL_GetError());
        case MM_NATIVE_ISO_BOOTSTRAP_AMBIGUOUS:
            throw std::runtime_error("More than one ISO was found; select one with --iso PATH");
        case MM_NATIVE_ISO_BOOTSTRAP_DISCOVERY:
            throw std::runtime_error("Cannot discover an ISO image");
        case MM_NATIVE_ISO_BOOTSTRAP_CACHE_OVERRIDE:
            throw std::runtime_error("THREEDMM_CACHE_DIR must be an absolute path");
        case MM_NATIVE_ISO_BOOTSTRAP_PREFERENCE_DIRECTORY:
            throw std::runtime_error("Cannot find a writable application cache directory");
        case MM_NATIVE_ISO_BOOTSTRAP_ROOT_ENCODING:
            throw std::runtime_error("The ISO cache path is not representable by this build");
        case MM_NATIVE_ISO_BOOTSTRAP_ROOT_INVALID:
            throw std::runtime_error("ISO cache path exceeds Studio's 255-character path limit; set THREEDMM_CACHE_DIR");
        case MM_NATIVE_ISO_BOOTSTRAP_MEMORY:
            throw std::bad_alloc();
        case MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR:
            std::rethrow_exception(host.error);
        }
        throw std::runtime_error("Cannot prepare ISO cache");
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "ISO content error: %s\n", error.what());
        return -1;
    }
}
} // namespace StudioContent
