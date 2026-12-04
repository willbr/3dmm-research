#ifndef MM_PREVIEW_LIVE_HOST_H
#define MM_PREVIEW_LIVE_HOST_H
// Typed actor/resource and status marshaling for the C live session. Included in MM.
struct Preview::Impl::LiveHost
{
    Preview *preview;
    Impl *impl;
    Error *error;
    std::exception_ptr exception;
    int Exception()
    {
        exception = std::current_exception();
        try
        {
            std::rethrow_exception(exception);
        }
        catch (const std::bad_alloc &)
        {
            return -1;
        }
        catch (...)
        {
            return -2;
        }
    }
    void Rethrow(int result)
    {
        if (exception)
            std::rethrow_exception(exception);
        if (result == MM_PREVIEW_LIVE_MEMORY)
            throw std::bad_alloc();
    }
    bool FrameResult(int result)
    {
        if (result == MM_PREVIEW_LIVE_SEEK_MEMORY)
        {
            exception = {};
            return Fail(*error, ErrorCode::out_of_memory, "Insufficient memory to evaluate scene frame.");
        }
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
    static int LoadSceneActor(void *p, MMU32 scene, MMU32 number, const MMMovieSceneJournal *edits, void **out)
    {
        auto &impl = *static_cast<LiveHost *>(p)->impl;
        MMPreviewActor *actor = nullptr;
        int status;
        if (impl.UsesFileActors())
            status = mm_preview_frame_open_scene_actor(&impl.session, scene, number, edits, &actor);
        else
        {
            const auto archive = mm_preview_session_scene_source(&impl.session);
            auto binding = impl.ActorBinding();
            binding.graph = &archive.graph;
            status = mm_brender_preview_scene_actor_open(&actor, scene, number, edits, koskCur,
                                                        &impl.live.draw_clock, &binding);
        }
        *out = actor;
        return status;
    }
    static int PoseSceneActor(void *p, void *actor, const MMMovieActorPoseEdit *pose, MMPreviewOrbit *orbit, MMI32 object)
    {
        auto &impl = *static_cast<LiveHost *>(p)->impl;
        const auto binding = impl.ActorBinding();
        return mm_brender_preview_actor_pose_edit(static_cast<MMPreviewActor *>(actor), pose, orbit, object,
                                                 &binding);
    }
    MMPreviewLiveServices Services()
    {
        MMPreviewLiveServices s = {};
        s.context = this;
        s.movie = mm_archive_reader_movie(impl->session.assets.reader);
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
        s.camera = [](void *v, MMU32 camera) -> int {
            auto &h = *static_cast<LiveHost *>(v);
            try
            {
                return h.preview->SetCamera(camera, *h.error);
            }
            catch (...)
            {
                return h.Exception();
            }
        };
        s.begin_seek = [](void *) { Internal::ClearDiagnostic(); };
        s.healthy = [](void *) -> int { return !Internal::AssertionFailed(); };
        s.publish = [](void *v, const MMPreviewLive *) { static_cast<LiveHost *>(v)->impl->PublishInfo(); };
        s.stats = [](void *v) { static_cast<LiveHost *>(v)->impl->PublishGeometry(); };
        s.clear_asset = [](void *v) { static_cast<LiveHost *>(v)->impl->ClearAsset(); };
        return s;
    }
};
bool Preview::Impl::SyncActors(Error &error)
{
    LiveHost host = {nullptr, this, &error};
    auto services = host.Services();
    const auto result = mm_preview_live_sync(&live, &services);
    PublishInfo();
    host.Rethrow(result);
    return result == MM_PREVIEW_LIVE_OK ||
           Fail(error, ErrorCode::decode_failed, "Cannot create the selected object and its pose dependencies.");
}
#endif
