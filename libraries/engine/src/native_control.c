/* Native control binding policy converted from Kauai ctl.cpp.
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
