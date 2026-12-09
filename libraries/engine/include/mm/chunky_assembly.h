/* Chunky archive assembly converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_CHUNKY_ASSEMBLY_H
#define MM_ENGINE_CHUNKY_ASSEMBLY_H

#include "chunk_storage.h"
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

    MMU32 (*error_count)(void *);
    void (*error_detail)(void *, int error, const char *ascii);
    void (*error_limit)(void *);

    /* Borrow the given archive's live index and names for immediate use. */
    void (*bind_writer)(void *archive, MMArchiveWriter *);

    int (*pack_format)(void *, MMI32);
    int (*finish_data)(void *, MMChunkRecordKey, int pack, int prepacked, MMPieceTable *payload);
    /* Collection, script, and import handlers consume their own body tokens. */
    void (*special_body)(void *, MMChunkRecordKey, int kind, int pack, const MMChunkySource *, MMPieceTable *payload);
    int (*finish_archive)(void *);

    /* Create returns an owned archive without changing the active archive.
     * Activate selects the archive used by the body and save callbacks. */
    void *(*create_subfile)(void *);
    void (*activate)(void *, void *archive);
    void (*release)(void *, void *archive);
    int (*finish_subfile)(void *, void *parent, MMChunkRecordKey, int pack);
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
