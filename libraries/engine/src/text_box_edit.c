/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/text_box_edit.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_content.h"
#include "mm/movie_session.h"
#include "mm/scene_content.h"
#include "mm/scene_owner.h"
#include "mm/scene_selection.h"
#include "mm/wide.h"
#include <string.h>
#define TRY(e) do { int status_ = (e); if (status_ < 0) return status_; } while (0)
#define CALL(op) p->call(p->context, op, &q)
static int publish(void *object, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q; q.object = object; return CALL(MM_BOX_PUBLISH);
}
static int release(void *object, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q; q.object = object;
    return object ? CALL(MM_BOX_RELEASE) : 1;
}
static int create_caption(void *scene, int story, const MMTextBoxBounds *bounds, void **output,
                          const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q = {0};
    MMTextBoxState *state;
    void *box;
    int result;
    *output = NULL;
    result = CALL(MM_BOX_ALLOCATE);
    if (result <= 0) return result;
    box = q.object;
    if (!box) return 0;
    result = CALL(MM_BOX_INITIALIZE); TRY(result);
    if (!result) { TRY(release(box, p)); return 0; }
    if (!bounds)
    {
        TRY(CALL(MM_BOX_INPUT_BOUNDS));
        if (q.value)
            bounds = &q.bounds;
    }
    if (bounds)
    {
        state = p->state(p->context, box);
        state->left = bounds->left; state->top = bounds->top;
        state->right = bounds->right; state->bottom = bounds->bottom;
        TRY(p->set_initial_width(p->context, box,
                                 mm_signed_word((MMU32)state->right - (MMU32)state->left - 10U)));
    }
    p->runtime(p->context, box)->scene = scene;
    p->state(p->context, box)->story = story != 0;
    TRY(mm_text_box_set_background_for_edit(box, p->clear, 0, p));
    if (scene)
    {
        q.object = box; q.other = scene; TRY(CALL(MM_BOX_UNDO_MAXIMUM));
        if (q.value != 1) { q.value = MM_BOX_UNDO_LIMIT; TRY(CALL(MM_BOX_DIAGNOSTIC)); }
    }
    q.object = box; q.value = 1; TRY(CALL(MM_BOX_SET_UNDO_LIMIT));
    *output = box;
    return 1;
}
int mm_text_box_create(void *scene, int story, const MMTextBoxEditServices *p)
{
    void *box;
    int result;
    TRY(publish(NULL, p));
    result = create_caption(scene, story, NULL, &box, p);
    return result > 0 ? publish(box, p) : result;
}
int mm_text_box_read_document(void *scene, MMU32 number, const MMMovieArchiveEditor *archive,
                              struct MMChunkOwnerRead *reader, const MMTextBoxLoadServices *services, void **output)
{
    MMTextBoxLoadTarget target = {0};
    MMTextBoxState metadata;
    MMTextChunk chunk;
    int result;
    *output = NULL;
    result = mm_text_box_read(&metadata, number, &chunk, archive);
    if (result <= 0)
    {
        if (!result && services->bad_file)
            services->bad_file(services->context);
        return result;
    }
    result = services->create(services->context, &target);
    if (result > 0)
        result = services->materialize(services->context, target.document, archive, reader, &chunk);
    if (result <= 0)
    {
        if (target.document)
            services->release(services->context, target.document);
        return result;
    }
    target.runtime->scene = scene;
    *target.state = metadata;
    *output = target.document;
    return 1;
}

