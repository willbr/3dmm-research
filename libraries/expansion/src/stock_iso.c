/* Licensed under the MIT License. */
#include "mm/stock_iso.h"
#include "mm/native_files.h"
#include "mm/native_iso.h"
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

typedef struct MMStockDiscMembers
{
    const char *const *names;
    MMNickSourceBytes *views;
} MMStockDiscMembers;

static const char *member_name(void *context, size_t index, size_t *length)
{
    const MMStockDiscMembers *members = context;
    const char *name = members->names[index];
    *length = strlen(name);
    return name;
}

static void *allocate_member(void *context, size_t index, size_t size)
{
    MMStockDiscMembers *members = context;
    void *bytes = malloc(size);
    members->views[index].data = bytes;
    members->views[index].size = size;
    return bytes;
}

static void release_members(MMNickSourceBytes *views, size_t count)
{
    size_t i;
    for (i = 0; i < count; ++i)
        free((void *)views[i].data);
}

static MMStockIsoResult read_disc(MMStockIsoDisc disc, const char *image, const char *directory,
    const char *const *names, size_t count, MMNickSourceBytes *views, MMStockIsoImportError *error)
{
    MMStockDiscMembers members;
    MMIsoMemberRequests requests;
    size_t failed;
    members.names = names;
    members.views = views;
    requests.directory = directory;
    requests.directory_length = strlen(directory);
    requests.count = count;
    requests.context = &members;
    requests.name_at = member_name;
    requests.buffer_at = allocate_member;
    error->disc = disc;
    error->disc_status = mm_native_iso_read_members_utf8(image, &requests, &failed, &error->native_error);
    error->disc_member = error->disc_status == MM_ISO_REQUEST_FILE ? names[failed] : NULL;
    return error->disc_status == MM_ISO_OK ? MM_STOCK_ISO_OK : MM_STOCK_ISO_DISC_ERROR;
}

static MMStockIsoResult read_nick_sources(const char *image, const char *base_image, MMNickSourceBytes *sources,
                                         MMStockIsoImportError *error)
{
    const char *leaves[MM_NICK_BASE_INPUT];
    const MMNickInput base = mm_nick_input(MM_NICK_BASE_INPUT);
    MMStockIsoResult result;
    size_t index;
    for (index = 0; index < MM_NICK_BASE_INPUT; ++index)
        leaves[index] = mm_nick_input(index).leaf;
    result = read_disc(MM_STOCK_ISO_EXPANSION_DISC, image, mm_nick_input(0).directory, leaves, MM_NICK_BASE_INPUT,
                       sources, error);
    if (result != MM_STOCK_ISO_OK)
        return result;
    return read_disc(MM_STOCK_ISO_BASE_DISC, base_image, base.directory, &base.leaf, 1, sources + MM_NICK_BASE_INPUT,
                     error);
}

static MMStockIsoResult import_doraemon(const char *image, const char *output, MMStockIsoImportError *error)
{
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(MM_STOCK_DORAEMON);
    MMNickSourceBytes *views = calloc(definition->archive_count, sizeof(*views));
    MMStockIsoResult result;
    size_t i;
    if (!views)
        return MM_STOCK_ISO_MEMORY;
    result = read_disc(MM_STOCK_ISO_EXPANSION_DISC, image, "CONTENTS", definition->archives,
                       definition->archive_count, views, error);
    for (i = 0; i < definition->archive_count && result == MM_STOCK_ISO_OK; ++i)
        result = write_archive(output, definition->archives[i], &views[i]);
    release_members(views, definition->archive_count);
    free(views);
    return result;
}

static MMStockIsoResult reconstruct_nick(const char *output, MMNickFixupZip *zip, const MMNickFixupPlan *plan,
    const MMNickSourceBytes *sources, const MMNickImportServices *host, MMStockIsoImportError *error)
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
                                           host, &error->nick);
    mm_native_stage_remove_tree(stage);
    return error->reconstruction == MM_NICK_IMPORT_OK ? MM_STOCK_ISO_OK : MM_STOCK_ISO_RECONSTRUCTION_ERROR;
}

static MMStockIsoResult import_nick_pack(const char *output, MMNickFixupZip *zip, const MMNickSourceBytes *sources,
    const MMNickImportServices *host, MMStockIsoImportError *error)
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

static MMStockIsoResult import_nick_fixups(const char *fixups_path, const char *output,
    const MMNickSourceBytes *sources, const MMNickImportServices *host, MMStockIsoImportError *error)
{
    MMNickFixupBuffer fixups;
    MMNickFixupZip *zip;
    MMStockIsoResult result;
    error->fixup_input = mm_stock_read_path_utf8(fixups_path, MM_NICK_FIXUP_MAX_ARCHIVE_BYTES, &fixups,
                                               &error->native_error);
    if (error->fixup_input != MM_NICK_READ_OK)
        return MM_STOCK_ISO_FIXUP_READ_ERROR;
    error->zip = mm_nick_fixup_zip_open(fixups.data, fixups.size, &zip);
    result = MM_STOCK_ISO_ZIP_ERROR;
    if (error->zip == MM_NICK_ZIP_OK)
    {
        result = import_nick_pack(output, zip, sources, host, error);
        mm_nick_fixup_zip_close(zip);
    }
    free(fixups.data);
    return result;
}

MMStockIsoResult mm_stock_import_iso(MMStockExpansion pack, const char *image, const char *base_image,
    const char *fixups_path, const char *output, const MMNickImportServices *host, MMStockIsoImportError *error)
{
    MMNickSourceBytes sources[MM_NICK_INPUT_COUNT] = {{NULL, 0}};
    MMStockIsoResult result;
    const int stage = mm_native_directory_is_empty_utf8(output, &error->native_error, &error->stage_scanning);
    if (stage <= 0)
        return stage < 0 ? MM_STOCK_ISO_STAGE_ERROR : MM_STOCK_ISO_STAGE_OCCUPIED;
    if (pack == MM_STOCK_FRANKIE)
        return MM_STOCK_ISO_LOOSE_ONLY;
    if (pack == MM_STOCK_DORAEMON)
        return import_doraemon(image, output, error);
    if (!base_image || !*base_image || !fixups_path || !*fixups_path)
        return MM_STOCK_ISO_NEEDS_SUPPORT;
    result = read_nick_sources(image, base_image, sources, error);
    if (result == MM_STOCK_ISO_OK)
        result = import_nick_fixups(fixups_path, output, sources, host, error);
    release_members(sources, MM_NICK_INPUT_COUNT);
    return result;
}
