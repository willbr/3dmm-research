#include "mm/actor_transaction.h"
#include "mm/movie_save.h"
#include "mm/actor_effect.h"
#include "mm/frame_sound.h"
#include "engine_sound_lookup_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"transaction check %d: %s\n",__LINE__,#c); exit(1); } } while (0)

typedef struct Actor
{
    MMActorOwner owner;
    int refs;
} Actor;

typedef struct Fixture
{
    MMSceneOwner scene_owner;
    MMMovieSaveState save_state;
    MMActorTransactionServices transaction;
    MMActorDeleteServices deletion;
    void *snapshot;
    MMActorDeleteResult alive;
    Actor live, copy;
    MMActorUndoState undo;
    MMMovieUndoContext undo_context;
    int body_refs, template_refs, track_blocks, undo_refs;
    int registered, restored, detached, trash, alive_writes;
    int fail_duplicate, fail_apply, fail_undo_create, fail_undo, fail_seek, fail_lifetime;
    int has_output, seeks, frames[2], sounds, faults, last_fault, hidden;
    int second_subroute, keep_original, detach_on_seek, expect_sound;
    SoundLookupFixture resources;
    MMFrameSoundQueue pending_audio;
    int earlier_audio_refs, added_audio_refs;
    MMI32 add_frame;
    MMActorPoint body_translation;
    int body_locations, event_applications, fail_track_allocation;
    MMI32 scene_last;
    MMActorEventTable *original_events;
    char trace[96];
    int count;
} Fixture;

static void mark(Fixture *f,char c)
{
    CHECK(f->count<94);
    f->trace[f->count++]=c;
    f->trace[f->count]=0;
}

static void *resize_track(void *p,void *data,MMU32 old,MMU32 bytes,int priority)
{
    Fixture *f=(Fixture *)p;
    int fresh=data==NULL;
    (void)old; (void)priority;
    if ((f->fail_duplicate==2 && (f->copy.refs || f->undo_refs)) || f->fail_track_allocation)
        return NULL;
    data=realloc(data,bytes);
    if (data && fresh)
        ++f->track_blocks;
    return data;
}

static void free_track(void *p,void *data,MMU32 bytes)
{
    Fixture *f=(Fixture *)p;
    (void)bytes;
    CHECK(f->track_blocks>0);
    --f->track_blocks;
    free(data);
}

static MMActorOwner *owner(void *p,void *actor)
{
    Fixture *f=(Fixture *)p;
    CHECK(actor==&f->live || actor==&f->copy);
    return &((Actor *)actor)->owner;
}

static void *create_snapshot(void *p)
{
    Fixture *f=(Fixture *)p;
    mark(f,'D');
    if (f->fail_duplicate==1)
        return NULL;
    mm_actor_owner_init(&f->copy.owner);
    f->copy.refs=1;
    return &f->copy;
}

static void retain(void *p,void *object)
{
    Fixture *f=(Fixture *)p;
    if (object==&f->copy)
        ++f->copy.refs;
    else
    {
        CHECK(object==&f->body_refs || object==&f->template_refs);
        ++*(int *)object;
    }
}

static void release(void *p,void *object)
{
    Fixture *f=(Fixture *)p;
    if (object==&f->copy)
    {
        mark(f,'L');
        CHECK(f->copy.refs>0);
        if (!--f->copy.refs)
            mm_actor_owner_dispose(object,&f->transaction.actors);
    }
    else
    {
        CHECK(object==&f->body_refs || object==&f->template_refs);
        CHECK(*(int *)object>0);
        --*(int *)object;
    }
}

static void reset_costume(void *p)
{
    Fixture *f=(Fixture *)p;
    mark(f,'Z');
    CHECK(f->registered && f->undo_refs==1);
    CHECK(f->snapshot==f);
    CHECK(!f->copy.owner.runtime.body && !f->copy.owner.runtime.scene);
    CHECK(f->copy.owner.runtime.state.frame==2147483647L);
    ++f->detached;
}

static void life_dirty(void *p)
{
    ((Fixture *)p)->copy.owner.runtime.life_dirty=1;
}

static void recording(void *p,int enabled)
{
    ((Fixture *)p)->copy.owner.runtime.recording.recording=enabled;
}

static void route_services(void *p,void *actor,MMActorRouteEditServices *out)
{
    Fixture *f=(Fixture *)p;
    CHECK(actor==&f->copy);
    memset(out,0,sizeof(*out));
    out->edits.context=p;
    out->life_dirty=life_dirty;
    out->recording=recording;
    out->default_costume=reset_costume;
}

static void restored(void *p,void *scene)
{
    Fixture *f=(Fixture *)p;
    mark(f,'R');
    CHECK(scene==f);
    CHECK(f->live.owner.runtime.state.frame==10 && f->live.owner.runtime.state.nextEvent==3);
    ++f->restored;
}

static MMActorUndoState *create_undo(void *p,void **handle)
{
    Fixture *f=(Fixture *)p;
    mark(f,'U');
    if (f->fail_undo_create)
        return NULL;
    CHECK(mm_actor_undo_init(&f->undo,&f->undo_context,1));
    f->undo_refs=1;
    *handle=f;
    return &f->undo;
}

