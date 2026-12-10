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

static int valid_utf8(const char *text, size_t bytes)
{
    return text && mm_text_decode_utf8(text, bytes, NULL, accept_scalar) == 1;
}

static int valid_text_column(sqlite3_stmt *row, int column)
{
    const unsigned char *text;
    if (sqlite3_column_type(row, column) != SQLITE_TEXT)
        return 1;
    text = sqlite3_column_text(row, column);
    return valid_utf8((const char *)text, (size_t)sqlite3_column_bytes(row, column));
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
    if (!text || size <= 0 || memchr(text, 0, (size_t)size) || !valid_utf8(text, (size_t)size))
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
