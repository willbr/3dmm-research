#include "action_catalog.h"
#include "mm/preview_frame.h"
#include <stdlib.h>
#include <string.h>

static int capture_action(void *context, const char *name, size_t bytes, MMI32 cels)
{
    MarcusActionCatalog *catalogue = context;
    MarcusObjectAction *row = &catalogue->rows[catalogue->count++];
    size_t count = bytes < sizeof(row->name) ? bytes : sizeof(row->name) - 1;
    while (count && count < bytes && ((unsigned char)name[count] & 0xc0) == 0x80)
        --count;
    memset(row, 0, sizeof(*row));
    memcpy(row->name, name, count);
    row->cels = cels;
    return 1;
}

int marcus_action_catalog_load(MarcusActionCatalog *catalogue, const struct MMPreviewSession *session,
                               int object, unsigned unit)
{
    const MMI32 count = mm_preview_frame_actor_action_count(session, object);
    MarcusObjectAction *rows;
    int result;
    catalogue->count = 0;
    if (count < 0)
        return MARCUS_ACTION_CATALOG_SELECTION;
    if ((size_t)count > catalogue->capacity)
    {
        if ((size_t)count > (size_t)-1 / sizeof(*rows))
            return MARCUS_ACTION_CATALOG_MEMORY;
        rows = realloc(catalogue->rows, (size_t)count * sizeof(*rows));
        if (!rows)
            return MARCUS_ACTION_CATALOG_MEMORY;
        catalogue->rows = rows;
        catalogue->capacity = (size_t)count;
    }
    result = mm_preview_frame_actor_actions(session, object, unit, catalogue, capture_action);
    if (result < 0)
        return MARCUS_ACTION_CATALOG_TEXT;
    return result ? catalogue->count : MARCUS_ACTION_CATALOG_SELECTION;
}

void marcus_action_catalog_clear(MarcusActionCatalog *catalogue)
{
    free(catalogue->rows);
    memset(catalogue, 0, sizeof(*catalogue));
}

int marcus_action_catalog_get(const MarcusActionCatalog *catalogue, int index, MarcusObjectAction *out)
{
    if (!out || index < 0 || index >= catalogue->count)
        return 0;
    *out = catalogue->rows[index];
    return 1;
}
