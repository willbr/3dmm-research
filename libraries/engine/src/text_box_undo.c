/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/text_box_undo.h"
#include "mm/scene_owner.h"
#define TRY(e) do { int status_ = (e); if (status_ < 0) return status_; } while (0)
#define CALL(op) p->call(p->context, op, &q)
static int failed(const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    TRY(CALL(MM_BOX_FLUSH)); TRY(CALL(MM_BOX_CLEAR_UNDO));
    return 0; /* clear may have destroyed the undo record */
}
static int seek_scene(void *request, const MMSceneRuntimeServices *runtime)
{
    return mm_scene_goto(*(const MMI32 *)request, runtime);
}
static int find_caption(MMI32 index, void **text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->scene_owner)
    {
        const MMSceneOwner *scene = p->scene_owner(p->context, NULL);
        *text = scene ? mm_scene_member_at(scene, MM_SCENE_TEXTS, index) : NULL;
        return 1;
    }
    q.value = index;
    q.other = NULL;
    TRY(CALL(MM_BOX_SCENE_BOX));
    *text = q.object;
    return 1;
}
static int seek_caption(void *text, MMI32 frame, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->with_runtime)
        return p->with_runtime(p->context, text, mm_text_box_apply_goto, &frame);
    q.object = text;
    q.value = frame;
    return CALL(MM_BOX_GOTO);
}
static int caption_story(void *text, int *story, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->with_runtime)
        *story = p->state(p->context, text)->story != 0;
    else
    {
        q.object = text;
        TRY(CALL(MM_BOX_STORY));
        *story = q.value;
    }
    return 1;
}
static int caption_bounds(void *text, MMTextBoxBounds *bounds, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->with_runtime)
    {
        const MMTextBoxState *state = p->state(p->context, text);
        bounds->left = state->left;
        bounds->top = state->top;
        bounds->right = state->right;
        bounds->bottom = state->bottom;
    }
    else
    {
        q.object = text;
        TRY(CALL(MM_BOX_GET_BOUNDS));
        *bounds = q.bounds;
    }
    return 1;
}
int mm_text_box_undo_replay(MMTextBoxUndo *u, int undo, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextBoxBounds oldBounds;
    MMTextBoxState *state;
    MMI32 first, end;
    MMU32 color;
    int result, story, kind = u->kind;
    void *text;
    TRY(CALL(MM_BOX_UNDO_SCENE)); result = CALL(MM_BOX_SWITCH_SCENE); TRY(result);
    if (!result) return failed(p);
    TRY(CALL(MM_BOX_UNDO_FRAME));
    result = p->with_scene_runtime(p->context, seek_scene, &q.value);
    TRY(result);
    if (!result) return failed(p);
    TRY(find_caption(u->index, &text, p));
    if (!text) return failed(p);
    q.object = text;
    switch (kind)
    {
    case MM_BOX_UNDO_TYPE:
        TRY(caption_story(text, &story, p));
        TRY(mm_text_box_set_type_for_edit(text, u->story, p)); u->story = story;
        break;
    case MM_BOX_UNDO_SIZE:
        TRY(caption_bounds(text, &oldBounds, p));
        TRY(mm_text_box_set_bounds_for_edit(text, &u->bounds, p));
        q.bounds = u->bounds; TRY(CALL(MM_BOX_POSITION_VIEW));
        TRY(mm_text_box_select_for_edit(text, p)); u->bounds = oldBounds;
        TRY(CALL(MM_BOX_FLUSH)); return 1;
    case MM_BOX_UNDO_HIDE:
        state = p->state(p->context, text); first = state->first; end = state->end;
        result = seek_caption(text, u->first, p); TRY(result);
        if (!result) return failed(p);
        result = mm_text_box_show_for_edit(text, p); TRY(result);
        if (!result) return failed(p);
        result = seek_caption(text, u->end, p); TRY(result);
        if (!result) return failed(p);
        TRY(mm_text_box_hide_for_edit(text, p));
        TRY(CALL(MM_BOX_UNDO_FRAME));
        TRY(seek_caption(text, q.value, p)); /* ordinary false is ignored */
        TRY(mm_text_box_select_for_edit(text, p)); u->first = first; u->end = end;
        TRY(CALL(MM_BOX_FLUSH)); return 1;
    case MM_BOX_UNDO_EDIT:
        TRY(mm_text_box_select_for_edit(text, p)); TRY(CALL(MM_BOX_FLUSH));
        q.object = u->edit; q.other = text; q.value = undo != 0;
        return CALL(MM_BOX_REPLAY_EDIT);
    default:
        TRY(p->read_background(p->context, text, &color));
        TRY(mm_text_box_set_background_for_edit(text, u->color, p->update, p));
        u->color = color;
        break;
    }
    TRY(mm_text_box_select_for_edit(text, p)); TRY(CALL(MM_BOX_FLUSH)); return 1;
}
int mm_text_box_undo_dispose(MMTextBoxUndo *u, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMI32 scene;
    if (u->kind != MM_BOX_UNDO_EDIT) return 1;
    TRY(CALL(MM_BOX_UNDO_SCENE)); scene = q.value;
    TRY(CALL(MM_BOX_CURRENT_SCENE));
    if (q.value == scene)
    {
        TRY(find_caption(u->index, &q.object, p));
        if (q.object) TRY(CALL(MM_BOX_PARENT_CLEAR_UNDO));
    }
    q.object = u->edit;
    if (q.object) { TRY(CALL(MM_BOX_RELEASE)); u->edit = NULL; }
    return 1;
}
