/* Licensed under the MIT License. */
#include "mm/nick_import.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stdio.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

#define MM_NICK_PREDICTOR_LIMIT (128UL * 1024 * 1024)

typedef enum MMNickImportArea
{
    MM_NICK_IMPORT_SOURCE,
    MM_NICK_IMPORT_BASELINE,
    MM_NICK_IMPORT_CORRECTIONS,
    MM_NICK_IMPORT_FINAL,
    MM_NICK_IMPORT_PREDICTORS,
    MM_NICK_IMPORT_SAVED,
    MM_NICK_IMPORT_AREA_COUNT
} MMNickImportArea;

typedef struct MMNickWorkspace
{
    const MMNickImportServices *host;
    MMNickFixupZip *zip;
    MMNickImportError *error;
    char *areas[MM_NICK_IMPORT_AREA_COUNT];
    char *base;
    MMNickFixupBuffer predictor, residual;
    MMNickImportResult file_result;
} MMNickWorkspace;

typedef struct MMNickImageSet
{
    const MMNickFixupPlan *plan;
    size_t count;
} MMNickImageSet;

static int state_bytes(void *context, const void *bytes, size_t size)
{
    mm_sha256_update((MMSha256 *)context, bytes, size);
    return 1;
}

static int admit_image(void *context, const char *name)
{
    MMNickImageSet *images = (MMNickImageSet *)context;
    if (!mm_nick_fixup_has_image(images->plan, name))
        return 0;
    ++images->count;
    return 1;
}

static MMNickImportResult create_directory(char **path, MMNickImportError *error)
{
    const int status = mm_native_directory_reserve_utf8(*path, &error->native_error);
    if (status != MM_NATIVE_DIRECTORY_ERROR)
        return MM_NICK_IMPORT_OK;
    error->path = *path;
    *path = NULL;
    return MM_NICK_IMPORT_DIRECTORY_ERROR;
}

static MMNickImportResult verify_pack(const MMNickFixupPlan *plan, MMNickWorkspace *workspace,
                                     MMNickImportArea pack, MMNickImportArea images, MMNickImportError *error)
{
    MMSha256 hash;
    char digest[MM_SHA256_TEXT_BYTES];
    MMNickImageSet expected;
    int exported;
    MMNickImportResult checked;
    mm_sha256_init(&hash);
    if (!mm_nick_native_stream_state_utf8(workspace->areas[pack], state_bytes, &hash, &error->archive))
        return MM_NICK_IMPORT_ARCHIVE_ERROR;
    mm_sha256_digest(&hash, digest);
    if (strcmp(digest, mm_nick_fixup_state_digest(plan)))
        return pack == MM_NICK_IMPORT_BASELINE ? MM_NICK_IMPORT_BASELINE_STATE : MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES;

    checked = create_directory(&workspace->areas[images], error);
    if (checked != MM_NICK_IMPORT_OK)
        return checked;
    expected.plan = plan;
    expected.count = 0;
    exported = mm_nick_native_export_images_utf8(workspace->areas[pack], workspace->areas[images], admit_image,
                                                 &expected, &error->archive);
    if (exported < 0)
        return MM_NICK_IMPORT_ARCHIVE_ERROR;
    if (!exported || expected.count != mm_nick_fixup_image_count(plan))
        return pack == MM_NICK_IMPORT_BASELINE ? MM_NICK_IMPORT_BASELINE_IMAGES : MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES;
    return MM_NICK_IMPORT_OK;
}

static MMNickImportResult write_member(const char *directory, const char *name, const void *bytes, size_t size)
{
    char *path = mm_stock_path_utf8(directory, name);
    int complete;
    if (!path)
        return MM_NICK_IMPORT_MEMORY;
    complete = mm_stock_write_path_utf8(path, bytes, size);
    free(path);
    return complete ? MM_NICK_IMPORT_OK : MM_NICK_IMPORT_WRITE_ERROR;
}

static void release_fixup_buffers(MMNickWorkspace *workspace)
{
    free(workspace->predictor.data);
    free(workspace->residual.data);
    workspace->predictor.data = NULL;
    workspace->residual.data = NULL;
}

