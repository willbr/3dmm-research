/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_iso.h"
#include "iso_cache.h"
#include "embedded_midi.h"
#include "mm/source_discovery.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <stdexcept>
namespace StudioContent
{
namespace
{
namespace fs = std::filesystem;
Text requested;
ISOStatus status;
const char *Environment(void *, const char *name) noexcept
{
    return SDL_getenv(name);
}
fs::path Native(const Text &text)
{
#ifdef UNICODE
    return fs::path(std::u16string(text.begin(), text.end()));
#else
    return fs::path(text);
#endif
}
Root NativeRoot(const fs::path &path)
{
#ifdef UNICODE
    const auto wide = path.u16string();
    Text text(wide.begin(), wide.end());
#else
    Text text = path.string();
    if (fs::path(text) != path)
        throw std::runtime_error("The ISO cache path is not representable by this build");
#endif
    auto root = ValidateRoot(std::move(text),
#ifdef _WIN32
                             true
#else
                             false
#endif
    );
    if (root.status != Status::Ready)
        throw std::runtime_error("ISO cache path exceeds Studio's 255-character path limit; set THREEDMM_CACHE_DIR");
    return root;
}
void ConfigureBundledPath(const char *name, const fs::path &path)
{
    if (!fs::exists(path))
        return;
    const auto utf8 = path.u8string();
    // Font discovery reads the process environment; SDL MIDI reads SDL's copy.
    if (SDL_setenv_unsafe(name, utf8.c_str(), 1) != 0 ||
        !SDL_SetEnvironmentVariable(SDL_GetEnvironment(), name, utf8.c_str(), true))
        throw std::runtime_error(std::string("Cannot configure ") + name);
}
fs::path Discover()
{
    struct Search
    {
        fs::path executable, current, selected;
        std::exception_ptr error;
    } search;
    if (const auto base = SDL_GetBasePath())
        search.executable = fs::u8path(base);
    search.current = fs::current_path();
    const auto scan = [](void *context, MMSourceIsoDirectory location, MMSourceIsoVisit *visit,
                         void *receiver) noexcept -> int {
        auto &search = *static_cast<Search *>(context);
        const auto &directory = location == MM_SOURCE_ISO_EXECUTABLE ? search.executable : search.current;
        if (directory.empty())
            return 1;
        try
        {
            std::error_code error;
            for (fs::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
            {
                const auto extension = it->path().extension().u8string();
                struct Entry
                {
                    Search &search;
                    const fs::directory_entry &file;
                    std::error_code &error;
                } entry{search, *it, error};
                const auto check = [](void *context, int retain) noexcept -> int {
                    auto &entry = *static_cast<Entry *>(context);
                    try
                    {
                        if (!entry.file.is_regular_file(entry.error))
                            return 0;
                        if (retain)
                            entry.search.selected = entry.file.path();
                        return 1;
                    }
                    catch (...) { entry.search.error = std::current_exception(); return -1; }
                };
                if (!visit(receiver, extension.c_str(), check, &entry))
                    return 0;
            }
            return 1;
        }
        catch (...) { search.error = std::current_exception(); return 0; }
    };
    const auto result = mm_source_discover_iso(scan, &search);
    if (search.error)
        std::rethrow_exception(search.error);
    if (result == MM_SOURCE_ISO_AMBIGUOUS)
        throw std::runtime_error("More than one ISO was found; select one with --iso PATH");
    if (result == MM_SOURCE_ISO_ERROR)
        throw std::runtime_error("Cannot discover an ISO image");
    return search.selected;
}

struct Bootstrap
{
    fs::path image, cache;
    StudioISO::Cache prepared;
    Root root;
    std::exception_ptr error;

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
            case MM_SOURCE_ISO_INPUT_COMMAND_LINE: host.image = Native(requested); break;
            case MM_SOURCE_ISO_INPUT_ENVIRONMENT: host.image = fs::u8path(input->environment_path); break;
            case MM_SOURCE_ISO_INPUT_DISCOVERY: host.image = Discover(); break;
            case MM_SOURCE_ISO_INPUT_NONE: return 0;
            }
            return host.image.empty() ? 0 : 1;
        }, -1);
    }

    static int ConfiguredCache(void *context, const char *configured)
    {
        return Run(context, [&](auto &host) {
            host.cache = fs::u8path(configured);
            if (!host.cache.is_absolute())
                throw std::runtime_error("THREEDMM_CACHE_DIR must be an absolute path");
            return 1;
        });
    }

    static int PreferenceCache(void *context, const char *leaf)
    {
        return Run(context, [&](auto &host) {
            std::unique_ptr<char, decltype(&SDL_free)> preferences(SDL_GetPrefPath("3DMMForever", "Studio"), SDL_free);
            if (!preferences)
                throw std::runtime_error("Cannot find a writable application cache directory");
            host.cache = fs::u8path(preferences.get()) / leaf;
            return 1;
        });
    }

    static int Prepare(void *context)
    {
        return Run(context, [](auto &host) {
            host.prepared = StudioISO::Prepare(host.image, host.cache, StudioISO::BundledMIDI());
            return 1;
        });
    }

    static int ReadRoot(void *context)
    {
        return Run(context, [](auto &host) {
            host.root = NativeRoot(host.prepared.root);
            return 1;
        });
    }

    static int ConfigureAsset(void *context, const char *variable, const char *relativePath)
    {
        return Run(context, [&](auto &host) {
            ConfigureBundledPath(variable, host.prepared.root.parent_path() / relativePath);
            return 1;
        });
    }

    static int Publish(void *context)
    {
        return Run(context, [](auto &host) {
            auto image = fs::canonical(host.image).u8string();
            auto root = host.prepared.root.u8string();
            status.image = std::move(image);
            status.root = std::move(root);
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
Root PrepareISO(bool automaticDiscovery)
{
    try
    {
        Bootstrap host;
        const MMSourceIsoBootstrap services{&host, Environment, Bootstrap::SelectImage, Bootstrap::ConfiguredCache,
            Bootstrap::PreferenceCache, Bootstrap::Prepare, Bootstrap::ReadRoot, Bootstrap::ConfigureAsset,
            Bootstrap::Publish};
        if (mm_source_bootstrap_iso(!requested.empty(), automaticDiscovery, &services) < 0)
            std::rethrow_exception(host.error);
        return std::move(host.root);
    }
    catch (const std::exception &error)
    {
        status.error = error.what();
        std::fprintf(stderr, "ISO content error: %s\n", error.what());
        return {Status::Error, {}, 0};
    }
}
} // namespace StudioContent
