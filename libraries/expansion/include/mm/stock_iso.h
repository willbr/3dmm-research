/* Licensed under the MIT License. */
#ifndef MM_STOCK_ISO_H
#define MM_STOCK_ISO_H
#include "mm/nick_sources.h"
#include "mm/stock_content.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef enum MMStockIsoDisc
{
    MM_STOCK_ISO_EXPANSION_DISC, MM_STOCK_ISO_BASE_DISC
} MMStockIsoDisc;

typedef struct MMStockIsoBatch
{
    const char *directory;
    const char *const *names;
    size_t count;
} MMStockIsoBatch;

typedef enum MMStockIsoResult
{
    MM_STOCK_ISO_OK, MM_STOCK_ISO_LOOSE_ONLY, MM_STOCK_ISO_NEEDS_SUPPORT, MM_STOCK_ISO_READ_FAILED
} MMStockIsoResult;

/* The batch and names are borrowed for the call. When views is supplied,
 * return borrowed source buffers in batch order. The host owns the buffers. */
typedef int MMStockIsoRead(void *, MMStockIsoDisc, const MMStockIsoBatch *, MMNickSourceBytes *views);

MMStockIsoBatch mm_stock_doraemon_iso(void);
/* Read the expansion first and the base disc second for Nickelodeon.
 * Publish the source views in catalogue order only after both reads succeed.
 * Doraemon uses one expansion batch and requires no source views. */
MMStockIsoResult mm_stock_read_iso_sources(MMStockExpansion, int has_base, int has_fixups,
    MMStockIsoRead *, void *, MMNickSourceBytes sources[MM_NICK_INPUT_COUNT]);

#ifdef __cplusplus
}
#endif
#endif
