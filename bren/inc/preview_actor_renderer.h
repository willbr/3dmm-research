#ifndef MM_BRENDER_PREVIEW_ACTOR_RENDERER_H
#define MM_BRENDER_PREVIEW_ACTOR_RENDERER_H

#include "mm/preview_actor_edit.h"
#include "mm/preview_metadata.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMTemplateFontProvider;
struct MMFontOwner;
struct MMBRenderBody;

typedef struct MMBRenderPreviewActorResources
{
    const struct MMBRenderBody *body;
    struct MMTemplateOwner *(*fetch_template)(MMResourceCache *, MMU32 type, MMU32 number, int *error);
    struct MMMaterialOwner *(*fetch_material)(MMResourceCache *, MMU32 type, MMU32 number);
    struct MMBodyOwner *(*create_body)(struct MMTemplateOwner *);
    int (*adjust_text_body)(struct MMTemplateOwner *, struct MMBodyOwner *);
    MMActorTemplateDistance *distance;
    MMActorEffectRenderer renderer;
    int (*template_sound)(struct MMTemplateOwner *, MMI32 action, MMI32 cel, int *exists, MMTag *);
} MMBRenderPreviewActorResources;

MMBRenderPreviewActorResources mm_brender_preview_kauai_resources(void);
const MMBRenderPreviewActorResources *mm_brender_preview_file_resources(void);
struct MMMaterialOwner *mm_brender_preview_file_text_material(void);
struct MMFontOwner *mm_brender_preview_file_font(MMResourceCache *, MMU32 type, MMU32 number);
int mm_brender_preview_file_shade(void *, const MMReadStream *);

/* Borrow the binding for one synchronous actor operation. The renderer
 * provides the track, template, material and body effects. The host resolves
 * document-specific resources, binds text fonts and supplies diagnostics.
 * Host callbacks must not unwind and may report a failure through fault. */
typedef struct MMBRenderPreviewActor
{
    const MMPreviewActor *actor;
    const struct MMMovieSessionGraph *graph;
    const MMStorageAllocator *track_allocator;
    int trash_unused;
    void *context;
    MMResourceCache *(*resolve)(void *, MMI32 source, MMU32 type, MMU32 number);
    const struct MMTemplateFontProvider *fonts;
    int (*fault)(void *);
    void (*diagnostic)(void *, int);
    const MMBRenderPreviewActorResources *resources;
    MMResourceCache *text_draft; /* Optional template zero and appearance in a private draft. */
} MMBRenderPreviewActor;

struct MMPreviewLiveProp;
void mm_brender_preview_actor_services(MMBRenderPreviewActor *, MMPreviewActorServices *);
MMPreviewActor *mm_brender_preview_actor_new(void);
void mm_brender_preview_actor_release(void *, void *actor);
/* Ordinary load failure transfers the partial actor for the caller's cleanup.
 * Allocation failure leaves out untouched. */
int mm_brender_preview_actor_open(MMPreviewActor **out, MMU32 number, MMWide *draw_clock, const MMBRenderPreviewActor *);
int mm_brender_preview_prop_create(MMPreviewActor *, const struct MMPreviewLiveProp *, int order, int system,
                                  MMWide *draw_clock, const MMBRenderPreviewActor *);
int mm_brender_preview_actor_seek(MMPreviewActor *, MMI32 frame, const MMBRenderPreviewActor *);
void mm_brender_preview_timeline_services(MMBRenderPreviewActor *, MMActorEffectRenderer *,
                                          MMPreviewTimelineServices *);
void mm_brender_preview_actor_edit_services(MMPreviewActorEditServices *, const MMBRenderPreviewActorResources *);
MMPreviewCostumeCatalog mm_brender_preview_actor_costumes(const MMBRenderPreviewActorResources *);
int mm_brender_preview_actor_replace_events(MMPreviewActor *, MMI32 source, MMBlockTransform,
                                            const MMPreviewActorServices *);

#ifdef __cplusplus
}
#endif
#endif