static int add_undo(void *p,void *handle)
{
    Fixture *f=(Fixture *)p;
    const MMActorTrack *saved = &f->undo.track.track;
    MMActorEvent event;
    CHECK(handle == f);
    if (!saved->events)
    {
        CHECK(f->undo.actor == &f->copy && f->copy.refs == 2);
        saved = &f->copy.owner.track;
    }
    else
        CHECK(!f->undo.actor && !f->copy.refs && (saved->route == NULL) == (f->original_events != NULL));
    CHECK(f->snapshot==f);
    CHECK(f->undo.sound==f->expect_sound && f->undo.actor_id==23);
    CHECK(mm_actor_events_get_fixed(saved->events,0,&event) && event.nfrm==f->add_frame);
    mark(f,'J');
    if (f->fail_undo)
        return 0;
    ++f->registered;
    ++f->undo_refs;
    return 1;
}

static void clear_undo(void *p) { mark((Fixture *)p,'C'); }

static void release_undo(void *p,void *handle)
{
    Fixture *f=(Fixture *)p;
    CHECK(handle==f && f->undo_refs>0);
    mark(f,'W');
    if (!--f->undo_refs)
    {
        if (f->undo.actor)
            release(p,f->undo.actor);
        mm_actor_track_revision_dispose(&f->undo.track);
    }
}

static void publish_alive(void *p,int value,int trashed)
{
    Fixture *f=(Fixture *)p;
    mark(f,'O');
    CHECK(value==f->alive.alive && trashed==f->alive.trashed);
    if (trashed)
        ++f->trash;
    else
        ++f->alive_writes;
}

static void publish_edit(void *p,const MMActorState *state)
{
    ((Fixture *)p)->live.owner.runtime.state=*state;
}

static void get_range(void *p,MMActorEditRange *range)
{
    MMActorRuntime *runtime=&((Fixture *)p)->live.owner.runtime;
    range->first=runtime->first;
    range->last=runtime->last;
}

static void publish_range(void *p,const MMActorEditRange *range)
{
    MMActorRuntime *runtime=&((Fixture *)p)->live.owner.runtime;
    runtime->first=range->first;
    runtime->last=range->last;
}

static void dirty_life(void *p)
{
    ((Fixture *)p)->live.owner.runtime.life_dirty=1;
}

static void edit_recording(void *p,int enabled)
{
    ((Fixture *)p)->live.owner.runtime.recording.recording=enabled;
}

static void edit_costume(void *p)
{
    Fixture *f=(Fixture *)p;
    CHECK(!f->live.owner.runtime.state.onStage);
    mark(f,'E');
}

static int seek(void *p,MMActorState *state,MMI32 frame)
{
    Fixture *f=(Fixture *)p;
    mark(f,'S');
    CHECK(f->seeks<2);
    if (f->seeks==1 && f->has_output)
        CHECK(f->alive_writes==1);
    if (!f->seeks && state->frame!=2147483647L)
    {
        state->nextEvent=f->keep_original?3:2;
        state->location.irpt=0;
    }
    f->frames[f->seeks++]=frame;
    state->frame=frame;
    if (f->seeks==2 && f->detach_on_seek)
        f->live.owner.runtime.scene=NULL;
    return f->seeks!=f->fail_seek;
}

static void hide_for_seek(void *p)
{
    Fixture *f=(Fixture *)p;
    CHECK(f->live.owner.runtime.state.onStage);
    mark(f,'I');
    ++f->hidden;
}

static int costume_for_seek(void *p)
{
    Fixture *f=(Fixture *)p;
    CHECK(!f->live.owner.runtime.state.onStage && !f->live.owner.runtime.recording.recording);
    mark(f,'K');
    return 1;
}

static int seek_fault(void *p)
{
    Fixture *f=(Fixture *)p;
    return f->hidden && f->fail_seek ? -1 : 0;
}

static void seek_failed(void *p,MMI32 frame)
{
    Fixture *f=(Fixture *)p;
    CHECK(frame==8 && !f->live.owner.runtime.state.onStage);
    mark(f,'X');
}

static void sound(void *p)
{
    Fixture *f=(Fixture *)p;
    mark(f,'H');
    ++f->sounds;
}

static void diagnostic(void *p,int fault)
{
    Fixture *f=(Fixture *)p;
    mark(f,'X');
    ++f->faults;
    f->last_fault=fault;
}

