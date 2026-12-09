/* Chunky archive assembly converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_CHUNKY_ASSEMBLY_H
#define MM_ENGINE_CHUNKY_ASSEMBLY_H

#include "bitmap_file.h"
#include "chunk_owner.h"
#include "chunky_source.h"
#include "picture_data.h"
#include "script_compile.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MMChunkyImportPath
{
    void *file;    /* Registered file-provider value. */
    void *picture; /* Filename for the native picture host. */
} MMChunkyImportPath;

typedef struct MMChunkyAssemblyHost
{
    void *context;
    const MMStorageAllocator *allocator;
    const MMPieceBlockFiles *payload_files;
    int trash_unused;
    MMU32 creator;
    void *archive_path_scratch; /* Borrowed filename workspace for the archive's file provider. */
    MMChunkOwnerFileIO subfile_io;

    MMU32 (*error_count)(void *);
    void (*error_detail)(void *, int error, const char *ascii);
    void (*error_limit)(void *);

    int (*pack_format)(void *, MMI32);
    MMBlockTransform pack;
    /* The script cursor shares the source position. The assembler selects the
     * dialect, syntax and terminator. The host supplies versions and diagnostics. */
    const MMScriptHost *script_host;
    MMScriptInput script_input;
    MMScriptCompileOptions script_options;
    /* Read the next path into host workspace. The returned views are borrowed
     * until the next path resolution and are null for an invalid path. */
    void *import_path_workspace;
    MMChunkyImportPath (*resolve_import_path)(void *, void *workspace);
    void (*import_path_error)(void *, int error, void *workspace);
    const MMBitmapImportHost *(*bitmap_host)(void *);
    const MMPictureImportHost *picture_host;
    void (*save_error)(void *, int missing_main);

    void (*subfile_issue)(void *, int issue);
} MMChunkyAssemblyHost;

/* Synchronous compiler session. The caller owns the root and its live reader.
 * Child archives use the parent's format, codec and named file services.
 * The payload, child archives and scratch lists are released on every exit. */
void mm_chunky_assemble(const MMChunkySource *, const MMChunkyAssemblyHost *, const MMChunkOwnerRead *root);

enum MMChunkyCompileIssue
{
    MM_CHUNKY_COMPILE_SOURCE_SETUP,
    MM_CHUNKY_COMPILE_DESTINATION_CREATE
};

typedef struct MMChunkyDestination
{
    void *owner; /* One owned reference, or null on create failure. */
    const MMChunkOwnerRead *reader; /* Borrowed from the owner. */
} MMChunkyDestination;

typedef struct MMChunkyCompileWorkspace
{
    MMChunkyInput input;
    void *root;
} MMChunkyCompileWorkspace;

typedef struct MMChunkyCompileHost
{
    MMChunkyAssemblyHost assembly;
    const MMStorageAllocator *lexer_allocator;
    unsigned unit_bytes;
    MMChunkyFormat format;
    MMChunkyFormats codes;
    void (*report)(void *, int error);
    int (*open_file)(void *, MMBlockFile *);
    void (*setup_error)(void *, int issue);
    MMChunkyDestination (*create_destination)(void *, void *path);
    void (*release_destination)(void *, void *owner);
    void (*delete_destination)(void *, void *path);
} MMChunkyCompileHost;

/* Compile a prepared stream synchronously. The workspace exposes the lexer
 * and root as borrowed views during callbacks. Source and destination
 * callbacks use assembly.context and may not re-enter the operation.
 * Return the owned destination on success. On assembly failure release it
 * before deleting the output. A setup or create failure does not delete it. */
void *mm_chunky_compile(MMChunkyCompileWorkspace *, const MMReadStream *, void *path, const MMChunkyCompileHost *);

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
