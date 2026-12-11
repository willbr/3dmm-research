/* Licensed under the MIT License. */
#include "mm/managed_preferences.h"
#include "mm/file_diagnostics.h"
#include "package_json.h"
#include <string.h>

char *mm_managed_preference_error(MMManagedPreferenceResult result, const char *detail)
{
    const char *message = "Invalid expansion settings";
    const char *parts[4];
    if (!detail)
        detail = "";
    switch (result)
    {
    case MM_MANAGED_PREF_OK:
    case MM_MANAGED_PREF_MEMORY:
        return NULL;
    case MM_MANAGED_PREF_LIMIT:
        message = "Expansion settings are too large";
        break;
    case MM_MANAGED_PREF_INVALID:
        break;
    case MM_MANAGED_PREF_ROW:
        message = "Invalid managed pack settings";
        break;
    case MM_MANAGED_PREF_MISSING_KEY:
        parts[0] = "[json.exception.out_of_range.403] key '";
        parts[1] = detail;
        parts[2] = "' not found";
        return mm_diagnostic_join(parts, 3);
    case MM_MANAGED_PREF_EXPECTED_OBJECT:
        parts[0] = "[json.exception.type_error.304] cannot use at() with ";
        parts[1] = detail;
        return mm_diagnostic_join(parts, 2);
    case MM_MANAGED_PREF_EXPECTED_STRING:
    case MM_MANAGED_PREF_EXPECTED_BOOLEAN:
    case MM_MANAGED_PREF_EXPECTED_NUMBER:
        parts[0] = "[json.exception.type_error.302] type must be ";
        parts[1] = result == MM_MANAGED_PREF_EXPECTED_STRING ? "string" :
                   result == MM_MANAGED_PREF_EXPECTED_BOOLEAN ? "boolean" : "number";
        parts[2] = ", but is ";
        parts[3] = detail;
        return mm_diagnostic_join(parts, 4);
    case MM_MANAGED_PREF_INVALID_TEXT:
        message = "Invalid UTF-8 in expansion generation";
        break;
    case MM_MANAGED_PREF_WRITE_FAILED:
        message = "Cannot write expansion settings";
        break;
    }
    return mm_diagnostic_join(&message, 1);
}

const char *mm_managed_pack_key(MMStockExpansion pack)
{
    return mm_stock_expansion_definition(pack)->key;
}

MMI32 mm_managed_pack_default_source(MMStockExpansion pack)
{
    return mm_stock_expansion_definition(pack)->default_source_id;
}

int mm_managed_generation_valid(const char *text, size_t size)
{
    size_t index;
    if (!text || size != MM_MANAGED_GENERATION_BYTES - 1 || text[0] != 'g' || text[1] != '-')
        return 0;
    for (index = 2; index < size; ++index)
        if (!((text[index] >= '0' && text[index] <= '9') || (text[index] >= 'a' && text[index] <= 'f')))
            return 0;
    return 1;
}

void mm_managed_generation_format(const MMU32 entropy[4], char out[MM_MANAGED_GENERATION_BYTES])
{
    static const char digits[] = "0123456789abcdef";
    unsigned word, offset;
    *out++ = 'g';
    *out++ = '-';
    for (word = 0; word < 4; ++word)
        for (offset = 0; offset < 8; ++offset)
            *out++ = digits[(entropy[word] >> (28 - offset * 4)) & 15];
    *out = '\0';
}

static const char *column_text(sqlite3_stmt *field, int column)
{
    return (const char *)sqlite3_column_text(field, column);
}

static MMManagedPreferenceResult json_error(sqlite3 *db)
{
    return sqlite3_errcode(db) == SQLITE_NOMEM ? MM_MANAGED_PREF_MEMORY : MM_MANAGED_PREF_INVALID;
}

