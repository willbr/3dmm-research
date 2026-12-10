/* Licensed under the MIT License. */
#include "mm/vxp_database.h"
#include "mm/vxp_package.h"
#include <sqlite3.h>
#include <stdlib.h>
#include <string.h>

struct MMVxpDatabase
{
    sqlite3 *sql;
    MMVxpDbError error;
};

static const sqlite3_int64 word_base = (sqlite3_int64)65536 * 65536;

static int fail(MMVxpDatabase *db, const char *message, int memory)
{
    sqlite3_snprintf(sizeof(db->error.message), db->error.message, "%s", message);
    db->error.memory = memory;
    return 0;
}

static int sql_error(MMVxpDatabase *db)
{
    sqlite3_snprintf(sizeof(db->error.message), db->error.message, "VXP catalog: %s", sqlite3_errmsg(db->sql));
    db->error.memory = sqlite3_errcode(db->sql) == SQLITE_NOMEM;
    return 0;
}

static int exec_sql(MMVxpDatabase *db, const char *sql)
{
    return sqlite3_exec(db->sql, sql, NULL, NULL, NULL) == SQLITE_OK || sql_error(db);
}

static int finish(MMVxpDatabase *db, int ok)
{
    if (ok && exec_sql(db, "COMMIT"))
        return 1;
    sqlite3_exec(db->sql, "ROLLBACK", NULL, NULL, NULL);
    return 0;
}

static int prepare(MMVxpDatabase *db, const char *sql, sqlite3_stmt **stmt)
{
    return sqlite3_prepare_v2(db->sql, sql, -1, stmt, NULL) == SQLITE_OK || sql_error(db);
}

static int bind_text(MMVxpDatabase *db, sqlite3_stmt *stmt, int column, const char *text)
{
    return sqlite3_bind_text(stmt, column, text, -1, SQLITE_TRANSIENT) == SQLITE_OK || sql_error(db);
}

static int bind_number(MMVxpDatabase *db, sqlite3_stmt *stmt, int column, sqlite3_int64 number)
{
    return sqlite3_bind_int64(stmt, column, number) == SQLITE_OK || sql_error(db);
}

static int next(MMVxpDatabase *db, sqlite3_stmt *stmt, int *row)
{
    const int code = sqlite3_step(stmt);
    *row = code == SQLITE_ROW;
    return *row || code == SQLITE_DONE || sql_error(db);
}

static int done(MMVxpDatabase *db, sqlite3_stmt *stmt)
{
    int row;
    return next(db, stmt, &row) && (!row || fail(db, "Unexpected VXP catalog result", 0));
}

static const char *text_at(sqlite3_stmt *stmt, int column)
{
    const char *text = (const char *)sqlite3_column_text(stmt, column);
    return text && strlen(text) == (size_t)sqlite3_column_bytes(stmt, column) ? text : NULL;
}

MMVxpDatabase *mm_vxp_db_open(const char *path, MMVxpDbError *error)
{
    MMVxpDatabase *db = calloc(1, sizeof(*db));
    if (!db)
    {
        error->memory = 1;
        error->message[0] = 0;
        return NULL;
    }
    if (sqlite3_open_v2(path, &db->sql, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                        NULL) != SQLITE_OK || sqlite3_busy_timeout(db->sql, 10000) != SQLITE_OK)
        sql_error(db);
    else if (exec_sql(db, "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL;") &&
             exec_sql(db,
                 "CREATE TABLE IF NOT EXISTS metadata(key TEXT PRIMARY KEY,value TEXT NOT NULL);"
                 "CREATE TABLE IF NOT EXISTS packages(hash TEXT PRIMARY KEY,position INTEGER NOT NULL,name TEXT "
                 "NOT NULL,folded TEXT NOT NULL UNIQUE,author TEXT NOT NULL,shortname TEXT NOT NULL,enabled "
                 "INTEGER NOT NULL,error TEXT NOT NULL);") &&
             exec_sql(db,
                 "CREATE TABLE IF NOT EXISTS files(package TEXT NOT NULL REFERENCES packages(hash) ON DELETE "
                 "CASCADE,name TEXT NOT NULL,filename TEXT NOT NULL,bytes INTEGER NOT NULL,hash TEXT NOT "
                 "NULL,stamp TEXT NOT NULL,verified INTEGER NOT NULL,PRIMARY KEY(package,name));"))
        return db;
    *error = db->error;
    mm_vxp_db_close(db);
    return NULL;
}

