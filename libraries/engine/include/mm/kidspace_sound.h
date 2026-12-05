#ifndef MM_ENGINE_KIDSPACE_SOUND_H
#define MM_ENGINE_KIDSPACE_SOUND_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MM_KIDSPACE_SOUND_NO_CHUNK 0xffffffffUL

struct MMResourceCache;
struct MMResourceObject;

/* Initialize to zero. A deferred request holds a resource key only. */
typedef struct MMKidspaceObjectSound
{
    MMI32 attached, mouse;
    MMU32 defer_depth, pending_type, pending_number;
    int pending;
} MMKidspaceObjectSound;

typedef struct MMKidspaceObjectSoundServices
{
    int (*available)(void *context);
    /* Stop and dispatch return positive on success or negative on host error. */
    int (*stop)(void *context, MMI32 instance);
    int (*dispatch_mouse)(void *context, MMU32 type, MMU32 number);
} MMKidspaceObjectSoundServices;

/* The existing Kidspace playback policy stops the previous instance but
 * suppresses new attached and mouse sounds. A nil chunk clears its instance
 * when the manager is available. Direct mouse requests clear a pending key. */
int mm_kidspace_sound_request(MMKidspaceObjectSound *, int mouse, MMU32 number,
                              const MMKidspaceObjectSoundServices *, void *context);
/* A balanced exit dispatches the last pending key at depth zero. Unbalanced
 * exits return zero. The mouse dispatch applies the direct request policy. */
int mm_kidspace_sound_defer(MMKidspaceObjectSound *, int enter, const MMKidspaceObjectSoundServices *, void *context);
/* Select a descriptor child Wave first, then MIDI. Missing children leave
 * any deferred request in place. */
int mm_kidspace_sound_slot(MMKidspaceObjectSound *, struct MMResourceCache *, const struct MMResourceObject *,
                          MMU32 slot, const MMKidspaceObjectSoundServices *, void *context);
void mm_kidspace_sound_dispose(const MMKidspaceObjectSound *, const MMKidspaceObjectSoundServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
