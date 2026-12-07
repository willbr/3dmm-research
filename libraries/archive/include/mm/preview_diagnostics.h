#ifndef MM_PREVIEW_DIAGNOSTICS_H
#define MM_PREVIEW_DIAGNOSTICS_H

#include "mm/archive_types.h"

struct MMChunkEntry;
struct MMPreviewAdmission;
struct MMPreviewFrameActorDiagnostics;
struct MMPreviewSession;
struct MMPreviewSessionPresentationHost;

namespace MM
{
namespace PreviewDiagnostics
{
const MMPreviewFrameActorDiagnostics &ActorDiagnostics();
const MMPreviewSessionPresentationHost &PresentationDiagnostics();
bool CheckSessionResult(int status, const MMChunkEntry *failed, Error &, bool content = false);
bool CheckActorMove(int result, bool absolute, Error &);
bool CheckActorShapeRead(int result, Error &);
bool CheckActorShapeEdit(int result, Error &);
bool CheckActorTextResult(int status, Error &);
bool CheckTextDraftResult(int status, Error &);
bool CheckActorAnimationDraft(int status, Error &);
bool CheckActorCostumeDraft(int status, Error &);
bool CheckActorReplay(const MMPreviewSession &, int result, int camera, Error &);
bool CheckAssetAdmission(const MMPreviewSession &, const MMPreviewAdmission &, int status, Error &);
bool CheckActorMembershipResult(const MMPreviewSession &, int status, Error &);
bool CheckSceneSoundEdit(int status, Error &);
bool CheckSceneCaptionEdit(int status, Error &);
bool CheckPickResult(int status, Error &);
bool CheckCameraSelection(int status, Error &);
bool CheckCameraProjection(int status, Error &);
bool CheckRenderResult(int status, bool background, Error &);
bool CheckSceneThumbnailResult(int status, Error &);
bool CheckActionPreviewResult(int status, Error &);
bool CheckCostumePreviewResult(int status, Error &);
bool CheckFrameEvaluation(MMPreviewSession &, int status, Error &);
bool CheckCameraEditResult(const MMPreviewSession &, int status, Error &);
bool CheckSceneRange(int status, Error &);
int CheckAnimationRows(int status, Error &);
bool ReportSoundCueFailure(const MMPreviewSession &, int status, Id sound, Error &);
} // namespace PreviewDiagnostics
} // namespace MM
#endif
