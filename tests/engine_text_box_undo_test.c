#include "text_box_edit_test_host.h"
#include "mm/scene_runtime.h"
#include "mm/scene_selection.h"

enum { RUNTIME_EVENT = 1000, SELECT_EVENT = 2000, SCENE_SCOPE_EVENT = 3000, SCENE_SEEK_EVENT,
       SCENE_LOOKUP_EVENT, QUEUE_RELEASE_EVENT, HISTORY_NOTICE_EVENT };

static int idle(void *p) { (void)p; return 0; }
static void notice(void *p, int kind, int value)
{
    BoxTestHost *h = p;
    (void)value;
    if (kind == MM_SCENE_INVALIDATE && h->redirect_seek)
        h->scenes.open = &h->other_scene;
}
static int ignore_scene_caption(void *caption, MMTextBoxRuntimeApply apply, void *context)
{
    (void)caption;
    (void)apply;
    (void)context;
    return 1;
}
static int scene_caption_failure(void *caption, MMTextBoxRuntimeApply apply, void *context)
{
    (void)caption;
    (void)apply;
    (void)context;
    return 0;
}
static void bind_runtime(void *scene, MMSceneRuntimeServices *out)
{
    MMSceneOwner *owner = scene;
    BoxTestHost *h = owner->movie;
    MMSceneRuntimeServices runtime = {0};
    int status = box_step(h, SCENE_SEEK_EVENT);
    if (status < 0)
        h->navigation_error = status;
    runtime.context = h;
    runtime.events.owner = owner;
    runtime.events.with_caption = status > 0 ? ignore_scene_caption : scene_caption_failure;
    runtime.playing = runtime.recording = idle;
    runtime.notice = notice;
    *out = runtime;
}
static MMSceneOwner *owner_state(void *context, void *scene)
{
    BoxTestHost *h = context;
    int status = box_step(h, SCENE_LOOKUP_EVENT);
    if (status < 0)
    {
        h->navigation_error = status;
        return &h->other_scene; /* Empty in the lookup-failure tests. */
    }
    return scene;
}
static int refuse_switch(void *p) { (void)p; return 0; }
static int with_scenes(void *context, MMMovieSceneOperation apply, void *request)
{
    BoxTestHost *h = context;
    MMMovieSceneServices scenes = {0};
    int status = box_step(h, SCENE_SCOPE_EVENT);
    if (status < 0)
        return status;
    h->scenes.index = status ? h->currentScene : h->position.scene + 1;
    scenes.state = &h->scenes;
    scenes.context = h;
    scenes.autosave = refuse_switch;
    scenes.bind_runtime = bind_runtime;
    scenes.owners.context = h;
    scenes.owners.state = owner_state;
    h->undo_scene.members[MM_SCENE_TEXTS].count = h->index == 0;
    status = apply(request, &scenes);
    return h->navigation_error < 0 ? h->navigation_error : status;
}
static void release_cue(void *context)
{
    box_step(context, QUEUE_RELEASE_EVENT);
}
static MMFrameSoundQueue *sound_queue(void *context)
{
    BoxTestHost *h = context;
    return &h->sounds;
}
static void clear_history(void *context)
{
    MMTextBoxEditRequest request;
    box_call(context, MM_BOX_CLEAR_UNDO, &request);
}
static void history_notice(void *p, int mode)
{
    BoxTestHost *h = p;
    if (mode == MM_MOVIE_UNDO_DISABLED)
        box_step(h, HISTORY_NOTICE_EVENT);
}
static void bind_history(void *p, MMMovieUndoServices *out)
{
    MMMovieUndoServices history = {0};
    history.context = p;
    history.clear = clear_history;
    history.notify = history_notice;
    *out = history;
}
static const MMMovieUndoRuntimeServices movie = {with_scenes, bind_history, sound_queue};

static int with_runtime(void *, void *, MMTextBoxRuntimeApply, void *);
static int with_selection(void *, void *, MMTextBoxSelectionApply);
static MMTextBoxEditServices undo_setup(BoxTestHost *h)
{
    MMTextBoxEditServices services = box_setup(h);
    h->position.movie = h;
    h->position.scene = 2;
    h->position.frame = 7;
    h->scenes.open = &h->undo_scene;
    h->undo_scene.movie = h;
    h->undo_scene.data.firstFrame = 1;
    h->undo_scene.data.currentFrame = 2;
    h->undo_scene.data.lastFrame = 10;
    h->undo_member = &h->objects[0];
    h->undo_scene.members[MM_SCENE_TEXTS].storage.buffers[0].data = (unsigned char *)&h->undo_member;
    h->pending.sound = h;
    h->sounds.release = release_cue;
    h->sounds.storage.buffers[0].data = (unsigned char *)&h->pending;
    h->sounds.storage.buffers[0].capacity = sizeof(h->pending);
    services.with_runtime = with_runtime;
    services.with_selection = with_selection;
    return services;
}
static int replay(MMTextBoxUndo *u, int undo, const MMTextBoxEditServices *services)
{
    BoxTestHost *h = services->context;
    h->sounds.count = 1;
    return mm_text_box_undo_replay(u, undo, &h->position, &movie, services);
}
static int dispose(MMTextBoxUndo *u, const MMTextBoxEditServices *services)
{
    BoxTestHost *h = services->context;
    return mm_text_box_undo_dispose(u, &h->position, &movie, services);
}

