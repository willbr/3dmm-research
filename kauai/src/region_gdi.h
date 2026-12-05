/* Licensed under the MIT License. */
#ifndef KAUAI_REGION_GDI_H
#define KAUAI_REGION_GDI_H
#include "mm/region.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Create an independent HRGN owned by the caller. The allocator serves only
 * the temporary native rectangle list. A null allocator uses the C heap. */
void *mm_gdi_region_create(const MMRegion *, const MMStorageAllocator *);
/* Borrow the cached HRGN. A failed translation rebuilds from the geometry,
 * and a failed creation leaves the cache empty for retry or bounds fallback. */
void *mm_gdi_region_ensure(MMRegionNativeCache *, const MMRegion *, const MMStorageAllocator *);

#ifdef __cplusplus
}
#endif
#endif
