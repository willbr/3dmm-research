/* Actor costume easel and preview policy converted from esl.cpp and ape.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_actor_easel.h"
#include "mm/playback.h"
#include "mm/wide.h"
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
    preview->action = preview->cel = 0;
    preview->resources = 0;
    preview->cycling = 0;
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

enum
{
    PREVIEW_TEMPLATE = 1, PREVIEW_BODY = 2, PREVIEW_WORLD = 4, PREVIEW_LIGHT = 8, PREVIEW_CLOCK = 16
};

#define SCENE(operation, value) scene->effect(scene->context, MM_STUDIO_PREVIEW_##operation, value)

static int acquire(MMStudioActorPreview *preview, const MMStudioPreviewSceneServices *scene,
                   MMStudioPreviewEffect effect, unsigned resource)
{
    int status = scene->effect(scene->context, effect, 0);
    if (status > 0)
        preview->resources |= resource;
    return status;
}

static int reframe(const MMStudioPreviewSceneServices *scene)
{
    int status = SCENE(SCALE, 0);
    return status > 0 ? SCENE(REDRAW, 0) : status;
}

int mm_studio_actor_preview_set_view(MMStudioActorPreview *preview, MMStudioPreviewView view,
                                     const unsigned short custom[3], const MMStudioPreviewSceneServices *scene)
{
    unsigned short angles[3];
    unsigned axes = mm_studio_actor_preview_view(preview, view, custom, angles);
    int status = scene->orient(scene->context, axes, angles);
    return status > 0 ? reframe(scene) : status;
}

int mm_studio_actor_preview_action(MMStudioActorPreview *preview, MMI32 action,
                                   const MMStudioPreviewSceneServices *scene)
{
    int status = scene->pose(scene->context, action, 0);
    if (status <= 0)
        return status;
    preview->action = action;
    preview->cel = 0;
    return reframe(scene);
}

int mm_studio_actor_preview_display(MMStudioActorPreview *preview, MMI32 cel,
                                    const MMStudioPreviewSceneServices *scene)
{
    int status = scene->pose(scene->context, preview->action, cel);
    if (status > 0)
    {
        preview->cel = cel;
        status = SCENE(REDRAW, 0);
    }
    return status < 0 ? status : 1;
}

int mm_studio_actor_preview_tick(MMStudioActorPreview *preview, const MMStudioPreviewSceneServices *scene)
{
    int status = 1;
    if (preview->cycling)
        status = mm_studio_actor_preview_display(preview, mm_signed_word((MMU32)preview->cel + 1), scene);
    if (status >= 0)
        status = SCENE(ARM_ALARM, MM_PLAYBACK_FRAME_TICKS);
    return status < 0 ? status : 1;
}

int mm_studio_actor_preview_setup(MMStudioActorPreview *preview, MMI32 action, int cycling, int copy_costume,
                                  const MMStudioActorPreviewServices *brush, const MMStudioPreviewSceneServices *scene)
{
    int cleanup, status = acquire(preview, scene, MM_STUDIO_PREVIEW_RETAIN_TEMPLATE, PREVIEW_TEMPLATE);
    preview->cycling = cycling != 0;
    if (status > 0)
        status = acquire(preview, scene, MM_STUDIO_PREVIEW_CREATE_BODY, PREVIEW_BODY);
    if (status > 0 && copy_costume)
        status = SCENE(COPY_COSTUME, 0);
    if (status > 0)
    {
        MMI32 count = scene->body_set_count(scene->context);
        status = count < 0 ? count : mm_studio_actor_preview_prepare(preview, count, brush);
    }
    if (status > 0)
        status = acquire(preview, scene, MM_STUDIO_PREVIEW_CREATE_WORLD, PREVIEW_WORLD);
    if (status > 0)
        status = acquire(preview, scene, MM_STUDIO_PREVIEW_ADD_LIGHT, PREVIEW_LIGHT);
    if (status > 0)
        status = SCENE(SHOW_BODY, 0);
    if (status > 0)
        status = mm_studio_actor_preview_set_view(preview, MM_STUDIO_PREVIEW_VIEW_DEFAULT, NULL, scene);
    if (status > 0)
        status = mm_studio_actor_preview_action(preview, action, scene);
    if (status > 0 && preview->cycling)
    {
        status = acquire(preview, scene, MM_STUDIO_PREVIEW_START_CLOCK, PREVIEW_CLOCK);
        if (status > 0)
            status = SCENE(ARM_ALARM, 0);
    }
    if (status > 0)
        return status;
    cleanup = mm_studio_actor_preview_release(preview, scene);
    return status == 0 && cleanup < 0 ? cleanup : status;
}

int mm_studio_actor_preview_release(MMStudioActorPreview *preview, const MMStudioPreviewSceneServices *scene)
{
    static const struct PreviewRelease
    {
        unsigned owned;
        MMStudioPreviewEffect effect;
    } order[] = {
        {PREVIEW_CLOCK, MM_STUDIO_PREVIEW_STOP_CLOCK},
        {PREVIEW_LIGHT, MM_STUDIO_PREVIEW_REMOVE_LIGHT},
        {PREVIEW_TEMPLATE, MM_STUDIO_PREVIEW_RELEASE_TEMPLATE},
        {PREVIEW_BODY, MM_STUDIO_PREVIEW_RELEASE_BODY},
        {PREVIEW_WORLD, MM_STUDIO_PREVIEW_RELEASE_WORLD}
    };
    unsigned i, acquired = preview->resources;
    int result = 1;
    preview->resources = 0;
    preview->cycling = 0;
    for (i = 0; i < sizeof(order) / sizeof(order[0]); ++i)
        if (acquired & order[i].owned)
        {
            int status = scene->effect(scene->context, order[i].effect, 0);
            if (status < 0 && result > 0)
                result = status;
        }
    mm_studio_actor_preview_dispose(preview);
    return result;
}
#undef SCENE

void mm_studio_actor_preview_camera(const MMBodyBounds *bounds, MMI32 width, MMI32 height, MMStudioPreviewCamera *camera)
{
    enum { PREVIEW_FOV = 60 * 182 };
    MMI32 body_width = mm_fixed_sub(bounds->max[0], bounds->min[0]);
    MMI32 body_height = mm_fixed_sub(bounds->max[1], bounds->min[1]);
    MMI32 body_aspect = mm_fixed_div(body_height, body_width);
    MMI32 view_aspect = mm_fixed_div(mm_signed_word((MMU32)height << 16), mm_signed_word((MMU32)width << 16));
    MMI32 extent = body_height;
    MMI32 cotangent = mm_fixed_div(mm_angle_cos(PREVIEW_FOV / 2), mm_angle_sin(PREVIEW_FOV / 2));
    if (body_aspect <= view_aspect)
        extent = mm_fixed_mul(body_width, view_aspect);
    camera->position.dxr = mm_fixed_mul(mm_fixed_add(bounds->min[0], bounds->max[0]), 32768L);
    camera->position.dyr = mm_fixed_mul(mm_fixed_add(bounds->min[1], bounds->max[1]), 32768L);
    camera->position.dzr = mm_fixed_add(mm_fixed_mul(mm_fixed_mul(extent, 32768L), cotangent), bounds->max[2]);
    camera->near_plane = camera->position.dzr < 655360L ? 6553L : 65536L;
    camera->far_plane = 65536000L;
    camera->fov = PREVIEW_FOV;
}