static int caption_runtime(void *context, MMTextBoxOperation op, MMTextBoxRequest *q)
{
    BoxTestHost *h = context;
    int status = box_step(h, RUNTIME_EVENT + op);
    if (status < 0)
        return status;
    switch (op)
    {
    case MM_TBOX_VIEW_COUNT: q->value = h->hasView; break;
    case MM_TBOX_VIEW: q->object = h->hasView ? &h->objects[4] : NULL; break;
    case MM_TBOX_CREATE_VIEW:
        h->hasView = status != 0;
        q->object = h->hasView ? &h->objects[4] : NULL;
        break;
    case MM_TBOX_RELEASE_VIEW: h->hasView = 0; break;
    case MM_TBOX_IS_SELECTED: case MM_TBOX_PLAYING: q->value = 0; break;
    case MM_TBOX_EDIT_NOTICE: case MM_TBOX_INVALIDATE: break;
    default: return -74;
    }
    return 1;
}

static int with_runtime(void *context, void *caption, MMTextBoxRuntimeApply apply, void *data)
{
    MMTextBoxRuntimeServices services = {0};
    services.context = context;
    services.call = caption_runtime;
    return apply(data, box_state(context, caption), box_runtime(context, caption), &services);
}

static int no_view(void *context)
{
    (void)context;
    return -1;
}

static void selection_notice(void *context)
{
    (void)context;
}

static int with_selection(void *context, void *caption, MMTextBoxSelectionApply apply)
{
    BoxTestHost *h = context;
    MMSceneOwner owner = {0};
    MMSceneSelectionServices services = {0};
    int status = box_step(h, SELECT_EVENT);
    if (status < 0)
        return status;
    services.owner = &owner;
    services.view_mode = no_view;
    services.invalidate = services.text_notice = selection_notice;
    apply(caption, &services);
    h->published = owner.selected_text;
    return 1;
}

static MMTextBoxEditServices runtime_setup(BoxTestHost *h)
{
    MMTextBoxEditServices services = undo_setup(h);
    h->hasView = 0;
    h->activeUndo->kind = MM_BOX_UNDO_HIDE;
    h->activeUndo->first = 2;
    h->activeUndo->end = 9;
    return services;
}

static int failed_history(const BoxTestHost *h)
{
    return h->calls >= 3 && !h->sounds.count &&
           h->events[h->calls - 3].op == QUEUE_RELEASE_EVENT &&
           h->events[h->calls - 2].op == MM_BOX_CLEAR_UNDO &&
           h->events[h->calls - 1].op == HISTORY_NOTICE_EVENT;
}

static int test_runtime_replay(void)
{
    BoxTestHost h, reference;
    MMTextBoxEditServices services = runtime_setup(&reference);
    int failure;
    CHECK(replay(reference.activeUndo, 0, &services) == 1);
    CHECK(reference.hasView && reference.objects[0].state.current == 7 && reference.objects[0].state.end == 9);
    CHECK(reference.published == &reference.objects[0] && reference.activeUndo->end == 10);
    CHECK(reference.events[reference.calls - 2].op == SELECT_EVENT && reference.events[reference.calls - 2].savedEnd == 9);
    for (failure = 1; failure <= reference.calls; ++failure)
    {
        if (reference.events[failure - 1].op == QUEUE_RELEASE_EVENT)
            continue;
        services = runtime_setup(&h);
        h.failAt = failure;
        CHECK(replay(h.activeUndo, 0, &services) == -73 && h.calls == failure);
        CHECK(!memcmp(h.events, reference.events, failure * sizeof(BoxTestEvent)));
    }
    services = runtime_setup(&h);
    h.falseOp = RUNTIME_EVENT + MM_TBOX_CREATE_VIEW;
    CHECK(!replay(h.activeUndo, 0, &services) && !h.published);
    CHECK(failed_history(&h));
    services = runtime_setup(&h);
    h.falseOp = RUNTIME_EVENT + MM_TBOX_CREATE_VIEW; h.falseAt = 2;
    CHECK(replay(h.activeUndo, 0, &services) == 1 && !h.hasView);
    CHECK(h.objects[0].state.current == 7 && h.published == &h.objects[0] && h.activeUndo->end == 10);
    return 0;
}

