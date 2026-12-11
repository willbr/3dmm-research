/* Licensed under the MIT License. */
#include "mm/stock_iso.h"
#include <string.h>

MMStockIsoBatch mm_stock_doraemon_iso(void)
{
    static const char *const files[] = {"DORAACTR.3TH", "DORABKGD.3CN", "DORABKGD.3TH", "DORAPROP.3CN",
        "DORAPROP.3TH", "DORASNDS.3CN", "DORASNDS.3TH", "DORATMPL.3CN"};
    const MMStockIsoBatch batch = {"CONTENTS", files, sizeof(files) / sizeof(files[0])};
    return batch;
}

static MMStockIsoResult read_nick_sources(MMStockIsoRead *read, void *context, MMNickSourceBytes *sources)
{
    const char *leaves[MM_NICK_BASE_INPUT];
    const MMNickInput base = mm_nick_input(MM_NICK_BASE_INPUT);
    MMNickSourceBytes staged[MM_NICK_INPUT_COUNT];
    MMStockIsoBatch batch;
    size_t index;
    for (index = 0; index < MM_NICK_BASE_INPUT; ++index)
        leaves[index] = mm_nick_input(index).leaf;
    batch.directory = mm_nick_input(0).directory;
    batch.names = leaves;
    batch.count = MM_NICK_BASE_INPUT;
    if (!read(context, MM_STOCK_ISO_EXPANSION_DISC, &batch, staged))
        return MM_STOCK_ISO_READ_FAILED;
    batch.directory = base.directory;
    batch.names = &base.leaf;
    batch.count = 1;
    if (!read(context, MM_STOCK_ISO_BASE_DISC, &batch, staged + MM_NICK_BASE_INPUT))
        return MM_STOCK_ISO_READ_FAILED;
    memcpy(sources, staged, sizeof(staged));
    return MM_STOCK_ISO_OK;
}

MMStockIsoResult mm_stock_read_iso_sources(MMStockExpansion pack, int has_base, int has_fixups,
    MMStockIsoRead *read, void *context, MMNickSourceBytes sources[MM_NICK_INPUT_COUNT])
{
    if (pack == MM_STOCK_FRANKIE)
        return MM_STOCK_ISO_LOOSE_ONLY;
    if (pack == MM_STOCK_DORAEMON)
    {
        const MMStockIsoBatch batch = mm_stock_doraemon_iso();
        return read(context, MM_STOCK_ISO_EXPANSION_DISC, &batch, NULL) ? MM_STOCK_ISO_OK : MM_STOCK_ISO_READ_FAILED;
    }
    if (!has_base || !has_fixups)
        return MM_STOCK_ISO_NEEDS_SUPPORT;
    return read_nick_sources(read, context, sources);
}