int mm_text_box_read_cache(void *scene, MMU32 number, MMResourceCache *cache, const MMMovieArchiveText *text,
                           const MMTextBoxLoadServices *services, void **output)
{
    MMMovieArchiveFile file = {0};
    MMMovieArchiveEditor editor;
    const MMMovieSessionGraph graph = mm_movie_cache_graph(cache);
    int result;
    *output = NULL;
    if (!mm_movie_archive_cache_init(&file, cache, &text->titles))
        return 0;
    editor = mm_movie_archive_file_editor(&file, text->unit, text->convert);
    if (graph.access && graph.payload)
        editor.graph = &graph;
    result = mm_text_box_read_document(scene, number, &editor, mm_resource_cache_reader(cache), services, output);
    mm_movie_archive_file_clear(&file);
    return result;
}
int mm_text_box_duplicate(void *source, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextFontDefaults defaults;
    MMTextBoxState *state = p->state(p->context, source);
    void *copy;
    MMI32 characters;
    MMU32 background;
    int result;
    q.bounds.left = state->left; q.bounds.top = state->top;
    q.bounds.right = state->right; q.bounds.bottom = state->bottom;
    TRY(create_caption(NULL, 1, &q.bounds, &copy, p));
    TRY(publish(copy, p));
    if (!copy) return 0;
    q.object = copy; TRY(CALL(MM_BOX_SUSPEND_UNDO));
    q.object = source; TRY(CALL(MM_BOX_CHARACTERS)); characters = q.value;
    q.object = copy; TRY(CALL(MM_BOX_CHARACTERS));
    q.second = q.value; q.value = characters; q.other = source;
    result = CALL(MM_BOX_REPLACE); TRY(result);
    if (!result) { TRY(release(copy, p)); TRY(publish(NULL, p)); return 0; }
    TRY(p->read_font_defaults(p->context, source, &defaults));
    TRY(p->write_font_defaults(p->context, copy, &defaults));
    q.object = copy; TRY(CALL(MM_BOX_RESUME_UNDO));
    TRY(p->read_background(p->context, source, &background));
    TRY(mm_text_box_set_background_for_edit(copy, background, 0, p));
    TRY(mm_text_box_set_type_for_edit(copy, p->state(p->context, source)->story != 0, p));
    return 1;
}
int mm_text_box_index(void *text, MMI32 *out, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMI32 index = 0;
    if (p->scene_owner)
    {
        index = mm_scene_caption_index(p->scene_owner(p->context, text), text);
        if (index < 0)
            return 0;
        *out = index;
        return 1;
    }
    for (;;)
    {
        q.other = text; q.value = index; TRY(CALL(MM_BOX_SCENE_BOX));
        if (!q.object) return 0;
        if (q.object == text) { *out = index; return 1; }
        index = mm_signed_word((MMU32)index + 1U);
    }
}
static int record(void *text, int kind, MMU32 value, void **out, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextBoxUndo *undo;
    MMTextBoxState *state;
    MMI32 index;
    int found = mm_text_box_index(text, &index, p);
    if (found <= 0) return found;
    q.value = kind; TRY(CALL(MM_BOX_ALLOCATE_UNDO)); *out = q.object;
    if (!q.object) return 0;
    undo = p->undo(p->context, q.object);
    undo->kind = kind;
    if (kind == MM_BOX_UNDO_TYPE) undo->story = !value;
    if (kind == MM_BOX_UNDO_HIDE)
    {
        state = p->state(p->context, text); undo->end = state->end; undo->first = state->first;
    }
    undo->index = index;
    if (kind == MM_BOX_UNDO_COLOR)
        TRY(p->read_background(p->context, text, &undo->color));
    q.object = *out; q.other = text;
    { int result = CALL(MM_BOX_ADD_UNDO); TRY(result);
      if (!result) { TRY(release(*out, p)); return 0; } }
    TRY(release(*out, p));
    return 1;
}
static int apply_type(void *context, MMTextBoxState *state, MMTextBoxRuntime *runtime,
                      const MMTextBoxRuntimeServices *p)
{
    (void)runtime;
    return mm_text_box_set_type(state, *(const int *)context, p);
}
int mm_text_box_set_type_for_edit(void *text, int story, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->with_runtime)
        return p->with_runtime(p->context, text, apply_type, &story);
    q.object = text;
    q.value = story;
    return CALL(MM_BOX_SET_TYPE);
}
int mm_text_box_set_background_for_edit(void *text, MMU32 color, MMU32 flags, const MMTextBoxEditServices *p)
{
    return p->with_background(p->context, text, color, flags, mm_text_document_set_background);
}
int mm_text_box_set_bounds_for_edit(void *text, const MMTextBoxBounds *bounds, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextBoxBounds requested = *bounds;
    if (p->with_runtime)
        return p->with_runtime(p->context, text, mm_text_box_apply_bounds, &requested);
    q.object = text;
    q.bounds = requested;
    return CALL(MM_BOX_SET_BOUNDS);
}
int mm_text_box_change(void *text, int kind, MMU32 value, const MMTextBoxEditServices *p)
{
    void *undo;
    int result;
    if (kind == MM_BOX_UNDO_TYPE && (p->state(p->context, text)->story != 0) == (value != 0)) return 1;
    result = record(text, kind, value, &undo, p); TRY(result);
    if (!result) return 0;
    if (kind == MM_BOX_UNDO_TYPE) return mm_text_box_set_type_for_edit(text, value != 0, p);
    return mm_text_box_set_background_for_edit(text, value, p->update, p);
}
static int apply_show(void *context, MMTextBoxState *state, MMTextBoxRuntime *runtime,
                      const MMTextBoxRuntimeServices *p)
{
    (void)context;
    (void)runtime;
    return mm_text_box_show(state, p);
}
int mm_text_box_show_for_edit(void *text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->with_runtime)
        return p->with_runtime(p->context, text, apply_show, NULL);
    q.object = text;
    return CALL(MM_BOX_SHOW);
}
int mm_text_box_show_edit(void *text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    void *undo;
    int result = record(text, MM_BOX_UNDO_HIDE, 0, &undo, p); TRY(result);
    if (!result) return 0;
    result = mm_text_box_show_for_edit(text, p); TRY(result);
    if (result) { q.object = text; TRY(CALL(MM_BOX_CLEAR_UNDO)); return 1; }
    return 0;
}
static int apply_hide(void *context, MMTextBoxState *state, MMTextBoxRuntime *runtime,
                      const MMTextBoxRuntimeServices *p)
{
    (void)context;
    (void)runtime;
    return mm_text_box_hide(state, p);
}
int mm_text_box_hide_for_edit(void *text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->with_runtime)
        return p->with_runtime(p->context, text, apply_hide, NULL);
    q.object = text;
    return CALL(MM_BOX_HIDE);
}
int mm_text_box_hide_edit(void *text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextBoxState *state = p->state(p->context, text);
    void *undo;
    int result;
    if (state->current <= state->first)
    {
        if (p->with_scene)
            return p->with_scene(p->context, text, mm_text_box_apply_scene_removal, NULL);
        q.object = text;
        return CALL(MM_BOX_REMOVE);
    }
    result = record(text, MM_BOX_UNDO_HIDE, 0, &undo, p); TRY(result);
    if (!result) return 0;
    TRY(mm_text_box_hide_for_edit(text, p));
    return 1;
}
int mm_text_box_select_for_edit(void *text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    if (p->with_selection)
        return p->with_selection(p->context, text, mm_scene_select_text);
    q.object = text;
    return CALL(MM_BOX_SELECT);
}
int mm_text_box_wrap_undo(void *edit, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    void *record;
    TRY(publish(NULL, p));
    q.value = MM_BOX_UNDO_EDIT; TRY(CALL(MM_BOX_ALLOCATE_UNDO)); record = q.object;
    if (!record) return 0;
    p->undo(p->context, record)->kind = MM_BOX_UNDO_EDIT;
    p->undo(p->context, record)->edit = edit;
    q.object = edit; TRY(CALL(MM_BOX_RETAIN));
    return publish(record, p);
}
int mm_text_box_add_edit_undo(void *text, void *edit, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextBoxUndo *undo;
    void *record;
    MMI32 index;
    int result;
    result = mm_text_box_index(text, &index, p);
    if (result <= 0) return result;
    q.value = MM_BOX_UNDO_EDIT; TRY(CALL(MM_BOX_ALLOCATE_UNDO)); record = q.object;
    if (!record) return 0;
    undo = p->undo(p->context, record); undo->kind = MM_BOX_UNDO_EDIT; undo->edit = edit;
    q.object = edit; TRY(CALL(MM_BOX_RETAIN));
    undo->index = index;
    q.object = record; q.other = text; result = CALL(MM_BOX_ADD_UNDO); TRY(result);
    if (!result)
    {
        q.object = text; TRY(CALL(MM_BOX_CLEAR_UNDO)); TRY(release(record, p)); return 0;
    }
    q.object = text; q.other = edit; result = CALL(MM_BOX_PARENT_ADD_UNDO); TRY(result);
    TRY(release(record, p));
    return result;
}
int mm_text_box_clear_edit_undo(void *text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    q.object = text; TRY(CALL(MM_BOX_PARENT_CLEAR_UNDO));
    return CALL(MM_BOX_CLEAR_UNDO);
}
static void box_character_change(int kind, MMU32 value, MMU32 black, int force_color,
                                 MMTextCharacter *character, MMTextCharacter *difference)
{
    memset(character, 0, sizeof(*character));
    character->foreground = character->background = black;
    *difference = *character;
    switch (kind)
    {
    case MM_BOX_TEXT_COLOR:
        character->foreground = value;
        if (force_color)
            difference->foreground = ~value;
        break;
    case MM_BOX_TEXT_HEIGHT: character->height = mm_signed_word(value); difference->height = mm_signed_word(~value); break;
    case MM_BOX_TEXT_STYLE: character->style = value; difference->style = ~value; break;
    default: character->font = mm_signed_word(value); difference->font = mm_signed_word(~value); break;
    }
}
static int apply_view_character(void *view, int kind, MMU32 value, int force_color,
                                const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    q.object = view;
    box_character_change(kind, value, p->black, force_color, &q.character, &q.difference);
    return CALL(MM_BOX_APPLY_CHARACTER);
}

