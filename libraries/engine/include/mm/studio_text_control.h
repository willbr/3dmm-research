#ifndef MM_ENGINE_STUDIO_TEXT_CONTROL_H
#define MM_ENGINE_STUDIO_TEXT_CONTROL_H

#include "font_metrics.h"
#include "pixel_raster.h"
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

enum
{
    MM_STUDIO_TEXT_AUTO_CONTROL_ID = 0,
    MM_STUDIO_TEXT_NO_FONT_RESOURCE = -1,
    MM_STUDIO_TEXT_NO_FONT = -1
};

typedef enum MMStudioTextControlCreateEffect
{
    MM_STUDIO_TEXT_CONTROL_FIND_PARENT, MM_STUDIO_TEXT_CONTROL_ASSIGN_ID, MM_STUDIO_TEXT_CONTROL_ALLOCATE,
    MM_STUDIO_TEXT_CONTROL_DEFAULT_FONT, MM_STUDIO_TEXT_CONTROL_NAMED_FONT,
    MM_STUDIO_TEXT_CONTROL_APPLY_STYLE, MM_STUDIO_TEXT_CONTROL_DISCARD
} MMStudioTextControlCreateEffect;

typedef struct MMStudioTextControlCreateRequest
{
    MMI32 parent, control, font_resource, font, font_size;
    int horizontal, vertical;
    MMPixelRect absolute, relative;
} MMStudioTextControlCreateRequest;

typedef struct MMStudioTextControlCreateServices
{
    void *context;
    int (*effect)(void *, MMStudioTextControlCreateEffect, MMStudioTextControlCreateRequest *);
} MMStudioTextControlCreateServices;

/* A missing named font leaves the default style available. Discard undoes
 * a successful allocation if subsequent setup cannot complete. */
int mm_studio_text_control_create(MMI32 parent, MMI32 control, MMI32 font_resource, int vertical,
                                 const MMStudioTextControlCreateServices *);

typedef enum MMStudioTextFontEffect
{
    MM_STUDIO_TEXT_FONT_FIND, MM_STUDIO_TEXT_FONT_REPORT_MISSING, MM_STUDIO_TEXT_FONT_MAP
} MMStudioTextFontEffect;

typedef struct MMStudioTextFontServices
{
    void *context;
    int (*effect)(void *, MMStudioTextFontEffect, MMI32 *font);
} MMStudioTextFontServices;

/* Returns positive for an exact match, zero after trying the platform's
 * fallback, or negative on error. A fallback can supply a usable font. */
int mm_studio_text_resolve_font(int report_missing, MMI32 *font, const MMStudioTextFontServices *);

#ifdef __cplusplus
}
#endif

#endif
