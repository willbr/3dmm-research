/* Licensed under the MIT License. */
#include "vxp_json.h"
#include "package_json.h"
#include "mm/native_input.h"
#include "mm/vxp_package.h"
#include <stdlib.h>
#include <string.h>

#define VXP_JSON_LIMIT (4UL * 1024 * 1024)

typedef struct JsonDocument
{
    sqlite3 *db;
    char *bytes;
    int size, skip;
} JsonDocument;

struct MMVxpManifest
{
    sqlite3 *db;
    sqlite3_stmt *find;
};

static void close_document(JsonDocument *doc)
{
    sqlite3_close(doc->db);
    free(doc->bytes);
}

static MMVxpJsonStatus sql_status(sqlite3 *db, MMVxpJsonStatus fallback)
{
    return sqlite3_errcode(db) == SQLITE_NOMEM ? MM_VXP_JSON_MEMORY : fallback;
}

static int prepare_json(const JsonDocument *doc, const char *sql, sqlite3_stmt **stmt)
{
    return mm_package_json_prepare(doc->db, sql, doc->bytes + doc->skip, doc->size - doc->skip, stmt);
}

static MMVxpJsonStatus open_document(const char *path, const char *type, JsonDocument *doc)
{
    const MMWide start = {0, 0};
    MMNativeInput input = {0};
    MMNativeInputRange range;
    const MMNativeInputStatus status = mm_native_input_open_nofollow_status(&input, path);
    MMVxpJsonStatus result = MM_VXP_JSON_INVALID;
    int opened;
    if (status == MM_NATIVE_INPUT_MISSING)
        return MM_VXP_JSON_MISSING;
    if (status != MM_NATIVE_INPUT_FOUND)
        return result;
    if (input.length.high || input.length.low > VXP_JSON_LIMIT)
        goto done;
    doc->size = (int)input.length.low;
    doc->bytes = malloc((size_t)doc->size + 1);
    if (!doc->bytes)
    {
        result = MM_VXP_JSON_MEMORY;
        goto done;
    }
    if (!mm_native_input_range(&input, start, input.length, &range) ||
        !mm_native_input_read_at(&range, start, doc->bytes, (size_t)doc->size))
        goto done;
    doc->bytes[doc->size] = 0;
    doc->skip = mm_package_json_skip_bom(doc->bytes, doc->size);
    opened = mm_package_json_open(doc->bytes, doc->size, type, &doc->db);
    if (opened == SQLITE_OK)
        result = MM_VXP_JSON_OK;
    else if (opened == SQLITE_NOMEM)
        result = MM_VXP_JSON_MEMORY;
done:
    mm_native_input_close(&input);
    return result;
}

MMVxpJsonStatus mm_vxp_manifest_open(const char *path, MMVxpManifest **output)
{
    JsonDocument doc = {0};
    sqlite3_stmt *insert = NULL;
    MMVxpManifest *manifest;
    MMVxpJsonStatus result = open_document(path, "object", &doc);
    if (result == MM_VXP_JSON_OK)
    {
        manifest = calloc(1, sizeof(*manifest));
        if (!manifest)
            result = MM_VXP_JSON_MEMORY;
        else if (sqlite3_exec(doc.db, "CREATE TABLE manifest(leaf TEXT PRIMARY KEY, digest)", NULL, NULL, NULL) ==
                     SQLITE_OK &&
                 prepare_json(&doc, "INSERT OR REPLACE INTO manifest SELECT key,atom FROM json_each(?1) ORDER BY id",
                              &insert) &&
                 sqlite3_step(insert) == SQLITE_DONE &&
                 sqlite3_prepare_v2(doc.db, "SELECT digest FROM manifest WHERE leaf=?1", -1, &manifest->find, NULL) ==
                     SQLITE_OK)
        {
            manifest->db = doc.db;
            doc.db = NULL;
            *output = manifest;
        }
        else
        {
            result = sql_status(doc.db, MM_VXP_JSON_INVALID);
            mm_vxp_manifest_close(manifest);
        }
    }
    sqlite3_finalize(insert);
    close_document(&doc);
    return result;
}

