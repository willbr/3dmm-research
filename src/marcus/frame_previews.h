#ifndef MARCUS_FRAME_PREVIEWS_H
#define MARCUS_FRAME_PREVIEWS_H
#include "movie_input.h"
#include "browser_preview.h"
#include "preview_cache.h"
#include <SDL3/SDL.h>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

struct MarcusFramePreviewSnapshot;

// Owns only process/IPC state. Engine evaluation runs in marcus-preview.
struct MarcusFramePreviews
{
    struct Result { MarcusFramePosition position; BrowserPreview preview; };
    std::atomic<bool> cancel{false};
    std::mutex mutex;
    std::condition_variable wake;
    std::array<MarcusFramePosition, MARCUS_FRAME_PREVIEW_REQUEST_LIMIT> pending;
    int pendingRead = 0, pendingCount = 0;
    std::deque<Result> ready;
    bool busy = false;
    MarcusFramePosition active = {};
    int sourceScene = 0;
    std::string failure;
    Result output;
    std::thread thread;
    // Model mode uses position.scene as a caller's card ID and position.frame
    // as the template chunk. Individual model errors do not end the stream.
    MarcusFramePreviews(std::shared_ptr<MarcusMovieFile> movie, std::string resources, std::string content, int scene,
                        bool cameras = false, bool models = false, MarcusPreviewCache cache = {},
                        std::shared_ptr<const MarcusFramePreviewSnapshot> snapshot = {});
    ~MarcusFramePreviews();
};
bool MarcusOpenScenePreview(MarcusPlayer *, const char *base, const char *resources, const char *fonts,
                             const char *request);
#endif