static void init(Fixture *f)
{
    MMActorOwnerServices *actors;
    MMActorUndoCreateServices *undo;
    MMActorSubrouteEditServices *edit;
    memset(f,0,sizeof(*f));
    mm_scene_owner_set_movie(&f->scene_owner, f, &f->save_state);
    actors=&f->transaction.actors;
    actors->context=f;
    actors->owner=owner;
    actors->create=create_snapshot;
    actors->retain=retain;
    actors->release=release;
    actors->retain_body=retain;
    actors->release_body=release;
    actors->retain_template=retain;
    actors->release_template=release;
    actors->route_services=route_services;
    actors->invalidate_views=restored;
    undo=&f->transaction.undo;
    undo->context=f;
    undo->create=create_undo;
    undo->add=add_undo;
    undo->clear=clear_undo;
    undo->release=release_undo;
    f->snapshot=f;
    f->alive.alive=7;
    f->alive.trashed=3;
    f->alive.context=f;
    f->alive.publish=publish_alive;
    f->deletion.context=f;
    edit=&f->deletion.subroute;
    edit->timeline=mm_actor_track_timeline_services();
    edit->route.edits.context=f;
    edit->route.edits.publish=publish_edit;
    edit->route.edits.scene_owner=&f->scene_owner;
    edit->route.edits.get_range=get_range;
    edit->route.edits.publish_range=publish_range;
    edit->route.life_dirty=dirty_life;
    edit->route.recording=edit_recording;
    edit->route.default_costume=edit_costume;
    mm_actor_route_edit_bind_tables(&edit->route);
    edit->seek=seek;
    f->deletion.sound_frame=sound;
    f->deletion.diagnostic=diagnostic;
    mm_movie_undo_context_init(&f->undo_context);
    mm_actor_owner_init(&f->live.owner);
    f->live.owner.runtime.actor=23;
    f->live.owner.runtime.state.frame=10;
    f->live.owner.runtime.state.addEvent=0;
    f->live.owner.runtime.state.nextEvent=3;
    f->live.owner.runtime.scene=f;
    f->live.owner.runtime.body=&f->body_refs;
    f->live.owner.runtime.template_object=&f->template_refs;
    f->body_refs=f->template_refs=1;
    f->add_frame=9;
}

static void append_subroute(MMActorTrack *track,MMI32 frame,MMI32 node)
{
    const unsigned short angles[]={0,0,0};
    MMI32 index=mm_actor_events_count(track->events);
    MMActorStationaryTrack rows;
    mm_actor_stationary_track(&rows,frame,angles);
    rows.events[0].rtel.irpt=rows.events[1].rtel.irpt=rows.events[2].rtel.irpt=node;
    CHECK(mm_actor_path_insert(track->route,node,&rows.route));
    CHECK(mm_actor_events_insert(track->events,index,sizeof(rows.entrance),&rows.entrance,&rows.events[0]));
    CHECK(mm_actor_events_insert(track->events,index+1,sizeof(rows.action),&rows.action,&rows.events[1]));
    CHECK(mm_actor_events_insert(track->events,index+2,sizeof(rows.step),&rows.step,&rows.events[2]));
}

static void create_track(Fixture *f)
{
    MMStorageAllocator allocator={NULL,resize_track,free_track};
    MMActorTrack *track=&f->live.owner.track;
    allocator.context=f;
    CHECK(mm_actor_track_create(track,&allocator,0,NULL));
    append_subroute(track,f->add_frame,0);
    if (f->second_subroute)
        append_subroute(track,f->keep_original?10:20,1);
    f->deletion.subroute.route.edits.tables=mm_actor_edit_tables(track->events,NULL);
    if (f->keep_original)
    {
        MMActorState *state=&f->live.owner.runtime.state;
        state->frame=11;
        state->location.irpt=1;
        state->addEvent=3;
        state->nextEvent=4;
    }
    f->live.owner.runtime.first=f->fail_lifetime?2147483647L:f->add_frame;
    f->live.owner.runtime.last=20;
    f->live.owner.runtime.life_dirty=1;
}

static void done(Fixture *f)
{
    if (f->snapshot==&f->copy)
        release(f,&f->copy);
    if (f->undo_refs)
        release_undo(f,f);
    CHECK(!f->copy.refs && !f->undo_refs);
    mm_actor_owner_dispose(&f->live,&f->transaction.actors);
    CHECK(!f->body_refs && !f->template_refs && !f->track_blocks);
}

static int delete_actor(Fixture *f,int all,int output)
{
    create_track(f);
    f->has_output=output;
    return mm_actor_transaction_delete(&f->live,all,output?&f->alive:NULL,&f->transaction,&f->deletion);
}

static int action_flags(void *p,MMI32 action,MMU32 *flags)
{
    Fixture *f=(Fixture *)p;
    CHECK(action==0 && f->copy.refs==1 && f->copy.owner.track.events!=f->live.owner.track.events);
    *flags=8;
    return 1;
}

static int apply_action(void *p,MMActorState *state,MMI32 index)
{
    Fixture *f=(Fixture *)p;
    MMActorEventTable *table=f->live.owner.track.events;
    MMActorEvent event;
    MMI32 value[2];
    CHECK(mm_actor_events_get_fixed(table,index,&event));
    CHECK(event.aet==MM_ACTOR_ACTION || event.aet==MM_ACTOR_FREEZE);
    CHECK(mm_actor_events_get_payload(table,index,value));
    if (event.aet==MM_ACTOR_ACTION)
    {
        state->action=value[0];
        state->cel=value[1];
        state->actionEvent=index;
        return !f->fail_apply;
    }
    state->frozen=value[0]!=0;
    return 1;
}

