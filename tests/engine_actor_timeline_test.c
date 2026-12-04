#include "mm/actor_timeline.h"
#include "mm/text_resource.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define ONE 65536L
static void check(int ok, int line)
{
    if (!ok)
    {
        fprintf(stderr, "actor timeline failed at %d\n", line);
        exit(1);
    }
}
#define CHECK(x) check((x), __LINE__)
typedef struct Tables
{
    MMActorRoutePoint route[4];
    MMActorEvent events[16];
    unsigned char bytes[16][64];
    MMI32 sizes[16], routes, count, cels[64];
    int calls, fail, puts, publishes, diagnostics, fault, observe;
    MMActorState view;
    MMI32 viewedFrame;
    int observeFrame;
} Tables;
static MMU32 route_width(void *p)
{
    (void)p;
    return 16;
}
static MMI32 route_count(void *p)
{
    return ((Tables *)p)->routes;
}
static void point(void *p, MMI32 i, MMActorRoutePoint *out)
{
    Tables *t = (Tables *)p;
    CHECK(i >= 0 && i < t->routes);
    *out = t->route[i];
}
static MMU32 event_width(void *p)
{
    (void)p;
    return 20;
}
static MMI32 event_count(void *p)
{
    return ((Tables *)p)->count;
}
static void event(void *p, MMI32 i, MMActorEvent *out)
{
    Tables *t = (Tables *)p;
    CHECK(i >= 0 && i < t->count);
    *out = t->events[i];
}
static MMI32 event_size(void *p, MMI32 i)
{
    return ((Tables *)p)->sizes[i];
}
static void payload(void *p, MMI32 i, void *out)
{
    Tables *t = (Tables *)p;
    CHECK(i >= 0 && i < t->count);
    memcpy(out, t->bytes[i], (size_t)t->sizes[i]);
}
static void put_event(void *p, MMI32 i, const MMActorEvent *e)
{
    Tables *t = (Tables *)p;
    CHECK(i >= 0 && i < t->count);
    ++t->puts;
    t->events[i] = *e;
}
static int resolve(void *p, MMI32 action, MMI32 cel, MMI32 *step)
{
    Tables *t = (Tables *)p;
    CHECK(action == 0 && t->calls < 64 && *step == 0);
    t->cels[t->calls++] = cel;
    if (t->observeFrame)
        CHECK(t->viewedFrame == t->calls - 2);
    if (t->observe)
        CHECK(t->view.cel == cel);
    if (t->calls == t->fail)
    {
        *step = 123;
        return 0;
    }
    *step = (((cel % 4 + 4) % 4) + 1) * ONE;
    return 1;
}
static void publish(void *p, const MMActorState *s)
{
    Tables *t = (Tables *)p;
    ++t->publishes;
    t->view = *s;
}
static void publish_frame(void *p, MMI32 frame)
{
    ((Tables *)p)->viewedFrame = frame;
}
static void diagnostic(void *p, int fault)
{
    Tables *t = (Tables *)p;
    ++t->diagnostics;
    t->fault = fault;
}
static MMActorTimelineServices services(Tables *t)
{
    MMActorTimelineServices s = {0};
    s.motion.route_width = route_width;
    s.motion.route_count = route_count;
    s.motion.route_point = point;
    s.motion.event_width = event_width;
    s.motion.event_count = event_count;
    s.motion.event = event;
    s.motion.event_size = event_size;
    s.motion.payload = payload;
    s.context = t;
    s.resolve = resolve;
    s.put_event = put_event;
    s.diagnostic = diagnostic;
    s.publish = publish;
    s.publish_frame = publish_frame;
    return s;
}
static int template_step(MMTemplateOwner *owner, MMI32 action, MMI32 cel, MMI32 *step)
{
    CHECK(cel == -1 && !*step);
    if (action != 3)
        return 0;
    *step = mm_template_owner_state(owner)->x * ONE;
    return 1;
}

