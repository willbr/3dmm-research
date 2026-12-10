/* Licensed under the MIT License. */
#include "nick_fixup_fields.h"
#include "package_json.h"
#include <stdlib.h>
#include <string.h>

typedef enum JsonType
{
    JSON_MISSING,
    JSON_NULL,
    JSON_OBJECT,
    JSON_ARRAY,
    JSON_TEXT,
    JSON_INTEGER,
    JSON_REAL,
    JSON_TRUE,
    JSON_FALSE
} JsonType;

typedef struct JsonValue
{
    JsonType type;
    char *text;
    int length;
    double number;
} JsonValue;

enum
{
    ROOT_IMAGES = MM_NICK_FIXUP_STATE_DIGEST + 1,
    ROOT_INPUTS,
    ROOT_COUNT,
    IMAGE_SIZE = MM_NICK_FIXUP_DELTA_DIGEST - MM_NICK_FIXUP_NAME + 1,
    IMAGE_COUNT
};

static const char *const root_keys[ROOT_COUNT] = {"schema", "rules", "non_image_state_sha256", "images", "inputs"};
static const char *const image_keys[IMAGE_COUNT] = {"name", "sha256", "mode", "source_sha256", "delta_sha256", "size"};

typedef struct ManifestReader
{
    sqlite3 *db;
    sqlite3_stmt *object_fields, *images;
    JsonValue root[ROOT_COUNT], image[IMAGE_COUNT];
    JsonType root_type, image_type;
    size_t image_index;
    MMNickFixupFieldError *error;
    int out_of_memory;
} ManifestReader;

static JsonType read_type(sqlite3_stmt *row, int column)
{
    static const char *const names[] = {"", "null", "object", "array", "text", "integer", "real", "true", "false"};
    const char *name = (const char *)sqlite3_column_text(row, column);
    size_t index;
    for (index = JSON_NULL; name && index < sizeof(names) / sizeof(*names); ++index)
        if (!strcmp(names[index], name))
            return (JsonType)index;
    return JSON_MISSING;
}

static const char *type_name(JsonType type)
{
    static const char *const names[] = {"null",   "null",   "object",  "array",  "string",
                                        "number", "number", "boolean", "boolean"};
    return names[type];
}

static void clear_values(JsonValue *values, size_t count)
{
    size_t index;
    for (index = 0; index < count; ++index)
        free(values[index].text);
    memset(values, 0, count * sizeof(*values));
}

static int read_value(ManifestReader *reader, sqlite3_stmt *row, JsonType type, int column, JsonValue *value)
{
    value->type = type;
    if (type == JSON_TEXT || type == JSON_OBJECT || type == JSON_ARRAY)
    {
        const char *data = (const char *)sqlite3_column_text(row, column);
        if (!data)
            return 0;
        value->length = sqlite3_column_bytes(row, column);
        value->text = (char *)malloc((size_t)value->length + 1);
        if (!value->text)
        {
            reader->out_of_memory = 1;
            return 0;
        }
        memcpy(value->text, data, (size_t)value->length + 1);
    }
    else if (type == JSON_INTEGER)
        value->number = sqlite3_column_double(row, column);
    return type != JSON_MISSING;
}

static int read_fields(ManifestReader *reader, const char *text, int length, const char *const *keys, JsonValue *values,
                       size_t count, int exact)
{
    sqlite3_stmt *row = reader->object_fields;
    int status = sqlite3_bind_text(row, 1, text, length, SQLITE_STATIC);
    int result = -1;
    if (status != SQLITE_OK)
        goto done;
    while ((status = sqlite3_step(row)) == SQLITE_ROW)
    {
        const char *key = (const char *)sqlite3_column_text(row, 0);
        const size_t length_key = (size_t)sqlite3_column_bytes(row, 0);
        size_t index;
        if (!key)
            goto done;
        for (index = 0; index < count; ++index)
            if (strlen(keys[index]) == length_key && !memcmp(keys[index], key, length_key))
                break;
        if (index == count)
        {
            if (exact)
            {
                result = 0;
                goto done;
            }
            continue;
        }
        /* In input order, a repeated key replaces its previous value. */
        clear_values(values + index, 1);
        if (!read_value(reader, row, read_type(row, 1), 2, values + index))
            goto done;
    }
    result = status == SQLITE_DONE ? 1 : -1;
done:
    sqlite3_reset(row);
    sqlite3_clear_bindings(row);
    return result;
}

