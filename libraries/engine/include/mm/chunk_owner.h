/* Container ownership converted from Kauai chunk.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_CHUNK_OWNER_H
#define MM_ENGINE_CHUNK_OWNER_H
#include "chunk_container.h"
#include "chunk_save.h"
#include "chunk_storage.h"
#include "chunk_table.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMChunkOwner
    {
        MMChunkReopenState files;
        MMChunkRuntime runtime;
        MMU32 map_offset, map_bytes;
        int marked, add_to_extra, read_from_extra, expanded_runtime;
    } MMChunkOwner;
    /* Unique owning record: initialize before use, never copy or move it. Files/index
     * own references and maps/runtime own C storage. Host primitives may update this
     * live record synchronously; there is no second native copy. Expanded indexes
     * omit compact runtime initialization/disposal. Reopen preserves flags and the
     * last-read deferred-map offsets even on rollback, as in legacy behavior. */
    int mm_chunk_owner_init(MMChunkOwner *, const MMStorageAllocator *, int expanded_runtime);
    int mm_chunk_owner_dispose(MMChunkOwner *, const MMChunkDisposal *);
    int mm_chunk_owner_reopen(MMChunkOwner *, const MMChunkReopenServices *);
    int mm_chunk_owner_options(MMChunkOwner *, const MMChunkOptionServices *, MMU32 flags,
                                     MMU32 mask);
    /* Synchronous save transaction view: aliases existing references without
     * retaining them or creating another independent owner. Publish through the
     * save callback before replaced references are released; do not dispose both
     * this view and the owner as separate owners. */
    MMChunkSaveState mm_chunk_owner_save_state(const MMChunkOwner *);
    /* Save publication changes only file/map/end/invalid/add/unread state. Index,
     * mark/read flags, deferred offsets and runtime caches remain unchanged. */
    void mm_chunk_owner_publish_save(MMChunkOwner *, const MMChunkSaveState *);
    MMChunkStoragePolicy mm_chunk_owner_storage_policy(const MMChunkOwner *, MMU32 max_bytes);

    enum
    {
        MM_CHUNK_OWNER_MAP_PRESENT = MM_EDIT_INDEX_OPERATION + 1,
        MM_CHUNK_OWNER_FREE_RANGE,
        MM_CHUNK_OWNER_EXTENT_LIMIT,
        MM_CHUNK_OWNER_MAP_UNREAD,
        MM_CHUNK_OWNER_TABLE_DISPOSAL
    };
    typedef struct MMChunkOwnerFileIO
    {
        void *context;
        void (*trace)(void *, int kind, const MMChunkEntry *); /* Optional. */
        void (*issue)(void *, int kind); /* Optional storage or edit diagnostic. */
        const MMStorageAllocator *copy_allocator; /* Optional transfer scratch. */
    } MMChunkOwnerFileIO;
    typedef struct MMChunkOwnerStorage
    {
        MMChunkOwner *owner;
        const MMStorageAllocator *allocator;
        const MMBlockFileServices *block_files;
        MMChunkOwnerFileIO io;
        MMChunkTableEditBinding edit;
        MMU32 max_bytes;
    } MMChunkOwnerStorage;
    /* Apply archive options to the current main file and load a pending free map
     * if the options enable writes. */
    int mm_chunk_owner_set_options(MMChunkOwnerStorage *, MMU32 flags, MMU32 mask);
    /* Bind once at a stable address to an initialized owner. Editing and
     * payload lookup require a live table.
     * Borrow the payload provider for scratch files and all backing file
     * references, including files staged by the save path. Saves require a
     * writer and relocating saves also need temporary flags. Trace and issue
     * are optional. Callbacks may not re-enter or modify the owner. */
    void mm_chunk_owner_bind_storage(MMChunkOwnerStorage *, MMChunkOwner *,
                                    const MMStorageAllocator *, MMU32 max_bytes, const MMChunkOwnerFileIO *,
                                    const MMBlockFileServices *);
    /* Load a live table on a new or detached owner with a main file. Publish
     * the table, logical end and deferred free-map extent together on success.
     * The table and scratch allocators may differ. */
    int mm_chunk_owner_read_index(MMChunkOwnerStorage *, const MMStorageAllocator *table_allocator,
                                 int trash_unused, MMU32 max_name_bytes, MMChunkLegacyName, void *name_context);
    /* Clear the legacy validation mark before checking the live graph. */
    int mm_chunk_owner_validate_index(MMChunkOwnerStorage *, MMU32 max_references);
    /* Attempt a pending free-map load once. Its status is advisory and the
     * unread bit clears even if the map cannot be read. */
    int mm_chunk_owner_read_free_map(MMChunkOwnerStorage *);
    int mm_chunk_owner_cache(MMChunkOwnerStorage *, MMU32 position, MMChunkLocation *);
    int mm_chunk_owner_fetch(MMChunkOwnerStorage *, MMU32 position, MMChunkLocation *);
    MMChunkEdit mm_chunk_owner_editor(MMChunkOwnerStorage *, MMU32 max_references, int scan_all_references);
    MMChunkAccess mm_chunk_owner_access(MMChunkOwnerStorage *);
    int mm_chunk_owner_locate(MMChunkOwnerStorage *, MMU32 type, MMU32 number, MMBlockFile *, int *packed);
    int mm_chunk_owner_read_name(MMChunkOwnerStorage *, MMU32 type, MMU32 number, MMU32 max_name_bytes,
                                 void *wire, MMU32 capacity, MMU32 *written);
    int mm_chunk_owner_write_name(MMChunkOwnerStorage *, MMU32 type, MMU32 number, MMU32 max_name_bytes,
                                  const void *wire, MMU32 bytes);

    typedef struct MMChunkWriteOptions
    {
        MMU32 max_references, system;
        int scan_all_references;
        void (*invalidate_number)(MMU32 *);
    } MMChunkWriteOptions;
    typedef struct MMChunkIndexOptions
    {
        const MMStorageAllocator *table_allocator;
        MMChunkLegacyName legacy_name;
        void (*validation_scope)(int entering); /* Optional diagnostic hook. */
        int trash_unused, restore_map_on_failure;
    } MMChunkIndexOptions;
    /* Borrow a stable storage binding and use its file provider for payloads.
     * Nonzero write.max_references enables a writer on the current table. */
    typedef struct MMChunkOwnerRead
    {
        MMChunkOwnerStorage *storage;
        MMChunkPayloadServices payloads;
        MMU32 max_name_bytes;
        MMChunkIndexOptions index;
        MMChunkWriteOptions write;
        const struct MMChunkLink *archive_link;
    } MMChunkOwnerRead;
    MMChunkOwnerRead mm_chunk_owner_reader(MMChunkOwnerStorage *, const MMChunkPayloadServices *, MMU32 max_name_bytes);
    int mm_chunk_reader_create_index(const MMChunkOwnerRead *);
    /* Create the index and registered backing file on a fresh owner. The
     * caller owns partial state on failure and applies the archive options. */
    int mm_chunk_reader_create_named(const MMChunkOwnerRead *, void *name, MMU32 options);
    /* Attach a registered file to a fresh owner and read and validate its index.
     * The caller owns partial state on failure and applies the archive options. */
    int mm_chunk_reader_open_named(const MMChunkOwnerRead *, void *name, MMU32 options);
    int mm_chunk_reader_read_index(const MMChunkOwnerRead *);
    int mm_chunk_reader_validate_index(const MMChunkOwnerRead *);
    /* Reload an attached archive, consulting physical write state if available.
     * Failure restores its graph, extents, and runtime cache. The index profile
     * selects whether failure also restores the old deferred free-map location. */
    int mm_chunk_reader_reopen(MMChunkOwnerRead *);
    /* MMChunkTitleIO callbacks for a borrowed MMChunkOwnerRead. */
    int mm_chunk_owner_title_read(void *, MMU32 type, MMU32 number, void *wire, MMU32 capacity, MMU32 *written);
    int mm_chunk_owner_title_write(void *, MMU32 type, MMU32 number, const void *wire, MMU32 bytes);
    MMArchiveWriter mm_chunk_owner_writer(const MMChunkOwnerRead *);
    /* Write an archive's unreferenced trees into a chunk in a separate archive.
     * The writer owns the extent and marks the parent chunk as a forest on success. */
    int mm_chunk_reader_write_subfile(const MMChunkOwnerRead *child, const MMChunkOwnerRead *parent,
                                     MMChunkRecordKey, MMBlockTransform pack, void *pack_context);

    typedef struct MMChunkArchive MMChunkArchive;
    typedef struct MMChunkArchiveProfile
    {
        int expanded;
        const MMStorageAllocator *allocator;
        MMChunkOwnerFileIO io;
        const MMChunkPayloadServices *payloads;
        MMU32 max_name_bytes;
        MMChunkIndexOptions index;
        MMChunkWriteOptions write;
    } MMChunkArchiveProfile;
    /* Allocate an empty owner and stable views. The caller attaches its file
     * and table using the owner services. The archive copies its options and
     * borrows their services. It releases its file and table on close. */
    MMChunkArchive *mm_chunk_archive_new(int expanded, const MMStorageAllocator *, const MMChunkOwnerFileIO *,
                                         const MMChunkPayloadServices *, MMU32 max_name_bytes,
                                         const MMChunkIndexOptions *, const MMChunkWriteOptions *);
    /* Create a writable registered file and return its C-owned archive.
     * Report MM_CONTAINER_* issues through the optional callback. */
    MMChunkArchive *mm_chunk_archive_create_named(const MMChunkArchiveProfile *, void *name, MMU32 options,
                                                  void *context, void (*issue)(void *, int));
    /* Open and validate a registered file for a C-owned caller. The archive
     * retains the file until close. Report MM_CONTAINER_* issues on failure. */
    MMChunkArchive *mm_chunk_archive_open_named(const MMChunkArchiveProfile *, void *name, MMU32 options,
                                                void *context, void (*issue)(void *, int));
    MMChunkOwnerRead *mm_chunk_archive_reader(MMChunkArchive *);
    int mm_chunk_archive_close(MMChunkArchive *);

    /* An omitted path or a match for the current main file keeps the current name.
     * Relocation uses the provider's named operations and caller's scratch name.
     * A direct save without a path needs neither. */
    int mm_chunk_owner_save(MMChunkOwnerStorage *, void *path, void *scratch, MMU32 creator, int system);
    /* Destination owns a fresh writable file and empty table of the same width.
     * A failed copy may leave partial output for its owner to discard. The source
     * is unchanged. Optional directory_failed reports failure after the payload
     * and rows have been copied and the source has been unpinned. */
    int mm_chunk_owner_save_copy(MMChunkOwnerStorage *source, MMChunkOwnerStorage *destination,
                                 MMU32 creator, int system, int *directory_failed);

    /* Return the highest backing file error. Reset only lowers levels. */
    MMI32 mm_chunk_owner_error(const MMChunkOwnerStorage *);
    void mm_chunk_owner_reset_error(const MMChunkOwnerStorage *, MMI32 level);
#ifdef __cplusplus
}
#endif
#endif
