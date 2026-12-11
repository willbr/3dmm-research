/* Licensed under the MIT License. */
#include "mm/iso9660.h"
#include "mm/managed_pack.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "managed_path.h"
#include "package_json.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

#define SOURCE_LIMIT (256UL * 1024 * 1024)
#define ARCHIVE_LIMIT (128UL * 1024 * 1024)

typedef struct InputName
{
    const char *name;
    size_t index;
} InputName;

typedef struct StagedFile
{
    size_t source;
    MMWide size;
    char digest[MM_SHA256_TEXT_BYTES];
} StagedFile;

typedef struct StageDirectory
{
    char *output, *canonical_parent;
} StageDirectory;

static MMManagedResult prepare_stage(const char *root, const char *folder, const char *generation,
                                     void *context, MMManagedDirectoryError report, StageDirectory *);

static int compare_inputs(const void *first, const void *second)
{
    return mm_iso_compare_names(((const InputName *)first)->name, ((const InputName *)second)->name);
}

static MMManagedResult find_sources(const char *const *names, size_t count, const char *const *inputs,
                                    size_t input_count, const MMManagedStageServices *services, StagedFile *files,
                                    const char **detail)
{
    InputName *sorted = NULL;
    size_t index;
    MMManagedResult result = MM_MANAGED_OK;
    if (input_count)
    {
        if (input_count > (size_t)-1 / sizeof(*sorted))
            return MM_MANAGED_MEMORY;
        sorted = (InputName *)malloc(input_count * sizeof(*sorted));
        if (!sorted)
            return MM_MANAGED_MEMORY;
        for (index = 0; index < input_count; ++index)
        {
            sorted[index].name = inputs[index];
            sorted[index].index = index;
        }
        qsort(sorted, input_count, sizeof(*sorted), compare_inputs);
        for (index = 1; index < input_count; ++index)
            if (!compare_inputs(sorted + index - 1, sorted + index))
            {
                result = MM_MANAGED_AMBIGUOUS_SOURCE;
                goto done;
            }
    }
    for (index = 0; index < count; ++index)
    {
        InputName key = {NULL, 0};
        const InputName *input;
        MMManagedFileInfo info;
        key.name = names[index];
        input = sorted ? (const InputName *)bsearch(&key, sorted, input_count, sizeof(*sorted), compare_inputs) : NULL;
        if (input && !services->source_info(services->context, input->index, &info))
        {
            result = MM_MANAGED_HOST_ERROR;
            break;
        }
        if (!input || info.type != MM_MANAGED_REGULAR || info.size.high || !info.size.low ||
            info.size.low > SOURCE_LIMIT)
        {
            *detail = names[index];
            result = MM_MANAGED_INVALID_SOURCE;
            break;
        }
        files[index].source = input->index;
    }
done:
    free(sorted);
    return result;
}

static void append_size(sqlite3_str *out, MMWide size)
{
    char decimal[20];
    char *start = decimal + sizeof(decimal);
    MMU32 words[4];
    words[0] = (MMU32)size.high >> 16;
    words[1] = (MMU32)size.high & 0xffffU;
    words[2] = size.low >> 16;
    words[3] = size.low & 0xffffU;
    do
    {
        MMU32 remainder = 0;
        size_t word;
        for (word = 0; word < 4; ++word)
        {
            const MMU32 part = (remainder << 16) | words[word];
            words[word] = part / 10;
            remainder = part % 10;
        }
        *--start = (char)('0' + remainder);
    } while (words[0] || words[1] || words[2] || words[3]);
    sqlite3_str_append(out, start, (int)(decimal + sizeof(decimal) - start));
}

