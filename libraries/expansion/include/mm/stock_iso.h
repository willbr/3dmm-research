/* Licensed under the MIT License. */
#ifndef MM_STOCK_ISO_H
#define MM_STOCK_ISO_H
#include "mm/iso9660.h"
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

typedef enum MMStockIsoResult
{
    MM_STOCK_ISO_OK, MM_STOCK_ISO_LOOSE_ONLY, MM_STOCK_ISO_NEEDS_SUPPORT, MM_STOCK_ISO_DISC_ERROR,
    MM_STOCK_ISO_ZIP_ERROR, MM_STOCK_ISO_MANIFEST_ERROR, MM_STOCK_ISO_RECONSTRUCTION_ERROR,
    MM_STOCK_ISO_STAGE_OCCUPIED, MM_STOCK_ISO_STAGE_ERROR, MM_STOCK_ISO_WRITE_ERROR, MM_STOCK_ISO_MEMORY,
    MM_STOCK_ISO_WORKSPACE_PARENT_ERROR, MM_STOCK_ISO_WORKSPACE_CREATE_ERROR, MM_STOCK_ISO_FIXUP_READ_ERROR
} MMStockIsoResult;

typedef struct MMStockIsoImportError
{
    MMStockIsoDisc disc;
    MMIsoResult disc_status;
    /* Static catalogue name when the disc lacks the requested member. */
    const char *disc_member;
    MMNickFixupZipResult zip;
    MMNickFixupResult manifest;
    MMNickReadResult fixup_input;
    MMNickFixupFieldError field;
    MMNickImportResult reconstruction;
    MMNickImportError nick;
    int native_error, stage_scanning;
    /* Owned diagnostic paths are released by mm_stock_iso_error_dispose. */
    char *workspace_path;
} MMStockIsoImportError;

/* Import into an empty stage from UTF-8 paths. The base image and fixups
 * paths are required for Nickelodeon. The caller owns stage cleanup on
 * failure. The call initializes the error. Read details only for their
 * corresponding result category and dispose of the error before reuse. */
MMStockIsoResult mm_stock_import_iso(MMStockExpansion, const char *image, const char *base_image,
    const char *fixups_path, const char *output, MMStockIsoImportError *);
void mm_stock_iso_error_dispose(MMStockIsoImportError *);

typedef struct MMStockIsoSource
{
    MMStockExpansion pack;
    const char *image, *base_image, *fixups_path;
} MMStockIsoSource;

/* Lend the request and failure details to the reporter before releasing
 * the owned paths. The output directory still belongs to the caller. */
typedef void (*MMStockIsoErrorReporter)(void *, const MMStockIsoSource *, const char *output,
                                        MMStockIsoResult, const MMStockIsoImportError *);
MMStockIsoResult mm_stock_import_iso_report(const MMStockIsoSource *, const char *output,
                                            MMStockIsoErrorReporter, void *context);

#ifdef __cplusplus
}
#endif
#endif
