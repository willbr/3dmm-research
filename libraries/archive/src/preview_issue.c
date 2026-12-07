#include "mm/preview_issue.h"
#include "mm/actor_animation.h"
#include "mm/chunk_metadata.h"
#include "mm/preview_admission.h"
#include "mm/preview_draft.h"
#include "mm/preview_frame.h"
#include "mm/preview_media.h"
#include "mm/preview_metadata.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "mm/preview_timeline.h"
#include <stdio.h>

static int report(MMPreviewIssue *issue, MMPreviewIssueCode code, const char *message)
{
    issue->code = code;
    issue->message = message;
    return 0;
}

static int report_signal(MMPreviewIssue *issue, MMPreviewSignal value)
{
    issue->signal = value;
    return 0;
}

static const char *missing_frame_resource(const MMPreviewSession *session, const char *fallback, MMPreviewIssue *issue)
{
    char label[MM_CHUNK_IDENTITY_CAPACITY];
    if (!session->has_missing_resource)
        return fallback;
    mm_chunk_identity(session->missing_resource.type, session->missing_resource.number, label);
    sprintf(issue->detail, "Missing source %ld: %s. Add the content archive for this source.",
            (long)session->missing_resource.sid, label);
    return issue->detail;
}

static const char *actor_child_message(MMU32 child, MMPreviewIssue *issue)
{
    sprintf(issue->detail, "Scene references missing actor child %lu.", (unsigned long)child);
    return issue->detail;
}

static const char *sound_message(MMU32 type, MMU32 number, MMPreviewIssue *issue)
{
    char label[MM_CHUNK_IDENTITY_CAPACITY];
    mm_chunk_identity(type, number, label);
    sprintf(issue->detail, "Cannot decode sound %s.", label);
    return issue->detail;
}

static int frame_result(const MMPreviewSession *session, int result, MMPreviewIssue *issue)
{
    switch (result)
    {
    case MM_PREVIEW_LIVE_OK:
        return 1;
    case MM_PREVIEW_LIVE_MEMORY:
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    case MM_PREVIEW_LIVE_SEEK_MEMORY:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory to evaluate scene frame.");
    case MM_PREVIEW_LIVE_FRAME:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Scene frame is out of range.");
    case MM_PREVIEW_LIVE_CAMERA_INDEX:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Background camera is out of range.");
    case MM_PREVIEW_LIVE_CAMERA:
        return !issue->existing_error &&
               report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot load the background camera and depth image.");
    default:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, missing_frame_resource(session, "Cannot evaluate this scene frame.", issue));
    }
}

int mm_preview_issue_session_result(int result, const MMChunkEntry *failed, int content, MMPreviewIssue *issue)
{
    switch (result)
    {
    case MM_PREVIEW_SESSION_OK:
        return 1;
    case MM_PREVIEW_SESSION_MEMORY:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY,
                    content ? "Insufficient memory to load content archive."
                            : "Insufficient memory to open preview resources.");
    case MM_PREVIEW_SESSION_TRANSFER:
        report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Open the movie archive before transferring it to preview.");
        break;
    case MM_PREVIEW_SESSION_PALETTE_MISSING:
        report(issue, MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT,
             "Resources must contain the GLCR/0 palette from 3dmovie.chk.");
        break;
    case MM_PREVIEW_SESSION_PALETTE:
        report(issue, MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT,
             "Resources require a 256-colour GLCR/0 palette and TMAP/0 shade table.");
        break;
    case MM_PREVIEW_SESSION_RUNTIME:
        report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Another preview owns the BRender runtime. Close it first.");
        break;
    case MM_PREVIEW_SESSION_CACHE:
        report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot initialize the asset resource reader.");
        break;
    case MM_PREVIEW_SESSION_SHADE:
        report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot load the resource shade table.");
        break;
    case MM_PREVIEW_SESSION_CONTENT_ARGUMENT:
        report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT,
             "Open preview resources and specify a positive content source ID.");
        break;
    case MM_PREVIEW_SESSION_CONTENT_CACHE:
        report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot initialize the content resource reader.");
        break;
    case MM_PREVIEW_SESSION_BUDGET_HEADER:
        report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Invalid compressed preview dependency.");
        break;
    case MM_PREVIEW_SESSION_BUDGET_LIMIT:
        if (failed)
        {
            issue->has_chunk = 1;
            issue->type = failed->type;
            issue->number = failed->number;
        }
        report(issue, MM_PREVIEW_ISSUE_RESOURCE_LIMIT,
             "Preview archives are limited to 64 MiB per chunk and 512 MiB of decoded dependencies.");
        break;
    case MM_PREVIEW_SESSION_ARCHIVE_PATH:
        report(issue, MM_PREVIEW_ISSUE_INVALID_PATH, "Enter a file path.");
        break;
    case MM_PREVIEW_SESSION_ARCHIVE_OPEN:
        report(issue, MM_PREVIEW_ISSUE_OPEN_FAILED, "Cannot open this file as a chunky archive.");
        break;
    }
    return 0;
}

