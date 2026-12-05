/* Native control binding and drawing policy converted from Kauai ctl.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/native_control.h"
#include <stddef.h>

int mm_native_control_attach(MMNativeControlBinding *control, void *owner, void *handle,
                             const MMNativeControlServices *host)
{
    if (control->handle)
        return 0;
    if (handle)
    {
        if (!host->bind(owner, handle))
        {
            host->destroy(owner, handle);
            return 0;
        }
        control->handle = handle;
    }
    return 1;
}

void mm_native_control_release(MMNativeControlBinding *control, void *owner, const MMNativeControlServices *host)
{
    void *handle = control->handle;
    if (!handle)
        return;
    control->handle = NULL;
    host->unbind(handle);
    host->destroy(owner, handle);
}

int mm_native_control_resize(const MMNativeControlBinding *control, const MMPixelRect *bounds,
                             const MMNativeControlResizeServices *host, void *context)
{
    void *handle = control->handle;
    if (!handle)
        return 1;
    if (host->current)
    {
        MMPixelRect current;
        int status;
        host->current(handle, &current);
        if (current.left == bounds->left && current.top == bounds->top &&
            current.right == bounds->right && current.bottom == bounds->bottom)
            return 1;
        status = host->begin(context);
        if (status <= 0)
            return status;
        host->hide(handle);
        host->place(handle, bounds);
        host->restore(context);
    }
    else
    {
        host->place(handle, bounds);
        if (control->handle == handle)
            host->invalidate(handle);
    }
    return 1;
}

int mm_native_control_draw(void *handle, int direct, const MMNativeControlDrawServices *host, void *context)
{
    int status;
    if (!handle)
        return 1;
    status = host->begin(context, direct);
    if (status <= 0)
        return status;
    if (host->visible && !host->visible(handle))
        host->show(handle);
    else
        host->draw(handle);
    host->restore(context);
    return direct ? 1 : host->copy(context);
}