static int read_image(void *context, const char *name, MMNickFixupBuffer *image)
{
    MMNickWorkspace *workspace = context;
    MMNickImportError *error = workspace->error;
    char *path = mm_stock_path_utf8(workspace->areas[MM_NICK_IMPORT_PREDICTORS], name);
    release_fixup_buffers(workspace);
    if (!path)
    {
        workspace->file_result = MM_NICK_IMPORT_MEMORY;
        return 0;
    }
    error->input = mm_stock_read_path_utf8(path, MM_NICK_PREDICTOR_LIMIT, &workspace->predictor, &error->native_error);
    if (error->input == MM_NICK_READ_SIZE_ERROR)
        error->path = path;
    else
        free(path);
    if (error->input != MM_NICK_READ_OK)
    {
        workspace->file_result = MM_NICK_IMPORT_INPUT_ERROR;
        return 0;
    }
    *image = workspace->predictor;
    return 1;
}

static int read_residual(void *context, const char *member, MMU32 limit, MMNickFixupBuffer *delta)
{
    MMNickWorkspace *workspace = context;
    MMNickImportError *error = workspace->error;
    error->zip = mm_nick_fixup_zip_read(workspace->zip, member, limit, mm_stock_allocate_buffer, &workspace->residual);
    if (error->zip != MM_NICK_ZIP_OK)
    {
        workspace->file_result = MM_NICK_IMPORT_ZIP_ERROR;
        return 0;
    }
    *delta = workspace->residual;
    return 1;
}

static int write_image(void *context, const char *name, const MMNickFixupBuffer *image)
{
    MMNickWorkspace *workspace = context;
    workspace->file_result = write_member(workspace->areas[MM_NICK_IMPORT_CORRECTIONS], name, image->data, image->size);
    return workspace->file_result == MM_NICK_IMPORT_OK;
}

static int saved_digest(void *context, const char *name, char *digest)
{
    MMNickWorkspace *workspace = context;
    char *path = mm_stock_path_utf8(workspace->areas[MM_NICK_IMPORT_SAVED], name);
    FILE *file;
    MMSha256 hash;
    unsigned char buffer[65536];
    size_t count;
    int complete;
    if (!path)
    {
        workspace->file_result = MM_NICK_IMPORT_MEMORY;
        return 0;
    }
    file = mm_native_stdio_open_input_utf8(path);
    if (!file)
    {
        workspace->error->path = path;
        workspace->file_result = MM_NICK_IMPORT_HASH_OPEN_ERROR;
        return 0;
    }
    free(path);
    mm_sha256_init(&hash);
    while ((count = fread(buffer, 1, sizeof(buffer), file)) != 0)
        mm_sha256_update(&hash, buffer, count);
    complete = feof(file) && !ferror(file);
    fclose(file);
    if (!complete)
    {
        workspace->file_result = MM_NICK_IMPORT_HASH_READ_ERROR;
        return 0;
    }
    mm_sha256_digest(&hash, digest);
    return 1;
}

static MMNickImportResult publish_archive(const char *final_pack, const char *output, const char *name,
                                           MMNickImportError *error)
{
    char *source = mm_stock_path_utf8(final_pack, name);
    char *destination = mm_stock_path_utf8(output, name);
    MMNickImportResult result = MM_NICK_IMPORT_MEMORY;
    if (source && destination)
    {
        error->native_error = mm_native_file_rename_utf8(source, destination);
        if (error->native_error)
        {
            error->path = source;
            error->destination = destination;
            return MM_NICK_IMPORT_RENAME_ERROR;
        }
        result = MM_NICK_IMPORT_OK;
    }
    free(source);
    free(destination);
    return result;
}

