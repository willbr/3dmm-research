#ifndef MARCUS_SCENE_EDIT_H
#define MARCUS_SCENE_EDIT_H
#include "movie_input.h"
#include "archive_file.h"
#include "journal_owner.h"

struct MarcusObjectClipboard
{
    MarcusFileRef file{nullptr, marcus_file_lease_release};
    std::unique_ptr<MarcusArchiveClipboard, decltype(&marcus_archive_clipboard_destroy)>
        track{nullptr, marcus_archive_clipboard_destroy};
};
std::unique_ptr<MarcusObjectClipboard> MarcusCopyObject(const MarcusArchiveActorCopy &);
void MarcusCheckClipboard(const MarcusClipboardError &);
void MarcusCheckReframe(int status);
void MarcusCheckTextName(int status);
std::shared_ptr<MarcusMovieFile> MarcusCopyMovie(const std::shared_ptr<MarcusMovieFile> &source);
void MarcusSaveMovieCopy(const std::filesystem::path &source, const std::filesystem::path &destination,
    MMMovieCopyFormat, const MarcusArchiveMovieEdits &,
    const std::filesystem::path &templates, const MMVmmDependencyList *,
    const std::vector<std::filesystem::path> &portableContent);
#endif
