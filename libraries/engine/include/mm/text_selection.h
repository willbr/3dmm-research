#ifndef MM_ENGINE_TEXT_SELECTION_H
#define MM_ENGINE_TEXT_SELECTION_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMTextSelection
{
    MMI32 anchor, focus;
    MMU32 timestamp;
    int visible;
} MMTextSelection;

typedef struct MMTextSelectionServices
{
    int (*prepare)(void *);
    int (*invert)(void *, MMI32 mode);
    int (*invert_range)(void *, MMI32 from, MMI32 to, MMI32 mode);
    int (*now)(void *, MMU32 *);
    int (*blink_interval)(void *, MMU32 *);
} MMTextSelectionServices;

/* Positions include the supplied last position. Drawing callbacks read the
 * live selection. Full redraws publish the new endpoints between inversions.
 * A failed callback leaves completed effects in place. Calls return 1 on
 * change, 0 for no change, or the callback's error status. */
int mm_text_selection_will_change(const MMTextSelection *, MMI32 anchor, MMI32 focus, MMI32 last);
int mm_text_selection_update(MMTextSelection *, MMI32 anchor, MMI32 focus, MMI32 last,
                             MMI32 mode, int defer_draw, const MMTextSelectionServices *, void *);
int mm_text_selection_visibility(MMTextSelection *, int visible, MMI32 mode, int defer_draw, int reset_timestamp,
                                 const MMTextSelectionServices *, void *);
int mm_text_selection_idle(MMTextSelection *, int active, MMI32 inactive_mode, int defer_draw,
                           const MMTextSelectionServices *, void *);

#ifdef __cplusplus
}
#endif
#endif