static int required_field(ManifestReader *reader, JsonType parent, JsonType value, const char *key)
{
    if (parent != JSON_OBJECT)
        reader->error->object_type = type_name(parent);
    else if (value == JSON_MISSING)
        reader->error->missing_key = key;
    else
        return 1;
    return 0;
}

static int read_image(ManifestReader *reader, size_t index)
{
    const char *row;
    if (reader->image_index == index)
        return 1;
    clear_values(reader->image, IMAGE_COUNT);
    if (sqlite3_step(reader->images) != SQLITE_ROW)
        return 0;
    reader->image_type = read_type(reader->images, 0);
    if (reader->image_type == JSON_MISSING)
        return 0;
    if (reader->image_type == JSON_OBJECT)
    {
        row = (const char *)sqlite3_column_text(reader->images, 1);
        if (!row || read_fields(reader, row, sqlite3_column_bytes(reader->images, 1), image_keys, reader->image,
                                IMAGE_COUNT, 0) != 1)
            return 0;
    }
    reader->image_index = index;
    return 1;
}

static int read_text(void *context, size_t index, MMNickFixupField field, MMNickFixupText *out)
{
    ManifestReader *reader = (ManifestReader *)context;
    const JsonValue *value;
    if (field < MM_NICK_FIXUP_NAME)
    {
        value = &reader->root[field];
        if (!required_field(reader, reader->root_type, value->type, root_keys[field]))
            return -1;
    }
    else
    {
        const size_t image_field = (size_t)(field - MM_NICK_FIXUP_NAME);
        if (!read_image(reader, index))
            return -1;
        value = &reader->image[image_field];
        if (field == MM_NICK_FIXUP_MODE && value->type == JSON_MISSING)
            return 0;
        if (!required_field(reader, reader->image_type, value->type, image_keys[image_field]))
            return -1;
    }
    out->text = NULL;
    out->length = 0;
    if (value->type == JSON_TEXT)
    {
        out->text = value->text;
        out->length = (size_t)value->length;
        return 1;
    }
    if (field == MM_NICK_FIXUP_NAME)
    {
        reader->error->name_type = type_name(value->type);
        return -1;
    }
    return field == MM_NICK_FIXUP_MODE;
}

static int read_image_count(void *context, size_t *count)
{
    ManifestReader *reader = (ManifestReader *)context;
    const JsonValue *images = &reader->root[ROOT_IMAGES];
    sqlite3_stmt *length = NULL;
    int status;
    if (!required_field(reader, reader->root_type, images->type, root_keys[ROOT_IMAGES]))
        return -1;
    if (images->type != JSON_ARRAY)
        return 0;
    status =
        mm_package_json_prepare(reader->db, "SELECT json_array_length(?1)", images->text, images->length, &length) &&
        sqlite3_step(length) == SQLITE_ROW;
    if (status)
        *count = (size_t)sqlite3_column_int(length, 0);
    sqlite3_finalize(length);
    return status ? 1 : -1;
}

static int read_image_size(void *context, size_t index, MMU32 *size)
{
    ManifestReader *reader = (ManifestReader *)context;
    const JsonValue *value = &reader->image[IMAGE_SIZE];
    const MMU32 maximum = (MMU32) ~(MMU32)0;
    if (!read_image(reader, index) || !required_field(reader, reader->image_type, value->type, image_keys[IMAGE_SIZE]))
        return -1;
    if (value->type != JSON_INTEGER || value->number <= 0)
        return 0;
    /* Double preserves every integer through the 32-bit limit. Larger integers
     * fail the image budget check without narrowing or wrapping. */
    *size = value->number > maximum ? maximum : (MMU32)value->number;
    return 1;
}

static int verify_sources(ManifestReader *reader, const MMNickSourceBytes *sources)
{
    const JsonValue *input = &reader->root[ROOT_INPUTS];
    const char *keys[MM_NICK_INPUT_COUNT];
    JsonValue values[MM_NICK_INPUT_COUNT] = {{0}};
    MMNickSourceDigest digests[MM_NICK_INPUT_COUNT];
    int status;
    size_t index;
    if (!required_field(reader, reader->root_type, input->type, root_keys[ROOT_INPUTS]))
        return -1;
    if (input->type != JSON_OBJECT)
        return 0;
    for (index = 0; index < MM_NICK_INPUT_COUNT; ++index)
        keys[index] = mm_nick_input(index).key;
    status = read_fields(reader, input->text, input->length, keys, values, MM_NICK_INPUT_COUNT, 1);
    if (status == 1)
    {
        for (index = 0; index < MM_NICK_INPUT_COUNT && values[index].type == JSON_TEXT; ++index)
        {
            digests[index].key = keys[index];
            digests[index].key_length = strlen(keys[index]);
            digests[index].digest = values[index].text;
            digests[index].digest_length = (size_t)values[index].length;
        }
        status = mm_nick_verify_sources(sources, digests, index);
    }
    clear_values(values, MM_NICK_INPUT_COUNT);
    return status;
}

