/* Licensed under the MIT License. */
#ifndef STUDIO_ISO_CACHE_DIAGNOSTICS_H
#define STUDIO_ISO_CACHE_DIAGNOSTICS_H

#include "mm/native_iso_cache.h"

#ifdef __cplusplus
extern "C"
{
#endif

MMFileClock studio_iso_file_clock(void);
void studio_iso_report_prepare_error(void *, const MMNativeIsoCacheRequest *, MMNativeIsoCachePrepareResult,
                                     const MMNativeIsoCachePrepareFailure *);
void studio_iso_report_asset_error(void *, const char *path, int error);
void studio_iso_report_conversion_error(int error);
void studio_iso_report_memory_error(void);

#ifdef __cplusplus
}
#endif
#endif
