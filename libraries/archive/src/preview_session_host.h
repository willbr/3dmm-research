#ifndef MM_PREVIEW_SESSION_HOST_H
#define MM_PREVIEW_SESSION_HOST_H
// Archive paths, diagnostics and BRender services for the C session.
struct Preview::Impl::SessionHost
{
    Preview *preview;
    Error *error = nullptr;
    const OpenStage *staging = nullptr;
    const OpenSource *source = nullptr;
    std::exception_ptr exception;
    bool preparationThrew = false;
    std::unique_ptr<Impl> candidate;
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
            return Preview::CheckSessionResult(result, nullptr, *error, content);
        if (exception)
            std::rethrow_exception(exception);
        return result == MM_PREVIEW_SESSION_OK;
    }
    int Report(int result, const MMChunkEntry *failed)
    {
        return Guard([&] {
            Preview::CheckSessionResult(result, failed, *error);
            return 1;
        });
    }
    MMPreviewArchiveProvider Archives()
    {
        MMPreviewArchiveProvider archives = {};
        if (preview && preview->_impl->storedArchives)
            archives.encoding = MM_TEXT_WINDOWS;
        else if (preview)
        {
            archives.context = this;
            archives.cache = Chunky::NativeSourceCacheServices();
            archives.open = [](void *v, const char *path, size_t bytes, MMNativeArchiveInput *out) {
                auto &h = *static_cast<SessionHost *>(v);
                return h.Guard([&] {
                    return Internal::ArchiveInput::OpenNative(path, bytes, *h.error, MM_NATIVE_ARCHIVE_PREVIEW,
                                                              {}, true, *out);
                });
            };
        }
        return archives;
    }
    MMPreviewSessionServices Services()
    {
        MMPreviewSessionServices s = {};
        mm_preview_frame_session_services(&s);
        s.context = this;
        s.archives = Archives();
        s.begin = [](void *v) {
            auto &h = *static_cast<SessionHost *>(v);
            *h.error = {};
            mm_native_diagnostics_clear_assertion();
        };
        s.healthy = [](void *) -> int { return !mm_native_diagnostics_assertion(); };
        s.report = [](void *v, int r, const MMChunkEntry *failed) {
            return static_cast<SessionHost *>(v)->Report(r, failed);
        };
        if (source && source->prepare)
            s.prepare_archive = [](void *v, MMArchiveReader *reader) {
                auto &h = *static_cast<SessionHost *>(v);
                const int result = h.Guard([&] { return h.source->prepare(h.source->context, reader, *h.error); });
                h.preparationThrew = result < 0;
                return result;
            };
        if (source && source->archive)
            s.assets_taken = [](void *v) {
                static_cast<SessionHost *>(v)->source->archive->ClearTransferredPreview();
            };
        s.prepare_candidate = [](void *v, MMPreviewSession *session) {
            auto &h = *static_cast<SessionHost *>(v);
            return h.Guard([&] {
                h.candidate.reset(new Impl(h.preview->_impl->storedArchives, session));
                return 1;
            });
        };
        if (staging)
            s.admit = [](void *v, MMPreviewSession *) {
                auto &h = *static_cast<SessionHost *>(v);
                auto &preview = h.staging->preview;
                auto placeholder = std::move(preview._impl);
                preview._impl = std::move(h.candidate);
                const int status = h.Guard([&] { return h.staging->admit(h.staging->context, *h.error); });
                h.candidate = std::move(preview._impl);
                preview._impl = std::move(placeholder);
                return status;
            };
        return s;
    }
};
#endif
