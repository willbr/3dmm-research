/* Licensed under the MIT License. */
#ifndef MM_PACKAGE_JSON_H
#define MM_PACKAGE_JSON_H
#include "mm/wide.h"
#include <sqlite3.h>
#include <stddef.h>

/* Validate a bounded text span and open a private JSON reader. The optional
 * required type is a SQLite JSON type name. Close the connection on success. */
int mm_package_json_open(const char *text, int size, const char *type, sqlite3 **);
int mm_package_json_prepare(sqlite3 *, const char *sql, const char *text, int size, sqlite3_stmt **);
int mm_package_json_skip_bom(const char *text, int size);
int mm_package_json_valid_utf8(const char *text, size_t size);

/* Look up the last occurrence of an exact decoded key. On SQLITE_ROW the
 * columns are the JSON type, decoded value and one-based member ordinal. */
int mm_package_json_prepare_fields(sqlite3 *, sqlite3_stmt **);
int mm_package_json_find_field(sqlite3_stmt *, const char *object, int size, const char *key);
const char *mm_package_json_type_name(const char *type);
/* These helpers operate on a validated object and integer token. SQLite's
 * numeric value can be rounded when the stored integer exceeds INT64_MAX. */
const char *mm_package_json_raw_value(const char *object, int ordinal);
int mm_package_json_unsigned(const char *digits, MMWide *);

/* Quote a counted, validated UTF-8 string without escaping non-ASCII bytes. */
void mm_package_json_append_string(sqlite3_str *, const char *text, size_t size);

#endif