int mm_text_box_apply_selection(void *text, int kind, MMU32 value, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    q.object = text; TRY(CALL(MM_BOX_VIEW));
    if (!q.object) return 0;
    if (kind != MM_BOX_TEXT_COLOR)
    {
        q.value = 1;
        TRY(CALL(MM_BOX_CHECK_TEXT_VIEW));
        if (!q.value) { q.value = MM_BOX_BAD_TEXT_VIEW; TRY(CALL(MM_BOX_DIAGNOSTIC)); }
    }
    return apply_view_character(q.object, kind, value, 0, p);
}
int mm_text_box_fetch_selection(void *text, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextCharacter first;
    MMI32 cp, end, next;
    MMU32 mask = 15;
    q.object = text; TRY(CALL(MM_BOX_ACTIVE_VIEW));
    if (q.object)
    {
        q.value = 0;
        TRY(CALL(MM_BOX_CHECK_TEXT_VIEW));
        if (!q.value) { q.value = MM_BOX_BAD_TEXT_VIEW; TRY(CALL(MM_BOX_DIAGNOSTIC)); }
        else
        {
            TRY(CALL(MM_BOX_SELECTION)); cp = q.value; end = q.second;
            if (cp > end) { MMI32 swap = cp; cp = end; end = swap; }
            q.word = mask; TRY(CALL(MM_BOX_PUBLISH_MASK));
            q.object = text; q.value = cp; TRY(CALL(MM_BOX_FETCH_CHARACTER));
            first = q.character; next = q.second; TRY(CALL(MM_BOX_PUBLISH_CHARACTER));
            while (next < end && mask)
            {
                q.object = text; q.value = next; TRY(CALL(MM_BOX_FETCH_CHARACTER)); next = q.second;
                if ((mask & 1) && first.font != q.character.font) mask ^= 1;
                if ((mask & 2) && first.height != q.character.height) mask ^= 2;
                if ((mask & 4) && ((first.style ^ q.character.style) & 1)) mask ^= 4;
                if ((mask & 8) && ((first.style ^ q.character.style) & 2)) mask ^= 8;
                q.word = mask; TRY(CALL(MM_BOX_PUBLISH_MASK));
            }
            return 1;
        }
    }
    q.word = 0; return CALL(MM_BOX_PUBLISH_MASK);
}
static int capture_caption(void *text, MMTextBoxClipboard *clipboard, const MMTextBoxEditServices *p)
{
    MMTextFontDefaults defaults;
    int result;
    const MMTextBoxState *state = p->state(p->context, text);
    clipboard->bounds.left = state->left;
    clipboard->bounds.top = state->top;
    clipboard->bounds.right = state->right;
    clipboard->bounds.bottom = state->bottom;
    clipboard->story = state->story;
    result = p->read_font_defaults(p->context, text, &defaults);
    if (result <= 0) return result;
    clipboard->font = defaults.font;
    clipboard->height = defaults.height;
    result = p->read_background(p->context, text, &clipboard->background);
    if (result <= 0) return result;
    return p->with_snapshot_source(p->context, text, mm_text_copy_snapshot_capture, &clipboard->text);
}
int mm_text_box_clipboard_create(void *text, const MMTextBoxEditServices *p, void **output)
{
    void *document;
    MMTextBoxClipboard *payload;
    int result, released;
    *output = NULL;
    result = p->allocate_clipboard(p->context, &document, &payload);
    if (result <= 0)
        return result;
    result = capture_caption(text, payload, p);
    if (result > 0)
    {
        *output = document;
        return result;
    }
    released = release(document, p);
    if (result < 0)
        return result;
    return released < 0 ? released : 0;
}
void mm_text_box_clipboard_dispose(MMTextBoxClipboard *clipboard)
{
    mm_text_copy_snapshot_dispose(&clipboard->text);
}
static int restore_caption(void *text, const MMTextBoxClipboard *clipboard, const MMTextBoxRevision *revision,
                           const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextFontDefaults defaults;
    int result;
    q.object = text; TRY(CALL(MM_BOX_SUSPEND_UNDO));
    if (revision)
        result = p->with_snapshot_restore(p->context, text, &clipboard->text, mm_text_copy_snapshot_restore);
    else
        result = p->with_snapshot_copy(p->context, text, &clipboard->text, p->update, mm_text_copy_snapshot_apply);
    if (result <= 0)
        return result;
    if (revision)
    {
        MMTextBoxRevisionMetadata metadata;
        metadata.width = revision->width;
        metadata.font_system = revision->font_system;
        metadata.font_count = revision->font_name.count;
        metadata.font_unit = revision->font_name.unit;
        metadata.font_name = mm_movie_title_text(&revision->font_name);
        result = p->apply_revision_metadata(p->context, text, &metadata);
        if (result <= 0)
            return result;
    }
    defaults.font = clipboard->font;
    defaults.height = clipboard->height;
    TRY(p->write_font_defaults(p->context, text, &defaults));
    TRY(CALL(MM_BOX_RESUME_UNDO));
    TRY(mm_text_box_set_background_for_edit(text, clipboard->background, 0, p));
    return mm_text_box_set_type_for_edit(text, clipboard->story, p);
}
static int add_pasted_caption(void *caption, const MMSceneContentServices *scene, void *context)
{
    (void)context;
    return mm_scene_text_add_undo(caption, scene);
}

