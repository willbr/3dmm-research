#include "mm/scene_selection.h"
#include "mm/movie_edit.h"
#include "mm/movie_save.h"
#include "mm/actor_owner.h"
#include "scene_member_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "scene selection: %d\n", __LINE__);                                                        \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
typedef struct Host Host;
typedef struct Object
{
    int id, selected, visible;
    unsigned short name[256];
    MMI32 length;
    MMActorPoint position;
    MMActorOwner owner;
    MMTextBoxRuntime caption;
    Host *host;
    int refs;
} Object;
struct Host
{
    MMSceneOwner owner;
    MMMovieSaveState save_state;
    SceneMemberMemory members;
    Object objects[5];
    void *actor_at_invalidate, *actor_at_menu, *text_at_invalidate, *text_at_notice;
    int mode;
    int trace[256], trace_count;
    Object *pick, *cover;
    int undo_releases, undo_creates, undo_clears, undo_errors;
};
static void event(Host *h, int code)
{
    CHECK(h->trace_count < 256);
    h->trace[h->trace_count++] = code;
}
static int mode(void *p)
{
    return ((Host *)p)->mode;
}
static void hilite(void *p, void *object, int value)
{
    Object *o = (Object *)object;
    CHECK(o);
    o->selected = value;
    event((Host *)p, (value ? 100 : 200) + o->id);
}
static int text_selected(void *p, void *o)
{
    (void)p;
    return ((Object *)o)->caption.selected;
}
static void select_text(void *p, void *o, int value)
{
    Object *object = (Object *)o;
    object->caption.selected = value;
    event((Host *)p, (value ? 300 : 400) + object->id);
}
static int caption_call(void *p, MMTextBoxOperation op, MMTextBoxRequest *request)
{
    Object *caption = p;
    switch (op)
    {
    case MM_TBOX_VIEW_COUNT: request->value = 1; break;
    case MM_TBOX_VIEW: request->object = caption; break;
    case MM_TBOX_ACTIVATE:
        CHECK(request->object == caption && request->value == caption->caption.selected);
        event(caption->host, (request->value ? 300 : 400) + caption->id);
        break;
    case MM_TBOX_INVALIDATE: CHECK(request->object == caption); break;
    default: CHECK(0);
    }
    return 1;
}
static int with_caption(void *p, MMTextBoxRuntimeApply apply, void *context)
{
    Object *caption = p;
    MMTextBoxRuntimeServices services = {0};
    services.context = caption;
    services.call = caption_call;
    return apply(context, NULL, &caption->caption, &services);
}
static void invalidate(void *p)
{
    Host *h = (Host *)p;
    h->actor_at_invalidate = h->owner.selected_actor;
    h->text_at_invalidate = h->owner.selected_text;
    event(h, 50);
}
static void menu(void *p)
{
    Host *h = (Host *)p;
    h->actor_at_menu = h->owner.selected_actor;
    event(h, 51);
}
static void notice(void *p)
{
    Host *h = (Host *)p;
    h->text_at_notice = h->owner.selected_text;
    event(h, 52);
}
static void name(void *p, void *o, MMMovieTitle *out)
{
    Object *object = (Object *)o;
    (void)p;
    CHECK(mm_movie_title_init(out, 2) && mm_movie_title_set(out, object->name, object->length));
}
static int position(void *p, void *o, MMActorPoint *out)
{
    Object *object = (Object *)o;
    (void)p;
    if (!object->visible)
        return 0;
    *out = object->position;
    return 1;
}
static MMSceneSelectionServices init(Host *h, int view)
{
    MMSceneSelectionServices s;
    int i;
    memset(h, 0, sizeof(*h));
    memset(&s, 0, sizeof(s));
    init_scene_members(&h->owner, &h->members);
    mm_scene_owner_set_movie(&h->owner, h, &h->save_state);
    h->mode = view;
    for (i = 0; i < 5; ++i)
    {
        h->objects[i].id = i + 1;
        h->objects[i].host = h;
    }
    s.context = h;
    s.owner = &h->owner;
    s.view_mode = mode;
    s.hilite = hilite;
    s.text_selected = text_selected;
    s.select_text = select_text;
    s.invalidate = invalidate;
    s.action_menu = menu;
    s.text_notice = notice;
    s.name = name;
    s.visible_position = position;
    return s;
}
static void trace(Host *h, const int *expected, int n)
{
    CHECK(h->trace_count == n);
    CHECK(!memcmp(h->trace, expected, n * sizeof(*expected)));
    h->trace_count = 0;
}
static void named(Object *o, const char *text)
{
    MMI32 i;
    o->length = (MMI32)strlen(text);
    CHECK(o->length <= 255);
    for (i = 0; i < o->length; ++i)
        o->name[i] = (unsigned char)text[i];
}

