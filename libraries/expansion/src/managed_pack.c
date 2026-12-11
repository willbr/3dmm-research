/* Licensed under the MIT License. */
#include "mm/managed_pack.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include "mm/native_stdio.h"
#include "managed_files.h"
#include "managed_path.h"
#include "managed_stage.h"
#include "package_json.h"
#include "stock_files.h"
#include <stdlib.h>
#include <string.h>

typedef struct OwnedFile
{
    const char *name;
    MMWide size;
    char digest[MM_SHA256_TEXT_BYTES];
} OwnedFile;

struct MMManagedManifest
{
    size_t count;
    OwnedFile *files;
};

typedef struct JsonObject
{
    sqlite3_stmt *field;
    const char *text, *type;
    int length;
} JsonObject;

static const char *column_text(sqlite3_stmt *row, int index)
{
    return (const char *)sqlite3_column_text(row, index);
}

static MMManagedResult json_failure(sqlite3 *db)
{
    return sqlite3_errcode(db) == SQLITE_NOMEM ? MM_MANAGED_MEMORY : MM_MANAGED_INVALID_JSON;
}

static MMManagedResult read_field(const JsonObject *object, const char *key, const char *required_type,
                                  const char **detail)
{
    sqlite3_stmt *field = object->field;
    const char *type;
    int status;
    if (strcmp(object->type, "object"))
    {
        *detail = mm_package_json_type_name(object->type);
        return MM_MANAGED_EXPECTED_OBJECT;
    }
    status = mm_package_json_find_field(field, object->text, object->length, key);
    if (status == SQLITE_DONE)
    {
        *detail = key;
        return MM_MANAGED_MISSING_KEY;
    }
    type = status == SQLITE_ROW ? column_text(field, 0) : NULL;
    if (!type)
        return json_failure(sqlite3_db_handle(field));
    if (!required_type || !strcmp(type, required_type))
        return MM_MANAGED_OK;
    if (!strcmp(required_type, "text"))
    {
        *detail = mm_package_json_type_name(type);
        return MM_MANAGED_EXPECTED_STRING;
    }
    return MM_MANAGED_WRONG_PACK;
}

static int field_equals(sqlite3_stmt *field, const char *expected)
{
    const char *value = column_text(field, 1);
    const size_t count = (size_t)sqlite3_column_bytes(field, 1);
    return value && strlen(expected) == count && !memcmp(value, expected, count);
}

static MMManagedResult read_header(const JsonObject *root, const char *pack, const char **detail)
{
    const char *keys[] = {"schema", "pack"};
    const char *expected[] = {"3dmm-managed-pack-1", NULL};
    size_t index;
    expected[1] = pack;
    for (index = 0; index < sizeof(keys) / sizeof(*keys); ++index)
    {
        MMManagedResult result = read_field(root, keys[index], NULL, detail);
        if (result != MM_MANAGED_OK)
            return result;
        if (strcmp(column_text(root->field, 0), "text") || !field_equals(root->field, expected[index]))
            return MM_MANAGED_WRONG_PACK;
    }
    return read_field(root, "files", "array", detail);
}

static MMManagedResult read_file(const JsonObject *row, const char *const *names, MMManagedManifest *manifest,
                                 size_t index, const char **detail)
{
    OwnedFile *file = &manifest->files[index];
    size_t expected, previous;
    const char *digest;
    MMManagedResult result = read_field(row, "name", "text", detail);
    if (result != MM_MANAGED_OK)
        return result;
    for (expected = 0; expected < manifest->count && !field_equals(row->field, names[expected]); ++expected)
        ;
    result = read_field(row, "sha256", "text", detail);
    if (result != MM_MANAGED_OK)
        return result;
    digest = column_text(row->field, 1);
    if (!digest)
        return json_failure(sqlite3_db_handle(row->field));
    if (expected == manifest->count || sqlite3_column_bytes(row->field, 1) != MM_SHA256_TEXT_BYTES - 1)
        return MM_MANAGED_BAD_RECORD;
    file->name = names[expected];
    for (previous = 0; previous < index; ++previous)
        if (manifest->files[previous].name == file->name)
            return MM_MANAGED_BAD_RECORD;
    memcpy(file->digest, digest, sizeof(file->digest) - 1);
    result = read_field(row, "size", NULL, detail);
    if (result != MM_MANAGED_OK)
        return result;
    return !strcmp(column_text(row->field, 0), "integer") &&
                   mm_package_json_unsigned(mm_package_json_raw_value(row->text, sqlite3_column_int(row->field, 2)),
                                            &file->size)
               ? MM_MANAGED_OK
               : MM_MANAGED_BAD_RECORD;
}

