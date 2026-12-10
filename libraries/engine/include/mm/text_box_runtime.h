/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_TEXT_BOX_RUNTIME_H
#define MM_ENGINE_TEXT_BOX_RUNTIME_H
#include "pixel_raster.h"
#include "text_store.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MMTextBoxRuntime
{
    void *scene; /* borrowed; attachment publishes this after the frame fields */
    int selected;
} MMTextBoxRuntime;
typedef struct MMTextBoxBounds { MMI32 left, top, right, bottom; } MMTextBoxBounds;
enum { MM_BOX_BORDER_WIDTH = 5, MM_BOX_TEXT_INDENT = 9, MM_BOX_SCROLL_PIXELS = 1 };
enum { MM_BOX_DEFAULT_LEFT = 177, MM_BOX_DEFAULT_TOP = 78, MM_BOX_DEFAULT_WIDTH = 140, MM_BOX_DEFAULT_HEIGHT = 100 };
enum { MM_BOX_RGB_BLACK = 0x01000000, MM_BOX_RGB_YELLOW = 0x01ffff00 };
typedef struct MMTextBoxLifetime
{
    MMI32 first, last;
    unsigned published; /* bit 1: first, bit 2: last, including partial failure */
} MMTextBoxLifetime;
typedef enum MMTextBoxOperation
{
    MM_TBOX_VIEW_COUNT, MM_TBOX_VIEW, MM_TBOX_CREATE_VIEW, MM_TBOX_PLAYING,
    MM_TBOX_DEACTIVATE, MM_TBOX_RELEASE_VIEW, MM_TBOX_EDIT_NOTICE, MM_TBOX_SCENE_FRAME,
    MM_TBOX_SCENE_LAST, MM_TBOX_IS_SELECTED, MM_TBOX_DESELECT, MM_TBOX_INVALIDATE,
    MM_TBOX_ACTIVATE, MM_TBOX_ATTACH_MOUSE, MM_TBOX_NEEDS_SCROLL, MM_TBOX_SCROLL,
    MM_TBOX_TEXT_SELECTED, MM_TBOX_DIAGNOSTIC, MM_TBOX_RESET_SCROLL, MM_TBOX_RESTORE_VIEW_BOUNDS
} MMTextBoxOperation;
enum
{
    MM_TBOX_MULTIPLE_VIEWS, MM_TBOX_FRAME_OVERFLOW, MM_TBOX_GOTO_FAILED, MM_TBOX_CHOP_INVISIBLE,
    MM_TBOX_MISSING_PLAYBACK_VIEW
};
typedef struct MMTextBoxRequest { void *object; MMI32 value; } MMTextBoxRequest;
struct MMSceneOwner;
typedef struct MMTextBoxRuntimeServices
{
    void *context;
    /* Return 1 for a completed operation or a negative exception/error code.
     * Ordinary false query results use value; constructor failure uses null. No callback may unwind across C. Queries put their
     * result in value (count/playing/frame/last/selection/scroll/text-selection).
     * VIEW returns a borrowed view in object; CREATE_VIEW returns a tree-owned
     * border in object, or null on ordinary failure. View operations receive
     * object. EDIT_NOTICE/ACTIVATE receive value; SCENE_FRAME receives the new scene
     * in object, while other scene operations use the live runtime scene.
     * DIAGNOSTIC receives a diagnostic enum in value. Other fields are unchanged.
     * Callbacks may mutate state; policy reads live values at the native stages. */
    int (*call)(void *, MMTextBoxOperation, MMTextBoxRequest *);
    const struct MMSceneOwner *scene_owner; /* Borrowed for edit publication. */
} MMTextBoxRuntimeServices;
typedef int (*MMTextBoxRuntimeApply)(void *, MMTextBoxState *, MMTextBoxRuntime *, const MMTextBoxRuntimeServices *);
typedef int (*MMTextBoxRuntimeScope)(void *caption, MMTextBoxRuntimeApply, void *);
int mm_text_box_visible_range(MMI32 first, MMI32 end, MMI32 frame);
typedef enum MMTextBoxFrameAction
{
    MM_TEXT_BOX_FRAME_UNCHANGED, MM_TEXT_BOX_FRAME_SHOW, MM_TEXT_BOX_FRAME_HIDE
} MMTextBoxFrameAction;
MMTextBoxFrameAction mm_text_box_frame_action(MMI32 first, MMI32 end, MMI32 frame, int showing);
int mm_text_box_visible(const MMTextBoxState *);
int mm_text_box_scroll_frame(int story, MMI32 first, MMI32 frame);
int mm_text_box_attach(MMTextBoxState *, MMTextBoxRuntime *, void *scene, const MMTextBoxRuntimeServices *);
int mm_text_box_dirty(MMTextBoxRuntime *, int dirty, const MMTextBoxRuntimeServices *);
int mm_text_box_set_type(MMTextBoxState *, int story, const MMTextBoxRuntimeServices *);
int mm_text_box_set_bounds(MMTextBoxState *, MMTextBoxRuntime *, const MMTextBoxBounds *, const MMTextBoxRuntimeServices *);
/* MMTextBoxRuntimeApply adapter with borrowed bounds. */
int mm_text_box_apply_bounds(void *, MMTextBoxState *, MMTextBoxRuntime *, const MMTextBoxRuntimeServices *);
int mm_text_box_lifetime(const MMTextBoxState *, MMTextBoxLifetime *, const MMTextBoxRuntimeServices *);
int mm_text_box_select(MMTextBoxRuntime *, int selected, const MMTextBoxRuntimeServices *);
int mm_text_box_goto(MMTextBoxState *, MMI32 frame, const MMTextBoxRuntimeServices *);
/* MMTextBoxRuntimeApply adapter with a borrowed MMI32 frame. */
int mm_text_box_apply_goto(void *, MMTextBoxState *, MMTextBoxRuntime *, const MMTextBoxRuntimeServices *);
int mm_text_box_show(MMTextBoxState *, const MMTextBoxRuntimeServices *);
int mm_text_box_hide(MMTextBoxState *, const MMTextBoxRuntimeServices *);
int mm_text_box_attach_mouse(const MMTextBoxRuntimeServices *);
/* MMTextBoxRuntimeApply adapter for shared caption placement. */
int mm_text_box_apply_attach_mouse(void *, MMTextBoxState *, MMTextBoxRuntime *, const MMTextBoxRuntimeServices *);
int mm_text_box_needs_scroll(const MMTextBoxState *, const MMTextBoxRuntimeServices *);
int mm_text_box_scroll(const MMTextBoxRuntimeServices *);
int mm_text_box_text_selected(const MMTextBoxState *, const MMTextBoxRuntimeServices *);

