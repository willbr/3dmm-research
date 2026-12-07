#ifndef MM_ENGINE_STUDIO_ACTOR_EASEL_H
#define MM_ENGINE_STUDIO_ACTOR_EASEL_H

#include "actor_transaction.h"
#include "string_value.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioPreviewTool
{
    MM_STUDIO_PREVIEW_NONE, MM_STUDIO_PREVIEW_COSTUME, MM_STUDIO_PREVIEW_ACCESSORY
} MMStudioPreviewTool;

typedef enum MMStudioPreviewCursor
{
    MM_STUDIO_PREVIEW_CURSOR_DEFAULT, MM_STUDIO_PREVIEW_CURSOR_COSTUME, MM_STUDIO_PREVIEW_CURSOR_HAND
} MMStudioPreviewCursor;

typedef enum MMStudioActorEaselInitEffect
{
    MM_STUDIO_ACTOR_EASEL_CAPTURE, MM_STUDIO_ACTOR_EASEL_PREVIEW,
    MM_STUDIO_ACTOR_EASEL_COSTUME_TOOL, MM_STUDIO_ACTOR_EASEL_NAME
} MMStudioActorEaselInitEffect;

typedef enum MMStudioPreviewView
{
    MM_STUDIO_PREVIEW_VIEW_DEFAULT, MM_STUDIO_PREVIEW_VIEW_NEXT, MM_STUDIO_PREVIEW_VIEW_CUSTOM
} MMStudioPreviewView;

typedef struct MMStudioActorPreview
{
    MMCollectionStorage costumes;
    MMTag unused_tag;
    MMI32 unused_costume;
    MMI32 count, single_accessory, viewpoint;
    MMStudioPreviewTool tool;
} MMStudioActorPreview;

typedef struct MMStudioActorPreviewServices
{
    void *context;
    int (*is_accessory)(void *, MMI32 set);
    int (*accessory_set)(void *, MMI32 from, MMI32 *set);
    int (*costume_count)(void *, MMI32 set);
    int (*cycle)(void *, MMI32 set, int known, MMI32 previous, int accessory, MMI32 *next);
    int (*scale)(void *);
    int (*redraw)(void *);
} MMStudioActorPreviewServices;

/* Positive status means success or true, zero means refusal or false, and
 * negative status means a fatal host error. Actors and tags stay owned by
 * the host. Each preview owns a fixed-size table of borrowed change records. */
int mm_studio_actor_easel_prepare(void *, int (*)(void *, MMStudioActorEaselInitEffect));
int mm_studio_actor_easel_has_rename(const MMStringValue *original, const MMStringValue *draft);
/* Preserve the host's fill values for unused fields in saved costume events. */
int mm_studio_actor_preview_init(MMStudioActorPreview *, const MMStorageAllocator *,
                                 const MMTag *unused_tag, MMI32 unused_costume);
int mm_studio_actor_preview_prepare(MMStudioActorPreview *, MMI32 count, const MMStudioActorPreviewServices *);
void mm_studio_actor_preview_dispose(MMStudioActorPreview *);
int mm_studio_actor_preview_cursor(const MMStudioActorPreview *, MMI32 set, const MMStudioActorPreviewServices *);
int mm_studio_actor_preview_click(MMStudioActorPreview *, MMI32 set, const MMStudioActorPreviewServices *);
void mm_studio_actor_preview_material(MMStudioActorPreview *, MMI32 set, const MMTag *);
MMActorCostumeBatch mm_studio_actor_preview_costumes(MMStudioActorPreview *);
/* Return a mask of the X, Y and Z post-rotations in the output angles array.
 * A custom view is followed by the default view when stepped. */
unsigned mm_studio_actor_preview_view(MMStudioActorPreview *, MMStudioPreviewView,
                                     const unsigned short custom[3], unsigned short angles[3]);

#ifdef __cplusplus
}
#endif
#endif