static MMManagedResult read_files(sqlite3 *db, const char *array, int length, const char *const *names,
                                  MMManagedManifest *manifest, const char **detail)
{
    JsonObject row = {0};
    sqlite3_stmt *items = NULL, *length_query = NULL;
    size_t index;
    MMManagedResult result;
    if (!mm_package_json_prepare(db, "SELECT json_array_length(?1)", array, length, &length_query) ||
        sqlite3_step(length_query) != SQLITE_ROW)
        result = json_failure(db);
    else if ((size_t)sqlite3_column_int(length_query, 0) != manifest->count)
        result = MM_MANAGED_WRONG_PACK;
    else
        result = MM_MANAGED_OK;
    sqlite3_finalize(length_query);
    if (result != MM_MANAGED_OK)
        return result;
    if (!mm_package_json_prepare(db, "SELECT type,value FROM json_each(?1) ORDER BY key", array, length, &items) ||
        !mm_package_json_prepare_fields(db, &row.field))
        result = json_failure(db);
    for (index = 0; result == MM_MANAGED_OK && index < manifest->count; ++index)
    {
        if (sqlite3_step(items) != SQLITE_ROW || !(row.type = column_text(items, 0)))
        {
            result = json_failure(db);
            break;
        }
        row.text = column_text(items, 1);
        if (!row.text && !strcmp(row.type, "object"))
        {
            result = json_failure(db);
            break;
        }
        row.length = sqlite3_column_bytes(items, 1);
        result = read_file(&row, names, manifest, index, detail);
        /* Drop the borrowed row before stepping the array reader. */
        sqlite3_reset(row.field);
        sqlite3_clear_bindings(row.field);
    }
    sqlite3_finalize(row.field);
    sqlite3_finalize(items);
    return result;
}

MMManagedResult mm_managed_manifest_read(const char *json, size_t json_size, const char *pack, const char *const *names,
                                         size_t count, MMManagedManifest **out, const char **detail)
{
    sqlite3 *db = NULL;
    sqlite3_stmt *type_query = NULL;
    JsonObject root = {0};
    MMManagedManifest *manifest = NULL;
    MMManagedResult result;
    const char *end;
    int status, skip;
    *out = NULL;
    *detail = NULL;
    if (!json || !json_size || json_size > MM_MANAGED_MANIFEST_LIMIT)
        return MM_MANAGED_INVALID_JSON;
    /* Preserve the previous stream reader's raw NUL end-of-input behavior. */
    end = (const char *)memchr(json, 0, json_size);
    if (end)
        json_size = (size_t)(end - json);
    status = mm_package_json_open(json, (int)json_size, NULL, &db);
    if (status != SQLITE_OK)
        return status == SQLITE_NOMEM ? MM_MANAGED_MEMORY : MM_MANAGED_INVALID_JSON;
    skip = mm_package_json_skip_bom(json, (int)json_size);
    root.text = json + skip;
    root.length = (int)json_size - skip;
    if (!mm_package_json_prepare(db, "SELECT json_type(?1)", root.text, root.length, &type_query) ||
        sqlite3_step(type_query) != SQLITE_ROW || !(root.type = column_text(type_query, 0)) ||
        !mm_package_json_prepare_fields(db, &root.field))
    {
        result = json_failure(db);
        goto done;
    }
    result = read_header(&root, pack, detail);
    if (result != MM_MANAGED_OK)
        goto done;
    manifest = (MMManagedManifest *)calloc(1, sizeof(*manifest));
    if (!manifest || (count && !(manifest->files = (OwnedFile *)calloc(count, sizeof(*manifest->files)))))
    {
        result = MM_MANAGED_MEMORY;
        goto done;
    }
    manifest->count = count;
    {
        const char *array = column_text(root.field, 1);
        result = array ? read_files(db, array, sqlite3_column_bytes(root.field, 1), names, manifest, detail)
                       : json_failure(db);
    }
done:
    sqlite3_finalize(root.field);
    sqlite3_finalize(type_query);
    sqlite3_close(db);
    if (result == MM_MANAGED_OK)
        *out = manifest;
    else
        mm_managed_manifest_destroy(manifest);
    return result;
}