typedef struct TagEdit
{
    Host *host;
    MMActorRenameGroup undo;
    int fail_create, fail_rename, fail_commit, dirty_at_release;
    char order[16];
    size_t used;
} TagEdit;

static void tag_event(TagEdit *edit, char code)
{
    CHECK(edit->used + 1 < sizeof(edit->order));
    edit->order[edit->used++] = code;
    edit->order[edit->used] = 0;
}

static MMActorRenameGroup *create_tag_undo(void *p, void **handle)
{
    TagEdit *edit = (TagEdit *)p;
    tag_event(edit, 'A');
    if (edit->fail_create)
        return NULL;
    *handle = &edit->undo;
    CHECK(mm_actor_rename_group_init(&edit->undo, 2, 0, NULL, 0));
    return &edit->undo;
}

static MMI32 tag_actor_id(void *p, void *actor)
{
    (void)p;
    return ((Object *)actor)->id;
}

static int rename_for_tag(void *p, MMI32 id, const void *text, MMU32 count)
{
    TagEdit *edit = (TagEdit *)p;
    Object *actor;
    CHECK(id > 0 && id <= 5 && count <= MM_STRING_MAX);
    actor = edit->host->objects + id - 1;
    tag_event(edit, 'R');
    if (id == edit->fail_rename)
        return 0;
    memcpy(actor->name, text, count * sizeof(actor->name[0]));
    actor->length = count;
    return 1;
}

static int commit_tag_undo(void *p, void *handle)
{
    TagEdit *edit = (TagEdit *)p;
    CHECK(handle == &edit->undo && edit->undo.names.count);
    tag_event(edit, 'U');
    return !edit->fail_commit;
}

static void release_tag_undo(void *p, void *handle)
{
    TagEdit *edit = (TagEdit *)p;
    CHECK(handle == &edit->undo);
    mm_actor_rename_group_dispose(&edit->undo);
    edit->dirty_at_release = mm_movie_save_dirty(&edit->host->save_state);
    tag_event(edit, 'L');
}

static void clear_tag_undo(void *p) { tag_event((TagEdit *)p, 'C'); }
static void tag_error(void *p) { tag_event((TagEdit *)p, 'E'); }

static void check_name(const Object *actor, const char *expected)
{
    Object copy;
    named(&copy, expected);
    CHECK(actor->length == copy.length);
    CHECK(!memcmp(actor->name, copy.name, copy.length * sizeof(copy.name[0])));
}

static MMSceneTagEditServices tag_edit_services(TagEdit *edit)
{
    MMSceneTagEditServices services = {0};
    services.context = edit;
    services.create_undo = create_tag_undo;
    services.actor_id = tag_actor_id;
    services.rename = rename_for_tag;
    services.commit_undo = commit_tag_undo;
    services.release_undo = release_tag_undo;
    services.clear_undo = clear_tag_undo;
    services.not_undoable = tag_error;
    return services;
}

