/* Licensed under the MIT License. */
#include "mm/iso9660.h"
#include "mm/managed_pack.h"
#include "mm/chunk_storage.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "managed_files.h"
#include "managed_path.h"
#include "managed_stage.h"
#include "package_json.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

#define SOURCE_LIMIT (256UL * 1024 * 1024)
#define ARCHIVE_LIMIT (128UL * 1024 * 1024)

typedef struct SourceNames
{
    const char *path;
    const MMManagedStageServices *services;
    const char **names;
    size_t count, capacity;
} SourceNames;

typedef struct StagedFile
{
    char *source;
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
    return mm_iso_compare_names(*(const char *const *)first, *(const char *const *)second);
}

static int collect_source(void *context, const char *name)
{
    SourceNames *source = context;
    char *copy;
    if (source->count == source->capacity)
    {
        const char **grown;
        const size_t capacity = source->capacity ? source->capacity * 2 : 16;
        if (capacity < source->capacity || capacity > (size_t)-1 / sizeof(*grown))
            return 0;
        grown = realloc(source->names, capacity * sizeof(*grown));
        if (!grown)
            return 0;
        source->names = grown;
        source->capacity = capacity;
    }
    copy = mm_stock_path_utf8("", name);
    if (!copy)
        return 0;
    source->names[source->count++] = copy;
    return 1;
}

static void source_scan_error(void *context, MMNativeScanOperation operation, const char *leaf, int error)
{
    const SourceNames *source = context;
    (void)operation;
    (void)leaf;
    source->services->directory_error(source->services->context, MM_MANAGED_DIRECTORY_SCAN, source->path, NULL, error);
}

static MMManagedResult check_source(const SourceNames *source, const char *name, StagedFile *file)
{
    const MMManagedStageServices *services = source->services;
    const char *const *input;
    MMManagedFileType type;
    MMWide size;
    int error;
    MMManagedResult result;
    input = source->count ? bsearch(&name, source->names, source->count, sizeof(*source->names), compare_inputs) : NULL;
    if (!input)
        return MM_MANAGED_INVALID_SOURCE;
    file->source = mm_stock_path_utf8(source->path, *input);
    if (!file->source)
        return MM_MANAGED_MEMORY;
    result = mm_managed_file_type(file->source, &type, services->directory_error, services->context);
    if (result != MM_MANAGED_OK)
        return result;
    if (type != MM_MANAGED_REGULAR)
        return MM_MANAGED_INVALID_SOURCE;
    error = mm_native_path_file_size_utf8(file->source, &size);
    if (error)
    {
        services->directory_error(services->context, MM_MANAGED_FILE_SIZE, file->source, NULL, error);
        return MM_MANAGED_HOST_ERROR;
    }
    return size.high || !size.low || size.low > SOURCE_LIMIT ? MM_MANAGED_INVALID_SOURCE : MM_MANAGED_OK;
}

