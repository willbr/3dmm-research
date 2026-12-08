#include "background_preview.h"
#include "background_preview_host.h"
#include "frame_previews.h"
#include "live_edits.h"
#include "preview_cache.h"
#include <exception>
#include <memory>
#include <utility>

namespace
{
MarcusPreviewCache ContentPreviewCache(const char *folder, const std::filesystem::path &archive,
                                       const char *resources, std::size_t fileLimit = 0)
{
    std::unique_ptr<char, decltype(&SDL_free)> pref(SDL_GetPrefPath("3DMMForever", "Marcus"), SDL_free);
    std::filesystem::path directory;
    if (pref) directory = std::filesystem::u8path(pref.get()) / folder;
    const auto base = SDL_GetBasePath();
    return MarcusPreviewCache(directory, {std::filesystem::u8path(resources), archive,
        std::filesystem::u8path(base ? base : "") / "marcus-preview"
#ifdef _WIN32
        ".exe"
#endif
    }, fileLimit);
}

int Load(void *context, unsigned long chunk, MarcusPreviewReply *reply, char *error, size_t capacity) noexcept
try { return static_cast<MarcusPreviewCache *>(context)->Load(chunk, *reply); }
catch (const std::exception &e) { SDL_strlcpy(error, e.what(), capacity); return -1; }
catch (...) { SDL_strlcpy(error, "Cannot read the background preview cache.", capacity); return -1; }

int Store(void *context, unsigned long chunk, const MarcusPreviewPacket *packet, char *error, size_t capacity) noexcept
try
{
    static_cast<MarcusPreviewCache *>(context)->Store(chunk, *packet);
    return 1;
}
catch (const std::exception &e) { SDL_strlcpy(error, e.what(), capacity); return 0; }
catch (...) { SDL_strlcpy(error, "Cannot write the background preview cache.", capacity); return 0; }
}

extern "C" int marcus_background_preview_cache_prepare(const char *resources, const char *content,
                                                        MarcusBackgroundPreviewCache *out)
try
{
    auto cache = std::make_unique<MarcusPreviewCache>(ContentPreviewCache("background-previews",
        std::filesystem::u8path(content) / "bkgds.3cn", resources));
    *out = {cache.get(), cache->Key().c_str(), Load, Store, [](void *p) { delete static_cast<MarcusPreviewCache *>(p); }};
    cache.release();
    return 1;
}
catch (...) { return 0; }

extern "C" MarcusFramePreviews *marcus_model_previews_create(const char *resources, const char *content,
                                                               char *error, size_t capacity)
try
{
    const auto path = std::filesystem::u8path(content) / "tmpls.3cn";
    auto cache = ContentPreviewCache("model-previews", path, resources, 256);
    const auto file = MarcusEditFile::Hold(std::make_shared<MarcusMovieFile>(path));
    return MarcusStartFramePreviews(file.get(), resources, content, 0, false, true, std::move(cache));
}
catch (const std::exception &e)
{
    SDL_strlcpy(error, e.what(), capacity);
    return nullptr;
}