void mm_managed_manifest_destroy(MMManagedManifest *manifest)
{
    if (manifest)
    {
        free(manifest->files);
        free(manifest);
    }
}

typedef struct ManagedDirectory
{
    const char *path;
    MMManagedDirectoryError report;
    void *context;
} ManagedDirectory;

typedef enum ManagedCheck
{
    CHECK_SIZE, CHECK_CONTENT, CHECK_PENDING
} ManagedCheck;

static MMManagedResult file_error(const ManagedDirectory *directory, MMManagedDirectoryOperation operation,
                                  const char *path, int code)
{
    directory->report(directory->context, operation, path, NULL, code);
    return MM_MANAGED_HOST_ERROR;
}

MMManagedResult mm_managed_file_type(const char *path, MMManagedFileType *type, MMManagedDirectoryError report,
                                     void *context)
{
    int error, status = mm_native_path_symlink_status_utf8(path, &error);
    if (status > 0)
        *type = MM_MANAGED_OTHER;
    else if (!status)
    {
        status = mm_native_path_is_regular_utf8(path, &error);
        if (status > 0)
            *type = MM_MANAGED_REGULAR;
        else if (!status)
        {
            status = mm_native_path_exists_utf8(path, &error);
            *type = status ? MM_MANAGED_OTHER : MM_MANAGED_MISSING;
        }
    }
    if (status < 0)
    {
        report(context, MM_MANAGED_DIRECTORY_PATH_STATUS, path, NULL, error);
        return MM_MANAGED_HOST_ERROR;
    }
    return MM_MANAGED_OK;
}

static MMManagedResult load_manifest(const ManagedDirectory *directory, const char *path,
                                     const MMStockExpansionDefinition *definition, MMManagedManifest **manifest,
                                     const char **detail)
{
    FILE *file;
    char *text;
    MMWide size;
    size_t bytes;
    int error;
    MMManagedFileType type;
    MMManagedResult result = mm_managed_file_type(path, &type, directory->report, directory->context);
    if (result != MM_MANAGED_OK)
        return result;
    if (type != MM_MANAGED_REGULAR)
        return MM_MANAGED_INVALID_JSON;
    error = mm_native_path_file_size_utf8(path, &size);
    if (error)
        return file_error(directory, MM_MANAGED_FILE_SIZE, path, error);
    if (size.high || size.low > MM_MANAGED_MANIFEST_LIMIT)
        return MM_MANAGED_INVALID_JSON;
    text = malloc((size_t)size.low + 1);
    if (!text)
        return MM_MANAGED_MEMORY;
    result = MM_MANAGED_INVALID_JSON;
    file = mm_native_stdio_open_text_utf8(path);
    if (file)
    {
        /* A text-mode read can consume fewer bytes than the on-disk size. */
        bytes = fread(text, 1, (size_t)size.low + 1, file);
        if (!ferror(file) && feof(file))
            result = mm_managed_manifest_read(text, bytes, definition->key, definition->archives,
                                              definition->archive_count, manifest, detail);
        fclose(file);
    }
    free(text);
    return result;
}

