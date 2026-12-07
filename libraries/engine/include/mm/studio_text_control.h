#ifndef MM_ENGINE_STUDIO_TEXT_CONTROL_H
#define MM_ENGINE_STUDIO_TEXT_CONTROL_H

#include "font_metrics.h"
#include "string_value.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMStudioTextControlPlacement
{
    MMI32 x, y;
    int horizontal, vertical;
} MMStudioTextControlPlacement;

typedef struct MMStudioTextControlServices
{
    void *context;
    int (*measure)(void *, const MMStringValue *, MMI32 *width);
    int (*draw)(void *, const MMStringValue *, const MMStudioTextControlPlacement *);
} MMStudioTextControlServices;

/* Source and scratch use separate counted buffers of the same unit width.
 * The source is never changed. A string must be strictly narrower than the
 * control. Shortened labels are left aligned with the original vertical
 * anchor. Callbacks borrow the scratch string synchronously and return
 * positive on success, zero on refusal, or negative on error. */
int mm_studio_text_control_draw(const MMStringValue *source, const MMStringValue *scratch,
                               MMI32 width, MMI32 height, int horizontal, int vertical,
                               const MMStudioTextControlServices *);

#ifdef __cplusplus
}
#endif

#endif