static void steps_follow_live_template(void)
{
    const MMTemplateOwnerHost host = {NULL, 1, NULL, NULL};
    MMTemplateOwner *initial = mm_template_owner_create(&host, 0);
    MMTemplateOwner *replacement = mm_template_owner_create(&host, 0);
    void *slot = NULL;
    const MMActorTimelineServices timeline = mm_actor_template_timeline_services(&slot, template_step);
    MMActorState state;
    MMI32 step = 123;
    CHECK(initial && replacement);
    mm_template_owner_state(initial)->x = 2;
    mm_template_owner_state(replacement)->x = 3;
    CHECK(!mm_actor_step(3, -1, &step, &timeline) && !step);
    slot = initial;
    CHECK(mm_actor_step(3, -1, &step, &timeline) && step == 2 * ONE);
    slot = replacement;
    mm_template_owner_release(initial);
    mm_actor_state_init(&state);
    state.action = 3;
    state.cel = -1;
    state.step = -ONE;
    state.transform.rScaleStep = 2 * ONE;
    CHECK(mm_actor_playback_step(&state, &step, &timeline) && step == 6 * ONE);
    state.action = 4;
    CHECK(!mm_actor_playback_step(&state, &step, &timeline) && !step);
    slot = NULL;
    mm_template_owner_release(replacement);
    state.step = ONE;
    CHECK(mm_actor_playback_step(&state, &step, &timeline) && step == 2 * ONE);
}

