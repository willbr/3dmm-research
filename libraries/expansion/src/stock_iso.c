/* Licensed under the MIT License. */
#include "mm/stock_iso.h"
#include <stdlib.h>

MMStockIsoBatch mm_stock_doraemon_iso(void)
{
    static const char *const files[] = {"DORAACTR.3TH", "DORABKGD.3CN", "DORABKGD.3TH", "DORAPROP.3CN",
        "DORAPROP.3TH", "DORASNDS.3CN", "DORASNDS.3TH", "DORATMPL.3CN"};
    const MMStockIsoBatch batch = {"CONTENTS", files, sizeof(files) / sizeof(files[0])};
    return batch;
}

static int read_nick_sources(const MMStockIsoImportServices *host, MMNickSourceBytes *sources)
{
    const char *leaves[MM_NICK_BASE_INPUT];
    const MMNickInput base = mm_nick_input(MM_NICK_BASE_INPUT);
    MMStockIsoBatch batch;
    size_t index;
    for (index = 0; index < MM_NICK_BASE_INPUT; ++index)
        leaves[index] = mm_nick_input(index).leaf;
    batch.directory = mm_nick_input(0).directory;
    batch.names = leaves;
    batch.count = MM_NICK_BASE_INPUT;
    if (host->read_disc(host->context, MM_STOCK_ISO_EXPANSION_DISC, &batch, sources) <= 0)
        return 0;
    batch.directory = base.directory;
    batch.names = &base.leaf;
    batch.count = 1;
    return host->read_disc(host->context, MM_STOCK_ISO_BASE_DISC, &batch, sources + MM_NICK_BASE_INPUT) > 0;
}

static MMStockIsoResult import_doraemon(const MMStockIsoImportServices *host)
{
    const MMStockIsoBatch batch = mm_stock_doraemon_iso();
    size_t i;
    if (host->read_disc(host->context, MM_STOCK_ISO_EXPANSION_DISC, &batch, NULL) <= 0)
        return MM_STOCK_ISO_IO;
    for (i = 0; i < batch.count; ++i)
        if (host->write_archive(host->context, batch.names[i]) <= 0)
            return MM_STOCK_ISO_IO;
    return MM_STOCK_ISO_OK;
}

typedef struct MMStockIsoManifest
{
    void *bytes;
    size_t size;
} MMStockIsoManifest;

static int allocate_manifest(void *context, size_t size, void **out)
{
    MMStockIsoManifest *manifest = (MMStockIsoManifest *)context;
    manifest->bytes = size ? malloc(size) : NULL;
    manifest->size = size;
    *out = manifest->bytes;
    return !size || *out != NULL;
}

static MMStockIsoResult import_nick(MMNickFixupZip *zip, const MMNickSourceBytes *sources,
    const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    MMStockIsoManifest manifest = {NULL, 0};
    MMNickFixupPlan *plan;
    MMNickImportServices workspace;
    MMStockIsoResult result;
    error->zip = mm_nick_fixup_zip_read(zip, "manifest.json", MM_NICK_FIXUP_MAX_MANIFEST_BYTES,
                                        allocate_manifest, &manifest);
    if (error->zip == MM_NICK_ZIP_OK)
        error->manifest = mm_nick_fixup_read_json(manifest.bytes, manifest.size, sources, zip, &plan, &error->field);
    free(manifest.bytes);
    if (error->zip != MM_NICK_ZIP_OK)
        return MM_STOCK_ISO_ZIP_ERROR;
    if (error->manifest != MM_NICK_FIXUP_OK)
        return MM_STOCK_ISO_MANIFEST_ERROR;

    result = MM_STOCK_ISO_IO;
    if (host->open_workspace(host->context, zip, &workspace) > 0)
    {
        error->reconstruction = mm_nick_import(plan, sources, &workspace, &error->fixup);
        host->close_workspace(host->context);
        result = error->reconstruction == MM_NICK_IMPORT_OK ? MM_STOCK_ISO_OK : MM_STOCK_ISO_RECONSTRUCTION_ERROR;
    }
    mm_nick_fixup_plan_destroy(plan);
    return result;
}

MMStockIsoResult mm_stock_import_iso(MMStockExpansion pack, int has_base, int has_fixups,
    const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    MMNickSourceBytes sources[MM_NICK_INPUT_COUNT], fixups;
    MMNickFixupZip *zip;
    MMStockIsoResult result;
    if (pack == MM_STOCK_FRANKIE)
        return MM_STOCK_ISO_LOOSE_ONLY;
    if (pack == MM_STOCK_DORAEMON)
        return import_doraemon(host);
    if (!has_base || !has_fixups)
        return MM_STOCK_ISO_NEEDS_SUPPORT;
    if (!read_nick_sources(host, sources) ||
        host->read_fixups(host->context, MM_NICK_FIXUP_MAX_ARCHIVE_BYTES, &fixups) <= 0)
        return MM_STOCK_ISO_IO;
    error->zip = mm_nick_fixup_zip_open(fixups.data, fixups.size, &zip);
    if (error->zip != MM_NICK_ZIP_OK)
        return MM_STOCK_ISO_ZIP_ERROR;
    result = import_nick(zip, sources, host, error);
    mm_nick_fixup_zip_close(zip);
    return result;
}
