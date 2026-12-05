#ifndef MM_ENGINE_SCROLLBAR_H
#define MM_ENGINE_SCROLLBAR_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_SCROLLBAR_THUMB_MAX = 20000 };

typedef struct MMScrollbar
{
    MMI32 value, minimum, maximum;
    int sent_end;
} MMScrollbar;

/* Zero initialization gives a collapsed range at zero. Setters return true
 * when the clamped value or range changes. An inverted range collapses to its minimum. */
int mm_scrollbar_set_range(MMScrollbar *, MMI32 value, MMI32 minimum, MMI32 maximum);
int mm_scrollbar_set_value(MMScrollbar *, MMI32 value);
/* Both conversions truncate in the direction of the minimum. */
MMI32 mm_scrollbar_thumb(const MMScrollbar *);
MMI32 mm_scrollbar_track_value(const MMScrollbar *, MMI32 thumb);

/* Win32 scrollbar notification order. The native adapter checks the values
 * against its SDK before passing messages through. */
enum MMScrollbarInput
{
    MM_SCROLLBAR_LINE_UP,
    MM_SCROLLBAR_LINE_DOWN,
    MM_SCROLLBAR_PAGE_UP,
    MM_SCROLLBAR_PAGE_DOWN,
    MM_SCROLLBAR_THUMB_POSITION,
    MM_SCROLLBAR_THUMB_TRACK,
    MM_SCROLLBAR_TOP,
    MM_SCROLLBAR_BOTTOM,
    MM_SCROLLBAR_END
};

typedef struct MMScrollbarCommand
{
    MMI32 id, argument, track_value;
} MMScrollbarCommand;

/* A step is delivered immediately. A final position is queued for recording.
 * Acknowledge the final command after enqueueing it so END can suppress a
 * duplicate. A zero result leaves the command untouched. */
int mm_scrollbar_track(MMScrollbar *, MMI32 input, MMI32 thumb, MMScrollbarCommand *);
void mm_scrollbar_end_sent(MMScrollbar *);

#ifdef __cplusplus
}
#endif
#endif
