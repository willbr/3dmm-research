#ifndef MM_ENGINE_STUDIO_NAVIGATION_H
#define MM_ENGINE_STUDIO_NAVIGATION_H
#include "types.h"
#ifdef __cplusplus
extern "C" {
#endif

#define MM_STUDIO_NO_PROJECT 0xffffffffUL

typedef enum MMStudioExitChoice
{
    MM_STUDIO_EXIT_CANCEL, MM_STUDIO_EXIT_BUILDING, MM_STUDIO_EXIT_QUIT
} MMStudioExitChoice;

typedef enum MMStudioNavigationEffect
{
    MM_STUDIO_NAV_LOAD_STUDIO, MM_STUDIO_NAV_LOAD_FAILED, MM_STUDIO_NAV_RELEASE_ROOM,
    MM_STUDIO_NAV_RUN_PROJECT, MM_STUDIO_NAV_QUERY_EXIT, MM_STUDIO_NAV_CLOSE_STUDIO,
    MM_STUDIO_NAV_RESTORE_ROOM, MM_STUDIO_NAV_LOAD_BUILDING, MM_STUDIO_NAV_RELEASE_STUDIO,
    MM_STUDIO_NAV_ENSURE_INTERACTIVE, MM_STUDIO_NAV_FORCE_CLOSE, MM_STUDIO_NAV_MARK_QUIT
} MMStudioNavigationEffect;

typedef struct MMStudioNavigationServices
{
    void *context;
    int (*effect)(void *, MMStudioNavigationEffect, MMU32 value);
} MMStudioNavigationServices;

typedef struct MMStudioQuitState
{
    int quitting, modal_depth, suspended_commands, in_portfolio;
} MMStudioQuitState;

/* Results distinguish success (positive), refusal or an unavailable operation
 * (zero), and host errors (negative). Close Studio receives a cache-purge flag.
 * Query Exit returns an MMStudioExitChoice or a negative host error. */
int mm_studio_enter(MMU32 room, MMU32 project, const MMStudioNavigationServices *);
int mm_studio_return_to_building(const MMStudioNavigationServices *);
int mm_studio_exit(const MMStudioNavigationServices *);
int mm_studio_quit(const MMStudioQuitState *, int force, const MMStudioNavigationServices *);

typedef enum MMStudioPlace
{
    MM_STUDIO_PLACE_BUILDING, MM_STUDIO_PLACE_EDITOR
} MMStudioPlace;

typedef enum MMStudioPlaceEffect
{
    MM_STUDIO_PLACE_CREATE_EDITOR, MM_STUDIO_PLACE_REPORT_EDITOR_FAILURE,
    MM_STUDIO_PLACE_BEGIN_BUSY, MM_STUDIO_PLACE_PREPARE_BUILDING, MM_STUDIO_PLACE_RUN_BUILDING,
    MM_STUDIO_PLACE_END_BUSY, MM_STUDIO_PLACE_RELEASE_BUILDING
} MMStudioPlaceEffect;

typedef struct MMStudioPlaceServices
{
    void *context;
    int (*effect)(void *, MMStudioPlaceEffect);
    MMI32 (*cache_count)(void *, MMStudioPlace);
    int (*cache_budget)(void *, MMStudioPlace, MMI32 index, int restore);
} MMStudioPlaceServices;

/* Building setup owns a temporary interpreter and script. On a successful
 * script run, the script clears the busy cursor. On failure the host ends
 * setup's busy scope and releases both references. Cache budgets change only
 * after a place has started, with the new place restored before the old one
 * is purged. */
int mm_studio_start_place(MMStudioPlace, const MMStudioPlaceServices *);

#ifdef __cplusplus
}
#endif
#endif