typedef enum MMTextBoxViewLifecycleOperation
{
    MM_BOX_VIEW_NEW_BORDER, MM_BOX_VIEW_NEW_CHILD, MM_BOX_VIEW_LINK_BORDER,
    MM_BOX_VIEW_NEW_TEXT, MM_BOX_VIEW_INIT_TEXT, MM_BOX_VIEW_STORE_WIDTH, MM_BOX_VIEW_RELEASE,
    MM_BOX_VIEW_FIND_CHILD, MM_BOX_VIEW_ACTIVATE_CHILD, MM_BOX_VIEW_RAISE_BORDER, MM_BOX_VIEW_SELECT_SCENE,
    MM_BOX_VIEW_ACTIVATE_TEXT, MM_BOX_VIEW_SELECT_DOCUMENT
} MMTextBoxViewLifecycleOperation;
typedef struct MMTextBoxViewLifecycleRequest
{
    void *object, *child;
    MMPixelRect absolute, relative;
    int active;
} MMTextBoxViewLifecycleRequest;
typedef struct MMTextBoxViewLifecycleServices
{
    void *context;
    /* NEW_BORDER and NEW_TEXT return an owned object or null. NEW_CHILD
     * receives the border and child geometry and returns the child or null.
     * LINK_BORDER receives both objects and installs the child's backlink.
     * INIT_TEXT returns 1/0. FIND_CHILD returns a borrowed object for
     * ACTIVATE_CHILD. Negative results preserve the completed native prefix. */
    int (*call)(void *, MMTextBoxViewLifecycleOperation, MMTextBoxViewLifecycleRequest *);
} MMTextBoxViewLifecycleServices;

int mm_text_box_view_create_border(void **, const MMTextBoxViewLifecycleServices *);
int mm_text_box_view_create_text(void **, const MMTextBoxViewLifecycleServices *);
int mm_text_box_view_activate_border(int active, const MMTextBoxViewLifecycleServices *);
int mm_text_box_view_activate_text(int active, const MMTextBoxViewLifecycleServices *);

typedef enum MMTextBoxViewOperation
{
    MM_BOX_VIEW_RESIZE_SCROLL, MM_BOX_VIEW_TEXT_LENGTH, MM_BOX_VIEW_REFLOW,
    MM_BOX_VIEW_NATURAL_HEIGHT, MM_BOX_VIEW_SCROLL_TOP, MM_BOX_VIEW_HEIGHT,
    MM_BOX_VIEW_RESET_SCROLL, MM_BOX_VIEW_GET_POSITION, MM_BOX_VIEW_SET_POSITION
} MMTextBoxViewOperation;
typedef struct MMTextBoxViewRequest
{
    MMI32 value;
    MMPixelRect absolute, relative;
} MMTextBoxViewRequest;
typedef struct MMTextBoxViewServices
{
    void *context;
    /* Length, height and top queries return value. REFLOW receives the
     * range length without the terminal paragraph mark. Position operations
     * exchange both rectangles. Negative results stop the current sequence. */
    int (*call)(void *, MMTextBoxViewOperation, MMTextBoxViewRequest *);
} MMTextBoxViewServices;

MMI32 mm_text_box_inner_extent(MMI32 outer);
MMI32 mm_text_box_view_width(MMI32 inner);
void mm_text_box_view_clip(const MMPixelRect *view_in_border, const MMPixelRect *clip, MMPixelRect *visible);
MMU32 mm_text_box_view_foreground(MMU32 colour);
int mm_text_box_view_resize(MMI32 *previous_width, MMI32 width, const MMTextBoxViewServices *);
int mm_text_box_view_needs_scroll(const MMTextBoxViewServices *);
int mm_text_box_view_scroll(MMI32 action, const MMTextBoxViewServices *);
/* Restore the editor's absolute border inset and retain the relative position. */
int mm_text_box_view_restore_bounds(const MMTextBoxViewServices *);
#ifdef __cplusplus
}
#endif
#endif