static int test_runtime_type_and_size(void)
{
    BoxTestHost h;
    MMTextBoxEditServices services = runtime_setup(&h);
    MMTextBoxUndo *undo = h.activeUndo;
    MMTextBoxState *state = &h.objects[0].state;
    const MMTextBoxBounds requested = {3, 4, 100, 90};
    int start, failure;

    undo->kind = MM_BOX_UNDO_TYPE;
    undo->story = 1;
    h.hasView = 1;
    CHECK(replay(undo, 1, &services) == 1);
    CHECK(state->story == 1 && !undo->story);
    CHECK(h.events[h.calls - 3].op == RUNTIME_EVENT + MM_TBOX_INVALIDATE);
    CHECK(h.events[h.calls - 3].story && h.events[h.calls - 3].savedStory);
    CHECK(h.events[h.calls - 2].op == SELECT_EVENT && !h.events[h.calls - 2].savedStory);
    h.hasView = 0;
    h.undo_scene.data.currentFrame = 9;
    CHECK(replay(undo, 0, &services) == 1);
    CHECK(h.undo_scene.data.currentFrame == 7 && h.undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
    CHECK(!state->story && undo->story);
    CHECK(h.events[h.calls - 3].op == RUNTIME_EVENT + MM_TBOX_VIEW);

    services = runtime_setup(&h);
    undo->kind = MM_BOX_UNDO_SIZE;
    undo->bounds = requested;
    h.objects[0].runtime.scene = &h.objects[6];
    CHECK(replay(undo, 1, &services) == 1);
    CHECK(state->left == 3 && state->top == 4 && state->right == 100 && state->bottom == 90);
    CHECK(h.positioned.left == 3 && h.positioned.top == 4 && h.positioned.right == 100 && h.positioned.bottom == 90);
    CHECK(undo->bounds.left == 10 && undo->bounds.top == 20 && undo->bounds.right == 190 && undo->bounds.bottom == 100);
    CHECK(h.events[h.calls - 4].op == RUNTIME_EVENT + MM_TBOX_EDIT_NOTICE);
    CHECK(h.events[h.calls - 3].op == MM_BOX_POSITION_VIEW && h.events[h.calls - 2].op == SELECT_EVENT);
    CHECK(h.events[h.calls - 2].savedLeft == 3);
    start = h.calls;
    CHECK(replay(undo, 0, &services) == 1);
    CHECK(state->left == 10 && state->top == 20 && state->right == 190 && state->bottom == 100);
    CHECK(h.positioned.left == 10 && undo->bounds.left == 3);
    CHECK(h.events[start + 3].op == RUNTIME_EVENT + MM_TBOX_EDIT_NOTICE);

    /* A failed dirty notification leaves bounds alone. Later failures retain
     * the completed geometry prefix and leave the saved rectangle intact. */
    for (failure = 4; failure <= 6; ++failure)
    {
        services = runtime_setup(&h);
        undo->kind = MM_BOX_UNDO_SIZE;
        undo->bounds = requested;
        h.objects[0].runtime.scene = &h.objects[6];
        h.failAt = failure;
        CHECK(replay(undo, 1, &services) == -73 && h.calls == failure);
        CHECK(state->left == (failure == 4 ? 10 : 3));
        CHECK(h.positioned.left == (failure == 6 ? 3 : 0));
        CHECK(undo->bounds.left == 3 && !h.published);
    }
    return 0;
}

int main(void)
{
    BoxTestHost h, reference;
    MMTextBoxEditServices p;
    MMTextBoxUndo *u;
    int kind, failure, result, i;
    const int initial[] = {SCENE_SCOPE_EVENT, SCENE_SEEK_EVENT, SCENE_LOOKUP_EVENT};
    for (kind = 0; kind < 5; ++kind)
    {
        p = undo_setup(&h); u = &h.objects[2].undo; u->kind = kind; u->story = 1; u->color = 0x665544;
        u->bounds.left = 3; u->bounds.top = 4; u->bounds.right = 100; u->bounds.bottom = 90;
        u->first = 2; u->end = 9;
        CHECK(replay(u, 1, &p) == 1);
        CHECK(h.undo_scene.data.currentFrame == 7 && h.undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
        for (i = 0; i < 3; ++i) CHECK(h.events[i].op == initial[i]);
        if (kind == MM_BOX_UNDO_TYPE) CHECK(h.objects[0].state.story == 1 && !u->story);
        if (kind == MM_BOX_UNDO_COLOR) CHECK(h.objects[0].background == 0x665544 && u->color == 0x112233);
        if (kind == MM_BOX_UNDO_TYPE) CHECK(!h.events[h.calls - 2].savedStory);
        if (kind == MM_BOX_UNDO_COLOR) CHECK(h.events[h.calls - 2].savedColor == 0x112233);
        if (kind == MM_BOX_UNDO_SIZE)
        {
            CHECK(h.objects[0].state.left == 3 && h.positioned.left == 3 && u->bounds.left == 10);
            CHECK(h.events[h.calls - 2].op == SELECT_EVENT);
            CHECK(h.events[h.calls - 2].savedLeft == 3);
        }
        if (kind == MM_BOX_UNDO_HIDE)
        {
            CHECK(u->first == 1 && u->end == 10 && h.objects[0].state.current == 7);
            CHECK(h.events[h.calls - 2].savedFirst == 2 && h.events[h.calls - 2].savedEnd == 9);
        }
        if (kind == MM_BOX_UNDO_EDIT) CHECK(h.mask == 1 && h.events[h.calls - 2].op == QUEUE_RELEASE_EVENT);
        p = undo_setup(&reference); reference.objects[2].undo.kind = kind;
        CHECK(replay(&reference.objects[2].undo, 0, &p) == 1);
        for (failure = 1; failure <= reference.calls; ++failure)
        {
            if (reference.events[failure - 1].op == QUEUE_RELEASE_EVENT)
                continue;
            p = undo_setup(&h); h.objects[2].undo.kind = kind; h.failAt = failure;
            result = replay(&h.objects[2].undo, 0, &p);
            CHECK(result == -73 && h.calls == failure);
            CHECK(!memcmp(h.events, reference.events, failure * sizeof(BoxTestEvent)));
        }
    }
    for (i = 0; i < 3; ++i)
    {
        p = undo_setup(&h); u = &h.objects[2].undo;
        if (i < 2) h.falseOp = i ? SCENE_SEEK_EVENT : SCENE_SCOPE_EVENT;
        else h.index = 1; /* missing saved text index */
        CHECK(!replay(u, 0, &p));
        CHECK(failed_history(&h));
        if (i == 1)
            CHECK(h.undo_scene.data.currentFrame == 7 && h.undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL &&
                  h.calls == 5 && !h.published);
    }
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT; h.falseOp = MM_BOX_REPLAY_EDIT;
    CHECK(!replay(u, 1, &p) && h.events[h.calls - 1].op == MM_BOX_REPLAY_EDIT);
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT;
    CHECK(dispose(u, &p) == 1 && !u->edit && !h.objects[5].refs);
    CHECK(h.events[2].op == MM_BOX_PARENT_CLEAR_UNDO && h.events[3].op == MM_BOX_RELEASE);
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT; h.currentScene = 3;
    CHECK(dispose(u, &p) == 1 && h.calls == 2 && h.events[1].op == MM_BOX_RELEASE);
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT; h.index = 1;
    CHECK(dispose(u, &p) == 1 && h.calls == 3 && h.events[2].op == MM_BOX_RELEASE);
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT; h.position.movie = NULL;
    CHECK(dispose(u, &p) == 1 && h.calls == 1 && h.events[0].op == MM_BOX_RELEASE && !u->edit);
    /* Caption lookup follows the active scene after frame publication. */
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_TYPE; u->story = 1;
    h.redirect_seek = 1;
    h.other_member = &h.objects[1];
    h.other_scene.members[MM_SCENE_TEXTS].count = 1;
    h.other_scene.members[MM_SCENE_TEXTS].storage.buffers[0].data = (unsigned char *)&h.other_member;
    CHECK(replay(u, 1, &p) == 1 && h.objects[1].state.story && !h.objects[0].state.story);
    CHECK(h.undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED && h.published == h.other_member);
    /* Clearing movie undo is allowed to destroy the record running replay. */
    p = undo_setup(&h); h.activeUndo = (MMTextBoxUndo *)calloc(1, sizeof(*h.activeUndo));
    CHECK(h.activeUndo != NULL); h.freeUndo = 1; h.falseOp = SCENE_SEEK_EVENT;
    CHECK(!replay(h.activeUndo, 0, &p) && h.freed && !h.activeUndo);
    CHECK(test_runtime_replay() == 0);
    CHECK(test_runtime_type_and_size() == 0);
    puts("C89 text-box undo replay, swap stages, ordinary/exception failures and self-destruction passed");
    return 0;
}
