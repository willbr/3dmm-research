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
    MM_STOCK_ISO_ZIP_ERROR, MM_STOCK_ISO_MANIFEST_ERROR, MM_STOCK_ISO_RECONSTRUCTION_ERROR,
    MM_STOCK_ISO_STAGE_OCCUPIED, MM_STOCK_ISO_STAGE_ERROR, MM_STOCK_ISO_WRITE_ERROR, MM_STOCK_ISO_MEMORY,
    MM_STOCK_ISO_WORKSPACE_PARENT_ERROR, MM_STOCK_ISO_WORKSPACE_CREATE_ERROR, MM_STOCK_ISO_FIXUP_READ_ERROR
} MMStockIsoResult;

typedef struct MMStockIsoImportServices
{
    void *context;
    /* Callbacks return positive on success. The batch and names are borrowed
     * for the call. Return source views in batch order. */
    int (*read_disc)(void *, MMStockIsoDisc, const MMStockIsoBatch *, MMNickSourceBytes *views);
    /* The source bytes remain valid until the import returns. */
    MMNickImportServices nick;
} MMStockIsoImportServices;

typedef struct MMStockIsoImportError
{
    MMNickFixupZipResult zip;
    MMNickFixupResult manifest;
    MMNickReadResult fixup_input;
    MMNickFixupFieldError field;
    MMNickImportResult reconstruction;
    MMNickImportError nick;
    int native_error, stage_scanning;
    /* On a workspace creation error, free this optional failed path. */
    char *workspace_path;
} MMStockIsoImportError;

/* Import into an empty UTF-8 stage. The caller owns cleanup on failure.
 * Read error details only for their corresponding result category. */
MMStockIsoResult mm_stock_import_iso(MMStockExpansion, int has_base, const char *fixups_path, const char *output,
    const MMStockIsoImportServices *, MMStockIsoImportError *);

#ifdef __cplusplus
}
#endif
#endif