int mm_text_box_clipboard_paste(const MMTextBoxClipboard *clipboard, const MMTextBoxEditServices *p)
{
    MMTextBoxEditRequest q;
    MMTextBoxBounds bounds;
    void *text;
    MMI32 right, bottom;
    int result;
    result = CALL(MM_BOX_WORKSPACE);
    if (result <= 0) return result;
    right = q.value; bottom = q.second;
    result = create_caption(NULL, 1, &clipboard->bounds, &text, p);
    if (result < 0) return result;
    q.object = text;
    result = text ? restore_caption(text, clipboard, NULL, p) : 0;
    if (result <= 0)
        goto done;
    bounds = clipboard->bounds;
    bounds.right = mm_signed_word((MMU32)bounds.right - (MMU32)bounds.left + MM_BOX_DEFAULT_LEFT);
    bounds.bottom = mm_signed_word((MMU32)bounds.bottom - (MMU32)bounds.top + MM_BOX_DEFAULT_TOP);
    bounds.left = MM_BOX_DEFAULT_LEFT;
    bounds.top = MM_BOX_DEFAULT_TOP;
    if (bounds.right > right) bounds.right = right;
    if (bounds.bottom > bottom) bounds.bottom = bottom;
    if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) memset(&bounds, 0, sizeof(bounds));
    q.object = text;
    q.bounds = bounds;
    result = mm_text_box_set_bounds_for_edit(text, &bounds, p);
    if (result > 0)
        result = p->with_scene ? p->with_scene(p->context, text, add_pasted_caption, NULL) : CALL(MM_BOX_ADD);
    if (result > 0) result = mm_text_box_select_for_edit(text, p);
    if (result > 0)
        result = p->with_runtime ? p->with_runtime(p->context, text, mm_text_box_apply_attach_mouse, NULL)
                                 : CALL(MM_BOX_ATTACH_MOUSE);