static void test_tag_edit(void)
{
    static const char *order[] = {"ARRUL", "AE", "ARRLCE", "ARRUECL", "ARLCE"};
    Host h;
    TagEdit edit;
    MMSceneSelectionServices s;
    MMSceneTagEditServices services = tag_edit_services(&edit);
    int mode;
    char full[256];
    memset(full, 'a', sizeof(full) - 1);
    full[sizeof(full) - 1] = 0;
    for (mode = 0; mode < 5; ++mode)
    {
        s = init(&h, 0);
        memset(&edit, 0, sizeof(edit));
        edit.host = &h;
        edit.fail_create = mode == 1;
        edit.fail_rename = mode == 2 ? 2 : 0;
        edit.fail_commit = mode == 3;
        mm_scene_selection_edit_tags(0, &s, &services);
        CHECK(!edit.used && !mm_movie_save_dirty(&h.save_state));
        named(h.objects, "First #2147483648x");
        named(h.objects + 1, mode == 4 ? full : "Second");
        /* This actor is in the scene outside the selection. Adjacent tags,
         * leading zeros and a decimal carry across the signed 32-bit limit. */
        named(h.objects + 2, "Other #00009#2147483647!");
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects + 2));
        h.owner.selected_actor = h.objects;
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, h.objects + 1));
        mm_scene_selection_edit_tags(0, &s, &services);
        CHECK(!strcmp(edit.order, order[mode]));
        CHECK(!edit.dirty_at_release && h.save_state.autosaveDirty == (mode == 0 || mode == 3));
        check_name(h.objects, mode == 1 ? "First #2147483648x" : "First #2147483648x #2147483648");
        check_name(h.objects + 1, mode == 0 || mode == 3 ? "Second #2147483648" :
                                  mode == 4 ? full : "Second");
    }

    s = init(&h, 0);
    memset(&edit, 0, sizeof(edit));
    edit.host = &h;
    h.owner.selected_actor = h.objects;
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, h.objects + 1));
    named(h.objects, "Caption #first  #LAST_2");
    named(h.objects + 1, "Leave #this?");
    mm_scene_selection_edit_tags(1, &s, &services);
    CHECK(!strcmp(edit.order, "ARUL") && !edit.dirty_at_release && h.save_state.autosaveDirty);
    check_name(h.objects, "Caption #first ");
    check_name(h.objects + 1, "Leave #this?");
    edit.used = 0;
    mm_movie_save_mark_edit(&h.save_state, 0);
    mm_scene_selection_edit_tags(1, &s, &services);
    CHECK(!strcmp(edit.order, "AL") && !mm_movie_save_dirty(&h.save_state));
}

typedef struct KeyProbe
{
    MMSceneSelectionServices selection;
    void *warped_actor;
    int scene_status, warp_status, lookups, marks;
} KeyProbe;

static int key_selection(void *p, MMSceneSelectionServices *selection)
{
    KeyProbe *probe = p;
    ++probe->lookups;
    if (probe->scene_status > 0)
        *selection = probe->selection;
    return probe->scene_status;
}

static int key_warp(void *p, void *actor)
{
    KeyProbe *probe = p;
    probe->warped_actor = actor;
    event(probe->selection.context, 53);
    return probe->warp_status;
}

static int key_mark_world(void *p)
{
    KeyProbe *probe = p;
    ++probe->marks;
    event(probe->selection.context, 54);
    return 1;
}

