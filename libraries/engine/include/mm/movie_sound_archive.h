#ifndef MM_ENGINE_MOVIE_SOUND_ARCHIVE_H
#define MM_ENGINE_MOVIE_SOUND_ARCHIVE_H
#include "movie_archive_edit.h"
#include "movie_session.h"
#include "movie_timing_snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMMovieSoundArchiveResult
{
    MM_SOUND_ARCHIVE_OK,
    MM_SOUND_ARCHIVE_ROOT,
    MM_SOUND_ARCHIVE_ADOPT_SCENE,
    MM_SOUND_ARCHIVE_ADOPT_MOVIE,
    MM_SOUND_ARCHIVE_READ_FRAMES,
    MM_SOUND_ARCHIVE_INVALID_FRAMES,
    MM_SOUND_ARCHIVE_PACKET,
    MM_SOUND_ARCHIVE_NO_CUE,
    MM_SOUND_ARCHIVE_MEMORY,
    MM_SOUND_ARCHIVE_WRITE_FRAMES,
    MM_SOUND_ARCHIVE_LINK_FRAMES,
    MM_SOUND_ARCHIVE_READ_ACTOR,
    MM_SOUND_ARCHIVE_READ_TRACK,
    MM_SOUND_ARCHIVE_WRITE_TRACK,
    MM_SOUND_ARCHIVE_COPY_ACTOR,
    MM_SOUND_ARCHIVE_LINK_ACTOR
};

typedef struct MMMovieSoundArchiveCue
{
    MMI32 frame, source, actor, style, cel;
    MMU32 child, number;
    int queue, actor_sound;
} MMMovieSoundArchiveCue;

typedef struct MMMovieSoundArchiveEdit
{
    const MMMovieSoundArchiveCue *cue;
    const MMU32 *added; /* Optional imported MSND already in the private archive. */
    MMI32 frame, volume, style;
    int loop, queue, remove;
} MMMovieSoundArchiveEdit;

/* Applies one sound edit to a private archive. Imported sounds occupy the
 * first free MSND slots on the scene and movie. Editing a scene packet can
 * move it in time. Actor edits replace only this scene's actor instance. */
int mm_movie_archive_edit_sound(const MMMovieArchiveEditor *, MMU32 scene, const MMMovieSoundArchiveEdit *);

/* A private draft holds the scene frame group and any newly imported media.
 * prior_group names the existing group in the cloned draft, if present.
 * Otherwise take the stored scene's events or start empty for a new scene. */
int mm_scene_sound_draft_write(const MMMovieArchiveEditor *draft, const MMMovieArchiveEditor *base,
    MMU32 scene, const MMU32 *prior_group, MMI32 prior_source, MMI32 source,
    const MMMovieSoundArchiveEdit *, MMU32 *group);

struct MMPrivateArchive;
int mm_scene_sound_draft_store(struct MMPrivateArchive *movie, MMU32 scene, struct MMPrivateArchive *draft,
                               MMI32 source, MMU32 group);

/* Edit the selected occurrence in a private event table. local_source is
 * the mounted identity of a pasted actor's embedded sounds. The table owns
 * its tags through tags, which may be NULL for unopened archive events. */
struct MMActorEventTable;
struct MMTagServices;
int mm_actor_events_edit_sound(struct MMActorEventTable *, const MMMovieSoundArchiveEdit *,
                               const MMMovieTimingCue *selected, size_t occurrence, MMI32 local_source,
                               const struct MMTagServices *tags);

/* Before publishing any scene from a cloned movie, install its missing MSND
 * links using the cloned movie's bank. Explicit scene links take precedence.
 * The graph and editor borrow the same destination. The caller discards the
 * cloned graph on failure. */
int mm_movie_archive_link_imported_sounds(const MMMovieSessionGraph *, MMU32 movie, const MMChunkEdit *);

#ifdef __cplusplus
}
#endif
#endif
