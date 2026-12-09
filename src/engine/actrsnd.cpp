/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    Actor Sound.

    Primary Author: ******
    Status:  Reviewed

***************************************************************************/

#include "soc.h"

ASSERTNAME

/***************************************************************************

    Add a sound event to the actor event list
    For user sounds, the chid must also be fetched for the sound tag
    and stored with the event, since for user sounds, the cno can change
    (eg on scene import)
    Note: the tag is current because the sound browser has just completed building
    a current tag.

***************************************************************************/
MMActorSoundEditServices Actor::_SoundEditServices()
{
    MMActorSoundEditServices s = {};
    s.context = this;
    s.runtime = _SoundServices();
    s.edits = _EventEditServices();
    s.frame_queue = s.runtime.queue;
    s.dirty = [](void *p) { static_cast<Actor *>(p)->_Scene()->MarkDirty(); };
    s.movie_sound = [](void *p) {
        return static_cast<Actor *>(p)->_Scene()->Pmvie()->SoundServices();
    };
    s.sounds_suppressed = [](void *p) { return int((static_cast<Actor *>(p)->_Scene()->GrfScen() & fscenSounds) != 0); };
    s.set_sound_frame = [](void *p) { static_cast<Actor *>(p)->Pscen()->Pmvie()->Pmcc()->SetSndFrame(fTrue); };
    s.midi_error = [](void *) { PushErc(ercSocNoActrMidi); };
    s.default_sound = [](void *p, MMI32 action, MMI32 cel, int *exists, MMTag *value) {
        MMTag tag{};
        const int ok = mm_brender_template_sound(static_cast<Actor *>(p)->_Template(), action, cel, exists, &tag);
        if (ok && *exists)
            *value = tag;
        return ok;
    };
    return s;
}
bool Actor::FSetSnd(MMTag tag, tribool fLoop, tribool fQueue, tribool fMotionMatch, long vlm, long sty)
{
    AssertThis(0);
    AssertIn(sty, 0, styLim);
    static_assert(styMidi == 4 && styNil == 0 && vlmNil == -1, "sound style ABI");
    const auto transaction = _TransactionServices();
    const auto edit = _SoundEditServices();
    ChildChunkID external = 0;
    TrashVar(&external);
    return mm_actor_transaction_sound(this,&tag,fLoop,fQueue,fMotionMatch!=0,vlm,sty,external,
                                      &edit,&transaction)!=0;
}

/***************************************************************************

    Enqueue the sound at event iaev.
    Enter motion match sounds in the smm gl.
    Enter non-motion match sounds in the Msq

***************************************************************************/
MMActorSoundServices Actor::_SoundServices()
{
    MMActorSoundServices services = {};
    services.context = this;
    services.cel_count = [](void *context, MMI32 action, MMI32 *out) {
        return mm_brender_template_cel_count(static_cast<Actor *>(context)->_Template(), action, out);
    };
    services.resolve = [](void *context, MMTag *value, MMU32 child) {
        return int(static_cast<Actor *>(context)->_Scene()->Pmvie()->FResolveSndTag(*value, child));
    };
    services.resolution_failed = [](void *) { Bug("Actrsnd: Expected to resolve snd tag"); };
    services.bad_style = [](void *, MMI32 style, int motion) {
        Assert(style != styMidi || !motion, "No midi motion matching");
        AssertIn(style, stySfx, styLim);
    };
    services.lookup = EngineSound::Lookup();
    services.actor = _owner.runtime.actor;
    const auto scene = _Scene();
    if (const auto movie = scene ? scene->Pmvie() : nullptr)
        services.queue = movie->SoundQueue();
    return services;
}
bool Actor::_FEnqueueSnd(long iaev)
{
    AssertThis(0);
    AssertIn(iaev, 0, mm_actor_events_count(_owner.track.events));
    const auto services = _SoundServices();
    return mm_actor_sound_event(&_owner.sounds, _owner.track.events, iaev, &services) != 0;
}
bool Actor::_FEnqueueSmmInMsq(void)
{
    AssertThis(0);
    const auto services = _SoundServices();
    return mm_actor_sound_motion(&_owner.sounds, _owner.runtime.state.action, _owner.runtime.state.cel, &services) != 0;
}

