/* Licensed under the MIT License. */
#ifndef MM_STOCK_ISO_H
#define MM_STOCK_ISO_H
#include "mm/nick_fixup_json.h"
#include "mm/nick_import.h"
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
    MM_STOCK_ISO_OK, MM_STOCK_ISO_LOOSE_ONLY, MM_STOCK_ISO_NEEDS_SUPPORT, MM_STOCK_ISO_IO,
    MM_STOCK_ISO_ZIP_ERROR, MM_STOCK_ISO_MANIFEST_ERROR, MM_STOCK_ISO_RECONSTRUCTION_ERROR
} MMStockIsoResult;

typedef struct MMStockIsoImportServices
{
    void *context;
    /* Callbacks return positive on success. The batch and names are borrowed
     * for the call. Return source views in batch order if views is supplied. */
    int (*read_disc)(void *, MMStockIsoDisc, const MMStockIsoBatch *, MMNickSourceBytes *views);
    int (*write_archive)(void *, const char *name);
    /* Source and fixup bytes remain valid until the import returns. */
    int (*read_fixups)(void *, size_t limit, MMNickSourceBytes *);
    /* Close the workspace after every successful open, including on failure.
     * The borrowed ZIP is valid through close. */
    int (*open_workspace)(void *, MMNickFixupZip *, MMNickImportServices *);
    void (*close_workspace)(void *);
} MMStockIsoImportServices;

typedef struct MMStockIsoImportError
{
    MMNickFixupZipResult zip;
    MMNickFixupResult manifest;
    MMNickFixupFieldError field;
    MMNickImportResult reconstruction;
    MMNickFixupApplyResult fixup;
} MMStockIsoImportError;

MMStockIsoBatch mm_stock_doraemon_iso(void);
/* Import into an empty stage. The caller owns stage cleanup on failure.
 * Read error details only for their corresponding result category. */
MMStockIsoResult mm_stock_import_iso(MMStockExpansion, int has_base, int has_fixups,
    const MMStockIsoImportServices *, MMStockIsoImportError *);

#ifdef __cplusplus
}
#endif
#endif
