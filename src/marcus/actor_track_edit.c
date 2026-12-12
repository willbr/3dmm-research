#include "actor_track_edit.h"
#include "journal_owner.h"
#include "movie_stage.h"
#include "mm/movie_data.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include "mm/preview_frame.h"

MarcusFileLease *marcus_stage_actor_track(const char *temporary_parent, const struct MMPrivateArchiveProfile *profile,
                                         MMPreviewTrackDraftArchive *archive)
{
    MarcusFileLease *file;
    if (marcus_stage_lease(MARCUS_WORKING_MOVIE, temporary_parent, NULL, NULL, &file) != MM_VMM_OK)
        return NULL;
    archive->path = marcus_file_lease_path(file);
    archive->profile = profile;
    archive->creator = MM_MOVIE_CREATOR;
    return file;
}

int marcus_publish_actor_track(MMMovieSourceIds *sources, MMI32 retail, MMMovieActorTrackEdit *track,
                              const MMMovieSceneRange *range, const MarcusActorTrackHost *host)
{
    MarcusTrackJournalOwner *tracks = marcus_track_owner_create(host->tracks);
    MarcusRangeJournalOwner *ranges = NULL;
    int result = MARCUS_TRACK_MEMORY;
    if (!tracks)
        return result;
    if (range && !(ranges = marcus_range_owner_create(host->ranges)))
        goto done;
    if (!mm_movie_source_ids_take(sources, retail, &track->source))
        result = MARCUS_TRACK_SOURCE;
    else if (mm_movie_track_journal_set(marcus_track_owner_draft(tracks), track) &&
             (!range || mm_movie_range_journal_set(marcus_range_owner_draft(ranges), range)))
        result = host->commit(host->context, track->scene, track->actor, tracks, ranges) > 0
            ? MARCUS_TRACK_OK : MARCUS_TRACK_FAILED;
done:
    marcus_range_owner_release(ranges);
    marcus_track_owner_release(tracks);
    return result;
}
