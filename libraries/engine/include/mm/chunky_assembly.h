/* Chunky archive assembly converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_CHUNKY_ASSEMBLY_H
#define MM_ENGINE_CHUNKY_ASSEMBLY_H

#include "chunk_owner.h"
#include "chunky_source.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMChunkyAssemblyHost
{
    void *context;
    const MMStorageAllocator *allocator;
    const MMPieceBlockFiles *payload_files;
    int trash_unused;
    MMU32 creator;
    void *save_scratch; /* Borrowed filename workspace for the archive's file provider. */

    MMU32 (*error_count)(void *);
    void (*error_detail)(void *, int error, const char *ascii);
    void (*error_limit)(void *);

    /* Borrow the given archive's owner and live services until release. */
    const MMChunkOwnerRead *(*archive_reader)(void *archive);

    int (*pack_format)(void *, MMI32);
    MMBlockTransform pack;
    /* Collection, script, and import handlers consume their own body tokens. */
    void (*special_body)(void *, MMChunkRecordKey, int kind, int pack, const MMChunkySource *, MMPieceTable *payload);
    void (*save_error)(void *, int missing_main);

    /* Create returns an owned archive without changing the active archive.
     * Activate selects the archive used by the special body callback. */
    void *(*create_subfile)(void *);
    void (*activate)(void *, void *archive);
    void (*release)(void *, void *archive);
} MMChunkyAssemblyHost;

/* Synchronous compiler session. The caller owns the root on entry and return.
 * The payload, child archives and scratch lists are released on every exit.
 * Body callbacks borrow the source and piece table for their call only. */
void mm_chunky_assemble(const MMChunkySource *, const MMChunkyAssemblyHost *, void *root);

typedef struct MMChunkyForestHost
{
    void *context;
    /* Archive iteration order; zero means end of entries. */
    int (*entry)(void *, MMU32 index, MMChunkRecordKey *, MMU32 *references);
    /* Measure or write one tree. The host selects the operation. */
    int (*tree)(void *, MMChunkRecordKey, MMU32 offset, MMU32 *bytes);
} MMChunkyForestHost;

/* Visit unreferenced roots in archive order, bounding the total extent. */
int mm_chunky_write_roots(const MMChunkyForestHost *, MMU32 offset, MMU32 *bytes);

#ifdef __cplusplus
}
#endif
#endif
