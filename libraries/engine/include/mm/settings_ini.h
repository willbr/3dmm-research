/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SETTINGS_INI_H
#define MM_ENGINE_SETTINGS_INI_H
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMIniDocument MMIniDocument;
typedef struct MMIniText { const char *data; size_t length; } MMIniText;
typedef enum MMIniStatus { MM_INI_FOUND, MM_INI_MISSING, MM_INI_ERROR } MMIniStatus;

/* Start position at zero. Views omit the first-line BOM and terminal CR. */
int mm_ini_next_line(const char *, size_t, size_t *position, MMIniText *);
/* Validate and index the complete document. The input stays unchanged and
 * outlives the index.
 * Names use ASCII case folding. Duplicate keys in any section are invalid. */
MMIniDocument *mm_ini_parse(const char *, size_t);
void mm_ini_destroy(MMIniDocument *);
/* Lookup the value and its type together. An absent value is missing even if
 * type metadata exists. An existing value requires a corresponding type. */
MMIniStatus mm_ini_get_typed(const MMIniDocument *, const char *section, const char *key,
                             MMIniText *value, MMIniText *type);
/* Decode a quoted value to validated, terminated UTF-8. Caller owns the
 * output via free(). On failure *output and *length are untouched. */
int mm_ini_decode_string(MMIniText value, char **output, size_t *length);

#ifdef __cplusplus
}
#endif
#endif