static MMManagedResult save_manifest(const char *pack, const char *const *names, size_t count, const StagedFile *files,
                                     const MMManagedStageServices *services, int *attempted)
{
    sqlite3_str *out = sqlite3_str_new(NULL);
    char *text;
    int length, status;
    size_t index;
    MMManagedResult result;
    sqlite3_str_appendall(out, "{\n  \"files\": [");
    for (index = 0; index < count; ++index)
    {
        if (index)
            sqlite3_str_appendchar(out, 1, ',');
        sqlite3_str_appendall(out, "\n    {\n      \"name\": ");
        mm_package_json_append_string(out, names[index], strlen(names[index]));
        sqlite3_str_appendall(out, ",\n      \"sha256\": ");
        mm_package_json_append_string(out, files[index].digest, strlen(files[index].digest));
        sqlite3_str_appendall(out, ",\n      \"size\": ");
        append_size(out, files[index].size);
        sqlite3_str_appendall(out, "\n    }");
    }
    if (count)
        sqlite3_str_appendall(out, "\n  ");
    sqlite3_str_appendall(out, "],\n  \"pack\": ");
    mm_package_json_append_string(out, pack, strlen(pack));
    sqlite3_str_appendall(out, ",\n  \"schema\": \"3dmm-managed-pack-1\"\n}\n");
    status = sqlite3_str_errcode(out);
    length = sqlite3_str_length(out);
    text = sqlite3_str_finish(out);
    if (status == SQLITE_TOOBIG || (size_t)length > MM_MANAGED_MANIFEST_LIMIT)
        result = MM_MANAGED_INVALID_JSON;
    else if (!text)
        result = MM_MANAGED_MEMORY;
    else
    {
        *attempted = 1;
        result =
            services->write_manifest(services->context, text, (size_t)length) ? MM_MANAGED_OK : MM_MANAGED_HOST_ERROR;
    }
    sqlite3_free(text);
    return result;
}

MMManagedResult mm_managed_stage(const char *root, const char *pack, const char *const *names, size_t count,
                                 const char *const *inputs, size_t input_count, const MMManagedStageServices *services,
                                 const char **detail)
{
    void *context = services->context;
    StagedFile *files = NULL;
    StageDirectory directory = {NULL, NULL};
    const char *generation;
    size_t index, copied = 0;
    int manifest_attempted = 0;
    MMManagedResult result;
    *detail = NULL;
    if (count)
    {
        if (count > (size_t)-1 / sizeof(*files))
            return MM_MANAGED_MEMORY;
        files = (StagedFile *)malloc(count * sizeof(*files));
        if (!files)
            return MM_MANAGED_MEMORY;
    }
    result = find_sources(names, count, inputs, input_count, services, files, detail);
    if (result != MM_MANAGED_OK)
        goto done;
    generation = services->new_generation(context);
    if (!generation)
    {
        result = MM_MANAGED_HOST_ERROR;
        goto done;
    }
    result = prepare_stage(root, ".pending", generation, context, services->directory_error, &directory);
    if (result != MM_MANAGED_OK)
        goto done;
    if (!services->stage_path(context, directory.output))
        result = MM_MANAGED_HOST_ERROR;
    for (index = 0; index < count && result == MM_MANAGED_OK; ++index)
    {
        const char *name = names[index];
        StagedFile *file = &files[index];
        ++copied;
        if (!services->copy_file(context, file->source, name) ||
            !services->validate_archive(context, name, ARCHIVE_LIMIT) ||
            !services->file_size(context, name, &file->size) || !services->hash_file(context, name, file->digest))
            result = MM_MANAGED_HOST_ERROR;
    }
    if (result == MM_MANAGED_OK)
        result = save_manifest(pack, names, count, files, services, &manifest_attempted);
    if (result != MM_MANAGED_OK)
    {
        for (index = 0; index < copied; ++index)
            mm_native_remove_stage_entry_utf8(directory.canonical_parent, generation, names[index]);
        if (manifest_attempted)
            mm_native_remove_stage_entry_utf8(directory.canonical_parent, generation, "pack.json");
        mm_native_remove_stage_entry_utf8(directory.canonical_parent, generation, NULL);
    }
done:
    free(directory.canonical_parent);
    free(directory.output);
    free(files);
    return result;
}