static int edit_action(Fixture *f,int output)
{
    MMActorActionEditServices services={0};
    const MMActorMotionServices motion=mm_actor_track_motion_services();
    services.context=f;
    services.action_flags=action_flags;
    services.mark_life_dirty=dirty_life;
    services.sounds.edits=f->deletion.subroute.route.edits;
    services.sounds.edits.apply_event=apply_action;
    services.sounds.edits.invalidate_range=dirty_life;
    f->live.owner.runtime.state.action=0;
    f->live.owner.runtime.state.cel=0;
    f->live.owner.runtime.state.actionEvent=1;
    return mm_actor_transaction_action(&f->live,0,3,1,0,output?&f->snapshot:NULL,
                                       &motion,&services,&f->transaction);
}

static int fetch_sound(void *p,const MMTag *tag)
{
    Fixture *f=(Fixture *)p;
    mark(f,'A');
    CHECK(!f->copy.refs && f->undo.track.track.events == f->original_events &&
          f->original_events != f->live.owner.track.events);
    CHECK(tag->sid==1 && tag->number==44 && !f->resources.live);
    return 1;
}

static void sound_info(void *p, MMU32 number, MMSoundState *out)
{
    Fixture *f=(Fixture *)p;
    CHECK(number==44 && f->resources.live==1);
    out->resource.style=2; out->resource.volume=83; out->silent=0;
}

static void release_sound(void *p)
{
    Fixture *f=(Fixture *)p;
    CHECK(!f->resources.live);
    mark(f,'V');
}

static int apply_sound(void *p,MMActorState *state,MMI32 index)
{
    Fixture *f=(Fixture *)p;
    MMActorEventTable *table=f->live.owner.track.events;
    MMActorEvent event;
    MMActorSound sound;
    MMFrameSoundRequest request = {0};
    CHECK(mm_actor_events_get_fixed(table,index,&event) && event.aet==MM_ACTOR_SOUND);
    CHECK(mm_actor_events_size(table,index)==sizeof(sound));
    CHECK(mm_actor_events_get_payload(table,index,&sound));
    CHECK(sound.loop==2 && sound.queue==1 && sound.volume==83 && sound.style==2);
    CHECK(sound.cel==-1 && sound.tag.number==44 && sound.child==21);
    request.sound = &f->added_audio_refs;
    request.actor = 1;
    request.object = 23;
    request.style = sound.style;
    request.queued = sound.queue != 0;
    CHECK(mm_frame_sound_queue_enqueue(&f->pending_audio, &request, 0));
    sound.cel = 3;
    mm_actor_sounds_clear(&f->live.owner.sounds);
    CHECK(mm_actor_sounds_insert(&f->live.owner.sounds, &event, &sound));
    mark(f,'P');
    if (f->fail_apply) state->cel=7;
    return !f->fail_apply;
}

static int sounds_suppressed(void *p) { (void)p; return 1; }
static void sound_indicator(void *p)
{
    Fixture *f=(Fixture *)p;
    CHECK(!f->resources.live);
    mark(f,'G');
}

static int edit_sound(Fixture *f)
{
    const MMTag tag={1,NULL,MM_SOUND_TYPE,44};
    MMActorSoundEditServices services={0};
    int ok;
    services.context=f;
    services.runtime.context=f;
    services.runtime.lookup=lookup_sound_open(&f->resources,f,fetch_sound,sound_info);
    f->resources.destroy=release_sound;
    services.sounds_suppressed=sounds_suppressed;
    services.set_sound_frame=sound_indicator;
    services.frame_queue = &f->pending_audio;
    services.edits=f->deletion.subroute.route.edits;
    services.edits.apply_event=apply_sound;
    ok=mm_actor_transaction_sound(&f->live,&tag,2,1,0,-1,0,21,&services,&f->transaction);
    lookup_sound_close(&f->resources);
    return ok;
}

static void retain_pending(void *sound) { ++*(int *)sound; }
static void release_pending(void *sound) { --*(int *)sound; }

