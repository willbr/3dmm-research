#include "mm/document_views.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "document views failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check(!!(x), __LINE__)
typedef struct Window
{
    int id, title;
} Window;
typedef struct View
{
    int refs, active;
    Window *window;
} View;
typedef struct Doc
{
    MMDocumentNode node;
    MMDocumentViews views;
    int id, file, dead, reads;
} Doc;
typedef struct Host
{
    MMDocumentRegistry registry;
    MMDocumentViewServices s;
    Doc docs[4];
    View tokens[16];
    Window windows[4];
    int status, used, seen, ordinal, result, validations, missing, partial, clipboard;
    int kind, number, label, reading, mutation, mutated, destroy_on_activate;
    char log[4096], fail;
    MMU32 maximum_bytes;
} Host;
static int effect(Host *h, char tag)
{
    CHECK(h->used < 4095);
    h->log[h->used++] = tag;
    h->log[h->used] = 0;
    return h->fail == tag && ++h->seen == h->ordinal ? h->result : 1;
}
static void *resize(void *v, void *p, MMU32 old_bytes, MMU32 bytes, int priority)
{
    Host *h = (Host *)v;
    int r;
    (void)old_bytes;
    CHECK(priority == MM_STORAGE_SPEED || priority == MM_STORAGE_NORMAL);
    if (h->status < 0)
        return 0;
    r = effect(h, 'M');
    if (r < 0)
        h->status = r;
    return r <= 0 || bytes > h->maximum_bytes ? 0 : realloc(p, (size_t)bytes);
}
static void free_storage(void *v, void *p, MMU32 bytes)
{
    (void)bytes;
    effect((Host *)v, 'F');
    free(p);
}
static int status(void *v)
{
    return ((Host *)v)->status;
}
static void validate(void *v)
{
    ++((Host *)v)->validations;
    effect((Host *)v, 'V');
}
static void missing(void *v)
{
    ++((Host *)v)->missing;
    effect((Host *)v, '!');
}
static void *get(void *v, MMDocumentNode *n, MMI32 index)
{
    Host *h = (Host *)v;
    Doc *d = (Doc *)n->owner;
    CHECK(!d->dead && index >= 0);
    effect(h, 'G');
    return mm_document_views_get(&d->views, (MMU32)index);
}
static int active(void *v, void *p)
{
    Host *h = (Host *)v;
    int r = effect(h, 'a');
    return r > 0 ? ((View *)p)->active : r;
}
static void *window(void *v, void *p)
{
    effect((Host *)v, 'w');
    return ((View *)p)->window;
}
static int activate_window(void *v, void *p)
{
    Host *h = (Host *)v;
    int r = effect(h, 'A');
    CHECK(p == &h->windows[0]);
    if (r > 0 && h->destroy_on_activate)
    {
        CHECK(mm_document_views_dispose(&h->docs[0].views, &h->s) == 1);
        h->docs[0].dead = 1;
    }
    return r;
}
static int clipboard(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'C');
    return r > 0 ? ((Doc *)n->owner)->id == h->clipboard : r;
}
static int current_name(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    int r = effect(h, 'f');
    return r > 0 ? ((Doc *)n->owner)->file : r;
}
static int emit_name(void *v, int kind, MMI32 number)
{
    Host *h = (Host *)v;
    int r = effect(h, 'E');
    if (r > 0 || h->partial)
    {
        h->kind = kind;
        h->number = (int)number;
        h->label = kind == MM_DOC_NAME_UNTITLED ? 100 + (int)number : kind + 10;
    }
    return r;
}
static int read_name(void *v, MMDocumentNode *n)
{
    Host *h = (Host *)v;
    Doc *d = (Doc *)n->owner;
    int r = effect(h, 'N');
    if (r <= 0)
        return r;
    h->reading = d->id;
    ++d->reads;
    if (h->mutation == 1 && !h->mutated)
    {
        h->mutated = 1;
        mm_document_views_remove(&d->views, &h->tokens[0], &h->s);
    }
    return mm_document_name(&h->registry, n, &h->s);
}
static int set_title(void *v, void *p)
{
    Host *h = (Host *)v;
    Window *w = (Window *)p;
    int r = effect(h, 'T');
    if (r > 0 || h->partial)
        w->title = h->label;
    if (r > 0 && h->mutation == 2 && !h->mutated)
    {
        h->mutated = 1;
        mm_document_views_remove(&h->docs[h->reading].views, &h->tokens[0], &h->s);
        CHECK(mm_document_views_add(&h->docs[h->reading].views, &h->tokens[3], &h->s) == 1);
    }
    return r;
}
static void reset(Host *h, char fail, int result)
{
    h->status = h->ordinal = 1;
    h->used = h->seen = 0;
    h->log[0] = 0;
    h->fail = fail;
    h->result = result;
}
static void init(Host *h)
{
    MMStorageAllocator a;
    int i;
    memset(h, 0, sizeof(*h));
    h->status = h->ordinal = 1;
    h->clipboard = -1;
    h->maximum_bytes = MM_STORAGE_LIMIT;
    a.context = h;
    a.resize = resize;
    a.release = free_storage;
    for (i = 0; i < 4; ++i)
    {
        Doc *d = &h->docs[i];
        d->id = i;
        mm_document_register(&h->registry, &d->node, d, i ? &h->docs[0].node : 0, 0);
        CHECK(mm_document_views_init(&d->views, &a, 1) == 1);
        h->windows[i].id = i;
    }
    for (i = 0; i < 16; ++i)
        h->tokens[i].refs = 1;
    h->s.context = h;
    h->s.status = status;
    h->s.validate = validate;
    h->s.missing = missing;
    h->s.get = get;
    h->s.active = active;
    h->s.window = window;
    h->s.activate_window = activate_window;
    h->s.read_name = read_name;
    h->s.set_title = set_title;
    h->s.clipboard = clipboard;
    h->s.current_name = current_name;
    h->s.emit_name = emit_name;
}
static void finish(Host *h)
{
    int i;
    reset(h, 0, 0);
    for (i = 0; i < 4; ++i)
        CHECK(mm_document_views_dispose(&h->docs[i].views, &h->s) == 1);
    for (i = 0; i < 16; ++i)
        CHECK(h->tokens[i].refs == 1);
}
static void seed(Host *h)
{
    int i;
    for (i = 0; i < 3; ++i)
    {
        h->tokens[i].window = &h->windows[i];
        CHECK(mm_document_views_add(&h->docs[0].views, &h->tokens[i], &h->s) == 1);
    }
    h->tokens[3].window = &h->windows[3];
}
static void storage(void)
{
    Host h;
    MMDocumentViews *v;
    MMI32 at;
    int r;
    init(&h);
    v = &h.docs[0].views;
    at = 77;
    CHECK(!mm_document_views_find(v, &h.tokens[0], &at) && at == 77 && !v->ready);
    CHECK(mm_document_views_add(v, &h.tokens[0], &h.s) == 1);
    CHECK(mm_document_views_add(v, &h.tokens[1], &h.s) == 1);
    CHECK(mm_document_views_add(v, &h.tokens[0], &h.s) == 1 && v->count == 3);
    CHECK(mm_document_views_find(v, &h.tokens[0], &at) == 1 && at == 0);
    mm_document_views_remove(v, &h.tokens[0], &h.s);
    CHECK(mm_document_views_get(v, 0) == &h.tokens[1] && mm_document_views_get(v, 1) == &h.tokens[0]);
    CHECK(mm_document_views_first(v, &h.tokens[0], &h.s) == 1 && mm_document_views_get(v, 0) == &h.tokens[0]);
    CHECK(!mm_document_views_first(v, &h.tokens[9], &h.s) && h.missing == 1);
    finish(&h);
    for (r = 0; r >= -2; --r)
    {
        init(&h);
        v = &h.docs[0].views;
        reset(&h, 'M', r);
        CHECK(mm_document_views_add(v, &h.tokens[0], &h.s) == (r ? r : 1));
        CHECK(v->ready == !r && v->count == (MMU32)!r && h.validations == !r);
        finish(&h);
        init(&h);
        v = &h.docs[0].views;
        v->storage.min_grow[0] = 0;
        CHECK(mm_document_views_add(v, &h.tokens[0], &h.s) == 1);
        reset(&h, 'M', r);
        CHECK(mm_document_views_add(v, &h.tokens[1], &h.s) == r);
        CHECK(v->ready && v->count == 1 && mm_document_views_get(v, 0) == &h.tokens[0]);
        CHECK(h.validations == (r ? 1 : 2));
        finish(&h);
    }
    init(&h);
    h.maximum_bytes = 0;
    CHECK(!mm_document_views_add(&h.docs[0].views, &h.tokens[0], &h.s) && !h.docs[0].views.ready && !h.validations);
    finish(&h);
}
static void presentation(void)
{
    Host h;
    void *out;
    int r, partial, mode;
    init(&h);
    seed(&h);
    h.tokens[1].active = 1;
    CHECK(!mm_document_view_active(&h.docs[0].node, &out, &h.s) && !out);
    CHECK(mm_document_views_first(&h.docs[0].views, &h.tokens[1], &h.s) == 1);
    CHECK(mm_document_view_active(&h.docs[0].node, &out, &h.s) == 1 && out == &h.tokens[1]);
    finish(&h);
    init(&h);
    seed(&h);
    reset(&h, 0, 0);
    CHECK(mm_document_view_activate(&h.docs[0].node, &h.s) == 1 && !strcmp(h.log, "GwA"));
    finish(&h);
    init(&h);
    seed(&h);
    h.destroy_on_activate = 1;
    CHECK(mm_document_view_activate(&h.docs[0].node, &h.s) == 1 && h.docs[0].dead);
    finish(&h);
    for (mode = 0; mode < 3; ++mode)
    {
        init(&h);
        seed(&h);
        h.mutation = mode;
        CHECK(mm_document_titles(&h.docs[0].node, &h.s) == 1);
        CHECK(h.docs[0].reads == 1 && h.docs[1].reads == 1 && h.docs[2].reads == 1 && h.docs[3].reads == 1);
        CHECK(h.windows[1].title == (mode == 2 ? 0 : 101));
        CHECK(h.windows[0].title == (mode == 1 ? 0 : 101));
        CHECK(h.windows[2].title == 101 && h.windows[3].title == (mode == 2 ? 101 : 0));
        finish(&h);
    }
    for (r = 0; r >= -2; --r)
        for (partial = 0; partial <= 1; ++partial)
        {
            init(&h);
            seed(&h);
            h.partial = partial;
            reset(&h, 'T', r);
            CHECK(mm_document_titles(&h.docs[0].node, &h.s) == r);
            CHECK(h.docs[0].node.untitled == 1 && h.registry.untitled == 1);
            CHECK(h.windows[0].title == (partial ? 101 : 0) && !h.windows[1].title && !h.docs[3].reads);
            finish(&h);
        }
    for (r = -1; r >= -2; --r)
    {
        init(&h);
        seed(&h);
        reset(&h, 'a', r);
        CHECK(mm_document_view_active(&h.docs[0].node, &out, &h.s) == r && !out);
        reset(&h, 'A', r);
        CHECK(mm_document_view_activate(&h.docs[0].node, &h.s) == r);
        reset(&h, 'N', r);
        CHECK(mm_document_titles(&h.docs[0].node, &h.s) == r && !h.docs[0].node.untitled);
        finish(&h);
    }
}
static void names(void)
{
    Host h;
    int r, kind;
    init(&h);
    CHECK(mm_document_name(&h.registry, &h.docs[0].node, &h.s) == 1);
    CHECK(h.kind == MM_DOC_NAME_UNTITLED && h.number == 1 && !strcmp(h.log, "CfE"));
    CHECK(mm_document_name(&h.registry, &h.docs[0].node, &h.s) == 1 && h.registry.untitled == 1);
    h.docs[0].file = 1;
    CHECK(mm_document_name(&h.registry, &h.docs[0].node, &h.s) == 1 && h.kind == MM_DOC_NAME_FILE &&
          h.registry.untitled == 1);
    h.clipboard = 0;
    reset(&h, 0, 0);
    CHECK(mm_document_name(&h.registry, &h.docs[0].node, &h.s) == 1 && h.kind == MM_DOC_NAME_CLIPBOARD &&
          !strcmp(h.log, "CE"));
    h.registry.untitled = 2147483647L;
    CHECK(mm_document_untitled(&h.registry, &h.docs[1].node) == (-2147483647L - 1));
    CHECK(mm_document_untitled(&h.registry, &h.docs[1].node) == (-2147483647L - 1));
    finish(&h);
    for (r = 0; r >= -2; --r)
    {
        init(&h);
        reset(&h, 'E', r);
        h.partial = 1;
        CHECK(mm_document_name(&h.registry, &h.docs[0].node, &h.s) == r);
        CHECK(h.docs[0].node.untitled == 1 && h.registry.untitled == 1 && h.kind == MM_DOC_NAME_UNTITLED);
        finish(&h);
        if (!r)
            continue;
        for (kind = 0; kind < 2; ++kind)
        {
            init(&h);
            reset(&h, kind ? 'f' : 'C', r);
            CHECK(mm_document_name(&h.registry, &h.docs[0].node, &h.s) == r && !h.registry.untitled &&
                  !strchr(h.log, 'E'));
            finish(&h);
        }
    }
}
static unsigned next(unsigned *r)
{
    *r = *r * 1664525UL + 1013904223UL;
    return *r;
}
static void model(void)
{
    Host h;
    int list[128], count = 0, ready = 0, op, id, i, at, expected;
    MMI32 found;
    unsigned rng = 4117, step;
    init(&h);
    for (step = 0; step < 4000; ++step)
    {
        reset(&h, 0, 0);
        op = (int)(next(&rng) % 5);
        id = (int)(next(&rng) % 16);
        if (count >= 120 && op == 0)
            op = 4;
        for (at = 0; at < count && list[at] != id; ++at)
            ;
        expected = at < count;
        if (op == 0)
        {
            CHECK(mm_document_views_add(&h.docs[0].views, &h.tokens[id], &h.s) == 1);
            list[count++] = id;
            ready = 1;
        }
        else if (op == 1)
        {
            mm_document_views_remove(&h.docs[0].views, &h.tokens[id], &h.s);
            if (expected)
            {
                for (i = at + 1; i < count; ++i)
                    list[i - 1] = list[i];
                --count;
            }
        }
        else if (op == 2)
        {
            CHECK(mm_document_views_first(&h.docs[0].views, &h.tokens[id], &h.s) == expected);
            if (expected)
            {
                for (i = at; i > 0; --i)
                    list[i] = list[i - 1];
                list[0] = id;
            }
        }
        else if (op == 3)
        {
            found = 77;
            CHECK(mm_document_views_find(&h.docs[0].views, &h.tokens[id], &found) == expected);
            CHECK(found == (expected ? at : 77));
        }
        else
        {
            CHECK(mm_document_views_dispose(&h.docs[0].views, &h.s) == 1);
            count = ready = 0;
        }
        CHECK(h.docs[0].views.count == (MMU32)count && h.docs[0].views.ready == ready);
        for (i = 0; i < count; ++i)
            CHECK(mm_document_views_get(&h.docs[0].views, (MMU32)i) == &h.tokens[list[i]]);
        CHECK(!mm_document_views_get(&h.docs[0].views, (MMU32)count));
        for (i = 0; i < 16; ++i)
            CHECK(h.tokens[i].refs == 1);
    }
    finish(&h);
}
typedef struct EditTest
{
    char calls[12];
    int count, empty, self, selection, paste_result, paste_command, refs;
} EditTest;

