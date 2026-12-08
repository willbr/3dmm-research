#ifndef MARCUS_SCENE_EDIT_H
#define MARCUS_SCENE_EDIT_H
#include "movie_input.h"
#include "live_edits.h"
#include "archive_file.h"

struct MarcusObjectClipboard
{
    std::shared_ptr<MarcusMovieFile> file;
    std::unique_ptr<MarcusArchiveClipboard, decltype(&marcus_archive_clipboard_destroy)>
        track{nullptr, marcus_archive_clipboard_destroy};
};
std::unique_ptr<MarcusObjectClipboard> MarcusCopyObject(const MarcusArchiveActorCopy &);
void MarcusCheckClipboard(const MarcusClipboardError &);
void MarcusCheckReframe(int status);
void MarcusCheckTextName(int status);
std::shared_ptr<MarcusMovieFile> MarcusCreateEventFile();
std::shared_ptr<MarcusMovieFile> MarcusCopyMovie(const std::shared_ptr<MarcusMovieFile> &source);
std::shared_ptr<MarcusMovieFile> MarcusCopyMovie(const std::filesystem::path &path,
                                              const std::shared_ptr<MarcusMovieFile> &source);
void MarcusSaveMovieCopy(const std::filesystem::path &source, const std::filesystem::path &destination,
    MMMovieCopyFormat, const MMMoviePoseJournal &, const MMMovieRangeJournal &, const MMMovieCameraJournal &,
    const MarcusSceneJournal &, const MMMovieActorMembershipJournal &, const MMMovieActorTrackJournal &, const MMMovieTextJournal &,
    const MarcusLiveEdits &,
    const std::filesystem::path &templates,
    const std::function<void(const std::filesystem::path &movie, const std::filesystem::path &candidate)> &bundle);
#endif