void mm_vxp_db_close(MMVxpDatabase *db)
{
    if (db)
    {
        sqlite3_close(db->sql);
        free(db);
    }
}

const MMVxpDbError *mm_vxp_db_error(const MMVxpDatabase *db)
{
    return &db->error;
}

static int schema_ready(MMVxpDatabase *db, int *ready)
{
    sqlite3_stmt *stmt = NULL;
    const char *value;
    int ok = prepare(db, "SELECT value FROM metadata WHERE key='schema'", &stmt) && next(db, stmt, ready);
    if (ok && *ready)
    {
        value = text_at(stmt, 0);
        ok = (value && !strcmp(value, "1")) || fail(db, "Unsupported VXP catalog schema", 0);
    }
    sqlite3_finalize(stmt);
    return ok;
}

static int write_files(MMVxpDatabase *db, const char *hash, const MMVxpFiles *files)
{
    sqlite3_stmt *stmt = NULL;
    const size_t count = mm_vxp_files_count(files);
    size_t i;
    int ok = prepare(db, "DELETE FROM files WHERE package=?", &stmt) && bind_text(db, stmt, 1, hash) &&
             done(db, stmt);
    sqlite3_finalize(stmt);
    if (!ok || !count)
        return ok;
    ok = prepare(db, "INSERT INTO files VALUES(?,?,?,?,?,?,?)", &stmt);
    for (i = 0; ok && i < count; ++i)
    {
        const MMVxpFile *file = mm_vxp_files_at(files, i);
        ok = bind_text(db, stmt, 1, hash) && bind_text(db, stmt, 2, file->name) &&
             bind_text(db, stmt, 3, file->filename) &&
             bind_number(db, stmt, 4, word_base * file->bytes.high + file->bytes.low) &&
             bind_text(db, stmt, 5, file->hash) && bind_text(db, stmt, 6, file->stamp) &&
             bind_number(db, stmt, 7, file->verified) && done(db, stmt);
        sqlite3_reset(stmt);
    }
    sqlite3_finalize(stmt);
    return ok;
}

static int write_installation(MMVxpDatabase *db, const MMVxpInstallation *row, const MMVxpFiles *files,
                              sqlite3_int64 position, int repair)
{
    const size_t length = strlen(row->name);
    char *folded = malloc(length + 1);
    sqlite3_stmt *stmt = NULL;
    int ok;
    if (!folded)
        return fail(db, "Cannot allocate VXP catalog name", 1);
    memcpy(folded, row->name, length + 1);
    mm_vxp_fold_ascii(folded, length);
    ok = prepare(db, repair ? "UPDATE packages SET name=?2,folded=?3,author=?4,shortname=?5,error=?6 WHERE hash=?1"
                            : "INSERT INTO packages VALUES(?1,?8,?2,?3,?4,?5,?7,?6)", &stmt) &&
         bind_text(db, stmt, 1, row->hash) && bind_text(db, stmt, 2, row->name) &&
         bind_text(db, stmt, 3, folded) && bind_text(db, stmt, 4, row->author) &&
         bind_text(db, stmt, 5, row->short_name) && bind_text(db, stmt, 6, row->error) &&
         (repair || (bind_number(db, stmt, 7, row->enabled) && bind_number(db, stmt, 8, position))) &&
         done(db, stmt);
    sqlite3_finalize(stmt);
    free(folded);
    return ok && write_files(db, row->hash, files);
}

typedef struct Migration
{
    MMVxpDatabase *db;
    sqlite3_int64 position;
} Migration;

static int import_row(void *context, const MMVxpInstallation *row, const MMVxpFiles *files)
{
    Migration *migration = context;
    return write_installation(migration->db, row, files, migration->position++, 0);
}

int mm_vxp_db_migrate(MMVxpDatabase *db, MMVxpDbImport *read_legacy, void *context)
{
    Migration migration;
    int ready, ok;
    memset(&db->error, 0, sizeof(db->error));
    if (!schema_ready(db, &ready))
        return 0;
    if (ready)
        return 1;
    if (!exec_sql(db, "BEGIN IMMEDIATE"))
        return 0;
    migration.db = db;
    migration.position = 0;
    ok = schema_ready(db, &ready);
    if (ok && !ready)
    {
        ok = !read_legacy || read_legacy(context, import_row, &migration);
        if (!ok && !db->error.message[0])
            fail(db, "Cannot read legacy VXP catalog", 0);
        if (ok)
            ok = exec_sql(db, "INSERT INTO metadata VALUES('schema','1')");
    }
    return finish(db, ok);
}

