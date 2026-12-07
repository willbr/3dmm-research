/* Licensed under the MIT License. */
#include "mm/preview_diagnostic_services.h"
#include "mm/actor_timeline.h"
#include "mm/native_diagnostics.h"
#include "mm/preview_frame.h"
#include "mm/preview_session.h"
#include <stddef.h>

static void begin_actor_diagnostics(void *context)
{
    (void)context;
    mm_native_diagnostics_clear_assertion();
}

static int actor_diagnostics_healthy(void *context)
{
    (void)context;
    return mm_native_diagnostics_assertion() == NULL;
}

void mm_preview_report_timeline(void *context, int fault)
{
    (void)context;
    if (fault == MM_ACTOR_LIFETIME_INCOMPLETE)
        mm_native_diagnostics_push(MM_PREVIEW_ERROR_ACTOR_LIFETIME);
#ifdef MM_PREVIEW_DIAGNOSTIC_ASSERTIONS
    else
    {
        const char *message = mm_actor_timeline_assertion(fault);
        if (message)
            mm_native_diagnostics_record_assertion(message);
    }
#endif
}

void mm_preview_report_bad_caption(void *context)
{
    (void)context;
    mm_native_diagnostics_push(MM_PREVIEW_ERROR_STRING_READ);
}

void mm_preview_report_missing_font(void)
{
#ifdef MM_PREVIEW_DIAGNOSTIC_ASSERTIONS
    mm_native_diagnostics_record_assertion("chunk not found");
#endif
}

const MMPreviewFrameActorDiagnostics *mm_preview_actor_diagnostics(void)
{
    static const MMPreviewFrameActorDiagnostics callbacks = {
        begin_actor_diagnostics, actor_diagnostics_healthy, mm_preview_report_timeline
    };
    return &callbacks;
}

const MMPreviewSessionPresentationHost *mm_preview_presentation_diagnostics(void)
{
    static const MMPreviewSessionPresentationHost callbacks = {
        mm_native_diagnostics_clear_assertion, mm_preview_report_bad_caption
    };
    return &callbacks;
}