static int prepare_reader(ManifestReader *reader, const char *text, int length)
{
    sqlite3_stmt *type = NULL;
    const int skip = mm_package_json_skip_bom(text, length);
    int status = mm_package_json_prepare(reader->db, "SELECT json_type(?1)", text + skip, length - skip, &type);
    if (status && sqlite3_step(type) == SQLITE_ROW)
        reader->root_type = read_type(type, 0);
    sqlite3_finalize(type);
    if (reader->root_type == JSON_MISSING)
        return 0;
    if (reader->root_type != JSON_OBJECT)
        return 1;
    status = sqlite3_prepare_v2(reader->db, "SELECT key,type,value FROM json_each(?1) ORDER BY id", -1,
                                &reader->object_fields, NULL);
    return status == SQLITE_OK &&
           read_fields(reader, text + skip, length - skip, root_keys, reader->root, ROOT_COUNT, 0) == 1;
}

MMNickFixupResult mm_nick_fixup_read_json(const void *bytes, size_t length, const MMNickSourceBytes *sources,
                                          MMNickFixupZip *zip, MMNickFixupPlan **out, MMNickFixupFieldError *error)
{
    ManifestReader reader = {0};
    MMNickFixupFields fields = {NULL, read_text, read_image_count, read_image_size};
    MMNickFixupPlan *plan = NULL;
    const JsonValue *images = &reader.root[ROOT_IMAGES];
    const char *text = (const char *)bytes, *terminator;
    MMNickFixupResult result = MM_NICK_FIXUP_JSON_ERROR;
    int status;
    *out = NULL;
    memset(error, 0, sizeof(*error));
    fields.context = &reader;
    reader.error = error;
    reader.image_index = (size_t)-1;
    if (!text || !length || length > MM_NICK_FIXUP_MAX_MANIFEST_BYTES)
        return result;
    /* The original importer treated a raw NUL after a JSON value as EOF.
     * Escaped NULs remain part of their decoded strings. */
    terminator = (const char *)memchr(text, 0, length);
    if (terminator)
        length = (size_t)(terminator - text);
    status = mm_package_json_open(text, (int)length, NULL, &reader.db);
    if (status != SQLITE_OK)
        return status == SQLITE_NOMEM ? MM_NICK_FIXUP_MEMORY : result;
    if (!prepare_reader(&reader, text, (int)length))
        goto done;
    result = mm_nick_fixup_plan_open(&fields, &plan);
    if (result != MM_NICK_FIXUP_OK)
        goto done;
    status = verify_sources(&reader, sources);
    if (status <= 0)
    {
        result = status ? MM_NICK_FIXUP_FIELD_ERROR : MM_NICK_FIXUP_SOURCES_ERROR;
        goto done;
    }
    if (!mm_package_json_prepare(reader.db, "SELECT type,value FROM json_each(?1) ORDER BY key", images->text,
                                 images->length, &reader.images))
        result = MM_NICK_FIXUP_JSON_ERROR;
    else
        result = mm_nick_fixup_plan_read(plan, &fields, zip);
done:
    if (result == MM_NICK_FIXUP_FIELD_ERROR && !error->missing_key && !error->object_type && !error->name_type)
        result = MM_NICK_FIXUP_JSON_ERROR;
    if (reader.out_of_memory || (result == MM_NICK_FIXUP_JSON_ERROR && sqlite3_errcode(reader.db) == SQLITE_NOMEM))
        result = MM_NICK_FIXUP_MEMORY;
    sqlite3_finalize(reader.images);
    sqlite3_finalize(reader.object_fields);
    sqlite3_close(reader.db);
    clear_values(reader.image, IMAGE_COUNT);
    clear_values(reader.root, ROOT_COUNT);
    if (result == MM_NICK_FIXUP_OK)
        *out = plan;
    else
        mm_nick_fixup_plan_destroy(plan);
    return result;
}
