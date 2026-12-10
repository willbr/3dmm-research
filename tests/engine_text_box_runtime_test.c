#include "mm/text_box_runtime.h"
#include "mm/text_box_border.h"
#include "mm/text_box_edit.h"
#include "mm/movie_content.h"
#include "mm/movie_save.h"
#include "mm/scene_content.h"
#include "mm/document_scroll.h"
#include "mm/graphics_tree.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(e) do { if (!(e)) { printf("text-box check failed at %d: %s\n", __LINE__, #e); return 1; } } while (0)
typedef struct Event
{
    MMTextBoxOperation op;
    MMI32 first, end, current;
    int selected, scene;
} Event;
typedef struct Host
{
    MMTextBoxState state, *live;
    MMTextBoxRuntime runtime;
    MMSceneOwner scene_owner;
    MMMovieSaveState save_state;
    MMTextBoxBounds bounds;
    Event events[32];
    int calls, failAt, error, views, playing, create, selected, mutate, freeOnRelease;
    int sceneA, sceneB, viewA, border;
    MMI32 frame;
} Host;
static int provide(void *context, MMTextBoxOperation op, MMTextBoxRequest *q)
{
    Host *h = (Host *)context;
    Event *e = &h->events[h->calls++];
    e->op = op; e->first = h->live->first; e->end = h->live->end; e->current = h->live->current;
    e->selected = h->runtime.selected; e->scene = h->runtime.scene == &h->sceneA;
    if (h->calls == h->failAt) return h->error;
    switch (op)
    {
    case MM_TBOX_VIEW_COUNT: q->value = h->views; break;
    case MM_TBOX_VIEW: q->object = h->views ? &h->viewA : NULL; break;
    case MM_TBOX_CREATE_VIEW:
        q->object = h->create ? &h->border : NULL;
        if (h->mutate) h->live->end = h->live->current;
        break;
    case MM_TBOX_PLAYING: q->value = h->playing; break;
    case MM_TBOX_SCENE_FRAME:
        if (q->object != &h->sceneB) return -81;
        q->value = h->frame++;
        break;
    case MM_TBOX_SCENE_LAST: q->value = 99; break;
    case MM_TBOX_IS_SELECTED: q->value = h->selected; break;
    case MM_TBOX_NEEDS_SCROLL: case MM_TBOX_TEXT_SELECTED: q->value = 1; break;
    case MM_TBOX_RELEASE_VIEW:
        if (q->object != &h->viewA) return -82;
        if (h->freeOnRelease) { free(h->live); h->live = NULL; }
        h->views = 0;
        break;
    case MM_TBOX_DEACTIVATE: if (q->object != &h->border) return -83; break;
    case MM_TBOX_EDIT_NOTICE:
        if (q->value && !h->save_state.autosaveDirty)
            return -84;
        if (h->mutate) { h->live->current = 12; h->bounds.left = -9; }
        break;
    default: break;
    }
    return 1;
}
static MMTextBoxRuntimeServices setup(Host *h)
{
    MMTextBoxRuntimeServices p = {0};
    memset(h, 0, sizeof(*h));
    h->live = &h->state; h->state.first = 1; h->state.end = 10; h->state.current = 3;
    h->runtime.scene = &h->sceneA; h->create = h->playing = h->selected = 1;
    h->bounds.left = 7; h->bounds.top = 8; h->bounds.right = 100; h->bounds.bottom = 90;
    h->frame = 5; h->error = -73;
    mm_scene_owner_set_movie(&h->scene_owner, h, &h->save_state);
    p.context = h; p.call = provide;
    p.scene_owner = &h->scene_owner;
    return p;
}
static int invoke(int kind, Host *h, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxLifetime life;
    switch (kind)
    {
    case 0: return mm_text_box_attach(h->live, &h->runtime, &h->sceneB, p);
    case 1: return mm_text_box_dirty(&h->runtime, 1, p);
    case 2: return mm_text_box_set_type(h->live, 1, p);
    case 3: return mm_text_box_set_bounds(h->live, &h->runtime, &h->bounds, p);
    case 4: h->state.end = 2147483647L; return mm_text_box_lifetime(h->live, &life, p);
    case 5: return mm_text_box_select(&h->runtime, 1, p);
    case 6: h->views = 0; return mm_text_box_goto(h->live, 7, p);
    case 7: h->state.end = 2; return mm_text_box_show(h->live, p);
    case 8: return mm_text_box_hide(h->live, p);
    case 9: return mm_text_box_attach_mouse(p);
    case 10: h->state.current = 1; return mm_text_box_needs_scroll(h->live, p);
    case 11: return mm_text_box_scroll(p);
    default: return mm_text_box_text_selected(h->live, p);
    }
}
enum { BORDER_TEST_CLIP_CREATE = -5 };
typedef struct BorderFixture
{
    MMTextBoxBounds parent, stored_undo;
    MMTextBoxState caption;
    MMTextBoxRuntime runtime;
    MMTextBoxBorderOperation calls[20];
    int clipboard_calls[5];
    MMI32 index, clicked_index, undo_index, warp_x, warp_y;
    int count, tool, selected, clicked, minimized, allocated, accepted, fail_at;
    int dirtied, fail_dirty;
    int clipboard_count, clipboard_at, hide_at, hide_result;
} BorderFixture;

