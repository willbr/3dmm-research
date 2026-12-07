/* Licensed under the MIT License. */
#ifndef MM_PREVIEW_DIAGNOSTIC_SERVICES_H
#define MM_PREVIEW_DIAGNOSTIC_SERVICES_H

#ifdef __cplusplus
extern "C" {
#endif

struct MMPreviewFrameActorDiagnostics;
struct MMPreviewSessionPresentationHost;

/* Historical numeric errors retained by the native Preview host. */
enum { MM_PREVIEW_ERROR_STRING_READ = 106, MM_PREVIEW_ERROR_ACTOR_LIFETIME = 100011 };

/* Defaults backed by native thread diagnostics. They ignore callback context.
 * Hosts can still supply their own callback tables to the engine. */
const struct MMPreviewFrameActorDiagnostics *mm_preview_actor_diagnostics(void);
const struct MMPreviewSessionPresentationHost *mm_preview_presentation_diagnostics(void);
void mm_preview_report_timeline(void *context, int fault);
void mm_preview_report_bad_caption(void *context);
void mm_preview_report_missing_font(void);

#ifdef __cplusplus
}
#endif
#endif