static MMVxpFiles *read_files(MMVxpDatabase *db, sqlite3_stmt *stmt, const char *hash, int fingerprints)
{
    MMVxpFiles *files = mm_vxp_files_create();
    MMVxpFile file;
    int ok, row;
    if (!files)
    {
        fail(db, "Cannot allocate VXP catalog files", 1);
        return NULL;
    }
    ok = bind_text(db, stmt, 1, hash);
    while (ok && (ok = next(db, stmt, &row)) && row)
    {
        file.name = text_at(stmt, 0);
        file.filename = text_at(stmt, 1);
        file.hash = file.stamp = "";
        file.bytes.low = file.bytes.high = 0;
        file.verified = 0;
        if (!file.name || !file.filename || (!fingerprints && *file.filename &&
                                             !mm_vxp_stored_name_valid(file.filename)))
        {
            ok = fail(db, "Invalid VXP catalog member", 0);
            break;
        }
        if (fingerprints)
        {
            const sqlite3_int64 bytes = sqlite3_column_int64(stmt, 2);
            const char *stamp = text_at(stmt, 4);
            file.hash = text_at(stmt, 3);
            if (bytes < 0 || mm_vxp_files_count(files) > MM_VXP_DEFAULT_MEMBERS)
            {
                ok = fail(db, "Invalid cached VXP size/count", 0);
                break;
            }
            if (!file.hash)
            {
                ok = fail(db, "Invalid VXP cached filename or hash", 0);
                break;
            }
            file.bytes.low = (MMU32)(bytes % word_base);
            file.bytes.high = (MMI32)(bytes / word_base);
            file.stamp = stamp ? stamp : "";
            file.verified = stamp && sqlite3_column_int64(stmt, 5) != 0;
        }
        if (!mm_vxp_files_append(files, &file))
            ok = fail(db, "Cannot allocate VXP catalog files", 1);
    }
    sqlite3_reset(stmt);
    if (!ok)
    {
        mm_vxp_files_close(files);
        return NULL;
    }
    return files;
}

static int read_installation(MMVxpDatabase *db, sqlite3_stmt *packages, sqlite3_stmt *members,
                             MMVmmPackageCatalog *identities, MMVxpDbVisit *visit, void *context)
{
    MMVxpInstallation entry;
    MMVmmCatalogEntry identity;
    MMVxpFiles *files;
    entry.hash = text_at(packages, 0);
    entry.name = text_at(packages, 1);
    entry.author = text_at(packages, 2);
    entry.short_name = text_at(packages, 3);
    entry.enabled = sqlite3_column_int64(packages, 4) != 0;
    entry.error = text_at(packages, 5);
    if (!entry.hash || !mm_sha256_text_valid(entry.hash, strlen(entry.hash)) || !entry.name || !entry.author ||
        !entry.short_name || !entry.error || mm_vmm_package_catalog_count(identities) >= MM_VXP_DEFAULT_MEMBERS)
        return fail(db, "Invalid VXP catalog entry", 0);
    identity.id = entry.hash;
    identity.name = entry.name;
    identity.short_name = entry.short_name;
    identity.enabled = entry.enabled;
    if (!mm_vmm_package_catalog_append(identities, &identity))
        return fail(db, "Cannot allocate VXP catalog identity", 1);
    files = read_files(db, members, entry.hash, 0);
    return files && (visit(context, &entry, files) || fail(db, "Cannot receive VXP catalog entry", 0));
}

int mm_vxp_db_read(MMVxpDatabase *db, MMVmmPackageCatalog *identities, MMVxpDbVisit *visit, void *context)
{
    sqlite3_stmt *packages = NULL, *members = NULL, *orphan = NULL;
    int ok, row;
    if (!exec_sql(db, "BEGIN"))
        return 0;
    ok = prepare(db, "SELECT hash,name,author,shortname,enabled,error FROM packages ORDER BY position,rowid", &packages) &&
         prepare(db, "SELECT name,filename FROM files WHERE package=? AND name<>'' ORDER BY name", &members) &&
         prepare(db, "SELECT 1 FROM files WHERE name<>'' AND package NOT IN (SELECT hash FROM packages) LIMIT 1",
                 &orphan) && next(db, orphan, &row) && (!row || fail(db, "Invalid VXP catalog member", 0));
    while (ok && (ok = next(db, packages, &row)) && row)
        ok = read_installation(db, packages, members, identities, visit, context);
    sqlite3_finalize(orphan);
    sqlite3_finalize(members);
    sqlite3_finalize(packages);
    return finish(db, ok);
}