static int border_call(void *context, MMTextBoxBorderOperation op, MMTextBoxBorderRequest *q)
{
    BorderFixture *test = context;
    test->calls[test->count++] = op;
    if (test->count == test->fail_at)
        return -54;
    switch (op)
    {
    case MM_BOX_BORDER_TOOL: q->value = test->tool; break;
    case MM_BOX_BORDER_PARENT: q->bounds = test->parent; break;
    case MM_BOX_BORDER_LOCAL:
        q->bounds.left = q->bounds.top = 0;
        q->bounds.right = test->parent.right - test->parent.left;
        q->bounds.bottom = test->parent.bottom - test->parent.top;
        break;
    case MM_BOX_BORDER_SELECTED: return test->selected;
    case MM_BOX_BORDER_SELECT: test->selected = 1; break;
    case MM_BOX_BORDER_INDEX: q->index = test->index; break;
    case MM_BOX_BORDER_CLICK: test->clicked_index = q->index; test->clicked = q->value; break;
    case MM_BOX_BORDER_WARP: test->warp_x = q->x; test->warp_y = q->y; break;
    case MM_BOX_BORDER_MINIMIZED: return test->minimized;
    case MM_BOX_BORDER_SET_BOUNDS:
    case MM_BOX_BORDER_POSITION_VIEW: test->parent = q->bounds; break;
    case MM_BOX_BORDER_ENABLE_MOVE: test->tool = MM_BOX_TOOL_MOVE; break;
    case MM_BOX_BORDER_NEW_UNDO: q->undo = test->allocated ? &test->stored_undo : NULL; break;
    case MM_BOX_BORDER_ADD_UNDO:
        if (q->undo != &test->stored_undo)
            return -55;
        test->stored_undo = q->bounds;
        test->undo_index = q->index;
        return test->accepted;
    default: break;
    }
    return 1;
}

static int border_clipboard_call(void *context, MMTextBoxClipboardOperation op, MMTextBoxClipboardRequest *q)
{
    BorderFixture *test = context;
    if (q->inline_text || (q->action != MM_BOX_CLIP_CUT && q->action != MM_BOX_CLIP_COPY) ||
        test->clipboard_count == 5)
        return -58;
    test->clipboard_calls[test->clipboard_count++] = op;
    if (q->object != test)
        return -58;
    return 1;
}

static int with_border_create(void *context, MMTextBoxCreateClipboardApply apply, void **document)
{
    BorderFixture *test = context;
    if (apply != mm_text_box_clipboard_create || test->clipboard_count == 5)
        return -58;
    test->clipboard_calls[test->clipboard_count++] = BORDER_TEST_CLIP_CREATE;
    *document = test;
    return 1;
}

static int hide_border_caption(void *context)
{
    BorderFixture *test = context;
    test->hide_at = test->clipboard_count;
    if (test->hide_result > 0)
        test->index = -1;
    return test->hide_result;
}

static int with_border_clipboard(void *context, MMTextBoxClipboardDispatch dispatch, int action, int inline_text)
{
    BorderFixture *test = context;
    MMTextBoxClipboardServices services;
    test->clipboard_at = test->count;
    services.context = test;
    services.call = border_clipboard_call;
    services.hide_caption = hide_border_caption;
    services.with_create = with_border_create;
    services.with_paste = NULL;
    return dispatch(action, inline_text, &services);
}

static void border_setup(BorderFixture *test, MMTextBoxBorder *border)
{
    static const MMTextBoxBounds initial = {20, 20, 120, 70};
    memset(test, 0, sizeof(*test));
    memset(border, 0, sizeof(*border));
    test->parent = initial;
    test->caption.left = initial.left;
    test->caption.top = initial.top;
    test->caption.right = initial.right;
    test->caption.bottom = initial.bottom;
    test->runtime.scene = test;
    test->index = 17;
    test->tool = MM_BOX_TOOL_MOVE;
    test->allocated = test->accepted = 1;
    test->hide_result = 1;
}