static void edit_event(EditTest *t, char event)
{
    t->calls[t->count++] = event;
    t->calls[t->count] = 0;
}

static int edit_copy(void *context, void **owned)
{
    EditTest *t = context;
    edit_event(t, owned ? 'C' : '?');
    if (owned && t->selection)
    {
        *owned = t;
        ++t->refs;
    }
    return t->selection;
}

static int edit_empty(void *context)
{
    EditTest *t = context;
    edit_event(t, 'E');
    return t->empty;
}

static int edit_self(void *context)
{
    EditTest *t = context;
    edit_event(t, 'S');
    return t->self;
}

static int edit_publish(void *context, void *document)
{
    EditTest *t = context;
    CHECK(document == t && t->refs == 1);
    edit_event(t, 'P');
    ++t->refs;
    return 1;
}

static int edit_release(void *context, void *document)
{
    EditTest *t = context;
    CHECK(document == t && t->refs == 2);
    edit_event(t, 'R');
    --t->refs;
    return 1;
}

static int edit_clear(void *context)
{
    edit_event(context, 'X');
    return 1;
}

static int edit_paste(void *context, int apply, int command)
{
    EditTest *t = context;
    edit_event(t, apply ? 'A' : 'Q');
    t->paste_command = command;
    return t->paste_result;
}

