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
    /* On a workspace creation error, free this optional failed path. */
    char *workspace_path;
} MMStockIsoImportError;

/* Import into an empty stage from UTF-8 paths. The base image and fixups
 * paths are required for Nickelodeon. The caller owns stage cleanup on
 * failure. Read error details only for their corresponding result category. */
MMStockIsoResult mm_stock_import_iso(MMStockExpansion, const char *image, const char *base_image,
    const char *fixups_path, const char *output, const MMNickImportServices *, MMStockIsoImportError *);

#ifdef __cplusplus
}
#endif
#endif
