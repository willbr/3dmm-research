#ifndef MM_ENGINE_STUDIO_THEATER_H
#define MM_ENGINE_STUDIO_THEATER_H
#include "scene_runtime.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioTheaterCommand
{
    MM_STUDIO_THEATER_PLAY, MM_STUDIO_THEATER_STOP, MM_STUDIO_THEATER_REWIND
} MMStudioTheaterCommand;

typedef enum MMStudioTheaterEffect
{
    MM_STUDIO_THEATER_CREATE, MM_STUDIO_THEATER_DUPLICATE, MM_STUDIO_THEATER_OPEN_COMPLETED,
    MM_STUDIO_THEATER_NEW_CLIENT, MM_STUDIO_THEATER_READ_PORTFOLIO, MM_STUDIO_THEATER_BUSY,
    MM_STUDIO_THEATER_HAS_MOVIE, MM_STUDIO_THEATER_CLOSE_VIEW, MM_STUDIO_THEATER_RELEASE_MOVIE,
    MM_STUDIO_THEATER_PURGE_FILES, MM_STUDIO_THEATER_OPEN_MOVIE, MM_STUDIO_THEATER_RELEASE_CLIENT,
    MM_STUDIO_THEATER_NEW_VIEW, MM_STUDIO_THEATER_HAS_SCENES, MM_STUDIO_THEATER_SWITCH_SCENE,
    MM_STUDIO_THEATER_PUBLISH_MOVIE, MM_STUDIO_THEATER_DISCARD_MOVIE, MM_STUDIO_THEATER_LOAD_COMPLETED,
    MM_STUDIO_THEATER_SHOW_VIEW, MM_STUDIO_THEATER_IS_PLAYING, MM_STUDIO_THEATER_TOGGLE_PLAY,
    MM_STUDIO_THEATER_STOP_SOUNDS
} MMStudioTheaterEffect;

typedef struct MMStudioTheaterRequest
{
    MMI32 value;
    int pending_movie;
} MMStudioTheaterRequest;

typedef struct MMStudioTheaterServices
{
    void *context;
    int purge_cached_files;
    int (*effect)(void *, MMStudioTheaterEffect, MMStudioTheaterRequest *);
    /* Lend the scene opened by SWITCH_SCENE, with the native guard installed
     * through the rewind seek. */
    int (*with_scene_runtime)(void *, MMSceneRuntimeApply, void *);
} MMStudioTheaterServices;

/* Positive effect results succeed, zero denotes failure or absence, and
 * negative results carry fatal host errors. The host owns the current movie
 * and a candidate during load. Publish transfers the candidate to the current
 * slot. Discard tears down the candidate's views before releasing it.
 * The legacy file-cache policy closes the old movie before opening its
 * replacement. Otherwise a failed replacement leaves the old movie open. */
int mm_studio_theater_open(MMI32 parent, int already_open, const MMStudioTheaterServices *);
int mm_studio_theater_load(const MMStudioTheaterServices *);
int mm_studio_theater_control(MMStudioTheaterCommand, const MMStudioTheaterServices *);
int mm_studio_theater_dispose(const MMStudioTheaterServices *);

#ifdef __cplusplus
}
#endif
#endif
