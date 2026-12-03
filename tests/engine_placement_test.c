#include "mm/actor_placement.h"
#include "mm/actor_math.h"
#include "mm/actor_owner.h"
#include "mm/scene_content.h"
#include "actor_stage_owner_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"placement check failed at %d: %s\n",__LINE__,#x); exit(1); } } while (0)
typedef struct Fixture
{
    MMActorMatrix matrix;
    MMI32 hither, yon;
    int calls;
} Fixture;
static void camera(void *context, MMActorMatrix *matrix, MMI32 *hither, MMI32 *yon)
{
    Fixture *f = (Fixture *)context;
    ++f->calls;
    *matrix = f->matrix;
    *hither = f->hither;
    *yon = f->yon;
}

typedef struct PlaceActor
{
    StageOwnerFixture stage;
    int refs;
} PlaceActor;

typedef struct PlaceFixture
{
    PlaceActor actor;
    MMActorUndoState undo;
    MMMovieUndoContext undo_context;
    int no_undo, fail_register, outside;
    char calls[24];
    int used;
} PlaceFixture;

static void mark(PlaceFixture *f, char call)
{
    CHECK(f->used + 1 < (int)sizeof(f->calls));
    f->calls[f->used++] = call;
    f->calls[f->used] = 0;
}
static void retain(void *p, void *actor)
{
    ++((PlaceActor *)actor)->refs;
    mark((PlaceFixture *)p, '+');
}
static void release(void *p, void *actor)
{
    CHECK(((PlaceActor *)actor)->refs > 0);
    --((PlaceActor *)actor)->refs;
    mark((PlaceFixture *)p, '-');
}
static void remove_roll(void *p, void *actor)
{
    CHECK(actor == &((PlaceFixture *)p)->actor);
    mark((PlaceFixture *)p, 'R');
}
static void add_roll(void *p, void *actor)
{
    CHECK(actor == &((PlaceFixture *)p)->actor);
    mark((PlaceFixture *)p, 'A');
}
static int visible(void *p, void *actor)
{
    CHECK(actor == &((PlaceFixture *)p)->actor);
    return !((PlaceFixture *)p)->outside;
}
static MMActorOwner *owner(void *p, void *actor)
{
    (void)p;
    return &((PlaceActor *)actor)->stage.owner;
}
static int reset_costume(void *p) { (void)p; return 1; }
static MMActorStageEditServices bind_stage(void *actor)
{
    MMActorStageEditServices stage = stage_fixture_services(&((PlaceActor *)actor)->stage);
    stage.subroute.playback.reset_costume = reset_costume;
    return stage;
}
static MMActorUndoState *create_track_undo(void *p, void **handle)
{
    PlaceFixture *f = (PlaceFixture *)p;
    mark(f, 'N');
    if (f->no_undo)
        return NULL;
    *handle = &f->undo;
    return mm_actor_undo_init(&f->undo, &f->undo_context, 1) ? &f->undo : NULL;
}
static int commit(void *p, void *undo)
{
    PlaceFixture *f = (PlaceFixture *)p;
    CHECK(undo == &f->undo && !f->undo.actor && f->undo.actor_id == 7);
    CHECK(f->undo.track.track.events && !mm_actor_path_count(f->undo.track.track.route));
    mark(f, 'U');
    return !f->fail_register;
}
static void release_undo(void *p, void *undo)
{
    PlaceFixture *f = (PlaceFixture *)p;
    CHECK(undo == &f->undo);
    mark(f, 'L');
}
static void *new_undo(void *p, int text)
{
    CHECK(!text);
    mark((PlaceFixture *)p, 'N');
    return NULL;
}
static void out_of_view(void *p, MMI32 id)
{
    CHECK(id == 7);
    mark((PlaceFixture *)p, 'O');
}
static void clear_undo(void *p) { mark((PlaceFixture *)p, 'C'); }
static void error(void *p) { mark((PlaceFixture *)p, 'E'); }
static void tools(void *p) { mark((PlaceFixture *)p, 'T'); }