MMVxpFiles *mm_vxp_db_files(MMVxpDatabase *db, const char *hash)
{
    MMVxpFiles *files = NULL;
    sqlite3_stmt *stmt = NULL;
    if (prepare(db, "SELECT name,filename,bytes,hash,stamp,verified FROM files WHERE package=? ORDER BY name", &stmt))
        files = read_files(db, stmt, hash, 1);
    sqlite3_finalize(stmt);
    return files;
}

int mm_vxp_db_verified(MMVxpDatabase *db, const char *hash, const MMVxpFiles *files)
{
    sqlite3_stmt *stmt = NULL;
    const size_t count = mm_vxp_files_count(files);
    size_t i;
    int ok;
    if (!exec_sql(db, "BEGIN IMMEDIATE"))
        return 0;
    ok = prepare(db, "UPDATE files SET stamp=?,verified=1 WHERE package=? AND name=? AND hash=? "
                     "AND bytes=? AND filename=?", &stmt);
    for (i = 0; ok && i < count; ++i)
    {
        const MMVxpFile *file = mm_vxp_files_at(files, i);
        ok = bind_text(db, stmt, 1, file->stamp) && bind_text(db, stmt, 2, hash) &&
             bind_text(db, stmt, 3, file->name) && bind_text(db, stmt, 4, file->hash) &&
             bind_number(db, stmt, 5, word_base * file->bytes.high + file->bytes.low) &&
             bind_text(db, stmt, 6, file->filename) && done(db, stmt) &&
             (sqlite3_changes(db->sql) == 1 || fail(db, "VXP catalog changed during verification", 0));
        sqlite3_reset(stmt);
    }
    sqlite3_finalize(stmt);
    return finish(db, ok);
}

static int lookup(MMVxpDatabase *db, const char *hash, int *found, int *enabled)
{
    sqlite3_stmt *stmt = NULL;
    const int ok = prepare(db, "SELECT enabled FROM packages WHERE hash=?", &stmt) &&
                   bind_text(db, stmt, 1, hash) && next(db, stmt, found);
    if (ok && *found)
        *enabled = sqlite3_column_int64(stmt, 0) != 0;
    sqlite3_finalize(stmt);
    return ok;
}

static int next_position(MMVxpDatabase *db, sqlite3_int64 *position)
{
    sqlite3_stmt *stmt = NULL;
    int row;
    const int ok = prepare(db, "SELECT COALESCE(MAX(position),-1)+1 FROM packages", &stmt) &&
                   next(db, stmt, &row) && (row || fail(db, "Cannot allocate VXP catalog position", 0));
    if (ok)
        *position = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return ok;
}

int mm_vxp_db_install(MMVxpDatabase *db, const MMVxpInstallation *entry, const MMVxpFiles *files, int *created)
{
    sqlite3_int64 position;
    int found, enabled, ok;
    if (!exec_sql(db, "BEGIN IMMEDIATE"))
        return 0;
    ok = lookup(db, entry->hash, &found, &enabled) &&
         (found || (next_position(db, &position) && write_installation(db, entry, files, position, 0)));
    if (!finish(db, ok))
        return 0;
    *created = !found;
    return 1;
}

int mm_vxp_db_repair(MMVxpDatabase *db, const MMVxpInstallation *entry, const MMVxpFiles *files, int *enabled)
{
    int found, current, ok;
    if (!exec_sql(db, "BEGIN IMMEDIATE"))
        return 0;
    ok = lookup(db, entry->hash, &found, &current) &&
         (found || fail(db, "VXP is not installed", 0)) && write_installation(db, entry, files, 0, 1);
    if (!finish(db, ok))
        return 0;
    *enabled = current;
    return 1;
}

int mm_vxp_db_set_enabled(MMVxpDatabase *db, const char *hash, int enabled)
{
    sqlite3_stmt *stmt = NULL;
    int ok;
    if (!exec_sql(db, "BEGIN IMMEDIATE"))
        return 0;
    ok = prepare(db, "UPDATE packages SET enabled=? WHERE hash=?", &stmt) &&
         bind_number(db, stmt, 1, enabled) && bind_text(db, stmt, 2, hash) && done(db, stmt) &&
         (sqlite3_changes(db->sql) == 1 || fail(db, "VXP is not installed", 0));
    sqlite3_finalize(stmt);
    return finish(db, ok);
}