static MMNickImportResult reconstruct(const MMNickFixupPlan *plan, const MMNickSourceBytes *sources,
                                     MMNickWorkspace *workspace, const char *output, MMNickImportError *error)
{
    const MMNickImportServices *host = workspace->host;
    MMNickFixupIO fixups = {NULL, read_image, read_residual, write_image};
    static const MMNickImportArea directories[] = {MM_NICK_IMPORT_SOURCE, MM_NICK_IMPORT_BASELINE,
                                                   MM_NICK_IMPORT_CORRECTIONS, MM_NICK_IMPORT_FINAL};
    size_t i;
    MMNickImportResult checked;
    fixups.context = workspace;
    for (i = 0; i < sizeof(directories) / sizeof(*directories); ++i)
    {
        checked = create_directory(&workspace->areas[directories[i]], error);
        if (checked != MM_NICK_IMPORT_OK)
            return checked;
    }
    for (i = 0; i < MM_NICK_INPUT_COUNT; ++i)
    {
        if (i == MM_NICK_BASE_INPUT)
            checked = mm_stock_write_path_utf8(workspace->base, sources[i].data, sources[i].size) ?
                      MM_NICK_IMPORT_OK : MM_NICK_IMPORT_WRITE_ERROR;
        else
            checked = write_member(workspace->areas[MM_NICK_IMPORT_SOURCE], mm_nick_input(i).leaf, sources[i].data,
                                   sources[i].size);
        if (checked != MM_NICK_IMPORT_OK)
            return checked;
    }
    if (!mm_nick_native_convert_utf8(workspace->areas[MM_NICK_IMPORT_SOURCE], workspace->base,
                                      workspace->areas[MM_NICK_IMPORT_BASELINE], NULL, &error->archive))
        return MM_NICK_IMPORT_ARCHIVE_ERROR;
    checked = verify_pack(plan, workspace, MM_NICK_IMPORT_BASELINE, MM_NICK_IMPORT_PREDICTORS, error);
    if (checked != MM_NICK_IMPORT_OK)
        return checked;

    error->fixup = mm_nick_fixup_apply(plan, &fixups);
    release_fixup_buffers(workspace);
    if (error->fixup != MM_NICK_APPLY_OK)
        return workspace->file_result != MM_NICK_IMPORT_OK ? workspace->file_result : MM_NICK_IMPORT_FIXUP_ERROR;
    if (host->replace_images(host->context, workspace->areas[MM_NICK_IMPORT_BASELINE],
                             workspace->areas[MM_NICK_IMPORT_CORRECTIONS], workspace->areas[MM_NICK_IMPORT_FINAL]) <= 0)
        return MM_NICK_IMPORT_IO;
    checked = verify_pack(plan, workspace, MM_NICK_IMPORT_FINAL, MM_NICK_IMPORT_SAVED, error);
    if (checked != MM_NICK_IMPORT_OK)
        return checked;
    error->fixup = mm_nick_fixup_verify_saved(plan, saved_digest, workspace);
    if (error->fixup != MM_NICK_APPLY_OK)
        return workspace->file_result != MM_NICK_IMPORT_OK ? workspace->file_result : MM_NICK_IMPORT_FIXUP_ERROR;

    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
    {
        checked = publish_archive(workspace->areas[MM_NICK_IMPORT_FINAL], output, mm_nick_output_name(i), error);
        if (checked != MM_NICK_IMPORT_OK)
            return checked;
    }
    return MM_NICK_IMPORT_OK;
}

MMNickImportResult mm_nick_import(const MMNickFixupPlan *plan, MMNickFixupZip *zip,
    const MMNickSourceBytes sources[MM_NICK_INPUT_COUNT], const char *directory, const char *output,
    const MMNickImportServices *host, MMNickImportError *error)
{
    static const char *const areas[MM_NICK_IMPORT_AREA_COUNT] = {"source", "baseline", "corrections",
                                                               "final", "images", "saved"};
    MMNickWorkspace workspace = {0};
    MMNickImportResult result = MM_NICK_IMPORT_MEMORY;
    size_t i;
    workspace.host = host;
    workspace.zip = zip;
    workspace.error = error;
    error->path = NULL;
    error->destination = NULL;
    workspace.base = mm_stock_path_utf8(directory, "base.chk");
    if (!workspace.base)
        return result;
    for (i = 0; i < MM_NICK_IMPORT_AREA_COUNT; ++i)
    {
        workspace.areas[i] = mm_stock_path_utf8(directory, areas[i]);
        if (!workspace.areas[i])
            break;
    }
    if (i == MM_NICK_IMPORT_AREA_COUNT)
        result = reconstruct(plan, sources, &workspace, output, error);
    for (i = 0; i < MM_NICK_IMPORT_AREA_COUNT; ++i)
        free(workspace.areas[i]);
    free(workspace.base);
    return result;
}