static void sound_edits(void)
{
    static const char *traces[] = {"UAPVJGW", "U", "UW", "UAPVRW", "UAPVJRW"};
    const MMActorEvent earlier_cue = {MM_ACTOR_SOUND, 9, {0, 0, 0}};
    Fixture f;
    MMActorEvent event;
    MMActorSound earlier = {0};
    MMFrameSoundRequest request = {0};
    MMActorMotionSound cue;
    int fail;
    earlier.cel = 0;
    earlier.tag.number = 33;
    request.sound = &f.earlier_audio_refs;
    request.actor = 1;
    request.object = 23;
    request.style = 2;
    for (fail = 0; fail < 5; ++fail)
    {
        init(&f);
        create_track(&f);
        f.original_events = f.live.owner.track.events;
        f.fail_duplicate = fail == 2 ? 2 : 1;
        f.fail_undo_create = fail == 1;
        f.fail_apply = fail == 3;
        f.fail_undo = fail == 4;
        f.expect_sound = 1;
        mm_frame_sound_queue_prepare(&f.pending_audio);
        CHECK(mm_frame_sound_queue_init(&f.pending_audio, NULL, retain_pending, release_pending, 0));
        CHECK(mm_frame_sound_queue_enqueue(&f.pending_audio, &request, 0));
        CHECK(mm_actor_sounds_insert(&f.live.owner.sounds, &earlier_cue, &earlier));
        CHECK(edit_sound(&f) == !fail && !strcmp(f.trace, traces[fail]));
        CHECK(!f.resources.live && !f.copy.refs && f.body_refs == 1 && f.template_refs == 1);
        CHECK(f.pending_audio.count == (fail ? 1 : 2) && f.earlier_audio_refs == 1 && f.added_audio_refs == !fail);
        CHECK(mm_frame_sound_queue_at(&f.pending_audio, fail ? 0 : 1)->sound == request.sound);
        CHECK(f.live.owner.sounds.count == 1 && mm_actor_sounds_get(&f.live.owner.sounds, 0, &cue));
        CHECK(cue.sound.tag.number == (fail ? 33 : 44));
        CHECK(f.live.owner.runtime.state.frame == 10 && !f.live.owner.runtime.state.cel);
        if (fail)
            CHECK(!f.registered && f.save_state.autosaveDirty == (fail == 4) && f.live.owner.track.events == f.original_events);
        else
        {
            CHECK(f.registered && f.save_state.autosaveDirty && f.undo_context.frame == 10 && f.undo.track.track.events == f.original_events);
            CHECK(mm_actor_events_get_fixed(f.live.owner.track.events, 3, &event) && event.aet == MM_ACTOR_SOUND);
        }
        mm_frame_sound_queue_dispose(&f.pending_audio);
        CHECK(!f.earlier_audio_refs && !f.added_audio_refs);
        done(&f);
    }
}

static void edits(void)
{
    static const char *duplicate_fail_traces[]={"D","DL"};
    Fixture f;
    MMActorEvent event;
    int mode,fail;
    for (mode=1;mode<3;++mode) for (fail=0;fail<6;++fail)
    {
        init(&f);
        create_track(&f);
        f.fail_duplicate=fail<=2?fail:0;
        f.fail_apply=fail==3;
        f.fail_undo_create=fail==4;
        f.fail_undo=fail==5;
        CHECK(edit_action(&f,mode==2)==!fail);
        CHECK(mm_actor_events_get_fixed(f.live.owner.track.events,0,&event));
        if (!fail)
        {
            CHECK(f.registered==1 && f.detached && f.save_state.autosaveDirty);
            CHECK(f.snapshot==(mode==2?(void *)&f.copy:(void *)&f));
            CHECK(f.copy.refs==(mode==2?2:1) && f.body_refs==1 && f.template_refs==2);
            CHECK(f.live.owner.runtime.state.cel==3 && f.live.owner.runtime.state.frozen);
            CHECK(mm_actor_events_get_fixed(f.live.owner.track.events,f.live.owner.runtime.state.actionEvent,&event));
            CHECK(event.aet==MM_ACTOR_ACTION);
        }
        else
        {
            CHECK(f.snapshot==&f && !f.registered && f.save_state.autosaveDirty == (fail >= 4));
            if (fail<=2) CHECK(!strcmp(f.trace,duplicate_fail_traces[fail-1]));
            CHECK(!f.copy.refs && f.body_refs==1 && f.template_refs==1);
            CHECK(event.nfrm==f.add_frame && f.live.owner.runtime.state.frame==10);
            CHECK(f.live.owner.runtime.state.cel==0 && mm_actor_events_count(f.live.owner.track.events)==3);
            CHECK(mm_actor_events_get_fixed(f.live.owner.track.events,1,&event) && event.aet==MM_ACTOR_ACTION);
        }
        done(&f);
    }
}

static void transform_pose_inputs(void *p, MMActorPoseInputs *inputs)
{
    (void)p;
    memset(inputs, 0, sizeof(*inputs));
}

static void locate_transformed_body(void *p, const MMActorBodyPose *pose)
{
    Fixture *f = (Fixture *)p;
    f->body_translation = pose->translation;
    ++f->body_locations;
}

static int transform_appearance(void *p, void *actor)
{
    Fixture *f = (Fixture *)p;
    CHECK(actor == &f->live && f->body_translation.dxr == 65536L && f->body_locations == 1);
    return !f->fail_apply;
}

