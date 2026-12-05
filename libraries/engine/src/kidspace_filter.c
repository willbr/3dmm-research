/* Kidspace command filter policy converted from Kauai kidspace.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/kidspace_filter.h"
#include <string.h>

typedef struct FilterRow
{
    MMI32 command, handler;
    MMU32 script;
} FilterRow;

int mm_kidspace_filters_init(MMKidspaceFilters *filters, const MMStorageAllocator *allocator, int trash_unused)
{
    memset(filters, 0, sizeof(*filters));
    if (mm_storage_init(&filters->storage, allocator) != MM_STORAGE_OK)
        return 0;
    filters->storage.min_grow[0] = 128;
    filters->storage.min_grow[1] = 16;
    filters->rows.storage = &filters->storage;
    filters->rows.width = sizeof(FilterRow);
    filters->rows.free_count = -1;
    filters->rows.trash_unused = trash_unused;
    return 1;
}

void mm_kidspace_filters_dispose(MMKidspaceFilters *filters)
{
    mm_storage_dispose(&filters->storage);
    filters->rows.count = 0;
    filters->registered = 0;
}

/* Find the pair or its insertion point in command/handler order. */
static int lookup(const MMKidspaceFilters *filters, MMI32 command, MMI32 handler, FilterRow *row, MMU32 *index)
{
    const unsigned char *data = filters->storage.buffers[0].data;
    MMU32 low = 0, high = filters->rows.count, middle;
    while (low < high)
    {
        middle = low + (high - low) / 2;
        memcpy(row, data + middle * sizeof(*row), sizeof(*row));
        if (row->command < command || (row->command == command && row->handler < handler))
            low = middle + 1;
        else if (row->command == command && row->handler == handler)
        {
            *index = middle;
            return 1;
        }
        else
            high = middle;
    }
    *index = low;
    return 0;
}

int mm_kidspace_filters_set(MMKidspaceFilters *filters, MMI32 command, MMI32 handler, MMU32 script,
                            const MMKidspaceFilterUpdateServices *host, void *context)
{
    MMU32 index;
    FilterRow row;
    int available = 0;
    if (script != MM_KIDSPACE_FILTER_NO_SCRIPT)
    {
        available = host->has_script(context, script);
        if (available < 0)
            return available;
        if (!available)
            host->notice(context, MM_KIDSPACE_FILTER_MISSING_SCRIPT);
    }
    if (!available)
    {
        if (command || handler)
        {
            if (!lookup(filters, command, handler, &row, &index))
                return 1;
            mm_array_delete(&filters->rows, index, 1);
            if (filters->rows.count)
                return 1;
        }
        mm_kidspace_filters_dispose(filters);
        return host->registration(context, 0);
    }
    if (!command && !handler)
    {
        host->notice(context, MM_KIDSPACE_FILTER_EMPTY_KEY);
        return 0;
    }
    if (lookup(filters, command, handler, &row, &index))
    {
        row.script = script;
        memcpy(filters->storage.buffers[0].data + index * sizeof(row), &row, sizeof(row));
        if (filters->registered)
            return 1;
    }
    else
    {
        row.command = command;
        row.handler = handler;
        row.script = script;
        if (mm_array_insert(&filters->rows, index, &row, 1) != MM_STORAGE_OK)
            return 0;
    }
    filters->registered = 0;
    available = host->registration(context, 1);
    filters->registered = available > 0;
    return available;
}

int mm_kidspace_filters_dispatch(const MMKidspaceFilters *filters, const MMKidspaceFilterDispatchServices *host,
                                 void *context)
{
    unsigned attempt;
    for (attempt = 0; attempt < 3 && filters->rows.count; ++attempt)
    {
        MMKidspaceFilterCommand command;
        FilterRow row;
        MMU32 index;
        MMI32 arguments[2 + MM_COMMAND_ARGUMENTS], value = 0;
        int result, succeeded = 0, consumed;
        host->current(context, &command);
        if (attempt < 2 && !command.has_handler)
            continue;
        if (!lookup(filters, attempt == 1 ? 0 : command.command, attempt == 2 ? 0 : command.handler, &row, &index))
            continue;

        arguments[0] = command.has_handler ? command.handler : 0;
        arguments[1] = command.command;
        memcpy(arguments + 2, command.arguments, sizeof(command.arguments));
        result = host->run(context, row.script, arguments, &succeeded, &value);
        if (result < 0)
            return result;
        consumed = succeeded && value;
        if (consumed || !result)
            return consumed;
    }
    return 0;
}