MMManagedResult mm_managed_hash_file(const char *path, char digest[MM_SHA256_TEXT_BYTES],
                                     MMManagedDirectoryError report, void *context)
{
    MMSha256 hash;
    char buffer[65536];
    size_t count;
    int complete;
    FILE *file = mm_native_stdio_open_input_utf8(path);
    if (!file)
    {
        report(context, MM_MANAGED_FILE_HASH_OPEN, path, NULL, 0);
        return MM_MANAGED_HOST_ERROR;
    }
    mm_sha256_init(&hash);
    while ((count = fread(buffer, 1, sizeof(buffer), file)) != 0)
        mm_sha256_update(&hash, buffer, count);
    complete = feof(file) && !ferror(file);
    fclose(file);
    if (!complete)
    {
        report(context, MM_MANAGED_FILE_HASH_READ, path, NULL, 0);
        return MM_MANAGED_HOST_ERROR;
    }
    mm_sha256_digest(&hash, digest);
    return MM_MANAGED_OK;
}

static MMManagedResult check_digest(const ManagedDirectory *directory, const char *path, const OwnedFile *owned)
{
    char digest[MM_SHA256_TEXT_BYTES];
    const MMManagedResult result = mm_managed_hash_file(path, digest, directory->report, directory->context);
    if (result != MM_MANAGED_OK)
        return result;
    return memcmp(digest, owned->digest, sizeof(digest) - 1) ? MM_MANAGED_FILE_CHANGED : MM_MANAGED_OK;
}

static MMManagedResult verify_file(const ManagedDirectory *directory, const char *path, const OwnedFile *file,
                                   ManagedCheck check)
{
    if (check != CHECK_PENDING)
    {
        MMManagedFileType type;
        MMWide size;
        int error;
        const MMManagedResult result = mm_managed_file_type(path, &type, directory->report, directory->context);
        if (result != MM_MANAGED_OK)
            return result;
        if (type != MM_MANAGED_REGULAR)
            return MM_MANAGED_FILE_CHANGED;
        error = mm_native_path_file_size_utf8(path, &size);
        if (error)
            return file_error(directory, MM_MANAGED_FILE_SIZE, path, error);
        if (mm_wide_compare(size, file->size))
            return MM_MANAGED_FILE_CHANGED;
    }
    return check == CHECK_SIZE ? MM_MANAGED_OK : check_digest(directory, path, file);
}

static MMManagedResult verify_directory(const ManagedDirectory *directory, const MMStockExpansionDefinition *definition,
                                        ManagedCheck check, const char **detail)
{
    MMManagedManifest *manifest = NULL;
    char *path = mm_stock_path_utf8(directory->path, "pack.json");
    MMManagedResult result;
    size_t index;
    if (!path)
        return MM_MANAGED_MEMORY;
    result = load_manifest(directory, path, definition, &manifest, detail);
    free(path);
    if (result != MM_MANAGED_OK)
        return result;
    for (index = 0; index < manifest->count && result == MM_MANAGED_OK; ++index)
    {
        const OwnedFile *file = &manifest->files[index];
        path = mm_stock_path_utf8(directory->path, file->name);
        result = path ? verify_file(directory, path, file, check) : MM_MANAGED_MEMORY;
        free(path);
    }
    mm_managed_manifest_destroy(manifest);
    return result;
}

MMManagedResult mm_managed_inspect(const char *root, const MMStockExpansionDefinition *definition,
                                   const char *generation, size_t length, int hashes, char **path, const char **detail,
                                   MMManagedDirectoryError report, void *context)
{
    char *checked;
    ManagedDirectory directory;
    const MMManagedResult result = mm_managed_check_path(root, definition->key, generation, length, &checked,
                                                       context, report);
    *detail = NULL;
    *path = NULL;
    if (result != MM_MANAGED_OK)
    {
        free(checked);
        return result;
    }
    directory.path = *path = checked;
    directory.report = report;
    directory.context = context;
    return verify_directory(&directory, definition, hashes ? CHECK_CONTENT : CHECK_SIZE, detail);
}

