/* Licensed under the MIT License. */
#include "mm/stock_iso.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "mm/native_stdio.h"
#include <stdlib.h>
#include <string.h>

static char *archive_path(const char *directory, const char *leaf)
{
    size_t length = strlen(directory);
    const size_t name = strlen(leaf) + 1;
    int append_separator = length && !mm_native_is_separator(directory[length - 1]);
    char *path;
#ifdef _WIN32
    if (length == 2 && directory[1] == ':' &&
        ((directory[0] >= 'A' && directory[0] <= 'Z') || (directory[0] >= 'a' && directory[0] <= 'z')))
        append_separator = 0;
#endif
    if (name == (size_t)-1 || length > (size_t)-1 - name - 1)
        return NULL;
    path = malloc(length + name + 1);
    if (!path)
        return NULL;
    memcpy(path, directory, length);
    if (append_separator)
        path[length++] = (char)mm_native_separator();
    memcpy(path + length, leaf, name);
    return path;
}

static MMStockIsoResult write_archive(const char *directory, const char *name, const MMNickSourceBytes *bytes)
{
    char *path = archive_path(directory, name);
    FILE *file;
    int complete;
    if (!path)
        return MM_STOCK_ISO_MEMORY;
    file = mm_native_stdio_open_output_utf8(path);
    free(path);
    if (!file)
        return MM_STOCK_ISO_WRITE_ERROR;
    complete = !bytes->size || fwrite(bytes->data, 1, bytes->size, file) == bytes->size;
    /* The staging stream reports the write result before closing. */
    fclose(file);
    return complete ? MM_STOCK_ISO_OK : MM_STOCK_ISO_WRITE_ERROR;
}

int mm_stock_iso_publish_archive_utf8(const char *final_directory, const char *output, const char *leaf)
{
    char *source = archive_path(final_directory, leaf);
    char *destination = archive_path(output, leaf);
    const int result = source && destination ? mm_native_file_rename_utf8(source, destination) : -1;
    free(destination);
    free(source);
    return result;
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

static MMStockIsoResult import_doraemon(const char *output, const MMStockIsoImportServices *host)
{
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    MMStockIsoBatch batch;
    MMNickSourceBytes *views = calloc(definition->archive_count, sizeof(*views));
    MMStockIsoResult result = MM_STOCK_ISO_IO;
    size_t i;
    if (!views)
        return MM_STOCK_ISO_MEMORY;
    batch.directory = "CONTENTS";
    batch.names = definition->archives;
    batch.count = definition->archive_count;
    if (host->read_disc(host->context, MM_STOCK_ISO_EXPANSION_DISC, &batch, views) > 0)
    {
        result = MM_STOCK_ISO_OK;
        for (i = 0; i < batch.count && result == MM_STOCK_ISO_OK; ++i)
            result = write_archive(output, batch.names[i], &views[i]);
    }
    free(views);
    return result;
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

static MMStockIsoResult reconstruct_nick(const char *output, MMNickFixupZip *zip, const MMNickFixupPlan *plan,
    const MMNickSourceBytes *sources, const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    char *parent = mm_native_canonical_path_utf8(output, &error->native_error);
    MMNativeStage *stage;
    MMNickImportServices workspace;
    int status;
    MMStockIsoResult result = MM_STOCK_ISO_IO;
    if (!parent)
        return MM_STOCK_ISO_WORKSPACE_PARENT_ERROR;
    stage = mm_native_stage_open_ordinary(parent, ".import-", &status, &error->native_error,
                                         &error->workspace_path);
    free(parent);
    if (!stage)
        return status == MM_NATIVE_STAGE_MEMORY ? MM_STOCK_ISO_MEMORY : MM_STOCK_ISO_WORKSPACE_CREATE_ERROR;
    if (host->bind_workspace(host->context, mm_native_stage_directory(stage), zip, &workspace) > 0)
    {
        error->reconstruction = mm_nick_import(plan, sources, &workspace, &error->fixup);
        result = error->reconstruction == MM_NICK_IMPORT_OK ? MM_STOCK_ISO_OK : MM_STOCK_ISO_RECONSTRUCTION_ERROR;
    }
    mm_native_stage_remove_tree(stage);
    return result;
}

static MMStockIsoResult import_nick(const char *output, MMNickFixupZip *zip, const MMNickSourceBytes *sources,
    const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    MMStockIsoManifest manifest = {NULL, 0};
    MMNickFixupPlan *plan;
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

    result = reconstruct_nick(output, zip, plan, sources, host, error);
    mm_nick_fixup_plan_destroy(plan);
    return result;
}

MMStockIsoResult mm_stock_import_iso(MMStockExpansion pack, int has_base, int has_fixups, const char *output,
    const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    MMNickSourceBytes sources[MM_NICK_INPUT_COUNT], fixups;
    MMNickFixupZip *zip;
    MMStockIsoResult result;
    const int stage = mm_native_directory_is_empty_utf8(output, &error->native_error, &error->stage_scanning);
    if (stage <= 0)
        return stage < 0 ? MM_STOCK_ISO_STAGE_ERROR : MM_STOCK_ISO_STAGE_OCCUPIED;
    if (pack == MM_STOCK_FRANKIE)
        return MM_STOCK_ISO_LOOSE_ONLY;
    if (pack == MM_STOCK_DORAEMON)
        return import_doraemon(output, host);
    if (!has_base || !has_fixups)
        return MM_STOCK_ISO_NEEDS_SUPPORT;
    if (!read_nick_sources(host, sources) ||
        host->read_fixups(host->context, MM_NICK_FIXUP_MAX_ARCHIVE_BYTES, &fixups) <= 0)
        return MM_STOCK_ISO_IO;
    error->zip = mm_nick_fixup_zip_open(fixups.data, fixups.size, &zip);
    if (error->zip != MM_NICK_ZIP_OK)
        return MM_STOCK_ISO_ZIP_ERROR;
    result = import_nick(output, zip, sources, host, error);
    mm_nick_fixup_zip_close(zip);
    return result;
}
