/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_iso.h"
#include "iso_cache.h"
#include "iso_cache_host.hpp"
#include "embedded_midi.h"
#include "mm/file_identity.hpp"
#include "mm/native_content.h"
#include "mm/native_iso_discovery.h"
#include "mm/native_path.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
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
std::string CommandLinePath(const Text &text)
{
    int error;
    const std::unique_ptr<char, decltype(&std::free)> path(mm_native_path_to_utf8(text.c_str(), sizeof(Char), &error),
                                                          std::free);
    if (!path)
        throw std::system_error(MM::NativeFileError(error), "Cannot encode the ISO path");
    return path.get();
}
void ConfigureBundledPath(const char *name, const char *product, const char *relativePath)
{
    char *path = nullptr;
    int error;
    const auto result = mm_native_iso_cache_asset_path(product, relativePath, &path, &error);
    const std::unique_ptr<char, decltype(&std::free)> asset(path, std::free);
    if (result == MM_FILE_PATH_MISSING)
        return;
    if (result == MM_FILE_PATH_MEMORY)
        throw std::bad_alloc();
    if (result == MM_FILE_PATH_STATUS_ERROR)
        StudioISO::FailPathStatus(path, error);
    // Font discovery reads the process environment; SDL MIDI reads SDL's copy.
    if (SDL_setenv_unsafe(name, asset.get(), 1) != 0 ||
        !SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, asset.get(), true))
        throw std::runtime_error(std::string("Cannot configure ") + name);
}
std::string Discover()
{
    const auto executable = SDL_GetBasePath();
    const std::unique_ptr<char, decltype(&SDL_free)> current(SDL_GetCurrentDirectory(), SDL_free);
    if (!current)
        throw std::runtime_error(std::string("Cannot resolve the current directory: ") + SDL_GetError());
    char *path = nullptr;
    const auto result = mm_native_discover_iso(executable, current.get(), &path);
    const std::unique_ptr<char, decltype(&std::free)> selected(path, std::free);
    if (result == MM_SOURCE_ISO_AMBIGUOUS)
        throw std::runtime_error("More than one ISO was found; select one with --iso PATH");
    if (result == MM_SOURCE_ISO_ERROR)
        throw std::runtime_error("Cannot discover an ISO image");
    return selected ? selected.get() : std::string{};
}

struct Bootstrap
{
    std::string image, cache;
    StudioISO::Cache prepared;
    unsigned short rootBuffer[MM_STOCK_CONTENT_ROOT_LIMIT + 2];
    MMStringValue root;
    std::exception_ptr error;

    explicit Bootstrap(unsigned unit) : root{rootBuffer, unit, nullptr, nullptr} {}

    template <class Operation> static int Run(void *context, Operation operation, int failed = 0) noexcept
    {
        auto &host = *static_cast<Bootstrap *>(context);
        try { return operation(host); }
        catch (...) { host.error = std::current_exception(); return failed; }
    }

    static int SelectImage(void *context, const MMSourceIsoInput *input)
    {
        return Run(context, [&](auto &host) {
            switch (input->kind)
            {
            case MM_SOURCE_ISO_INPUT_COMMAND_LINE: host.image = CommandLinePath(requested); break;
            case MM_SOURCE_ISO_INPUT_ENVIRONMENT: host.image = input->environment_path; break;
            case MM_SOURCE_ISO_INPUT_DISCOVERY: host.image = Discover(); break;
            case MM_SOURCE_ISO_INPUT_NONE: return 0;
            }
            return host.image.empty() ? 0 : 1;
        }, -1);
    }

    static int ConfiguredCache(void *context, const char *configured)
    {
        return Run(context, [&](auto &host) {
            if (!mm_native_path_is_absolute_utf8(configured))
                throw std::runtime_error("THREEDMM_CACHE_DIR must be an absolute path");
            host.cache = configured;
            return 1;
        });
    }

    static int PreferenceCache(void *context, const char *leaf)
    {
        return Run(context, [&](auto &host) {
            std::unique_ptr<char, decltype(&SDL_free)> preferences(SDL_GetPrefPath("3DMMForever", "Studio"), SDL_free);
            if (!preferences)
                throw std::runtime_error("Cannot find a writable application cache directory");
            const std::unique_ptr<char, decltype(&std::free)> cache(mm_native_child_path_utf8(preferences.get(), leaf),
                                                                  std::free);
            if (!cache)
                throw std::bad_alloc();
            host.cache = cache.get();
            return 1;
        });
    }

    static int Prepare(void *context)
    {
        return Run(context, [](auto &host) {
            host.prepared = StudioISO::Prepare(host.image.c_str(), host.cache.c_str(), StudioISO::BundledMIDI());
            return 1;
        });
    }

    static int ReadRoot(void *context)
    {
        return Run(context, [](auto &host) {
            const auto result = mm_native_content_root_utf8(host.prepared.root.c_str(), &host.root);
            if (result == MM_NATIVE_CONTENT_ROOT_ENCODING)
                throw std::runtime_error("The ISO cache path is not representable by this build");
            if (result != MM_NATIVE_CONTENT_ROOT_READY)
                throw std::runtime_error("ISO cache path exceeds Studio's 255-character path limit; set THREEDMM_CACHE_DIR");
            return 1;
        });
    }

    static int ConfigureAsset(void *context, const char *variable, const char *relativePath)
    {
        return Run(context, [&](auto &host) {
            ConfigureBundledPath(variable, host.prepared.root.c_str(), relativePath);
            return 1;
        });
    }

    static int Publish(void *context)
    {
        return Run(context, [](auto &host) {
            status.image = std::move(host.prepared.source);
            status.root = std::move(host.prepared.root);
            status.reused = host.prepared.reused;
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
        Bootstrap host(root->unit);
        const MMSourceIsoBootstrap services{&host, Environment, Bootstrap::SelectImage, Bootstrap::ConfiguredCache,
            Bootstrap::PreferenceCache, Bootstrap::Prepare, Bootstrap::ReadRoot, Bootstrap::ConfigureAsset,
            Bootstrap::Publish};
        const int prepared = mm_source_bootstrap_iso(!requested.empty(), automaticDiscovery, &services);
        if (prepared < 0)
            std::rethrow_exception(host.error);
        if (prepared > 0)
            mm_string_value_copy(root, host.root.buffer);
        return prepared;
    }
    catch (const std::exception &error)
    {
        status.error = error.what();
        std::fprintf(stderr, "ISO content error: %s\n", error.what());
        return -1;
    }
}
} // namespace StudioContent