static int border_view(void)
{
    static const MMI32 x[] = {50, 98, 98, 98, 50, 2, 2, 2, 12};
    static const MMI32 y[] = {2, 2, 25, 48, 48, 48, 25, 2, 2};
    static const int cursors[] = {
        MM_BOX_TOOL_VERTICAL, MM_BOX_TOOL_RISING, MM_BOX_TOOL_HORIZONTAL, MM_BOX_TOOL_FALLING,
        MM_BOX_TOOL_VERTICAL, MM_BOX_TOOL_RISING, MM_BOX_TOOL_HORIZONTAL, MM_BOX_TOOL_FALLING, MM_BOX_TOOL_MOVE
    };
    static const MMTextBoxBorderOperation begin[] = {
        MM_BOX_BORDER_EXPECT_CAPTURE, MM_BOX_BORDER_SELECTED, MM_BOX_BORDER_SELECT, MM_BOX_BORDER_INDEX,
        MM_BOX_BORDER_CLICK, MM_BOX_BORDER_TOOL, MM_BOX_BORDER_LOCAL, MM_BOX_BORDER_PARENT,
        MM_BOX_BORDER_HIDE_CURSOR, MM_BOX_BORDER_CAPTURE
    };
    static const MMTextBoxBorderOperation finish[] = {
        MM_BOX_BORDER_TOOL, MM_BOX_BORDER_EXPECT_CAPTURE, MM_BOX_BORDER_PARENT, MM_BOX_BORDER_WARP,
        MM_BOX_BORDER_LOCAL, MM_BOX_BORDER_NEW_UNDO, MM_BOX_BORDER_INDEX, MM_BOX_BORDER_ADD_UNDO,
        MM_BOX_BORDER_RELEASE_UNDO, MM_BOX_BORDER_INDEX, MM_BOX_BORDER_CLICK, MM_BOX_BORDER_END_CAPTURE,
        MM_BOX_BORDER_SHOW_CURSOR
    };
    const MMTextBoxBounds local = {0, 0, 100, 50}, origin = {7, 9, 107, 59};
    MMTextBoxBounds outline, handles[8];
    MMTextBoxBorder border;
    BorderFixture test;
    MMTextBoxBorderServices services = {0};
    MMTextBoxBorderInput input = {{0, 0, 300, 200}, 12, 2, 32, 22, MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD};
    MMI32 pressed_index = -1;
    int i, reject;
    services.context = &test;
    services.call = border_call;
    services.with_clipboard = with_border_clipboard;

    mm_text_box_border_geometry(&origin, &outline, handles);
    CHECK(outline.left == 9 && outline.top == 11 && outline.right == 105 && outline.bottom == 57);
    CHECK(handles[0].left == 7 && handles[0].top == 9 && handles[0].right == 12 && handles[0].bottom == 14);
    CHECK(handles[1].left == 47 && handles[1].top == 9 && handles[3].top == 22);
    CHECK(handles[7].left == 102 && handles[7].top == 54 && handles[7].right == 107 && handles[7].bottom == 59);
    CHECK(mm_text_box_border_handle(&local, 95, 2) == MM_BOX_HANDLE_MOVE);
    CHECK(mm_text_box_border_handle(&local, 96, 2) == MM_BOX_HANDLE_UP_RIGHT);
    CHECK(mm_text_box_border_handle(&local, 50, 45) == MM_BOX_HANDLE_MOVE);
    CHECK(mm_text_box_border_handle(&local, 50, 46) == MM_BOX_HANDLE_DOWN);
    CHECK(mm_text_box_border_cursor(MM_BOX_TOOL_CUT_OBJECT, &local, 12, 2) == MM_BOX_TOOL_CUT_OBJECT);
    CHECK(mm_text_box_border_cursor(MM_BOX_TOOL_DELETE, &local, 12, 2) == MM_BOX_TOOL_DELETE);
    CHECK(!mm_text_box_border_hits(MM_BOX_TOOL_MOVE, 0, 1));
    CHECK(!mm_text_box_border_hits(MM_BOX_TOOL_CHOP_BACK, 1, 1));
    CHECK(!mm_text_box_border_hits(MM_BOX_TOOL_STORY, 1, 0));
    CHECK(mm_text_box_border_hits(MM_BOX_TOOL_CREDIT, 1, 1));
    CHECK(mm_text_box_border_hits(MM_BOX_TOOL_MOVE, 1, 0));
    for (i = 0; i <= MM_BOX_HANDLE_MOVE; ++i)
    {
        CHECK((int)mm_text_box_border_handle(&local, x[i], y[i]) == i);
        CHECK(mm_text_box_border_cursor(MM_BOX_TOOL_MOVE, &local, x[i], y[i]) == cursors[i]);
    }

    border_setup(&test, &border);
    CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
    CHECK(test.count == 10 && pressed_index == 17 && test.clicked == 1 && test.clicked_index == 17);
    for (i = 0; i < test.count; ++i)
        CHECK(test.calls[i] == begin[i]);
    CHECK(border.previous_x == 32 && border.previous_y == 22 && border.handle == MM_BOX_HANDLE_MOVE);
    input.pointer = MM_BOX_POINTER_HELD;
    input.parent_x = 999;
    input.parent_y = -50;
    test.count = 0;
    CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
    CHECK(test.count == 6 && test.calls[3] == MM_BOX_BORDER_WARP && test.calls[5] == MM_BOX_BORDER_SET_BOUNDS);
    CHECK(test.parent.left == 200 && test.parent.top == 0 && test.parent.right == 300 && test.parent.bottom == 50);
    CHECK(test.warp_x == 212 && test.warp_y == 2);
    input.pointer = 0;
    input.parent_x = test.warp_x;
    input.parent_y = test.warp_y;
    test.index = 21;
    test.count = 0;
    CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
    CHECK(test.count == 13 && test.clicked == 0 && test.clicked_index == 21);
    CHECK(test.undo_index == 21 && test.stored_undo.left == 20 && test.stored_undo.top == 20);
    for (i = 0; i < test.count; ++i)
        CHECK(test.calls[i] == finish[i]);
    for (i = 0; i < (int)(sizeof(finish) / sizeof(finish[0])); ++i)
    {
        test.count = 0;
        test.fail_at = i + 1;
        CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == -54);
        CHECK(test.count == i + 1 && test.calls[i] == finish[i]);
    }
    for (reject = 0; reject < 2; ++reject)
    {
        test.count = test.fail_at = 0;
        test.allocated = reject;
        test.accepted = 0;
        CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
        CHECK(test.calls[reject ? 8 : 6] == MM_BOX_BORDER_UNDO_ERROR);
        CHECK(test.calls[reject ? 9 : 7] == MM_BOX_BORDER_CLEAR_UNDO);
        CHECK(test.calls[10] == (reject ? MM_BOX_BORDER_RELEASE_UNDO : MM_BOX_BORDER_END_CAPTURE));
        CHECK(test.calls[test.count - 1] == MM_BOX_BORDER_SHOW_CURSOR);
    }

    for (i = 0; i < MM_BOX_HANDLE_MOVE; ++i)
    {
        int left = i == MM_BOX_HANDLE_UP_LEFT || i == MM_BOX_HANDLE_LEFT || i == MM_BOX_HANDLE_DOWN_LEFT;
        int right = i == MM_BOX_HANDLE_UP_RIGHT || i == MM_BOX_HANDLE_RIGHT || i == MM_BOX_HANDLE_DOWN_RIGHT;
        int top = i == MM_BOX_HANDLE_UP_LEFT || i == MM_BOX_HANDLE_UP || i == MM_BOX_HANDLE_UP_RIGHT;
        int bottom = i == MM_BOX_HANDLE_DOWN_LEFT || i == MM_BOX_HANDLE_DOWN || i == MM_BOX_HANDLE_DOWN_RIGHT;
        border_setup(&test, &border);
        border.handle = (MMTextBoxHandle)i;
        border.previous_x = border.previous_y = 40;
        input.pointer = MM_BOX_POINTER_HELD;
        input.parent_x = left ? 400 : -300;
        input.parent_y = top ? 400 : -300;
        CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
        CHECK(test.parent.left == (left ? 76 : 20) && test.parent.right == (right ? 64 : 120));
        CHECK(test.parent.top == (top ? 48 : 20) && test.parent.bottom == (bottom ? 42 : 70));
        CHECK(test.warp_x == (left ? 96 : right ? -16 : 40) && test.warp_y == (top ? 68 : bottom ? 12 : 40));
    }

    border_setup(&test, &border);
    CHECK(mm_text_box_border_attach(&border, &services) == 1 && border.floating);
    CHECK(test.count == 5 && test.calls[1] == MM_BOX_BORDER_ENABLE_MOVE && test.calls[4] == MM_BOX_BORDER_CAPTURE);
    CHECK(test.warp_x == 20 && test.warp_y == 20);
    input.parent_x = input.parent_y = 50;
    input.pointer = 0;
    test.count = 0;
    CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1 && border.floating);
    CHECK(test.count == 6 && test.parent.left == 50 && test.parent.top == 50);
    test.count = 0;
    input.pointer = MM_BOX_POINTER_HELD;
    CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1 && !border.floating);
    CHECK(test.count == 4 && test.calls[0] == MM_BOX_BORDER_END_CAPTURE &&
          test.calls[1] == MM_BOX_BORDER_SHOW_CURSOR && test.clicked == 1);

    border_setup(&test, &border);
    test.minimized = 1;
    test.count = 0;
    border.handle = MM_BOX_HANDLE_MOVE;
    CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
    CHECK(test.count == 5 && test.calls[4] == MM_BOX_BORDER_MINIMIZED && test.parent.left == 20 && test.warp_x == 50);

    for (i = MM_BOX_TOOL_COPY_OBJECT; i <= MM_BOX_TOOL_PASTE_OBJECT; ++i)
    {
        border_setup(&test, &border);
        test.tool = i;
        input.pointer = MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD;
        CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
        CHECK(test.count == 7 && test.calls[6] == MM_BOX_BORDER_CAPTURE);
        test.count = 0;
        input.pointer = 0;
        CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
        CHECK(test.clicked == 0 && test.clicked_index == 17);
        CHECK(test.count == 4);
        if (i == MM_BOX_TOOL_PASTE_OBJECT)
        {
            CHECK(test.calls[2] == MM_BOX_BORDER_CLICK && test.calls[3] == MM_BOX_BORDER_END_CAPTURE);
            CHECK(!test.clipboard_count && !test.clipboard_at);
        }
        else
        {
            int cut = i == MM_BOX_TOOL_CUT_OBJECT;
            CHECK(test.calls[2] == MM_BOX_BORDER_END_CAPTURE && test.calls[3] == MM_BOX_BORDER_CLICK);
            CHECK(test.clipboard_at == 2 && test.clipboard_count == 4 && test.hide_at == cut);
            CHECK(test.clipboard_calls[0] == BORDER_TEST_CLIP_CREATE && test.clipboard_calls[1] == MM_BOX_CLIP_PUBLISH);
            CHECK(test.clipboard_calls[2] == MM_BOX_CLIP_RELEASE && test.clipboard_calls[3] == MM_BOX_CLIP_CUE);
            CHECK(!cut || test.index == -1);
        }
    }
    for (i = 0; i < 2; ++i)
    {
        reject = i == 0 ? 0 : -59;
        border_setup(&test, &border);
        test.tool = MM_BOX_TOOL_CUT_OBJECT;
        test.hide_result = reject;
        input.pointer = MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD;
        CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
        test.count = 0;
        input.pointer = 0;
        CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == (reject < 0 ? reject : 1));
        CHECK(test.hide_at == 1 && test.clipboard_count == 2 && test.clipboard_calls[1] == MM_BOX_CLIP_RELEASE && test.index == 17);
        CHECK(test.count == (reject < 0 ? 2 : 4));
    }
    border_setup(&test, &border);
    test.tool = MM_BOX_TOOL_DELETE;
    input.pointer = MM_BOX_POINTER_DOWN;
    CHECK(mm_text_box_border_track(&border, &pressed_index, &input, &services) == 1);
    CHECK(test.count == 8 && test.calls[6] == MM_BOX_BORDER_DELETE_SOUND && test.calls[7] == MM_BOX_BORDER_REMOVE);
    return 0;
}