int mm_preview_issue_actor_move(int result, int absolute, MMPreviewIssue *issue)
{
    issue->clear_error = 1;
    if (result == -1)
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    return result > 0 || report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT,
                             absolute ? "The object placement is out of range." :
                                        "Select a visible object and a position within +/-32700 world units.");
}

int mm_preview_issue_actor_shape_read(int result, MMPreviewIssue *issue)
{
    issue->clear_error = 1;
    return result || report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a scene object first.");
}

int mm_preview_issue_actor_shape_edit(int result, MMPreviewIssue *issue)
{
    issue->clear_error = 1;
    switch (result)
    {
    case MM_PREVIEW_SHAPE_OK: return 1;
    case -1:
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    case MM_PREVIEW_FRAME_SHAPE_NO_OBJECT:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a scene object first.");
    case MM_PREVIEW_SHAPE_SCALE:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Size must be between 1% and 1000%.");
    case MM_PREVIEW_SHAPE_ROTATION:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Invalid object rotation.");
    case MM_PREVIEW_SHAPE_REFLECTION:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Object rotation cannot mirror or collapse an axis.");
    case MM_PREVIEW_SHAPE_AXES:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Rotation must be orthonormal.");
    default:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot transform the selected object.");
    }
}

int mm_preview_issue_actor_text_result(int status, MMPreviewIssue *issue)
{
    if (status < 0)
        return report_signal(issue, MM_PREVIEW_SIGNAL_TEXT_ENCODING);
    return status > 0 || report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a 3D text object first.");
}

int mm_preview_issue_text_draft_result(int status, MMPreviewIssue *issue)
{
    switch (status)
    {
    case MM_PREVIEW_DRAFT_OK: return 1;
    case MM_PREVIEW_DRAFT_MATERIAL_READ: return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read the text material.");
    case MM_PREVIEW_DRAFT_MATERIAL_INVALID: return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Material lighting or texture placement is out of range.");
    case MM_PREVIEW_DRAFT_MATERIAL_FETCH: return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot copy the text material.");
    case MM_PREVIEW_DRAFT_MATERIAL_PATH: return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Invalid text material path.");
    case MM_PREVIEW_DRAFT_MATERIAL_WRITE: return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot write the text material.");
    case MM_PREVIEW_DRAFT_MATERIAL_SAVE: return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot save the text material.");
    case MM_PREVIEW_DRAFT_FONT_SOURCE: return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot copy the preview font.");
    case MM_PREVIEW_DRAFT_FONT_MISSING:
        issue->signal = MM_PREVIEW_SIGNAL_MISSING_FONT;
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot prepare the preview font.");
    case MM_PREVIEW_DRAFT_FONT_WRITE: return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot prepare the preview font.");
    case MM_PREVIEW_DRAFT_FONT_SAVE: return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot link the preview font.");
    default: return 0;
    }
}

