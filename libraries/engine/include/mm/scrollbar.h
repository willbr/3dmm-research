#ifndef MM_ENGINE_SCROLLBAR_H
#define MM_ENGINE_SCROLLBAR_H
#include "pixel_paint.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_SCROLLBAR_THUMB_MAX = 20000 };

enum MMScrollbarLayoutFlags
{
    MM_SCROLLBAR_VERTICAL = 1,
    MM_SCROLLBAR_HORIZONTAL = 2,
    MM_SCROLLBAR_SHOW_LEFT = 16,
    MM_SCROLLBAR_SHOW_RIGHT = 32,
    MM_SCROLLBAR_SHOW_TOP = 64,
    MM_SCROLLBAR_SHOW_BOTTOM = 128
};

/* Size is the vertical bar width and horizontal bar height in pixels. An
 * unshown edge overlaps the parent border by one pixel. The start inset
 * reserves room for a splitter before the bar, along its scrolling axis. */
void mm_scrollbar_standard_bounds(MMU32 flags, MMPixelPoint size, MMI32 start_inset,
                                  MMPixelRect *absolute, MMPixelRect *relative);
void mm_scrollbar_client_bounds(MMU32 flags, MMPixelPoint size, MMPixelRect *absolute, MMPixelRect *relative);
void mm_scrollbar_size_box_bounds(MMPixelPoint size, MMPixelRect *absolute, MMPixelRect *relative);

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

typedef struct MMScrollbarPointerServices
{
    /* Return a line/page action, TO_VALUE for the thumb, or NONE. */
    MMI32 (*hit)(void *context, MMPixelPoint);
    /* Return positive while held, zero on release, or negative on error. */
    int (*sample)(void *context, MMPixelPoint *);
    void (*highlight)(void *context, MMI32 action);
    MMI32 (*track_thumb)(void *context, MMPixelPoint);
    int (*send)(void *context, const MMScrollbarCommand *);
} MMScrollbarPointerServices;

/* Classic Mac pointer tracking. Repeat only while over the original part.
 * Send a single final command with the last logical value or tracked thumb.
 * The host keeps the bar live and may update its value during a step. */
int mm_scrollbar_track_pointer(const MMScrollbar *, MMPixelPoint, const MMScrollbarPointerServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
