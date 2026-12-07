/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    actrsave.cpp: Actor load/save code

    Primary Author: ******
    Review Status: REVIEWED - any changes to this file must be reviewed!

    Here's the chunk hierarchy:

    Actor // contains an MMActorHeader (origin, actor ID, lifetime, template tag)
     |
     +---PATH (chid 0) // _pglxyz (actor path)
     |
     +---GGAE (chid 0) // _owner.track.events (actor events)
     |
     +---MTRL children for embedded costume events


***************************************************************************/
#include "soc.h"
#include "mm/movie_session.h"
#include "mm/actor_persistence.h"
#include "mm/movie_sound.h"
#include "mm/scene_data.h"
#include "mm/scene_store.h"
#include <exception>
ASSERTNAME

/***************************************************************************
    Bind the live actor owner and timeline for the scene archive writer.
***************************************************************************/
void Actor::_BindSceneStore(MMSceneStoreActor *store)
{
    AssertThis(0);

    static_assert(ksidUseCrf == 0 && kctgActr == MM_ACTOR_CHUNK && kctgScen == MM_SCENE_CHUNK &&
                  kctgPath == MM_ACTOR_ROUTE_CHUNK && kctgGgae == MM_ACTOR_EVENTS_CHUNK &&
                  kctgMsnd == MM_SOUND_CHUNK, "actor archive constants");

    store->owner = &_owner;
    store->timeline = _TimelineServices();
#ifdef DEBUG
    store->missing_first_frame = [](void *) { Warn("Saving an actor who has no first frame number"); };
#else
    store->missing_first_frame = nullptr;
#endif
}

/***************************************************************************
    Read the actor data from disk, (re-)construct the actor, and return a
    pointer to it.
***************************************************************************/
MMActorLoadServices Actor::_SceneLoadServices(const MMStorageAllocator *allocator, void *exception)
{
    MMActorLoadServices services = {};
    services.context = exception;
    services.tags = mm_tag_local_cache_services();
    services.allocator = allocator;
    services.trash_unused = DebugShip(1, 0);
    services.create = [](void *context, MMActorOwner **owner) -> void * {
        try
        {
            auto actor = NewObj Actor;
            if (actor)
                *owner = &actor->_owner;
            return actor;
        }
        catch (...)
        {
            *static_cast<std::exception_ptr *>(context) = std::current_exception();
            return nullptr;
        }
    };
    services.release = [](void *, void *p) { static_cast<PActor>(p)->Release(); };
    services.fetch_template = [](void *context, const MMTag *tag) -> void * {
        try
        {
            return _FetchTemplate(nullptr, tag);
        }
        catch (...)
        {
            *static_cast<std::exception_ptr *>(context) = std::current_exception();
            return nullptr;
        }
    };
    services.timeline = [](void *, void *p) { return static_cast<PActor>(p)->_TimelineServices(); };
    services.diagnostic = [](void *context, int diagnostic) {
        if (*static_cast<std::exception_ptr *>(context))
            return;
        switch (diagnostic)
        {
        case MM_ACTOR_LOAD_TEMPLATE_LINK:
            Bug("where's the child Template?");
            break;
        case MM_ACTOR_LOAD_TEMPLATE_SOURCE:
            Assert(false, "Invalid template sid");
            break;
        case MM_ACTOR_LOAD_FAILED:
            Warn("PactrRead failed");
            break;
        }
    };
    return services;
}

PActor Actor::PactrRead(MMResourceCache *pcrf, ChunkNumber cnoActr)
{
    AssertVarMem(pcrf);
    const auto graph = mm_movie_cache_graph(pcrf);
    if (!graph.access)
        return nullptr;
    const auto allocator = CollectionAllocator();
    std::exception_ptr exception;
    const auto services = _SceneLoadServices(&allocator, &exception);
    auto actor = static_cast<PActor>(mm_actor_load(&graph, cnoActr, pcrf, &services));
    if (exception)
        std::rethrow_exception(exception);
    AssertNilOrPo(actor, 0);
    return actor;
}
