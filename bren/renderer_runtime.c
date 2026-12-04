#include "renderer_runtime.h"
#include "asset_resources.h"
#include "body_renderer.h"
#include "brender.h"

static const void *runtime_owner;
static br_diaghandler *previous_diagnostic;
static int restore_diagnostic;

int mm_brender_runtime_open(const void *owner, br_diaghandler *diagnostic)
{
    if (!owner)
        return 0;
    if (runtime_owner)
        return runtime_owner == owner;

    runtime_owner = owner;
    previous_diagnostic = BrDiagHandlerSet(diagnostic);
    restore_diagnostic = diagnostic != NULL || previous_diagnostic != NULL;
    if (!diagnostic && previous_diagnostic)
        BrDiagHandlerSet(previous_diagnostic);
    BrBegin();
    BrZbBegin(BR_PMT_INDEX_8, BR_PMT_DEPTH_16);
    return 1;
}

void mm_brender_runtime_close(const void *owner)
{
    if (!owner || runtime_owner != owner)
        return;

    mm_brender_body_release_highlight();
    mm_brender_material_shade_clear();
    BrZbEnd();
    BrEnd();
    if (restore_diagnostic)
        BrDiagHandlerSet(previous_diagnostic);
    previous_diagnostic = NULL;
    restore_diagnostic = 0;
    runtime_owner = NULL;
}