static void edit_commands(void)
{
    EditTest t;
    MMDocumentEditServices s = {0};
    s.context = &t;
    s.copy = edit_copy;
    s.clipboard_empty = edit_empty;
    s.clipboard_is_self = edit_self;
    s.publish = edit_publish;
    s.release = edit_release;
    s.clear = edit_clear;
    s.paste = edit_paste;

    memset(&t, 0, sizeof(t));
    CHECK(!mm_document_edit_enabled(MM_DOC_COMMAND_CUT, &s) && !strcmp(t.calls, "?"));
    t.count = 0;
    CHECK(mm_document_edit_clipboard(MM_DOC_COMMAND_CUT, &s) == 1 && !strcmp(t.calls, "C"));
    t.selection = 1;
    t.count = 0;
    CHECK(mm_document_edit_clipboard(MM_DOC_COMMAND_CUT, &s) == 1 && !strcmp(t.calls, "CPRX") && t.refs == 1);
    t.count = 0;
    CHECK(mm_document_edit_clipboard(MM_DOC_COMMAND_CLEAR, &s) == 1 && !strcmp(t.calls, "X"));

    t.empty = 1;
    t.count = 0;
    CHECK(!mm_document_edit_enabled(MM_DOC_COMMAND_PASTE, &s) && !strcmp(t.calls, "E"));
    t.empty = 0;
    t.self = 1;
    t.count = 0;
    CHECK(mm_document_edit_clipboard(MM_DOC_COMMAND_PASTE, &s) == 1 && !strcmp(t.calls, "ES"));
    t.self = 0;
    t.paste_result = 1;
    t.count = 0;
    CHECK(mm_document_edit_enabled(MM_DOC_COMMAND_PASTE_SPECIAL, &s) == 1 && !strcmp(t.calls, "ESQ"));
    CHECK(t.paste_command == MM_DOC_COMMAND_PASTE_SPECIAL);
    t.paste_result = 0;
    t.count = 0;
    CHECK(mm_document_edit_clipboard(MM_DOC_COMMAND_PASTE, &s) == 1 && !strcmp(t.calls, "ESA"));
    t.paste_result = -1;
    t.count = 0;
    CHECK(mm_document_edit_clipboard(MM_DOC_COMMAND_PASTE, &s) == -1 && !strcmp(t.calls, "ESA"));
}

