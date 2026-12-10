/* Licensed under the MIT License. */
#include "mm/managed_pack.h"
#include "package_json.h"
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

static const char *display_type(const char *type)
{
    if (!strcmp(type, "text"))
        return "string";
    if (!strcmp(type, "integer") || !strcmp(type, "real"))
        return "number";
    if (!strcmp(type, "true") || !strcmp(type, "false"))
        return "boolean";
    if (!strcmp(type, "object"))
        return "object";
    if (!strcmp(type, "array"))
        return "array";
    return "null";
}

static const char *column_text(sqlite3_stmt *row, int index)
{
    return (const char *)sqlite3_column_text(row, index);
}

static MMManagedResult json_failure(sqlite3 *db)
{
    return sqlite3_errcode(db) == SQLITE_NOMEM ? MM_MANAGED_MEMORY : MM_MANAGED_INVALID_JSON;
}

static int prepare_field_reader(sqlite3 *db, sqlite3_stmt **stmt)
{
    /* Preserve input order for the exact numeric token and last-key precedence. */
    return sqlite3_prepare_v2(db,
                              "SELECT type,value,ordinal FROM (SELECT key,type,value,"
                              "row_number() OVER (ORDER BY id) AS ordinal FROM json_each(?1)) "
                              "WHERE key=?2 COLLATE BINARY ORDER BY ordinal DESC LIMIT 1",
                              -1, stmt, NULL) == SQLITE_OK;
}

static MMManagedResult read_field(const JsonObject *object, const char *key, const char *required_type,
                                  const char **detail)
{
    sqlite3_stmt *field = object->field;
    const char *type;
    int status;
    if (strcmp(object->type, "object"))
    {
        *detail = display_type(object->type);
        return MM_MANAGED_EXPECTED_OBJECT;
    }
    sqlite3_reset(field);
    sqlite3_clear_bindings(field);
    if (sqlite3_bind_text(field, 1, object->text, object->length, SQLITE_STATIC) != SQLITE_OK ||
        sqlite3_bind_text(field, 2, key, -1, SQLITE_STATIC) != SQLITE_OK)
        return json_failure(sqlite3_db_handle(field));
    status = sqlite3_step(field);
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
        *detail = display_type(type);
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

/* Find a value by its one-based ordinal in an already validated object.
 * SQLite exposes large JSON integers as doubles, so read the original digits. */
static const char *raw_value(const char *text, int ordinal)
{
    size_t depth = 0;
    while (*text)
    {
        const char token = *text++;
        if (token == '"')
        {
            while (*text != '"')
            {
                if (*text == '\\')
                    ++text;
                ++text;
            }
            ++text;
        }
        else if (token == '{' || token == '[')
            ++depth;
        else if (token == '}' || token == ']')
            --depth;
        else if (token == ':' && depth == 1 && --ordinal == 0)
            return text + strspn(text, " \t\n\r");
    }
    return "";
}

static int read_size(const char *text, int ordinal, MMWide *size)
{
    const char *number = raw_value(text, ordinal);
    MMWide value = {0, 0};
    if (*number < '0' || *number > '9')
        return 0;
    do
    {
        const MMI32 digit = (MMI32)(*number++ - '0');
        const MMU32 high = (MMU32)value.high;
        MMWide twice, four_times;
        /* UINT64_MAX / 10 is 0x1999999999999999 with remainder 5. */
        if (high > 0x19999999UL ||
            (high == 0x19999999UL && (value.low > 0x99999999UL || (value.low == 0x99999999UL && digit > 5))))
            return 0;
        twice = mm_wide_add(value, value);
        four_times = mm_wide_add(twice, twice);
        value = mm_wide_add(mm_wide_add(mm_wide_add(four_times, four_times), twice), mm_wide_i32(digit));
    } while (*number >= '0' && *number <= '9');
    *size = value;
    return 1;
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
                   read_size(row->text, sqlite3_column_int(row->field, 2), &file->size)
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
        !prepare_field_reader(db, &row.field))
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
        !prepare_field_reader(db, &root.field))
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

static MMManagedResult check_digest(const MMManagedServices *services, const OwnedFile *file)
{
    char digest[MM_SHA256_TEXT_BYTES];
    if (!services->hash_file(services->context, file->name, digest))
        return MM_MANAGED_HOST_ERROR;
    return memcmp(digest, file->digest, sizeof(digest) - 1) ? MM_MANAGED_FILE_CHANGED : MM_MANAGED_OK;
}

MMManagedResult mm_managed_verify(const MMManagedManifest *manifest, const MMManagedServices *services,
                                  MMManagedCheck check)
{
    size_t index;
    for (index = 0; index < manifest->count; ++index)
    {
        const OwnedFile *file = &manifest->files[index];
        if (check != MM_MANAGED_PUBLISH)
        {
            MMManagedFileInfo info;
            if (!services->stat_file(services->context, file->name, 1, &info))
                return MM_MANAGED_HOST_ERROR;
            if (info.type != MM_MANAGED_REGULAR || mm_wide_compare(info.size, file->size))
                return MM_MANAGED_FILE_CHANGED;
        }
        if (check != MM_MANAGED_INSPECT_SIZE)
        {
            const MMManagedResult result = check_digest(services, file);
            if (result != MM_MANAGED_OK)
                return result;
        }
    }
    return MM_MANAGED_OK;
}

MMManagedResult mm_managed_cleanup(const MMManagedManifest *manifest, const MMManagedServices *services, size_t *kept)
{
    size_t index, retained = 0;
    for (index = 0; index < manifest->count; ++index)
    {
        const OwnedFile *file = &manifest->files[index];
        MMManagedFileInfo info;
        MMManagedResult result;
        int removed;
        if (!services->stat_file(services->context, file->name, 0, &info))
            return MM_MANAGED_HOST_ERROR;
        if (info.type == MM_MANAGED_MISSING)
            continue;
        result = info.type == MM_MANAGED_REGULAR ? check_digest(services, file) : MM_MANAGED_FILE_CHANGED;
        if (result == MM_MANAGED_FILE_CHANGED)
        {
            ++retained;
            continue;
        }
        if (result != MM_MANAGED_OK)
            return result;
        removed = services->remove_file(services->context, file->name);
        if (removed <= 0)
            return removed < 0 ? MM_MANAGED_HOST_ERROR : MM_MANAGED_REMOVE_FAILED;
    }
    if (!services->finish_removal(services->context))
        return MM_MANAGED_HOST_ERROR;
    *kept = retained;
    return MM_MANAGED_OK;
}
