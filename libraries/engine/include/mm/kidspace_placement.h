#ifndef MM_ENGINE_KIDSPACE_PLACEMENT_H
#define MM_ENGINE_KIDSPACE_PLACEMENT_H
#include "studio_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize to zero. The placement owns a reference to its representation. */
typedef struct MMKidspacePlacement
{
    void *representation;
    MMI32 registration_x, registration_y;
    MMI32 preferred_width, preferred_height;
    MMI32 defer_depth;
    int dirty, streaming;
    /* Last graphical resource installed by mm_kidspace_rep_change. */
    MMU32 resource_type, resource_number;
} MMKidspacePlacement;

typedef struct MMKidspacePlacementServices
{
    void (*retain)(void *context, void *representation);
    void (*release)(void *context, void *representation);
    int (*stream)(void *context, void *representation, int streaming);
    int (*measure)(void *context, void *representation, MMI32 width, MMI32 height, MMPixelRect *bounds);
    int (*parent_bounds)(void *context, MMPixelRect *bounds);
    int (*position)(void *context, const MMPixelRect *bounds);
    int (*rewind)(void *context, void *representation);
    int (*play)(void *context, void *representation);
} MMKidspacePlacementServices;

enum MMKidspacePlacementDeferral
{
    MM_KIDSPACE_PLACEMENT_UNBALANCED = -1,
    MM_KIDSPACE_PLACEMENT_KEEP = 0,
    MM_KIDSPACE_PLACEMENT_REFRESH = 1
};

/* Report when the outermost deferral ends with a pending update. The host
 * refreshes through its representation setter, including overrides. */
enum MMKidspacePlacementDeferral mm_kidspace_placement_defer(MMKidspacePlacement *, int defer);
void mm_kidspace_placement_registration(const MMKidspacePlacement *, MMI32 left, MMI32 top, MMI32 *x, MMI32 *y);
/* A zero callback result stops the operation. Preparation failure leaves
 * the old representation owned. Successful preparation publishes the new
 * representation before reading the parent bounds or setting position. */
int mm_kidspace_placement_set(MMKidspacePlacement *, void *representation, MMI32 dx, MMI32 dy,
                              const MMKidspacePlacementServices *, void *context);
int mm_kidspace_placement_stream(MMKidspacePlacement *, int streaming, const MMKidspacePlacementServices *,
                                 void *context);
void mm_kidspace_placement_release(MMKidspacePlacement *, const MMKidspacePlacementServices *, void *context);

struct MMKidspaceAnimation;
struct MMKidspaceAnimationServices;

typedef struct MMKidspaceRepresentationRequest
{
    MMU32 slot, type, flags;
    MMI32 dx, dy;
} MMKidspaceRepresentationRequest;

typedef struct MMKidspaceRepresentationServices
{
    MMKidspaceSelectionServices selection;
    /* Install borrows the factory reference. Release drops it on either
     * outcome and can run after the Kidspace object has been removed. */
    int (*install)(void *context, void *representation, MMI32 dx, MMI32 dy);
    void (*release)(void *context, void *representation);
    int (*bounds)(void *context, MMPixelRect *);
    int (*position)(void *context, const MMPixelRect *);
    int (*mouse_sound)(void *context, MMU32 slot);
} MMKidspaceRepresentationServices;

/* A nil slot skips selection. Publish selected only after a complete change.
 * An action returns zero if the object was removed or negative on host error. */
int mm_kidspace_rep_change(MMKidspacePlacement *, struct MMKidspaceAnimation *, MMResourceCache *,
                           const MMResourceObject *descriptor, const MMKidspaceRepresentationRequest *,
                           const struct MMKidspaceAnimationServices *, const MMKidspaceRepresentationServices *,
                           void *context, int *selected);

#ifdef __cplusplus
}
#endif
#endif