static void init(Tables *t)
{
    memset(t, 0, sizeof(*t));
    t->routes = 2;
    t->route[0].dwr = 6 * ONE;
    t->route[1].xyz.dxr = 6 * ONE;
}
static void row(Tables *t, MMI32 i, MMI32 type, MMI32 frame, MMI32 node, MMI32 offset,
                MMI32 dwell, const void *p, MMI32 size)
{
    t->events[i].aet = type;
    t->events[i].nfrm = frame;
    t->events[i].rtel.irpt = node;
    t->events[i].rtel.dwrOffset = offset;
    t->events[i].rtel.dnfrm = dwell;
    t->sizes[i] = size;
    if (size)
        memcpy(t->bytes[i], p, (size_t)size);
    if (i >= t->count)
        t->count = i + 1;
}
static void metadata(Tables *t, int freeze)
{
    MMI32 action[2] = {0, 1}, step = -ONE, scale = 2 * ONE, frozen = 1;
    init(t);
    row(t, 0, MM_ACTOR_ADD, -2, 0, 0, 0, NULL, 0);
    row(t, 1, MM_ACTOR_ACTION, -777, 0, 0, 0, action, 8);
    row(t, 2, MM_ACTOR_STEP, -777, 0, 0, 0, &step, 4);
    row(t, 3, MM_ACTOR_SIZE, -777, 0, 0, 0, &scale, 4);
    if (freeze)
        row(t, 4, MM_ACTOR_FREEZE, -777, 0, 4 * ONE, 0, &frozen, 4);
}
static void steps_and_lifetime(void)
{
    Tables t;
    MMActorTimelineServices s;
    MMActorState state;
    MMI32 last, step = 999, unchanged = -99;
    MMActorLocation location = {0, 0, 0};
    init(&t);
    s = services(&t);
    mm_actor_state_init(&state);
    state.step = -ONE;
    state.cel = 1;
    state.transform.rScaleStep = 2 * ONE;
    CHECK(mm_actor_playback_step(&state, &step, &s) && step == 4 * ONE && t.calls == 1);
    t.fail = 2;
    CHECK(!mm_actor_playback_step(&state, &step, &s) && step == 123);
    s.resolve = NULL;
    step = 999;
    CHECK(!mm_actor_step(0, 0, &step, &s) && !step);
    state.step = 3 * ONE;
    CHECK(mm_actor_playback_step(&state, &step, &s) && step == 6 * ONE && t.calls == 2);
    CHECK(mm_actor_lifetime(&t, &t, -5, 0, &last, -1, &s) && last == -5);
    metadata(&t, 0);
    s = services(&t);
    t.observeFrame = 1;
    CHECK(mm_actor_lifetime(&t, &t, -2, 0, &last, 100, &s) && last == 0);
    CHECK(t.calls == 3 && t.cels[0] == 1 && t.cels[1] == 2 && t.cels[2] == 3);
    CHECK(t.events[1].nfrm == -2 && t.events[2].nfrm == -2 && t.events[3].nfrm == -2 && t.puts == 3);
    metadata(&t, 1);
    s = services(&t);
    CHECK(mm_actor_lifetime(&t, &t, -2, 0, &last, 100, &s) && last == 0);
    CHECK(t.calls == 3 && t.cels[2] == 2 && t.events[4].nfrm == -1);
    metadata(&t, 1);
    s = services(&t);
    t.fail = 2;
    CHECK(!mm_actor_lifetime(&t, &t, -2, 0, &last, 100, &s) && last == 0);
    CHECK(t.events[1].nfrm == -2 && t.events[4].nfrm == -1);
    CHECK(!mm_actor_stalled(&t, 0, &location, &unchanged, &s) && unchanged == -99);
    CHECK(mm_actor_stalled(&t, 3, &location, &unchanged, &s) && unchanged == 4);
    metadata(&t, 0);
    s = services(&t);
    CHECK(!mm_actor_lifetime(&t, &t, -2, 0, &last, 0, &s) && last == -1 && !t.calls && t.puts == 3);
    CHECK(!mm_actor_lifetime(&t, &t, (-2147483647L - 1), 0, &last, -1, &s) && last == (-2147483647L - 1));
    CHECK(!mm_actor_lifetime(&t, &t, 2147483647L, 0, &last, 2147483647L, &s) && last == 2147483647L);
    /* Stalling uses separate node/offset comparisons, not lexicographic order. */
    location.irpt = 1;
    location.dwrOffset = 0;
    CHECK(mm_actor_stalled(&t, 4, &location, &unchanged, &s) == 0);
    row(&t, 4, MM_ACTOR_TWEAK, 0, 0, ONE, 0, NULL, 0);
    CHECK(mm_actor_stalled(&t, 4, &location, &unchanged, &s) && unchanged == 4);
}
static void straight(Tables *t, MMActorState *state)
{
    int i;
    init(t);
    t->routes = 4;
    for (i = 0; i < 4; ++i)
    {
        t->route[i].xyz.dxr = i * 4 * ONE;
        t->route[i].dwr = i == 3 ? 0 : 4 * ONE;
    }
    row(t, 0, MM_ACTOR_ADD, 1, 0, 0, 0, NULL, 0);
    mm_actor_state_init(state);
    state->frame = 10;
    state->cel = 3;
    state->step = -ONE;
    state->transform.rScaleStep = 2 * ONE;
    state->addEvent = 0;
    state->nextEvent = 1;
    state->location.irpt = 2;
    state->location.dwrOffset = 2 * ONE;
    state->position.dxr = 10 * ONE;
}
static void backwards(void)
{
    Tables t;
    MMActorTimelineServices s;
    MMActorState state, initial, after;
    MMActorLocation out = {99, 99, 99};
    MMActorQuickSeekResult quick;
    straight(&t, &state);
    s = services(&t);
    initial = state;
    t.observe = 1;
    CHECK(mm_actor_step_back(&state, &t, &t, &out, 0, &s));
    CHECK(out.irpt == 1 && !out.dwrOffset && t.cels[0] == 2 && t.publishes == 1 &&
          !memcmp(&state, &initial, sizeof(state)));
    t.fail = 2;
    out.irpt = 99;
    CHECK(!mm_actor_step_back(&state, &t, &t, &out, 0, &s) && out.irpt == 99 &&
          !memcmp(&state, &initial, sizeof(state)));
    straight(&t, &state);
    s = services(&t);
    t.fail = 2;
    CHECK(mm_actor_step_back(&state, &t, &t, &state.location, 1, &s));
    after = state;
    CHECK(state.frame == 9 && state.cel == 2 && state.location.irpt == 1 && !state.location.dwrOffset);
    CHECK(!mm_actor_step_back(&state, &t, &t, &state.location, 1, &s) && !memcmp(&state, &after, sizeof(state)));
    straight(&t, &state);
    s = services(&t);
    t.fail = 2;
    quick = mm_actor_quick_backup(&state, &t, &t, 20, 8, &s);
    CHECK(!quick.success && !quick.valid && !quick.applyEffects && !memcmp(&state, &after, sizeof(state)));
    straight(&t, &state);
    s = services(&t);
    state.cel = 9;
    state.step = ONE;
    state.transform.rScaleStep = ONE;
    quick = mm_actor_quick_backup(&state, &t, &t, 20, 8, &s);
    CHECK(quick.success && quick.valid && quick.applyEffects && state.frame == 8 && state.cel == 7 &&
          state.position.dxr == 8 * ONE && !t.calls);
    straight(&t, &state);
    s = services(&t);
    state.frame = 13;
    state.location.irpt = 3;
    state.location.dwrOffset = 0;
    state.location.dnfrm = 4;
    quick = mm_actor_quick_backup(&state, &t, &t, 9, 11, &s);
    CHECK(quick.success && quick.valid && !quick.applyEffects && state.frame == 11 && state.location.dnfrm == 2 &&
          !t.calls);
    straight(&t, &state);
    s = services(&t);
    state.step = 0;
    CHECK(mm_actor_step_back(&state, &t, &t, &state.location, 1, &s) && !t.calls && state.frame == 9 &&
          state.location.dnfrm == -1);
    straight(&t, &state);
    s = services(&t);
    state.location = t.events[0].rtel;
    CHECK(mm_actor_step_back(&state, &t, &t, &state.location, 1, &s) && !t.calls && state.location.dnfrm == -1);
    straight(&t, &state);
    s = services(&t);
    state.step = 2 * ONE;
    state.transform.rScaleStep = ONE;
    state.location.irpt = 0;
    state.location.dwrOffset = ONE;
    CHECK(mm_actor_step_back(&state, &t, &t, &state.location, 1, &s));
    CHECK(t.diagnostics == 1 && t.fault == MM_ACTOR_CORRUPT_ROUTE && !state.location.irpt &&
          !state.location.dwrOffset && state.frame == 9);
}
static void next(MMActorSeek *q, MMActorState *state, Tables *t, MMActorTimelineServices *s, int kind,
                 int display)
{
    MMActorSeekCommand out;
    CHECK(mm_actor_seek_next(q, state, t, t, &out, s) && out.kind == kind && out.displayFrame == display);
}
static void complete(MMActorSeek *q, MMActorState *state, int success)
{
    CHECK(mm_actor_seek_complete(q, state, success));
}
static void seek_protocol_and_forward(void)
{
    Tables t;
    MMActorTimelineServices s;
    MMActorState state, old_state;
    MMActorSeek q, old;
    MMActorSeekCommand out = {99, 99};
    init(&t);
    s = services(&t);
    row(&t, 0, MM_ACTOR_ADD, 1, 0, 0, 0, NULL, 0);
    mm_actor_state_init(&state);
    mm_actor_seek_init(&q, 1, 9, 3);
    old = q;
    old_state = state;
    CHECK(!mm_actor_seek_complete(&q, &state, 1) && !memcmp(&q, &old, sizeof(q)) &&
          !memcmp(&state, &old_state, sizeof(state)));
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_RESET_COSTUME, 0);
    CHECK(state.frame == 1 && state.location.dnfrm == -1);
    old = q;
    old_state = state;
    CHECK(!mm_actor_seek_next(&q, &state, &t, &t, &out, &s));
    CHECK(out.kind == 99 && out.displayFrame == 99 && !memcmp(&q, &old, sizeof(q)) &&
          !memcmp(&state, &old_state, sizeof(state)));
    complete(&q, &state, 0);
    CHECK(q.success);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FRAME, 0);
    state.nextEvent = 1;
    complete(&q, &state, 1);
    CHECK(state.frame == 2 && state.firstEventInFrame == 1);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FRAME, 0);
    complete(&q, &state, 0);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FRAME, 1);
    complete(&q, &state, 1);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(!q.success && state.frame == 3);
    mm_actor_seek_init(&q, 1, 9, 3);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(q.success);
    state.onStage = 1;
    state.frame = 9;
    mm_actor_seek_init(&q, 1, 9, -5);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_HIDE, 0);
    CHECK(state.frame == 9);
    state.onStage = 0;
    complete(&q, &state, 0);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_RESET_COSTUME, 0);
    complete(&q, &state, 0);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(q.success && state.frame == -5);
    mm_actor_seek_init(&q, 1, 9, -2);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(state.frame == -4); /* Inherited before-first forward behavior. */
    init(&t);
    s = services(&t);
    mm_actor_state_init(&state);
    mm_actor_seek_init(&q, 2147483647L, 2147483647L, 5);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_RESET_COSTUME, 0);
    complete(&q, &state, 0);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(q.success && state.frame == 5);
    state.frame = 1;
    mm_actor_seek_init(&q, 1, 9, 5);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(state.frame == 5 && q.success);
}
static void seek_quick_and_rewind(void)
{
    Tables t;
    MMActorTimelineServices s;
    MMActorState state, initial;
    MMActorSeek q;
    MMI32 step = 2 * ONE;
    int i;
    straight(&t, &state);
    s = services(&t);
    state.cel = 9;
    state.step = ONE;
    state.transform.rScaleStep = ONE;
    mm_actor_seek_init(&q, 1, 20, 8);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_QUICK_EFFECTS, 0);
    CHECK(state.frame == 8 && state.cel == 7 && state.position.dxr == 8 * ONE);
    complete(&q, &state, 0);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(!q.success);
    straight(&t, &state);
    s = services(&t);
    state.frame = 13;
    state.location.irpt = 3;
    state.location.dwrOffset = 0;
    state.location.dnfrm = 4;
    mm_actor_seek_init(&q, 1, 9, 11);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(q.success && state.frame == 11 && state.location.dnfrm == 2 && !t.calls);
    straight(&t, &state);
    s = services(&t);
    t.fail = 1;
    t.observe = 1;
    initial = state;
    mm_actor_seek_init(&q, 1, 20, 8);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(!q.success && !memcmp(&state, &initial, sizeof(state)) && t.calls == 1 && t.publishes == 1);
    /* A vertical transition invalidates quick effects and replays the subroute. */
    straight(&t, &state);
    s = services(&t);
    t.routes = 3;
    for (i = 0; i < 3; ++i)
        memset(&t.route[i], 0, sizeof(t.route[i]));
    t.route[0].dwr = t.route[1].dwr = 4 * ONE;
    t.route[1].xyz.dyr = 4 * ONE;
    t.route[2].xyz.dxr = t.route[2].xyz.dyr = 4 * ONE;
    row(&t, 1, MM_ACTOR_STEP, 1, 0, 0, 0, &step, 4);
    state.frame = 4;
    state.cel = 4;
    state.step = step;
    state.transform.rScaleStep = ONE;
    state.location.irpt = 1;
    state.location.dwrOffset = 2 * ONE;
    state.position.dxr = 2 * ONE;
    state.position.dyr = 4 * ONE;
    state.nextEvent = 2;
    mm_actor_seek_init(&q, 1, 20, 3);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_RESET_COSTUME, 0);
    CHECK(state.frame == 1 && !state.nextEvent && state.location.dnfrm == -1);
    complete(&q, &state, 0);
    for (i = 1; i <= 3; ++i)
    {
        next(&q, &state, &t, &s, MM_ACTOR_SEEK_FRAME, i == 3);
        CHECK(state.frame == i);
        state.nextEvent = 2;
        state.actionEvent = 0;
        complete(&q, &state, 1);
    }
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(q.success && state.frame == 3);
    /* Midpath rewind chooses the latest entrance not after the target. */
    straight(&t, &state);
    s = services(&t);
    row(&t, 1, MM_ACTOR_ADD, 8, 1, 0, 0, NULL, 0);
    row(&t, 2, MM_ACTOR_ADD, 10, 2, 0, 0, NULL, 0);
    state.frame = 13;
    state.nextEvent = 3;
    mm_actor_seek_init(&q, 1, 20, 9);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_RESET_COSTUME, 0);
    CHECK(state.frame == 8 && state.nextEvent == 1 && state.firstEventInFrame == 1 && state.addEvent == 1 &&
          state.location.irpt == 1 && state.location.dnfrm == -1);
    complete(&q, &state, 1);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FRAME, 0);
    state.nextEvent = 2;
    complete(&q, &state, 1);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FRAME, 1);
    complete(&q, &state, 1);
    next(&q, &state, &t, &s, MM_ACTOR_SEEK_FINISHED, 0);
    CHECK(q.success);
}
typedef struct SeekEffects
{
    int calls, terminal, fault;
} SeekEffects;

