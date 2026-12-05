/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
#include "kauai_core.h"
#include "region.h"
#include "region_gdi.h"
ASSERTNAME

namespace
{
void *AllocateRegionData(void *, void *previous, MMU32, MMU32 bytes, int)
{
    void *data;
    return !previous && FAllocPv(&data, bytes, fmemNil, mprNormal) ? data : nullptr;
}

void ReleaseRegionData(void *, void *data, MMU32)
{
    FreePpv(&data);
}

const MMStorageAllocator regionDataAllocator{nullptr, AllocateRegionData, ReleaseRegionData};
}

CoreNative::RegionHandle Region::HrgnCreate(void)
{
    return static_cast<CoreNative::RegionHandle>(mm_gdi_region_create(&_region, &regionDataAllocator));
}

CoreNative::RegionHandle Region::HrgnEnsure(void)
{
    return static_cast<CoreNative::RegionHandle>(mm_gdi_region_ensure(&_nativeCache, &_region, &regionDataAllocator));
}
