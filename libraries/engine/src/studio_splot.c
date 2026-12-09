/* Splot Machine policy converted from Studio splot.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/studio_splot.h"
#include "mm/browser_thumbnail.h"
#include "mm/frame_sound.h"

enum { CACHE_PURGE_INTERVAL = 5 };
static unsigned rolls_until_purge = CACHE_PURGE_INTERVAL;

#define SPLOT_CALL(action) s->effect(s->context, MM_STUDIO_SPLOT_##action, request)

static void dispose_decks(MMStudioSplot *splot)
{
    while (splot->deck_count)
        mm_shuffle_dispose(&splot->deck[--splot->deck_count]);
}

int mm_studio_splot_init(MMStudioSplot *splot, const MMStorageAllocator *allocator, MMU32 (*clock)(void *),
                         void *context)
{
    int asset;
    for (asset = 0; asset < MM_STUDIO_SPLOT_ASSET_COUNT; ++asset)
    {
        splot->random[asset].seed = mm_random_seed_from_ticks(clock(context));
        if (mm_shuffle_init(&splot->deck[asset], &splot->random[asset], allocator) != MM_STORAGE_OK)
        {
            dispose_decks(splot);
            return 0;
        }
        ++splot->deck_count;
    }
    return 1;
}

static int cleanup(const MMStudioSplotServices *s, MMStudioSplotRequest *request, MMStudioSplotEffect effect, int result)
{
    int status = s->effect(s->context, effect, request);
    return result >= 0 && status < 0 ? status : result;
}

static int end_busy(const MMStudioSplotServices *s, MMStudioSplotRequest *request, int status)
{
    request->value = 0;
    return cleanup(s, request, MM_STUDIO_SPLOT_BUSY, status);
}

int mm_studio_splot_prepare_view(MMI32 parent, const MMStudioSplotServices *s)
{
    MMStudioSplotRequest storage = {0};
    MMStudioSplotRequest *request = &storage;
    int status;
    request->value = parent;
    status = SPLOT_CALL(FIND_PARENT);
    if (status > 0)
        status = SPLOT_CALL(NEW_CLIENT);
    if (status > 0)
        status = SPLOT_CALL(NEW_MOVIE);
    if (status > 0)
    {
        status = SPLOT_CALL(ENABLE_SOUND);
        if (status > 0)
            status = SPLOT_CALL(NEW_VIEW);
        if (status > 0)
            status = SPLOT_CALL(INVALIDATE);
        else
            status = cleanup(s, request, MM_STUDIO_SPLOT_RELEASE_MOVIE, status);
    }
    return cleanup(s, request, MM_STUDIO_SPLOT_RELEASE_CLIENT, status);
}

static int selected_tag(const MMStudioSplot *splot, MMStudioSplotAsset asset,
                        const MMStudioSplotServices *s, MMStudioSplotRequest *request)
{
    request->asset = asset;
    request->index = splot->selected[asset];
    return SPLOT_CALL(READ_TAG);
}

static int ensure_catalog(const MMStudioSplot *splot, MMStudioSplotAsset asset, MMI32 *force_roll,
                          const MMStudioSplotServices *s, MMStudioSplotRequest *request)
{
    static const MMU32 root_types[] = {
        0x424b5448UL, 0x424b5448UL, 0x544d5448UL, 0x50525448UL, 0x534d5448UL /* BKTH, BKTH, TMTH, PRTH, SMTH */
    };
    int status;
    request->asset = asset;
    request->count = 0;
    status = SPLOT_CALL(CATALOG_COUNT);
    if (status < 0 || (status > 0 && request->count > 0))
        return status;
    request->root_type = root_types[asset];
    request->root_number = MM_BROWSER_THUMBNAIL_ANY;
    request->child_type = 0;
    if (asset == MM_STUDIO_SPLOT_CAMERA)
    {
        status = selected_tag(splot, MM_STUDIO_SPLOT_BACKGROUND, s, request);
        if (status <= 0)
            return status;
        request->root_number = request->tag.number;
        request->child_type = 0x43415448UL; /* CATH */
        request->asset = asset;
    }
    status = SPLOT_CALL(OPEN_CATALOG);
    if (status <= 0 || request->count <= 0)
        return cleanup(s, request, MM_STUDIO_SPLOT_CLOSE_CATALOG, status < 0 ? status : 0);
    *force_roll = 1;
    return status;
}

