/* Chunky archive assembly converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_CHUNKY_ASSEMBLY_H
#define MM_ENGINE_CHUNKY_ASSEMBLY_H

#include "bitmap_file.h"
#include "chunk_owner.h"
#include "chunky_source.h"
#include "script_compile.h"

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
    /* The script cursor shares the source position. The assembler selects the
     * dialect, syntax and terminator. The host supplies versions and diagnostics. */
    const MMScriptHost *script_host;
    MMScriptInput script_input;
    MMScriptCompileOptions script_options;
    /* Read the next path into host workspace and return its registered file
     * provider value, borrowed until the next path resolution. */
    void *import_path_workspace;
    void *(*resolve_import_path)(void *, void *workspace);
    void (*import_path_error)(void *, int error, void *workspace);
    const MMBitmapImportHost *(*bitmap_host)(void *);
    /* The native metafile handler consumes its own body tokens. */
    void (*metafile_body)(void *, MMChunkRecordKey, int pack);
    void (*save_error)(void *, int missing_main);

    /* Create returns an owned archive without changing the active archive.
     * Activate selects the archive used by the native metafile callback. */
    void *(*create_subfile)(void *);
    void (*activate)(void *, void *archive);
    void (*release)(void *, void *archive);
} MMChunkyAssemblyHost;

/* Synchronous compiler session. The caller owns the root on entry and return.
 * The payload, child archives and scratch lists are released on every exit. */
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
