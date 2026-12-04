#include "frame_previews.h"
#include "scene_render_snapshot.h"
#include <new>
#include <utility>

namespace
{
struct FramePreviewFiles
{
    std::shared_ptr<MarcusMovieFile> movie;
    std::shared_ptr<const MarcusSceneRenderSnapshot> snapshot;
    MarcusPreviewCache cache;
    std::string path, resources, content, fonts, argument;

    static int Load(void *p, MMU32 chunk, MarcusPreviewReply *reply) noexcept
    {
        try { return static_cast<FramePreviewFiles *>(p)->cache.Load(chunk, *reply); }
        catch (...) { return 0; }
    }

    static void Store(void *p, MMU32 chunk, const MarcusPreviewPacket *packet) noexcept
    {
        try { static_cast<FramePreviewFiles *>(p)->cache.Store(chunk, *packet); }
        catch (...) {} // Cache publication is optional after a successful render.
    }
};
}

MarcusFramePreviews *MarcusStartFramePreviews(std::shared_ptr<MarcusMovieFile> movie, std::string resources,
    std::string content, int scene, bool cameras, bool models, MarcusPreviewCache cache,
    std::shared_ptr<const MarcusSceneRenderSnapshot> snapshot)
{
    auto files = std::make_unique<FramePreviewFiles>();
    files->path = snapshot ? snapshot->base : movie->path.u8string();
    files->fonts = movie ? movie->fontDirectory.u8string() : std::string{};
    files->argument = snapshot ? snapshot->request->path.u8string() : movie->contentOrigin.u8string();
    files->movie = std::move(movie);
    files->snapshot = std::move(snapshot);
    files->resources = std::move(resources);
    files->content = std::move(content);
    files->cache = std::move(cache);
    const MarcusFramePreviewSource source{files->path.c_str(), files->resources.c_str(), files->content.c_str(),
        files->fonts.c_str(), files->argument.c_str(), scene, bool(files->snapshot), cameras, models};
    const MarcusFramePreviewHost host{files.get(), FramePreviewFiles::Load, FramePreviewFiles::Store,
        [](void *p) { delete static_cast<FramePreviewFiles *>(p); }};
    auto *worker = marcus_frame_preview_worker_start(&source, &host);
    if (!worker) throw std::bad_alloc();
    files.release();
    return worker;
}