static int apply_seek(void *context, const MMActorSeekCommand *command, MMActorState *state)
{
    SeekEffects *effects = (SeekEffects *)context;
    ++effects->calls;
    if (effects->calls == 1)
    {
        CHECK(command->kind == MM_ACTOR_SEEK_RESET_COSTUME && state->frame == 1);
        return 0;
    }
    CHECK(command->kind == MM_ACTOR_SEEK_FRAME && state->frame == effects->calls - 1);
    CHECK(command->displayFrame == (state->frame == 3));
    if (state->frame == 1)
        state->nextEvent = 1;
    else
        CHECK(state->firstEventInFrame == 1);
    return state->frame == 2 ? effects->terminal : 1;
}

static int seek_fault(void *context)
{
    return ((SeekEffects *)context)->fault;
}

static void seek_effects(void)
{
    Tables t;
    MMActorState state;
    MMActorTimelineServices timeline;
    MMActorSeekEffects hooks;
    SeekEffects effects = {0, 0, 0};
    init(&t);
    row(&t, 0, MM_ACTOR_ADD, 1, 0, 0, 0, NULL, 0);
    timeline = services(&t);
    hooks.context = &effects;
    hooks.apply = apply_seek;
    hooks.fault = seek_fault;

    mm_actor_state_init(&state);
    CHECK(mm_actor_seek_run(&state, &t, &t, 1, 9, 3, &timeline, &hooks) == 0);
    CHECK(effects.calls == 4 && state.frame == 3);
    mm_actor_state_init(&state);
    effects.calls = 0;
    effects.terminal = -2;
    CHECK(mm_actor_seek_run(&state, &t, &t, 1, 9, 3, &timeline, &hooks) == -2);
    CHECK(effects.calls == 3 && state.frame == 2);
    effects.calls = 0;
    effects.fault = -1;
    CHECK(mm_actor_seek_run(&state, &t, &t, 1, 9, 2, &timeline, &hooks) == -1);
    CHECK(!effects.calls && state.frame == 2);
}