static int border_runtime_call(void *context, MMTextBoxOperation op, MMTextBoxRequest *q)
{
    BorderFixture *test = context;
    if (op != MM_TBOX_EDIT_NOTICE || q->value != 1 || !test->count ||
        test->calls[test->count - 1] != MM_BOX_BORDER_POSITION_VIEW)
        return -56;
    ++test->dirtied;
    return test->fail_dirty ? -57 : 1;
}

static int with_border_runtime(void *context, MMTextBoxRuntimeApply apply, void *data)
{
    BorderFixture *test = context;
    MMTextBoxRuntimeServices runtime = {0};
    runtime.context = test;
    runtime.call = border_runtime_call;
    return apply(data, &test->caption, &test->runtime, &runtime);
}

static int border_live_bounds(void)
{
    const int expected[] = {1, 1, -57, -54};
    MMTextBoxBorderInput input = {{0, 0, 300, 200}, 98, 48, 118, 68, MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD};
    MMTextBoxBorderServices services = {0};
    MMTextBoxBorder border;
    BorderFixture test;
    MMI32 pressed = -1;
    int outcome, positioned;
    services.context = &test;
    services.call = border_call;
    services.with_runtime = with_border_runtime;
    for (outcome = 0; outcome < (int)(sizeof(expected) / sizeof(expected[0])); ++outcome)
    {
        border_setup(&test, &border);
        input.pointer = MM_BOX_POINTER_DOWN | MM_BOX_POINTER_HELD;
        input.parent_x = 118;
        input.parent_y = 68;
        CHECK(mm_text_box_border_track(&border, &pressed, &input, &services) == 1);
        CHECK(border.handle == MM_BOX_HANDLE_DOWN_RIGHT);
        test.count = 0;
        test.minimized = outcome == 1;
        test.fail_dirty = outcome == 2;
        test.fail_at = outcome == 3 ? 6 : 0;
        positioned = outcome == 0 || outcome == 2;
        input.pointer = MM_BOX_POINTER_HELD;
        input.parent_x = 151;
        input.parent_y = 88;
        CHECK(mm_text_box_border_track(&border, &pressed, &input, &services) == expected[outcome]);
        CHECK(test.dirtied == positioned);
        CHECK(test.parent.right == (positioned ? 153 : 120));
        CHECK(test.parent.bottom == (positioned ? 90 : 70));
        CHECK(test.caption.right == (outcome == 0 ? 153 : 120));
        CHECK(test.caption.bottom == (outcome == 0 ? 90 : 70));
        if (outcome == 0)
        {
            test.count = 0;
            input.pointer = 0;
            CHECK(mm_text_box_border_track(&border, &pressed, &input, &services) == 1);
            CHECK(test.dirtied == 1 && test.undo_index == 17 && test.stored_undo.right == 120 &&
                  test.stored_undo.bottom == 70);
        }
    }
    return 0;
}