done:
    if (!result)
    {
        int cleared = CALL(MM_BOX_CLEAR_UNDO);
        if (cleared < 0)
            result = cleared;
    }
    TRY(release(text, p));
    return result;
}

int mm_text_box_revision_capture(void *text, MMTextBoxRevision *revision, const MMTextBoxEditServices *p)
{
    MMTextBoxRevision captured = {0};
    MMTextBoxRevisionMetadata metadata;
    const MMTextBoxState *state = p->state(p->context, text);
    int result;
    captured.first = state->first;
    captured.end = state->end;
    result = capture_caption(text, &captured.content, p);
    if (result > 0)
    {
        result = p->read_revision_metadata(p->context, text, &metadata);
        if (result > 0)
        {
            captured.width = metadata.width;
            captured.font_system = metadata.font_system;
            result = mm_movie_title_init(&captured.font_name, metadata.font_unit) &&
                     mm_movie_title_set(&captured.font_name, metadata.font_name, metadata.font_count);
        }
    }
    if (result > 0)
        *revision = captured;
    else
        mm_text_box_revision_dispose(&captured);
    return result;
}

int mm_text_box_revision_rebuild(const MMTextBoxRevision *revision, void **text, const MMTextBoxEditServices *p)
{
    void *box;
    int result;
    *text = NULL;
    if ((revision->font_name.unit != 1 && revision->font_name.unit != 2) ||
        revision->font_name.count > MM_STRING_MAX)
        return 0;
    result = create_caption(NULL, 1, &revision->content.bounds, &box, p);
    if (result <= 0)
        return result;
    result = restore_caption(box, &revision->content, revision, p);
    if (result > 0)
    {
        *text = box;
        return 1;
    }
    TRY(release(box, p));
    return result;
}