typedef struct PlaybackLog
{
    char order[8];
    unsigned count;
    int suppressed, cel_result, fail_index;
} PlaybackLog;

static void note_playback(PlaybackLog *log, char effect)
{
    CHECK(log->count + 1 < sizeof(log->order));
    log->order[log->count++] = effect;
    log->order[log->count] = 0;
}

static int suppress_playback(void *context)
{
    return ((PlaybackLog *)context)->suppressed;
}

static int motion_playback(void *context)
{
    note_playback((PlaybackLog *)context, 'm');
    return 0;
}

static void position_playback(void *context)
{
    note_playback((PlaybackLog *)context, 'p');
}

static int cel_playback(void *context)
{
    PlaybackLog *log = (PlaybackLog *)context;
    note_playback(log, 'c');
    return log->cel_result;
}

static int sound_playback(void *context, MMI32 index)
{
    PlaybackLog *log = (PlaybackLog *)context;
    note_playback(log, (char)('a' + index));
    return index != log->fail_index;
}

static void playback_effects(void)
{
    Tables t;
    MMActorState state;
    MMActorTimelineServices timeline;
    MMActorPlaybackEffects hooks = {0};
    PlaybackLog log = {{0}, 0, 0, 1, -1};
    int profile, result, sound = 0;
    hooks.context = &log;
    hooks.suppress_sounds = suppress_playback;
    hooks.motion_sounds = motion_playback;
    hooks.position_body = position_playback;
    hooks.select_cel = cel_playback;
    for (profile = 0; profile < 3; ++profile)
    {
        straight(&t, &state);
        timeline = services(&t);
        state.onStage = 1;
        state.cel = 9;
        state.step = state.transform.rScaleStep = ONE;
        log.count = 0;
        log.suppressed = profile == 1;
        log.cel_result = profile == 2 ? -2 : 1;
        result = mm_actor_playback_seek(&state, &t, &t, 1, 20, 8,
                       profile == 2 ? MM_ACTOR_FRAME_PREVIEW : MM_ACTOR_FRAME_STUDIO, &sound, &timeline, &hooks);
        CHECK(result == log.cel_result && state.frame == 8 && state.cel == 7 && !sound);
        CHECK(!strcmp(log.order, profile == 0 ? "mpc" : "pc"));
    }

    row(&t, 1, MM_ACTOR_SOUND, 8, 0, 0, 0, NULL, 0);
    row(&t, 2, MM_ACTOR_TWEAK, 8, 0, 0, 0, NULL, 0);
    row(&t, 3, MM_ACTOR_SOUND, 8, 0, 0, 0, NULL, 0);
    state.firstEventInFrame = 1;
    state.nextEvent = 4;
    log.count = 0;
    CHECK(mm_actor_replay_frame_sounds(&state, &t, 0, &timeline.motion, &log, sound_playback, motion_playback) == 1);
    CHECK(!log.count);
    CHECK(mm_actor_replay_frame_sounds(&state, &t, 1, &timeline.motion, &log, sound_playback, motion_playback) == 0);
    CHECK(!strcmp(log.order, "bdm"));
    log.count = 0;
    log.fail_index = 1;
    CHECK(mm_actor_replay_frame_sounds(&state, &t, 1, &timeline.motion, &log, sound_playback, motion_playback) == 0);
    CHECK(!strcmp(log.order, "b"));
}