typedef struct DisplayNode
{
    struct DisplayNode *parent;
    int active;
} DisplayNode;

typedef struct DisplayTest
{
    DisplayNode view, previous, parent, other_parent, mdi;
    char calls[24];
    int count, fail_at, creates, allow_register, allow_handler, in_mdi, with_previous, change_parent;
    int allow_init, allow_prepare, view_released, linked, document_released, handed_off;
    DisplayNode *activated;
} DisplayTest;

static int display_call(void *context, MMDocumentDisplayOperation op, MMDocumentDisplayRequest *q)
{
    static const char marks[] = "CrFMPRfhsxciAvunNd?";
    DisplayTest *test = context;
    DisplayNode *view = q->view;
    test->calls[test->count++] = marks[op];
    test->calls[test->count] = 0;
    if (test->count == test->fail_at)
        return -73;
    switch (op)
    {
    case MM_DISPLAY_SET_CREATING: test->creates = q->active; break;
    case MM_DISPLAY_REGISTER_VIEW: CHECK(test->creates); return test->allow_register;
    case MM_DISPLAY_FIND_ACTIVE: q->related = test->with_previous ? &test->previous : NULL; break;
    case MM_DISPLAY_FIND_MDI: q->related = test->in_mdi ? &test->mdi : NULL; break;
    case MM_DISPLAY_READ_PARENT: q->related = view->parent; break;
    case MM_DISPLAY_RAISE:
        if (test->change_parent)
        {
            if (view == &test->view)
                view->parent = &test->other_parent;
            else
                CHECK(view == &test->other_parent);
        }
        break;
    case MM_DISPLAY_MAKE_FIRST:
        CHECK(view == &test->view && !test->previous.active);
        break;
    case MM_DISPLAY_APPLY_ACTIVE:
        CHECK(view->active != q->active);
        break;
    case MM_DISPLAY_STORE_ACTIVE:
        view->active = q->active;
        break;
    case MM_DISPLAY_ADD_HANDLER: return test->allow_handler;
    case MM_DISPLAY_INIT_VIEW:
        CHECK(view == &test->view && !test->view_released);
        return test->allow_init;
    case MM_DISPLAY_ACTIVATE_VIEW:
        CHECK(q->active && !test->view_released);
        test->activated = view;
        break;
    case MM_DISPLAY_RELEASE_VIEW:
        CHECK(view == &test->view && !test->activated);
        test->view_released = 1;
        break;
    case MM_DISPLAY_UNLINK_VIEW:
        CHECK(view == &test->view && !test->document_released);
        test->linked = 0;
        break;
    case MM_DISPLAY_READ_ACTIVE:
        CHECK(!test->linked);
        q->active = view->active;
        break;
    case MM_DISPLAY_ACTIVATE_NEXT:
        CHECK(q->related == &test->mdi && !test->linked && !test->document_released);
        test->handed_off = 1;
        break;
    case MM_DISPLAY_RELEASE_DOCUMENT:
        CHECK(view == &test->view && !test->linked);
        test->document_released = 1;
        break;
    case MM_DISPLAY_IS_VIEW:
        return view == &test->view || view == &test->previous || view == &test->other_parent;
    default: break;
    }
    return 1;
}