static MMI32 source_number(sqlite3_stmt *field, const char *type, const char *object)
{
    if (!strcmp(type, "true"))
        return 1;
    if (!strcmp(type, "false"))
        return 0;
    if (!strcmp(type, "integer"))
    {
        const char *number = mm_package_json_raw_value(object, sqlite3_column_int(field, 2));
        const int negative = *number == '-';
        MMWide value;
        /* The legacy reader narrowed signed or unsigned 64-bit integers to
         * the low word. Its lexer used a real for integers beyond that range. */
        if (mm_package_json_unsigned(number + negative, &value) &&
            (!negative || (MMU32)value.high < 0x80000000UL || ((MMU32)value.high == 0x80000000UL && !value.low)))
            return mm_signed_word(negative ? 0U - value.low : value.low);
    }
    {
        const double value = sqlite3_column_double(field, 1);
        return value >= 1.0 && value < 2147483648.0 ? (MMI32)value : 0;
    }
}

static MMManagedPreferenceResult read_row(sqlite3_stmt *pack, sqlite3_stmt *field, MMManagedPreference *out,
                                          const char **detail)
{
    enum
    {
        GENERATION,
        ENABLED,
        REMOVE,
        SOURCE
    };
    static const char *const keys[] = {"generation", "enabled", "remove", "source"};
    const char *type = column_text(pack, 0), *object;
    int length, valid_generation = 1;
    size_t index;
    if (!type)
        return json_error(sqlite3_db_handle(pack));
    if (strcmp(type, "object"))
    {
        *detail = mm_package_json_type_name(type);
        return MM_MANAGED_PREF_EXPECTED_OBJECT;
    }
    object = column_text(pack, 1);
    if (!object)
        return json_error(sqlite3_db_handle(pack));
    length = sqlite3_column_bytes(pack, 1);
    for (index = 0; index < sizeof(keys) / sizeof(*keys); ++index)
    {
        const int status = mm_package_json_find_field(field, object, length, keys[index]);
        if (status == SQLITE_DONE)
        {
            *detail = keys[index];
            return MM_MANAGED_PREF_MISSING_KEY;
        }
        type = status == SQLITE_ROW ? column_text(field, 0) : NULL;
        if (!type)
            return json_error(sqlite3_db_handle(field));
        if (index == GENERATION)
        {
            const char *generation;
            size_t size;
            if (strcmp(type, "text"))
            {
                *detail = mm_package_json_type_name(type);
                return MM_MANAGED_PREF_EXPECTED_STRING;
            }
            generation = column_text(field, 1);
            if (!generation)
                return json_error(sqlite3_db_handle(field));
            size = (size_t)sqlite3_column_bytes(field, 1);
            valid_generation = !size || mm_managed_generation_valid(generation, size);
            if (valid_generation)
                memcpy(out->generation, generation, size + 1);
        }
        else
        {
            const int is_true = !strcmp(type, "true");
            const int boolean = is_true || !strcmp(type, "false");
            if (index == SOURCE)
            {
                if (!boolean && strcmp(type, "integer") && strcmp(type, "real"))
                {
                    *detail = mm_package_json_type_name(type);
                    return MM_MANAGED_PREF_EXPECTED_NUMBER;
                }
                out->source_id = source_number(field, type, object);
            }
            else if (!boolean)
            {
                *detail = mm_package_json_type_name(type);
                return MM_MANAGED_PREF_EXPECTED_BOOLEAN;
            }
            else if (index == ENABLED)
                out->enabled = is_true;
            else
                out->remove = is_true;
        }
    }
    return valid_generation && out->source_id > 0 ? MM_MANAGED_PREF_OK : MM_MANAGED_PREF_ROW;
}

