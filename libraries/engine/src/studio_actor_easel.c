/* Actor costume easel and preview policy converted from esl.cpp and ape.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_actor_easel.h"
#include <string.h>

typedef struct PreviewCostume
{
    MMActorCostumeChange change;
    int changed;
} PreviewCostume;

int mm_studio_actor_easel_prepare(void *context, int (*effect)(void *, MMStudioActorEaselInitEffect))
{
    int status = effect(context, MM_STUDIO_ACTOR_EASEL_CAPTURE);
    if (status > 0)
        status = effect(context, MM_STUDIO_ACTOR_EASEL_PREVIEW);
    if (status > 0)
        status = effect(context, MM_STUDIO_ACTOR_EASEL_COSTUME_TOOL);
    return status > 0 ? effect(context, MM_STUDIO_ACTOR_EASEL_NAME) : status;
}

int mm_studio_actor_easel_has_rename(const MMStringValue *original, const MMStringValue *draft)
{
    return !mm_string_value_equal_values(original, draft) && mm_string_value_has_non_space(draft);
}

int mm_studio_actor_preview_init(MMStudioActorPreview *preview, const MMStorageAllocator *allocator,
                                 const MMTag *unused_tag, MMI32 unused_costume)
{
    int status = mm_storage_init(&preview->costumes, allocator);
    memset(&preview->unused_tag, 0, sizeof(preview->unused_tag));
    if (unused_tag)
        preview->unused_tag = *unused_tag;
    preview->unused_costume = unused_costume;
    preview->count = 0;
    preview->single_accessory = -1;
    preview->viewpoint = 0;
    preview->tool = MM_STUDIO_PREVIEW_NONE;
    return status == MM_STORAGE_OK;
}

int mm_studio_actor_preview_prepare(MMStudioActorPreview *preview, MMI32 count, const MMStudioActorPreviewServices *s)
{
    MMI32 set, single = -1;
    MMU32 bytes;
    if (count < 0 || (MMU32)count > (MM_STORAGE_LIMIT - 1) / sizeof(PreviewCostume))
        return 0;
    for (set = 0; set < count; ++set)
    {
        int status = s->is_accessory(s->context, set);
        if (status < 0)
            return status;
        if (status)
        {
            if (single >= 0)
            {
                single = -1;
                break;
            }
            single = set;
        }
    }
    bytes = (MMU32)count * sizeof(PreviewCostume);
    if (mm_storage_resize_exact(&preview->costumes, 0, bytes, MM_STORAGE_NORMAL) != MM_STORAGE_OK)
        return 0;
    if (bytes)
        memset(preview->costumes.buffers[0].data, 0, bytes);
    preview->count = count;
    preview->single_accessory = single;
    return 1;
}

void mm_studio_actor_preview_dispose(MMStudioActorPreview *preview)
{
    mm_storage_dispose(&preview->costumes);
    preview->count = 0;
}

static PreviewCostume *costume_at(MMStudioActorPreview *preview, MMI32 set)
{
    return (PreviewCostume *)preview->costumes.buffers[0].data + set;
}

static int valid_set(const MMStudioActorPreview *preview, MMI32 set)
{
    return set >= 0 && set < preview->count;
}

static int accessory_set(const MMStudioActorPreview *preview, MMI32 from, MMI32 *set,
                         const MMStudioActorPreviewServices *s)
{
    if (preview->single_accessory >= 0)
    {
        *set = preview->single_accessory;
        return 1;
    }
    return s->accessory_set(s->context, from, set);
}

int mm_studio_actor_preview_cursor(const MMStudioActorPreview *preview, MMI32 set,
                                   const MMStudioActorPreviewServices *s)
{
    MMI32 accessory;
    int status;
    if (!valid_set(preview, set))
        return MM_STUDIO_PREVIEW_CURSOR_DEFAULT;
    if (preview->tool == MM_STUDIO_PREVIEW_COSTUME)
    {
        status = s->costume_count(s->context, set);
        return status < 0 ? status : status > 1 ? MM_STUDIO_PREVIEW_CURSOR_COSTUME : MM_STUDIO_PREVIEW_CURSOR_DEFAULT;
    }
    if (preview->tool == MM_STUDIO_PREVIEW_ACCESSORY)
    {
        status = accessory_set(preview, set, &accessory, s);
        return status < 0 ? status : status ? MM_STUDIO_PREVIEW_CURSOR_HAND : MM_STUDIO_PREVIEW_CURSOR_DEFAULT;
    }
    return MM_STUDIO_PREVIEW_CURSOR_DEFAULT;
}

int mm_studio_actor_preview_click(MMStudioActorPreview *preview, MMI32 set, const MMStudioActorPreviewServices *s)
{
    int accessory = preview->tool == MM_STUDIO_PREVIEW_ACCESSORY;
    int status = 1;
    if (!valid_set(preview, set))
        return 1;
    if (accessory)
        status = accessory_set(preview, set, &set, s);
    if (status > 0 && valid_set(preview, set) && (accessory || preview->tool == MM_STUDIO_PREVIEW_COSTUME))
    {
        PreviewCostume *costume = costume_at(preview, set);
        MMI32 next;
        int known = costume->changed && costume->change.custom;
        status = s->cycle(s->context, set, known, known ? costume->change.costume : 0, accessory, &next);
        if (status > 0)
        {
            if (!costume->changed)
                costume->change.tag = preview->unused_tag;
            costume->change.body_set = set;
            costume->change.costume = next;
            costume->change.custom = 1;
            costume->changed = 1;
        }
        if (status >= 0 && accessory)
            status = s->scale(s->context);
    }
    return status < 0 ? status : s->redraw(s->context);
}

void mm_studio_actor_preview_material(MMStudioActorPreview *preview, MMI32 set, const MMTag *material)
{
    if (valid_set(preview, set))
    {
        PreviewCostume *costume = costume_at(preview, set);
        MMActorCostumeChange change = {0};
        change.tag = *material;
        change.body_set = set;
        change.costume = preview->unused_costume;
        costume->change = change;
        costume->changed = 1;
    }
}

static int read_costume(void *context, MMI32 set, MMActorCostumeChange *change)
{
    MMStudioActorPreview *preview = context;
    PreviewCostume *costume;
    if (!valid_set(preview, set))
        return 0;
    costume = costume_at(preview, set);
    if (!costume->changed)
        return 0;
    *change = costume->change;
    return 1;
}

MMActorCostumeBatch mm_studio_actor_preview_costumes(MMStudioActorPreview *preview)
{
    MMActorCostumeBatch batch;
    batch.context = preview;
    batch.count = preview->count;
    batch.read = read_costume;
    return batch;
}

unsigned mm_studio_actor_preview_view(MMStudioActorPreview *preview, MMStudioPreviewView view,
                                     const unsigned short custom[3], unsigned short angles[3])
{
    /* Keep the original BR_ANGLE_DEG conversion of 182 angle units per degree. */
    enum { QUARTER_TURN = 90 * 182, VIEW_COUNT = 5 };
    angles[0] = angles[1] = angles[2] = 0;
    if (view == MM_STUDIO_PREVIEW_VIEW_CUSTOM)
    {
        preview->viewpoint = -1;
        memcpy(angles, custom, 3 * sizeof(*angles));
        return 7;
    }
    preview->viewpoint = view == MM_STUDIO_PREVIEW_VIEW_NEXT ? (preview->viewpoint + 1) % VIEW_COUNT : 0;
    if (preview->viewpoint == 4)
    {
        angles[0] = QUARTER_TURN;
        return 1;
    }
    angles[1] = (unsigned short)(QUARTER_TURN * preview->viewpoint);
    return preview->viewpoint ? 2 : 0;
}
