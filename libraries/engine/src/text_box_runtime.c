/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/text_box_runtime.h"
#include "mm/document_scroll.h"
#include "mm/graphics_tree.h"
#include "mm/scene_owner.h"
#include "mm/wide.h"
#define TRY(e) do { int status_ = (e); if (status_ < 0) return status_; } while (0)
static int call(const MMTextBoxRuntimeServices *s, MMTextBoxOperation op, MMTextBoxRequest *q)
{
    return s->call(s->context, op, q);
}
int mm_text_box_visible_range(MMI32 first, MMI32 end, MMI32 frame)
{
    return frame >= first && frame < end;
}
MMTextBoxFrameAction mm_text_box_frame_action(MMI32 first, MMI32 end, MMI32 frame, int showing)
{
    const int visible = mm_text_box_visible_range(first, end, frame);
    if (visible == (showing != 0))
        return MM_TEXT_BOX_FRAME_UNCHANGED;
    return visible ? MM_TEXT_BOX_FRAME_SHOW : MM_TEXT_BOX_FRAME_HIDE;
}
int mm_text_box_visible(const MMTextBoxState *s)
{
    return mm_text_box_visible_range(s->first, s->end, s->current);
}
int mm_text_box_scroll_frame(int story, MMI32 first, MMI32 frame)
{
    return frame == first && !story;
}
int mm_text_box_attach(MMTextBoxState *s, MMTextBoxRuntime *r, void *scene, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    q.object = scene;
    TRY(call(p, MM_TBOX_SCENE_FRAME, &q)); s->current = q.value;
    q.object = scene;
    TRY(call(p, MM_TBOX_SCENE_FRAME, &q)); s->first = q.value;
    s->end = 2147483647L; r->scene = scene;
    return 1;
}
static int note_edit(int dirty, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    q.value = dirty != 0;
    if (q.value)
        mm_scene_owner_mark_edit(p->scene_owner);
    TRY(call(p, MM_TBOX_EDIT_NOTICE, &q));
    return 1;
}
int mm_text_box_dirty(MMTextBoxRuntime *r, int dirty, const MMTextBoxRuntimeServices *p)
{
    return r->scene ? note_edit(dirty, p) : 1;
}
int mm_text_box_set_type(MMTextBoxState *s, int story, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    s->story = story != 0;
    TRY(call(p, MM_TBOX_VIEW, &q));
    if (q.object) TRY(call(p, MM_TBOX_INVALIDATE, &q));
    return 1;
}
int mm_text_box_attach_mouse(const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    TRY(call(p, MM_TBOX_VIEW, &q));
    if (q.object) TRY(call(p, MM_TBOX_ATTACH_MOUSE, &q));
    return 1;
}
int mm_text_box_apply_attach_mouse(void *context, MMTextBoxState *state, MMTextBoxRuntime *runtime,
                                   const MMTextBoxRuntimeServices *p)
{
    (void)context;
    (void)state;
    (void)runtime;
    return mm_text_box_attach_mouse(p);
}
int mm_text_box_set_bounds(MMTextBoxState *s, MMTextBoxRuntime *r, const MMTextBoxBounds *bounds,
                           const MMTextBoxRuntimeServices *p)
{
    if (s->left != bounds->left || s->top != bounds->top || s->right != bounds->right || s->bottom != bounds->bottom)
    {
        TRY(mm_text_box_dirty(r, 1, p));
        s->left = bounds->left; s->top = bounds->top; s->right = bounds->right; s->bottom = bounds->bottom;
    }
    return 1;
}
int mm_text_box_apply_bounds(void *context, MMTextBoxState *state, MMTextBoxRuntime *runtime,
                             const MMTextBoxRuntimeServices *services)
{
    return mm_text_box_set_bounds(state, runtime, (const MMTextBoxBounds *)context, services);
}
int mm_text_box_lifetime(const MMTextBoxState *s, MMTextBoxLifetime *out, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    out->published = 0;
    if (s->end < s->first) return 0;
    out->first = s->first; out->published = 1;
    if (s->end == 2147483647L)
    {
        TRY(call(p, MM_TBOX_SCENE_LAST, &q)); out->last = q.value;
    }
    else out->last = mm_signed_word((MMU32)s->end - 1U);
    out->published = 3;
    return 1;
}
int mm_text_box_select(MMTextBoxRuntime *r, int selected, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    selected = selected != 0;
    if (selected == r->selected) return 1;
    r->selected = selected;
    TRY(call(p, MM_TBOX_VIEW_COUNT, &q));
    if (q.value > 0)
    {
        if (q.value != 1)
        {
            q.value = MM_TBOX_MULTIPLE_VIEWS;
            TRY(call(p, MM_TBOX_DIAGNOSTIC, &q));
        }
        TRY(call(p, MM_TBOX_VIEW, &q));
        q.value = selected;
        TRY(call(p, MM_TBOX_ACTIVATE, &q));
        TRY(call(p, MM_TBOX_INVALIDATE, &q));
    }
    return 1;
}
int mm_text_box_goto(MMTextBoxState *s, MMI32 frame, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    MMTextBoxFrameAction action;
    void *view = NULL;
    TRY(call(p, MM_TBOX_VIEW_COUNT, &q));
    if (q.value != 0)
    {
        TRY(call(p, MM_TBOX_VIEW, &q)); view = q.object;
    }
    s->current = frame;
    action = mm_text_box_frame_action(s->first, s->end, frame, view != NULL);
    if (action == MM_TEXT_BOX_FRAME_SHOW)
    {
        TRY(call(p, MM_TBOX_CREATE_VIEW, &q));
        if (!q.object) return 0;
        TRY(call(p, MM_TBOX_PLAYING, &q));
        if (q.value) TRY(call(p, MM_TBOX_DEACTIVATE, &q));
    }
    else if (action == MM_TEXT_BOX_FRAME_HIDE)
    {
        q.object = view;
        TRY(call(p, MM_TBOX_RELEASE_VIEW, &q));
    }
    return 1;
}
int mm_text_box_apply_goto(void *context, MMTextBoxState *state, MMTextBoxRuntime *runtime,
                           const MMTextBoxRuntimeServices *services)
{
    (void)runtime;
    return mm_text_box_goto(state, *(const MMI32 *)context, services);
}
int mm_text_box_show(MMTextBoxState *s, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    TRY(note_edit(1, p));
    if (s->end < s->current)
    {
        if (s->current >= 2147483647L)
        {
            q.value = MM_TBOX_FRAME_OVERFLOW;
            TRY(call(p, MM_TBOX_DIAGNOSTIC, &q));
        }
        s->end = mm_signed_word((MMU32)s->current + 1U);
    }
    else if (s->current < s->first) s->first = s->current;
    return mm_text_box_goto(s, s->current, p);
}
int mm_text_box_hide(MMTextBoxState *s, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    int result;
    s->end = s->current;
    TRY(note_edit(1, p));
    result = mm_text_box_goto(s, s->current, p);
    TRY(result);
    if (!result)
    {
        q.value = MM_TBOX_GOTO_FAILED;
        TRY(call(p, MM_TBOX_DIAGNOSTIC, &q));
    }
    TRY(call(p, MM_TBOX_IS_SELECTED, &q));
    if (q.value) TRY(call(p, MM_TBOX_DESELECT, &q));
    return 1;
}
int mm_text_box_needs_scroll(const MMTextBoxState *s, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    if (!mm_text_box_scroll_frame(s->story, s->first, s->current)) return 0;
    TRY(call(p, MM_TBOX_VIEW, &q));
    TRY(call(p, MM_TBOX_NEEDS_SCROLL, &q));
    return q.value != 0;
}
int mm_text_box_scroll(const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    TRY(call(p, MM_TBOX_VIEW, &q));
    TRY(call(p, MM_TBOX_SCROLL, &q));
    return 1;
}
int mm_text_box_text_selected(const MMTextBoxState *s, const MMTextBoxRuntimeServices *p)
{
    MMTextBoxRequest q;
    if (!mm_text_box_visible(s)) return 0;
    TRY(call(p, MM_TBOX_VIEW, &q));
    TRY(call(p, MM_TBOX_TEXT_SELECTED, &q));
    return q.value != 0;
}

