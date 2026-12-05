#ifndef MM_ENGINE_KIDSPACE_WORLD_H
#define MM_ENGINE_KIDSPACE_WORLD_H
#include "studio_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMKidspaceWorldStatus
{
    MM_KIDSPACE_WORLD_DUPLICATE_ID = -3,
    MM_KIDSPACE_WORLD_BAD_PARENT = -2,
    MM_KIDSPACE_WORLD_HOST_ERROR = -1,
    MM_KIDSPACE_WORLD_UNAVAILABLE = 0,
    MM_KIDSPACE_WORLD_READY = 1
};

/* Queries return true, false or MM_KIDSPACE_WORLD_HOST_ERROR. */
typedef int (*MMKidspaceWorldContains)(void *context, void *object);

typedef struct MMKidspaceWorldServices
{
    MMKidspaceWorldContains contains;
    int (*unique_handler)(void *context, long *id);
    /* A positive result means the requested ID is already in use. */
    int (*handler_exists)(void *context, long id);
    /* Fetch transfers one descriptor reference. Create borrows it. */
    int (*fetch_descriptor)(void *context, MMU32 number, MMKidspaceOwner **);
    int (*create_object)(void *context, void *parent, long id, MMKidspaceOwner *, void **);
    int (*release_descriptor)(void *context, MMKidspaceOwner *);
} MMKidspaceWorldServices;

/* An omitted parent selects the world. Explicit parents use the host's
 * containment policy. Outputs are assigned only on success. */
int mm_kidspace_world_parent(void *world, void *requested, MMKidspaceWorldContains, void *context, void **parent);
int mm_kidspace_world_create(void *world, void *parent, long id, MMU32 descriptor,
                             const MMKidspaceWorldServices *, void *context, void **object);

#ifdef __cplusplus
}
#endif
#endif
