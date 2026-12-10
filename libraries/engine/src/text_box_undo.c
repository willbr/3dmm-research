/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/text_box_undo.h"
#include "mm/frame_sound.h"
#include "mm/movie_undo.h"

#define TRY(e) do { int status_ = (e); if (status_ < 0) return status_; } while (0)
#define CALL(op) p->call(p->context, op, &q)

typedef struct TextBoxUndoReplay
{
    MMTextBoxUndo *record;
    const MMMovieUndoContext *base;
    const MMTextBoxEditServices *edit;
    const MMMovieUndoRuntimeServices *runtime;
    int undo, delegated;
} TextBoxUndoReplay;

static void *caption_at(const MMMovieSceneServices *scenes, MMI32 index)
{
    const MMSceneOwner *owner;
    if (!scenes->state->open)
        return NULL;
    owner = scenes->owners.state(scenes->owners.context, scenes->state->open);
    return mm_scene_member_at(owner, MM_SCENE_TEXTS, index);
}

static int seek_caption(void *text, MMI32 frame, const MMTextBoxEditServices *p)
{
    return p->with_runtime(p->context, text, mm_text_box_apply_goto, &frame);
}

static int replay_caption(void *context, const MMMovieSceneServices *scenes)
{
    TextBoxUndoReplay *replay = context;
    MMTextBoxUndo *u = replay->record;
    const MMTextBoxEditServices *p = replay->edit;
    MMTextBoxEditRequest q;
    MMTextBoxBounds old_bounds;
    const MMTextBoxState *state;
    MMI32 first, end;
    MMU32 color;
    int result, story;
    void *text = caption_at(scenes, u->index);
    if (!text)
        return 0;
    q.object = text;
    switch (u->kind)
    {
    case MM_BOX_UNDO_TYPE:
        story = p->state(p->context, text)->story != 0;
        TRY(mm_text_box_set_type_for_edit(text, u->story, p));
        u->story = story;
        break;
    case MM_BOX_UNDO_SIZE:
        state = p->state(p->context, text);
        old_bounds.left = state->left;
        old_bounds.top = state->top;
        old_bounds.right = state->right;
        old_bounds.bottom = state->bottom;
        TRY(mm_text_box_set_bounds_for_edit(text, &u->bounds, p));
        q.bounds = u->bounds;
        TRY(CALL(MM_BOX_POSITION_VIEW));
        TRY(mm_text_box_select_for_edit(text, p));
        u->bounds = old_bounds;
        return 1;
    case MM_BOX_UNDO_HIDE:
        state = p->state(p->context, text);
        first = state->first;
        end = state->end;
        result = seek_caption(text, u->first, p);
        if (result <= 0)
            return result;
        result = mm_text_box_show_for_edit(text, p);
        if (result <= 0)
            return result;
        result = seek_caption(text, u->end, p);
        if (result <= 0)
            return result;
        TRY(mm_text_box_hide_for_edit(text, p));
        TRY(seek_caption(text, replay->base->frame, p)); /* ordinary false is ignored */
        TRY(mm_text_box_select_for_edit(text, p));
        u->first = first;
        u->end = end;
        return 1;
    case MM_BOX_UNDO_EDIT:
        TRY(mm_text_box_select_for_edit(text, p));
        mm_frame_sound_queue_clear(replay->runtime->sound_queue(replay->base->movie));
        q.object = u->edit;
        q.other = text;
        q.value = replay->undo != 0;
        replay->delegated = 1;
        return CALL(MM_BOX_REPLAY_EDIT);
    default:
        TRY(p->read_background(p->context, text, &color));
        TRY(mm_text_box_set_background_for_edit(text, u->color, p->update, p));
        u->color = color;
        break;
    }
    TRY(mm_text_box_select_for_edit(text, p));
    return 1;
}

int mm_text_box_undo_replay(MMTextBoxUndo *u, int undo, const MMMovieUndoContext *base,
                            const MMMovieUndoRuntimeServices *runtime, const MMTextBoxEditServices *p)
{
    TextBoxUndoReplay replay;
    void *movie = base->movie;
    int result;
    replay.record = u;
    replay.base = base;
    replay.edit = p;
    replay.runtime = runtime;
    replay.undo = undo;
    replay.delegated = 0;
    result = mm_movie_undo_replay_scene(base, runtime, 1, replay_caption, &replay);
    if (!replay.delegated && result >= 0)
    {
        mm_frame_sound_queue_clear(runtime->sound_queue(movie));
        if (!result)
            mm_movie_undo_clear_history(movie, runtime);
    }
    return result;
}

static int clear_caption_history(void *context, const MMMovieSceneServices *scenes)
{
    const TextBoxUndoReplay *replay = context;
    const MMTextBoxEditServices *p = replay->edit;
    MMTextBoxEditRequest q;
    if (scenes->state->index == replay->base->scene)
    {
        q.object = caption_at(scenes, replay->record->index);
        if (q.object)
            TRY(CALL(MM_BOX_PARENT_CLEAR_UNDO));
    }
    return 1;
}

int mm_text_box_undo_dispose(MMTextBoxUndo *u, const MMMovieUndoContext *base,
                             const MMMovieUndoRuntimeServices *runtime, const MMTextBoxEditServices *p)
{
    TextBoxUndoReplay replay;
    MMTextBoxEditRequest q;
    if (u->kind != MM_BOX_UNDO_EDIT)
        return 1;
    if (base->movie)
    {
        replay.record = u;
        replay.base = base;
        replay.edit = p;
        TRY(runtime->with_scenes(base->movie, clear_caption_history, &replay));
    }
    q.object = u->edit;
    if (q.object)
    {
        TRY(CALL(MM_BOX_RELEASE));
        u->edit = NULL;
    }
    return 1;
}