static void display_setup(DisplayTest *test)
{
    memset(test, 0, sizeof(*test));
    test->allow_register = test->with_previous = test->in_mdi = test->change_parent = 1;
    test->allow_init = test->linked = 1;
    test->previous.active = 1;
    test->view.parent = &test->parent;
    test->parent.parent = test->other_parent.parent = &test->mdi;
}

static void display_lifecycle(void)
{
    static const char activation[] = "FhsMRPRPfhs";
    DisplayTest test;
    MMDocumentDisplayServices services;
    int i;
    services.context = &test;
    services.call = display_call;
    services.prepare = NULL;

    display_setup(&test);
    CHECK(mm_document_display_register(&test.view, &services) == 1 && !strcmp(test.calls, "CrC") && !test.creates);
    test.count = test.allow_register = 0;
    CHECK(!mm_document_display_register(&test.view, &services) && !strcmp(test.calls, "Cr") && test.creates);
    test.count = 0;
    test.fail_at = 2;
    CHECK(mm_document_display_register(&test.view, &services) == -73 && test.creates);

    display_setup(&test);
    CHECK(mm_document_display_activate(&test.view, 0, 0, &services) == 0 && test.count == 0);
    CHECK(mm_document_display_activate(&test.view, 0, 7, &services) == 1);
    CHECK(!strcmp(test.calls, activation) && !test.previous.active && test.view.active == 1);
    CHECK(test.view.parent == &test.other_parent);
    test.count = 0;
    CHECK(mm_document_display_activate(&test.view, 1, 0, &services) == 1 && !strcmp(test.calls, "hs"));
    CHECK(!test.view.active);

    for (i = 1; i <= (int)strlen(activation); ++i)
    {
        display_setup(&test);
        test.fail_at = i;
        CHECK(mm_document_display_activate(&test.view, 0, 1, &services) == -73);
        CHECK(test.count == i && !memcmp(test.calls, activation, i));
        CHECK(test.previous.active == (i <= 3) && !test.view.active);
    }
    display_setup(&test);
    test.with_previous = test.previous.active = test.in_mdi = 0;
    CHECK(mm_document_display_activate(&test.view, 0, 1, &services) == 1 && !strcmp(test.calls, "FMfhs"));
    test.count = 0;
    CHECK(mm_document_display_handlers(&test.view, 1, &services) == 1 && !strcmp(test.calls, "xc"));
    test.count = 0;
    CHECK(mm_document_display_handlers(&test.view, 0, &services) == 1 && !strcmp(test.calls, "x"));
    test.count = 0;
    test.fail_at = 1;
    CHECK(mm_document_display_handlers(&test.view, 1, &services) == -73 && !strcmp(test.calls, "x"));
}

