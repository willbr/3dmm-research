/* Kidspace cursor and click routing converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_routing.h"
#include "mm/studio_resource.h"
#include "mm/wide.h"

void *mm_kidspace_route_cursor(const MMKidspaceMouse *mouse, void *origin, MMU32 modifiers,
                               const MMKidspaceHierarchy *hierarchy, void *context, MMU32 *cursor)
{
    void *owner = origin;
    MMKidspaceCursor row;
    while (owner)
    {
        if (mm_kidspace_cursor(hierarchy->descriptor(context, owner), modifiers, (MMU32)mouse->number, &row) &&
            row.cnoCurs != 0xffffffffUL)
        {
            *cursor = row.cnoCurs;
            return owner;
        }
        do
            owner = hierarchy->parent(context, owner);
        while (owner && !hierarchy->is_kidspace(context, owner));
        modifiers |= MM_KIDSPACE_MODIFIER_CHILD;
    }
    return NULL;
}

int mm_kidspace_route_click(const MMKidspaceMouse *mouse, void *origin, MMU32 modifiers, MMI32 id, MMI32 count,
                             const MMKidspaceHierarchy *hierarchy, const MMKidspaceClickServices *host, void *context)
{
    MMKidspaceCursor row;
    void *owner = origin;
    MMI32 arguments[3], value;
    int succeeded;
    int result = host->defer_sound(context, 1);
    if (result <= 0)
        return result;
    if (mouse->phase == MM_KIDSPACE_MOUSE_WAIT)
    {
        result = host->leave_wait(context);
        if (result <= 0)
            return result;
    }

    while (!mm_kidspace_cursor(hierarchy->descriptor(context, owner), modifiers, (MMU32)mouse->number, &row))
    {
        owner = hierarchy->parent(context, owner);
        if (!owner || !hierarchy->is_kidspace(context, owner))
            return host->defer_sound(context, 0);
    }

    arguments[0] = mm_signed_word(modifiers);
    arguments[1] = id;
    arguments[2] = count;
    result = host->run(context, owner, row.chidScript, arguments, &succeeded, &value);
    if (result <= 0)
        return result;
    if (row.cidDefault && (!succeeded || value))
    {
        result = host->post(context, owner, row.cidDefault, id);
        if (result <= 0)
            return result;
    }
    if (owner == origin || host->origin_alive(context, owner))
        return host->defer_sound(context, 0);
    return 0;
}