static MMManagedResult check_path(const char *root, const char *folder, const char *generation, size_t length,
                                  char **output, void *context, MMManagedDirectoryError report)
{
    MMManagedDirectoryOperation operation;
    int error;
    const MMManagedPathResult result = mm_managed_generation_path_utf8(root, folder, generation, length, output, &error);
    switch (result)
    {
    case MM_MANAGED_PATH_OK:
        return MM_MANAGED_OK;
    case MM_MANAGED_PATH_MEMORY:
        return MM_MANAGED_MEMORY;
    case MM_MANAGED_PATH_INVALID:
        operation = MM_MANAGED_DIRECTORY_GENERATION;
        break;
    case MM_MANAGED_PATH_LINK:
        operation = MM_MANAGED_DIRECTORY_LINK;
        break;
    case MM_MANAGED_PATH_OUTSIDE_ROOT:
        operation = MM_MANAGED_DIRECTORY_OUTSIDE_ROOT;
        break;
    case MM_MANAGED_PATH_STATUS:
    default:
        operation = MM_MANAGED_DIRECTORY_PATH_STATUS;
        break;
    case MM_MANAGED_PATH_CANONICAL:
        operation = MM_MANAGED_DIRECTORY_CANONICAL;
        break;
    }
    report(context, operation, *output ? *output : root, NULL, error);
    return MM_MANAGED_HOST_ERROR;
}

static MMManagedResult reserve_directory(const char *root, const char *parent, StageDirectory *stage,
                                          void *context, MMManagedDirectoryError report)
{
    char *canonical_root = NULL, *existing;
    const char *path = stage->output;
    MMManagedDirectoryOperation operation;
    int error = 0, created;
    if (mm_native_directory_ensure_utf8(parent, &error) != 1)
    {
        operation = MM_MANAGED_DIRECTORY_CREATE_PARENT;
        path = parent;
        goto failed;
    }
    canonical_root = mm_native_canonical_stage_parent_utf8(root, &error);
    if (!canonical_root)
    {
        operation = MM_MANAGED_DIRECTORY_CANONICAL;
        path = root;
        goto failed;
    }
    stage->canonical_parent = mm_native_canonical_stage_parent_utf8(parent, &error);
    if (!stage->canonical_parent)
    {
        operation = MM_MANAGED_DIRECTORY_CANONICAL;
        path = parent;
        goto failed;
    }
    if (strcmp(canonical_root, stage->canonical_parent) && !mm_managed_path_beneath(canonical_root, stage->canonical_parent))
    {
        operation = MM_MANAGED_DIRECTORY_OUTSIDE_ROOT;
        goto failed;
    }
    created = mm_native_directory_reserve_utf8(stage->output, &error);
    if (created == MM_NATIVE_DIRECTORY_CREATED)
    {
        free(canonical_root);
        return MM_MANAGED_OK;
    }
    operation = MM_MANAGED_DIRECTORY_CREATE;
    if (created == MM_NATIVE_DIRECTORY_EXISTS)
    {
        existing = mm_native_canonical_stage_parent_utf8(stage->output, NULL);
        operation = existing && !mm_managed_path_beneath(canonical_root, existing) ?
            MM_MANAGED_DIRECTORY_OUTSIDE_ROOT : MM_MANAGED_DIRECTORY_COLLISION;
        free(existing);
    }
failed:
    free(canonical_root);
    report(context, operation, path, NULL, error);
    return MM_MANAGED_HOST_ERROR;
}

static MMManagedResult prepare_stage(const char *root, const char *folder, const char *generation,
                                     void *context, MMManagedDirectoryError report, StageDirectory *stage)
{
    char *parent;
    MMManagedResult result = check_path(root, folder, generation, strlen(generation), &stage->output, context, report);
    if (result != MM_MANAGED_OK)
        return result;
    parent = mm_stock_path_utf8(root, folder);
    if (!parent)
        return MM_MANAGED_MEMORY;
    result = reserve_directory(root, parent, stage, context, report);
    free(parent);
    return result;
}

