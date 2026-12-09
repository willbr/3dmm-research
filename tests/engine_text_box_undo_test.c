#include "text_box_edit_test_host.h"
#include "mm/scene_selection.h"

enum { RUNTIME_EVENT = 1000, SELECT_EVENT = 2000, SCENE_SEEK_EVENT = 3000 };

static int idle(void *p) { (void)p; return 0; }
static void notice(void *p, int kind, int value) { (void)p; (void)kind; (void)value; }
static int scene_caption_failure(void *caption, MMTextBoxRuntimeApply apply, void *context)
{
    BoxTestHost *h = caption;
    (void)apply;
    CHECK(*(const MMI32 *)context == h->undo_scene.data.currentFrame &&
          h->undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    return 0;
}
static int with_scene_runtime(void *context, MMSceneRuntimeApply apply, void *request)
{
    BoxTestHost *h = context;
    MMSceneRuntimeServices runtime = {0};
    int status = box_step(h, SCENE_SEEK_EVENT);
    if (status < 0)
        return status;
    if (!status)
    {
        MMSceneMemberList *members = &h->undo_scene.members[MM_SCENE_TEXTS];
        h->seek_failure_member = h;
        members->count = 1;
        members->storage.buffers[0].data = (unsigned char *)&h->seek_failure_member;
    }
    runtime.context = h;
    runtime.events.owner = &h->undo_scene;
    runtime.events.with_caption = scene_caption_failure;
    runtime.playing = runtime.recording = idle;
    runtime.notice = notice;
    return apply(request, &runtime);
}
static MMTextBoxEditServices undo_setup(BoxTestHost *h)
{
    MMTextBoxEditServices services = box_setup(h);
    h->undo_scene.data.firstFrame = 1;
    h->undo_scene.data.currentFrame = 2;
    h->undo_scene.data.lastFrame = 10;
    services.with_scene_runtime = with_scene_runtime;
    return services;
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
    case MM_TBOX_DIRTY: case MM_TBOX_INVALIDATE: break;
    default: return -74;
    }
    return 1;
}

static int with_runtime(void *context, void *caption, MMTextBoxRuntimeApply apply, void *data)
{
    MMTextBoxRuntimeServices services;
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
    services.with_runtime = with_runtime;
    services.with_selection = with_selection;
    return services;
}