typedef struct ViewFixture
{
    MMTextBoxViewOperation calls[4];
    MMI32 width, width_during_reflow, characters, reflow_length;
    MMI32 natural_height, view_height, scroll_top, top_after_measure;
    MMPixelRect absolute, relative;
    int count, fail_at;
} ViewFixture;

static int view_call(void *context, MMTextBoxViewOperation op, MMTextBoxViewRequest *q)
{
    ViewFixture *test = context;
    test->calls[test->count++] = op;
    if (test->count == test->fail_at)
        return -65;
    switch (op)
    {
    case MM_BOX_VIEW_RESIZE_SCROLL: test->characters += 3; break;
    case MM_BOX_VIEW_TEXT_LENGTH: q->value = test->characters; break;
    case MM_BOX_VIEW_REFLOW:
        test->width_during_reflow = test->width;
        test->reflow_length = q->value;
        break;
    case MM_BOX_VIEW_NATURAL_HEIGHT:
        q->value = test->natural_height;
        test->scroll_top = test->top_after_measure;
        break;
    case MM_BOX_VIEW_SCROLL_TOP: q->value = test->scroll_top; break;
    case MM_BOX_VIEW_HEIGHT: q->value = test->view_height; break;
    case MM_BOX_VIEW_RESET_SCROLL: test->scroll_top = 0; break;
    case MM_BOX_VIEW_GET_POSITION:
        q->absolute = test->absolute;
        q->relative = test->relative;
        break;
    case MM_BOX_VIEW_SET_POSITION:
        test->absolute = q->absolute;
        test->relative = q->relative;
        break;
    }
    return 1;
}

