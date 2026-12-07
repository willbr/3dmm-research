#include "mm/preview_diagnostics.h"
#include "diagnostics.h"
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
#include "kauai_core.h"
#include "socdef.h"
#include "engine_actor_timeline.h"
#include <new>
#undef size
ASSERTNAME

namespace MM
{
bool Internal::PreviewFailure(Error &error, ErrorCode code, const char *message)
{
    error.code = code;
    error.message = message;
    if (code == ErrorCode::decode_failed && Internal::AssertionFailed())
        error.message += std::string(" ") + Internal::DiagnosticMessage();
    return false;
}

void Internal::BadCaptionString(void *)
{
    PushErc(ercStnRead);
    Warn("bad String data");
}

namespace PreviewDiagnostics
{
namespace
{
using Internal::PreviewFailure;

std::string ChunkIdentity(MMU32 type, MMU32 number)
{
    char label[MM_CHUNK_IDENTITY_CAPACITY];
    mm_chunk_identity(type, number, label);
    return label;
}

std::string MissingFrameResource(const MMPreviewSession &session, const char *fallback)
{
    if (!session.has_missing_resource)
        return fallback;
    const auto &tag = session.missing_resource;
    return "Missing source " + std::to_string(tag.sid) + ": " + ChunkIdentity(tag.type, tag.number) +
           ". Add the content archive for this source.";
}

bool FrameResult(const MMPreviewSession &session, int result, Error &error)
{
    switch (result)
    {
    case MM_PREVIEW_LIVE_OK:
        return true;
    case MM_PREVIEW_LIVE_MEMORY:
        throw std::bad_alloc();
    case MM_PREVIEW_LIVE_SEEK_MEMORY:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to evaluate scene frame.");
    case MM_PREVIEW_LIVE_FRAME:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Scene frame is out of range.");
    case MM_PREVIEW_LIVE_CAMERA_INDEX:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    case MM_PREVIEW_LIVE_CAMERA:
        return !error && PreviewFailure(error, ErrorCode::decode_failed, "Cannot load the background camera and depth image.");
    default:
        return PreviewFailure(error, ErrorCode::decode_failed, MissingFrameResource(session, "Cannot evaluate this scene frame.").c_str());
    }
}

const MMPreviewFrameActorDiagnostics actorDiagnostics{
    [](void *) { Internal::ClearDiagnostic(); },
    [](void *) -> int { return !Internal::AssertionFailed(); },
    EngineActorTimeline::Diagnostic};
const MMPreviewSessionPresentationHost presentationHost{Internal::ClearDiagnostic, Internal::BadCaptionString};
} // namespace

const MMPreviewFrameActorDiagnostics &ActorDiagnostics() { return actorDiagnostics; }
const MMPreviewSessionPresentationHost &PresentationDiagnostics() { return presentationHost; }

bool CheckSessionResult(int result, const MMChunkEntry *failed, Error &error, bool content)
{
    switch (result)
    {
    case MM_PREVIEW_SESSION_OK:
        return true;
    case MM_PREVIEW_SESSION_MEMORY:
        return PreviewFailure(error, ErrorCode::out_of_memory,
                    content ? "Insufficient memory to load content archive."
                            : "Insufficient memory to open preview resources.");
    case MM_PREVIEW_SESSION_TRANSFER:
        PreviewFailure(error, ErrorCode::invalid_argument, "Open the movie archive before transferring it to preview.");
        break;
    case MM_PREVIEW_SESSION_PALETTE_MISSING:
        PreviewFailure(error, ErrorCode::unsupported_format,
             "Resources must contain the GLCR/0 palette from 3dmovie.chk.");
        break;
    case MM_PREVIEW_SESSION_PALETTE:
        PreviewFailure(error, ErrorCode::unsupported_format,
             "Resources require a 256-colour GLCR/0 palette and TMAP/0 shade table.");
        break;
    case MM_PREVIEW_SESSION_RUNTIME:
        PreviewFailure(error, ErrorCode::invalid_argument, "Another preview owns the BRender runtime. Close it first.");
        break;
    case MM_PREVIEW_SESSION_CACHE:
        PreviewFailure(error, ErrorCode::decode_failed, "Cannot initialize the asset resource reader.");
        break;
    case MM_PREVIEW_SESSION_SHADE:
        PreviewFailure(error, ErrorCode::decode_failed, "Cannot load the resource shade table.");
        break;
    case MM_PREVIEW_SESSION_CONTENT_ARGUMENT:
        PreviewFailure(error, ErrorCode::invalid_argument,
             "Open preview resources and specify a positive content source ID.");
        break;
    case MM_PREVIEW_SESSION_CONTENT_CACHE:
        PreviewFailure(error, ErrorCode::decode_failed, "Cannot initialize the content resource reader.");
        break;
    case MM_PREVIEW_SESSION_BUDGET_HEADER:
        PreviewFailure(error, ErrorCode::decode_failed, "Invalid compressed preview dependency.");
        break;
    case MM_PREVIEW_SESSION_BUDGET_LIMIT:
        error.hasChunk = true;
        error.chunk = {failed->type, failed->number};
        PreviewFailure(error, ErrorCode::resource_limit,
             "Preview archives are limited to 64 MiB per chunk and 512 MiB of decoded dependencies.");
        break;
    case MM_PREVIEW_SESSION_ARCHIVE_PATH:
        PreviewFailure(error, ErrorCode::invalid_path, "Enter a file path.");
        break;
    case MM_PREVIEW_SESSION_ARCHIVE_OPEN:
        PreviewFailure(error, ErrorCode::open_failed, "Cannot open this file as a chunky archive.");
        break;
    }
    return false;
}

bool CheckActorMove(int result, bool absolute, Error &error)
{
    error = {};
    if (result == -1)
        throw std::bad_alloc();
    return result > 0 || PreviewFailure(error, ErrorCode::invalid_argument,
                             absolute ? "The object placement is out of range." :
                                        "Select a visible object and a position within +/-32700 world units.");
}

bool CheckActorShapeRead(int result, Error &error)
{
    error = {};
    return result || PreviewFailure(error, ErrorCode::invalid_argument, "Select a scene object first.");
}

bool CheckActorShapeEdit(int result, Error &error)
{
    error = {};
    switch (result)
    {
    case MM_PREVIEW_SHAPE_OK: return true;
    case -1:
        throw std::bad_alloc();
    case MM_PREVIEW_FRAME_SHAPE_NO_OBJECT:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Select a scene object first.");
    case MM_PREVIEW_SHAPE_SCALE:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Size must be between 1% and 1000%.");
    case MM_PREVIEW_SHAPE_ROTATION:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Invalid object rotation.");
    case MM_PREVIEW_SHAPE_REFLECTION:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Object rotation cannot mirror or collapse an axis.");
    case MM_PREVIEW_SHAPE_AXES:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Rotation must be orthonormal.");
    default:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot transform the selected object.");
    }
}

bool CheckActorTextResult(int status, Error &error)
{
    if (status < 0)
        throw std::range_error("Archive text cannot be decoded.");
    return status > 0 || PreviewFailure(error, ErrorCode::invalid_argument, "Select a 3D text object first.");
}

bool CheckTextDraftResult(int status, Error &error)
{
    switch (status)
    {
    case MM_PREVIEW_DRAFT_OK: return true;
    case MM_PREVIEW_DRAFT_MATERIAL_READ: return PreviewFailure(error, ErrorCode::decode_failed, "Cannot read the text material.");
    case MM_PREVIEW_DRAFT_MATERIAL_INVALID: return PreviewFailure(error, ErrorCode::invalid_argument, "Material lighting or texture placement is out of range.");
    case MM_PREVIEW_DRAFT_MATERIAL_FETCH: return PreviewFailure(error, ErrorCode::decode_failed, "Cannot copy the text material.");
    case MM_PREVIEW_DRAFT_MATERIAL_PATH: return PreviewFailure(error, ErrorCode::invalid_argument, "Invalid text material path.");
    case MM_PREVIEW_DRAFT_MATERIAL_WRITE: return PreviewFailure(error, ErrorCode::decode_failed, "Cannot write the text material.");
    case MM_PREVIEW_DRAFT_MATERIAL_SAVE: return PreviewFailure(error, ErrorCode::decode_failed, "Cannot save the text material.");
    case MM_PREVIEW_DRAFT_FONT_SOURCE: return PreviewFailure(error, ErrorCode::decode_failed, "Cannot copy the preview font.");
    case MM_PREVIEW_DRAFT_FONT_MISSING:
        Bug("chunk not found");
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot prepare the preview font.");
    case MM_PREVIEW_DRAFT_FONT_WRITE: return PreviewFailure(error, ErrorCode::decode_failed, "Cannot prepare the preview font.");
    case MM_PREVIEW_DRAFT_FONT_SAVE: return PreviewFailure(error, ErrorCode::decode_failed, "Cannot link the preview font.");
    default: return false;
    }
}

bool CheckActorAnimationDraft(int status, Error &error)
{
    if (status == -1)
        throw std::bad_alloc();
    return status > 0 ||
        PreviewFailure(error, ErrorCode::decode_failed, "Cannot apply the animation edit. Check the action and path bounds.");
}

bool CheckActorCostumeDraft(int status, Error &error)
{
    if (status == -1)
        throw std::bad_alloc();
    return status > 0 ||
        PreviewFailure(error, ErrorCode::decode_failed, "Cannot write this costume change.");
}

bool CheckActorReplay(const MMPreviewSession &session, int status, int camera, Error &error)
{
    error = {};
    if (status > 0)
        return true;
    if (camera != MM_PREVIEW_CAMERA_OK)
        return CheckCameraSelection(camera, error);
    if (status == -1)
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to edit the actor.");
    return PreviewFailure(error, ErrorCode::decode_failed, MissingFrameResource(session, "Cannot apply the actor edit.").c_str());
}

bool CheckAssetAdmission(const MMPreviewSession &session, const MMPreviewAdmission &p, int r, Error &error)
{
    if (r == MM_PREVIEW_ADMIT_MEMORY)
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to load preview asset.");
    if (p.mark_chunk)
    {
        error.hasChunk = true;
        error.chunk = {p.type, p.number};
    }
    if (p.seek_status != MM_PREVIEW_LIVE_OK)
        return FrameResult(session, p.seek_status, error);
    switch (r)
    {
    case MM_PREVIEW_ADMIT_OK:
        return true;
    case MM_PREVIEW_ADMIT_CACHE:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Open preview resources first.");
    case MM_PREVIEW_ADMIT_VIRTUAL_BACKGROUND:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot load the new scene background.");
    case MM_PREVIEW_ADMIT_SCENE_HEADER:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot read the scene header.");
    case MM_PREVIEW_ADMIT_START_MISSING:
        return PreviewFailure(error, ErrorCode::decode_failed, "Scene start events are missing.");
    case MM_PREVIEW_ADMIT_START_READ:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot read scene start events.");
    case MM_PREVIEW_ADMIT_ACTOR_CHILD:
        return PreviewFailure(error, ErrorCode::decode_failed,
                    ("Scene references missing actor child " + std::to_string(p.detail) + ".").c_str());
    case MM_PREVIEW_ADMIT_BACKGROUND:
        return PreviewFailure(error, ErrorCode::decode_failed,
                    session.has_missing_resource ? MissingFrameResource(session, "").c_str() : "Cannot load scene background.");
    case MM_PREVIEW_ADMIT_FRAME_MISSING:
        return PreviewFailure(error, ErrorCode::decode_failed, "Scene frame events are missing.");
    case MM_PREVIEW_ADMIT_FRAME_READ:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot read scene frame events.");
    case MM_PREVIEW_ADMIT_CAPTION:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot read a scene caption.");
    case MM_PREVIEW_ADMIT_ACTOR_HEADER:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot read the actor header.");
    case MM_PREVIEW_ADMIT_OFFSTAGE:
        return PreviewFailure(error, ErrorCode::unsupported_format,
                    "This actor has no on-stage frames. Select its template to inspect its geometry.");
    case MM_PREVIEW_ADMIT_ACTOR_LOAD:
        return PreviewFailure(error, ErrorCode::decode_failed,
                    MissingFrameResource(session, "Cannot load the actor route, events or template.").c_str());
    case MM_PREVIEW_ADMIT_EXTERNAL:
        return false;
    case MM_PREVIEW_ADMIT_UNSUPPORTED:
        return PreviewFailure(error, ErrorCode::unsupported_format, "This chunk does not yet have a 3D preview.");
    case MM_PREVIEW_ADMIT_POSE_RANGE:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Action or cel is out of range.");
    case MM_PREVIEW_ADMIT_POSE:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot apply this action pose.");
    default:
        return bool(error) ? false
                            : PreviewFailure(error, ErrorCode::decode_failed,
                                   "The engine could not load this asset and its pose dependencies.");
    }
}

bool CheckActorMembershipResult(const MMPreviewSession &session, int status, Error &error)
{
    if (status == -1)
        throw std::bad_alloc();
    return status > 0 || PreviewFailure(error, ErrorCode::decode_failed, MissingFrameResource(session, "Cannot load the scene's actors.").c_str());
}

bool CheckSceneSoundEdit(int status, Error &error)
{
    if (status < 0)
        throw std::bad_alloc();
    return status > 0 || PreviewFailure(error, ErrorCode::decode_failed, "Cannot read the edited scene sound events.");
}

bool CheckSceneCaptionEdit(int status, Error &error)
{
    if (status < 0)
        throw std::bad_alloc();
    return status > 0 || PreviewFailure(error, ErrorCode::decode_failed, "Cannot read the edited scene captions.");
}

bool CheckPickResult(int result, Error &error)
try
{
    error = {};
    switch (result)
    {
    case MM_PREVIEW_PICK_OK: return true;
    case MM_PREVIEW_PICK_INVALID:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Pick requires a rendered scene projection.");
    case MM_PREVIEW_PICK_RANGE:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Pick camera exceeds the renderer range.");
    case MM_PREVIEW_PICK_SPAN:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Invalid orthographic pick span.");
    case MM_PREVIEW_PICK_CAMERA:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate pick camera.");
    case MM_PREVIEW_PICK_SINGULAR:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Pick camera is singular.");
    case MM_PREVIEW_PICK_MODELS:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot prepare scene picking.");
    case MM_PREVIEW_PICK_RENDERER:
        return PreviewFailure(error, ErrorCode::decode_failed, "The renderer rejected scene picking.");
    default: return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate scene picking.");
    }
}
catch (const std::bad_alloc &)
{
    return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate scene picking.");
}

bool CheckCameraSelection(int status, Error &error)
{
    if (status == MM_PREVIEW_CAMERA_INVALID)
        return PreviewFailure(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    if (status == MM_PREVIEW_CAMERA_MEMORY)
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to load the background camera.");
    return status == MM_PREVIEW_CAMERA_OK ||
           PreviewFailure(error, ErrorCode::decode_failed, "Cannot load the background camera and depth image.");
}

bool CheckCameraProjection(int status, Error &error)
{
    if (status == MM_PREVIEW_CAMERA_INVALID)
        return PreviewFailure(error, ErrorCode::invalid_argument, "Background camera is out of range.");
    if (status == MM_PREVIEW_CAMERA_MEMORY)
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to read camera guides.");
    return status == MM_PREVIEW_CAMERA_OK ||
           PreviewFailure(error, ErrorCode::decode_failed, "Cannot read the background camera projection.");
}

bool CheckRenderResult(int result, bool background, Error &error)
{
    switch (result)
    {
    case MM_PREVIEW_OK:
        return true;
    case MM_PREVIEW_LIGHT_RIG_INVALID:
        return PreviewFailure(error, ErrorCode::invalid_argument, "A background and at most sixteen lights are required.");
    case MM_PREVIEW_LIGHT_VALUE_INVALID:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Invalid preview light settings.");
    case MM_PREVIEW_NOT_READY:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Select an asset to render.");
    case MM_PREVIEW_INVALID:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Preview dimensions or camera values are out of range.");
    case MM_PREVIEW_ISOLATED_INVALID:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Invalid object preview size or zoom.");
    case MM_PREVIEW_ISOLATED_FIT:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Cannot fit this object preview.");
    case MM_PREVIEW_OBJECT_INDEX:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Select a scene object before reading its bounds.");
    case MM_PREVIEW_BUFFERS:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate preview buffers.");
    case MM_PREVIEW_ASSET_RANGE:
        return PreviewFailure(error, ErrorCode::unsupported_format, "Asset exceeds the fixed-point preview camera range.");
    case MM_PREVIEW_CAMERA_RANGE:
        return PreviewFailure(error, ErrorCode::unsupported_format, "Camera position exceeds the fixed-point renderer range.");
    case MM_PREVIEW_CAMERA:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate preview camera.");
    case MM_PREVIEW_LIGHTS:
        return PreviewFailure(error, ErrorCode::out_of_memory,
                    background ? "Cannot allocate scene lighting." : "Cannot allocate preview lighting.");
    case MM_PREVIEW_MODELS:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate preview model instance.");
    case MM_PREVIEW_MESH:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot prepare background scenery models.");
    case MM_PREVIEW_RENDERER:
        return PreviewFailure(error, ErrorCode::decode_failed, "The renderer rejected this asset.");
    case MM_PREVIEW_HOST:
        return false;
    default:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory for the preview image.");
    }
}

bool CheckSceneThumbnailResult(int status, Error &error)
{
    switch (status)
    {
    case MM_SCENE_THUMBNAIL_OK:
        return true;
    case MM_SCENE_THUMBNAIL_ARGUMENT:
        return PreviewFailure(error, ErrorCode::invalid_argument, "Open a movie before reading scene thumbnails.");
    case MM_SCENE_THUMBNAIL_READ:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot read the saved scene thumbnail.");
    case MM_SCENE_THUMBNAIL_DIMENSIONS:
        return PreviewFailure(error, ErrorCode::decode_failed, "Invalid saved scene thumbnail dimensions.");
    case MM_SCENE_THUMBNAIL_MEMORY:
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory for the saved scene thumbnail.");
    default:
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot decode the saved scene thumbnail.");
    }
}

bool CheckActionPreviewResult(int result, Error &error)
{
    if (result == MM_PREVIEW_ISOLATED_NO_ACTOR)
        return PreviewFailure(error, ErrorCode::invalid_argument, "Select an on-stage object.");
    if (result == MM_PREVIEW_ACTION_RANGE)
        return PreviewFailure(error, ErrorCode::invalid_argument, "Choose an available action and cel.");
    if (result == MM_PREVIEW_ACTION_MEMORY)
        return PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate the action preview model.");
    if (result == MM_PREVIEW_ACTION_POSE)
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot display this action cel.");
    if (result == MM_PREVIEW_ACTION_FRAME)
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot frame this action preview.");
    return false;
}

bool CheckCostumePreviewResult(int result, Error &error)
{
    if (result == MM_PREVIEW_ISOLATED_NO_ACTOR)
        return PreviewFailure(error, ErrorCode::invalid_argument, "Select a visible actor or prop.");
    if (result == MM_PREVIEW_COSTUME_PREPARE)
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot prepare costume preview.");
    if (result == MM_PREVIEW_COSTUME_APPLY)
        return PreviewFailure(error, ErrorCode::decode_failed, "Cannot preview this costume.");
    if (result == MM_PREVIEW_COSTUME_NO_SET)
        return PreviewFailure(error, ErrorCode::invalid_argument, "This object has no such costume body part.");
    return false;
}

bool CheckFrameEvaluation(MMPreviewSession &session, int result, Error &error)
try
{
    return FrameResult(session, result, error);
}
catch (const std::bad_alloc &)
{
    session.live.status.ready = false;
    return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to evaluate scene frame.");
}

bool CheckCameraEditResult(const MMPreviewSession &session, int result, Error &error)
{
    if (result == MM_PREVIEW_LIVE_SCENE)
        return PreviewFailure(error, ErrorCode::invalid_argument, "Select a scene before editing its cameras.");
    if (result == MM_PREVIEW_LIVE_CAMERA_INDEX)
        return PreviewFailure(error, ErrorCode::invalid_argument, "The camera index is out of range.");
    if (result == MM_PREVIEW_LIVE_RANGE)
        return PreviewFailure(error, ErrorCode::invalid_argument, "The scene range must retain the original frames.");
    return FrameResult(session, result, error);
}

bool CheckSceneRange(int result, Error &error)
{
    return result == MM_PREVIEW_LIVE_OK ||
        PreviewFailure(error, ErrorCode::invalid_argument, "The scene range must retain the original frames.");
}

bool ReportSoundCueFailure(const MMPreviewSession &session, int status, Id sound, Error &error)
{
    if (status == -1)
        return PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to decode movie audio.");
    if (status == MM_PREVIEW_SOUND_NOT_READY)
        return PreviewFailure(error, ErrorCode::invalid_argument, "Select a scene before reading its sounds.");
    if (status == MM_PREVIEW_SOUND_MISSING)
        return PreviewFailure(error, ErrorCode::decode_failed, MissingFrameResource(session, "").c_str());
    return PreviewFailure(error, ErrorCode::decode_failed,
                          ("Cannot decode sound " + ChunkIdentity(sound.type, sound.number) + ".").c_str());
}

int CheckAnimationRows(int status, Error &error)
{
    if (status == MM_PREVIEW_FRAME_TIMELINE_NO_OBJECT)
        PreviewFailure(error, ErrorCode::invalid_argument, "Select a scene object before reading animation events.");
    else if (status == MM_PREVIEW_FRAME_TIMELINE_MEMORY)
        PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate animation events.");
    else if (status < 1 && status != MM_PREVIEW_FRAME_TIMELINE_TEXT)
        PreviewFailure(error, ErrorCode::decode_failed, "Cannot evaluate this actor's animation events within the preview budget.");
    return status;
}
} // namespace PreviewDiagnostics
} // namespace MM