int mm_preview_issue_actor_animation_draft(int status, MMPreviewIssue *issue)
{
    if (status == -1)
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    return status > 0 ||
        report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot apply the animation edit. Check the action and path bounds.");
}

int mm_preview_issue_actor_costume_draft(int status, MMPreviewIssue *issue)
{
    if (status == -1)
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    return status > 0 ||
        report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot write this costume change.");
}

int mm_preview_issue_actor_replay(const MMPreviewSession *session, int status, int camera, MMPreviewIssue *issue)
{
    issue->clear_error = 1;
    if (status > 0)
        return 1;
    if (camera != MM_PREVIEW_CAMERA_OK)
        return mm_preview_issue_camera_selection(camera, issue);
    if (status == -1)
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory to edit the actor.");
    return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, missing_frame_resource(session, "Cannot apply the actor edit.", issue));
}

int mm_preview_issue_asset_admission(const MMPreviewSession *session, const MMPreviewAdmission *p, int r, MMPreviewIssue *issue)
{
    if (r == MM_PREVIEW_ADMIT_MEMORY)
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory to load preview asset.");
    if (p->mark_chunk)
    {
        issue->has_chunk = 1;
        issue->type = p->type;
        issue->number = p->number;
    }
    if (p->seek_status != MM_PREVIEW_LIVE_OK)
        return frame_result(session, p->seek_status, issue);
    switch (r)
    {
    case MM_PREVIEW_ADMIT_OK:
        return 1;
    case MM_PREVIEW_ADMIT_CACHE:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Open preview resources first.");
    case MM_PREVIEW_ADMIT_VIRTUAL_BACKGROUND:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot load the new scene background.");
    case MM_PREVIEW_ADMIT_SCENE_HEADER:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read the scene header.");
    case MM_PREVIEW_ADMIT_START_MISSING:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Scene start events are missing.");
    case MM_PREVIEW_ADMIT_START_READ:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read scene start events.");
    case MM_PREVIEW_ADMIT_ACTOR_CHILD:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED,
                    actor_child_message(p->detail, issue));
    case MM_PREVIEW_ADMIT_BACKGROUND:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED,
                    session->has_missing_resource ? missing_frame_resource(session, "", issue) : "Cannot load scene background.");
    case MM_PREVIEW_ADMIT_FRAME_MISSING:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Scene frame events are missing.");
    case MM_PREVIEW_ADMIT_FRAME_READ:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read scene frame events.");
    case MM_PREVIEW_ADMIT_CAPTION:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read a scene caption.");
    case MM_PREVIEW_ADMIT_ACTOR_HEADER:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read the actor header.");
    case MM_PREVIEW_ADMIT_OFFSTAGE:
        return report(issue, MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT,
                    "This actor has no on-stage frames. Select its template to inspect its geometry.");
    case MM_PREVIEW_ADMIT_ACTOR_LOAD:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED,
                    missing_frame_resource(session, "Cannot load the actor route, events or template.", issue));
    case MM_PREVIEW_ADMIT_EXTERNAL:
        return 0;
    case MM_PREVIEW_ADMIT_UNSUPPORTED:
        return report(issue, MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT, "This chunk does not yet have a 3D preview.");
    case MM_PREVIEW_ADMIT_POSE_RANGE:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Action or cel is out of range.");
    case MM_PREVIEW_ADMIT_POSE:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot apply this action pose.");
    default:
        return issue->existing_error ? 0
                            : report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED,
                                   "The engine could not load this asset and its pose dependencies.");
    }
}

int mm_preview_issue_actor_membership_result(const MMPreviewSession *session, int status, MMPreviewIssue *issue)
{
    if (status == -1)
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    return status > 0 || report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, missing_frame_resource(session, "Cannot load the scene's actors.", issue));
}

int mm_preview_issue_scene_sound_edit(int status, MMPreviewIssue *issue)
{
    if (status < 0)
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    return status > 0 || report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read the edited scene sound events.");
}