static int roll_assets(MMStudioSplot *splot, MMI32 *flags, const MMStudioSplotServices *s,
                       MMStudioSplotRequest *request)
{
    MMI32 selected, actors;
    int status = ensure_catalog(splot, MM_STUDIO_SPLOT_BACKGROUND, &flags[MM_STUDIO_SPLOT_ROLL_BACKGROUND], s, request);
    if (status <= 0)
        return status;
    if (flags[MM_STUDIO_SPLOT_ROLL_BACKGROUND])
    {
        selected = mm_shuffle_next(&splot->deck[MM_STUDIO_SPLOT_BACKGROUND], request->count);
        if (selected != splot->selected[MM_STUDIO_SPLOT_BACKGROUND])
        {
            request->asset = MM_STUDIO_SPLOT_CAMERA;
            status = SPLOT_CALL(CLOSE_CATALOG);
            if (status < 0)
                return status;
        }
        splot->selected[MM_STUDIO_SPLOT_BACKGROUND] = selected;
        flags[MM_STUDIO_SPLOT_ROLL_CAMERA] = 1;
    }
    status = ensure_catalog(splot, MM_STUDIO_SPLOT_CAMERA, &flags[MM_STUDIO_SPLOT_ROLL_CAMERA], s, request);
    if (status <= 0)
        return status;
    if (flags[MM_STUDIO_SPLOT_ROLL_CAMERA])
        splot->selected[MM_STUDIO_SPLOT_CAMERA] = mm_shuffle_next(&splot->deck[MM_STUDIO_SPLOT_CAMERA], request->count);

    status = ensure_catalog(splot, MM_STUDIO_SPLOT_ACTOR, &flags[MM_STUDIO_SPLOT_ROLL_CAST], s, request);
    if (status <= 0)
        return status;
    actors = request->count;
    status = ensure_catalog(splot, MM_STUDIO_SPLOT_PROP, &flags[MM_STUDIO_SPLOT_ROLL_CAST], s, request);
    if (status <= 0)
        return status;
    if (flags[MM_STUDIO_SPLOT_ROLL_CAST])
    {
        splot->selected[MM_STUDIO_SPLOT_ACTOR] = mm_shuffle_next(&splot->deck[MM_STUDIO_SPLOT_ACTOR], actors);
        splot->selected[MM_STUDIO_SPLOT_PROP] = mm_shuffle_next(&splot->deck[MM_STUDIO_SPLOT_PROP], request->count);
    }

    status = ensure_catalog(splot, MM_STUDIO_SPLOT_MUSIC, &flags[MM_STUDIO_SPLOT_ROLL_MUSIC], s, request);
    if (status <= 0)
        return status;
    if (flags[MM_STUDIO_SPLOT_ROLL_MUSIC])
        splot->selected[MM_STUDIO_SPLOT_MUSIC] = mm_shuffle_next(&splot->deck[MM_STUDIO_SPLOT_MUSIC], request->count);
    splot->dirty = flags[MM_STUDIO_SPLOT_ROLL_BACKGROUND] || flags[MM_STUDIO_SPLOT_ROLL_CAMERA] ||
                   flags[MM_STUDIO_SPLOT_ROLL_CAST] || flags[MM_STUDIO_SPLOT_ROLL_MUSIC];
    return 1;
}

int mm_studio_splot_roll(MMStudioSplot *splot, MMI32 flags[MM_STUDIO_SPLOT_ROLL_COUNT], const MMStudioSplotServices *s)
{
    MMStudioSplotRequest storage = {0};
    MMStudioSplotRequest *request = &storage;
    int status;
    splot->dirty = 0;
    if (splot->deck_count != MM_STUDIO_SPLOT_ASSET_COUNT)
        return 0;
    request->value = 1;
    status = SPLOT_CALL(BUSY);
    if (status <= 0)
        return status;
    return end_busy(s, request, roll_assets(splot, flags, s, request));
}

static int purge_files(const MMStudioSplotServices *s, MMStudioSplotRequest *request)
{
    int status;
    request->value = 1;
    status = SPLOT_CALL(BUSY);
    if (status <= 0)
        return status;
    return end_busy(s, request, SPLOT_CALL(PURGE_FILES));
}

static int replace_scene(const MMStudioSplotServices *s, MMStudioSplotRequest *request)
{
    int status = SPLOT_CALL(SCENE_COUNT);
    if (status > 0 && request->count > 0)
        status = SPLOT_CALL(REMOVE_SCENE);
    if (status <= 0)
        return status;
    request->value = MM_FRAME_SOUND_OFF;
    status = SPLOT_CALL(SOUND_DURATION);
    if (status > 0 && s->purge_cached_files)
    {
        status = SPLOT_CALL(STOP_SOUND);
        if (status > 0 && --rolls_until_purge == 0)
        {
            rolls_until_purge = CACHE_PURGE_INTERVAL;
            status = purge_files(s, request);
        }
    }
    return status;
}

static int cache_asset(const MMStudioSplot *splot, MMStudioSplotAsset asset, const MMStudioSplotServices *s,
                       MMStudioSplotRequest *request)
{
    int status = selected_tag(splot, asset, s, request);
    if (status > 0)
        status = SPLOT_CALL(CACHE_TAG);
    return status;
}

