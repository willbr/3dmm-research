#ifndef MM_ENGINE_NATIVE_CONTROL_H
#define MM_ENGINE_NATIVE_CONTROL_H
#include "pixel_raster.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMNativeControlBinding
{
    void *handle;
} MMNativeControlBinding;

typedef struct MMNativeControlServices
{
    /* Failure leaves the handle unregistered. The callbacks do not throw. */
    int (*bind)(void *owner, void *handle);
    void (*unbind)(void *handle);
    void (*destroy)(void *owner, void *handle);
} MMNativeControlServices;

/* Initialize the binding to zero. An empty binding consumes a new handle
 * and destroys it if registration fails. Null is a successful no-op for an
 * empty binding. An occupied binding rejects attachment without taking ownership. */
int mm_native_control_attach(MMNativeControlBinding *, void *owner, void *handle, const MMNativeControlServices *);

/* Publish the empty binding before callbacks and unregister before destruction.
 * Callbacks may repeat release and must keep the binding and owner live. */
void mm_native_control_release(MMNativeControlBinding *, void *owner, const MMNativeControlServices *);

typedef struct MMNativeControlResizeServices
{
    /* Classic Mac supplies current, begin, hide and restore. Windows
     * supplies invalidate. Both hosts supply place. */
    void (*current)(void *handle, MMPixelRect *);
    int (*begin)(void *context);
    void (*hide)(void *handle);
    void (*place)(void *handle, const MMPixelRect *);
    void (*restore)(void *context);
    void (*invalidate)(void *handle);
} MMNativeControlResizeServices;

/* Resize a bound control. Classic Mac hides changed controls until the next
 * draw. Windows invalidates after the native move if the handle is still
 * bound. The host keeps the binding live and reports setup failure from begin. */
int mm_native_control_resize(const MMNativeControlBinding *, const MMPixelRect *,
                             const MMNativeControlResizeServices *, void *context);

typedef struct MMNativeControlDrawServices
{
    int (*begin)(void *context, int direct);
    int (*visible)(void *handle);
    void (*show)(void *handle);
    void (*draw)(void *handle);
    void (*restore)(void *context);
    int (*copy)(void *context);
} MMNativeControlDrawServices;

/* Paint into the destination port or paint in the control's own port and
 * copy after restoring it. A hidden widget is shown in place of drawing it.
 * Omit visible and show for a size box icon. The handle may be null. */
int mm_native_control_draw(void *handle, int direct, const MMNativeControlDrawServices *, void *context);

typedef struct MMNativeControlRefreshServices
{
    int (*validate)(void *context);
    int (*invalidate)(void *context);
} MMNativeControlRefreshServices;

/* Clear the previous damage before requesting a redraw. A failed validation
 * stops the refresh. */
int mm_native_control_refresh(const MMNativeControlRefreshServices *, void *context);

struct MMScrollbar;
typedef struct MMNativeScrollbarActivationServices
{
    int (*begin)(void *context);
    void (*set_maximum)(void *handle, MMI32);
    void (*set_thumb)(void *handle, MMI32);
    void (*restore)(void *context);
    int (*visible)(void *handle);
    MMNativeControlRefreshServices refresh;
} MMNativeScrollbarActivationServices;

/* Classic Mac activation restores the thumb on an active, nonempty bar and
 * refreshes a hidden widget after restoring the port. An inactive bar gets a
 * native maximum of zero. The host supplies the port and widget operations. */
int mm_native_control_activate_scrollbar(void *handle, const struct MMScrollbar *, int active,
                                         const MMNativeScrollbarActivationServices *, void *context);

#ifdef __cplusplus
}
#endif
#endif