int mm_preview_issue_scene_caption_edit(int status, MMPreviewIssue *issue)
{
    if (status < 0)
        return report_signal(issue, MM_PREVIEW_SIGNAL_MEMORY);
    return status > 0 || report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read the edited scene captions.");
}

int mm_preview_issue_pick_result(int result, MMPreviewIssue *issue)
{
    issue->clear_error = 1;
    switch (result)
    {
    case MM_PREVIEW_PICK_OK: return 1;
    case MM_PREVIEW_PICK_INVALID:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Pick requires a rendered scene projection.");
    case MM_PREVIEW_PICK_RANGE:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Pick camera exceeds the renderer range.");
    case MM_PREVIEW_PICK_SPAN:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Invalid orthographic pick span.");
    case MM_PREVIEW_PICK_CAMERA:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot allocate pick camera.");
    case MM_PREVIEW_PICK_SINGULAR:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Pick camera is singular.");
    case MM_PREVIEW_PICK_MODELS:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot prepare scene picking.");
    case MM_PREVIEW_PICK_RENDERER:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "The renderer rejected scene picking.");
    default: return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot allocate scene picking.");
    }
}

int mm_preview_issue_camera_selection(int status, MMPreviewIssue *issue)
{
    if (status == MM_PREVIEW_CAMERA_INVALID)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Background camera is out of range.");
    if (status == MM_PREVIEW_CAMERA_MEMORY)
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory to load the background camera.");
    return status == MM_PREVIEW_CAMERA_OK ||
           report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot load the background camera and depth image.");
}

int mm_preview_issue_camera_projection(int status, MMPreviewIssue *issue)
{
    if (status == MM_PREVIEW_CAMERA_INVALID)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Background camera is out of range.");
    if (status == MM_PREVIEW_CAMERA_MEMORY)
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory to read camera guides.");
    return status == MM_PREVIEW_CAMERA_OK ||
           report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read the background camera projection.");
}

int mm_preview_issue_render_result(int result, int background, MMPreviewIssue *issue)
{
    switch (result)
    {
    case MM_PREVIEW_OK:
        return 1;
    case MM_PREVIEW_LIGHT_RIG_INVALID:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "A background and at most sixteen lights are required.");
    case MM_PREVIEW_LIGHT_VALUE_INVALID:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Invalid preview light settings.");
    case MM_PREVIEW_NOT_READY:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select an asset to render.");
    case MM_PREVIEW_INVALID:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Preview dimensions or camera values are out of range.");
    case MM_PREVIEW_ISOLATED_INVALID:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Invalid object preview size or zoom.");
    case MM_PREVIEW_ISOLATED_FIT:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Cannot fit this object preview.");
    case MM_PREVIEW_OBJECT_INDEX:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a scene object before reading its bounds.");
    case MM_PREVIEW_BUFFERS:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot allocate preview buffers.");
    case MM_PREVIEW_ASSET_RANGE:
        return report(issue, MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT, "Asset exceeds the fixed-point preview camera range.");
    case MM_PREVIEW_CAMERA_RANGE:
        return report(issue, MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT, "Camera position exceeds the fixed-point renderer range.");
    case MM_PREVIEW_CAMERA:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot allocate preview camera.");
    case MM_PREVIEW_LIGHTS:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY,
                    background ? "Cannot allocate scene lighting." : "Cannot allocate preview lighting.");
    case MM_PREVIEW_MODELS:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot allocate preview model instance.");
    case MM_PREVIEW_MESH:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot prepare background scenery models.");
    case MM_PREVIEW_RENDERER:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "The renderer rejected this asset.");
    case MM_PREVIEW_HOST:
        return 0;
    default:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory for the preview image.");
    }
}

