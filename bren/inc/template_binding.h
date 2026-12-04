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
struct MMBodyRuntimeServices;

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
    void (*diagnostic)(void *, int);
} MMBRenderTemplateBinding;

typedef struct MMBRenderTemplateReader
{
    const MMTemplateOwnerHost *owner;
    const MMBRenderTextBinding *text;
    MMResourceBlockReader costume;
    MMStorageAllocator tables;
    const MMChunkPayloadServices *payloads;
    int debug_checks, allow_unnamed_regular;
    MMI32 (*cache_charge)(int text);
    void (*invalidate)(void *, void *, size_t);
    void (*diagnostic)(void *, int);
    void (*bad_text_order)(void *);
} MMBRenderTemplateReader;

/* The resource cache keys each host's template reader by its entry point.
 * Reading and body construction borrow the binding only during the call. */
int mm_brender_template_read_bound(MMResourceCache *, MMU32, MMU32, MMOwnedBlock *, void **, MMI32 *,
                                  const MMBRenderTemplateReader *);
int mm_brender_text_read_bound(MMTemplateOwner *, MMResourceCache *, MMU32, MMU32, MMOwnedBlock *,
                              const MMBRenderTemplateReader *);
MMTemplateOwner *mm_brender_template_fetch_cached(MMResourceCache *, MMU32, MMU32, MMResourceBlockReader, int *);
void mm_brender_template_bind_runtime(MMTemplateRuntimeServices *, MMTemplateOwner *, const MMBRenderTemplateBinding *);
struct MMBodyOwner *mm_brender_template_make_body(MMTemplateOwner *, const MMBRenderTemplateBinding *);
int mm_brender_template_apply_defaults(MMTemplateOwner *, struct MMBodyOwner *, const MMBRenderTemplateBinding *);
void mm_brender_template_locate_rest(MMTemplateOwner *, struct MMBodyOwner *, const struct MMBodyRuntimeServices *);
MMMaterialOwner *mm_brender_template_fetch_costume(MMTemplateOwner *, MMI32, MMResourceBlockReader);
void mm_brender_text_bind_generation(MMTextGenerationServices *, const MMBRenderTextBinding *);

#ifdef __cplusplus
}
#endif
#endif
