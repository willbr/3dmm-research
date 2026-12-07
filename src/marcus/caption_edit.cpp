#include "caption_edit.h"
#include "scene_edit.h"
#include "archive_file.h"
#include "live_edits.h"
#include "platform_text.h"
#include "private_archive_host.h"
#include "movie_fonts.h"
#include "studio_caption_fonts.h"
#include <exception>
#include <new>
#include <stdexcept>
#include "soc_core.h"
#undef size
ASSERTNAME

namespace
{
void Require(bool ok, const char *message)
{
    if (!ok) throw std::runtime_error(message);
}
}

void MarcusCheckTextArchive(int status)
{
    static const char *const messages[] = {
        nullptr,
        "Cannot read the scene's text box list.",
        "The scene's text box list is invalid.",
        "Cannot allocate the scene's text box list.",
        "Cannot resolve or link a native 2D text box.",
        "The selected 2D text box has changed.",
        "Cannot save the native 2D text.",
        "Cannot save the scene's text box list."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_SCENE_ARCHIVE_TEXT_WRITE_START + 1,
                  "text archive diagnostics");
    Require(status == MM_SCENE_ARCHIVE_TEXT_OK, messages[status]);
}

namespace
{
void CheckCaptionEdit(int status)
{
    static const char *const messages[] = {
        nullptr,
        "The 2D text width and height must be between 1 and 4096 pixels.",
        "The 2D text position or frame range is out of range.",
        "Choose a visible frame range within the scene.",
        "2D font size must be between 4 and 255 pixels.",
        "Choose left, center or right alignment.",
        "Cannot allocate the 2D text formatting.",
        "Cannot retain the 2D text formatting.",
        "Cannot retain the first characters' formatting.",
        nullptr,
        "Enter text for the new box within the length limit.",
        "Cannot allocate the 2D text properties.",
        "This font name cannot be represented in a native 3DMM text box.",
        "Enter a font family of 1 to 255 characters in UTF-8.",
        "The 2D text is too long to edit.",
        "Cannot read the 2D text.",
        "Cannot decode the 2D text encoding.",
        "Enter valid UTF-8 within the 2D text length limit.",
        "Cannot apply the 2D text formatting.",
        "Cannot copy the selected 2D text box.",
        "Cannot allocate a new 2D text box.",
        "Cannot save the native 2D text.",
        "Cannot save the native 2D text box.",
        "Cannot read the authored text box.",
        "Cannot prepare the 2D text preview.",
        "Cannot allocate the 2D text preview."
    };
    static_assert(sizeof(messages) / sizeof(messages[0]) == MM_CAPTION_EDIT_PREVIEW_MEMORY + 1,
                  "caption edit diagnostics");
    Require(status == MM_CAPTION_EDIT_OK, messages[status]);
}

}

void MarcusReadCaptionFonts(MarcusCaptionList &list, const MarcusBundledFonts *bundled)
{
    if (!marcus_caption_catalog_fonts(&list, mm_studio_file_font_host(), marcus_bundled_fonts_sources(bundled),
                                      KauaiText::Services(), sizeof(achar)))
        throw std::bad_alloc();
}

MarcusCaptionList *MarcusReadLiveCaptions(const MarcusCaptionLive &live, const MMMovieSceneDefinitions &added,
    const MMPreviewSession &session, const std::filesystem::path *authored, const std::function<bool()> &cancel)
{
    struct Read
    {
        const std::filesystem::path *authored;
        const std::function<bool()> &cancel;
        std::string path;
        std::exception_ptr failure;
    } read{authored, cancel, {}, {}};
    const auto profile = KauaiPrivateArchiveProfile();
    const MarcusCaptionReadHost host{&read,
        [](void *p) -> int {
            auto &read = *static_cast<Read *>(p);
            try { return read.cancel(); }
            catch (...) { read.failure = std::current_exception(); return 0; }
        },
        [](void *p, const void *draft) -> const char * {
            auto &read = *static_cast<Read *>(p);
            try
            {
                const auto *path = draft ? &MarcusEditFile::File(draft)->path : read.authored;
                if (path)
                    read.path = path->u8string();
                return read.path.c_str();
            }
            catch (...) { read.failure = std::current_exception(); return nullptr; }
        }, &profile, KauaiText::Services()};
    MarcusCaptionList *list;
    int detail;
    const int status = marcus_caption_live_catalog(&live, &added, &session, &host, &list, &detail);
    if (read.failure)
        std::rethrow_exception(read.failure);
    switch (status)
    {
    case MARCUS_CAPTION_CATALOG_OK: return list;
    case MARCUS_CAPTION_CATALOG_CANCELLED: return nullptr;
    case MARCUS_CAPTION_CATALOG_ARCHIVE: MarcusCheckTextArchive(detail); return nullptr;
    case MARCUS_CAPTION_CATALOG_EDIT: CheckCaptionEdit(detail); return nullptr;
    case MARCUS_CAPTION_CATALOG_NO_SCENE: throw std::runtime_error("Open a scene before editing 2D text.");
    case MARCUS_CAPTION_CATALOG_RANGE: throw std::runtime_error("The scene has too many frames for the 2D text editor.");
    case MARCUS_CAPTION_CATALOG_OPEN: throw std::runtime_error("Cannot open the movie's 2D text.");
    case MARCUS_CAPTION_CATALOG_MEMORY: throw std::bad_alloc();
    case MARCUS_CAPTION_CATALOG_UTF8: throw std::runtime_error("Cannot encode the 2D text as UTF-8.");
    case MARCUS_CAPTION_CATALOG_TEXT_LIMIT: throw std::runtime_error("This 2D text cannot fit in the editor.");
    case MARCUS_CAPTION_CATALOG_FONT_LIMIT: throw std::runtime_error("The 2D text font name is too long.");
    default: throw std::runtime_error("Cannot read a native 2D text box.");
    }
}