static MMManagedResult publish_directory(const char *parent, const char *pending, const char *destination,
                                          const MMManagedPublishServices *services)
{
    MMManagedDirectoryOperation operation;
    const char *path = destination, *other = NULL;
    int error, occupied;
    if (mm_native_directory_ensure_utf8(parent, &error) != 1)
    {
        operation = MM_MANAGED_DIRECTORY_CREATE_PARENT;
        path = parent;
    }
    else
    {
        occupied = mm_native_path_exists_utf8(destination, &error);
        if (occupied < 0)
            operation = MM_MANAGED_DIRECTORY_PATH_STATUS;
        else if (occupied)
            operation = MM_MANAGED_DIRECTORY_PUBLISH_COLLISION;
        else
        {
            error = mm_native_directory_publish_utf8_result(pending, destination);
            if (!error)
                return MM_MANAGED_OK;
            if (mm_native_path_exists_utf8(destination, NULL) > 0)
                operation = MM_MANAGED_DIRECTORY_PUBLISH_COLLISION;
            else
            {
                operation = MM_MANAGED_DIRECTORY_RENAME;
                path = pending;
                other = destination;
            }
        }
    }
    services->directory_error(services->context, operation, path, other, error);
    return MM_MANAGED_HOST_ERROR;
}

MMManagedResult mm_managed_publish(const char *root, const char *pack, const char *generation, size_t length,
                                   const MMManagedPublishServices *services)
{
    void *context = services->context;
    char *pending, *destination = NULL, *parent = NULL;
    MMManagedManifest *manifest = NULL;
    MMManagedServices files;
    MMManagedResult result = check_path(root, ".pending", generation, length, &pending, context,
                                        services->directory_error);
    if (result != MM_MANAGED_OK)
        goto done;
    if (!services->load_pending(context, pending, &manifest, &files))
    {
        result = MM_MANAGED_HOST_ERROR;
        goto done;
    }
    result = mm_managed_verify(manifest, &files, MM_MANAGED_PUBLISH);
    if (result != MM_MANAGED_OK)
        goto done;
    result = check_path(root, pack, generation, length, &destination, context, services->directory_error);
    if (result == MM_MANAGED_OK)
    {
        parent = mm_stock_path_utf8(root, pack);
        result = parent ? publish_directory(parent, pending, destination, services) : MM_MANAGED_MEMORY;
    }
done:
    mm_managed_manifest_destroy(manifest);
    free(pending);
    free(destination);
    free(parent);
    return result;
}

static int remove_iso_import(const MMStockExpansionDefinition *pack, const char *output, const char *canonical_parent,
                             const char *generation, const MMManagedIsoStageServices *services, int best_effort)
{
    const char *name;
    size_t index;
    int error;
    for (index = 0; index < pack->archive_count; ++index)
    {
        name = pack->archives[index];
        error = mm_native_remove_stage_entry_utf8(canonical_parent, generation, name);
        if (error && !best_effort)
        {
            services->directory_error(services->context, MM_MANAGED_DIRECTORY_REMOVE, output, name, error);
            return 0;
        }
    }
    error = mm_native_remove_stage_entry_utf8(canonical_parent, generation, NULL);
    if (error && !best_effort)
        services->directory_error(services->context, MM_MANAGED_DIRECTORY_REMOVE, output, NULL, error);
    return !error;
}

MMManagedResult mm_managed_stage_iso(const MMStockIsoSource *source, const char *root, const char *generation,
                                     const MMManagedIsoStageServices *services)
{
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(source->pack);
    void *context = services->context;
    StageDirectory directory = {NULL, NULL};
    int staged;
    MMManagedResult result;
    if (!definition)
        return MM_MANAGED_INVALID_SOURCE;
    result = prepare_stage(root, ".imports", generation, context, services->directory_error, &directory);
    if (result == MM_MANAGED_OK)
    {
        staged = mm_stock_import_iso_report(source, directory.output, services->import_error, context) == MM_STOCK_ISO_OK &&
                 services->stage_folder(context, directory.output);
        if (!staged || !remove_iso_import(definition, directory.output, directory.canonical_parent, generation, services, 0))
        {
            remove_iso_import(definition, directory.output, directory.canonical_parent, generation, services, 1);
            if (staged)
                services->discard_stage(context);
            result = MM_MANAGED_HOST_ERROR;
        }
    }
    free(directory.canonical_parent);
    free(directory.output);
    return result;
}
