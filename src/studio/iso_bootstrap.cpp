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
const char *Environment(const char *name)
{
    const auto value = SDL_getenv(name);
    return value && *value ? value : nullptr;
}
MMSourceIsoInput SelectISOInput(bool automatic)
{
    return mm_source_select_iso_input(!requested.empty(), automatic,
        [](void *) -> const char * { return SDL_getenv("THREEDMM_ISO"); }, nullptr);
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
void DefaultPath(const char *name, const fs::path &path)
{
    if (Environment(name) || !fs::exists(path))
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
} // namespace
void SetISORequest(const Text &path)
{
    requested = path;
}
bool HasISORequest()
{
    return SelectISOInput(false).kind != MM_SOURCE_ISO_INPUT_NONE;
}
const ISOStatus &CurrentISO()
{
    return status;
}
Root PrepareISO(bool automaticDiscovery)
{
    try
    {
        const auto input = SelectISOInput(automaticDiscovery);
        fs::path image;
        switch (input.kind)
        {
        case MM_SOURCE_ISO_INPUT_COMMAND_LINE:
            image = Native(requested);
            break;
        case MM_SOURCE_ISO_INPUT_ENVIRONMENT:
            image = fs::u8path(input.environment_path);
            break;
        case MM_SOURCE_ISO_INPUT_DISCOVERY:
            image = Discover();
            break;
        case MM_SOURCE_ISO_INPUT_NONE:
            return {};
        }
        if (image.empty())
            return {};
        fs::path cacheDirectory;
        if (const auto configured = Environment("THREEDMM_CACHE_DIR"))
        {
            cacheDirectory = fs::u8path(configured);
            if (!cacheDirectory.is_absolute())
                throw std::runtime_error("THREEDMM_CACHE_DIR must be an absolute path");
        }
        else
        {
            std::unique_ptr<char, decltype(&SDL_free)> preferences(SDL_GetPrefPath("3DMMForever", "Studio"), SDL_free);
            if (!preferences)
                throw std::runtime_error("Cannot find a writable application cache directory");
            cacheDirectory = fs::u8path(preferences.get()) / "iso-cache";
        }
        const auto result = StudioISO::Prepare(image, cacheDirectory, StudioISO::BundledMIDI());
        auto root = NativeRoot(result.root);
        const auto entry = result.root.parent_path();
        DefaultPath("KAUAI_SOUNDFONT", entry / "assets/GeneralUserGS.sf2");
        DefaultPath("KAUAI_FONT_PATH", entry / "fonts");
        status.used = true;
        status.reused = result.reused;
        status.image = fs::canonical(image).u8string();
        status.root = result.root.u8string();
        std::fprintf(stderr, "ISO content: %s (%s cache)\n", status.image.c_str(),
                     result.reused ? "reused" : "created");
        return root;
    }
    catch (const std::exception &error)
    {
        status.error = error.what();
        std::fprintf(stderr, "ISO content error: %s\n", error.what());
        return {Status::Error, {}, 0};
    }
}
} // namespace StudioContent