void mm_text_box_revision_dispose(MMTextBoxRevision *revision)
{
    mm_text_box_clipboard_dispose(&revision->content);
}

#define CLIP(op) s->call(s->context, op, &q)
static int edit_clipboard(int action, int inline_text, const MMTextBoxClipboardServices *s)
{
    MMTextBoxClipboardRequest q;
    int result, released;

    q.object = NULL;
    q.action = action;
    q.inline_text = inline_text;
    switch (action)
    {
    case MM_BOX_CLIP_CUT:
    case MM_BOX_CLIP_COPY:
        if (inline_text)
        {
            result = CLIP(MM_BOX_CLIP_TEXT_SELECTED);
            if (result <= 0)
                return result < 0 ? result : 1;
            TRY(CLIP(MM_BOX_CLIP_CUE));
            return CLIP(MM_BOX_CLIP_EDIT_TEXT);
        }
        result = s->with_create(s->context, mm_text_box_clipboard_create, &q.object);
        if (result <= 0)
            return result;
        if (action == MM_BOX_CLIP_CUT)
        {
            result = s->with_movie(s->context, mm_movie_hide_caption);
            if (result <= 0)
            {
                TRY(CLIP(MM_BOX_CLIP_RELEASE));
                return result;
            }
        }
        result = CLIP(MM_BOX_CLIP_PUBLISH);
        TRY(CLIP(MM_BOX_CLIP_RELEASE));
        if (result <= 0)
            return result;
        return CLIP(MM_BOX_CLIP_CUE);

    case MM_BOX_CLIP_PASTE:
        if (inline_text)
        {
            result = CLIP(MM_BOX_CLIP_HAS_ACTOR);
            TRY(result);
            if (!result)
            {
                result = CLIP(MM_BOX_CLIP_HAS_BOX);
                TRY(result);
            }
            if (!result)
            {
                TRY(CLIP(MM_BOX_CLIP_CUE));
                return CLIP(MM_BOX_CLIP_EDIT_TEXT);
            }
            q.action = MM_BOX_CLIP_UNSUPPORTED;
            return CLIP(MM_BOX_CLIP_DIAGNOSTIC);
        }
        result = CLIP(MM_BOX_CLIP_GET_BOX);
        TRY(result);
        if (!result)
        {
            q.action = MM_BOX_CLIP_NOTHING;
            return CLIP(MM_BOX_CLIP_DIAGNOSTIC);
        }
        result = s->with_paste(s->context, q.object, mm_text_box_clipboard_paste);
        released = CLIP(MM_BOX_CLIP_RELEASE);
        TRY(result);
        TRY(released);
        TRY(CLIP(MM_BOX_CLIP_CUE));
        return result;

    default:
        q.action = MM_BOX_CLIP_BAD_TOOL;
        return CLIP(MM_BOX_CLIP_DIAGNOSTIC);
    }
}

int mm_text_box_clipboard_command(int command, const MMTextBoxClipboardServices *s)
{
    MMTextBoxClipboardRequest q;
    int result, inline_text;

    q.object = NULL;
    q.action = command;
    q.inline_text = 0;
    if (command == MM_BOX_CLIP_PASTE || command == MM_BOX_CLIP_PASTE_TOOL)
    {
        result = CLIP(MM_BOX_CLIP_GET_ACTOR);
        TRY(result);
        if (result)
        {
            result = CLIP(MM_BOX_CLIP_ROUTE_ONLY);
            TRY(result);
            if (result)
            {
                q.action = MM_BOX_CLIP_UNSUPPORTED;
                TRY(CLIP(MM_BOX_CLIP_DIAGNOSTIC));
            }
            else
                TRY(CLIP(MM_BOX_CLIP_FORWARD));
            TRY(CLIP(MM_BOX_CLIP_RELEASE));
            return 1;
        }
    }
    switch (command)
    {
    case MM_BOX_CLIP_CUT:
    case MM_BOX_CLIP_COPY:
        inline_text = CLIP(MM_BOX_CLIP_TEXT_SELECTED);
        TRY(inline_text);
        break;
    case MM_BOX_CLIP_PASTE:
        result = CLIP(MM_BOX_CLIP_HAS_BOX);
        TRY(result);
        inline_text = !result;
        break;
    default:
        return 0;
    }
    TRY(edit_clipboard(command, inline_text, s));
    return 1;
}

