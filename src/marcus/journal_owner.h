#ifndef MARCUS_JOURNAL_OWNER_H
#define MARCUS_JOURNAL_OWNER_H

#include "mm/movie_scene_journal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusRangeJournalOwner MarcusRangeJournalOwner;
typedef struct MarcusPoseJournalOwner MarcusPoseJournalOwner;
typedef struct MarcusCameraJournalOwner MarcusCameraJournalOwner;
typedef struct MarcusSceneJournalOwner MarcusSceneJournalOwner;
typedef struct MarcusMembershipJournalOwner MarcusMembershipJournalOwner;
typedef struct MarcusTrackJournalOwner MarcusTrackJournalOwner;
typedef struct MarcusTextJournalOwner MarcusTextJournalOwner;
typedef struct MarcusSceneArchiveOwner MarcusSceneArchiveOwner;
typedef struct MarcusStoryboardOwner MarcusStoryboardOwner;
typedef struct MarcusFileLease MarcusFileLease;
struct MarcusBoardStore;
struct MMVmmWork;
struct MMMovieGeneratedSources;
struct MarcusBundledFonts;

typedef struct MarcusMoviePaths
{
    const char *path, *content_origin, *font_directory;
} MarcusMoviePaths;

typedef struct MarcusSceneJournal
{
    MMMovieSceneDefinitions definitions;
    MMMovieSceneOrder order;
} MarcusSceneJournal;

/* Create an empty journal or copy the supplied source. Retain and release are
 * thread-safe. Edit drafts before sharing them, then lend a read-only view while
 * keeping a reference. Draft access requires sole ownership. */
MarcusRangeJournalOwner *marcus_range_owner_create(const MMMovieRangeJournal *);
void marcus_range_owner_retain(MarcusRangeJournalOwner *);
void marcus_range_owner_release(MarcusRangeJournalOwner *);
const MMMovieRangeJournal *marcus_range_owner_read(const MarcusRangeJournalOwner *);
MMMovieRangeJournal *marcus_range_owner_draft(MarcusRangeJournalOwner *);

MarcusPoseJournalOwner *marcus_pose_owner_create(const MMMoviePoseJournal *);
void marcus_pose_owner_retain(MarcusPoseJournalOwner *);
void marcus_pose_owner_release(MarcusPoseJournalOwner *);
const MMMoviePoseJournal *marcus_pose_owner_read(const MarcusPoseJournalOwner *);
MMMoviePoseJournal *marcus_pose_owner_draft(MarcusPoseJournalOwner *);

MarcusCameraJournalOwner *marcus_camera_owner_create(const MMMovieCameraJournal *);
/* Clone and apply one cut. Failure releases the draft and preserves the source. */
MarcusCameraJournalOwner *marcus_camera_owner_stage(const MMMovieCameraJournal *, const MMMovieCameraEdit *);
void marcus_camera_owner_retain(MarcusCameraJournalOwner *);
void marcus_camera_owner_release(MarcusCameraJournalOwner *);
const MMMovieCameraJournal *marcus_camera_owner_read(const MarcusCameraJournalOwner *);
MMMovieCameraJournal *marcus_camera_owner_draft(MarcusCameraJournalOwner *);

/* The definition and edited order are copied and retained as one version. */
MarcusSceneJournalOwner *marcus_scene_owner_create(const MarcusSceneJournal *);
void marcus_scene_owner_retain(MarcusSceneJournalOwner *);
void marcus_scene_owner_release(MarcusSceneJournalOwner *);
const MarcusSceneJournal *marcus_scene_owner_read(const MarcusSceneJournalOwner *);
MarcusSceneJournal *marcus_scene_owner_draft(MarcusSceneJournalOwner *);

/* Take the native file payload, even on allocation failure. Release may run
 * on a worker. The payload stays valid while the caller holds a reference. */
MarcusFileLease *marcus_file_lease_create(void *payload, void (*release)(void *));
/* Copy a UTF-8 path into a lease that also owns a host payload. */
MarcusFileLease *marcus_file_lease_create_path(void *payload, void (*release)(void *), const char *path);
/* Copy the input paths. The payload keeps the supplied font catalogue
 * and all owned inputs alive. Omitted paths are exposed as empty strings. */
MarcusFileLease *marcus_file_lease_create_movie(void *payload, void (*release)(void *),
    const MarcusMoviePaths *, const struct MarcusBundledFonts *);