static MMManagedResult find_sources(const char *path, const MMStockExpansionDefinition *definition,
                                    const MMManagedStageServices *services, StagedFile *files, const char **detail)
{
    SourceNames source = {NULL, NULL, NULL, 0, 0};
    size_t index;
    int visited;
    MMManagedResult result = MM_MANAGED_OK;
    source.path = path;
    source.services = services;
    visited = mm_native_visit_entries_utf8(path, collect_source, source_scan_error, &source);
    if (visited != 1)
        result = visited < 0 ? MM_MANAGED_HOST_ERROR : MM_MANAGED_MEMORY;
    if (result == MM_MANAGED_OK && source.count > 1)
    {
        qsort(source.names, source.count, sizeof(*source.names), compare_inputs);
        for (index = 1; index < source.count; ++index)
            if (!compare_inputs(source.names + index - 1, source.names + index))
            {
                result = MM_MANAGED_AMBIGUOUS_SOURCE;
                break;
            }
    }
    for (index = 0; index < definition->archive_count && result == MM_MANAGED_OK; ++index)
    {
        const char *name = definition->archives[index];
        result = check_source(&source, name, &files[index]);
        if (result == MM_MANAGED_INVALID_SOURCE)
            *detail = name;
    }
    for (index = 0; index < source.count; ++index)
        free((void *)source.names[index]);
    free(source.names);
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

static MMManagedResult write_manifest(const char *directory, const char *text, size_t length,
                                      const MMManagedStageServices *services, int *created)
{
    char *path = mm_stock_path_utf8(directory, "pack.json");
    void *file;
    int written, closed;
    if (!path)
        return MM_MANAGED_MEMORY;
    file = mm_native_file_create_output(path);
    *created = file != NULL;
    written = file && mm_native_file_write_exact(file, text, length);
    closed = mm_native_file_close_checked(file);
    if (!written || !closed)
        services->directory_error(services->context, MM_MANAGED_FILE_MANIFEST_WRITE, path, NULL, 0);
    free(path);
    return written && closed ? MM_MANAGED_OK : MM_MANAGED_HOST_ERROR;
}

static MMManagedResult save_manifest(const char *directory, const MMStockExpansionDefinition *definition,
                                     const StagedFile *files, const MMManagedStageServices *services, int *created)
{
    sqlite3_str *out = sqlite3_str_new(NULL);
    const char *const *names = definition->archives;
    const size_t count = definition->archive_count;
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
    mm_package_json_append_string(out, definition->key, strlen(definition->key));
    sqlite3_str_appendall(out, ",\n  \"schema\": \"3dmm-managed-pack-1\"\n}\n");
    status = sqlite3_str_errcode(out);
    length = sqlite3_str_length(out);
    text = sqlite3_str_finish(out);
    if (status == SQLITE_TOOBIG || (size_t)length > MM_MANAGED_MANIFEST_LIMIT)
        result = MM_MANAGED_INVALID_JSON;
    else if (!text)
        result = MM_MANAGED_MEMORY;
    else
        result = write_manifest(directory, text, (size_t)length, services, created);
    sqlite3_free(text);
    return result;
}

static MMChunkArchiveResult validate_archive(const char *path)
{
    const unsigned short one = 1;
    MMChunkPolicy policy = {0, 0, 516};
    MMNativeOpenOptions options;
    MMReadStream stream;
    MMChunkArchiveResult result = MM_CHUNK_ARCHIVE_INDEX;
    void *file;
    policy.native_big_endian = *(const unsigned char *)&one == 0;
    mm_native_open_options_init(&options);
    options.deny_write = 0;
    file = mm_native_file_open_utf8(path, &options);
    if (mm_native_file_read_stream(file, &stream))
        result = mm_chunk_archive_validate(&stream, &policy, ARCHIVE_LIMIT, 0);
    mm_native_file_close(file);
    return result;
}

static MMManagedResult stage_archive(const char *directory, const char *name, StagedFile *file,
                                     const MMManagedStageServices *services, int *cleanup)
{
    void *context = services->context;
    MMManagedDirectoryError report = services->directory_error;
    MMChunkArchiveResult archive;
    MMManagedDirectoryOperation operation;
    int error;
    MMManagedResult result = MM_MANAGED_HOST_ERROR;
    char *path = mm_stock_path_utf8(directory, name);
    *cleanup = 0;
    if (!path)
        return MM_MANAGED_MEMORY;
    error = mm_native_copy_file_utf8(file->source, path, cleanup);
    if (error)
        report(context, MM_MANAGED_FILE_COPY, file->source, path, error);
    else if ((archive = validate_archive(path)) != MM_CHUNK_ARCHIVE_OK)
    {
        operation = MM_MANAGED_FILE_ARCHIVE_INDEX;
        if (archive == MM_CHUNK_ARCHIVE_GRAPH)
            operation = MM_MANAGED_FILE_ARCHIVE_GRAPH;
        else if (archive == MM_CHUNK_ARCHIVE_PAYLOAD)
            operation = MM_MANAGED_FILE_ARCHIVE_PAYLOAD;
        report(context, operation, path, NULL, 0);
    }
    else if ((error = mm_native_path_file_size_utf8(path, &file->size)) != 0)
        report(context, MM_MANAGED_FILE_SIZE, path, NULL, error);
    else
        result = mm_managed_hash_file(path, file->digest, report, context);
    free(path);
    return result;
}

void mm_managed_stage_destroy(MMManagedStage *stage)
{
    if (stage)
    {
        free(stage->root);
        free(stage->pending);
        free(stage);
    }
}

const char *mm_managed_stage_generation(const MMManagedStage *stage)
{
    return stage ? stage->generation : "";
}

const char *mm_managed_stage_pending_path(const MMManagedStage *stage)
{
    return stage ? stage->pending : NULL;
}

MMManagedResult mm_managed_stage(const char *root, const char *source, const MMStockExpansionDefinition *definition,
                                 const MMManagedStageServices *services, MMManagedStage **output, const char **detail)
{
    void *context = services->context;
    const size_t count = definition->archive_count;
    StagedFile *files = NULL;
    StageDirectory directory = {NULL, NULL};
    MMManagedStage *stage = NULL;
    MMU32 words[4];
    size_t index, copied = 0;
    int manifest_created = 0;
    MMManagedResult result;
    *output = NULL;
    *detail = NULL;
    if (count)
    {
        if (count > (size_t)-1 / sizeof(*files))
            return MM_MANAGED_MEMORY;
        files = calloc(count, sizeof(*files));
        if (!files)
            return MM_MANAGED_MEMORY;
    }
    result = find_sources(source, definition, services, files, detail);
    if (result != MM_MANAGED_OK)
        goto done;
    if (!services->generation_words(context, words))
    {
        result = MM_MANAGED_HOST_ERROR;
        goto done;
    }
    result = MM_MANAGED_MEMORY;
    stage = calloc(1, sizeof(*stage));
    if (!stage)
        goto done;
    stage->root = mm_stock_path_utf8("", root);
    if (!stage->root)
        goto done;
    stage->definition = definition;
    mm_managed_generation_format(words, stage->generation);
    result = prepare_stage(root, ".pending", stage->generation, context, services->directory_error, &directory);
    if (result != MM_MANAGED_OK)
        goto done;
    if (services->stage_reserved && !services->stage_reserved(context, directory.output))
        result = MM_MANAGED_HOST_ERROR;
    for (index = 0; index < count && result == MM_MANAGED_OK; ++index)
    {
        int cleanup;
        result = stage_archive(directory.output, definition->archives[index], &files[index], services, &cleanup);
        copied += (size_t)cleanup;
    }
    if (result == MM_MANAGED_OK)
        result = save_manifest(directory.output, definition, files, services, &manifest_created);
    if (result != MM_MANAGED_OK)
    {
        for (index = 0; index < copied; ++index)
            mm_native_remove_stage_entry_utf8(directory.canonical_parent, stage->generation, definition->archives[index]);
        if (manifest_created)
            mm_native_remove_stage_entry_utf8(directory.canonical_parent, stage->generation, "pack.json");
        mm_native_remove_stage_entry_utf8(directory.canonical_parent, stage->generation, NULL);
    }
    else
    {
        stage->pending = directory.output;
        directory.output = NULL;
        *output = stage;
        stage = NULL;
    }
done:
    mm_managed_stage_destroy(stage);
    free(directory.canonical_parent);
    free(directory.output);
    for (index = 0; index < count; ++index)
        free(files[index].source);
    free(files);
    return result;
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
    MMManagedResult result = mm_managed_check_path(root, folder, generation, strlen(generation), &stage->output, context, report);
    if (result != MM_MANAGED_OK)
        return result;
    parent = mm_stock_path_utf8(root, folder);
    if (!parent)
        return MM_MANAGED_MEMORY;
    result = reserve_directory(root, parent, stage, context, report);
    free(parent);
    return result;
}

static int remove_iso_import(const MMStockExpansionDefinition *pack, const StageDirectory *directory,
                             const char *generation, MMManagedDirectoryError report, void *context)
{
    const char *name;
    size_t index;
    int error;
    for (index = 0; index < pack->archive_count; ++index)
    {
        name = pack->archives[index];
        error = mm_native_remove_stage_entry_utf8(directory->canonical_parent, generation, name);
        if (error && report)
        {
            report(context, MM_MANAGED_DIRECTORY_REMOVE, directory->output, name, error);
            return 0;
        }
    }
    error = mm_native_remove_stage_entry_utf8(directory->canonical_parent, generation, NULL);
    if (error && report)
        report(context, MM_MANAGED_DIRECTORY_REMOVE, directory->output, NULL, error);
    return !error;
}

static void ignore_rollback_error(void *context, MMManagedDirectoryOperation operation, const char *path,
                                  const char *other, int error)
{
    (void)context;
    (void)operation;
    (void)path;
    (void)other;
    (void)error;
}

MMManagedResult mm_managed_stage_iso(const MMStockIsoSource *source, const char *root, const char *generation,
                                     const MMManagedIsoStageServices *services, MMManagedStage **output,
                                     const char **detail)
{
    const MMStockExpansionDefinition *definition = mm_stock_expansion_definition(source->pack);
    void *context = services->pending.context;
    StageDirectory directory = {NULL, NULL};
    MMManagedResult result;
    *output = NULL;
    *detail = NULL;
    if (!definition)
        return MM_MANAGED_INVALID_SOURCE;
    result = prepare_stage(root, ".imports", generation, context, services->import_directory_error, &directory);
    if (result == MM_MANAGED_OK)
    {
        if (mm_stock_import_iso_report(source, directory.output, services->import_error, context) == MM_STOCK_ISO_OK)
            result = mm_managed_stage(root, directory.output, definition, &services->pending, output, detail);
        else
            result = MM_MANAGED_HOST_ERROR;
        if (result == MM_MANAGED_OK &&
            !remove_iso_import(definition, &directory, generation, services->import_directory_error, context))
            result = MM_MANAGED_HOST_ERROR;
        if (result != MM_MANAGED_OK)
        {
            remove_iso_import(definition, &directory, generation, NULL, NULL);
            if (*output)
            {
                const char *rollback_detail;
                mm_managed_discard(root, *output, &rollback_detail, ignore_rollback_error, NULL);
                mm_managed_stage_destroy(*output);
                *output = NULL;
            }
        }
    }
    free(directory.canonical_parent);
    free(directory.output);
    return result;
}