static int display_prepare(void *context, void *view)
{
    DisplayTest *test = context;
    CHECK(view == &test->view && !test->activated && !test->view_released);
    test->calls[test->count++] = 'p';
    test->calls[test->count] = 0;
    if (test->count == test->fail_at)
        return -73;
    return test->allow_prepare;
}

static void display_factory_and_destroy(void)
{
    static const char teardown[] = "unMNd";
    DisplayTest test;
    MMDocumentDisplayServices services;
    int i;
    services.context = &test;
    services.call = display_call;
    services.prepare = NULL;

    display_setup(&test);
    CHECK(mm_document_display_create(NULL, &services) == 0 && test.count == 0);
    CHECK(mm_document_display_create(&test.view, &services) == 1 && !strcmp(test.calls, "iA"));
    CHECK(test.activated == &test.view && !test.view_released);

    display_setup(&test);
    test.allow_init = 0;
    CHECK(mm_document_display_create(&test.view, &services) == 0 && !strcmp(test.calls, "iv"));
    CHECK(!test.activated && test.view_released);
    for (i = 1; i <= 2; ++i)
    {
        display_setup(&test);
        test.fail_at = i;
        CHECK(mm_document_display_create(&test.view, &services) == -73);
        CHECK(test.count == i && !memcmp(test.calls, "iA", i) && !test.activated && !test.view_released);
    }
    display_setup(&test);
    test.allow_init = 0;
    test.fail_at = 2;
    CHECK(mm_document_display_create(&test.view, &services) == -73 && !strcmp(test.calls, "iv"));

    services.prepare = display_prepare;
    display_setup(&test);
    test.allow_prepare = 1;
    CHECK(mm_document_display_create(&test.view, &services) == 1 && !strcmp(test.calls, "ipA"));
    CHECK(test.activated == &test.view && !test.view_released);
    display_setup(&test);
    CHECK(mm_document_display_create(&test.view, &services) == 0 && !strcmp(test.calls, "ipv"));
    CHECK(!test.activated && test.view_released);
    display_setup(&test);
    test.allow_init = 0;
    CHECK(mm_document_display_create(&test.view, &services) == 0 && !strcmp(test.calls, "iv"));
    display_setup(&test);
    test.fail_at = 2;
    CHECK(mm_document_display_create(&test.view, &services) == -73 && !strcmp(test.calls, "ip"));
    CHECK(!test.activated && !test.view_released);

    display_setup(&test);
    test.view.active = 1;
    CHECK(mm_document_display_destroy(&test.view, &services) == 1 && !strcmp(test.calls, teardown));
    CHECK(!test.linked && test.handed_off && test.document_released);
    for (i = 1; i <= (int)strlen(teardown); ++i)
    {
        display_setup(&test);
        test.view.active = 1;
        test.fail_at = i;
        CHECK(mm_document_display_destroy(&test.view, &services) == -73);
        CHECK(test.count == i && !memcmp(test.calls, teardown, i));
        CHECK(test.linked == (i == 1) && test.handed_off == (i > 4) && !test.document_released);
    }

    display_setup(&test);
    CHECK(mm_document_display_destroy(&test.view, &services) == 1 && !strcmp(test.calls, "und"));
    CHECK(!test.handed_off && test.document_released);
    display_setup(&test);
    test.view.active = 1;
    test.in_mdi = 0;
    CHECK(mm_document_display_destroy(&test.view, &services) == 1 && !strcmp(test.calls, "unMd"));
    CHECK(!test.handed_off && test.document_released);
}