/* Take the workspace even on failure. Its reserved path is borrowed. */
MarcusFileLease *marcus_file_lease_take_work(struct MMVmmWork *, const char *path);
/* Keep the selected input with the workspace. The path may borrow from
 * either owner. Consume the workspace even on failure. */
struct MMMovieWorkingArchive;
MarcusFileLease *marcus_file_lease_take_archive(struct MMMovieWorkingArchive *, const MarcusFileLease *);
/* Copy the paths, retain the parent and consume the workspace and fonts
 * even on failure. If fonts is null, borrow the parent's catalogue. */
MarcusFileLease *marcus_file_lease_take_input(struct MMVmmWork *, const MarcusMoviePaths *,
                                            struct MarcusBundledFonts *fonts, const MarcusFileLease *parent);
const char *marcus_file_lease_path(const void *lease);
const void *marcus_file_lease_payload(const void *lease);
const MarcusMoviePaths *marcus_file_lease_movie_paths(const MarcusFileLease *);
const struct MarcusBundledFonts *marcus_file_lease_fonts(const MarcusFileLease *);
/* Populate generated source bindings before publishing the lease. */
struct MMMovieGeneratedSources *marcus_file_lease_generated(MarcusFileLease *);
void *marcus_file_lease_pin(const void *lease);
void marcus_file_lease_release(void *lease);
/* A cache observation preserves the control block only. Promotion returns
 * an ordinary owned lease while there is still a live owner. */
void marcus_file_lease_observe(MarcusFileLease *);
MarcusFileLease *marcus_file_lease_promote(MarcusFileLease *);
void marcus_file_lease_unobserve(MarcusFileLease *);
const MMMovieEditFileServices *marcus_file_lease_services(void);

/* A clone keeps the source journal's file services and retains each file. */
MarcusMembershipJournalOwner *marcus_membership_owner_create(const MMMovieActorMembershipJournal *);
void marcus_membership_owner_retain(MarcusMembershipJournalOwner *);
void marcus_membership_owner_release(MarcusMembershipJournalOwner *);
const MMMovieActorMembershipJournal *marcus_membership_owner_read(const MarcusMembershipJournalOwner *);
MMMovieActorMembershipJournal *marcus_membership_owner_draft(MarcusMembershipJournalOwner *);

MarcusTrackJournalOwner *marcus_track_owner_create(const MMMovieActorTrackJournal *);
void marcus_track_owner_retain(MarcusTrackJournalOwner *);
void marcus_track_owner_release(MarcusTrackJournalOwner *);
const MMMovieActorTrackJournal *marcus_track_owner_read(const MarcusTrackJournalOwner *);
MMMovieActorTrackJournal *marcus_track_owner_draft(MarcusTrackJournalOwner *);

MarcusTextJournalOwner *marcus_text_owner_create(const MMMovieTextJournal *);
void marcus_text_owner_retain(MarcusTextJournalOwner *);
void marcus_text_owner_release(MarcusTextJournalOwner *);
const MMMovieTextJournal *marcus_text_owner_read(const MarcusTextJournalOwner *);
MMMovieTextJournal *marcus_text_owner_draft(MarcusTextJournalOwner *);

MarcusSceneArchiveOwner *marcus_scene_archive_owner_create(const MMMovieSceneArchiveJournal *);
void marcus_scene_archive_owner_retain(MarcusSceneArchiveOwner *);
void marcus_scene_archive_owner_release(MarcusSceneArchiveOwner *);
const MMMovieSceneArchiveJournal *marcus_scene_archive_owner_read(const MarcusSceneArchiveOwner *);
MMMovieSceneArchiveJournal *marcus_scene_archive_owner_draft(MarcusSceneArchiveOwner *);

MarcusStoryboardOwner *marcus_storyboard_owner_create(const struct MarcusBoardStore *);
void marcus_storyboard_owner_retain(MarcusStoryboardOwner *);
void marcus_storyboard_owner_release(MarcusStoryboardOwner *);
const struct MarcusBoardStore *marcus_storyboard_owner_read(const MarcusStoryboardOwner *);
struct MarcusBoardStore *marcus_storyboard_owner_draft(MarcusStoryboardOwner *);

#ifdef __cplusplus
}
#include <memory>
using MarcusFileRef = std::unique_ptr<MarcusFileLease, decltype(&marcus_file_lease_release)>;
#endif
#endif
