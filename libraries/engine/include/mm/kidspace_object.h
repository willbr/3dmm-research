#ifndef MM_ENGINE_KIDSPACE_OBJECT_H
#define MM_ENGINE_KIDSPACE_OBJECT_H
#include "studio_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

enum MMKidspaceObjectStatus
{
    MM_KIDSPACE_OBJECT_REMOVED = -3,
    MM_KIDSPACE_OBJECT_BAD_ID = -2,
    MM_KIDSPACE_OBJECT_HOST_ERROR = -1,
    MM_KIDSPACE_OBJECT_UNAVAILABLE = 0,
    MM_KIDSPACE_OBJECT_READY = 1
};

enum MMKidspaceObjectKind
{
    MM_KIDSPACE_OBJECT_RECTANGLE = 1,
    MM_KIDSPACE_OBJECT_NO_HIT = 2,
    MM_KIDSPACE_OBJECT_NO_CHILD_HIT = 4,
    MM_KIDSPACE_OBJECT_NO_SLIP = 8
};
enum { MM_KIDSPACE_OBJECT_INITIAL_STATE = 1 };

typedef struct MMKidspaceObjectBinding
{
    MMKidspaceOwner *owner;
    MMResourceCache *cache;
    MMKidspaceLocation location;
    int rectangular, no_hit, no_child_hit, no_slip;
} MMKidspaceObjectBinding;

/* On success, transfer one retained reference to both owner and cache.
 * A descriptor without a source cache leaves the output untouched. */
int mm_kidspace_object_bind(MMKidspaceOwner *, long parent_id, MMKidspaceObjectBinding *);

typedef struct MMKidspaceObjectStartupServices
{
    int (*allocate)(void *context, void *parent, long id, void **object);
    int (*initialize)(void *context, void *object, MMKidspaceOwner *);
    /* Zero means the object removed itself while entering the state. */
    int (*enter)(void *context, void *object, short state);
    /* Release the construction reference if the original object is live. */
    int (*discard)(void *context, void *object);
} MMKidspaceObjectStartupServices;

/* The descriptor is borrowed. Publish the new object only after it has
 * initialized and survived its initial state. */
int mm_kidspace_object_create(void *parent, long id, MMKidspaceOwner *, const MMKidspaceObjectStartupServices *,
                              void *context, void **object);

#ifdef __cplusplus
}
#endif
#endif