static void display_mdi_successor(void)
{
    MMGraphicsTree tree = {0};
    MMGraphicsTreeNode window = {0}, closing = {0}, container = {0}, first = {0}, second = {0};
    DisplayTest test;
    MMDocumentDisplayServices services;
    int i;
    services.context = &test;
    services.call = display_call;
    services.prepare = NULL;
    display_setup(&test);
    mm_graphics_tree_link(&tree, &window, &test.mdi, NULL, 0);
    mm_graphics_tree_link(&tree, &closing, &test.view, &window, 0);
    mm_graphics_tree_link(&tree, &container, &test.parent, &closing, 1);
    mm_graphics_tree_link(&tree, &first, &test.previous, &container, 0);
    mm_graphics_tree_link(&tree, &second, &test.other_parent, &container, 1);

    CHECK(mm_document_display_activate_next(&window, &test.view, &services) == 1);
    CHECK(!strcmp(test.calls, "????A") && test.activated == &test.previous);
    for (i = 1; i <= 5; ++i)
    {
        display_setup(&test);
        test.fail_at = i;
        CHECK(mm_document_display_activate_next(&window, &test.view, &services) == -73);
        CHECK(test.count == i && !memcmp(test.calls, "????A", i) && !test.activated);
    }
    display_setup(&test);
    window.freeing = 1;
    CHECK(mm_document_display_activate_next(&window, &test.view, &services) == 0 && test.count == 0);
    window.freeing = 0;
    CHECK(mm_graphics_tree_unlink(&tree, &first) == 1);
    CHECK(mm_graphics_tree_unlink(&tree, &second) == 1);
    CHECK(mm_document_display_activate_next(&window, &test.view, &services) == 0);
    CHECK(!strcmp(test.calls, "????") && !test.activated);
}

typedef struct MdiTest
{
    int document, window, display;
    char calls[16];
    int count, refuse_at, fail_at, with_window, is_mdi, with_display;
    int titled, attached, size_box, main_window, released, active, canceled, can_close;
} MdiTest;

static int mdi_call(void *context, MMDocumentMdiOperation op, MMDocumentMdiRequest *request)
{
    static const char marks[] = "ATWSMRFIDHVQC";
    MdiTest *test = context;
    CHECK(test->count < 15);
    test->calls[test->count++] = marks[op];
    test->calls[test->count] = 0;
    if (test->count == test->fail_at)
        return -48;
    if (test->count == test->refuse_at)
        return 0;
    if (op != MM_MDI_ALLOCATE && op != MM_MDI_FIND_ACTIVE)
        CHECK(request->window == &test->window && !test->released);
    switch (op)
    {
    case MM_MDI_ALLOCATE:
        CHECK(request->document == &test->document && !request->window);
        if (test->with_window)
            request->window = &test->window;
        break;
    case MM_MDI_GET_TITLE:
        CHECK(request->document == &test->document);
        test->titled = 1;
        break;
    case MM_MDI_ATTACH:
        CHECK(test->titled);
        test->attached = 1;
        break;
    case MM_MDI_ADD_SIZE_BOX:
        CHECK(test->attached);
        test->size_box = 1;
        break;
    case MM_MDI_ADD_MAIN_WINDOW:
        CHECK(test->size_box && request->document == &test->document);
        CHECK(!request->absolute.left && !request->absolute.top &&
              request->absolute.right == 1 && request->absolute.bottom == 1);
        CHECK(!request->relative.left && !request->relative.top &&
              request->relative.right == 65536 && request->relative.bottom == 65536);
        test->main_window = 1;
        break;
    case MM_MDI_RELEASE:
        test->released = 1;
        break;
    case MM_MDI_FIND_ACTIVE:
        if (test->with_window)
            request->window = &test->window;
        break;
    case MM_MDI_IS_WINDOW:
        return test->is_mdi;
    case MM_MDI_FIND_DISPLAY:
        if (test->with_display)
            request->display = &test->display;
        break;
    case MM_MDI_DISPLAY_IS_ACTIVE:
        CHECK(request->display == &test->display);
        return test->active;
    case MM_MDI_ACTIVATE_DISPLAY:
        CHECK(request->display == &test->display);
        test->active = request->active;
        break;
    case MM_MDI_QUERY_CLOSE:
        return test->can_close;
    case MM_MDI_CANCEL_CLOSE:
        test->canceled = 1;
        break;
    }
    return 1;
}

