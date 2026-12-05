#ifndef MM_ENGINE_KIDSPACE_MODAL_H
#define MM_ENGINE_KIDSPACE_MODAL_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMKidspaceModalServices
{
    /* Callbacks report success with a positive value and host errors with
     * a negative value. Push, creation and the loop may decline with zero. */
    /* Both passes visit the current world. A host can finish a pass after
     * an individual object reports an error. */
    int (*videos)(void *context, int suspend);
    int (*push)(void *context);
    /* Publish an owned world on success. Cleanup releases any published world. */
    int (*create_world)(void *context, void **world);
    int (*sounds)(void *context, int pause);
    int (*route)(void *context, void *world);
    int (*create_topic)(void *context, void *world, MMU32 topic);
    int (*loop)(void *context);
    int (*release_world)(void *context, void *world);
    int (*pop)(void *context);
} MMKidspaceModalServices;

/* A positive result means normal completion of the modal loop. Zero means
 * the topic could not run or the loop ended abnormally. A negative result
 * reports the first host error after restoring the world. */
int mm_kidspace_modal_topic(MMU32 topic, const MMKidspaceModalServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