int mm_text_box_clipboard_enable(int command, const MMTextBoxClipboardServices *s)
{
    MMTextBoxClipboardRequest q = {0};
    int result;

    q.action = command;
    switch (command)
    {
    case MM_BOX_CLIP_CUT_TOOL:
    case MM_BOX_CLIP_COPY_TOOL:
        return MM_BOX_CLIP_ENABLED;
    case MM_BOX_CLIP_PASTE:
    case MM_BOX_CLIP_PASTE_TOOL:
        result = CLIP(MM_BOX_CLIP_BOX_SELECTED);
        TRY(result);
        if (result)
        {
            result = CLIP(MM_BOX_CLIP_EMPTY);
            TRY(result);
            if (!result)
            {
                result = CLIP(MM_BOX_CLIP_CAN_PASTE_TEXT);
                TRY(result);
                if (result)
                    return MM_BOX_CLIP_ENABLED;
            }
        }
        result = CLIP(MM_BOX_CLIP_HAS_BOX);
        TRY(result);
        return result ? MM_BOX_CLIP_ENABLED : MM_BOX_CLIP_DISABLED;
    default:
        return MM_BOX_CLIP_USE_PARENT;
    }
}

int mm_text_box_clipboard_click(int action, int inline_text, const MMTextBoxClipboardServices *s)
{
    MMTextBoxClipboardRequest q = {0};
    int result = edit_clipboard(action, inline_text, s);

    TRY(result);
    if (inline_text && action == MM_BOX_CLIP_COPY)
    {
        q.action = action;
        q.inline_text = inline_text;
        TRY(CLIP(MM_BOX_CLIP_COLLAPSE));
    }
    return result;
}
#undef CLIP

int mm_text_box_tool_clipboard(int tool)
{
    switch (tool)
    {
    case MM_BOX_TOOL_CUT_OBJECT: return MM_BOX_CLIP_CUT;
    case MM_BOX_TOOL_COPY_OBJECT: return MM_BOX_CLIP_COPY;
    case MM_BOX_TOOL_PASTE_OBJECT: return MM_BOX_CLIP_PASTE;
    default: return MM_BOX_CLIP_UNKNOWN;
    }
}

static int box_tool_format(int tool)
{
    switch (tool)
    {
    case MM_BOX_TOOL_PAINT: return MM_BOX_TEXT_COLOR;
    case MM_BOX_TOOL_FONT: return MM_BOX_TEXT_FONT;
    case MM_BOX_TOOL_STYLE: return MM_BOX_TEXT_STYLE;
    case MM_BOX_TOOL_SIZE: return MM_BOX_TEXT_HEIGHT;
    default: return -1;
    }
}

static int box_tool_skips_selection(int tool)
{
    return tool == MM_BOX_TOOL_FILL || tool == MM_BOX_TOOL_STORY || tool == MM_BOX_TOOL_CREDIT;
}

int mm_text_box_tool_cursor(int tool)
{
    switch (mm_text_box_tool_clipboard(tool))
    {
    case MM_BOX_CLIP_CUT: return MM_BOX_TOOL_CUT_TEXT;
    case MM_BOX_CLIP_COPY: return MM_BOX_TOOL_COPY_TEXT;
    case MM_BOX_CLIP_PASTE: return MM_BOX_TOOL_PASTE_TEXT;
    }
    if (box_tool_format(tool) >= 0 || box_tool_skips_selection(tool) || tool == MM_BOX_TOOL_DELETE)
        return tool;
    return MM_BOX_TOOL_IBEAM;
}

int mm_text_box_tool_hits(int tool, int text_mode)
{
    return text_mode && tool != MM_BOX_TOOL_DELETE_SCENE && tool != MM_BOX_TOOL_CHOP_SCENE &&
           tool != MM_BOX_TOOL_CHOP_BACK;
}

int mm_text_box_tool_edit(int tool, MMI32 inserted, MMI32 deleted, const MMTextBoxToolServices *p)
{
    MMTextBoxToolRequest q = {0};
    if (inserted != deleted && box_tool_format(tool) >= 0)
    {
        q.value = MM_BOX_TOOL_MOVE;
        TRY(CALL(MM_BOX_TOOL_SET_VIEW));
        TRY(CALL(MM_BOX_TOOL_SET_STUDIO));
    }
    return 1;
}

int mm_text_box_apply_scene_index(void *caption, const MMSceneContentServices *scene, void *index)
{
    *(MMI32 *)index = mm_scene_caption_index(scene->events.owner, caption);
    return 1;
}

