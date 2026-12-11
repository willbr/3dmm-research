/* Licensed under the MIT License. */
#include "mm/managed_runtime.h"

int mm_managed_commit(const int pending[MM_STOCK_EXPANSION_COUNT], const MMManagedCommitServices *services)
{
    int index;
    void *context = services->context;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
        if (pending[index] && !services->publish(context, (MMStockExpansion)index))
            return 0;
    if (!services->save(context))
        return 0;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
        services->retire(context, (MMStockExpansion)index);
    return 1;
}

int mm_managed_startup(MMManagedPreferenceView packs[MM_STOCK_EXPANSION_COUNT], int save_initial,
                       const MMManagedStartupServices *services)
{
    int index, save = save_initial;
    void *context = services->context;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const MMStockExpansion pack = (MMStockExpansion)index;
        MMManagedPreferenceView *row = packs + index;
        if (row->remove && row->generation_length)
        {
            int removed;
            row->enabled = 0;
            removed = services->remove(context, pack, row);
            if (removed < 0)
                return 0;
            if (removed)
            {
                row->generation = "";
                row->generation_length = 0;
                row->remove = 0;
                save = 1;
            }
        }
        if (!services->inspect(context, pack, row))
            return 0;
    }
    return !save || services->save(context);
}
