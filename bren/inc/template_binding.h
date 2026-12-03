#ifndef MM_BRENDER_TEMPLATE_BINDING_H
#define MM_BRENDER_TEMPLATE_BINDING_H

#include "mm/font_resource.h"
#include "mm/material_resource.h"
#include "mm/model_resource.h"
#include "mm/template_runtime.h"
#include "mm/text_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMBRenderBody;

typedef struct MMBRenderTextBinding
{
    const struct MMBRenderBody *(*body)(void);
    const MMActionResourceHost *(*action)(void);
    MMMaterialOwner *(*material)(void);
    MMFontOwner *(*local_font)(const MMTag *);
    MMModelOwner *(*glyph)(const MMFontOwner *, MMU32);
    void (*check_character)(MMI32, MMI32);
} MMBRenderTextBinding;

typedef struct MMBRenderTemplateBinding
{
    const struct MMBRenderBody *body;
    MMResourceBlockReader action, model, costume;
    const MMBRenderTextBinding *text;
} MMBRenderTemplateBinding;

/* Borrow the binding until the operation returns. Supply the default-costume
 * callback before calling mm_template_create_body. */
void mm_brender_template_bind_runtime(MMTemplateRuntimeServices *, MMTemplateOwner *, const MMBRenderTemplateBinding *);
void mm_brender_template_bind_body(MMTemplateCreateServices *, const MMBRenderTemplateBinding *);
void mm_brender_text_bind_generation(MMTextGenerationServices *, const MMBRenderTextBinding *);

#ifdef __cplusplus
}
#endif
#endif
