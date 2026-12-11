/* Licensed under the MIT License. */
#ifndef MM_ENGINE_NATIVE_ISO_DIAGNOSTICS_H
#define MM_ENGINE_NATIVE_ISO_DIAGNOSTICS_H
#include "native_iso_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Free returned messages with free(). A null result denotes a memory failure. */
char *mm_native_iso_cache_error(const MMNativeIsoCacheRequest *, MMNativeIsoCachePrepareResult,
                                const MMNativeIsoCachePrepareFailure *);
char *mm_native_iso_asset_error(const char *path, int native_error);
char *mm_native_iso_encoding_error(int native_error);
const char *mm_native_iso_memory_error(void);

#ifdef __cplusplus
}
#endif
#endif