static int viewport(void)
{
    static const MMTextBoxViewOperation resize_order[] = {
        MM_BOX_VIEW_RESIZE_SCROLL, MM_BOX_VIEW_TEXT_LENGTH, MM_BOX_VIEW_REFLOW
    };
    static const MMTextBoxViewOperation measure_order[] = {
        MM_BOX_VIEW_NATURAL_HEIGHT, MM_BOX_VIEW_SCROLL_TOP, MM_BOX_VIEW_HEIGHT
    };
    const MMPixelRect normal = {5, 5, 105, 85}, raised = {5, -15, 105, 85};
    const MMPixelRect clip = {1, 2, 90, 86}, empty = {5, 2, 40, 20};
    const MMPixelRect relative = {0, 0, 65536, 65536};
    MMPixelRect visible;
    ViewFixture test;
    MMTextBoxViewServices services;
    int i;

    CHECK(mm_text_box_inner_extent(90) == 80 && mm_text_box_view_width(80) == 62);
    CHECK(mm_text_box_view_width(5) == -13);
    mm_text_box_view_clip(&normal, &clip, &visible);
    CHECK(visible.left == 1 && visible.top == 2 && visible.right == 90 && visible.bottom == 80);
    mm_text_box_view_clip(&raised, &clip, &visible);
    CHECK(visible.left == 1 && visible.top == 20 && visible.right == 90 && visible.bottom == 86);
    mm_text_box_view_clip(&raised, &empty, &visible);
    CHECK(visible.left == 0 && visible.top == 0 && visible.right == 0 && visible.bottom == 0);
    CHECK(mm_text_box_view_foreground(0x01000000UL) == 0x01ffff00UL);
    CHECK(mm_text_box_view_foreground(0xfe000000UL) == 0xfe000000UL);
    CHECK(mm_text_box_view_foreground(0x0100ff00UL) == 0x0100ff00UL);
    CHECK(mm_text_box_view_foreground(0xffffffffUL) == 0xffffffffUL);

    memset(&test, 0, sizeof(test));
    services.context = &test;
    services.call = view_call;
    test.width = 90;
    test.characters = 10;
    CHECK(mm_text_box_view_resize(&test.width, 90, &services) == 1 && test.count == 0);
    CHECK(mm_text_box_view_resize(&test.width, 61, &services) == 1 && test.count == 3);
    CHECK(test.width_during_reflow == 61 && test.reflow_length == 12);
    for (i = 0; i < 3; ++i)
        CHECK(test.calls[i] == resize_order[i]);
    for (i = 1; i <= 3; ++i)
    {
        test.count = 0;
        test.width = 90;
        test.fail_at = i;
        CHECK(mm_text_box_view_resize(&test.width, 61, &services) == -65);
        CHECK(test.width == 61 && test.count == i && test.calls[i - 1] == resize_order[i - 1]);
    }
    test.count = test.fail_at = 0;
    test.natural_height = 61;
    test.view_height = 37;
    test.top_after_measure = 24;
    CHECK(mm_text_box_view_needs_scroll(&services) == 0 && test.count == 3);
    for (i = 0; i < 3; ++i)
        CHECK(test.calls[i] == measure_order[i]);
    test.count = 0;
    test.top_after_measure = 23;
    CHECK(mm_text_box_view_needs_scroll(&services) == 1 && test.count == 3);

    test.count = 0;
    test.absolute = raised;
    test.relative = relative;
    CHECK(mm_text_box_view_scroll(MM_DOC_SCROLL_LINE_DOWN, &services) == 1 && test.count == 2);
    CHECK(test.calls[0] == MM_BOX_VIEW_GET_POSITION && test.calls[1] == MM_BOX_VIEW_SET_POSITION);
    CHECK(test.absolute.left == 5 && test.absolute.top == -16 && test.absolute.right == 105 && test.absolute.bottom == 85);
    CHECK(test.relative.left == 0 && test.relative.top == 0 && test.relative.right == 65536 && test.relative.bottom == 65536);
    test.count = 0;
    CHECK(mm_text_box_view_scroll(MM_DOC_SCROLL_NONE, &services) == 1 && test.count == 1);
    CHECK(test.calls[0] == MM_BOX_VIEW_RESET_SCROLL && test.scroll_top == 0 && test.absolute.top == -16);
    test.count = 0;
    test.fail_at = 1;
    CHECK(mm_text_box_view_restore_bounds(&services) == -65 && test.count == 1 && test.absolute.top == -16);
    test.count = test.fail_at = 0;
    test.relative.left = 256;
    CHECK(mm_text_box_view_restore_bounds(&services) == 1 && test.count == 2);
    CHECK(test.calls[0] == MM_BOX_VIEW_GET_POSITION && test.calls[1] == MM_BOX_VIEW_SET_POSITION);
    CHECK(test.absolute.left == 5 && test.absolute.top == 5 && test.absolute.right == -5 && test.absolute.bottom == -5);
    CHECK(test.relative.left == 256 && test.relative.top == 0 && test.relative.right == 65536 &&
          test.relative.bottom == 65536);
    return 0;
}

typedef struct LifecycleFixture
{
    MMTextBoxViewLifecycleOperation calls[10];
    int count, fail_at, failure;
    int allow_border, allow_child, allow_init;
    int border, child, registered, linked;
    int width, stored_width, active, document_selected, raised, scene_selected;
} LifecycleFixture;

static int lifecycle_call(void *context, MMTextBoxViewLifecycleOperation op, MMTextBoxViewLifecycleRequest *q)
{
    LifecycleFixture *test = context;
    MMTextBoxViewLifecycleServices services;
    test->calls[test->count++] = op;
    if (test->count == test->fail_at)
        return test->failure;
    switch (op)
    {
    case MM_BOX_VIEW_NEW_BORDER:
        if (test->allow_border)
        {
            test->border = 1;
            q->object = &test->border;
        }
        break;
    case MM_BOX_VIEW_NEW_CHILD:
        if (q->object != &test->border || !test->border ||
            q->absolute.left != 5 || q->absolute.top != 5 || q->absolute.right != -5 || q->absolute.bottom != -5 ||
            q->relative.left != 0 || q->relative.top != 0 ||
            q->relative.right != MM_GRAPHICS_RELATIVE_ONE || q->relative.bottom != MM_GRAPHICS_RELATIVE_ONE)
            return -74;
        services.context = test;
        services.call = lifecycle_call;
        return mm_text_box_view_create_text(&q->child, &services);
    case MM_BOX_VIEW_LINK_BORDER:
        if (q->object != &test->border || q->child != &test->child || !test->child || !test->registered)
            return -75;
        test->linked = 1;
        break;
    case MM_BOX_VIEW_NEW_TEXT:
        if (test->allow_child)
        {
            test->child = 1;
            q->object = &test->child;
        }
        break;
    case MM_BOX_VIEW_INIT_TEXT:
        if (q->object != &test->child || !test->child)
            return -76;
        test->registered = 1;
        test->width = 86;
        return test->allow_init;
    case MM_BOX_VIEW_STORE_WIDTH:
        if (q->object != &test->child || !test->registered)
            return -77;
        test->stored_width = test->width;
        break;
    case MM_BOX_VIEW_RELEASE:
        if (q->object == &test->child && test->child)
            test->child = test->registered = 0;
        else if (q->object == &test->border && test->border && !test->child)
            test->border = 0;
        else
            return -78;
        break;
    case MM_BOX_VIEW_FIND_CHILD:
        if (!test->linked)
            return -79;
        q->object = &test->child;
        break;
    case MM_BOX_VIEW_ACTIVATE_CHILD:
        if (q->object != &test->child)
            return -80;
        services.context = test;
        services.call = lifecycle_call;
        return mm_text_box_view_activate_text(q->active, &services);
    case MM_BOX_VIEW_ACTIVATE_TEXT:
        test->active = q->active;
        break;
    case MM_BOX_VIEW_SELECT_DOCUMENT:
        if (test->active != q->active)
            return -81;
        test->document_selected = q->active;
        break;
    case MM_BOX_VIEW_RAISE_BORDER:
        if (!test->active || !test->document_selected)
            return -82;
        test->raised = 1;
        break;
    case MM_BOX_VIEW_SELECT_SCENE:
        if (!test->raised)
            return -83;
        test->scene_selected = 1;
        break;
    }
    return 1;
}

