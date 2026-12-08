#ifndef KAUAI_RESOURCE_ARCHIVE_HOST_H
#define KAUAI_RESOURCE_ARCHIVE_HOST_H

#include "mm/types.h"

struct MMNamedArchiveCacheServices;
struct MMNativeArchiveCacheProfile;
struct MMResourceCache;
struct MMResourceServices;
class Filename;

namespace Chunky
{
class ChunkyFile;
MMResourceCache *NewTypedLiveCache(ChunkyFile *, MMI32 budget);
MMResourceCache *OpenWorkingResourceCache(Filename *, bool create, int budget = 0);
MMResourceCache *OpenForestResourceCache(MMResourceCache *, MMU32 type, MMU32 number);
const MMNamedArchiveCacheServices *KauaiWorkingResourceServices();

const MMNativeArchiveCacheProfile *KauaiSourceArchiveCacheProfile();
MMResourceServices NativeSourceCacheServices();
}

#endif
