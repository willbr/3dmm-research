/* Source catalogue policy converted from engine tagman.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_SOURCE_H
#define MM_ENGINE_SOURCE_H
#include "collections.h"
#include "filename_enum.h"
#include "filename_owned.h"
#include "resource_cache.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_SOURCE_LEGACY,
        MM_SOURCE_AVAILABLE,
        MM_SOURCE_DISABLED,
        MM_SOURCE_MISSING
    };
    typedef union MMSourcePath
    {
        MMFilenameOwned8 narrow;
        MMFilenameOwned16 wide;
    } MMSourcePath;
    typedef struct MMSourcePaths
    {
        MMSourcePath local, media;
    } MMSourcePaths;
    MMFilenameValue mm_source_path_view(MMSourcePath *, unsigned unit);
    typedef struct MMSourceRecord
    {
        MMI32 sid;
        int local_content; /* 0=no, 1=yes, 2=unknown */
        MMResourceManager *manager;
        MMSourcePaths *paths;
    } MMSourceRecord;
    typedef struct MMSourceCatalogue
    {
        MMCollectionStorage storage;
        unsigned path_unit;
        MMU32 count;
    } MMSourceCatalogue;
    typedef struct MMSourceBuildServices
    {
        const MMStorageAllocator *owner, *storage;
        MMI32 budget, type;
        const MMFilenameEnumHost *files;
        /* Explicit archive sets skip directory enumeration. False ends the set. */
        int (*explicit_archive)(void *, MMI32 sid, MMI32 type, MMU32 index, const MMFilenameValue *name);
        /* The filename is borrowed during the call. Open transfers one reference. */
        MMResourceCache *(*open)(void *, MMFilenameValue *name, MMI32 budget, int media);
    } MMSourceBuildServices;
    typedef struct MMSourceServices
    {
        void *context;
        /* A null output queries availability only. */
        int (*access)(void *, MMI32 sid, const MMFilenameValue *output);
        int (*build_local)(void *, MMI32 sid, const MMFilenameValue *local, int *exists);
        int (*archive_source)(void *, MMI32 sid);
        int (*content)(void *, const MMFilenameValue *local, int *exists);
        int (*find_media)(void *, MMI32 sid, const MMFilenameValue *media, int *changed);
        int (*retry)(void *, MMI32 sid);
        void (*moved_open_source)(void *); /* Optional legacy diagnostic, not a failure. */
    } MMSourceServices;
    /* Catalogue uniquely owns paths and managers. Path units 1 and 2 select the
     * filename profile. Zero selects explicitly mounted archives. Initialized
     * catalogues cannot move/copy. Path views borrow scratch for the duration
     * of each callback. Queries publish stored paths at legacy mutation points.
     * Callbacks may append other sources but, after acquisition, cannot invalidate
     * the active sid. Disposal callbacks cannot re-enter. Returned records/managers
     * are borrowed.
     * Disposal releases managers in forward order, then paths and array storage. */
    int mm_source_init(MMSourceCatalogue *, unsigned path_unit, const MMStorageAllocator *);
    int mm_source_dispose(MMSourceCatalogue *);
    int mm_source_at(const MMSourceCatalogue *, MMU32, MMSourceRecord *);
    /* Register an open archive in a mounted catalogue. Success retains one
     * cache reference. Failure leaves source and archive order unchanged. */
    int mm_source_mount_cache(MMSourceCatalogue *, MMI32 sid, MMResourceCache *);
    MMResourceManager *mm_source_registered_manager(const MMSourceCatalogue *, MMI32 sid);
    int mm_source_invalidate(MMSourceCatalogue *, MMI32 sid);
    /* Probe the same ordered, type-filtered directory used for manager builds.
     * Enumeration exhaustion retains the legacy distinction from setup failure. */
    int mm_source_probe_archives(const MMFilenameValue *directory, const MMFilenameEnumHost *, MMI32 type,
                                 int *exists);
    MMResourceManager *mm_source_manager(MMSourceCatalogue *, MMI32 sid, int local_only,
                                         const MMSourceServices *, const MMSourceBuildServices *);
    int mm_source_local_content(MMSourceCatalogue *, MMI32 sid, int *exists,
                                      const MMSourceServices *);
    int mm_source_local_path(MMSourceCatalogue *, MMI32 sid, const MMFilenameValue *output,
                             const MMSourceServices *);
    int mm_source_media_path(MMSourceCatalogue *, MMI32 sid, int ask, const MMFilenameValue *output,
                             const MMSourceServices *);
    /* Build the requested filename to determine its type before looking up the
     * source. Both leaf attempts use that type. A failed directory lookup leaves
     * the most recent filename in output. Two failed leaf attempts clear it. */
    int mm_source_find_file(MMSourceCatalogue *, MMI32 sid, int ask, const MMStringValue *leaf,
                            const MMFilenameValue *output, const MMFilenameCaseHost *, const MMSourceServices *);
#ifdef __cplusplus
}
#endif
#endif
