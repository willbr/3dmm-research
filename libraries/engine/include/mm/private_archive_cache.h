#ifndef MM_PRIVATE_ARCHIVE_CACHE_H
#define MM_PRIVATE_ARCHIVE_CACHE_H
#include "private_archive.h"
#include "resource_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Populate the source-dependent callbacks. Cache construction retains the
 * archive. Use the caller's handle provider when resource decoders require it. */
void mm_private_archive_cache_services(MMPrivateArchive *, const MMHandleServices *, MMResourceServices *);
MMResourceCache *mm_private_archive_cache_create(MMPrivateArchive *, MMI32 budget,
                                                 const MMResourceServices *,
                                                 const MMStorageAllocator *owner, const MMStorageAllocator *storage);
typedef struct MMNamedArchiveCacheServices
{
    const MMNamedArchiveServices *archives;
    const MMResourceServices *resources;
    const MMStorageAllocator *owner_allocator, *storage_allocator;
} MMNamedArchiveCacheServices;

typedef struct MMWorkingArchiveProvider
{
    MMChunkContext registry;
    MMChunkOwnerFileIO io;
    MMPrivateArchiveProfile archive_profile;
    MMResourceServices resource_profile;
    MMNamedArchiveServices archives;
    MMNamedArchiveCacheServices caches;
} MMWorkingArchiveProvider;
/* Initialize at a stable address before opening files. The provider owns the
 * working archive registry and copies the supplied profiles. File services and
 * callbacks' referenced storage outlive the provider and its archives/caches.
 * File services and the archive profile are required. IO, resource profile
 * and diagnostics may be NULL. Typed cache allocator and
 * diagnostic overrides come from resources->typed, when supplied. Release all
 * archives and caches before reinitializing the provider. */
const MMNamedArchiveCacheServices *mm_working_archive_init(MMWorkingArchiveProvider *, const MMBlockFileServices *,
                                                          const MMPrivateArchiveProfile *,
                                                          const MMChunkOwnerFileIO *,
                                                          const MMResourceServices *, void (*open_failed)(int));

/* Open a named working archive and transfer its lifetime to the cache.
 * An existing working archive is shared while each cache owns its own budget. */
MMResourceCache *mm_private_archive_open_named_cache(const MMNamedArchiveCacheServices *, void *name, int create,
                                                    MMI32 budget);
/* Open the selected forest chunk as a read-only archive. The archive retains
 * the decoded extent independently of the source cache. The file services
 * must match those used by the source cache. */
MMPrivateArchive *mm_private_archive_open_resource_forest(MMResourceCache *, MMU32 type, MMU32 number,
                                                         MMBlockTransform decode, void *decode_context,
                                                         const MMChunkOwnerFileIO *, const MMBlockFileServices *,
                                                         const MMPrivateArchiveProfile *);
/* Open a resource forest from the source's file provider and give it its own
 * typed cache with the working provider's archive and resource profiles. */
MMResourceCache *mm_working_archive_forest_cache(const MMNamedArchiveCacheServices *, MMResourceCache *,
                                                MMU32 type, MMU32 number, MMI32 budget);

typedef struct MMSharedArchiveCacheServices
{
    const MMNamedArchiveCacheServices *working;
    const MMResourceServices *legacy;
    const MMChunkContext *legacy_registry;
    const MMBlockFileServices *legacy_files;
    void (*extra_collision)(void *owner);
    void (*validate_legacy)(void *owner); /* Optional diagnostics before changing the open options. */
} MMSharedArchiveCacheServices;
/* Registered working archives take precedence over legacy owners. An open
 * legacy owner or a constrained file selects the live path. A legacy graph
 * uses legacy_files over the same registry as the working file provider.
 * A selected live path can fail independently of the availability of stored
 * reads. A successful result owns the archive backing the optional borrowed reader. */
MMResourceCache *mm_shared_archive_cache_open(const MMSharedArchiveCacheServices *, void *name, int prefer_working,
                                              MMI32 budget, int *selected, MMChunkOwnerRead **reader);

#ifdef __cplusplus
}
#endif
#endif
