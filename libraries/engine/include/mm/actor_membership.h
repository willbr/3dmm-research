#ifndef MM_ENGINE_ACTOR_MEMBERSHIP_H
#define MM_ENGINE_ACTOR_MEMBERSHIP_H
#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMActorMembership
{
    MM_ACTOR_MEMBERSHIP_EXISTING = 0,
    MM_ACTOR_MEMBERSHIP_ADDED = 1,
    MM_ACTOR_MEMBERSHIP_REMOVED = 2,
    MM_ACTOR_MEMBERSHIP_DISCARDED = MM_ACTOR_MEMBERSHIP_ADDED | MM_ACTOR_MEMBERSHIP_REMOVED
} MMActorMembership;

typedef enum MMActorMembershipChange
{
    MM_ACTOR_MEMBERSHIP_KEEP,
    MM_ACTOR_MEMBERSHIP_INSERT,
    MM_ACTOR_MEMBERSHIP_ERASE
} MMActorMembershipChange;

/* A null snapshot uses the archived membership. A draft is absent there. */
MMActorMembershipChange mm_actor_membership_change(const MMActorMembership *before, const MMActorMembership *after);

#ifdef __cplusplus
}
#endif
#endif
