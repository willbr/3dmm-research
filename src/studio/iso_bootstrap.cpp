/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_iso.h"
#include "iso_cache_host.hpp"
#include "embedded_midi.h"
#include "mm/file_identity.hpp"
#include "mm/native_iso_discovery.h"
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
Text requested;
ISOStatus status;
const char *Environment(void *, const char *name) noexcept
{
    return SDL_getenv(name);
}
struct Bootstrap
{
    std::unique_ptr<char, decltype(&SDL_free)> directory{nullptr, SDL_free};
    std::vector<MMIsoCacheSupplement> supplements;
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
            host.supplements = StudioISO::BundledMIDI();
            *files = host.supplements.data();
            *count = host.supplements.size();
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

    static int Publish(void *context, const MMNativeIsoCachePrepared *prepared)
    {
        return Run(context, [&](auto &) {
            std::string image(prepared->source), root(prepared->product);
            status.image.swap(image);
            status.root.swap(root);
            status.reused = prepared->reused != 0;
            status.used = true;
            std::fprintf(stderr, "ISO content: %s (%s cache)\n", status.image.c_str(), status.reused ? "reused" : "created");
            return 1;
        });
    }
};
} // namespace
void SetISORequest(const Text &path)
{
    requested = path;
}
bool HasISORequest()
{
    return mm_source_select_iso_input(!requested.empty(), false, Environment, nullptr).kind != MM_SOURCE_ISO_INPUT_NONE;
}
const ISOStatus &CurrentISO()
{
    return status;
}
int PrepareISO(bool automaticDiscovery, const MMStringValue *root)
{
    try
    {
        Bootstrap host;
        const MMNativeIsoBootstrap services{&host, Environment, Bootstrap::Directory, MM::ISOFileClock,
            Bootstrap::Supplements, nullptr, Bootstrap::PrepareError, Bootstrap::SetAsset, Bootstrap::AssetError,
            Bootstrap::Publish};
        int nativeError;
        switch (mm_native_bootstrap_iso(requested.empty() ? nullptr : requested.c_str(), sizeof(Char),
                                        automaticDiscovery, &services, root, &nativeError))
        {
        case MM_NATIVE_ISO_BOOTSTRAP_NONE:
            return 0;
        case MM_NATIVE_ISO_BOOTSTRAP_READY:
            return 1;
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
        status.error = error.what();
        std::fprintf(stderr, "ISO content error: %s\n", error.what());
        return -1;
    }
}
} // namespace StudioContent