static void transforms(void)
{
    static const char *traces[] = {"UJW", "", "R", "UJWR", "UR"};
    Fixture f;
    MMActorTransformEditServices edit = {0};
    MMActorTransformRequest request = {0};
    MMActorEvent event;
    MMActorPath *route;
    int mode, result;
    request.changes = MM_ACTOR_TRANSFORM_MOVE;
    request.delta.dxr = 65536L;
    request.appearance_context = &f;
    request.apply_appearance = transform_appearance;
    for (mode = 0; mode < 5; ++mode)
    {
        init(&f);
        create_track(&f);
        f.original_events = f.live.owner.track.events;
        route = f.live.owner.track.route;
        mm_actor_state_init_transform(&f.live.owner.runtime.state);
        edit.subroute = f.deletion.subroute;
        edit.subroute.pose_inputs = transform_pose_inputs;
        edit.subroute.locate_body = locate_transformed_body;
        f.fail_track_allocation = mode == 1;
        f.fail_apply = mode == 2;
        f.fail_undo = mode == 3;
        f.fail_undo_create = mode == 4;
        result = mm_actor_transaction_transform(&f.live, &request, &edit, &f.transaction);
        CHECK(!strcmp(f.trace, traces[mode]) && f.live.owner.track.route == route);
        CHECK(!f.copy.refs && f.body_refs == 1 && f.template_refs == 1);
        if (!mode)
        {
            CHECK(result == MM_ACTOR_TRANSFORM_APPLIED && f.registered && !f.restored);
            CHECK(f.body_locations == 1 && f.body_translation.dxr == 65536L);
            CHECK(mm_actor_events_count(f.live.owner.track.events) == 4);
            CHECK(mm_actor_events_get_fixed(f.live.owner.track.events, 3, &event) && event.aet == MM_ACTOR_MOVE);
            CHECK(f.undo_context.frame == 10 && f.undo.track.track.events == f.original_events);
            CHECK(mm_actor_events_count(f.undo.track.track.events) == 3);
        }
        else
        {
            CHECK(result == (mode == 1 ? MM_ACTOR_TRANSFORM_NO_SNAPSHOT : MM_ACTOR_TRANSFORM_FAILED));
            CHECK(!f.registered && f.restored == (mode != 1) && !f.copy.refs);
            CHECK(f.body_locations == (mode == 1 ? 0 : 2) && !f.body_translation.dxr);
            CHECK(f.live.owner.track.events == f.original_events &&
                  mm_actor_events_count(f.live.owner.track.events) == 3);
            CHECK(!f.live.owner.runtime.state.subrouteTranslation.dxr);
        }
        done(&f);
    }
}

static void transform_lock(void *events) { mm_actor_events_lock(events); }
static void transform_unlock(void *events) { mm_actor_events_unlock(events); }
static const void *transform_payload(void *events, MMI32 index) { return mm_actor_events_payload(events, index, NULL); }
static int transform_scene_present(void *p) { return ((Fixture *)p)->live.owner.runtime.scene != NULL; }

static void extend_transform_scene(void *p)
{
    Fixture *f = p;
    CHECK(f->live.owner.runtime.state.transform.rScaleStep == 65536L);
    f->scene_last = 24;
}

static void restore_transform_scene(void *p, MMI32 frame, MMI32 last)
{
    Fixture *f = p;
    CHECK(frame == 10 && last == 20 && f->body_locations == 2);
    CHECK(f->live.owner.track.events == f->original_events);
    f->scene_last = last;
    ++f->restored;
}

static int apply_normalization(void *p, MMActorState *state, MMI32 index)
{
    Fixture *f = p;
    MMActorEvent event;
    (void)state;
    CHECK(mm_actor_events_get_fixed(f->live.owner.track.events, index, &event));
    CHECK(event.aet == MM_ACTOR_ROTATE_FORWARD || event.aet == MM_ACTOR_STRETCH || event.aet == MM_ACTOR_SIZE);
    return ++f->event_applications != f->fail_apply;
}

static void normalizations(void)
{
    Fixture f;
    MMActorTransformEditServices edit = {0};
    MMActorEvent tweak = {0}, restored_event;
    const MMActorPoint value = {65536L, 0, 0};
    MMActorPath *route;
    int fail;
    tweak.aet = MM_ACTOR_TWEAK;
    tweak.rtel.dnfrm = 2;
    tweak.nfrm = 11;
    for (fail = 0; fail <= 4; ++fail)
    {
        init(&f);
        f.second_subroute = 1;
        create_track(&f);
        f.original_events = f.live.owner.track.events;
        route = f.live.owner.track.route;
        f.scene_last = 20;
        CHECK(mm_actor_events_insert(f.original_events, 3, sizeof(value), &value, &tweak));
        mm_actor_state_init_transform(&f.live.owner.runtime.state);
        f.live.owner.runtime.state.transform.rScaleStep = 2 * 65536L;
        edit.subroute = f.deletion.subroute;
        edit.subroute.pose_inputs = transform_pose_inputs;
        edit.subroute.locate_body = locate_transformed_body;
        edit.subroute.route.edits.apply_event = apply_normalization;
        edit.subroute.route.edits.invalidate_range = extend_transform_scene;
        edit.subroute.scene_last = &f.scene_last;
        edit.subroute.restore_scene = restore_transform_scene;
        edit.subroute.lifetime.dirty = &f.live.owner.runtime.life_dirty;
        edit.fill.edits = edit.subroute.route.edits;
        edit.fill.lock_events = transform_lock;
        edit.fill.unlock_events = transform_unlock;
        edit.fill.payload_view = transform_payload;
        edit.scene_present = transform_scene_present;
        f.fail_apply = fail;
        f.fail_undo = fail == 4;
        CHECK(mm_actor_transaction_normalize(&f.live, MM_NORMAL_ROTATE | MM_NORMAL_SIZE, &edit, &f.transaction) == !fail);
        CHECK(f.live.owner.track.route == route && !f.copy.refs && f.body_locations == (fail == 4 ? 2 : 1));
        CHECK(f.event_applications == (fail > 0 && fail < 4 ? fail : 3) && f.registered == !fail);
        CHECK(f.live.owner.runtime.state.transform.rScaleStep == (fail ? 2 * 65536L : 65536L));
        CHECK(mm_actor_events_count(f.live.owner.track.events) == (fail ? 7 : 9));
        CHECK(f.scene_last == (fail ? 20 : 24));
        CHECK(mm_actor_events_get_fixed(f.original_events, 3, &restored_event) && restored_event.aet == MM_ACTOR_TWEAK);
        if (fail)
            CHECK(f.live.owner.track.events == f.original_events && f.restored);
        else
            CHECK(f.undo.track.track.events == f.original_events && !f.undo.track.track.route && !f.undo.has_scene_last);
        done(&f);
    }
}