static int build_scene(const MMStudioSplot *splot, const MMStudioSplotServices *s, MMStudioSplotRequest *request)
{
    MMMovieSoundPlacement music = {0};
    MMTag background;
    int status = replace_scene(s, request);
    if (status > 0)
        status = selected_tag(splot, MM_STUDIO_SPLOT_BACKGROUND, s, request);
    if (status > 0)
        status = SPLOT_CALL(CACHE_BACKGROUND);
    if (status <= 0)
        return status;
    background = request->tag;
    status = SPLOT_CALL(ADD_SCENE);
    if (status <= 0)
        return status;
    request->value = MM_FRAME_SOUND_LONG;
    status = SPLOT_CALL(SOUND_DURATION);
    if (status > 0)
        status = selected_tag(splot, MM_STUDIO_SPLOT_CAMERA, s, request);
    if (status <= 0)
        return status;
    request->camera = request->tag.number;
    request->tag = background;
    request->child_type = 0x43414d20UL; /* CAM  */
    status = SPLOT_CALL(BUILD_CAMERA_TAG);
    if (status > 0)
        status = SPLOT_CALL(CACHE_TAG);
    if (status > 0)
        status = SPLOT_CALL(CHANGE_CAMERA);
    if (status > 0)
        status = cache_asset(splot, MM_STUDIO_SPLOT_ACTOR, s, request);
    if (status > 0)
        status = SPLOT_CALL(INSERT_ACTOR);
    if (status > 0)
        status = cache_asset(splot, MM_STUDIO_SPLOT_PROP, s, request);
    if (status > 0)
        status = SPLOT_CALL(INSERT_ACTOR);
    if (status > 0)
        status = SPLOT_CALL(RESET_TOOL);
    if (status > 0)
        status = cache_asset(splot, MM_STUDIO_SPLOT_MUSIC, s, request);
    if (status > 0)
    {
        music.tag = &request->tag;
        music.loop = 1;
        music.volume = MM_MOVIE_SOUND_DEFAULT_VOLUME;
        music.style = MM_MOVIE_SOUND_DEFAULT_STYLE;
        status = s->with_edit(s->context, mm_movie_edit_place_sound, &music);
    }
    if (status > 0)
        status = SPLOT_CALL(PLAY_SOUND);
    return status;
}

int mm_studio_splot_update(const MMStudioSplot *splot, const MMStudioSplotServices *s)
{
    MMStudioSplotRequest storage = {0};
    MMStudioSplotRequest *request = &storage;
    int status;
    if (!splot->dirty)
        return 1;
    request->value = 1;
    status = SPLOT_CALL(BUSY);
    if (status <= 0)
        return status;
    return end_busy(s, request, build_scene(splot, s, request));
}

int mm_studio_splot_dismiss(int accept, int has_movie, const MMStudioSplotServices *s)
{
    MMStudioSplotRequest storage = {0};
    MMStudioSplotRequest *request = &storage;
    int status = 1;
    if (has_movie && accept)
    {
        status = cleanup(s, request, MM_STUDIO_SPLOT_CLOSE_SCENE, status);
        status = cleanup(s, request, MM_STUDIO_SPLOT_CLEAR_UNDO, status);
        status = cleanup(s, request, MM_STUDIO_SPLOT_HANDOFF, status);
    }
    else if (has_movie && s->purge_cached_files)
    {
        status = SPLOT_CALL(STOP_SOUND);
        if (status > 0)
            status = purge_files(s, request);
    }
    return cleanup(s, request, MM_STUDIO_SPLOT_RELEASE_GRAPHICS, status);
}

int mm_studio_splot_dispose(MMStudioSplot *splot, int has_movie, const MMStudioSplotServices *s)
{
    MMStudioSplotRequest storage = {0};
    MMStudioSplotRequest *request = &storage;
    int status = 1, asset;
    if (has_movie)
    {
        status = cleanup(s, request, MM_STUDIO_SPLOT_STOP_SOUND, status);
        request->value = MM_FRAME_SOUND_SHORT;
        status = cleanup(s, request, MM_STUDIO_SPLOT_SOUND_DURATION, status);
    }
    status = cleanup(s, request, MM_STUDIO_SPLOT_RESTORE_PALETTE, status);
    status = cleanup(s, request, MM_STUDIO_SPLOT_RELEASE_MOVIE, status);
    for (asset = 0; asset < MM_STUDIO_SPLOT_ASSET_COUNT; ++asset)
    {
        request->asset = (MMStudioSplotAsset)asset;
        status = cleanup(s, request, MM_STUDIO_SPLOT_CLOSE_CATALOG, status);
    }
    dispose_decks(splot);
    return status;
}

#undef SPLOT_CALL