static void lifecycle_setup(LifecycleFixture *test)
{
    memset(test, 0, sizeof(*test));
    test->allow_border = test->allow_child = test->allow_init = 1;
    test->failure = -73;
}

static int view_lifecycle(void)
{
    static const MMTextBoxViewLifecycleOperation create[] = {
        MM_BOX_VIEW_NEW_BORDER, MM_BOX_VIEW_NEW_CHILD, MM_BOX_VIEW_NEW_TEXT,
        MM_BOX_VIEW_INIT_TEXT, MM_BOX_VIEW_STORE_WIDTH, MM_BOX_VIEW_LINK_BORDER
    };
    static const MMTextBoxViewLifecycleOperation activate[] = {
        MM_BOX_VIEW_FIND_CHILD, MM_BOX_VIEW_ACTIVATE_CHILD, MM_BOX_VIEW_ACTIVATE_TEXT,
        MM_BOX_VIEW_SELECT_DOCUMENT, MM_BOX_VIEW_RAISE_BORDER, MM_BOX_VIEW_SELECT_SCENE
    };
    LifecycleFixture test;
    MMTextBoxViewLifecycleServices services;
    void *view;
    int i;
    services.context = &test;
    services.call = lifecycle_call;

    lifecycle_setup(&test);
    CHECK(mm_text_box_view_create_border(&view, &services) == 1 && view == &test.border);
    CHECK(test.count == 6 && test.linked && test.stored_width == 86);
    for (i = 0; i < test.count; ++i)
        CHECK(test.calls[i] == create[i]);
    test.count = 0;
    CHECK(mm_text_box_view_activate_border(5, &services) == 1);
    CHECK(test.count == 6 && test.active == 1 && test.document_selected && test.scene_selected);
    for (i = 0; i < test.count; ++i)
        CHECK(test.calls[i] == activate[i]);
    test.count = test.raised = test.scene_selected = 0;
    CHECK(mm_text_box_view_activate_border(0, &services) == 1);
    CHECK(test.count == 4 && !test.active && !test.document_selected && !test.raised && !test.scene_selected);
    for (i = 0; i < test.count; ++i)
        CHECK(test.calls[i] == activate[i]);

    lifecycle_setup(&test);
    test.allow_border = 0;
    view = &test;
    CHECK(!mm_text_box_view_create_border(&view, &services) && view == NULL);
    CHECK(test.count == 1 && !test.border && !test.child);
    test.count = 0;
    test.allow_border = 1;
    test.allow_child = 0;
    CHECK(!mm_text_box_view_create_border(&view, &services) && view == NULL);
    CHECK(test.count == 4 && test.calls[3] == MM_BOX_VIEW_RELEASE && !test.border && !test.child);
    test.count = 0;
    test.allow_child = 1;
    test.allow_init = 0;
    CHECK(!mm_text_box_view_create_border(&view, &services) && view == NULL);
    CHECK(test.count == 6 && test.calls[4] == MM_BOX_VIEW_RELEASE && test.calls[5] == MM_BOX_VIEW_RELEASE);
    CHECK(!test.border && !test.child && !test.registered && !test.linked && !test.stored_width);

    for (i = 1; i <= 6; ++i)
    {
        lifecycle_setup(&test);
        test.fail_at = i;
        view = &test;
        CHECK(mm_text_box_view_create_border(&view, &services) == -73 && view == NULL);
        CHECK(test.count == i && test.calls[i - 1] == create[i - 1]);
        CHECK(test.border == (i > 1) && test.child == (i > 3) && test.registered == (i > 4));
    }
    for (i = 1; i <= 6; ++i)
    {
        lifecycle_setup(&test);
        test.linked = 1;
        test.fail_at = i;
        CHECK(mm_text_box_view_activate_border(1, &services) == -73);
        CHECK(test.count == i && test.calls[i - 1] == activate[i - 1]);
        CHECK(test.active == (i > 3) && test.document_selected == (i > 4) && test.raised == (i > 5));
        CHECK(!test.scene_selected);
    }
    return 0;
}