static void deletion(void)
{
    Fixture f;
    int fail;
    init(&f); CHECK(delete_actor(&f,0,1));
    CHECK(!strcmp(f.trace,"DSOSHUJWZL") && f.frames[0]==9 && f.frames[1]==10);
    CHECK(f.alive.alive==1 && f.copy.refs==1 && f.save_state.autosaveDirty==1);
    CHECK(mm_actor_events_count(f.live.owner.track.events)==2);
    CHECK(f.live.owner.runtime.last==9 && !f.live.owner.runtime.life_dirty);
    done(&f);
    init(&f); f.second_subroute=1; f.keep_original=1; CHECK(delete_actor(&f,0,1));
    CHECK(f.frames[0]==10 && f.frames[1]==11 && f.alive.alive==1);
    CHECK(mm_actor_events_count(f.live.owner.track.events)==3 && mm_actor_path_count(f.live.owner.track.route)==1);
    done(&f);
    init(&f); f.add_frame=10; CHECK(delete_actor(&f,0,1));
    CHECK(!strcmp(f.trace,"DEOUJWZL") && !f.seeks && !f.sounds && !f.alive.alive);
    done(&f);
    init(&f); f.add_frame=10; f.second_subroute=1; CHECK(delete_actor(&f,0,1));
    CHECK(!strcmp(f.trace,"DESOUJWZL") && f.seeks==1 && f.frames[0]==10 && f.alive.alive);
    CHECK(mm_actor_events_count(f.live.owner.track.events)==3 && f.live.owner.runtime.first==20);
    done(&f);
    init(&f); f.add_frame=10; CHECK(delete_actor(&f,0,0) && !f.alive_writes && f.alive.alive==7);
    done(&f);
    init(&f); f.add_frame=10; CHECK(delete_actor(&f,1,1) && f.seeks==2 && !f.alive.alive);
    done(&f);
    init(&f); f.live.owner.runtime.state.addEvent=-1; f.live.owner.runtime.scene=NULL;
    CHECK(delete_actor(&f,0,0) && !f.sounds && !f.alive_writes);
    done(&f);
    init(&f); f.detach_on_seek=1; CHECK(delete_actor(&f,0,1) && f.seeks==2 && !f.sounds);
    done(&f);
    init(&f); f.fail_duplicate=1; CHECK(!delete_actor(&f,0,1));
    CHECK(!strcmp(f.trace,"DO") && f.trash==1 && !f.alive_writes && !f.faults && !f.copy.refs);
    done(&f);
    init(&f); f.fail_duplicate=1; CHECK(!delete_actor(&f,0,0) && !strcmp(f.trace,"D") && !f.trash);
    done(&f);
    init(&f); f.add_frame=10; f.second_subroute=1; f.fail_seek=1; CHECK(!delete_actor(&f,0,1));
    CHECK(!strcmp(f.trace,"DESXL") && f.save_state.autosaveDirty==1 && !f.restored && !f.copy.refs && f.alive.alive==7);
    CHECK(mm_actor_events_count(f.live.owner.track.events)==3 && f.live.owner.runtime.first==20);
    done(&f);
    for (fail=1;fail<=2;++fail)
    {
        init(&f); f.fail_seek=fail; CHECK(!delete_actor(&f,0,1));
        CHECK(f.seeks==fail && !f.restored && !f.registered && !f.copy.refs && f.last_fault==MM_TRANSACTION_SEEK_FAILED);
        CHECK(f.alive_writes==(fail==2) && f.save_state.autosaveDirty==(fail==2) && f.frames[0]==9);
        done(&f);
    }
    init(&f); f.fail_lifetime=1; CHECK(delete_actor(&f,0,1));
    CHECK(f.last_fault==MM_TRANSACTION_BAD_LIFETIME && f.registered==1 && !f.restored && f.copy.refs==1);
    CHECK(f.live.owner.runtime.last==2147483647L && f.live.owner.runtime.life_dirty);
    done(&f);
    init(&f); f.fail_undo=1; CHECK(!delete_actor(&f,0,1));
    CHECK(f.restored==1 && f.alive.alive==1 && f.alive_writes==1 && f.save_state.autosaveDirty && !f.copy.refs && !f.faults);
    done(&f);
}