static void test_placement_ownership(void)
{
    static const char *expected[] = {"+NULT-", "+NE-", "+NULE-", "+-", "+O-", "+RANEC-", "+RA-"};
    const MMActorRoutePoint point = {{0, 0, 0}, 0};
    MMActorPlacementState state;
    MMActorTrackEdit entrance;
    MMActorOwnerServices actors;
    MMActorUndoCreateServices undo;
    MMSceneContentServices scene;
    MMActorPlacementEditServices edit;
    PlaceFixture f;
    int mode;
    memset(&actors, 0, sizeof(actors));
    memset(&scene, 0, sizeof(scene));
    memset(&edit, 0, sizeof(edit));
    memset(&undo, 0, sizeof(undo));
    actors.context = &f;
    actors.owner = owner;
    actors.retain = retain;
    actors.release = release;
    undo.context = &f;
    undo.create = create_track_undo;
    undo.add = commit;
    undo.release = release_undo;
    scene.context = &f;
    scene.stage = bind_stage;
    scene.new_undo = new_undo;
    scene.clear_undo = clear_undo;
    scene.not_undoable = error;
    edit.context = &f;
    edit.remove_roll = remove_roll;
    edit.add_roll = add_roll;
    edit.visible = visible;
    edit.out_of_view = out_of_view;
    edit.enable_tools = tools;
    for (mode = 0; mode < (int)(sizeof(expected) / sizeof(expected[0])); ++mode)
    {
        memset(&f, 0, sizeof(f));
        memset(&state, 0, sizeof(state));
        memset(&entrance, 0, sizeof(entrance));
        CHECK(stage_fixture_init(&f.actor.stage, 8));
        f.actor.stage.owner.runtime.actor = 7;
        CHECK(mm_actor_path_insert(f.actor.stage.owner.track.route, 0, &point));
        f.actor.refs = 1;
        f.no_undo = mode == 1;
        f.fail_register = mode == 2;
        f.outside = mode == 4;
        if (mode < 5)
        {
            entrance.frame = 7;
            entrance.before.first = 8;
            CHECK(mm_actor_track_create(&entrance.before.track, NULL, 0, NULL));
        }
        mm_actor_placement_begin(&state, &f.actor, mode, mode < 5 ? &entrance : NULL, &actors, &edit);
        CHECK(state.actor == &f.actor && state.entire_scene == mode && f.actor.refs == 2);
        CHECK(!entrance.before.track.events && !entrance.before.track.route);
        if (mode == 3 || mode == 6)
            mm_actor_placement_end(&state, &actors, &edit);
        else
            CHECK(mm_actor_placement_finish(&state, &actors, &scene, &edit, &undo) == (mode == 0 || mode == 5));
        CHECK(!state.actor && !state.entrance.before.track.events && f.actor.refs == 1);
        CHECK(mm_actor_path_count(f.actor.stage.owner.track.route) == (mode == 0 || mode == 3 || mode >= 5));
        if (mode == 0)
        {
            CHECK(f.undo.base->frame == 7);
            mm_actor_track_revision_dispose(&f.undo.track);
        }
        CHECK(!strcmp(f.calls, expected[mode]));
        mm_actor_placement_discard(&state, &actors);
        CHECK(!strcmp(f.calls, expected[mode]));
        stage_fixture_dispose(&f.actor.stage);
    }
}

static void test_mouse_projection(void)
{
    const MMActorMatrix axes = {{{65536L, 0, 0}, {0, 0, 65536L}, {0, -65536L, 0}, {0, 0, 0}}};
    MMActorMatrix matrix;
    MMActorPoint point = {65536L, 131072L, 196608L};
    mm_matrix_identity(&matrix);
    matrix.m[3][0] = 17 * 65536L;
    mm_actor_mouse_to_world(&point, &axes, &matrix, 0);
    CHECK(point.dxr == 1310 && point.dyr == 3930 && point.dzr == -2620);
    matrix.m[0][0] = 0;
    matrix.m[0][1] = -65536L;
    matrix.m[1][0] = 65536L;
    matrix.m[1][1] = 0;
    point.dxr = 65536L;
    point.dyr = 131072L;
    point.dzr = 196608L;
    mm_actor_mouse_to_world(&point, &axes, &matrix, 1);
    CHECK(point.dxr == 39321 && point.dyr == -13107 && point.dzr == -26214);
    point.dxr = 65536L;
    point.dyr = -65536L;
    point.dzr = 32768L;
    mm_actor_scale_drag_depth(&point, 65536L, 50 * 65536L);
    CHECK(point.dxr == 72089 && point.dyr == -72089 && point.dzr == 36044);
    point.dxr = 65536L;
    mm_actor_scale_drag_depth(&point, 0, 250 * 65536L);
    CHECK(point.dxr == 180222);
}