static MMManagedResult remove_entry(const ManagedDirectory *directory, const char *path, int required)
{
    int error;
    const int removed = mm_native_remove_entry_utf8(path, &error);
    if (removed < 0)
        return file_error(directory, MM_MANAGED_DIRECTORY_REMOVE, path, error);
    return !removed && required ? MM_MANAGED_REMOVE_FAILED : MM_MANAGED_OK;
}

static MMManagedResult retire_file(const ManagedDirectory *directory, const OwnedFile *file, size_t *retained)
{
    MMManagedFileType type;
    MMManagedResult result;
    char *path = mm_stock_path_utf8(directory->path, file->name);
    if (!path)
        return MM_MANAGED_MEMORY;
    result = mm_managed_file_type(path, &type, directory->report, directory->context);
    if (result == MM_MANAGED_OK && type != MM_MANAGED_MISSING)
    {
        result = type == MM_MANAGED_REGULAR ? check_digest(directory, path, file) : MM_MANAGED_FILE_CHANGED;
        if (result == MM_MANAGED_OK)
            result = remove_entry(directory, path, 1);
        else if (result == MM_MANAGED_FILE_CHANGED)
        {
            ++*retained;
            result = MM_MANAGED_OK;
        }
    }
    free(path);
    return result;
}

static MMManagedResult retire_empty(const ManagedDirectory *directory, int *occupied)
{
    int error, scanning;
    int empty = mm_native_directory_is_empty_utf8(directory->path, &error, &scanning);
    if (empty < 0)
        return file_error(directory, MM_MANAGED_DIRECTORY_IS_EMPTY, directory->path, error);
    if (!scanning)
    {
        /* The previous store also treated a zero-byte regular leaf as empty. */
        const int regular = mm_native_path_is_regular_utf8(directory->path, &error);
        if (regular < 0)
            return file_error(directory, MM_MANAGED_DIRECTORY_IS_EMPTY, directory->path, error);
        if (regular)
        {
            MMWide size;
            error = mm_native_path_file_size_utf8(directory->path, &size);
            if (error)
                return file_error(directory, MM_MANAGED_DIRECTORY_IS_EMPTY, directory->path, error);
            empty = !size.low && !size.high;
        }
    }
    *occupied = !empty;
    return empty ? remove_entry(directory, directory->path, 0) : MM_MANAGED_OK;
}

static MMManagedResult retire_directory(const ManagedDirectory *directory, const MMStockExpansionDefinition *definition,
                                        int allow_retired, size_t *kept, const char **detail)
{
    MMManagedManifest *manifest = NULL;
    char *path;
    MMManagedResult result;
    size_t index, retained = 0;
    int error, occupied, exists = mm_native_path_exists_utf8(directory->path, &error);
    if (exists < 0)
        return file_error(directory, MM_MANAGED_DIRECTORY_EXISTS, directory->path, error);
    if (!exists)
        return MM_MANAGED_OK;
    path = mm_stock_path_utf8(directory->path, "pack.json");
    if (!path)
        return MM_MANAGED_MEMORY;
    if (allow_retired)
    {
        exists = mm_native_path_exists_utf8(path, &error);
        if (exists <= 0)
        {
            result = exists ? file_error(directory, MM_MANAGED_DIRECTORY_EXISTS, path, error)
                            : retire_empty(directory, &occupied);
            if (result == MM_MANAGED_OK)
                *kept = (size_t)occupied;
            free(path);
            return result;
        }
    }
    result = load_manifest(directory, path, definition, &manifest, detail);
    if (result == MM_MANAGED_OK)
    {
        for (index = 0; index < manifest->count && result == MM_MANAGED_OK; ++index)
            result = retire_file(directory, &manifest->files[index], &retained);
        if (result == MM_MANAGED_OK)
            result = remove_entry(directory, path, 0);
        if (result == MM_MANAGED_OK)
            result = retire_empty(directory, &occupied);
        if (result == MM_MANAGED_OK)
            *kept = retained;
    }
    mm_managed_manifest_destroy(manifest);
    free(path);
    return result;
}