static int test_runtime_replay(void)
{
    BoxTestHost h, reference;
    MMTextBoxEditServices services = runtime_setup(&reference);
    int failure;
    CHECK(mm_text_box_undo_replay(reference.activeUndo, 0, &services) == 1);
    CHECK(reference.hasView && reference.objects[0].state.current == 7 && reference.objects[0].state.end == 9);
    CHECK(reference.published == &reference.objects[0] && reference.activeUndo->end == 10);
    CHECK(reference.events[reference.calls - 2].op == SELECT_EVENT && reference.events[reference.calls - 2].savedEnd == 9);
    for (failure = 1; failure <= reference.calls; ++failure)
    {
        services = runtime_setup(&h);
        h.failAt = failure;
        CHECK(mm_text_box_undo_replay(h.activeUndo, 0, &services) == -73 && h.calls == failure);
        CHECK(!memcmp(h.events, reference.events, failure * sizeof(BoxTestEvent)));
    }
    services = runtime_setup(&h);
    h.falseOp = RUNTIME_EVENT + MM_TBOX_CREATE_VIEW;
    CHECK(!mm_text_box_undo_replay(h.activeUndo, 0, &services) && !h.published);
    CHECK(h.events[h.calls - 2].op == MM_BOX_FLUSH && h.events[h.calls - 1].op == MM_BOX_CLEAR_UNDO);
    services = runtime_setup(&h);
    h.falseOp = RUNTIME_EVENT + MM_TBOX_CREATE_VIEW; h.falseAt = 2;
    CHECK(mm_text_box_undo_replay(h.activeUndo, 0, &services) == 1 && !h.hasView);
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
    CHECK(mm_text_box_undo_replay(undo, 1, &services) == 1);
    CHECK(state->story == 1 && !undo->story);
    CHECK(h.events[h.calls - 3].op == RUNTIME_EVENT + MM_TBOX_INVALIDATE);
    CHECK(h.events[h.calls - 3].story && h.events[h.calls - 3].savedStory);
    CHECK(h.events[h.calls - 2].op == SELECT_EVENT && !h.events[h.calls - 2].savedStory);
    h.hasView = 0;
    h.undo_scene.data.currentFrame = 9;
    CHECK(mm_text_box_undo_replay(undo, 0, &services) == 1);
    CHECK(h.undo_scene.data.currentFrame == 7 && h.undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
    CHECK(!state->story && undo->story);
    CHECK(h.events[h.calls - 3].op == RUNTIME_EVENT + MM_TBOX_VIEW);

    services = runtime_setup(&h);
    undo->kind = MM_BOX_UNDO_SIZE;
    undo->bounds = requested;
    h.objects[0].runtime.scene = &h.objects[6];
    CHECK(mm_text_box_undo_replay(undo, 1, &services) == 1);
    CHECK(state->left == 3 && state->top == 4 && state->right == 100 && state->bottom == 90);
    CHECK(h.positioned.left == 3 && h.positioned.top == 4 && h.positioned.right == 100 && h.positioned.bottom == 90);
    CHECK(undo->bounds.left == 10 && undo->bounds.top == 20 && undo->bounds.right == 190 && undo->bounds.bottom == 100);
    CHECK(h.events[h.calls - 4].op == RUNTIME_EVENT + MM_TBOX_DIRTY);
    CHECK(h.events[h.calls - 3].op == MM_BOX_POSITION_VIEW && h.events[h.calls - 2].op == SELECT_EVENT);
    CHECK(h.events[h.calls - 2].savedLeft == 3);
    start = h.calls;
    CHECK(mm_text_box_undo_replay(undo, 0, &services) == 1);
    CHECK(state->left == 10 && state->top == 20 && state->right == 190 && state->bottom == 100);
    CHECK(h.positioned.left == 10 && undo->bounds.left == 3);
    CHECK(h.events[start + 5].op == RUNTIME_EVENT + MM_TBOX_DIRTY);

    /* A failed dirty notification leaves bounds alone. Later failures retain
     * the completed geometry prefix and leave the saved rectangle intact. */
    for (failure = 6; failure <= 8; ++failure)
    {
        services = runtime_setup(&h);
        undo->kind = MM_BOX_UNDO_SIZE;
        undo->bounds = requested;
        h.objects[0].runtime.scene = &h.objects[6];
        h.failAt = failure;
        CHECK(mm_text_box_undo_replay(undo, 1, &services) == -73 && h.calls == failure);
        CHECK(state->left == (failure == 6 ? 10 : 3));
        CHECK(h.positioned.left == (failure == 8 ? 3 : 0));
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
    const int initial[] = {MM_BOX_UNDO_SCENE, MM_BOX_SWITCH_SCENE, MM_BOX_UNDO_FRAME, SCENE_SEEK_EVENT, MM_BOX_SCENE_BOX};
    for (kind = 0; kind < 5; ++kind)
    {
        p = undo_setup(&h); u = &h.objects[2].undo; u->kind = kind; u->story = 1; u->color = 0x665544;
        u->bounds.left = 3; u->bounds.top = 4; u->bounds.right = 100; u->bounds.bottom = 90;
        u->first = 2; u->end = 9;
        CHECK(mm_text_box_undo_replay(u, 1, &p) == 1);
        CHECK(h.undo_scene.data.currentFrame == 7 && h.undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED);
        for (i = 0; i < 5; ++i) CHECK(h.events[i].op == initial[i]);
        if (kind == MM_BOX_UNDO_TYPE) CHECK(h.objects[0].state.story == 1 && !u->story);
        if (kind == MM_BOX_UNDO_COLOR) CHECK(h.objects[0].background == 0x665544 && u->color == 0x112233);
        if (kind == MM_BOX_UNDO_TYPE) CHECK(!h.events[h.calls - 2].savedStory);
        if (kind == MM_BOX_UNDO_COLOR) CHECK(h.events[h.calls - 2].savedColor == 0x112233);
        if (kind == MM_BOX_UNDO_SIZE)
        {
            CHECK(h.objects[0].state.left == 3 && h.positioned.left == 3 && u->bounds.left == 10);
            CHECK(h.events[h.calls - 2].op == MM_BOX_SELECT);
            CHECK(h.events[h.calls - 2].savedLeft == 3);
        }
        if (kind == MM_BOX_UNDO_HIDE)
        {
            CHECK(u->first == 1 && u->end == 10 && h.objects[0].state.current == 7);
            CHECK(h.events[h.calls - 2].savedFirst == 2 && h.events[h.calls - 2].savedEnd == 9);
        }
        if (kind == MM_BOX_UNDO_EDIT) CHECK(h.mask == 1 && h.events[h.calls - 2].op == MM_BOX_FLUSH);
        p = undo_setup(&reference); reference.objects[2].undo.kind = kind;
        CHECK(mm_text_box_undo_replay(&reference.objects[2].undo, 0, &p) == 1);
        for (failure = 1; failure <= reference.calls; ++failure)
        {
            p = undo_setup(&h); h.objects[2].undo.kind = kind; h.failAt = failure;
            result = mm_text_box_undo_replay(&h.objects[2].undo, 0, &p);
            CHECK(result == -73 && h.calls == failure);
            CHECK(!memcmp(h.events, reference.events, failure * sizeof(BoxTestEvent)));
        }
    }
    for (i = 0; i < 3; ++i)
    {
        p = undo_setup(&h); u = &h.objects[2].undo;
        if (i < 2) h.falseOp = i ? SCENE_SEEK_EVENT : MM_BOX_SWITCH_SCENE;
        else h.index = 1; /* missing saved text index */
        CHECK(!mm_text_box_undo_replay(u, 0, &p));
        CHECK(h.events[h.calls - 2].op == MM_BOX_FLUSH && h.events[h.calls - 1].op == MM_BOX_CLEAR_UNDO);
        if (i == 1)
            CHECK(h.undo_scene.data.currentFrame == 7 && h.undo_scene.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL &&
                  h.calls == 6 && !h.published);
    }
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT; h.falseOp = MM_BOX_REPLAY_EDIT;
    CHECK(!mm_text_box_undo_replay(u, 1, &p) && h.events[h.calls - 1].op == MM_BOX_REPLAY_EDIT);
    p = undo_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_HIDE;
    h.falseOp = MM_BOX_GOTO; h.falseAt = 3;
    CHECK(mm_text_box_undo_replay(u, 0, &p) == 1 && h.events[h.calls - 1].op == MM_BOX_FLUSH);
    p = box_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT;
    CHECK(mm_text_box_undo_dispose(u, &p) == 1 && !u->edit && !h.objects[5].refs);
    CHECK(h.events[3].op == MM_BOX_PARENT_CLEAR_UNDO && h.events[4].op == MM_BOX_RELEASE);
    p = box_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT; h.currentScene = 3;
    CHECK(mm_text_box_undo_dispose(u, &p) == 1 && h.calls == 3 && h.events[2].op == MM_BOX_RELEASE);
    p = box_setup(&h); u = &h.objects[2].undo; u->kind = MM_BOX_UNDO_EDIT; h.index = 1;
    CHECK(mm_text_box_undo_dispose(u, &p) == 1 && h.calls == 4 && h.events[3].op == MM_BOX_RELEASE);
    /* Clearing movie undo is allowed to destroy the record running replay. */
    p = undo_setup(&h); h.activeUndo = (MMTextBoxUndo *)calloc(1, sizeof(*h.activeUndo));
    CHECK(h.activeUndo != NULL); h.freeUndo = 1; h.falseOp = SCENE_SEEK_EVENT;
    CHECK(!mm_text_box_undo_replay(h.activeUndo, 0, &p) && h.freed && !h.activeUndo);
    CHECK(test_runtime_replay() == 0);
    CHECK(test_runtime_type_and_size() == 0);
    puts("C89 text-box undo replay, swap stages, ordinary/exception failures and self-destruction passed");
    return 0;
}