static void test_mouse_input(void)
{
    MMActorPoint point = mm_actor_mouse_delta(45, 24, 22, 32, -17);
    CHECK(point.dxr == 23 * 65536L && point.dyr == 8 * 65536L && point.dzr == -17);
    point = mm_actor_mouse_delta(-2147483647L - 1, 32768, 2147483647L, 0, 17);
    CHECK(point.dxr == 65536L && point.dyr == -2147483647L - 1 && point.dzr == 17);
    CHECK(mm_actor_mouse_key_depth(17, 1000, 1, 0) == 6553617L);
    CHECK(mm_actor_mouse_key_depth(17, 10, 0, 1) == 17 - 65500L);
    CHECK(mm_actor_mouse_key_depth(17, 0, 1, 0) == 6517L);
    CHECK(mm_actor_mouse_key_depth(17, 0xffffffffU, 1, 0) == 6517L);
    CHECK(mm_actor_mouse_key_depth(17, 1000, 1, 1) == 17);
    CHECK(mm_actor_mouse_key_depth(17, 1000, 0, 0) == 17);
}
int main(void)
{
    Fixture f;
    MMActorPlacementServices services;
    MMActorPoint point;
    int axis;
    memset(&f, 0, sizeof(f));
    services.context = &f;
    services.camera = camera;
    mm_matrix_identity(&f.matrix);
    /* Placement must retain even a single authored nonzero coordinate without
     * touching the camera. In particular, authored Y is not put on the floor. */
    for (axis = 0; axis < 3; ++axis)
    {
        point.dxr = axis == 0 ? -1 : 0;
        point.dyr = axis == 1 ? -65536L : 0;
        point.dzr = axis == 2 ? 1 : 0;
        mm_actor_placement(&point, 1, &services);
        CHECK(f.calls == 0);
        CHECK(point.dxr == (axis == 0 ? -1 : 0));
        CHECK(point.dyr == (axis == 1 ? 589824L : 655360L));
        CHECK(point.dzr == (axis == 2 ? 1 : 0));
    }
    point.dxr = 1; point.dyr = 2147483647L; point.dzr = 0;
    mm_actor_placement(&point, 1, &services);
    CHECK(point.dyr == -2146828289L && f.calls == 0);
    /* Exactly 25 units uses the original distance, rather than the midpoint. */
    f.hither = 65536L; f.yon = 1638400L;
    point.dxr = point.dyr = point.dzr = 0;
    mm_actor_placement(&point, 0, &services);
    CHECK(f.calls == 1 && point.dxr == 0 && point.dyr == 0 && point.dzr == -1638400L);
    f.yon = 1638399L;
    point.dxr = point.dyr = point.dzr = 0;
    mm_actor_placement(&point, 1, &services);
    CHECK(f.calls == 2 && point.dyr == 655360L && point.dzr == -851967L);
    /* Division rounds the clipping midpoint toward zero at subpixel distances. */
    f.hither = 0; f.yon = 3;
    point.dxr = point.dyr = point.dzr = 0;
    mm_actor_placement(&point, 0, &services);
    CHECK(point.dzr == -1 && f.calls == 3);
    f.yon = 0;
    point.dxr = point.dyr = point.dzr = 0;
    mm_actor_placement(&point, 0, &services);
    CHECK(point.dzr == 0 && f.calls == 4);
    /* Camera translation and projection use X/Z only. Camera Y is ignored. */
    f.yon = 3276800L;
    f.matrix.m[2][0] = -65536L; f.matrix.m[2][2] = 0;
    f.matrix.m[3][0] = 65536L; f.matrix.m[3][1] = 999; f.matrix.m[3][2] = -65536L;
    point.dxr = point.dyr = point.dzr = 0;
    mm_actor_placement(&point, 1, &services);
    CHECK(point.dxr == 1703936L && point.dyr == 655360L && point.dzr == -65536L);
    /* Translation wraps at the BRender scalar width. */
    f.matrix.m[3][0] = 2147483647L;
    point.dxr = point.dyr = point.dzr = 0;
    mm_actor_placement(&point, 0, &services);
    CHECK(point.dxr == -2145845249L);
    test_placement_ownership();
    test_mouse_projection();
    test_mouse_input();
    puts("actor placement checks passed");
    return 0;
}