static void owner_seek(void)
{
    Fixture f;
    MMActorState working;
    MMActorSubrouteEditServices *edit;
    int fail;
    for (fail=0;fail<=1;++fail)
    {
        init(&f);
        create_track(&f);
        edit=&f.deletion.subroute;
        edit->live=&f.live.owner;
        edit->playback.context=&f;
        edit->playback.hide=hide_for_seek;
        edit->playback.reset_costume=costume_for_seek;
        edit->playback.fault=seek_fault;
        edit->playback.seek_failed=seek_failed;
        working=f.live.owner.runtime.state;
        working.onStage=1;
        f.live.owner.runtime.recording.recording=1;
        f.fail_seek=fail;
        CHECK(mm_actor_subroute_seek(&working,8,edit)==!fail);
        CHECK(!strcmp(f.trace,fail?"IX":"IK") && !working.onStage && working.frame==8);
        CHECK(!memcmp(&working,&f.live.owner.runtime.state,sizeof(working)));
        CHECK(f.live.owner.runtime.recording.recording==fail);
        done(&f);
    }
}

static int deleted_track_unavailable(void *p) { (void)p; return -1; }

static void restore_deleted_scene(void *p, MMI32 frame, MMI32 last)
{
    Fixture *f = p;
    CHECK(frame == 10 && last == 20);
    CHECK(mm_actor_events_count(f->live.owner.track.events) == 3);
    CHECK(mm_actor_path_count(f->live.owner.track.route) == 1);
    ++f->restored;
}

static int reject_terminal_cues(void *p, MMU32 rows, MMU32 bytes)
{
    (void)p;
    CHECK(rows == 2 && bytes == 8);
    return 0;
}

static void delete_track(void)
{
    Fixture f;
    MMActorStageEditServices stage = {0};
    const MMI32 last = 20;
    int failure;
    for (failure = 0; failure < 4; ++failure)
    {
        init(&f);
        create_track(&f);
        stage.subroute = f.deletion.subroute;
        stage.subroute.live = &f.live.owner;
        f.deletion.subroute.scene_last = &last;
        f.deletion.subroute.restore_scene = restore_deleted_scene;
        f.deletion.subroute.playback.fault = deleted_track_unavailable;
        f.fail_seek = failure == 1 ? 2 : 0;
        f.fail_undo = failure == 2;
        if (failure == 3)
        {
            f.live.owner.runtime.state.onStage = 1;
            f.deletion.subroute.route.hide_body = hide_for_seek;
            f.deletion.subroute.route.edits.tables.reserve_events = reject_terminal_cues;
        }
        CHECK(mm_actor_transaction_delete_track(&f.live, 0, &f.transaction, &f.deletion, &stage) == !failure);
        CHECK(!f.copy.refs && f.registered == !failure && f.restored == !!failure);
        CHECK(mm_actor_events_count(f.live.owner.track.events) == (failure ? 3 : 2));
        if (!failure)
            CHECK(f.undo_context.frame == 10 && mm_actor_events_count(f.undo.track.track.events) == 3);
        done(&f);
    }
}

static int track_fault(void *p)
{
    const Fixture *f = p;
    return f->fail_seek && f->original_events != f->live.owner.track.events ? -1 : 0;
}

static void track_replay(void)
{
    Fixture f;
    MMActorTrackRevision edit = {0};
    MMActorTrack source = {NULL, NULL}, events = {NULL, NULL};
    MMActorSubrouteEditServices *services;
    MMActorPath *route;
    MMActorEventTable *retained;
    init(&f);
    create_track(&f);
    f.live.owner.runtime.state.frame = 7;
    services = &f.deletion.subroute;
    services->playback.context = &f;
    services->playback.reset_costume = costume_for_seek;
    services->playback.fault = track_fault;
    route = f.live.owner.track.route;
    source.events = f.original_events = f.live.owner.track.events;
    CHECK(mm_actor_track_clone(&events, &source, NULL));
    retained = events.events;
    mm_actor_track_revision_take(&edit, &events, NULL, 9, 24, 0);
    f.fail_seek = 1;
    CHECK(!mm_actor_owner_exchange_track(&f.live.owner, &edit, 8, services));
    CHECK(f.live.owner.track.events == f.original_events && f.live.owner.track.route == route);
    CHECK(edit.track.events == retained && !edit.track.route);
    CHECK(f.live.owner.runtime.last == 20 && f.live.owner.runtime.state.frame == 7);
    f.fail_seek = 0;
    CHECK(mm_actor_owner_exchange_track(&f.live.owner, &edit, 8, services));
    CHECK(edit.track.events == f.original_events && !edit.track.route);
    CHECK(f.live.owner.track.route == route && f.live.owner.runtime.last == 24 && f.live.owner.runtime.state.frame == 8);
    CHECK(mm_actor_owner_exchange_track(&f.live.owner, &edit, 7, services));
    CHECK(f.live.owner.track.route == route && f.live.owner.runtime.last == 20 && f.live.owner.runtime.state.frame == 7);
    mm_actor_track_revision_dispose(&edit);
    done(&f);
}

int main(void)
{
    edits();
    sound_edits();
    transforms();
    normalizations();
    deletion();
    delete_track();
    owner_seek();
    track_replay();
    puts("actor edit transaction C89 checks passed");
    return 0;
}