static void mdi_setup(MdiTest *test)
{
    memset(test, 0, sizeof(*test));
    test->with_window = test->is_mdi = test->with_display = test->can_close = 1;
}

static void mdi_factory(void)
{
    static const char steps[] = "ATWSM";
    MdiTest test;
    MMDocumentMdiServices services;
    void *window;
    int step;
    services.context = &test;
    services.call = mdi_call;

    mdi_setup(&test);
    CHECK(mm_document_mdi_create(&test.document, &window, &services) == 1);
    CHECK(window == &test.window && !strcmp(test.calls, steps));
    CHECK(test.attached && test.size_box && test.main_window && !test.released);
    mdi_setup(&test);
    test.with_window = 0;
    CHECK(mm_document_mdi_create(&test.document, &window, &services) == 0);
    CHECK(!window && !strcmp(test.calls, "A") && !test.released);
    for (step = 1; step <= 5; ++step)
    {
        mdi_setup(&test);
        test.refuse_at = step;
        CHECK(mm_document_mdi_create(&test.document, &window, &services) == 0);
        CHECK(!window && !memcmp(test.calls, steps, step) && test.released == (step != 1));
        CHECK(step == 1 ? test.count == 1 : test.count == step + 1 && test.calls[step] == 'R');

        mdi_setup(&test);
        test.fail_at = step;
        CHECK(mm_document_mdi_create(&test.document, &window, &services) == -48);
        CHECK(!window && test.count == step && !memcmp(test.calls, steps, step) && !test.released);
    }
    mdi_setup(&test);
    test.refuse_at = 5;
    test.fail_at = 6;
    CHECK(mm_document_mdi_create(&test.document, &window, &services) == -48);
    CHECK(!window && !strcmp(test.calls, "ATWSMR") && !test.released);
}

static void mdi_commands(void)
{
    MdiTest test;
    MMDocumentMdiServices services;
    void *window;
    services.context = &test;
    services.call = mdi_call;

    mdi_setup(&test);
    CHECK(mm_document_mdi_active(&window, &services) == 1);
    CHECK(window == &test.window && !strcmp(test.calls, "FI"));
    test.count = test.is_mdi = 0;
    CHECK(mm_document_mdi_active(&window, &services) == 0 && !window && !strcmp(test.calls, "FI"));
    test.count = test.with_window = 0;
    CHECK(mm_document_mdi_active(&window, &services) == 0 && !window && !strcmp(test.calls, "F"));

    mdi_setup(&test);
    test.with_display = 0;
    CHECK(mm_document_mdi_activate(&test.window, 1, &services) == 0 && !strcmp(test.calls, "D") && !test.active);
    test.count = 0;
    test.with_display = 1;
    CHECK(mm_document_mdi_activate(&test.window, 0, &services) == 0 && !strcmp(test.calls, "DH"));
    test.count = 0;
    CHECK(mm_document_mdi_activate(&test.window, 7, &services) == 1 && !strcmp(test.calls, "DHV") && test.active == 1);
    test.count = 0;
    CHECK(mm_document_mdi_activate(&test.window, 0, &services) == 1 && !strcmp(test.calls, "DHV") && !test.active);

    mdi_setup(&test);
    test.can_close = 0;
    CHECK(mm_document_mdi_close(&test.window, &services) == 1 && !strcmp(test.calls, "QC"));
    CHECK(test.canceled && !test.released);
    mdi_setup(&test);
    CHECK(mm_document_mdi_close(&test.window, &services) == 1 && !strcmp(test.calls, "QR"));
    CHECK(!test.canceled && test.released);
    mdi_setup(&test);
    test.fail_at = 1;
    CHECK(mm_document_mdi_close(&test.window, &services) == -48 && !strcmp(test.calls, "Q"));
    CHECK(!test.canceled && !test.released);
}

int main(void)
{
    storage();
    presentation();
    names();
    model();
    edit_commands();
    display_lifecycle();
    display_factory_and_destroy();
    display_mdi_successor();
    mdi_factory();
    mdi_commands();
    puts("document views, display activation and edit command tests passed");
    return 0;
}