static const MMPixelRect text_view_inset = {
    MM_BOX_BORDER_WIDTH, MM_BOX_BORDER_WIDTH, -MM_BOX_BORDER_WIDTH, -MM_BOX_BORDER_WIDTH
};

int mm_text_box_view_create_border(void **out, const MMTextBoxViewLifecycleServices *p)
{
    static const MMPixelRect relative = {0, 0, MM_GRAPHICS_RELATIVE_ONE, MM_GRAPHICS_RELATIVE_ONE};
    MMTextBoxViewLifecycleRequest q = {0};
    void *border;
    *out = NULL;
    TRY(p->call(p->context, MM_BOX_VIEW_NEW_BORDER, &q));
    border = q.object;
    if (!border)
        return 0;
    q.absolute = text_view_inset;
    q.relative = relative;
    TRY(p->call(p->context, MM_BOX_VIEW_NEW_CHILD, &q));
    q.object = border;
    if (!q.child)
    {
        TRY(p->call(p->context, MM_BOX_VIEW_RELEASE, &q));
        return 0;
    }
    TRY(p->call(p->context, MM_BOX_VIEW_LINK_BORDER, &q));
    *out = border;
    return 1;
}

int mm_text_box_view_create_text(void **out, const MMTextBoxViewLifecycleServices *p)
{
    MMTextBoxViewLifecycleRequest q = {0};
    void *view;
    int initialized;
    *out = NULL;
    TRY(p->call(p->context, MM_BOX_VIEW_NEW_TEXT, &q));
    view = q.object;
    if (!view)
        return 0;
    initialized = p->call(p->context, MM_BOX_VIEW_INIT_TEXT, &q);
    TRY(initialized);
    q.object = view;
    if (!initialized)
    {
        TRY(p->call(p->context, MM_BOX_VIEW_RELEASE, &q));
        return 0;
    }
    TRY(p->call(p->context, MM_BOX_VIEW_STORE_WIDTH, &q));
    *out = view;
    return 1;
}

