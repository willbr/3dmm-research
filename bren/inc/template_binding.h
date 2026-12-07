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
struct MMActorEffectRenderer;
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

/* The owner borrows this renderer profile for its lifetime. */
typedef struct MMTemplateRenderBinding
{
    MMResourceBlockReader action, model, costume;
    const MMBRenderTextBinding *text;
    void (*diagnostic)(void *, int);
    void (*validate)(MMTemplateOwner *);
    int (*text_action_name)(MMI32, const MMStringValue *);
    int require_text_font, allow_text_costumes;
} MMBRenderTemplateBinding;

typedef struct MMBRenderTemplateReader
{
    const MMTemplateOwnerHost *owner;
    MMStorageAllocator tables;
    const MMChunkPayloadServices *payloads;
    int debug_checks, allow_unnamed_regular;
    MMI32 (*cache_charge)(int text);
    void (*invalidate)(void *, void *, size_t);
    void (*diagnostic)(void *, int);
    void (*bad_text_order)(void *);
} MMBRenderTemplateReader;

/* The resource cache keys each host's template reader by its entry point. */
int mm_brender_template_read_bound(MMResourceCache *, MMU32, MMU32, MMOwnedBlock *, void **, MMI32 *,
                                  const MMBRenderTemplateReader *);
int mm_brender_text_read_bound(MMTemplateOwner *, MMResourceCache *, MMU32, MMU32, MMOwnedBlock *,
                              const MMBRenderTemplateReader *);
MMTemplateOwner *mm_brender_template_fetch_cached(MMResourceCache *, MMU32, MMU32, MMResourceBlockReader, int *);
struct MMBodyOwner *mm_brender_template_body(MMTemplateOwner *);
int mm_brender_template_default_costume(MMTemplateOwner *, struct MMBodyOwner *);
MMMaterialOwner *mm_brender_template_costume(MMTemplateOwner *, MMI32 id);
void mm_brender_template_rest(MMTemplateOwner *, unsigned short *x, unsigned short *y, unsigned short *z);
void mm_brender_template_rest_pose(MMTemplateOwner *, struct MMBodyOwner *);
/* Locate at the origin in rest orientation followed by the selected X/Y/Z rotations. */
void mm_brender_template_preview_pose(MMTemplateOwner *, struct MMBodyOwner *, unsigned axes,
                                    const unsigned short angles[3], const struct MMBodyRuntimeServices *);
int mm_brender_template_action_name(MMTemplateOwner *, MMI32 action, const MMStringValue *);
int mm_brender_text_action_names_read(const MMReadStream *, int encoding, MMStringConvert, void *context);
int mm_brender_text_action_names_load(MMResourceCache *, MMU32 number, int encoding, MMStringConvert, void *context);
void mm_brender_text_action_names_clear(void);
int mm_brender_text_action_lookup(MMI32 action, const MMStringValue *, void (*missing)(void *));
int mm_brender_template_distance(MMTemplateOwner *, MMI32 action, MMI32 cel, MMI32 *distance);
/* Opaque scalar outputs use the C engine's four-byte fixed-point layout. */
int mm_brender_template_set_cel(MMTemplateOwner *, struct MMBodyOwner *, MMI32 action, MMI32 cel, void *distance);
int mm_brender_template_cel_count(MMTemplateOwner *, MMI32 action, void *count);
int mm_brender_template_action_flags(MMTemplateOwner *, MMI32 action, void *flags);
int mm_brender_template_sound(MMTemplateOwner *, MMI32 action, MMI32 cel, int *exists, MMTag *);
int mm_brender_template_is_accessory(MMTemplateOwner *, MMI32 set);
int mm_brender_template_accessory_set(MMTemplateOwner *, MMI32 set, void *out);
int mm_brender_template_same_accessory(MMTemplateOwner *, MMI32 first, MMI32 second);
MMTemplateOwner *mm_brender_text_duplicate(MMTemplateOwner *);
int mm_brender_text_change(MMTemplateOwner *, const MMStringValue *, MMI32 shape, const MMTag *);
int mm_brender_text_adjust_body(MMTemplateOwner *, struct MMBodyOwner *);
void mm_brender_template_effects(const struct MMBRenderBody *, struct MMActorEffectRenderer *);
void mm_brender_text_bind_generation(MMTextGenerationServices *, const MMBRenderTextBinding *);

#ifdef __cplusplus
}
#endif
#endif