int mm_text_box_apply_scene_removal(void *caption, const MMSceneContentServices *scene, void *context)
{
    (void)context;
    return mm_scene_text_remove_undo(caption, scene);
}

static int notify_box_click(MMTextBoxToolRequest *request, int pressed, const MMTextBoxToolServices *p)
{
    request->index = -1;
    request->value = pressed;
    TRY(p->with_scene(p->context, mm_text_box_apply_scene_index, &request->index));
    return p->call(p->context, MM_BOX_TOOL_CLICKED, request);
}

typedef struct BoxToolChange
{
    int kind;
    MMU32 value;
} BoxToolChange;

static int apply_box_tool_change(void *caption, const MMTextBoxEditServices *services, void *data)
{
    const BoxToolChange *change = data;
    return mm_text_box_change(caption, change->kind, change->value, services);
}

static int track_box_press(int tool, const MMTextBoxToolServices *p)
{
    MMTextBoxToolRequest q = {0};
    BoxToolChange change;
    switch (tool)
    {
    case MM_BOX_TOOL_FILL:
        q.value = MM_BOX_TEXT_COLOR;
        TRY(CALL(MM_BOX_TOOL_READ_FORMAT));
        change.kind = MM_BOX_UNDO_COLOR;
        change.value = q.word;
        break;
    case MM_BOX_TOOL_STORY:
    case MM_BOX_TOOL_CREDIT:
        change.kind = MM_BOX_UNDO_TYPE;
        change.value = tool == MM_BOX_TOOL_STORY;
        break;
    default:
        return 1;
    }
    TRY(p->with_edit(p->context, apply_box_tool_change, &change));
    TRY(CALL(MM_BOX_TOOL_READ_TOOL));
    q.word = 0;
    TRY(CALL(MM_BOX_TOOL_SOUND));
    return 1;
}

typedef struct BoxToolFormat
{
    const MMTextBoxToolServices *tools;
    int kind;
} BoxToolFormat;

static int format_box_selection(void *caption, const MMTextBoxEditServices *edit, void *data)
{
    const BoxToolFormat *format = data;
    const MMTextBoxToolServices *p = format->tools;
    MMTextBoxEditRequest selection = {0};
    MMTextBoxToolRequest q = {0};
    MMU32 value;
    selection.object = caption;
    TRY(edit->call(edit->context, MM_BOX_VIEW, &selection));
    if (!selection.object)
        return 0;
    TRY(edit->call(edit->context, MM_BOX_SELECTION, &selection));
    if (selection.value == selection.second)
        return 0;
    q.value = format->kind;
    TRY(CALL(MM_BOX_TOOL_READ_FORMAT));
    value = q.word;
    TRY(CALL(MM_BOX_TOOL_READ_TOOL));
    q.word = 0;
    TRY(CALL(MM_BOX_TOOL_SOUND));
    return apply_view_character(selection.object, format->kind, value, 1, edit);
}

static int track_box_release(int tool, const MMTextBoxToolServices *p)
{
    BoxToolFormat format;
    int action = mm_text_box_tool_clipboard(tool);
    if (action != MM_BOX_CLIP_UNKNOWN)
        TRY(p->with_clipboard(p->context, mm_text_box_clipboard_click, action, 1));
    else
    {
        format.tools = p;
        format.kind = box_tool_format(tool);
        if (format.kind >= 0)
            TRY(p->with_edit(p->context, format_box_selection, &format));
    }
    return 1;
}

int mm_text_box_tool_track(int tool, const MMTextBoxToolServices *p)
{
    MMTextBoxToolRequest q = {0};
    int pressed;
    if (tool != MM_BOX_TOOL_DELETE && !box_tool_skips_selection(tool))
        TRY(CALL(MM_BOX_TOOL_TRACK_SELECTION));
    TRY(CALL(MM_BOX_TOOL_POINTER));
    pressed = (q.value & MM_BOX_POINTER_DOWN) != 0;
    if (tool == MM_BOX_TOOL_DELETE)
    {
        if (pressed)
        {
            TRY(notify_box_click(&q, 1, p));
            q.value = tool;
            q.word = 1;
            TRY(CALL(MM_BOX_TOOL_SOUND));
            TRY(p->with_scene(p->context, mm_text_box_apply_scene_removal, NULL));
        }
        return 1;
    }
    if (pressed != ((q.value & MM_BOX_POINTER_HELD) != 0))
        return 1;
    TRY(notify_box_click(&q, pressed, p));
    TRY(CALL(MM_BOX_TOOL_READ_TOOL));
    return pressed ? track_box_press(q.value, p) : track_box_release(q.value, p);
}
