#ifndef MARCUS_ARCHIVE_FILE_H
#define MARCUS_ARCHIVE_FILE_H
#include "mm/movie_archive_edit.h"
#include "mm/movie_publish.h"
#include "mm/native_archive_file.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { MARCUS_WORKING_MOVIE, MARCUS_WORKING_BOARD, MARCUS_WORKING_TIMING, MARCUS_WORKING_PREVIEW };
typedef struct MarcusWorkingFiles
{
    void *context;
    /* Only OK transfers ownership of the new directory and the candidate path. */
    MMMovieStageResult (*reserve)(void *, const char *directory, const char *leaf);
    int (*copy_writable)(void *);
} MarcusWorkingFiles;

/* The caller's file lease owns the candidate after reservation, even if copying fails.
 * The stamp is a decimal clock value supplied by the filesystem host. */
int marcus_archive_stage_working_file(int kind, const char *stamp, int copy_source, const MarcusWorkingFiles *);

struct MMTextHost;
/* Start with a zeroed input. Failure preserves the current input. */
int marcus_archive_input_open_profile(MMNativeArchiveInput *, const char *path, const MMPrivateArchiveProfile *);
/* Read a counted archive name into a bounded UTF-8 buffer. Return the bytes
 * written. Sound assets retain their historical byte truncation. */
size_t marcus_archive_name_utf8(MMArchiveReader *, MMU32 position, const MMPrivateArchiveProfile *,
                                const struct MMTextHost *, char *output, size_t capacity, int whole_characters);
/* Encode one counted legacy string, terminating the output and truncating at
 * a character boundary. On invalid UTF-16, written stays unchanged. */
int marcus_archive_text_utf8(const struct MMTextHost *, const void *text, size_t bytes, int encoding,
                             char *output, size_t capacity, size_t *written);
int marcus_archive_source_utf8(const MMMovieSourceName *, const MMPrivateArchiveProfile *,
                               const struct MMTextHost *, char output[MM_MOVIE_SOURCE_NAME_BYTES], size_t *written);
const char *marcus_archive_directory_error(int status, int payload);

struct MarcusObject;
struct MMMovieActorMembership;
typedef struct MarcusArchiveClipboard MarcusArchiveClipboard;
typedef struct MarcusClipboardError
{
    const char *message;
    int actor, source, scene, registration;
} MarcusClipboardError;

/* Prepare a mounted actor draft in a fresh archive. The input clipboard stays
 * reusable. The caller assigns the actor, scene and mounted source in member. */
int marcus_archive_prepare_paste(const MarcusArchiveClipboard *, const char *track, const char *candidate,
    struct MMMovieActorMembership *, MMI32 frame, MMI32 retail_source, void *, MMMovieArchiveAssignSource *,
    const MMPrivateArchiveProfile *, const struct MMTextHost *, MMU32 creator, MarcusClipboardError *);
void marcus_archive_clipboard_destroy(MarcusArchiveClipboard *);

struct MMMovieActorTextEdit;
struct MMMoviePoseJournal;
struct MMMovieTextJournal;
struct MMMovieActorTrackJournal;
struct MMMovieSceneDefinitions;
struct MMMovieSceneOrder;
struct MMMovieRangeJournal;
struct MMMovieActorMembershipJournal;
struct MMMovieCameraJournal;
struct MarcusBoardStore;
enum { MARCUS_ARCHIVE_TEXT_OPEN = -1 };

typedef struct MarcusArchiveDrafts
{
    void *context;
    /* Open a retained journal file for reading and transfer the archive reference. */
    MMPrivateArchive *(*open)(void *, const void *file);
    const struct MMTextHost *text;
} MarcusArchiveDrafts;

typedef struct MarcusArchiveActorResult
{
    int status, text, text_detail, track;
} MarcusArchiveActorResult;

