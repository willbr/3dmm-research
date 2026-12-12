#include "animation_request.h"
#include "archive_file.h"
#include "journal_owner.h"
#include "mm/actor_archive.h"
#include "mm/movie_scene_journal.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include "mm/preview_session.h"

typedef char MarcusAnimationPathLimit[(int)MARCUS_PATH_MAX_POINTS == (int)MM_ACTOR_ANIMATION_MAX_POINTS ? 1 : -1];

int marcus_apply_animation_edit(const MarcusAnimationEdit *request, int object, const MMActorAnimation *edit,
                                const MarcusActorTrackHost *host, int *write_status)
{
    const MMPreviewActorInfo *actor;
    MMMovieActorTrackEdit track = {0};
    MMMovieSceneRange range;
    MMActorAnimationRange written;
    MMPreviewTrackDraftArchive archive;
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    MMI32 previous_actor_last;
    int status;

    if (!edit)
        return MARCUS_TRACK_FAILED;
    if (!marcus_actor_edit_scene(&request->scene, &track.scene) || object < 0 ||
        (MMU32)object >= request->objects->count)
        return MARCUS_ANIMATION_SELECTION;
    actor = mm_preview_object_rows_data(request->objects) + object;
    if (!actor->visible)
        return MARCUS_ANIMATION_SELECTION;
    track.actor = actor->number;
    previous_actor_last = actor->last;
    if (host->cancel_previews(host->context) <= 0)
        return MARCUS_TRACK_FAILED;
    track.file = marcus_stage_actor_track(host->temporary_parent, &profile, &archive);
    if (!track.file)
        return MARCUS_TRACK_FAILED;
    *write_status = mm_preview_frame_write_actor_animation(request->session, (MMU32)object, edit, &archive,
                                                           &written, host->diagnostic);
    if (*write_status <= 0)
    {
        status = MARCUS_TRACK_WRITE;
        goto done;
    }

    track.with_route = 1;
    track.last = written.actor_last;
    range.scene = track.scene;
    range.first = request->scene.first;
    range.last = mm_actor_archive_animation_last(request->scene.last, previous_actor_last,
                                                 written.actor_last, written.edited_last);
    status = marcus_publish_actor_track(request->sources, request->retail_source, &track,
                                        range.last == request->scene.last ? NULL : &range, host);
    if (status == MARCUS_TRACK_OK)
        mm_preview_session_seek_playback(request->session);
done:
    marcus_file_lease_release(track.file);
    return status;
}

static void read_point(const void *points, size_t index, MMActorAnimationPoint *out)
{
    const MarcusPathPoint *point = (const MarcusPathPoint *)points + index;
    out->x = point->x;
    out->y = point->y;
    out->z = point->z;
}

int marcus_set_object_action(MarcusPlayer *player, int object, int action, int cel, int freeze)
{
    MMActorAnimation edit = {0};
    edit.kind = MM_ACTOR_ANIMATION_ACTION;
    edit.action = action;
    edit.cel = cel;
    edit.freeze = freeze != 0;
    edit.replace = 1;
    return marcus_edit_animation(player, object, &edit);
}

int marcus_tweak_object_path(MarcusPlayer *player, int object, float x, float y, float z)
{
    MMActorAnimation edit = {0};
    MarcusPathPoint point;
    point.x = x;
    point.y = y;
    point.z = z;
    edit.kind = MM_ACTOR_ANIMATION_TWEAK;
    edit.replace = 1;
    edit.points = &point;
    edit.point_count = 1;
    edit.read_point = read_point;
    return marcus_edit_animation(player, object, &edit);
}

int marcus_record_object_path(MarcusPlayer *player, int object, const MarcusPathPoint *points, int count, int replace)
{
    MMActorAnimation edit = {0};
    if (!points || count <= 0 || count > MARCUS_PATH_MAX_POINTS)
        return marcus_edit_animation(player, object, NULL);
    edit.kind = MM_ACTOR_ANIMATION_RECORD;
    edit.replace = replace != 0;
    edit.points = points;
    edit.point_count = (size_t)count;
    edit.read_point = read_point;
    return marcus_edit_animation(player, object, &edit);
}
