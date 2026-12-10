#include "frame_previews.h"
#include <new>
#include <utility>

namespace
{
struct FramePreviewFiles
{
    MarcusPreviewCache cache;
    std::string resources, content;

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

MarcusFramePreviews *MarcusStartFramePreviews(const MarcusFileLease *movie_file, std::string resources,
    std::string content, int scene, bool cameras, bool models, MarcusPreviewCache cache,
    MarcusSceneRenderSnapshot *snapshot)
{
    auto files = std::make_unique<FramePreviewFiles>();
    files->resources = std::move(resources);
    files->content = std::move(content);
    files->cache = std::move(cache);
    const MarcusFramePreviewSource source{files->resources.c_str(), files->content.c_str(),
        scene, cameras, models, movie_file, snapshot};
    const MarcusFramePreviewHost host{files.get(), FramePreviewFiles::Load, FramePreviewFiles::Store,
        [](void *p) { delete static_cast<FramePreviewFiles *>(p); }};
    auto *worker = marcus_frame_preview_worker_start(&source, &host);
    if (!worker) throw std::bad_alloc();
    files.release();
    return worker;
}