int mm_text_box_view_activate_border(int active, const MMTextBoxViewLifecycleServices *p)
{
    MMTextBoxViewLifecycleRequest q = {0};
    TRY(p->call(p->context, MM_BOX_VIEW_FIND_CHILD, &q));
    q.active = active != 0;
    TRY(p->call(p->context, MM_BOX_VIEW_ACTIVATE_CHILD, &q));
    if (active)
    {
        TRY(p->call(p->context, MM_BOX_VIEW_RAISE_BORDER, &q));
        TRY(p->call(p->context, MM_BOX_VIEW_SELECT_SCENE, &q));
    }
    return 1;
}

int mm_text_box_view_activate_text(int active, const MMTextBoxViewLifecycleServices *p)
{
    MMTextBoxViewLifecycleRequest q = {0};
    q.active = active != 0;
    TRY(p->call(p->context, MM_BOX_VIEW_ACTIVATE_TEXT, &q));
    return p->call(p->context, MM_BOX_VIEW_SELECT_DOCUMENT, &q);
}

static MMI32 difference(MMI32 a, MMI32 b)
{
    return mm_signed_word((MMU32)a - (MMU32)b);
}

MMI32 mm_text_box_inner_extent(MMI32 outer)
{
    return difference(outer, 2 * MM_BOX_BORDER_WIDTH);
}

MMI32 mm_text_box_view_width(MMI32 inner)
{
    return difference(inner, 2 * MM_BOX_TEXT_INDENT);
}

void mm_text_box_view_clip(const MMPixelRect *view_in_border, const MMPixelRect *clip, MMPixelRect *visible)
{
    MMPixelRect rect;
    rect.left = 0;
    rect.top = difference(MM_BOX_BORDER_WIDTH, view_in_border->top);
    rect.right = difference(view_in_border->right, view_in_border->left);
    rect.bottom = difference(view_in_border->bottom, view_in_border->top);
    mm_pixel_rect_intersect(&rect, clip);
    if (rect.left >= rect.right || rect.top >= rect.bottom)
        rect.left = rect.top = rect.right = rect.bottom = 0;
    *visible = rect;
}

MMU32 mm_text_box_view_foreground(MMU32 colour)
{
    return colour == MM_BOX_RGB_BLACK ? MM_BOX_RGB_YELLOW : colour;
}

int mm_text_box_view_resize(MMI32 *previous_width, MMI32 width, const MMTextBoxViewServices *p)
{
    MMTextBoxViewRequest q = {0};
    if (*previous_width == width)
        return 1;
    *previous_width = width;
    TRY(p->call(p->context, MM_BOX_VIEW_RESIZE_SCROLL, &q));
    TRY(p->call(p->context, MM_BOX_VIEW_TEXT_LENGTH, &q));
    q.value = difference(q.value, 1);
    return p->call(p->context, MM_BOX_VIEW_REFLOW, &q);
}

int mm_text_box_view_needs_scroll(const MMTextBoxViewServices *p)
{
    MMTextBoxViewRequest q = {0};
    MMI32 natural_height, remaining;
    TRY(p->call(p->context, MM_BOX_VIEW_NATURAL_HEIGHT, &q));
    natural_height = q.value;
    TRY(p->call(p->context, MM_BOX_VIEW_SCROLL_TOP, &q));
    remaining = difference(natural_height, q.value);
    TRY(p->call(p->context, MM_BOX_VIEW_HEIGHT, &q));
    return remaining > q.value;
}

int mm_text_box_view_scroll(MMI32 action, const MMTextBoxViewServices *p)
{
    MMTextBoxViewRequest q = {0};
    if (action == MM_DOC_SCROLL_NONE)
        return p->call(p->context, MM_BOX_VIEW_RESET_SCROLL, &q);
    TRY(p->call(p->context, MM_BOX_VIEW_GET_POSITION, &q));
    q.absolute.top = difference(q.absolute.top, MM_BOX_SCROLL_PIXELS);
    return p->call(p->context, MM_BOX_VIEW_SET_POSITION, &q);
}

int mm_text_box_view_restore_bounds(const MMTextBoxViewServices *p)
{
    MMTextBoxViewRequest q = {0};
    TRY(p->call(p->context, MM_BOX_VIEW_GET_POSITION, &q));
    q.absolute = text_view_inset;
    return p->call(p->context, MM_BOX_VIEW_SET_POSITION, &q);
}