int mm_vxp_manifest_hash(MMVxpManifest *manifest, const char *leaf, char digest[MM_SHA256_TEXT_BYTES])
{
    sqlite3_stmt *find = manifest->find;
    const char *text;
    int ok = sqlite3_bind_text(find, 1, leaf, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
             sqlite3_step(find) == SQLITE_ROW && sqlite3_column_type(find, 0) == SQLITE_TEXT;
    if (ok)
    {
        text = (const char *)sqlite3_column_text(find, 0);
        ok = mm_sha256_text_valid(text, (size_t)sqlite3_column_bytes(find, 0));
        if (ok)
            memcpy(digest, text, MM_SHA256_TEXT_BYTES);
    }
    sqlite3_reset(find);
    return ok;
}

void mm_vxp_manifest_close(MMVxpManifest *manifest)
{
    if (manifest)
    {
        sqlite3_finalize(manifest->find);
        sqlite3_close(manifest->db);
        free(manifest);
    }
}

static MMVxpJsonStatus legacy_row(sqlite3_stmt *fields, const char *row, int bytes,
                                 char hash[MM_SHA256_TEXT_BYTES], int *enabled)
{
    int code;
    const char *text;
    hash[0] = 0;
    *enabled = -1;
    if (sqlite3_bind_text(fields, 1, row, bytes, SQLITE_TRANSIENT) != SQLITE_OK)
        return MM_VXP_JSON_INVALID;
    while ((code = sqlite3_step(fields)) == SQLITE_ROW)
    {
        if (sqlite3_column_int(fields, 0))
        {
            hash[0] = 0;
            if (sqlite3_column_type(fields, 1) == SQLITE_TEXT)
            {
                text = (const char *)sqlite3_column_text(fields, 1);
                if (mm_sha256_text_valid(text, (size_t)sqlite3_column_bytes(fields, 1)))
                    memcpy(hash, text, MM_SHA256_TEXT_BYTES);
            }
        }
        else
            *enabled = sqlite3_column_type(fields, 2) == SQLITE_INTEGER ? sqlite3_column_int(fields, 2) : -1;
    }
    sqlite3_reset(fields);
    if (code != SQLITE_DONE)
        return MM_VXP_JSON_INVALID;
    if (!*hash)
        return MM_VXP_JSON_ID;
    return *enabled < 0 ? MM_VXP_JSON_INVALID : MM_VXP_JSON_OK;
}

static MMVxpJsonStatus read_rows(const JsonDocument *doc, MMVxpLegacyVisit *visit, void *context)
{
    sqlite3_stmt *rows = NULL, *fields = NULL, *seen = NULL;
    MMVxpJsonStatus status = MM_VXP_JSON_INVALID;
    int code, enabled;
    char hash[MM_SHA256_TEXT_BYTES];
    const char *type, *row;
    if (!prepare_json(doc, "SELECT json_array_length(?1)", &rows) ||
        sqlite3_step(rows) != SQLITE_ROW || sqlite3_column_int(rows, 0) > MM_VXP_DEFAULT_MEMBERS)
        goto done;
    sqlite3_finalize(rows);
    rows = NULL;
    if (!prepare_json(doc, "SELECT type,value FROM json_each(?1) ORDER BY key", &rows) ||
        sqlite3_prepare_v2(doc->db, "SELECT key='hash',atom,CASE type WHEN 'true' THEN 1 WHEN 'false' THEN 0 END "
                            "FROM json_each(?1) WHERE key IN ('hash','enabled') ORDER BY id",
                           -1, &fields, NULL) != SQLITE_OK ||
        sqlite3_exec(doc->db, "CREATE TABLE seen(hash TEXT PRIMARY KEY)", NULL, NULL, NULL) != SQLITE_OK ||
        sqlite3_prepare_v2(doc->db, "INSERT OR IGNORE INTO seen VALUES(?1)", -1, &seen, NULL) != SQLITE_OK)
        goto done;
    while ((code = sqlite3_step(rows)) == SQLITE_ROW)
    {
        type = (const char *)sqlite3_column_text(rows, 0);
        row = (const char *)sqlite3_column_text(rows, 1);
        status = MM_VXP_JSON_INVALID;
        if (!type || strcmp(type, "object") || !row)
            goto done;
        status = legacy_row(fields, row, sqlite3_column_bytes(rows, 1), hash, &enabled);
        if (status != MM_VXP_JSON_OK)
            goto done;
        if (sqlite3_bind_text(seen, 1, hash, -1, SQLITE_TRANSIENT) != SQLITE_OK || sqlite3_step(seen) != SQLITE_DONE)
        {
            status = MM_VXP_JSON_INVALID;
            goto done;
        }
        sqlite3_reset(seen);
        if (!sqlite3_changes(doc->db))
        {
            status = MM_VXP_JSON_DUPLICATE;
            goto done;
        }
        if (!visit(context, hash, enabled))
        {
            status = MM_VXP_JSON_VISITOR;
            goto done;
        }
    }
    status = code == SQLITE_DONE ? MM_VXP_JSON_OK : MM_VXP_JSON_INVALID;
done:
    if (status == MM_VXP_JSON_INVALID)
        status = sql_status(doc->db, status);
    sqlite3_finalize(seen);
    sqlite3_finalize(fields);
    sqlite3_finalize(rows);
    return status;
}

MMVxpJsonStatus mm_vxp_read_legacy_json(const char *path, MMVxpLegacyVisit *visit, void *context)
{
    JsonDocument doc = {0};
    const MMVxpJsonStatus opened = open_document(path, "array", &doc);
    const MMVxpJsonStatus status = opened == MM_VXP_JSON_OK ? read_rows(&doc, visit, context) : opened;
    close_document(&doc);
    return status;
}
