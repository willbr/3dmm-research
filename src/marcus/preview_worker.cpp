#include "preview_worker.h"
#include "preview_process.h"
#include <exception>
#include <memory>
#include <stdexcept>

namespace
{
struct Cancellation
{
    const std::function<bool()> &test;
    std::exception_ptr failure;

    static int Check(void *p)
    {
        auto &self = *static_cast<Cancellation *>(p);
        try { return self.test(); }
        catch (...) { self.failure = std::current_exception(); return 1; }
    }
};

BrowserPreview PublishPreview(int status, const MarcusPreviewReply &reply, const Cancellation &cancel, int kind)
{
    if (cancel.failure) std::rethrow_exception(cancel.failure);
    if (status == MARCUS_PREVIEW_TRANSFER_MEMORY) throw std::bad_alloc();
    if (status != MARCUS_PREVIEW_TRANSFER_OK) throw std::runtime_error(marcus_preview_transfer_error(status, kind));
    return PreviewFromPacket(reply.packet);
}
}

BrowserPreview RunPreviewWorker(const std::string &movie, const std::string &resources,
                               const std::function<bool()> &cancelled, const std::string &content, bool duration,
                               const std::string &fonts, bool background, bool prop, bool text)
{
    const std::unique_ptr<char, decltype(&SDL_free)> executable(marcus_preview_executable(), SDL_free);
    if (!executable) throw std::runtime_error("Cannot locate the preview helper.");
    const char *args[] = {executable.get(), movie.c_str(), resources.c_str(), text ? "--text" : prop ? "--prop" : background ? "--background" : duration ? "--duration" : nullptr,
                          content.c_str(), (background || prop || text) ? nullptr : fonts.c_str(), nullptr};
    MarcusPreviewReply reply{};
    const std::unique_ptr<MarcusPreviewReply, decltype(&marcus_preview_reply_dispose)> owner(&reply,
                                                                                           marcus_preview_reply_dispose);
    Cancellation cancel{cancelled, {}};
    const int status = marcus_preview_process_capture(args, duration, &cancel, Cancellation::Check, &reply);
    return PublishPreview(status, reply, cancel, MARCUS_PREVIEW_BROWSER);
}

BrowserPreview RequestPreviewWorker(SDL_Process *process, const std::string &request, bool text,
                                    const std::function<bool()> &cancelled)
{
    MarcusPreviewReply reply{};
    const std::unique_ptr<MarcusPreviewReply, decltype(&marcus_preview_reply_dispose)> owner(&reply,
                                                                                           marcus_preview_reply_dispose);
    Cancellation cancel{cancelled, {}};
    const int status = marcus_preview_process_request(process, request.data(), request.size(), text,
                                                       &cancel, Cancellation::Check, &reply);
    return PublishPreview(status, reply, cancel, text ? MARCUS_PREVIEW_TEXT : MARCUS_PREVIEW_FRAME);
}