int mm_preview_issue_scene_thumbnail_result(int status, MMPreviewIssue *issue)
{
    switch (status)
    {
    case MM_SCENE_THUMBNAIL_OK:
        return 1;
    case MM_SCENE_THUMBNAIL_ARGUMENT:
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Open a movie before reading scene thumbnails.");
    case MM_SCENE_THUMBNAIL_READ:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot read the saved scene thumbnail.");
    case MM_SCENE_THUMBNAIL_DIMENSIONS:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Invalid saved scene thumbnail dimensions.");
    case MM_SCENE_THUMBNAIL_MEMORY:
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory for the saved scene thumbnail.");
    default:
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot decode the saved scene thumbnail.");
    }
}

int mm_preview_issue_action_preview_result(int result, MMPreviewIssue *issue)
{
    if (result == MM_PREVIEW_ISOLATED_NO_ACTOR)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select an on-stage object.");
    if (result == MM_PREVIEW_ACTION_RANGE)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Choose an available action and cel.");
    if (result == MM_PREVIEW_ACTION_MEMORY)
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot allocate the action preview model.");
    if (result == MM_PREVIEW_ACTION_POSE)
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot display this action cel.");
    if (result == MM_PREVIEW_ACTION_FRAME)
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot frame this action preview.");
    return 0;
}

int mm_preview_issue_costume_preview_result(int result, MMPreviewIssue *issue)
{
    if (result == MM_PREVIEW_ISOLATED_NO_ACTOR)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a visible actor or prop.");
    if (result == MM_PREVIEW_COSTUME_PREPARE)
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot prepare costume preview.");
    if (result == MM_PREVIEW_COSTUME_APPLY)
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot preview this costume.");
    if (result == MM_PREVIEW_COSTUME_NO_SET)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "This object has no such costume body part.");
    return 0;
}

int mm_preview_issue_frame_evaluation(MMPreviewSession *session, int result, MMPreviewIssue *issue)
{
    if (result == MM_PREVIEW_LIVE_MEMORY)
    {
        session->live.status.ready = 0;
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory to evaluate scene frame.");
    }
    return frame_result(session, result, issue);
}

int mm_preview_issue_camera_edit_result(const MMPreviewSession *session, int result, MMPreviewIssue *issue)
{
    if (result == MM_PREVIEW_LIVE_SCENE)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a scene before editing its cameras.");
    if (result == MM_PREVIEW_LIVE_CAMERA_INDEX)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "The camera index is out of range.");
    if (result == MM_PREVIEW_LIVE_RANGE)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "The scene range must retain the original frames.");
    return frame_result(session, result, issue);
}

int mm_preview_issue_scene_range(int result, MMPreviewIssue *issue)
{
    return result == MM_PREVIEW_LIVE_OK ||
        report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "The scene range must retain the original frames.");
}

int mm_preview_issue_sound_cue_failure(const MMPreviewSession *session, int status, MMU32 type, MMU32 number, MMPreviewIssue *issue)
{
    if (status == -1)
        return report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Insufficient memory to decode movie audio.");
    if (status == MM_PREVIEW_SOUND_NOT_READY)
        return report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a scene before reading its sounds.");
    if (status == MM_PREVIEW_SOUND_MISSING)
        return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, missing_frame_resource(session, "", issue));
    return report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED,
                          sound_message(type, number, issue));
}

int mm_preview_issue_animation_rows(int status, MMPreviewIssue *issue)
{
    if (status == MM_PREVIEW_FRAME_TIMELINE_NO_OBJECT)
        report(issue, MM_PREVIEW_ISSUE_INVALID_ARGUMENT, "Select a scene object before reading animation events.");
    else if (status == MM_PREVIEW_FRAME_TIMELINE_MEMORY)
        report(issue, MM_PREVIEW_ISSUE_OUT_OF_MEMORY, "Cannot allocate animation events.");
    else if (status < 1 && status != MM_PREVIEW_FRAME_TIMELINE_TEXT)
        report(issue, MM_PREVIEW_ISSUE_DECODE_FAILED, "Cannot evaluate this actor's animation events within the preview budget.");
    return status;
}
