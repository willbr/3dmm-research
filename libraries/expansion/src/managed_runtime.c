/* Licensed under the MIT License. */
#include "mm/managed_runtime.h"
#include <stdlib.h>
#include <string.h>

void mm_managed_edits_init(MMManagedEdits *edits, const MMManagedPreference saved[MM_STOCK_EXPANSION_COUNT],
                           const int active_enabled[MM_STOCK_EXPANSION_COUNT])
{
    int index;
    memcpy(edits->original, saved, sizeof(edits->original));
    memcpy(edits->values, saved, sizeof(edits->values));
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        edits->stages[index] = NULL;
        edits->before_removal[index] = saved[index].remove ? active_enabled[index] : saved[index].enabled;
    }
}

void mm_managed_edits_dispose(MMManagedEdits *edits)
{
    int index;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        mm_managed_stage_destroy(edits->stages[index]);
        edits->stages[index] = NULL;
    }
}

int mm_managed_edits_has_stage(const MMManagedEdits *edits, MMStockExpansion pack)
{
    return edits->stages[pack] != NULL;
}

const char *mm_managed_edits_pending_path(const MMManagedEdits *edits, MMStockExpansion pack)
{
    return mm_managed_stage_pending_path(edits->stages[pack]);
}

int mm_managed_edits_is_managed(const MMManagedEdits *edits, MMStockExpansion pack)
{
    return edits->values[pack].generation[0] || mm_managed_edits_has_stage(edits, pack);
}

void mm_managed_edits_enable(MMManagedEdits *edits, MMStockExpansion pack, int enabled)
{
    edits->values[pack].enabled = enabled != 0;
}

MMManagedEditResult mm_managed_edits_install(MMManagedEdits *edits, MMStockExpansion pack, MMManagedEditStage stage,
                                             void *context)
{
    MMManagedStage *staged;
    MMManagedPreference *row = &edits->values[pack];
    if (mm_managed_edits_is_managed(edits, pack))
        return MM_MANAGED_EDIT_ALREADY_MANAGED;
    staged = stage(context, pack);
    if (!staged)
        return MM_MANAGED_EDIT_FAILED;
    memcpy(row->generation, mm_managed_stage_generation(staged), sizeof(row->generation));
    row->enabled = 1;
    row->remove = 0;
    edits->stages[pack] = staged;
    return MM_MANAGED_EDIT_OK;
}

static int discard_stage(MMManagedStage **stage, const MMManagedEditFiles *files)
{
    const char *detail;
    const MMManagedResult result = mm_managed_discard(files->root, *stage, &detail, files->directory_error,
                                                      files->context);
    if (result != MM_MANAGED_OK)
    {
        files->failed(files->context, result, detail);
        return 0;
    }
    mm_managed_stage_destroy(*stage);
    *stage = NULL;
    return 1;
}

MMManagedEditResult mm_managed_edits_toggle_remove(MMManagedEdits *edits, MMStockExpansion pack,
                                                   const MMManagedEditFiles *files)
{
    MMManagedPreference *row = &edits->values[pack];
    if (mm_managed_edits_has_stage(edits, pack))
    {
        if (!discard_stage(&edits->stages[pack], files))
            return MM_MANAGED_EDIT_FAILED;
        *row = edits->original[pack];
    }
    else if (!mm_managed_edits_is_managed(edits, pack))
        return MM_MANAGED_EDIT_READ_ONLY;
    else if (row->remove)
    {
        row->remove = 0;
        row->enabled = edits->before_removal[pack];
    }
    else
    {
        edits->before_removal[pack] = row->enabled;
        row->remove = 1;
        row->enabled = 0;
    }
    return MM_MANAGED_EDIT_OK;
}

void mm_managed_edits_cancel(MMManagedEdits *edits, const MMManagedEditFiles *files)
{
    int index;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        if (!edits->stages[index] || discard_stage(&edits->stages[index], files))
            edits->values[index] = edits->original[index];
    }
}

int mm_managed_edits_commit(MMManagedEdits *edits, const MMManagedEditFiles *files, MMManagedEditSave save,
                            void *context)
{
    int index;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const char *detail;
        MMManagedResult result;
        if (!mm_managed_stage_pending_path(edits->stages[index]))
            continue;
        result = mm_managed_publish(files->root, edits->stages[index], &detail, files->directory_error, files->context);
        if (result != MM_MANAGED_OK)
        {
            files->failed(files->context, result, detail);
            return 0;
        }
    }
    if (!save(context, edits->values))
        return 0;
    mm_managed_edits_dispose(edits);
    memcpy(edits->original, edits->values, sizeof(edits->original));
    return 1;
}

int mm_managed_startup(const char *root, const char *content_root,
                       MMManagedPreferenceView packs[MM_STOCK_EXPANSION_COUNT], int save_initial,
                       const MMManagedStartupServices *services)
{
    int index, save = save_initial;
    void *context = services->context;
    if (save_initial)
    {
        size_t product_index;
        for (product_index = 0; product_index < services->product_count; ++product_index)
        {
            MMStockProduct product;
            MMStockExpansion pack;
            int source_id;
            services->read_product(context, product_index, &product);
            pack = mm_stock_product_source_id(&product, &source_id);
            if (pack != MM_STOCK_UNKNOWN_EXPANSION)
                packs[pack].source_id = source_id;
        }
    }
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const MMStockExpansion pack = (MMStockExpansion)index;
        const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(pack);
        MMManagedPreferenceView *row = packs + index;
        char *managed = NULL, *external = NULL;
        MMManagedStartupInspection inspection = {NULL, NULL, MM_MANAGED_OK, NULL, MM_STOCK_MISSING, MM_VFS_OK};
        int projected;
        if (row->remove && row->generation_length)
        {
            const char *detail;
            size_t kept;
            MMManagedResult result;
            row->enabled = 0;
            result = mm_managed_remove(root, definition, row->generation, row->generation_length, &kept, &detail,
                                       services->directory_error, context);
            if (!services->removed(context, pack, result, kept, detail))
                return 0;
            if (result == MM_MANAGED_OK)
            {
                row->generation = "";
                row->generation_length = 0;
                row->remove = 0;
                save = 1;
            }
        }
        if (row->generation_length)
            inspection.managed_result = mm_managed_inspect(root, definition, row->generation, row->generation_length,
                0, &managed, &inspection.managed_detail, services->directory_error, context);
        inspection.managed_path = managed;
        inspection.external_result = mm_stock_inspect_external_utf8(content_root, definition, &inspection.external_status,
                                                                     &external, services->external_error, context);
        inspection.external_path = external;
        projected = services->project(context, pack, row, &inspection);
        free(managed);
        free(external);
        if (!projected || inspection.external_result != MM_VFS_OK)
            return 0;
    }
    return !save || services->save(context);
}
