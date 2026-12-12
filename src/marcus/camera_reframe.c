#include "camera_reframe.h"
#include "actor_track_edit.h"
#include "archive_file.h"
#include "journal_owner.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include "mm/preview_session.h"
#include "mm/scene_reframe.h"

static int stage_actor(const MarcusReframeRequest *request, MMU32 scene, MMU32 index,
                       const MMSceneReframeTransform *transform, MMMovieActorTrackJournal *tracks, MMMoviePoseJournal *poses,
                       const MarcusReframeHost *host)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    MMPreviewActorInfo actor;
    MMMovieActorTrackEdit edit = {0};
    MMPreviewTrackDraftArchive archive;
    int status;

    if (!mm_preview_object_at(&request->session->live, (MMI32)index, &actor))
        return MM_SCENE_REFRAME_ACTOR;
    if (!actor.has_lifetime)
        return MM_SCENE_REFRAME_OK;
    edit.file = marcus_stage_actor_track(host->temporary_parent, &profile, &archive);
    if (!edit.file)
        return MARCUS_REFRAME_FAILED;
    status = mm_preview_frame_write_reframed_actor(request->session, index, transform, &archive,
                                                   host->diagnostics->timeline);
    if (status < 0)
        status = MARCUS_REFRAME_FAILED;
    if (status != MM_SCENE_REFRAME_OK)
        goto done;
    if (!mm_movie_source_ids_take(request->sources, request->retail_source, &edit.source))
    {
        status = MARCUS_REFRAME_SOURCE;
        goto done;
    }
    edit.scene = scene;
    edit.actor = actor.number;
    edit.with_route = 1;
    edit.last = actor.last;
    if (!mm_movie_track_journal_set(tracks, &edit) || !mm_movie_pose_journal_clear_shape(poses, scene, actor.number))
        status = MARCUS_REFRAME_MEMORY;
done:
    marcus_file_lease_release(edit.file);
    return status;
}

int marcus_reframe_scene(const MarcusReframeRequest *request, const MarcusImage *work, const MarcusReframeHost *host)
{
    MMPreviewSession *session = request->session;
    const MMI32 selected = session->playback.selected;
    const MMU32 count = session->live.original_actors;
    MMPreviewProjection camera;
    MMSceneReframeCamera work_camera, fixed_camera;
    MMSceneReframeTransform transform;
    MarcusTrackJournalOwner *tracks;
    MarcusPoseJournalOwner *poses;
    MMMovieActorTrackJournal *track_draft;
    MMMoviePoseJournal *pose_draft;
    MMU32 scene, index;
    int status;

    if (selected < 0 || (size_t)selected >= request->scene_count || !session->live.status.ready ||
        !session->live.status.scene || !count)
        return MM_SCENE_REFRAME_EMPTY;
    if (!work || work->scene != selected || work->frame != request->frame || work->document != request->document ||
        work->authored_camera || !work->projection.valid || work->projection.orthographic)
        return MARCUS_REFRAME_VIEW;
    host->diagnostics->begin(NULL);
    if (mm_preview_frame_camera_projection(session, request->camera, &camera) != MM_PREVIEW_CAMERA_OK ||
        !camera.valid || camera.orthographic)
        return MARCUS_REFRAME_CAMERA;
    if (host->cancel_previews(host->context) <= 0)
        return MARCUS_REFRAME_FAILED;

    work_camera.transform = work->projection.transform;
    work_camera.vertical_fov = work->projection.vertical_fov;
    work_camera.aspect = work->projection.aspect;
    fixed_camera.transform = camera.transform;
    fixed_camera.vertical_fov = camera.vertical_fov;
    fixed_camera.aspect = camera.aspect;
    status = mm_scene_reframe_transform(&work_camera, &fixed_camera, &transform);
    if (status != MM_SCENE_REFRAME_OK)
        return status;

    scene = (MMU32)request->scenes[selected].chunk;
    tracks = marcus_track_owner_create(host->tracks);
    if (!tracks)
        return MARCUS_REFRAME_MEMORY;
    poses = marcus_pose_owner_create(host->poses);
    if (!poses)
    {
        status = MARCUS_REFRAME_MEMORY;
        goto done;
    }
    track_draft = marcus_track_owner_draft(tracks);
    pose_draft = marcus_pose_owner_draft(poses);
    for (index = 0; index < count; ++index)
    {
        status = stage_actor(request, scene, index, &transform, track_draft, pose_draft, host);
        if (status != MM_SCENE_REFRAME_OK)
            goto done;
    }
    status = host->commit(host->context, tracks, poses) > 0 ? MM_SCENE_REFRAME_OK : MARCUS_REFRAME_FAILED;
    if (status == MM_SCENE_REFRAME_OK)
        mm_preview_session_seek_playback(session);
done:
    marcus_pose_owner_release(poses);
    marcus_track_owner_release(tracks);
    return status;
}
