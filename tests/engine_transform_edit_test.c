#include "engine_subroute_edit_fixture.h"
#include "mm/actor_owner.h"
#include "mm/actor_transform_edit.h"
#include "mm/frame_sound.h"
#include "mm/scene_runtime.h"
#include <limits.h>
typedef struct TransformFixture
{
    SubFixture sub;
    MMActorPoint origin,published_origin;
    MMU32 reserve_count,reserve_bytes;
    int locks,present,normalises,distances,origins,seeks,bars,fail_scene,event_inserts,fail_event,outputs,output_value,require_output;
    MMI32 scene_frame,target;
    MMActorOwner actor;
    MMSceneOwner scene;
    MMFrameSoundQueue sounds;
    void *caption;
    int restoring, refreshed, indicator, discarded;
} TransformFixture;
static int trans_reserve(void *p,MMU32 count,MMU32 bytes)
{
    TransformFixture *f=(TransformFixture *)p; f->reserve_count=count; f->reserve_bytes=bytes;
    if (f->require_output) CHECK(f->outputs==1 && f->output_value);
    return ++f->sub.base.reserves!=f->sub.base.fail_reserve;
}
static int trans_insert(void *p,MMI32 i,MMU32 bytes,const void *value,const MMActorEvent *e)
{
    TransformFixture *f=(TransformFixture *)p;
    if (++f->event_inserts==f->fail_event) return 0;
    return insert_event(p,i,bytes,value,e);
}
static void lock(void *p) { ++((TransformFixture *)p)->locks; }
static void unlock(void *p) { TransformFixture *f=(TransformFixture *)p; CHECK(f->locks==1); --f->locks; }
static const void *view(void *p,MMI32 i) { TransformFixture *f=(TransformFixture *)p; CHECK(f->locks==1); return f->sub.base.payload[i]; }
static int present(void *p) { return ((TransformFixture *)p)->present; }
static void normalise(void *p,MMActorMatrix *matrix) { ++((TransformFixture *)p)->normalises; matrix->m[3][1]=1234; }
static MMI32 distance(void *p,const MMActorPoint *v)
{
    TransformFixture *f=(TransformFixture *)p; ++f->distances;
    return (v->dxr<0?-v->dxr:v->dxr)+(v->dyr<0?-v->dyr:v->dyr)+(v->dzr<0?-v->dzr:v->dzr);
}
static void origin(void *p,const MMActorPoint *value) { TransformFixture *f=(TransformFixture *)p; ++f->origins; f->published_origin=*value; }
static int scene_frame(void *p,MMI32 *frame) { *frame=((TransformFixture *)p)->scene_frame; return 1; }
static int seek_scene(void *p,MMActorState *state,MMI32 frame)
{
    TransformFixture *f=(TransformFixture *)p; ++f->seeks; f->target=frame;
    CHECK(f->sub.base.invalidated==1 && f->sub.base.view.frame==frame);
    state->frame=frame; if (f->fail_scene) { state->cel=99; return 0; } return 1;
}
static void bars(void *p) { TransformFixture *f=(TransformFixture *)p; CHECK(f->seeks==1 && !f->fail_scene); ++f->bars; }
static void trans_diagnostic(void *p,int fault)
{ TransformFixture *f=(TransformFixture *)p; CHECK(fault>=0 && fault<=MM_TRANSFORM_BAD_LIFETIME); ++f->sub.diagnostic_count; }
static void moved(void *p,int value)
{ TransformFixture *f=(TransformFixture *)p; CHECK(!f->sub.base.reserves); ++f->outputs; f->output_value=value; }
static MMActorTransformEditServices init_transform(TransformFixture *f)
{
    MMActorTransformEditServices s;
    memset(f,0,sizeof(*f)); memset(&s,0,sizeof(s)); s.subroute=sub_init(&f->sub);
    f->sub.base.events=0; add(&f->sub,0,1); append(&f->sub.base,MM_ACTOR_ACTION,0,0,1); f->sub.base.bytes[1]=8;
    f->sub.base.state.location.irpt=0; f->sub.base.state.location.dwrOffset=f->sub.base.state.location.dnfrm=0;
    f->sub.base.state.firstEventInFrame=0; f->sub.base.state.actionEvent=1; f->sub.base.state.celCount=4;
    f->sub.base.recording=0; f->present=1; f->scene_frame=2;
    s.subroute.route.edits.tables.insert_event=trans_insert; s.subroute.route.edits.scene_frame=scene_frame;
    s.subroute.route.edits.tables.reserve_events=trans_reserve;
    s.subroute.action.sounds.edits=s.subroute.route.edits;
    s.fill.edits=s.subroute.route.edits; s.fill.lock_events=lock; s.fill.unlock_events=unlock; s.fill.payload_view=view;
    s.scene_present=present; s.normalise=normalise; s.distance=distance; s.publish_origin=origin;
    s.seek_scene=seek_scene; s.scrollbars=bars; s.diagnostic=trans_diagnostic;
    return s;
}
static int scale(TransformFixture *f,MMI32 value,const MMActorTransformEditServices *s)
{ return mm_actor_transform_scale(&f->sub.base.state,&f->sub.base.sounds,f,f,7,value,&tables,s); }
static int rotate(TransformFixture *f,int world,unsigned short angle,const MMActorTransformEditServices *s)
{ return mm_actor_transform_rotate(&f->sub.base.state,&f->sub.base.sounds,f,f,7,angle,0,0,1,world,&tables,s); }
static int move_route(TransformFixture *f,const MMActorPoint *delta,MMU32 flags,const MMActorTransformEditServices *s)
{
    MMActorMoveResult result; memset(&result,0,sizeof(result)); result.context=f; result.publish=moved;
    return mm_actor_transform_move(&f->sub.base.state,&f->sub.base.sounds,f,f,7,&f->origin,delta,flags,&result,&tables,s);
}
static void scale_test(void)
{
    TransformFixture f; MMActorTransformEditServices s; MMActorState before;
    MMActorStretch stretch={INT_MAX,0,ONE}; int failure;
    s=init_transform(&f); CHECK(scale(&f,INT_MAX,&s) && f.sub.base.state.transform.rScaleStep==655359L);
    CHECK(f.sub.dirty_state && f.sub.base.invalidated==1 && f.sub.locates==1 && !f.locks); done(&f.sub);
    s=init_transform(&f); CHECK(scale(&f,-ONE,&s) && f.sub.base.state.transform.rScaleStep==16384); done(&f.sub);
    s=init_transform(&f); f.sub.base.state.position.dxr=1234; append(&f.sub.base,MM_ACTOR_TWEAK,1,0,3);
    CHECK(scale(&f,ONE/2,&s) && f.sub.base.events==4 && f.sub.base.state.position.dxr==1234); done(&f.sub);
    s=init_transform(&f); f.sub.base.state.transform.rScaleStep=2*ONE; f.sub.base.state.position.dxr=1234;
    append(&f.sub.base,MM_ACTOR_TWEAK,1,0,3); owned(&f.sub,1,3);
    CHECK(scale(&f,ONE/2,&s) && f.sub.base.events==4 && f.sub.base.state.position.dxr==0 && f.sub.refs==1); done(&f.sub);
    for (failure=0;failure<2;++failure)
    {
        s=init_transform(&f); before=f.sub.base.state;
        if (failure) f.sub.base.fail_apply=1; else f.sub.base.fail_reserve=1;
        CHECK(!scale(&f,ONE/2,&s) && !f.sub.locates && !f.sub.base.invalidated);
        if (failure) CHECK(f.sub.base.state.transform.rScaleStep==ONE/2 && f.sub.base.events==3);
        else CHECK(!memcmp(&before,&f.sub.base.state,sizeof(before)) && f.sub.base.events==2);
        done(&f.sub);
    }
    s=init_transform(&f); f.present=0;
    CHECK(scale(&f,ONE/2,&s) && !f.sub.dirty_state && !f.sub.base.invalidated); done(&f.sub);
    s=init_transform(&f);
    CHECK(mm_actor_transform_pull(&f.sub.base.state,&f.sub.base.sounds,&f,&f,7,&stretch,&tables,&s));
    CHECK(f.sub.base.state.transform.aevpull.rScaleX==262143L && f.sub.base.state.transform.aevpull.rScaleY==16384 &&
          f.sub.base.state.transform.aevpull.rScaleZ==ONE && f.reserve_count==1 && f.reserve_bytes==12); done(&f.sub);
}
static void rotate_normalize_test(void)
{
    TransformFixture f; MMActorTransformEditServices s; MMActorState before; MMActorMatrix matrix;
    s=init_transform(&f); before=f.sub.base.state;
    CHECK(rotate(&f,1,0,&s) && !f.sub.base.reserves && !f.sub.locates && !memcmp(&before,&f.sub.base.state,sizeof(before))); done(&f.sub);
    s=init_transform(&f); CHECK(rotate(&f,0,0,&s) && f.sub.base.reserves==1 && f.sub.locates==1 && f.sub.base.events==3); done(&f.sub);
    s=init_transform(&f); CHECK(rotate(&f,1,0x4000,&s) && f.normalises==1 && f.reserve_count==1 && f.reserve_bytes==48);
    memcpy(&matrix,f.sub.base.payload[2],sizeof(matrix)); CHECK(matrix.m[3][1]==1234); done(&f.sub);
    s=init_transform(&f); f.fail_event=1;
    CHECK(rotate(&f,0,0x4000,&s) && f.sub.diagnostic_count==1 && f.sub.locates==1 && !f.sub.base.save_state.autosaveDirty && f.sub.base.events==2); done(&f.sub);
    s=init_transform(&f); f.sub.base.fail_reserve=1; CHECK(!rotate(&f,0,1,&s) && !f.sub.locates); done(&f.sub);
    s=init_transform(&f); f.sub.base.state.transform.rScaleStep=2*ONE;
    CHECK(mm_actor_transform_normalize(&f.sub.base.state,&f.sub.base.sounds,&f,&f,7,3,&tables,&s));
    CHECK(f.reserve_count==3 && f.reserve_bytes==64 && f.sub.base.state.transform.rScaleStep==ONE && f.sub.base.invalidated==1);
    CHECK(f.sub.base.state.transform.aevpull.rScaleX==ONE && f.sub.base.state.transform.aevpull.rScaleY==ONE && !f.locks); done(&f.sub);
    s=init_transform(&f);
    CHECK(mm_actor_transform_normalize(&f.sub.base.state,&f.sub.base.sounds,&f,&f,7,0,&tables,&s));
    CHECK(f.reserve_count==3 && !f.reserve_bytes && f.sub.locates==1 && !f.sub.base.save_state.autosaveDirty); done(&f.sub);
}
static void movement_test(void)
{
    TransformFixture f; MMActorTransformEditServices s; MMActorPoint delta={0,0,0};
    MMActorEntrance entrance; MMActorMatrix matrix; int scope;
    s=init_transform(&f); CHECK(move_route(&f,&delta,0,&s) && f.outputs==1 && !f.output_value && !f.sub.base.reserves); done(&f.sub);
    s=init_transform(&f); delta.dxr=ONE; f.sub.base.fail_reserve=1; f.require_output=1;
    CHECK(!move_route(&f,&delta,0,&s) && f.output_value && !f.sub.base.save_state.autosaveDirty && !f.sub.locates); done(&f.sub);
    s=init_transform(&f); delta.dxr=0; delta.dyr=-ONE;
    CHECK(move_route(&f,&delta,MM_MOVE_GROUND,&s) && f.output_value && !f.sub.locates && f.sub.base.save_state.autosaveDirty);
    CHECK(!f.sub.base.state.subrouteTranslation.dyr && f.reserve_count==2 && f.reserve_bytes==60); done(&f.sub);
    delta.dxr=ONE; delta.dyr=0;
    for (scope=0;scope<3;++scope)
    {
        s=init_transform(&f); owned(&f.sub,0,1); f.sub.base.state.nextEvent=3;
        CHECK(move_route(&f,&delta,scope==0?0:scope==1?MM_MOVE_SUBROUTE:MM_MOVE_SCENE|MM_MOVE_SUBROUTE,&s));
        CHECK(f.sub.refs==1 && f.sub.base.state.routeTranslation.dxr==ONE && f.sub.locates==1);
        memcpy(&entrance,f.sub.base.payload[0],sizeof(entrance));
        CHECK(entrance.translation.dxr==(scope==1?ONE:0) && f.origins==(scope==2) && f.sub.base.events==(scope==0?4:3));
        done(&f.sub);
    }
    s=init_transform(&f); f.sub.base.state.addEvent=-1;
    CHECK(!move_route(&f,&delta,0,&s) && f.output_value && !f.sub.base.save_state.autosaveDirty && !f.sub.locates); done(&f.sub);
    s=init_transform(&f); f.sub.text=1;
    CHECK(move_route(&f,&delta,MM_MOVE_ORIENT|MM_MOVE_SUBROUTE,&s) && !f.distances); done(&f.sub);
    s=init_transform(&f); f.sub.base.state.actionFlags=MM_ACTOR_ROTATE_Y;
    mm_matrix_identity(&matrix); append(&f.sub.base,MM_ACTOR_ROTATE_FORWARD,0,0,1);
    f.sub.base.bytes[2]=48; memcpy(f.sub.base.payload[2],&matrix,48); f.sub.base.state.nextEvent=3;
    CHECK(move_route(&f,&delta,MM_MOVE_ORIENT|MM_MOVE_SUBROUTE,&s) && f.distances==2 && f.sub.base.events==4);
    CHECK(f.sub.base.state.subrouteTranslation.dxr>0 && f.sub.base.state.subrouteTranslation.dxr<ONE);
    CHECK(f.sub.base.event[3].aet==MM_ACTOR_ROTATE_HERE); done(&f.sub);
    s=init_transform(&f); f.sub.base.state.actionFlags=MM_ACTOR_ROTATE_Y;
    append(&f.sub.base,MM_ACTOR_ROTATE_FORWARD,0,0,1); f.sub.base.bytes[2]=48; memcpy(f.sub.base.payload[2],&matrix,48);
    f.sub.base.state.nextEvent=3; f.fail_event=1;
    CHECK(!move_route(&f,&delta,MM_MOVE_ORIENT,&s) && f.sub.diagnostic_count==1 && !f.sub.locates && f.sub.base.events==3);
    memcpy(&entrance,f.sub.base.payload[0],sizeof(entrance)); CHECK(entrance.y>0 && !f.origin.dxr); done(&f.sub);
    s=init_transform(&f); delta.dxr=0; delta.dyr=-2*ONE; f.sub.base.state.routeTranslation.dyr=ONE;
    CHECK(mm_actor_transform_tweak(&f.sub.base.state,&f.sub.base.sounds,&f,&f,7,&delta,MM_MOVE_GROUND,&tables,&s));
    CHECK(f.sub.base.state.position.dyr==-ONE && f.sub.locates==1); done(&f.sub);
}
static MMActorTransformEditServices time_init(TransformFixture *f)
{
    MMActorTransformEditServices s=init_transform(f); int i;
    const int frames[]={5,6,10,11,18,19};
    f->sub.base.events=0;
    for (i=0;i<3;++i)
    {
        add(&f->sub,i,frames[i*2]); append(&f->sub.base,MM_ACTOR_FREEZE,i,0,frames[i*2+1]);
        f->sub.base.event[i*2+1].rtel.dnfrm=1; f->sub.base.payload[i*2+1][0]=1; f->sub.base.point[i].dwr=0;
    }
    f->sub.base.state.addEvent=2; f->sub.base.state.nextEvent=4; f->sub.base.state.frame=f->scene_frame=11;
    f->sub.base.state.location.irpt=1; f->sub.base.state.location.dnfrm=1; f->sub.base.range.first=5; f->sub.base.range.last=19;
    return s;
}
static int idle(void *p) { (void)p; return 0; }
static void notice(void *p, int kind, int value)
{
    TransformFixture *f = p;
    if (f->restoring && kind == MM_SCENE_SOUND_INDICATOR)
    {
        CHECK(value == 0 && f->discarded == 1 && !f->sounds.count && !f->refreshed);
        CHECK(f->scene.data.currentFrame == 11 && f->scene.data.lastFrame == 19);
        CHECK(f->scene.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
        ++f->indicator;
    }
    if (kind == MM_SCENE_INVALIDATE_VIEWS_AND_SCROLLBARS)
    {
        CHECK(f->restoring && f->indicator == 1);
        ++f->refreshed;
    }
}
static void retain_sound(void *p) { (void)p; }
static void discard_sound(void *p) { ++((TransformFixture *)p)->discarded; }
static int seek_caption(void *p, MMTextBoxRuntimeApply apply, void *request)
{
    TransformFixture *f = p;
    MMI32 frame = *(const MMI32 *)request;
    (void)apply;
    CHECK(frame == f->scene.data.currentFrame && f->scene.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    if (!f->restoring)
    {
        CHECK(f->sub.base.invalidated == 1 && f->sub.base.view.frame == frame);
        ++f->seeks;
    }
    f->actor.runtime.state.frame = frame;
    f->actor.runtime.state.cel = 99;
    f->actor.runtime.recording.timestamp = 123;
    return !f->fail_scene;
}
static void bind_scene(void *p, MMSceneRuntimeServices *out)
{
    TransformFixture *f = p;
    MMSceneRuntimeServices scene = {0};
    scene.context = f;
    scene.events.owner = &f->scene;
    scene.events.sound_playback.queue = &f->sounds;
    scene.events.with_caption = seek_caption;
    scene.playing = scene.recording = idle;
    scene.notice = notice;
    *out = scene;
}
static void live_time_test(void)
{
    TransformFixture f;
    MMActorTransformEditServices s;
    MMSceneMemberList *captions;
    MMFrameSoundRequest request = {0};
    int failure;
    for (failure = 0; failure < 2; ++failure)
    {
        s = time_init(&f);
        f.fail_scene = failure;
        f.scene.data.firstFrame = 5;
        f.scene.data.currentFrame = 11;
        f.scene.data.lastFrame = 19;
        f.caption = &f;
        captions = &f.scene.members[MM_SCENE_TEXTS];
        captions->count = 1;
        captions->storage.buffers[0].data = (unsigned char *)&f.caption;
        s.seek_scene = NULL;
        s.subroute.live = &f.actor;
        s.subroute.bind_scene_runtime = bind_scene;
        CHECK(mm_actor_transform_time(&f.sub.base.state,&f,&f,9,&tables,&s) == !failure);
        CHECK(f.scene.data.currentFrame == 20 && f.scene.data.lastFrame == 20);
        CHECK(f.sub.base.state.frame == 20 && f.sub.base.state.cel == 99 && f.bars == !failure);
        CHECK(f.scene.runtime.publication.phase == (failure ? MM_MOVIE_FRAME_PARTIAL : MM_MOVIE_FRAME_COMMITTED));
        CHECK(mm_frame_sound_queue_init(&f.sounds, NULL, retain_sound, discard_sound, 0));
        f.sounds.duration = MM_FRAME_SOUND_SHORT;
        request.sound = &f;
        request.queued = 1;
        CHECK(mm_frame_sound_queue_enqueue(&f.sounds, &request, 0) && f.sounds.count == 1);
        f.restoring = f.fail_scene = 1;
        mm_actor_edit_restore_scene(11, 19, &s.subroute);
        CHECK(f.indicator == 1 && f.refreshed == 1 && f.scene.data.lastFrame == 19);
        mm_frame_sound_queue_dispose(&f.sounds);
        done(&f.sub);
    }
}
static void time_test(void)
{
    TransformFixture f; MMActorTransformEditServices s; int failure;
    s=time_init(&f); f.sub.dirty_state=f.sub.fail_resolve=1;
    CHECK(mm_actor_transform_time(&f.sub.base.state,&f,&f,0,&tables,&s) && !f.sub.resolves && !f.seeks && !f.sub.base.invalidated); done(&f.sub);
    s=time_init(&f);
    CHECK(mm_actor_transform_time(&f.sub.base.state,&f,&f,2,&tables,&s) && f.target==13 && f.bars==1);
    CHECK(f.sub.base.event[2].nfrm==12 && f.sub.base.event[3].nfrm==13 && f.sub.base.event[4].nfrm==18 && f.sub.base.range.last==19); done(&f.sub);
    s=time_init(&f);
    CHECK(mm_actor_transform_time(&f.sub.base.state,&f,&f,-4,&tables,&s) && f.target==7 && f.bars==1);
    CHECK(f.sub.base.event[2].nfrm==6 && f.sub.base.event[0].nfrm==4 && f.sub.base.range.first==4 && f.sub.base.range.last==19); done(&f.sub);
    for (failure=0;failure<2;++failure)
    {
        s=time_init(&f); f.fail_scene=failure;
        CHECK(mm_actor_transform_time(&f.sub.base.state,&f,&f,9,&tables,&s)==!failure);
        CHECK(f.sub.base.event[4].nfrm==21 && f.sub.base.event[5].nfrm==22 && f.sub.base.range.last==22 && f.bars==!failure);
        if (failure) CHECK(f.sub.base.state.cel==99 && f.sub.base.state.frame==20);
        done(&f.sub);
    }
    s=time_init(&f); f.sub.dirty_state=f.sub.fail_resolve=1;
    f.sub.base.event[1].aet=MM_ACTOR_STEP; f.sub.base.payload[1][0]=-ONE;
    CHECK(mm_actor_transform_time(&f.sub.base.state,&f,&f,1,&tables,&s) && f.sub.diagnostic_count==1 && f.sub.resolves==1 && f.seeks==1); done(&f.sub);
}
int main(void)
{ scale_test(); rotate_normalize_test(); movement_test(); time_test(); live_time_test(); puts("actor transform/time editing checks passed"); return 0; }
