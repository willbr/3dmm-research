#ifndef MM_NATIVE_ISO_DISCOVERY_H
#define MM_NATIVE_ISO_DISCOVERY_H
#include "mm/source_discovery.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Scan the executable directory first and the working directory only on a
 * miss. Empty or null directories are skipped. On success, the caller owns
 * the UTF-8 path and frees it with free(). Other results leave path untouched. */
MMSourceIsoResult mm_native_discover_iso(const char *executable, const char *current, char **path);

#ifdef __cplusplus
}
#endif
#endif