static MMManagedResult retire_generation(const char *root, const char *folder,
                                         const MMStockExpansionDefinition *definition, const char *generation,
                                         size_t length, int allow_retired, size_t *kept, const char **detail,
                                         MMManagedDirectoryError report, void *context)
{
    char *checked;
    ManagedDirectory directory;
    MMManagedResult result = mm_managed_check_path(root, folder, generation, length, &checked, context, report);
    *kept = 0;
    *detail = NULL;
    if (result == MM_MANAGED_OK)
    {
        directory.path = checked;
        directory.report = report;
        directory.context = context;
        result = retire_directory(&directory, definition, allow_retired, kept, detail);
    }
    free(checked);
    return result;
}

MMManagedResult mm_managed_remove(const char *root, const MMStockExpansionDefinition *definition,
                                  const char *generation, size_t length, size_t *kept, const char **detail,
                                  MMManagedDirectoryError report, void *context)
{
    return retire_generation(root, definition->key, definition, generation, length, 1, kept, detail, report, context);
}

static int same_store(const char *first, const char *second)
{
    while (*first && *second && (*first == *second || (mm_native_is_separator(*first) && mm_native_is_separator(*second))))
    {
        ++first;
        ++second;
    }
    while (mm_native_is_separator(*first))
        ++first;
    while (mm_native_is_separator(*second))
        ++second;
    return !*first && !*second;
}

MMManagedResult mm_managed_discard(const char *root, MMManagedStage *stage, const char **detail,
                                   MMManagedDirectoryError report, void *context)
{
    const char *folder;
    size_t kept;
    MMManagedResult result;
    *detail = NULL;
    if (!stage || !*stage->generation)
        return MM_MANAGED_OK;
    if (!same_store(root, stage->root))
        return MM_MANAGED_WRONG_STORE;
    folder = stage->pending ? ".pending" : stage->definition->key;
    result = retire_generation(stage->root, folder, stage->definition, stage->generation, strlen(stage->generation),
                               0, &kept, detail, report, context);
    if (result == MM_MANAGED_OK)
    {
        free(stage->pending);
        stage->pending = NULL;
        stage->generation[0] = 0;
    }
    return result;
}

static MMManagedResult publish_directory(const char *parent, const char *pending, const char *destination,
                                          MMManagedDirectoryError report, void *context)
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
    report(context, operation, path, other, error);
    return MM_MANAGED_HOST_ERROR;
}

MMManagedResult mm_managed_publish(const char *root, MMManagedStage *stage, const char **detail,
                                   MMManagedDirectoryError report, void *context)
{
    char *pending, *destination = NULL, *parent = NULL;
    const char *pack, *generation;
    size_t length;
    ManagedDirectory directory;
    MMManagedResult result;
    *detail = NULL;
    if (!stage || !stage->pending)
        return MM_MANAGED_OK;
    if (!same_store(root, stage->root))
        return MM_MANAGED_WRONG_STORE;
    generation = stage->generation;
    length = strlen(generation);
    pack = stage->definition->key;
    result = mm_managed_check_path(stage->root, ".pending", generation, length, &pending, context, report);
    if (result != MM_MANAGED_OK)
        goto done;
    directory.path = pending;
    directory.report = report;
    directory.context = context;
    result = verify_directory(&directory, stage->definition, CHECK_PENDING, detail);
    if (result != MM_MANAGED_OK)
        goto done;
    result = mm_managed_check_path(stage->root, pack, generation, length, &destination, context, report);
    if (result == MM_MANAGED_OK)
    {
        parent = mm_stock_path_utf8(stage->root, pack);
        result = parent ? publish_directory(parent, pending, destination, report, context) : MM_MANAGED_MEMORY;
    }
    if (result == MM_MANAGED_OK)
    {
        free(stage->pending);
        stage->pending = NULL;
    }
done:
    free(pending);
    free(destination);
    free(parent);
    return result;
}