static void render_and_world_position(void)
{
    Tables t;
    MMActorState state;
    MMActorTimelineServices timeline;
    MMActorPoint point;
    init(&t);
    mm_actor_state_init(&state);
    timeline = services(&t);
    state.frame = 5;
    state.nextEvent = 1;
    state.frozen = 1;
    state.celCount = 3;
    row(&t, 0, MM_ACTOR_ADD, 5, 0, 0, 0, NULL, 0);
    row(&t, 1, MM_ACTOR_SOUND, 7, 0, 0, 0, NULL, 0);
    row(&t, 2, MM_ACTOR_STEP, 9, 0, 0, 0, NULL, 0);
    row(&t, 3, MM_ACTOR_FREEZE, 9, 0, 0, 0, NULL, 0);
    CHECK(!mm_actor_must_render(&state, &t, &t, 1, 9, 9, &timeline.motion));
    CHECK(!mm_actor_must_render(&state, &t, &t, 1, 9, 8, &timeline.motion));
    CHECK(mm_actor_must_render(&state, &t, &t, 1, 10, 9, &timeline.motion));
    t.events[3].aet = MM_ACTOR_REMOVE;
    CHECK(mm_actor_must_render(&state, &t, &t, 1, 9, 9, &timeline.motion));
    state.step = -ONE;
    CHECK(mm_actor_must_render(&state, &t, &t, 1, 9, 6, &timeline.motion));
    CHECK(!mm_actor_must_render(&state, &t, &t, 1, 9, 5, &timeline.motion));
    CHECK(!mm_actor_must_render(&state, &t, &t, 7, 9, 6, &timeline.motion));
    CHECK(!mm_actor_must_render(&state, &t, &t, 1, 4, 9, &timeline.motion));
    t.routes = 0;
    CHECK(!mm_actor_must_render(&state, &t, &t, 1, 9, 9, &timeline.motion));
    t.routes = 2;
    state.step = state.frozen = 0;
    CHECK(mm_actor_must_render(&state, &t, &t, 1, 9, 6, &timeline.motion));
    state.celCount = 1;
    CHECK(!mm_actor_must_render(&state, &t, &t, 1, 9, 6, &timeline.motion));

    state.location.irpt = 0;
    state.location.dwrOffset = 3 * ONE;
    t.route[1].xyz.dzr = 2 * ONE;
    state.routeTranslation.dxr = -2 * ONE;
    state.routeTranslation.dyr = 4 * ONE;
    state.routeTranslation.dzr = 8 * ONE;
    mm_actor_world_position(&state, &t, &point, &timeline.motion);
    CHECK(point.dxr == ONE && point.dyr == 4 * ONE && point.dzr == 5 * ONE);
}

int main(void)
{
    steps_follow_live_template();
    steps_and_lifetime();
    backwards();
    seek_protocol_and_forward();
    seek_quick_and_rewind();
    seek_effects();
    playback_effects();
    render_and_world_position();
    puts("actor timeline and seek passed");
    return 0;
}