void MarcusDraftCaption(const std::filesystem::path &path, const MarcusCaptionList &list, int index,
                        const MarcusCaptionOptions &options, const char *text, MMPreviewOwnedCaption &preview)
{
    const auto profile = KauaiPrivateArchiveProfile();
    const auto source = index >= 0 ? path.u8string() : std::string{};
    const MarcusCaptionDraftHost host{source.c_str(), &profile, KauaiText::Services(),
        [](void *) { PushErc(ercStnRead); Warn("bad String data"); }};
    int detail;
    switch (marcus_caption_catalog_draft(&list, index, &options, text, &host, &preview, &detail))
    {
    case MARCUS_CAPTION_CATALOG_OK: return;
    case MARCUS_CAPTION_CATALOG_EDIT: CheckCaptionEdit(detail); return;
    case MARCUS_CAPTION_CATALOG_MEMORY: throw std::bad_alloc();
    case MARCUS_CAPTION_CATALOG_OPEN: throw std::runtime_error("Cannot open the movie's 2D text.");
    default: throw std::runtime_error("Choose a valid 2D text box.");
    }
}

std::shared_ptr<MarcusMovieFile> MarcusWriteCaption(const std::filesystem::path &base, const MMMovieSceneArchiveEdit *prior,
    MMU32 &draftScene, const MarcusCaptionList &list, int index, const MarcusCaptionOptions *options, const char *text)
{
    const auto profile = KauaiPrivateArchiveProfile();
    const auto basePath = base.u8string();
    struct Copy
    {
        const MMMovieSceneArchiveEdit *prior;
        std::shared_ptr<MarcusMovieFile> file;
        std::exception_ptr failure;
    } copy{prior, {}, {}};
    const MarcusCaptionSaveHost host{&copy, [](void *p) -> MMPrivateArchive * {
        auto &copy = *static_cast<Copy *>(p);
        try
        {
            copy.file = copy.prior ? MarcusCopyMovie(MarcusEditFile::File(copy.prior->file)->path, nullptr) : MarcusCreateEventFile();
            return MarcusOpenArchive(copy.file->path, copy.prior ? MM_PRIVATE_ARCHIVE_EDIT : MM_PRIVATE_ARCHIVE_CREATE).release();
        }
        catch (...)
        {
            copy.failure = std::current_exception();
            return nullptr;
        }
    }, base.empty() ? nullptr : basePath.c_str(), &profile, prior ? &prior->chunk : nullptr, KauaiText::Services(), kctgSoc};
    int detail;
    const int status = marcus_caption_catalog_save(&list, index, options, text, &host, &draftScene, &detail);
    if (copy.failure)
        std::rethrow_exception(copy.failure);
    switch (status)
    {
    case MARCUS_CAPTION_CATALOG_OK: return copy.file;
    case MARCUS_CAPTION_CATALOG_NO_CHANGE: return {};
    case MARCUS_CAPTION_CATALOG_EDIT: CheckCaptionEdit(detail); return {};
    case MARCUS_CAPTION_CATALOG_ARCHIVE: MarcusCheckTextArchive(detail); return {};
    case MARCUS_CAPTION_CATALOG_OPEN: throw std::runtime_error("Cannot open the movie's 2D text.");
    case MARCUS_CAPTION_CATALOG_SAVE: throw std::runtime_error("Cannot save the 2D text working copy.");
    default: throw std::runtime_error("Choose a valid 2D text box.");
    }
}