static void test_view_key(void)
{
    Host h;
    TagEdit edit = {0};
    MMMovieViewState view = {0};
    KeyProbe probe = {0};
    MMSceneTagEditServices edits = tag_edit_services(&edit);
    MMMovieKeyServices services;
    const unsigned command = MM_MOVIE_KEY_COMMAND;
    const unsigned shifted = command | MM_MOVIE_KEY_SHIFT;
    int i;
    services.context = &probe;
    services.tag_edits = &edits;
    services.selection = key_selection;
    services.warp_to_actor = key_warp;
    services.mark_world = key_mark_world;
    probe.selection = init(&h, 0);
    probe.scene_status = probe.warp_status = 1;
    edit.host = &h;
    named(h.objects, "Alpha #1");
    named(h.objects + 1, "Beta #1");
    named(h.objects + 2, "Gamma #10");
    for (i = 0; i < 3; ++i)
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects + i));

    CHECK(!mm_movie_view_key(&view, 'A', 0, &services));
    CHECK(!mm_movie_view_key(&view, '0', command, &services) && !probe.lookups);
    h.members.fail_at = h.members.attempts + 2;
    CHECK(mm_movie_view_key(&view, 'A', command, &services) == 1 && !probe.marks);
    CHECK(mm_scene_selection_count(&probe.selection) == 2);
    h.members.fail_at = 0;
    CHECK(mm_movie_view_key(&view, 'A', shifted, &services) == 1 && probe.marks == 1);
    CHECK(mm_scene_selection_count(&probe.selection) == 3 && h.trace[h.trace_count - 1] == 54);

    CHECK(mm_movie_view_key(&view, 'G', command, &services) == 1 && probe.marks == 1);
    check_name(h.objects, "Alpha #1 #11");
    check_name(h.objects + 1, "Beta #1 #11");
    check_name(h.objects + 2, "Gamma #10 #11");
    CHECK(!strcmp(edit.order, "ARRRUL") && h.save_state.autosaveDirty && !edit.dirty_at_release);
    edit.used = 0;
    mm_movie_save_mark_edit(&h.save_state, 0);
    CHECK(mm_movie_view_key(&view, 'G', shifted, &services) == 1 && probe.marks == 1);
    check_name(h.objects, "Alpha #1");
    check_name(h.objects + 1, "Beta #1");
    check_name(h.objects + 2, "Gamma #10");
    CHECK(!strcmp(edit.order, "ARRRUL") && h.save_state.autosaveDirty && !edit.dirty_at_release);

    CHECK(mm_movie_view_key(&view, '1', shifted, &services) == 1 && probe.marks == 2);
    CHECK(mm_scene_selection_count(&probe.selection) == 2 && probe.warped_actor == h.objects);
    CHECK(h.trace[h.trace_count - 2] == 53 && h.trace[h.trace_count - 1] == 54);
    probe.warp_status = -91;
    CHECK(mm_movie_view_key(&view, '1', command, &services) == -91 && probe.marks == 2);
    CHECK(mm_scene_selection_count(&probe.selection) == 2);
    probe.warped_actor = NULL;
    CHECK(mm_movie_view_key(&view, '9', command, &services) == 1 && probe.marks == 2);
    CHECK(!mm_scene_selection_count(&probe.selection) && !probe.warped_actor);

    view.text_mode = h.mode = 1;
    h.owner.selected_actor = h.objects;
    h.owner.selected_text = h.objects + 4;
    probe.lookups = 0;
    CHECK(!mm_movie_view_key(&view, 'A', command, &services));
    CHECK(!mm_movie_view_key(&view, 'G', shifted, &services));
    CHECK(!mm_movie_view_key(&view, '1', command, &services) && !probe.lookups);
    CHECK(mm_movie_view_key(&view, MM_MOVIE_KEY_ESCAPE, 0, &services) == 1 && probe.marks == 3);
    CHECK(!h.owner.selected_actor && h.owner.selected_text == h.objects + 4);
    probe.scene_status = 0;
    CHECK(mm_movie_view_key(&view, MM_MOVIE_KEY_ESCAPE, 0, &services) == 1 && probe.marks == 3);
    probe.scene_status = -92;
    CHECK(mm_movie_view_key(&view, MM_MOVIE_KEY_ESCAPE, 0, &services) == -92 && probe.marks == 3);
}
static void test_views(MMTextBoxRuntimeScope with_runtime)
{
    Host h;
    MMSceneSelectionServices s;
    int view;
    const int actor_trace[] = {201, 202, 103, 404, 50, 51};
    const int quiet_trace[] = {50, 51};
    const int text_trace[] = {50, 201, 51, 202, 404, 305, 52};
    const int early_trace[] = {50, 201, 51};
    const int text_quiet[] = {50, 52};
    for (view = -1; view <= 1; ++view)
    {
        s = init(&h, view);
        s.with_caption = with_runtime;
        h.owner.selected_actor = h.objects;
        h.owner.selected_text = h.objects + 3;
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, h.objects + 1));
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, NULL));
        h.objects[0].selected = h.objects[1].selected = h.objects[3].caption.selected = 1;
        mm_scene_select_actor(h.objects + 2, &s);
        CHECK(h.owner.selected_actor == h.objects + 2 && h.owner.selected_text == h.objects + 3);
        CHECK(h.actor_at_invalidate == h.objects && h.actor_at_menu == h.objects + 2);
        if (view == 0)
        {
            trace(&h, actor_trace, 6);
            CHECK(mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 0 && !h.objects[3].caption.selected);
        }
        else
        {
            trace(&h, quiet_trace, 2);
            CHECK(mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 2 && h.objects[3].caption.selected);
        }
        s = init(&h, view);
        s.with_caption = with_runtime;
        h.owner.selected_actor = h.objects;
        h.owner.selected_text = h.objects + 3;
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, h.objects + 1));
        h.objects[3].caption.selected = 1;
        mm_scene_select_text(h.objects + 4, &s);
        CHECK(h.owner.selected_text == h.objects + 4 && h.owner.selected_actor == h.objects);
        CHECK(h.text_at_invalidate == h.objects + 3 && h.text_at_notice == h.objects + 4);
        if (view == 1)
        {
            trace(&h, text_trace, 7);
            CHECK(mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 0 && !h.objects[3].caption.selected &&
                  h.objects[4].caption.selected);
            mm_scene_select_text(h.objects + 4, &s);
            trace(&h, early_trace, 3);
            h.objects[4].caption.selected = 0;
            mm_scene_select_text(h.objects + 4, &s);
            CHECK(h.objects[4].caption.selected && h.trace[h.trace_count - 1] == 52);
            h.trace_count = 0;
            h.owner.selected_text = NULL;
            mm_scene_select_text(NULL, &s);
            trace(&h, early_trace, 3);
        }
        else
            trace(&h, text_quiet, 2);
    }
}
static void test_toggle(void)
{
    Host h;
    MMSceneSelectionServices s = init(&h, 0);
    const int first[] = {101, 50, 51};
    const int second[] = {102, 50, 51};
    const int promote[] = {201, 50, 51};
    const int remove[] = {203, 50, 51};
    CHECK(!mm_scene_selection_contains(NULL, &s));
    CHECK(!mm_scene_selection_at(0, &s));
    CHECK(mm_scene_selection_toggle(h.objects, &s));
    trace(&h, first, 3);
    CHECK(mm_scene_selection_toggle(h.objects + 1, &s));
    trace(&h, second, 3);
    CHECK(mm_scene_selection_toggle(h.objects + 2, &s));
    h.trace_count = 0;
    CHECK(mm_scene_selection_count(&s) == 3);
    CHECK(mm_scene_selection_at(0, &s) == h.objects && mm_scene_selection_at(2, &s) == h.objects + 2);
    CHECK(!mm_scene_selection_at(-1, &s) && !mm_scene_selection_at(3, &s));
    CHECK(mm_scene_selection_toggle(h.objects, &s));
    trace(&h, promote, 3);
    CHECK(h.actor_at_invalidate == h.objects + 1 && h.actor_at_menu == h.objects + 1);
    CHECK(h.owner.selected_actor == h.objects + 1 && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 1);
    CHECK(mm_scene_selection_toggle(h.objects + 2, &s));
    trace(&h, remove, 3);
    CHECK(mm_scene_selection_toggle(h.objects + 1, &s));
    CHECK(!h.owner.selected_actor && mm_scene_selection_count(&s) == 0);
    s = init(&h, -1);
    h.owner.selected_actor = h.objects;
    h.members.fail_at = 1;
    CHECK(!mm_scene_selection_toggle(h.objects + 1, &s));
    CHECK(h.owner.selected_actor == h.objects && !mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) && !h.trace_count);
    h.members.fail_at = 0;
    CHECK(mm_scene_selection_toggle(h.objects + 1, &s));
    CHECK(!h.objects[1].selected);
    mm_scene_select_actor(NULL, &s);
    CHECK(!mm_scene_selection_count(&s) && mm_scene_selection_contains(h.objects + 1, &s));
    CHECK(mm_scene_selection_toggle(h.objects + 1, &s));
    CHECK(!h.owner.selected_actor && !mm_scene_member_count(&h.owner, MM_SCENE_SELECTION));
}
static void test_bulk(void)
{
    Host h;
    MMSceneSelectionServices s;
    int i;
    s = init(&h, 0);
    CHECK(mm_scene_selection_all(&s) && !h.owner.selected_actor);
    h.trace_count = 0;
    for (i = 0; i < 3; ++i)
        CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects + i));
    h.members.fail_at = h.members.attempts + 2;
    CHECK(!mm_scene_selection_all(&s));
    CHECK(h.owner.selected_actor == h.objects && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 1 &&
          mm_scene_member_at(&h.owner, MM_SCENE_SELECTION, 0) == h.objects + 1);
    h.trace_count = 0;
    h.members.fail_at = 0;
    CHECK(mm_scene_selection_all(&s) && mm_scene_selection_count(&s) == 3);
    h.trace_count = 0;
    named(h.objects, "Alpha #TEAM! #two");
    named(h.objects + 1, "Beta #teamwork #Two");
    named(h.objects + 2, "Gamma #team");
    CHECK(mm_scene_selection_tag("TeAm", 4, 0, &s));
    CHECK(h.owner.selected_actor == h.objects && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 1 &&
          mm_scene_member_at(&h.owner, MM_SCENE_SELECTION, 0) == h.objects + 2);
    h.trace_count = 0;
    CHECK(mm_scene_selection_shared(h.objects, &s) && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 2);
    h.trace_count = 0;
    mm_scene_member_replace(&h.owner, MM_SCENE_ACTORS, 1, NULL);
    CHECK(mm_scene_selection_tag("two", 3, 0, &s) && h.owner.selected_actor == h.objects &&
          mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 0);
    h.trace_count = 0;
    CHECK(mm_scene_selection_tag("", 0, 0, &s) && !h.owner.selected_actor);
    h.trace_count = 0;
    CHECK(mm_scene_selection_tag("teamwork-longer-than-any-name", 28, 0, &s) && !h.owner.selected_actor);
    h.trace_count = 0;
    named(h.objects, "no tags ## !");
    CHECK(mm_scene_selection_shared(h.objects, &s) && h.owner.selected_actor == h.objects &&
          !mm_scene_member_count(&h.owner, MM_SCENE_SELECTION));
    h.trace_count = 0;
    mm_scene_member_replace(&h.owner, MM_SCENE_ACTORS, 1, h.objects + 1);
    named(h.objects, "#ab");
    named(h.objects + 1, "#AB_more");
    named(h.objects + 2, "#ab#two");
    CHECK(mm_scene_selection_shared(h.objects, &s) && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 1 &&
          mm_scene_member_at(&h.owner, MM_SCENE_SELECTION, 0) == h.objects + 2);
    h.trace_count = 0;
    {
        const unsigned short tag[] = {'T', 'W', 'O'};
        CHECK(mm_scene_selection_tag(tag, 3, 1, &s) && h.owner.selected_actor == h.objects + 2);
    }
    h.trace_count = 0;
    /* Native sharing truncates a long seed token before looking for a whole token. */
    for (i = 0; i < 65; ++i)
        h.objects[0].name[i] = i ? 'x' : '#';
    h.objects[0].length = 65;
    memcpy(h.objects[1].name, h.objects[0].name, 64 * sizeof(unsigned short));
    h.objects[1].length = 64;
    CHECK(mm_scene_selection_shared(h.objects, &s) && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 1 &&
          mm_scene_member_at(&h.owner, MM_SCENE_SELECTION, 0) == h.objects + 1);
    h.trace_count = 0;
    named(h.objects, "#x");
    named(h.objects + 1, "#x");
    named(h.objects + 2, "#x");
    mm_scene_member_clear(&h.owner, MM_SCENE_SELECTION);
    CHECK(mm_storage_dispose(&h.owner.members[MM_SCENE_SELECTION].storage) == MM_STORAGE_OK);
    h.members.fail_at = h.members.attempts + 2;
    CHECK(!mm_scene_selection_shared(h.objects, &s) && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 1);
    h.trace_count = 0;
    CHECK(!mm_scene_selection_tag("x", 1, 0, &s) && mm_scene_member_count(&h.owner, MM_SCENE_SELECTION) == 1);
}
static void test_centroid(void)
{
    Host h;
    MMSceneSelectionServices s = init(&h, -1);
    MMActorPoint out = {11, 23, 47};
    CHECK(!mm_scene_selection_centroid(&out, &s) && out.dxr == 11 && out.dyr == 23 && out.dzr == 47);
    h.owner.selected_actor = h.objects;
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, h.objects + 1));
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, NULL));
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_SELECTION, h.objects + 2));
    CHECK(!mm_scene_selection_centroid(&out, &s) && out.dxr == 11);
    h.objects[0].visible = h.objects[2].visible = 1;
    h.objects[0].position.dxr = 65537;
    h.objects[2].position.dxr = 131072;
    h.objects[0].position.dyr = -65537;
    h.objects[2].position.dyr = -131072;
    CHECK(mm_scene_selection_centroid(&out, &s) && out.dxr == 98304 && out.dyr == -98304 && out.dzr == 0);
    h.objects[0].position.dxr = h.objects[2].position.dxr = 2147483647;
    CHECK(mm_scene_selection_centroid(&out, &s) && out.dxr == -1);
}
static void test_tag_units(void)
{
    Host h;
    MMSceneSelectionServices s = init(&h, 0);
    const unsigned char byte_tag[] = {0xe9};
    const unsigned short wide_tag[] = {0x1234};
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects));
    h.objects[0].name[0] = '#';
    h.objects[0].name[1] = 0xe9;
    h.objects[0].length = 2;
    CHECK(mm_scene_selection_tag(byte_tag, 1, 0, &s) && h.owner.selected_actor == h.objects);
    h.trace_count = 0;
    h.objects[0].name[1] = 0x1234;
    CHECK(mm_scene_selection_tag(wide_tag, 1, 1, &s) && h.owner.selected_actor == h.objects);
    h.trace_count = 0;
    /* Query matching does not impose the shared-tag parser's ASCII grammar. */
    named(h.objects, "#a-b!");
    CHECK(mm_scene_selection_tag("a-b", 3, 0, &s) && h.owner.selected_actor == h.objects);
}
static MMActorOwner *pointer_owner(void *p, void *actor)
{
    (void)p;
    return &((Object *)actor)->owner;
}

