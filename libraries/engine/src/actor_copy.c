/* Actor copying converted from engine actredit.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/actor_copy.h"
#include <stddef.h>

static void publish(MMActorOwnerResult *out, void *actor)
{
    out->actor = actor;
    if (out->publish)
        out->publish(out->context, actor);
}

static MMActorOwner *create_copy(const MMActorOwner *source, MMActorOwnerResult *out, const MMActorCreateServices *s)
{
    void *actor = mm_actor_create(&source->runtime.template_tag, s);
    publish(out, actor);
    return actor ? s->owner.owner(s->owner.context, actor) : NULL;
}

static int fail(MMActorOwnerResult *out, const MMActorOwnerServices *s)
{
    s->release(s->context, out->actor);
    publish(out, NULL);
    return 0;
}

static int resolve_sound(void *scene, MMActorSound *sound, const MMActorCopyServices *s)
{
    if (s->movie_sound)
    {
        const MMMovieSoundServices movie = s->movie_sound(scene);
        return mm_movie_sound_resolve(&sound->tag, sound->child, MM_SOUND_NO_SCENE, NULL, &movie);
    }
    return s->resolve_sound(s->context, sound);
}

static int insert(MMActorOwner *target, MMActorEventTable *source, MMI32 i, MMI32 added,
                  const void *replacement, const MMActorEvent *event, const MMActorEditServices *edits)
{
    const void *payload;
    MMI32 bytes;
    int ok;
    mm_actor_events_lock(source);
    payload = mm_actor_events_payload(source, i, &bytes);
    ok = mm_actor_edit_insert(&target->runtime.state, added, bytes, replacement ? replacement : payload,
                              event, 0, edits);
    mm_actor_events_unlock(source);
    return ok;
}

static int copy_actor(MMActorOwner *source, MMActorOwner *target, int entire, int postponed,
                      const MMActorCopyServices *s)
{
    const MMActorState state = source->runtime.state;
    const MMActorMotionServices motion = mm_actor_track_motion_services();
    const MMActorPath *route = source->track.route;
    MMActorEventTable *events = source->track.events;
    const MMActorOwnerServices *owner = &s->create.owner;
    MMActorEvent event;
    MMActorSound sound;
    MMActorRoutePoint point;
    MMActorEditServices edits = {0};
    MMI32 i, limit, node, action[2], added;
    const void *replacement;

    edits.tables = mm_actor_edit_tables(target->track.events, owner->tags);
    mm_actor_path_get(route, state.location.irpt, &point);
    point.dwr = mm_fixed_sub(point.dwr, state.location.dwrOffset);
    for (i = state.addEvent; i < state.nextEvent; ++i)
    {
        mm_actor_events_get_fixed(events, i, &event);
        replacement = NULL;
        switch (event.aet)
        {
        case MM_ACTOR_ACTION:
            mm_actor_events_get_payload(events, i, action);
            action[1] = state.cel;
            replacement = action;
            break;
        case MM_ACTOR_ADD: case MM_ACTOR_COSTUME: case MM_ACTOR_STRETCH:
        case MM_ACTOR_SIZE: case MM_ACTOR_ROTATE_FORWARD: case MM_ACTOR_FREEZE:
        case MM_ACTOR_STEP: case MM_ACTOR_MOVE:
            break;
        case MM_ACTOR_SOUND:
            mm_actor_events_get_payload(events, i, &sound);
            if (!resolve_sound(source->runtime.scene, &sound, s))
                return 0;
            mm_actor_events_set_payload(events, i, &sound);
            if (sound.cel == -1 && i >= state.firstEventInFrame)
                break;
            if (i > state.actionEvent && sound.cel != -1)
                break;
            continue;
        case MM_ACTOR_TWEAK: case MM_ACTOR_ROTATE_HERE:
            if (i >= (postponed ? state.nextEvent : state.firstEventInFrame))
                break;
            continue;
        case MM_ACTOR_REMOVE:
            continue;
        default:
            s->unknown_event(s->context);
            break;
        }
        event.rtel.irpt = event.rtel.dwrOffset = event.rtel.dnfrm = 0;
        added = mm_actor_events_count(target->track.events);
        if (!insert(target, events, i, added, replacement, &event, &edits))
            return 0;
        mm_actor_edit_merge(&target->runtime.state, &target->sounds, target->track.events, target->runtime.actor,
                            0, added, NULL, &motion, &edits);
    }
    for (i = state.nextEvent; i < mm_actor_events_count(events); ++i)
    {
        mm_actor_events_get_fixed(events, i, &event);
        added = mm_actor_events_count(target->track.events);
        if (!entire && event.aet == MM_ACTOR_ADD && added > 0)
            break;
        event.rtel.irpt -= state.location.irpt;
        if (!event.rtel.irpt)
        {
            if (event.rtel.dwrOffset == state.location.dwrOffset)
            {
                event.rtel.dwrOffset = 0;
                event.rtel.dnfrm = event.rtel.dnfrm < state.location.dnfrm ? 0 : event.rtel.dnfrm - state.location.dnfrm;
            }
            else
                event.rtel.dwrOffset = point.dwr ? mm_fixed_sub(event.rtel.dwrOffset, state.location.dwrOffset) : 0;
        }
        if (!insert(target, events, i, added, NULL, &event, &edits))
            return 0;
    }
    if (!mm_actor_path_insert(target->track.route, 0, &point))
        return 0;
    limit = mm_actor_path_count(route);
    if (state.location.irpt + 1 < limit)
    {
        if (!entire)
            for (node = state.location.irpt; node < limit; ++node)
            {
                mm_actor_path_get(route, node, &point);
                if (!point.dwr)
                {
                    limit = node + 1;
                    break;
                }
            }
        i = limit - (state.location.irpt + 1);
        if (mm_array_set_count(&target->track.route->rows, 1 + i) != MM_STORAGE_OK)
            return 0;
        mm_actor_path_copy(target->track.route, 1, route, state.location.irpt + 1, i);
    }
    else
    {
        point.dwr = 0;
        mm_actor_path_put(target->track.route, 0, &point);
    }
    return 1;
}

int mm_actor_copy(MMActorOwner *source, int entire, int postponed,
                  MMActorOwnerResult *out, const MMActorCopyServices *s)
{
    MMActorOwner *target = create_copy(source, out, &s->create);
    if (!target)
        return 0;
    if (!copy_actor(source, target, entire, postponed, s))
        return fail(out, &s->create.owner);
    mm_actor_owner_rewind(out->actor, &s->create.owner);
    return 1;
}

static int copy_route(const MMActorOwner *source, MMActorPath *path, int entire, const MMActorCopyServices *s)
{
    const MMActorLocation location = source->runtime.state.location;
    const MMActorMotionServices motion = mm_actor_track_motion_services();
    MMActorPath *route = source->track.route;
    MMActorRoutePoint point, node, next;
    MMActorPoint delta;
    MMI32 i, limit, count;
    mm_actor_route_position(route, &location, &point.xyz, &motion);
    mm_actor_path_get(route, location.irpt, &node);
    point.dwr = 0;
    limit = mm_actor_path_count(route);
    if (!location.dwrOffset)
        point.dwr = node.dwr;
    else if (node.dwr > 0 && location.irpt < limit - 1)
    {
        mm_actor_path_get(route, location.irpt + 1, &next);
        delta.dxr = mm_fixed_sub(next.xyz.dxr, point.xyz.dxr);
        delta.dyr = mm_fixed_sub(next.xyz.dyr, point.xyz.dyr);
        delta.dzr = mm_fixed_sub(next.xyz.dzr, point.xyz.dzr);
        point.dwr = s->distance(s->context, &delta);
        if (!point.dwr)
            point.dwr = 1;
    }
    if (!mm_actor_path_insert(path, 0, &point))
        return 0;
    if (entire || point.dwr)
    {
        if (!entire)
            for (i = location.irpt + 1; i < limit; ++i)
            {
                mm_actor_path_get(route, i, &point);
                if (!point.dwr)
                {
                    limit = i + 1;
                    break;
                }
            }
        count = limit - (location.irpt + 1);
        if (count > 0 && !mm_actor_path_reserve(path, count))
            return 0;
        for (i = location.irpt + 1; i < limit; ++i)
        {
            mm_actor_path_get(route, i, &point);
            if (!mm_actor_path_insert(path, i - location.irpt, &point))
                return 0;
        }
    }
    return 1;
}

int mm_actor_copy_route(const MMActorOwner *source, int entire, MMActorOwnerResult *out,
                        const MMActorCopyServices *s)
{
    MMActorOwner *target = create_copy(source, out, &s->create);
    if (!target)
        return 0;
    if (!copy_route(source, target->track.route, entire, s))
        return fail(out, &s->create.owner);
    mm_actor_owner_rewind(out->actor, &s->create.owner);
    return 1;
}

int mm_actor_copy_revision(MMActorOwner *source, MMActorRevision *out, int entire, int postponed,
                            const MMActorCopyServices *s)
{
    MMActorOwner target;
    const MMActorCreateServices *create = &s->create;
    const MMActorMotionServices motion = mm_actor_track_motion_services();
    int copied = 0;
    mm_actor_owner_init(&target);
    if (mm_actor_prepare_owner(&target, &source->runtime.template_tag, create))
    {
        mm_actor_state_rewind(&target.runtime.state, target.track.route, &motion);
        copied = create->action_flags(create->owner.context, target.runtime.template_object, 0,
                                      &target.runtime.state.actionFlags) &&
                 copy_actor(source, &target, entire, postponed, s);
    }
    if (copied)
        mm_actor_revision_take(out, &target);
    mm_actor_owner_release_resources(&target, &create->owner);
    return copied;
}

MMActorPath *mm_actor_copy_path(const MMActorOwner *source, const MMActorCopyServices *s)
{
    MMActorPath *path = mm_actor_path_create(&s->create.track_allocator, 32, s->create.trash_unused);
    if (path && !copy_route(source, path, 0, s))
    {
        mm_actor_path_release(path);
        return NULL;
    }
    return path;
}