typedef struct MarcusArchiveActorCopy
{
    const char *movie, *templates;
    const struct MarcusObject *object;
    MMU32 scene;
    MMI32 frame, first, last;
    const struct MMMovieActorMembershipJournal *members;
    const struct MMMoviePoseJournal *poses;
    const struct MMMovieTextJournal *texts;
    const struct MMMovieActorTrackJournal *tracks;
} MarcusArchiveActorCopy;

typedef struct MarcusArchiveCopyResult
{
    MarcusClipboardError transfer;
    MarcusArchiveActorResult pose;
    int insertion, status, detail;
} MarcusArchiveCopyResult;

/* Write the selected actor and its journal edits into a fresh private archive.
 * Publish the clipboard only after saving its track and retained assets. */
MarcusArchiveClipboard *marcus_archive_copy_object(const char *candidate, const MarcusArchiveActorCopy *,
    const MarcusArchiveDrafts *, const MMPrivateArchiveProfile *, MMU32 creator, MarcusArchiveCopyResult *);

typedef struct MarcusArchiveMovieEdits
{
    const struct MMMovieSceneDefinitions *scenes;
    const struct MMMovieSceneOrder *order;
    const struct MarcusBoardStore *boards;
    const struct MMMovieRangeJournal *ranges;
    const struct MMMovieActorMembershipJournal *members;
    const struct MMMoviePoseJournal *poses;
    const struct MMMovieTextJournal *texts;
    const struct MMMovieActorTrackJournal *tracks;
    const struct MMMovieCameraJournal *cameras;
    const struct MMMovieSceneArchiveJournal *sounds;
    const struct MMMovieSceneArchiveJournal *captions;
} MarcusArchiveMovieEdits;

enum
{
    MARCUS_MATERIALIZE_OK, MARCUS_MATERIALIZE_SCENE,
    MARCUS_MATERIALIZE_SOURCE, MARCUS_MATERIALIZE_BOARD, MARCUS_MATERIALIZE_FRAME,
    MARCUS_MATERIALIZE_LIBRARY, MARCUS_MATERIALIZE_TEXT_OPEN, MARCUS_MATERIALIZE_TEXT_NAME,
    MARCUS_MATERIALIZE_INSERT, MARCUS_MATERIALIZE_REMOVE, MARCUS_MATERIALIZE_PASTE, MARCUS_MATERIALIZE_MEMORY, MARCUS_MATERIALIZE_ACTOR,
    MARCUS_MATERIALIZE_ROLLCALL, MARCUS_MATERIALIZE_SCENE_SOUND, MARCUS_MATERIALIZE_CAPTIONS
};
typedef struct MarcusArchiveMovieResult
{
    int archive_status, edit_result, status, detail;
    const char *board_error;
    MarcusArchiveActorResult actor;
    MarcusClipboardError paste;
} MarcusArchiveMovieResult;

typedef struct MarcusArchiveMovieSave
{
    const char *source, *destination, *templates;
    const MarcusArchiveMovieEdits *edits;
    const MarcusArchiveDrafts *drafts;
    const MMPrivateArchiveProfile *profile;
    MMU32 creator;
    MMMovieCopyFormat format;
    void *context;
    int (*bundle)(void *, const char *inner_movie, const char *candidate);
} MarcusArchiveMovieSave;

/* The source is the native archive inside any input container, or an empty
 * string for an untitled movie. The bundle writer receives a private editable
 * inner movie when edits were applied. A pristine inner movie is read-only. */
MMMoviePublishResult marcus_archive_save_movie(const MarcusArchiveMovieSave *, MarcusArchiveMovieResult *);

#ifdef __cplusplus
}
#include <filesystem>
#include <memory>
using MarcusArchive = std::unique_ptr<MMPrivateArchive, decltype(&mm_private_archive_close)>;
MarcusArchive MarcusOpenArchive(const std::filesystem::path &, int mode);
class String;
MMChunkNameValue MarcusArchiveName(String &, void *wire);
#endif
#endif