static void pointer_retain(void *p, void *actor) { (void)p; ++((Object *)actor)->refs; }
static void pointer_release(void *p, void *actor) { (void)p; CHECK(((Object *)actor)->refs-- > 0); }

static void *pointer_pick(void *p, MMI32 x, MMI32 y, MMI32 *part)
{
    Host *h = p;
    (void)x;
    (void)y;
    event(h, 60);
    if (h->pick)
        *part = 4;
    return h->pick;
}

static int pointer_covers(void *p, void *actor, MMI32 x, MMI32 y, MMI32 *part)
{
    Host *h = p;
    (void)x;
    (void)y;
    event(h, 61);
    if (actor != h->cover)
        return 0;
    *part = 8;
    return 1;
}

static void pointer_clicked(void *p, void *actor) { event(p, 70 + ((Object *)actor)->id); }
static void pointer_dirty(void *p) { event(p, 62); }
static void pointer_views(void *p) { event(p, 63); }

static struct MMActorUndoState *pointer_undo_new(void *p, void **handle)
{
    Host *h = p;
    (void)handle;
    CHECK(h->owner.selected_actor == h->objects + 1 && h->undo_releases == 1);
    ++h->undo_creates;
    return NULL;
}

static void pointer_undo_release(void *p, void *handle)
{
    Host *h = p;
    CHECK(handle == h);
    ++h->undo_releases;
}

