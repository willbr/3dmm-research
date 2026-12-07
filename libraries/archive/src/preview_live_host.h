#ifndef MM_PREVIEW_LIVE_HOST_H
#define MM_PREVIEW_LIVE_HOST_H
// Typed actor/resource and status marshaling for the C live session. Included in MM.
struct Preview::Impl::LiveHost
{
    Impl *impl;
    Error *error;
    void Rethrow(int result)
    {
        if (result == MM_PREVIEW_LIVE_MEMORY)
            throw std::bad_alloc();
    }
    bool FrameResult(int result)
    {
        if (result == MM_PREVIEW_LIVE_SEEK_MEMORY)
            return Fail(*error, ErrorCode::out_of_memory, "Insufficient memory to evaluate scene frame.");
        Rethrow(result);
        switch (result)
        {
        case MM_PREVIEW_LIVE_OK:
            return true;
        case MM_PREVIEW_LIVE_FRAME:
            return Fail(*error, ErrorCode::invalid_argument, "Scene frame is out of range.");
        case MM_PREVIEW_LIVE_CAMERA_INDEX:
            return Fail(*error, ErrorCode::invalid_argument, "Background camera is out of range.");
        case MM_PREVIEW_LIVE_CAMERA:
            return !*error && Fail(*error, ErrorCode::decode_failed, "Cannot load the background camera and depth image.");
        default:
            return Fail(*error, ErrorCode::decode_failed,
                        impl->MissingResource("Cannot evaluate this scene frame.").c_str());
        }
    }
    MMPreviewLiveServices Services()
    {
        MMPreviewLiveServices s = {};
        s.context = this;
        s.actor_new = [](void *) -> void * { return mm_brender_preview_actor_new(); };
        s.actor_create = [](void *v, void *a, const MMPreviewLiveProp *p) -> int {
            auto *impl = static_cast<LiveHost *>(v)->impl;
            const auto binding = impl->ActorBinding();
            return mm_brender_preview_prop_create(static_cast<MMPreviewActor *>(a), p, kboCur, koskCur,
                                                   &impl->live.draw_clock, &binding);
        };
        s.actor_seek = [](void *v, void *a, MMI32 frame) -> int {
            auto *impl = static_cast<LiveHost *>(v)->impl;
            const auto binding = impl->ActorBinding();
            return mm_brender_preview_actor_seek(static_cast<MMPreviewActor *>(a), frame, &binding);
        };
        s.actor_number = [](void *, void *a) -> MMU32 { return static_cast<MMPreviewActor *>(a)->number; };
        s.actor_release = mm_brender_preview_actor_release;
        s.publish = [](void *v, const MMPreviewLive *) { static_cast<LiveHost *>(v)->impl->PublishInfo(); };
        s.clear_asset = [](void *v) { static_cast<LiveHost *>(v)->impl->ClearAsset(); };
        return s;
    }
};
#endif
