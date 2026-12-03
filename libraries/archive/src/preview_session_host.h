#ifndef MM_PREVIEW_SESSION_HOST_H
#define MM_PREVIEW_SESSION_HOST_H
// Legacy paths, diagnostics and BRender services for the C session.
struct Preview::Impl::SessionHost
{
    Preview *preview;
    Impl *impl;
    void *input = nullptr;
    TakeArchive take = nullptr;
    Error *error = nullptr;
    std::exception_ptr exception;
    template <class F> int Guard(F f)
    {
        try
        {
            return f();
        }
        catch (const std::bad_alloc &)
        {
            exception = std::current_exception();
            return -1;
        }
        catch (...)
        {
            exception = std::current_exception();
            return -2;
        }
    }
    bool Result(int result, bool content = false)
    {
        if (result == MM_PREVIEW_SESSION_MEMORY)
            return Fail(*error, ErrorCode::out_of_memory,
                        content ? "Insufficient memory to load content archive."
                                : "Insufficient memory to open preview resources.");
        if (exception)
            std::rethrow_exception(exception);
        return result == MM_PREVIEW_SESSION_OK;
    }
    int Report(int result, const MMChunkEntry *failed)
    {
        return Guard([&] {
            switch (result)
            {
            case MM_PREVIEW_SESSION_TRANSFER:
                Fail(*error, ErrorCode::invalid_argument, "Open the movie archive before transferring it to preview.");
                break;
            case MM_PREVIEW_SESSION_PALETTE_MISSING:
                Fail(*error, ErrorCode::unsupported_format,
                     "Resources must contain the GLCR/0 palette from 3dmovie.chk.");
                break;
            case MM_PREVIEW_SESSION_PALETTE:
                Fail(*error, ErrorCode::unsupported_format,
                     "Resources require a 256-colour GLCR/0 palette and TMAP/0 shade table.");
                break;
            case MM_PREVIEW_SESSION_RUNTIME:
                Fail(*error, ErrorCode::invalid_argument, "Another preview owns the BRender runtime. Close it first.");
                break;
            case MM_PREVIEW_SESSION_CACHE:
                Fail(*error, ErrorCode::decode_failed, "Cannot initialize the asset resource reader.");
                break;
            case MM_PREVIEW_SESSION_SHADE:
                Fail(*error, ErrorCode::decode_failed, "Cannot load the resource shade table.");
                break;
            case MM_PREVIEW_SESSION_CONTENT_ARGUMENT:
                Fail(*error, ErrorCode::invalid_argument,
                     "Open preview resources and specify a positive content source ID.");
                break;
            case MM_PREVIEW_SESSION_CONTENT_CACHE:
                Fail(*error, ErrorCode::decode_failed, "Cannot initialize the content resource reader.");
                break;
            case MM_PREVIEW_SESSION_BUDGET_HEADER:
                Fail(*error, ErrorCode::decode_failed, "Invalid compressed preview dependency.");
                break;
            case MM_PREVIEW_SESSION_BUDGET_LIMIT:
                error->hasChunk = true;
                error->chunk = {failed->type, failed->number};
                Fail(*error, ErrorCode::resource_limit,
                     "Preview archives are limited to 64 MiB per chunk and 512 MiB of decoded dependencies.");
                break;
            }
            return 1;
        });
    }
    MMPreviewSessionServices Services()
    {
        MMPreviewSessionServices s = {};
        s.context = this;
        s.begin = [](void *v) {
            auto &h = *static_cast<SessionHost *>(v);
            *h.error = {};
            Internal::ClearDiagnostic();
        };
        s.healthy = [](void *) -> int { return !Internal::AssertionFailed(); };
        s.report = [](void *v, int r, const MMChunkEntry *failed) {
            return static_cast<SessionHost *>(v)->Report(r, failed);
        };
        s.candidate_new = [](void *v, void **out) -> int {
            auto &h = *static_cast<SessionHost *>(v);
            return h.Guard([&] {
                *out = new Impl;
                return 1;
            });
        };
        s.state = [](void *, void *p) { return &static_cast<Impl *>(p)->session; };
        if (take)
            s.take_assets = [](void *v, MMNativeArchiveInput *out) {
                auto &h = *static_cast<SessionHost *>(v);
                h.take(h.input, *out);
            };
        s.runtime_begin = [](void *) {
            BrBegin();
            return 1;
        };
        s.depth_begin = [](void *) {
            BrZbBegin(BR_PMT_INDEX_8, BR_PMT_DEPTH_16);
            return 1;
        };
        s.shade_load = [](void *v, const MMReadStream *stream) -> int {
            auto &h = *static_cast<SessionHost *>(v);
            return h.Guard([&] {
                return mm_brender_material_shade_stream(stream);
            });
        };
        s.publish = [](void *v, void **p) {
            auto &h = *static_cast<SessionHost *>(v);
            auto old = h.preview->_impl.release();
            h.preview->_impl.reset(static_cast<Impl *>(*p));
            *p = old;
        };
        s.candidate_release = [](void *, void *p) { delete static_cast<Impl *>(p); };
        s.open_archive = [](void *v, const char *path, size_t bytes, MMNativeArchiveInput *out) -> int {
            auto &h = *static_cast<SessionHost *>(v);
            return h.Guard([&] {
                return Internal::ArchiveInput::OpenNative(path, bytes, *h.error, MM_NATIVE_ARCHIVE_PREVIEW, {}, true,
                                                          *out);
            });
        };
        s.clear_asset = [](void *v) { static_cast<SessionHost *>(v)->impl->ClearAsset(); };
        s.dispose_live = [](void *v) {
            auto &h = *static_cast<SessionHost *>(v);
            MMPreviewLiveServices live = {};
            live.actor_release = [](void *, void *a) { delete static_cast<Internal::PreviewActor *>(a); };
            mm_preview_live_dispose(&h.impl->live, &live);
        };
        s.shared_material_release = [](void *) { mm_brender_body_release_highlight(); };
        s.shade_release = [](void *) { mm_brender_material_shade_clear(); };
        s.depth_end = [](void *) { BrZbEnd(); };
        s.runtime_end = [](void *) { BrEnd(); };
        return s;
    }
};
MMResourceCache *Preview::Impl::Resolve(const TAGOnFile &tag)
{
    if (auto found = mm_preview_session_resolve_cache(&session, tag.sid, tag.ctg, tag.cno))
        return found;
    DescribeMissingResource(tag);
    return nullptr;
}
bool Preview::Impl::ResolveGraph(const TAGOnFile &tag, MMMovieSessionGraph &graph)
{
    if (mm_preview_session_resolve_graph(&session, tag.sid, tag.ctg, tag.cno, &graph))
        return true;
    DescribeMissingResource(tag);
    return false;
}
void Preview::Impl::DescribeMissingResource(const TAGOnFile &tag)
{
    resolveError = "Missing source " + std::to_string(tag.sid) + ": " + Identity({tag.ctg, tag.cno}) +
                   ". Add the content archive for this source.";
}
Preview::Impl::~Impl()
{
    SessionHost host = {nullptr, this};
    auto services = host.Services();
    mm_preview_session_dispose(&session, &services);
}
#endif
