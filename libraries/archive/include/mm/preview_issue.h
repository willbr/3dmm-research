#ifndef MM_PREVIEW_ISSUE_H
#define MM_PREVIEW_ISSUE_H
#include "mm/types.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMChunkEntry;
struct MMPreviewAdmission;
struct MMPreviewSession;

typedef enum MMPreviewIssueCode
{
    MM_PREVIEW_ISSUE_NONE,
    MM_PREVIEW_ISSUE_INVALID_ARGUMENT,
    MM_PREVIEW_ISSUE_INVALID_PATH,
    MM_PREVIEW_ISSUE_OPEN_FAILED,
    MM_PREVIEW_ISSUE_DECODE_FAILED,
    MM_PREVIEW_ISSUE_UNSUPPORTED_FORMAT,
    MM_PREVIEW_ISSUE_RESOURCE_LIMIT,
    MM_PREVIEW_ISSUE_OUT_OF_MEMORY
} MMPreviewIssueCode;

typedef enum MMPreviewSignal
{
    MM_PREVIEW_SIGNAL_NONE,
    MM_PREVIEW_SIGNAL_MEMORY,
    MM_PREVIEW_SIGNAL_TEXT_ENCODING,
    MM_PREVIEW_SIGNAL_MISSING_FONT
} MMPreviewSignal;

/* Initialize to zero for each operation. existing_error lets a secondary
 * failure preserve an earlier diagnostic. The message borrows static text or
 * this record's detail buffer. Consume it before moving/reusing the record. */
typedef struct MMPreviewIssue
{
    int existing_error, clear_error, has_chunk;
    MMU32 type, number;
    MMPreviewIssueCode code;
    MMPreviewSignal signal;
    const char *message;
    char detail[128];
} MMPreviewIssue;

/* Return 1 for success, 0 for failure, or the original status for animation
 * rows. Results may ask the host to clear the prior diagnostic, mark a
 * chunk, publish a message, or handle a host signal. */
int mm_preview_issue_session_result(int result, const struct MMChunkEntry *failed, int content, MMPreviewIssue *issue);
int mm_preview_issue_actor_move(int result, int absolute, MMPreviewIssue *issue);
int mm_preview_issue_actor_shape_read(int result, MMPreviewIssue *issue);
int mm_preview_issue_actor_shape_edit(int result, MMPreviewIssue *issue);
int mm_preview_issue_actor_text_result(int status, MMPreviewIssue *issue);
int mm_preview_issue_text_draft_result(int status, MMPreviewIssue *issue);
int mm_preview_issue_actor_animation_draft(int status, MMPreviewIssue *issue);
int mm_preview_issue_actor_costume_draft(int status, MMPreviewIssue *issue);
int mm_preview_issue_actor_replay(const struct MMPreviewSession *session, int status, int camera, MMPreviewIssue *issue);
int mm_preview_issue_asset_admission(const struct MMPreviewSession *session, const struct MMPreviewAdmission *p, int r, MMPreviewIssue *issue);
int mm_preview_issue_actor_membership_result(const struct MMPreviewSession *session, int status, MMPreviewIssue *issue);
int mm_preview_issue_scene_sound_edit(int status, MMPreviewIssue *issue);
int mm_preview_issue_scene_caption_edit(int status, MMPreviewIssue *issue);
int mm_preview_issue_pick_result(int result, MMPreviewIssue *issue);
int mm_preview_issue_camera_selection(int status, MMPreviewIssue *issue);
int mm_preview_issue_camera_projection(int status, MMPreviewIssue *issue);
int mm_preview_issue_render_result(int result, int background, MMPreviewIssue *issue);
int mm_preview_issue_scene_thumbnail_result(int status, MMPreviewIssue *issue);
int mm_preview_issue_action_preview_result(int result, MMPreviewIssue *issue);
int mm_preview_issue_costume_preview_result(int result, MMPreviewIssue *issue);
int mm_preview_issue_frame_evaluation(struct MMPreviewSession *session, int result, MMPreviewIssue *issue);
int mm_preview_issue_camera_edit_result(const struct MMPreviewSession *session, int result, MMPreviewIssue *issue);
int mm_preview_issue_scene_range(int result, MMPreviewIssue *issue);
int mm_preview_issue_sound_cue_failure(const struct MMPreviewSession *session, int status, MMU32 type, MMU32 number, MMPreviewIssue *issue);
int mm_preview_issue_animation_rows(int status, MMPreviewIssue *issue);

#ifdef __cplusplus
}
#endif
#endif
