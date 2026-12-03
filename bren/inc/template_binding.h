#ifndef MM_BRENDER_TEMPLATE_BINDING_H
#define MM_BRENDER_TEMPLATE_BINDING_H

#include "mm/template_runtime.h"
#include "mm/text_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMBRenderBody;

typedef struct MMBRenderTemplateBinding
{
    const struct MMBRenderBody *body;
    MMResourceBlockReader action, model, costume;
} MMBRenderTemplateBinding;

/* Borrow the binding until the operation returns. Supply the default-costume
 * callback before calling mm_template_create_body. */
void mm_brender_template_bind_runtime(MMTemplateRuntimeServices *, MMTemplateOwner *, const MMBRenderTemplateBinding *);
void mm_brender_template_bind_body(MMTemplateCreateServices *, const MMBRenderTemplateBinding *);

#ifdef __cplusplus
}
#endif
#endif
