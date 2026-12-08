#ifndef MM_ENGINE_TEXT_BOX_BORDER_H
#define MM_ENGINE_TEXT_BOX_BORDER_H

#include "text_box_edit.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_BOX_BORDER_MIN_WIDTH = 44, MM_BOX_BORDER_MIN_HEIGHT = 22 };
typedef enum MMTextBoxHandle
{
    MM_BOX_HANDLE_UP, MM_BOX_HANDLE_UP_RIGHT, MM_BOX_HANDLE_RIGHT, MM_BOX_HANDLE_DOWN_RIGHT,
    MM_BOX_HANDLE_DOWN, MM_BOX_HANDLE_DOWN_LEFT, MM_BOX_HANDLE_LEFT, MM_BOX_HANDLE_UP_LEFT,
    MM_BOX_HANDLE_MOVE
} MMTextBoxHandle;

typedef struct MMTextBoxBorder
{
    MMTextBoxBounds original;
    MMI32 previous_x, previous_y;
    MMTextBoxHandle handle;
    int floating;
} MMTextBoxBorder;

typedef struct MMTextBoxBorderInput
{
    MMTextBoxBounds workspace;
    MMI32 x, y, parent_x, parent_y;
    int pointer; /* MM_BOX_POINTER_DOWN and MM_BOX_POINTER_HELD */
} MMTextBoxBorderInput;

typedef enum MMTextBoxBorderOperation
{
    MM_BOX_BORDER_TOOL, MM_BOX_BORDER_PARENT, MM_BOX_BORDER_LOCAL, MM_BOX_BORDER_EXPECT_CAPTURE,
    MM_BOX_BORDER_SELECTED, MM_BOX_BORDER_SELECT, MM_BOX_BORDER_INDEX, MM_BOX_BORDER_CLICK,
    MM_BOX_BORDER_DELETE_SOUND, MM_BOX_BORDER_REMOVE, MM_BOX_BORDER_WARP,
    MM_BOX_BORDER_CAPTURE, MM_BOX_BORDER_END_CAPTURE, MM_BOX_BORDER_HIDE_CURSOR, MM_BOX_BORDER_SHOW_CURSOR,
    MM_BOX_BORDER_MINIMIZED, MM_BOX_BORDER_SET_BOUNDS, MM_BOX_BORDER_ENABLE_MOVE,
    MM_BOX_BORDER_NEW_UNDO, MM_BOX_BORDER_ADD_UNDO, MM_BOX_BORDER_UNDO_ERROR,
    MM_BOX_BORDER_CLEAR_UNDO, MM_BOX_BORDER_RELEASE_UNDO, MM_BOX_BORDER_POSITION_VIEW
} MMTextBoxBorderOperation;

typedef struct MMTextBoxBorderRequest
{
    MMTextBoxBounds bounds;
    MMI32 x, y, index;
    int value;
    void *undo;
} MMTextBoxBorderRequest;

struct MMSceneContentServices;
typedef int (*MMTextBoxBorderSceneApply)(void *caption, const struct MMSceneContentServices *, void *);

typedef struct MMTextBoxBorderServices
{
    void *context;
    /* TOOL returns the live tool in value, PARENT and LOCAL return current
     * bounds, INDEX returns the scene slot, and NEW_UNDO sets the owned
     * record or null. SELECTED, MINIMIZED and ADD_UNDO return 1/0. CLICK
     * uses index and the button state in value. EXPECT_CAPTURE uses value
     * to choose between checking for this view and checking for no capture.
     * WARP uses parent x/y. POSITION_VIEW uses parent bounds to position the
     * view before the runtime updates the caption. SET_BOUNDS updates both
     * when the runtime scope is absent. ADD_UNDO uses index, original bounds
     * and undo. Negative results stop the sequence. */
    int (*call)(void *, MMTextBoxBorderOperation, MMTextBoxBorderRequest *);
    int (*with_runtime)(void *, MMTextBoxRuntimeApply, void *);
    /* Lend the current caption and scene for selection, index lookup or removal. */
    int (*with_scene)(void *, MMTextBoxBorderSceneApply, void *);
    MMTextBoxClipboardScope with_clipboard;
} MMTextBoxBorderServices;

void mm_text_box_border_geometry(const MMTextBoxBounds *, MMTextBoxBounds *outline, MMTextBoxBounds handles[8]);
MMTextBoxHandle mm_text_box_border_handle(const MMTextBoxBounds *, MMI32 x, MMI32 y);
int mm_text_box_border_cursor(int tool, const MMTextBoxBounds *, MMI32 x, MMI32 y);
int mm_text_box_border_hits(int tool, int text_mode, int selected);
int mm_text_box_border_attach(MMTextBoxBorder *, const MMTextBoxBorderServices *);
/* pressed_index belongs to the command dispatcher shared by the border views. */
int mm_text_box_border_track(MMTextBoxBorder *, MMI32 *pressed_index, const MMTextBoxBorderInput *,
                             const MMTextBoxBorderServices *);

#ifdef __cplusplus
}
#endif
#endif
