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
            case MM_PREVIEW_SESSION_ARCHIVE_PATH:
                Fail(*error, ErrorCode::invalid_path, "Enter a file path.");
                break;
            case MM_PREVIEW_SESSION_ARCHIVE_OPEN:
                Fail(*error, ErrorCode::open_failed, "Cannot open this file as a chunky archive.");
                break;
            }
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
            Internal::ClearDiagnostic();
        };
        s.healthy = [](void *) -> int { return !Internal::AssertionFailed(); };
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
std::string Preview::Impl::MissingResource(const char *fallback) const
{
    if (!session.has_missing_resource)
        return fallback;
    const auto &tag = session.missing_resource;
    return "Missing source " + std::to_string(tag.sid) + ": " + Identity({tag.type, tag.number}) +
           ". Add the content archive for this source.";
}
#endif
