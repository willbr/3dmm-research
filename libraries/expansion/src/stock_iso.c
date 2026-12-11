/* Licensed under the MIT License. */
#include "mm/stock_iso.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "mm/native_stdio.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

char *mm_stock_path_utf8(const char *directory, const char *leaf)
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

int mm_stock_write_path_utf8(const char *path, const void *bytes, size_t size)
{
    FILE *file = mm_native_stdio_open_output_utf8(path);
    int complete;
    if (!file)
        return 0;
    complete = !size || fwrite(bytes, 1, size, file) == size;
    /* The staging stream reports the write result before closing. */
    fclose(file);
    return complete;
}

int mm_stock_allocate_buffer(void *context, size_t size, void **bytes)
{
    MMNickFixupBuffer *buffer = context;
    buffer->data = size ? malloc(size) : NULL;
    buffer->size = size;
    *bytes = buffer->data;
    return !size || *bytes != NULL;
}

MMNickReadResult mm_stock_read_path_utf8(const char *path, MMU32 limit, MMNickFixupBuffer *out, int *native_error)
{
    MMWide length;
    MMNickFixupBuffer buffer;
    void *bytes;
    FILE *file;
    int complete = 0;
    *native_error = mm_native_path_file_size_utf8(path, &length);
    if (*native_error)
        return MM_NICK_READ_SIZE_ERROR;
    if (length.high || length.low > limit)
        return MM_NICK_READ_LIMIT;
    if (!mm_stock_allocate_buffer(&buffer, (size_t)length.low, &bytes))
        return MM_NICK_READ_MEMORY;
    file = mm_native_stdio_open_input_utf8(path);
    if (file)
    {
        complete = !buffer.size || fread(bytes, 1, buffer.size, file) == buffer.size;
        fclose(file);
    }
    if (!complete)
    {
        free(bytes);
        return MM_NICK_READ_ERROR;
    }
    *out = buffer;
    return MM_NICK_READ_OK;
}

static MMStockIsoResult write_archive(const char *directory, const char *name, const MMNickSourceBytes *bytes)
{
    char *path = mm_stock_path_utf8(directory, name);
    int complete;
    if (!path)
        return MM_STOCK_ISO_MEMORY;
    complete = mm_stock_write_path_utf8(path, bytes->data, bytes->size);
    free(path);
    return complete ? MM_STOCK_ISO_OK : MM_STOCK_ISO_WRITE_ERROR;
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

static MMStockIsoResult reconstruct_nick(const char *output, MMNickFixupZip *zip, const MMNickFixupPlan *plan,
    const MMNickSourceBytes *sources, const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    char *parent = mm_native_canonical_path_utf8(output, &error->native_error);
    MMNativeStage *stage;
    int status;
    if (!parent)
        return MM_STOCK_ISO_WORKSPACE_PARENT_ERROR;
    stage = mm_native_stage_open_ordinary(parent, ".import-", &status, &error->native_error,
                                         &error->workspace_path);
    free(parent);
    if (!stage)
        return status == MM_NATIVE_STAGE_MEMORY ? MM_STOCK_ISO_MEMORY : MM_STOCK_ISO_WORKSPACE_CREATE_ERROR;
    error->reconstruction = mm_nick_import(plan, zip, sources, mm_native_stage_directory(stage), output,
                                           &host->nick, &error->nick);
    mm_native_stage_remove_tree(stage);
    return error->reconstruction == MM_NICK_IMPORT_OK ? MM_STOCK_ISO_OK : MM_STOCK_ISO_RECONSTRUCTION_ERROR;
}

static MMStockIsoResult import_nick(const char *output, MMNickFixupZip *zip, const MMNickSourceBytes *sources,
    const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    MMNickFixupBuffer manifest = {NULL, 0};
    MMNickFixupPlan *plan;
    MMStockIsoResult result;
    error->zip = mm_nick_fixup_zip_read(zip, "manifest.json", MM_NICK_FIXUP_MAX_MANIFEST_BYTES,
                                        mm_stock_allocate_buffer, &manifest);
    if (error->zip == MM_NICK_ZIP_OK)
        error->manifest = mm_nick_fixup_read_json(manifest.data, manifest.size, sources, zip, &plan, &error->field);
    free(manifest.data);
    if (error->zip != MM_NICK_ZIP_OK)
        return MM_STOCK_ISO_ZIP_ERROR;
    if (error->manifest != MM_NICK_FIXUP_OK)
        return MM_STOCK_ISO_MANIFEST_ERROR;

    result = reconstruct_nick(output, zip, plan, sources, host, error);
    mm_nick_fixup_plan_destroy(plan);
    return result;
}

MMStockIsoResult mm_stock_import_iso(MMStockExpansion pack, int has_base, const char *fixups_path, const char *output,
    const MMStockIsoImportServices *host, MMStockIsoImportError *error)
{
    MMNickSourceBytes sources[MM_NICK_INPUT_COUNT];
    MMNickFixupBuffer fixups;
    MMNickFixupZip *zip;
    MMStockIsoResult result;
    const int stage = mm_native_directory_is_empty_utf8(output, &error->native_error, &error->stage_scanning);
    if (stage <= 0)
        return stage < 0 ? MM_STOCK_ISO_STAGE_ERROR : MM_STOCK_ISO_STAGE_OCCUPIED;
    if (pack == MM_STOCK_FRANKIE)
        return MM_STOCK_ISO_LOOSE_ONLY;
    if (pack == MM_STOCK_DORAEMON)
        return import_doraemon(output, host);
    if (!has_base || !fixups_path || !*fixups_path)
        return MM_STOCK_ISO_NEEDS_SUPPORT;
    if (!read_nick_sources(host, sources))
        return MM_STOCK_ISO_IO;
    error->fixup_input = mm_stock_read_path_utf8(fixups_path, MM_NICK_FIXUP_MAX_ARCHIVE_BYTES, &fixups,
                                               &error->native_error);
    if (error->fixup_input != MM_NICK_READ_OK)
        return MM_STOCK_ISO_FIXUP_READ_ERROR;
    error->zip = mm_nick_fixup_zip_open(fixups.data, fixups.size, &zip);
    result = MM_STOCK_ISO_ZIP_ERROR;
    if (error->zip == MM_NICK_ZIP_OK)
    {
        result = import_nick(output, zip, sources, host, error);
        mm_nick_fixup_zip_close(zip);
    }
    free(fixups.data);
    return result;
}