MMManagedPreferenceResult mm_managed_preferences_read(const char *text, size_t size,
                                                      MMManagedPreference out[MM_STOCK_EXPANSION_COUNT],
                                                      const char **detail)
{
    MMManagedPreference values[MM_STOCK_EXPANSION_COUNT];
    sqlite3 *db = NULL;
    sqlite3_stmt *pack = NULL, *field = NULL;
    const char *end;
    int status, skip;
    size_t index;
    MMManagedPreferenceResult result = MM_MANAGED_PREF_OK;
    *detail = NULL;
    if (size > MM_MANAGED_SETTINGS_LIMIT)
        return MM_MANAGED_PREF_LIMIT;
    memset(values, 0, sizeof(values));
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        values[index].enabled = 1;
        values[index].source_id = mm_managed_pack_default_source((MMStockExpansion)index);
    }
    if (!size)
    {
        memcpy(out, values, sizeof(values));
        return MM_MANAGED_PREF_OK;
    }
    if (!text)
        return MM_MANAGED_PREF_INVALID;
    /* The old parser treated a raw NUL after a complete JSON value as EOF. */
    end = (const char *)memchr(text, 0, size);
    if (end)
        size = (size_t)(end - text);
    status = mm_package_json_open(text, (int)size, "object", &db);
    if (status != SQLITE_OK)
        return status == SQLITE_NOMEM ? MM_MANAGED_PREF_MEMORY : MM_MANAGED_PREF_INVALID;
    skip = mm_package_json_skip_bom(text, (int)size);
    if (!mm_package_json_prepare_fields(db, &pack) || !mm_package_json_prepare_fields(db, &field))
        result = json_error(db);
    for (index = 0; result == MM_MANAGED_PREF_OK && index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        status = mm_package_json_find_field(pack, text + skip, (int)size - skip,
                                            mm_managed_pack_key((MMStockExpansion)index));
        if (status == SQLITE_ROW)
        {
            result = read_row(pack, field, &values[index], detail);
            /* Drop the borrowed object before advancing the pack statement. */
            sqlite3_reset(field);
            sqlite3_clear_bindings(field);
        }
        else if (status != SQLITE_DONE)
            result = json_error(db);
    }
    sqlite3_finalize(field);
    sqlite3_finalize(pack);
    sqlite3_close(db);
    if (result == MM_MANAGED_PREF_OK)
        memcpy(out, values, sizeof(values));
    return result;
}

MMManagedPreferenceResult mm_managed_preferences_write(const MMManagedPreferenceView values[MM_STOCK_EXPANSION_COUNT],
                                                       MMManagedPreferenceSink sink, void *context)
{
    static const MMStockExpansion order[] = {MM_STOCK_DORAEMON, MM_STOCK_FRANKIE, MM_STOCK_NICK};
    sqlite3_str *json;
    char *text;
    size_t index, length;
    int written;
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
        if (values[index].generation_length &&
            !mm_package_json_valid_utf8(values[index].generation, values[index].generation_length))
            return MM_MANAGED_PREF_INVALID_TEXT;
    json = sqlite3_str_new(NULL);
    sqlite3_str_appendchar(json, 1, '{');
    for (index = 0; index < MM_STOCK_EXPANSION_COUNT; ++index)
    {
        const MMManagedPreferenceView *value = &values[order[index]];
        const char *key = mm_managed_pack_key(order[index]);
        if (index)
            sqlite3_str_appendchar(json, 1, ',');
        mm_package_json_append_string(json, key, strlen(key));
        sqlite3_str_appendf(json, ":{\"enabled\":%s,\"generation\":", value->enabled ? "true" : "false");
        mm_package_json_append_string(json, value->generation, value->generation_length);
        sqlite3_str_appendf(json, ",\"remove\":%s,\"source\":%ld}", value->remove ? "true" : "false",
                            (long)value->source_id);
    }
    sqlite3_str_appendchar(json, 1, '}');
    length = (size_t)sqlite3_str_length(json);
    text = sqlite3_str_finish(json);
    if (!text)
        return MM_MANAGED_PREF_MEMORY;
    written = sink(context, text, length);
    sqlite3_free(text);
    return written ? MM_MANAGED_PREF_OK : MM_MANAGED_PREF_WRITE_FAILED;
}