static void pointer_undo_clear(void *p) { ++((Host *)p)->undo_clears; }
static void pointer_undo_error(void *p) { ++((Host *)p)->undo_errors; }

static void test_actor_pointer(void)
{
    Host h;
    MMSceneSelectionServices s = init(&h, 0);
    MMSceneSelectionServices other = s;
    MMSceneOwner other_owner = {0};
    MMSceneActorPointer pointer = {0};
    MMSceneActorPointerInput in = {10, 20, MM_SCENE_POINTER_TRANSFORM, 0};
    MMSceneActorPointerView view = {NULL, pointer_pick, pointer_covers, pointer_clicked, pointer_dirty, pointer_views};
    MMActorOwnerServices actors = {0};
    MMActorDragUndoServices undo = {0};
    MMActorDragUndo pending = {0};
    MMI32 part = 0;
    view.context = &h;
    actors.owner = pointer_owner;
    actors.retain = pointer_retain;
    actors.release = pointer_release;
    undo.context = &h;
    undo.create_actor = pointer_undo_new;
    undo.release = pointer_undo_release;
    undo.clear = pointer_undo_clear;
    undo.not_undoable = pointer_undo_error;
    other.owner = &other_owner;
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects));
    CHECK(mm_scene_member_append(&h.owner, MM_SCENE_ACTORS, h.objects + 1));
    h.owner.selected_actor = h.cover = h.objects;
    h.pick = h.objects + 1;
    h.pick->owner.track.events = mm_actor_events_create(NULL, 0, 0);
    CHECK(h.pick->owner.track.events);
    h.objects[0].owner.runtime.time_frozen = 1;
    CHECK(mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view) == h.objects);
    CHECK(part == 8 && !h.objects[0].owner.runtime.time_frozen && !pointer.target);
    CHECK(h.trace[0] == 60 && h.trace[1] == 61 && h.trace[2] == 71 && h.trace[h.trace_count - 1] == 62);
    h.cover = NULL;
    in.tool = MM_SCENE_POINTER_DEFAULT;
    CHECK(mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view) == h.objects && part == 4);
    in.tool = MM_SCENE_POINTER_TRANSFORM;
    in.shift = 1;
    CHECK(mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view) == h.objects);
    CHECK(pointer.target == h.pick && h.pick->refs == 1 && mm_scene_selection_count(&s) == 1);
    in.x = 13;
    in.y = 17;
    CHECK(mm_scene_actor_pointer_drag(&pointer, &in, &pending, &s, &actors, &undo));
    CHECK(mm_scene_actor_pointer_up(&pointer, in.x, in.y, &s, &actors, &view));
    CHECK(mm_scene_selection_count(&s) == 2 && !pointer.target && !h.pick->refs);
    CHECK(h.trace[h.trace_count - 2] == 62 && h.trace[h.trace_count - 1] == 63);

    in.shift = 0;
    h.trace_count = 0;
    CHECK(mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view) == h.objects);
    CHECK(h.trace_count == 2 && h.trace[0] == 60 && h.trace[1] == 62 && mm_scene_selection_count(&s) == 2);
    in.shift = 1;
    mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view);
    pending.single = &h;
    in.x += 4;
    CHECK(!mm_scene_actor_pointer_drag(&pointer, &in, &pending, &s, &actors, &undo));
    CHECK(pending.single == &h && !h.undo_releases && mm_scene_selection_count(&s) == 2);

    CHECK(mm_scene_selection_toggle(h.pick, &s));
    mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view);
    in.x += 4;
    CHECK(!mm_scene_actor_pointer_drag(&pointer, &in, &pending, &s, &actors, &undo));
    CHECK(!pending.single && h.undo_releases == 1 && h.undo_creates == 1 && h.undo_clears == 1 && h.undo_errors == 1);
    CHECK(h.owner.selected_actor == h.pick && mm_scene_selection_count(&s) == 1 && !h.pick->refs);

    mm_scene_select_actor(h.objects, &s);
    mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view);
    CHECK(!mm_scene_actor_pointer_up(&pointer, in.x, in.y, &other, &actors, &view) && !h.pick->refs);
    CHECK(h.owner.selected_actor == h.objects && mm_scene_selection_count(&s) == 1);
    mm_scene_actor_pointer_down(&pointer, &in, &part, &s, &actors, &view);
    mm_scene_member_remove(&h.owner, MM_SCENE_ACTORS, 1);
    in.x += 4;
    CHECK(mm_scene_actor_pointer_drag(&pointer, &in, &pending, &s, &actors, &undo));
    CHECK(pointer.cancelled && !pointer.target && !h.pick->refs);
    CHECK(mm_scene_actor_pointer_drag(&pointer, &in, &pending, &s, &actors, &undo));
    CHECK(!mm_scene_actor_pointer_up(&pointer, in.x, in.y, NULL, &actors, &view) && !pointer.cancelled);
    CHECK(h.owner.selected_actor == h.objects && mm_scene_selection_count(&s) == 1);
    mm_actor_track_dispose(&h.pick->owner.track, NULL);
}

int main(void)
{
    test_views(NULL);
    test_views(with_caption);
    test_toggle();
    test_bulk();
    test_centroid();
    test_tag_units();
    test_tag_edit();
    test_view_key();
    test_actor_pointer();
    puts("Scene selection policy passed");
    return 0;
}