int main(void)
{
    const MMI32 values[] = {(-2147483647L - 1), -3, 0, 1, 3, 2147483647L};
    Host h, reference;
    MMTextBoxRuntimeServices p = {0};
    MMTextBoxLifetime life;
    unsigned a, b, c;
    int views, playing, create, visible, expected, n, kind, failure, error, result;
    MMTextBoxOperation ops[6];
    for (a = 0; a < 6; ++a) for (b = 0; b < 6; ++b) for (c = 0; c < 6; ++c)
        for (views = 0; views != 2; ++views) for (playing = 0; playing != 2; ++playing)
            for (create = 0; create != 2; ++create)
            {
                p = setup(&h); h.state.first = values[a]; h.state.end = values[b];
                h.views = views; h.playing = playing; h.create = create;
                visible = values[c] >= values[a] && values[c] < values[b];
                CHECK(mm_text_box_visible_range(values[a], values[b], values[c]) == visible);
                CHECK(mm_text_box_scroll_frame(0, values[a], values[c]) == (values[a] == values[c]));
                CHECK(!mm_text_box_scroll_frame(1, values[a], values[c]));
                n = 0; ops[n++] = MM_TBOX_VIEW_COUNT;
                if (views) ops[n++] = MM_TBOX_VIEW;
                else if (visible)
                {
                    ops[n++] = MM_TBOX_CREATE_VIEW;
                    if (create) { ops[n++] = MM_TBOX_PLAYING; if (playing) ops[n++] = MM_TBOX_DEACTIVATE; }
                }
                if (views && !visible) ops[n++] = MM_TBOX_RELEASE_VIEW;
                expected = views || !visible || create;
                CHECK(mm_text_box_goto(&h.state, values[c], &p) == expected);
                CHECK(h.calls == n && h.state.current == values[c]);
                for (failure = 0; failure < n; ++failure)
                {
                    CHECK(h.events[failure].op == ops[failure]);
                    CHECK(h.events[failure].current == (failure < (views ? 2 : 1) ? 3 : values[c]));
                }
            }
    /* Every operation's error path must stop at the exact successful prefix,
     * before later effects, while preserving the original error code. */
    for (kind = 0; kind < 13; ++kind)
    {
        p = setup(&reference); reference.views = 1;
        CHECK(invoke(kind, &reference, &p) >= 0);
        for (error = -1; error >= -2; --error) for (failure = 1; failure <= reference.calls; ++failure)
        {
            p = setup(&h); h.views = 1; h.failAt = failure; h.error = error;
            result = invoke(kind, &h, &p);
            CHECK(result == error && h.calls == failure);
            CHECK(!memcmp(h.events, reference.events, failure * sizeof(Event)));
        }
    }
    p = setup(&h); CHECK(mm_text_box_attach(&h.state, &h.runtime, &h.sceneB, &p) == 1);
    CHECK(h.state.current == 5 && h.state.first == 6 && h.state.end == 2147483647L && h.runtime.scene == &h.sceneB);
    CHECK(h.events[1].current == 5 && h.events[1].first == 1 && h.events[1].scene);
    p = setup(&h); h.failAt = 2;
    CHECK(mm_text_box_attach(&h.state, &h.runtime, &h.sceneB, &p) == -73);
    CHECK(h.state.current == 5 && h.state.first == 1 && h.state.end == 10 && h.runtime.scene == &h.sceneA);
    p = setup(&h); h.state.end = 2147483647L; h.failAt = 1;
    life.first = -99; life.last = -98;
    CHECK(mm_text_box_lifetime(&h.state, &life, &p) == -73);
    CHECK(life.published == 1 && life.first == 1 && life.last == -98);
    p = setup(&h); h.state.first = h.state.end = 3;
    CHECK(mm_text_box_lifetime(&h.state, &life, &p) == 1 && life.first == 3 && life.last == 2);
    h.state.end = 2; CHECK(!mm_text_box_lifetime(&h.state, &life, &p) && !life.published);
    p = setup(&h); h.state.end = h.state.current;
    CHECK(mm_text_box_show(&h.state, &p) == 1 && h.state.end == 3 && !mm_text_box_visible(&h.state));
    CHECK(h.save_state.autosaveDirty && !h.save_state.documentDirty);
    CHECK(h.calls == 2 && h.events[0].op == MM_TBOX_EDIT_NOTICE && h.events[1].op == MM_TBOX_VIEW_COUNT);
    CHECK(mm_text_box_dirty(&h.runtime, 0, &p) == 1 && h.save_state.autosaveDirty);
    mm_movie_save_mark_edit(&h.save_state, 0);
    h.runtime.scene = NULL;
    CHECK(mm_text_box_dirty(&h.runtime, 1, &p) == 1 && !mm_movie_save_dirty(&h.save_state) && h.calls == 3);
    p = setup(&h); h.mutate = 1; h.state.end = 8;
    CHECK(mm_text_box_show(&h.state, &p) == 1 && h.state.end == 12);
    /* DIRTY changed current to 12, so show first extended to 13; create then
     * changed end to 12. A new border is not released using the old null view. */
    CHECK(h.events[2].op == MM_TBOX_CREATE_VIEW && h.events[2].end == 13 && h.calls == 5);
    p = setup(&h); h.state.current = -2;
    CHECK(mm_text_box_show(&h.state, &p) == 1 && h.state.first == -2 && h.state.end == 10);
    p = setup(&h); h.state.current = 2147483647L;
    CHECK(mm_text_box_show(&h.state, &p) == 1 && h.state.end == (-2147483647L - 1));
    CHECK(h.calls == 3 && h.events[1].op == MM_TBOX_DIAGNOSTIC);
    p = setup(&h); h.mutate = 1;
    CHECK(mm_text_box_set_bounds(&h.state, &h.runtime, &h.bounds, &p) == 1 && h.state.left == -9);
    h.calls = 0; CHECK(mm_text_box_set_bounds(&h.state, &h.runtime, &h.bounds, &p) == 1 && !h.calls);
    h.runtime.scene = NULL; h.bounds.left = 77;
    CHECK(mm_text_box_set_bounds(&h.state, &h.runtime, &h.bounds, &p) == 1 && !h.calls && h.state.left == 77);
    p = setup(&h); h.views = 2;
    CHECK(mm_text_box_select(&h.runtime, 1, &p) == 1 && h.runtime.selected);
    CHECK(h.calls == 5 && h.events[1].op == MM_TBOX_DIAGNOSTIC && h.events[0].selected);
    h.calls = 0; CHECK(mm_text_box_select(&h.runtime, 1, &p) == 1 && !h.calls);
    p = setup(&h); h.views = 1; h.freeOnRelease = 1;
    h.live = (MMTextBoxState *)malloc(sizeof(*h.live)); CHECK(h.live != NULL); *h.live = h.state;
    CHECK(mm_text_box_goto(h.live, 10, &p) == 1 && h.live == NULL);
    CHECK(!border_view());
    CHECK(!border_live_bounds());
    CHECK(!viewport());
    CHECK(!view_lifecycle());
    puts("C89 text-box state, view lifecycle, selection, border drags, viewport and errors passed");
    return 0;
}
