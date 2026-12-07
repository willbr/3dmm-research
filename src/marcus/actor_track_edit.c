#include "actor_track_edit.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"

int marcus_publish_actor_track(MMMovieSourceIds *sources, MMI32 retail, MMMovieActorTrackEdit *track,
                              const MMMovieSceneRange *range, const MarcusActorTrackHost *host)
{
    MarcusActorTrackDraft draft;

    if (host->begin(host->context, range != NULL, &draft) <= 0)
        return MARCUS_TRACK_FAILED;
    if (!mm_movie_source_ids_take(sources, retail, &track->source))
        return MARCUS_TRACK_SOURCE;
    if (!mm_movie_track_journal_set(draft.tracks, track) || (range && !mm_movie_range_journal_set(draft.ranges, range)))
        return MARCUS_TRACK_MEMORY;
    return host->commit(host->context, track->scene, track->actor) > 0 ? MARCUS_TRACK_OK : MARCUS_TRACK_FAILED;
}
