#ifndef MM_BRENDER_TEMPLATE_RENDERER_H
#define MM_BRENDER_TEMPLATE_RENDERER_H

#include "template_binding.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Studio's native allocation and diagnostics. */
const MMTemplateOwnerHost *mm_kauai_template_host(void);
const MMActionResourceHost *mm_kauai_action_host(void);
const MMBRenderTemplateBinding *mm_brender_studio_template_renderer(void);
void mm_kauai_template_reader(MMBRenderTemplateReader *);
void mm_kauai_template_diagnostic(void *, int);
void mm_kauai_text_read_services(MMTextResourceServices *);
void mm_kauai_template_validate(MMTemplateOwner *);
void mm_kauai_template_mark(MMTemplateOwner *);
void mm_kauai_font_check_index(MMI32 index, MMI32 count);
void mm_kauai_text_action_name_missing(void *);

int mm_brender_template_read(MMResourceCache *, MMU32, MMU32, MMOwnedBlock *, void **, MMI32 *);
MMTemplateOwner *mm_brender_template_fetch(MMResourceCache *, MMU32 type, MMU32 number, int *error);
int mm_brender_action_read(MMResourceCache *, MMU32, MMU32, MMOwnedBlock *, void **, MMI32 *);
int mm_brender_text_initialize(MMTemplateOwner *, MMResourceCache *, MMU32 type, MMU32 number, MMOwnedBlock *);
void mm_brender_text_generation_services(MMTextGenerationServices *);
MMTemplateOwner *mm_brender_text_create(const MMStringValue *, MMI32 shape, const MMTag *,
                                        const MMTemplateFontProvider *);
int mm_brender_text_action_names_read(const MMReadStream *, int encoding, MMStringConvert, void *context);
int mm_brender_text_action_names_load(MMResourceCache *, MMU32 number, int encoding, MMStringConvert, void *context);
void mm_brender_text_action_names_clear(void);
int mm_brender_text_action_name(MMI32 action, const MMStringValue *);

struct MMBodyOwner;
struct MMMaterialOwner;
/* Edit a preview on copies. Failure leaves the template reference and live
 * body intact. Success replaces the owned template and keeps the live body's
 * identity and visibility while installing the new shape and pose. */
int mm_brender_text_edit_preview(MMTemplateOwner **, struct MMBodyOwner *, const MMStringValue *, MMI32 shape,
                                 const MMTag *, MMI32 action, MMI32 cel);
MMI32 mm_brender_template_costume_count(MMTemplateOwner *, MMI32 set);
MMI32 mm_brender_template_costume_id(MMTemplateOwner *, MMI32 set, MMI32 index);
/* Cycle an applied costume in authored order. When the current ID is unknown,
 * use the body's retained costume. Publish the ID after applying the result. */
int mm_brender_template_cycle_costume(MMTemplateOwner *, struct MMBodyOwner *, MMI32 set, int known_id,
                                     MMI32 current_id, int next_accessory, MMI32 *selected_id);
void mm_brender_actor_effect_renderer(struct MMActorEffectRenderer *);

#ifdef __cplusplus
}
#endif
#endif
