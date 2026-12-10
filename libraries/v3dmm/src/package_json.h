/* Licensed under the MIT License. */
#ifndef MM_PACKAGE_JSON_H
#define MM_PACKAGE_JSON_H
#include <sqlite3.h>

/* Validate a bounded text span and open a private JSON reader. The optional
 * required type is a SQLite JSON type name. Close the connection on success. */
int mm_package_json_open(const char *text, int size, const char *type, sqlite3 **);
int mm_package_json_prepare(sqlite3 *, const char *sql, const char *text, int size, sqlite3_stmt **);
int mm_package_json_skip_bom(const char *text, int size);

#endif
