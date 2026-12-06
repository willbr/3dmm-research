#ifndef MM_ENGINE_STUDIO_SCENE_SORTER_H
#define MM_ENGINE_STUDIO_SCENE_SORTER_H
#include "movie_compose.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMStudioSceneSorter
{
    long current, top, count;
    long frame_base, scroll_base, frame_stride, page;
    int initialized, error;
} MMStudioSceneSorter;

typedef enum MMStudioSceneSortCommand
{
    MM_STUDIO_SORT_INIT, MM_STUDIO_SORT_SELECT, MM_STUDIO_SORT_INSERT, MM_STUDIO_SORT_SCROLL,
    MM_STUDIO_SORT_REMOVE, MM_STUDIO_SORT_OK, MM_STUDIO_SORT_CANCEL, MM_STUDIO_SORT_IMPORT,
    MM_STUDIO_SORT_TRANSITION
} MMStudioSceneSortCommand;

typedef enum MMStudioSceneSortFrame
{
    MM_STUDIO_SORT_DISABLED, MM_STUDIO_SORT_ENABLED, MM_STUDIO_SORT_SELECTED, MM_STUDIO_SORT_DRAGGING
} MMStudioSceneSortFrame;

typedef enum MMStudioSceneSortEffect
{
    MM_STUDIO_SORT_PREPARE_GRAPHICS, MM_STUDIO_SORT_ENTER_GRAPHICS, MM_STUDIO_SORT_ADD_ORIGINAL,
    MM_STUDIO_SORT_BIND_MOVIE, MM_STUDIO_SORT_ACCELERATORS, MM_STUDIO_SORT_MAKE_SLOT,
    MM_STUDIO_SORT_DRAW_SLOT, MM_STUDIO_SORT_SHOW_SELECTION, MM_STUDIO_SORT_ARROWS,
    MM_STUDIO_SORT_FIND_TRANSITION_FRAME, MM_STUDIO_SORT_DRAW_TRANSITION, MM_STUDIO_SORT_QUEUE_CANCEL,
    MM_STUDIO_SORT_PICK_IMPORT, MM_STUDIO_SORT_OPEN_IMPORT, MM_STUDIO_SORT_ADD_IMPORT,
    MM_STUDIO_SORT_RELEASE_IMPORT, MM_STUDIO_SORT_BUSY, MM_STUDIO_SORT_APPLY,
    MM_STUDIO_SORT_SWITCH_SCENE, MM_STUDIO_SORT_CLEAR_UNDO, MM_STUDIO_SORT_SCENE_TOOL,
    MM_STUDIO_SORT_EMPTY_COMPOSITION, MM_STUDIO_SORT_RELEASE_MOVIE, MM_STUDIO_SORT_RELEASE_GRAPHICS,
    MM_STUDIO_SORT_RELEASE_GLASS, MM_STUDIO_SORT_REPORT_ERROR
} MMStudioSceneSortEffect;

enum { MM_STUDIO_SORT_TRANSITION_COUNT = 4, MM_STUDIO_SORT_SLOT_FAILED = 2 };

typedef struct MMStudioSceneSortRequest
{
    long frame, thumbnail_id, count, current;
    void *thumbnail;
    MMStudioSceneSortFrame frame_state;
    int button, preview, enabled, back, forward;
} MMStudioSceneSortRequest;

typedef struct MMStudioSceneSortServices
{
    void *context;
    int (*effect)(void *, MMStudioSceneSortEffect, MMStudioSceneSortRequest *);
} MMStudioSceneSortServices;

/* Positive results succeed, zero denotes ordinary failure or absence, and
 * negative results carry fatal host errors. MAKE_SLOT returns zero at the end
 * of the frame list, or SLOT_FAILED if it found a frame but could not bind it.
 * ENTER_GRAPHICS and RELEASE_GRAPHICS may destroy the sorter. The host clears
 * its pointer when the enter script destroys it. */
int mm_studio_scene_sorter_open(MMStudioSceneSorter *, const MMStudioSceneSortServices *);
int mm_studio_scene_sorter_command(MMStudioSceneSorter *, MMCompositeMovie *, MMStudioSceneSortCommand,
                                   long first, long second, long third, const MMStudioSceneSortServices *);
int mm_studio_scene_sorter_dispose(const MMStudioSceneSorter *, const MMStudioSceneSortServices *);

#ifdef __cplusplus
}
#endif
#endif
