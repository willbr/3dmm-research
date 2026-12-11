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
    MM_STOCK_ISO_STAGE_OCCUPIED, MM_STOCK_ISO_STAGE_ERROR, MM_STOCK_ISO_WRITE_ERROR, MM_STOCK_ISO_MEMORY
} MMStockIsoResult;

typedef struct MMStockIsoImportServices
{
    void *context;
    /* Callbacks return positive on success. The batch and names are borrowed
     * for the call. Return source views in batch order. */
    int (*read_disc)(void *, MMStockIsoDisc, const MMStockIsoBatch *, MMNickSourceBytes *views);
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
    int native_error, stage_scanning;
} MMStockIsoImportError;

/* Import into an empty UTF-8 stage. The caller owns cleanup on failure.
 * Read error details only for their corresponding result category. */
MMStockIsoResult mm_stock_import_iso(MMStockExpansion, int has_base, int has_fixups, const char *output,
    const MMStockIsoImportServices *, MMStockIsoImportError *);

/* Publish a reconstructed archive under the same leaf in the output stage.
 * Return zero on success, a native rename error, or minus one for allocation. */
int mm_stock_iso_publish_archive_utf8(const char *final_directory, const char *output, const char *leaf);

#ifdef __cplusplus
}
#endif
#endif
