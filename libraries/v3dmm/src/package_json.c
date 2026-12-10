/* Licensed under the MIT License. */
#include "package_json.h"
#include "mm/text.h"
#include <float.h>
#include <string.h>

static int accept_scalar(void *context, const unsigned short *units, size_t count)
{
    (void)context;
    (void)units;
    (void)count;
    return 1;
}

int mm_package_json_valid_utf8(const char *text, size_t bytes)
{
    return text && mm_text_decode_utf8(text, bytes, NULL, accept_scalar) == 1;
}

static int valid_text_column(sqlite3_stmt *row, int column)
{
    const unsigned char *text;
    if (sqlite3_column_type(row, column) != SQLITE_TEXT)
        return 1;
    text = sqlite3_column_text(row, column);
    return mm_package_json_valid_utf8((const char *)text, (size_t)sqlite3_column_bytes(row, column));
}

int mm_package_json_skip_bom(const char *text, int size)
{
    return size >= 3 && !memcmp(text, "\xef\xbb\xbf", 3) ? 3 : 0;
}

int mm_package_json_prepare(sqlite3 *db, const char *sql, const char *text, int size, sqlite3_stmt **stmt)
{
    return sqlite3_prepare_v2(db, sql, -1, stmt, NULL) == SQLITE_OK &&
           sqlite3_bind_text(*stmt, 1, text, size, SQLITE_STATIC) == SQLITE_OK;
}

static int valid_document(sqlite3 *db, const char *text, int size, const char *type)
{
    sqlite3_stmt *stmt = NULL;
    const unsigned char *actual;
    int status;
    const int prepared =
        mm_package_json_prepare(db, "SELECT CASE WHEN json_valid(?1) THEN json_type(?1) END", text, size, &stmt);
    actual = prepared && sqlite3_step(stmt) == SQLITE_ROW ? sqlite3_column_text(stmt, 0) : NULL;
    status = actual && (!type || !strcmp((const char *)actual, type));
    sqlite3_finalize(stmt);
    if (!status)
        return 0;

    if (!mm_package_json_prepare(db, "SELECT key,atom FROM json_tree(?1)", text, size, &stmt))
    {
        sqlite3_finalize(stmt);
        return 0;
    }
    /* JSON can represent isolated surrogates and real numbers that do not
     * round-trip as UTF-8 strings or finite doubles. */
    while ((status = sqlite3_step(stmt)) == SQLITE_ROW)
    {
        if (!valid_text_column(stmt, 0) || !valid_text_column(stmt, 1))
            break;
        if (sqlite3_column_type(stmt, 1) == SQLITE_FLOAT)
        {
            const double value = sqlite3_column_double(stmt, 1);
            if (!(value >= -DBL_MAX && value <= DBL_MAX))
                break;
        }
    }
    sqlite3_finalize(stmt);
    return status == SQLITE_DONE;
}

int mm_package_json_open(const char *text, int size, const char *type, sqlite3 **out)
{
    sqlite3 *db = NULL;
    int status;
    *out = NULL;
    if (!text || size <= 0 || memchr(text, 0, (size_t)size) || !mm_package_json_valid_utf8(text, (size_t)size))
        return SQLITE_ERROR;
    status =
        sqlite3_open_v2(":memory:", &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_PRIVATECACHE, NULL);
    if (status == SQLITE_OK)
    {
        const int skip = mm_package_json_skip_bom(text, size);
        if (valid_document(db, text + skip, size - skip, type))
        {
            *out = db;
            return SQLITE_OK;
        }
        status = sqlite3_errcode(db) == SQLITE_NOMEM ? SQLITE_NOMEM : SQLITE_ERROR;
    }
    sqlite3_close(db);
    return status;
}

int mm_package_json_prepare_fields(sqlite3 *db, sqlite3_stmt **stmt)
{
    return sqlite3_prepare_v2(db,
                              "SELECT type,value,ordinal FROM (SELECT key,type,value,"
                              "row_number() OVER (ORDER BY id) AS ordinal FROM json_each(?1)) "
                              "WHERE key=?2 COLLATE BINARY ORDER BY ordinal DESC LIMIT 1",
                              -1, stmt, NULL) == SQLITE_OK;
}

int mm_package_json_find_field(sqlite3_stmt *field, const char *object, int size, const char *key)
{
    int status;
    sqlite3_reset(field);
    sqlite3_clear_bindings(field);
    status = sqlite3_bind_text(field, 1, object, size, SQLITE_STATIC);
    if (status == SQLITE_OK)
        status = sqlite3_bind_text(field, 2, key, -1, SQLITE_STATIC);
    return status == SQLITE_OK ? sqlite3_step(field) : status;
}

const char *mm_package_json_type_name(const char *type)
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

const char *mm_package_json_raw_value(const char *text, int ordinal)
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

int mm_package_json_unsigned(const char *number, MMWide *out)
{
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
    *out = value;
    return 1;
}

void mm_package_json_append_string(sqlite3_str *out, const char *text, size_t bytes)
{
    static const char digits[] = "0123456789abcdef";
    size_t index;
    sqlite3_str_appendchar(out, 1, '"');
    for (index = 0; index < bytes; ++index)
    {
        const unsigned char ch = (unsigned char)text[index];
        switch (ch)
        {
        case '"':
            sqlite3_str_appendall(out, "\\\"");
            break;
        case '\\':
            sqlite3_str_appendall(out, "\\\\");
            break;
        case '\b':
            sqlite3_str_appendall(out, "\\b");
            break;
        case '\f':
            sqlite3_str_appendall(out, "\\f");
            break;
        case '\n':
            sqlite3_str_appendall(out, "\\n");
            break;
        case '\r':
            sqlite3_str_appendall(out, "\\r");
            break;
        case '\t':
            sqlite3_str_appendall(out, "\\t");
            break;
        default:
            if (ch < 32)
            {
                sqlite3_str_appendall(out, "\\u00");
                sqlite3_str_appendchar(out, 1, digits[ch >> 4]);
                sqlite3_str_appendchar(out, 1, digits[ch & 15]);
            }
            else
                sqlite3_str_appendchar(out, 1, (char)ch);
            break;
        }
    }
    sqlite3_str_appendchar(out, 1, '"');
}
