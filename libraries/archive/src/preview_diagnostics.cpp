#include "mm/preview_diagnostics.h"
#include "mm/preview_issue.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include "diagnostics.h"
#include "kauai_core.h"
#include "socdef.h"
#include "engine_actor_timeline.h"
#include <new>
#include <stdexcept>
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
const MMPreviewFrameActorDiagnostics actorDiagnostics{
    [](void *) { Internal::ClearDiagnostic(); },
    [](void *) -> int { return !Internal::AssertionFailed(); },
    EngineActorTimeline::Diagnostic};
const MMPreviewSessionPresentationHost presentationHost{Internal::ClearDiagnostic, Internal::BadCaptionString};

ErrorCode ArchiveCode(MMPreviewIssueCode code)
{
    switch (code)
    {
    case MM_PREVIEW_ISSUE_INVALID_ARGUMENT: return ErrorCode::invalid_argument;
    case MM_PREVIEW_ISSUE_INVALID_PATH: return ErrorCode::invalid_path;
    case MM_PREVIEW_ISSUE_OPEN_FAILED: return ErrorCode::open_failed;
    case MM_PREVIEW_ISSUE_DECODE_FAILED: return ErrorCode::decode_failed;
    case MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT: return ErrorCode::unsupported_format;
    case MM_PREVIEW_ISSUE_RESOURCE_LIMIT: return ErrorCode::resource_limit;
    case MM_PREVIEW_ISSUE_OUT_OF_MEMORY: return ErrorCode::out_of_memory;
    default: return ErrorCode::none;
    }
}

template <class Policy, class... Arguments>
int Diagnose(Error &error, Policy policy, Arguments... arguments)
{
    MMPreviewIssue issue{};
    issue.existing_error = static_cast<bool>(error);
    const int result = policy(arguments..., &issue);
    if (issue.clear_error)
        error = {};
    if (issue.has_chunk)
    {
        error.hasChunk = true;
        error.chunk = {issue.type, issue.number};
    }
    switch (issue.signal)
    {
    case MM_PREVIEW_SIGNAL_MEMORY: throw std::bad_alloc();
    case MM_PREVIEW_SIGNAL_TEXT_ENCODING: throw std::range_error("Archive text cannot be decoded.");
    case MM_PREVIEW_SIGNAL_MISSING_FONT: Bug("chunk not found"); break;
    default: break;
    }
    if (issue.code != MM_PREVIEW_ISSUE_NONE)
        Internal::PreviewFailure(error, ArchiveCode(issue.code), issue.message);
    return result;
}
} // namespace

const MMPreviewFrameActorDiagnostics &ActorDiagnostics() { return actorDiagnostics; }
const MMPreviewSessionPresentationHost &PresentationDiagnostics() { return presentationHost; }

bool CheckSessionResult(int result, const MMChunkEntry *failed, Error &error, bool content)
{
    return Diagnose(error, mm_preview_issue_session_result, result, failed, content);
}

bool CheckActorMove(int result, bool absolute, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_move, result, absolute);
}

bool CheckActorShapeRead(int result, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_shape_read, result);
}

bool CheckActorShapeEdit(int result, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_shape_edit, result);
}

bool CheckActorTextResult(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_text_result, status);
}

bool CheckTextDraftResult(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_text_draft_result, status);
}

bool CheckActorAnimationDraft(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_animation_draft, status);
}

bool CheckActorCostumeDraft(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_costume_draft, status);
}

bool CheckActorReplay(const MMPreviewSession &session, int status, int camera, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_replay, &session, status, camera);
}

bool CheckAssetAdmission(const MMPreviewSession &session, const MMPreviewAdmission &admission, int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_asset_admission, &session, &admission, status);
}

bool CheckActorMembershipResult(const MMPreviewSession &session, int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_actor_membership_result, &session, status);
}

bool CheckSceneSoundEdit(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_scene_sound_edit, status);
}

bool CheckSceneCaptionEdit(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_scene_caption_edit, status);
}

bool CheckPickResult(int result, Error &error)
try
{
    return Diagnose(error, mm_preview_issue_pick_result, result);
}
catch (const std::bad_alloc &)
{
    return Internal::PreviewFailure(error, ErrorCode::out_of_memory, "Cannot allocate scene picking.");
}

bool CheckCameraSelection(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_camera_selection, status);
}

bool CheckCameraProjection(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_camera_projection, status);
}

bool CheckRenderResult(int result, bool background, Error &error)
{
    return Diagnose(error, mm_preview_issue_render_result, result, background);
}

bool CheckSceneThumbnailResult(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_scene_thumbnail_result, status);
}

bool CheckActionPreviewResult(int result, Error &error)
{
    return Diagnose(error, mm_preview_issue_action_preview_result, result);
}

bool CheckCostumePreviewResult(int result, Error &error)
{
    return Diagnose(error, mm_preview_issue_costume_preview_result, result);
}

bool CheckFrameEvaluation(MMPreviewSession &session, int result, Error &error)
try
{
    return Diagnose(error, mm_preview_issue_frame_evaluation, &session, result);
}
catch (const std::bad_alloc &)
{
    session.live.status.ready = false;
    return Internal::PreviewFailure(error, ErrorCode::out_of_memory, "Insufficient memory to evaluate scene frame.");
}

bool CheckCameraEditResult(const MMPreviewSession &session, int result, Error &error)
{
    return Diagnose(error, mm_preview_issue_camera_edit_result, &session, result);
}

bool CheckSceneRange(int result, Error &error)
{
    return Diagnose(error, mm_preview_issue_scene_range, result);
}

bool ReportSoundCueFailure(const MMPreviewSession &session, int status, Id sound, Error &error)
{
    return Diagnose(error, mm_preview_issue_sound_cue_failure, &session, status, sound.type, sound.number);
}

int CheckAnimationRows(int status, Error &error)
{
    return Diagnose(error, mm_preview_issue_animation_rows, status);
}

} // namespace PreviewDiagnostics
} // namespace MM
