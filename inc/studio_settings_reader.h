/* Licensed under the MIT License. */
#ifndef STUDIO_SETTINGS_READER_H
#define STUDIO_SETTINGS_READER_H
#include "mm/settings_ini.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Process-lifetime UTF-8 path. An empty path means it could not be resolved.
 * Debug and test-tool builds honor the Studio settings test namespace. */
const char *studio_settings_ini_path(void);
/* Read one typed string from a single file snapshot. Does not open the
 * mutable backend, import legacy registry values, or take the writer lock.
 * On success *value is UTF-8, NUL-terminated and owned by the caller (free).
 * *value and *length are unchanged on missing or error. */
MMIniStatus studio_settings_read_string(const char *section, const char *key, char **value, size_t *length);

#ifdef __cplusplus
}
#endif
#endif