/***************************************************************************

    Delete old motion sounds in event list

***************************************************************************/
bool Actor::_FRemoveAevMm(long anid)
{
    AssertThis(0);
    auto state = _owner.runtime.state;
    const auto tables = mm_actor_track_motion_services();
    const auto services = _SoundEditServices();
    mm_actor_sound_remove_motion(&state, _owner.track.events, anid, &tables, &services);
    _owner.runtime.state = state;
    return fTrue;
}

/***************************************************************************

    Insert default motion match sounds in event list

***************************************************************************/
bool Actor::_FAddAevDefMm(long anid)
{
    AssertThis(0);
    auto state = _owner.runtime.state;
    const auto tables = mm_actor_track_motion_services();
    const auto services = _SoundEditServices();
    ChildChunkID external = 0; TrashVar(&external);
    bool ok = mm_actor_sound_defaults(&state, &_owner.sounds, _owner.track.events, _owner.runtime.actor, anid, external,
                                            &tables, &services) != 0;
    _owner.runtime.state = state;
    return ok;
}

/***************************************************************************

    Set the Volume for sounds in the current frame of the specified sty

***************************************************************************/
bool Actor::FSetVlmSnd(long sty, bool fMotionMatch, long vlm)
{
    AssertThis(0); AssertIn(sty, 0, styLim); AssertIn(vlm, 0, kvlmFull + 1);
    auto state = _owner.runtime.state;
    const auto tables = mm_actor_track_motion_services();
    const auto services = _SoundEditServices();
    bool ok = mm_actor_sound_volume(&state, &_owner.sounds, _owner.track.events, sty, fMotionMatch, vlm,
                                          &tables, &services) != 0;
    _owner.runtime.state = state;
    return ok;
}

/***************************************************************************

    Query actor for current frame sounds

***************************************************************************/
bool Actor::FQuerySnd(long sty, bool fMotionMatch, MMSoundQuery *out)
{
    AssertThis(0); AssertIn(sty, 0, styLim); AssertVarMem(out);
    const auto state = _owner.runtime.state;
    const auto tables = mm_actor_track_motion_services();
    const auto services = _SoundEditServices();
    return mm_actor_sound_query(&state, &_owner.sounds, _owner.track.events, sty, fMotionMatch,
                                out, &tables, &services) != 0;
}

/***************************************************************************

    Delete a sound in this frame

***************************************************************************/
bool Actor::FDeleteSndCore(long sty, bool fMotionMatch)
{
    AssertThis(0); AssertIn(sty, 0, styLim);
    auto state = _owner.runtime.state;
    const auto tables = mm_actor_track_motion_services();
    const auto services = _SoundEditServices();
    bool ok = mm_actor_sound_delete(&state, &_owner.sounds, _owner.track.events, sty, fMotionMatch,
                                          &tables, &services) != 0;
    _owner.runtime.state = state;
    return ok;
}

/******************************************************************************
    FSoundInFrm
        Enumerates all actor events for current frame looking for a sound
        event.

    Returns: fTrue if a sound event was found, fFalse otherwise

************************************************************ PETED ***********/
bool Actor::FSoundInFrm(void)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto state = _owner.runtime.state;
    const auto tables = mm_actor_track_motion_services();
    return mm_actor_sound_in_frame(&state, _owner.track.events, Pscen()->Nfrm(), &tables) != 0;
}

/******************************************************************************
    Resolve all sound tags

******************************************************************************/
bool Actor::FResolveAllSndTags(ChunkNumber cnoScen)
{
    AssertThis(0);
    const auto tables = mm_actor_track_motion_services();
    const auto services = _SoundEditServices();
    return mm_actor_sound_resolve_all(_owner.track.events, cnoScen, &tables, &services) != 0;
}
