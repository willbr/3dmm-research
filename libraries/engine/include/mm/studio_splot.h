#ifndef MM_ENGINE_STUDIO_SPLOT_H
#define MM_ENGINE_STUDIO_SPLOT_H
#include "movie_edit.h"
#include "random.h"
#include "tag.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioSplotAsset
{
    MM_STUDIO_SPLOT_BACKGROUND, MM_STUDIO_SPLOT_CAMERA, MM_STUDIO_SPLOT_ACTOR,
    MM_STUDIO_SPLOT_PROP, MM_STUDIO_SPLOT_MUSIC, MM_STUDIO_SPLOT_ASSET_COUNT
} MMStudioSplotAsset;

enum { MM_STUDIO_SPLOT_ROLL_BACKGROUND, MM_STUDIO_SPLOT_ROLL_CAMERA, MM_STUDIO_SPLOT_ROLL_CAST,
       MM_STUDIO_SPLOT_ROLL_MUSIC, MM_STUDIO_SPLOT_ROLL_COUNT };

typedef struct MMStudioSplot
{
    MMRandom random[MM_STUDIO_SPLOT_ASSET_COUNT];
    MMShuffle deck[MM_STUDIO_SPLOT_ASSET_COUNT];
    MMI32 selected[MM_STUDIO_SPLOT_ASSET_COUNT];
    int deck_count, dirty;
} MMStudioSplot;

typedef enum MMStudioSplotEffect
{
    MM_STUDIO_SPLOT_FIND_PARENT, MM_STUDIO_SPLOT_NEW_CLIENT, MM_STUDIO_SPLOT_NEW_MOVIE,
    MM_STUDIO_SPLOT_ENABLE_SOUND, MM_STUDIO_SPLOT_NEW_VIEW, MM_STUDIO_SPLOT_INVALIDATE,
    MM_STUDIO_SPLOT_RELEASE_CLIENT, MM_STUDIO_SPLOT_BUSY, MM_STUDIO_SPLOT_CATALOG_COUNT,
    MM_STUDIO_SPLOT_OPEN_CATALOG, MM_STUDIO_SPLOT_CLOSE_CATALOG, MM_STUDIO_SPLOT_READ_TAG,
    MM_STUDIO_SPLOT_SCENE_COUNT, MM_STUDIO_SPLOT_REMOVE_SCENE, MM_STUDIO_SPLOT_SOUND_DURATION,
    MM_STUDIO_SPLOT_STOP_SOUND, MM_STUDIO_SPLOT_PURGE_FILES, MM_STUDIO_SPLOT_CACHE_BACKGROUND,
    MM_STUDIO_SPLOT_ADD_SCENE, MM_STUDIO_SPLOT_BUILD_CAMERA_TAG, MM_STUDIO_SPLOT_CACHE_TAG,
    MM_STUDIO_SPLOT_CHANGE_CAMERA, MM_STUDIO_SPLOT_INSERT_ACTOR, MM_STUDIO_SPLOT_RESET_TOOL,
    MM_STUDIO_SPLOT_PLAY_SOUND, MM_STUDIO_SPLOT_CLOSE_SCENE,
    MM_STUDIO_SPLOT_CLEAR_UNDO, MM_STUDIO_SPLOT_HANDOFF, MM_STUDIO_SPLOT_RELEASE_GRAPHICS,
    MM_STUDIO_SPLOT_RESTORE_PALETTE, MM_STUDIO_SPLOT_RELEASE_MOVIE
} MMStudioSplotEffect;

typedef struct MMStudioSplotRequest
{
    MMStudioSplotAsset asset;
    MMI32 index, count, value;
    MMU32 root_type, root_number, child_type, camera;
    MMTag tag;
} MMStudioSplotRequest;

typedef struct MMStudioSplotServices
{
    void *context;
    int purge_cached_files;
    int (*effect)(void *, MMStudioSplotEffect, MMStudioSplotRequest *);
    MMMovieEditScope with_edit;
} MMStudioSplotServices;

/* Start with a zeroed owner at a stable address. Each deck samples the clock
 * independently. Dispose releases all initialized decks. Effects return
 * positive on success, zero for ordinary failure, and negative for fatal errors.
 * The host owns the native movie and content catalogs. OPEN_CATALOG publishes
 * the opened row count. A failed or empty open is followed by CLOSE_CATALOG. */
int mm_studio_splot_init(MMStudioSplot *, const MMStorageAllocator *, MMU32 (*clock)(void *), void *context);
int mm_studio_splot_prepare_view(MMI32 parent, const MMStudioSplotServices *);
int mm_studio_splot_roll(MMStudioSplot *, MMI32 flags[MM_STUDIO_SPLOT_ROLL_COUNT], const MMStudioSplotServices *);
int mm_studio_splot_update(const MMStudioSplot *, const MMStudioSplotServices *);
int mm_studio_splot_dismiss(int accept, int has_movie, const MMStudioSplotServices *);
int mm_studio_splot_dispose(MMStudioSplot *, int has_movie, const MMStudioSplotServices *);

#ifdef __cplusplus
}
#endif
#endif
