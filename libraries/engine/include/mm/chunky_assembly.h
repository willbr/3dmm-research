/* Chunky archive assembly converted from Kauai chcm.cpp by ShonK.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_CHUNKY_ASSEMBLY_H
#define MM_ENGINE_CHUNKY_ASSEMBLY_H

#include "bitmap_file.h"
#include "chunk_owner.h"
#include "chunky_source.h"
#include "codec_registry.h"
#include "file_text.h"
#include "filename_path.h"
#include "picture_data.h"
#include "script_compile.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_CHUNKY_COMPILER_CREATOR = 0x43484d50UL }; /* CHMP */

typedef struct MMChunkyImportPath
{
    void *file;   /* Registered file-provider value. */
    void *native; /* Filename for legacy picture acquisition. */
    const MMStringValue *display_path; /* Optional import error path in compiler units. */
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
     * dialect, syntax and terminator. The host supplies versions and can
     * receive raw script errors when calling the assembler directly. */
    const MMScriptHost *script_host;
    MMScriptInput script_input;
    MMScriptCompileOptions script_options;
    /* Read and resolve a path on the shared source cursor. The returned views
     * are borrowed until the next path resolution. */
    void *import_path_context;
    MMChunkyImportPath (*resolve_import_path)(void *import_path_context);
    void (*import_path_error)(void *, int error, void *native_filename);
    const MMBitmapImportHost *(*bitmap_host)(void *);
    const MMBitmapImportDiagnostics *bitmap_diagnostics; /* Standalone compiler only. */
    const MMPictureImportHost *picture_host;
    const MMPictureImportHost *registered_picture_host; /* Optional standalone binding using path.file. */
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
    MM_CHUNKY_COMPILE_DESTINATION_CREATE,
    MM_CHUNKY_COMPILE_SOURCE_OPEN,
    MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE
};

typedef struct MMChunkyDestination
{
    void *owner; /* One owned reference, or null on create failure. */
    const MMChunkOwnerRead *reader; /* Borrowed from the owner. */
} MMChunkyDestination;

typedef struct MMChunkyCompileWorkspace
{
    MMChunkyInput input;
    void *root; /* Borrowed host-created owner during generic compilation. */
    const MMChunkOwnerRead *reader; /* Borrowed during assembly. */
    const MMBlockFileView *source_file; /* Borrowed during a file compile. */
} MMChunkyCompileWorkspace;

typedef struct MMChunkyCompileDiagnostics
{
    MMStringValue source_name; /* Borrowed native counted name for diagnostics before #line. */
    MMU32 *error_count; /* Caller-initialized and retained across compile calls. */
    void *context;
    /* The terminated line uses the compiler's native width and lasts for this call. */
    void (*write_line)(void *, const void *);
} MMChunkyCompileDiagnostics;

typedef struct MMChunkyCompileHost
{
    MMChunkyAssemblyHost assembly;
    const MMStorageAllocator *lexer_allocator; /* Host-created destinations. */
    unsigned unit_bytes;
    MMChunkyFormat format;
    MMChunkyFormats codes;
    void (*report)(void *, int error);
    /* Resolve already parsed text using the supplied provider workspace.
     * Text is borrowed for the call. The returned views last until the next
     * resolution. A zero separator preserves the authored units. */
    unsigned import_separator;
    void *import_filename_workspace;
    MMChunkyImportPath (*resolve_import_filename)(void *workspace, const MMLexText *);
    void (*setup_error)(void *, int issue);
    MMChunkyDestination (*create_destination)(void *, void *path);
    void (*release_destination)(void *, void *owner);
    void (*delete_destination)(void *, void *path);
    /* Optional C89 diagnostics replace report and the assembly diagnostic
     * callbacks. setup_error still receives unexpected translation sizes. */
    const MMChunkyCompileDiagnostics *diagnostics;
} MMChunkyCompileHost;

/* Compile a prepared stream synchronously. The workspace exposes the lexer,
 * root and reader as borrowed views during callbacks. The line sink uses
 * diagnostics->context. Destination and legacy diagnostic callbacks use
 * assembly.context. Callbacks may not re-enter.
 * Return the owned destination on success. On assembly failure release it
 * before deleting the output. A setup or create failure does not delete it. */
void *mm_chunky_compile(MMChunkyCompileWorkspace *, const MMReadStream *, void *path, const MMChunkyCompileHost *);

/* Open a registered source path with the payload file provider and infer
 * its text encoding. The driver releases the original or translated source
 * on every exit. Short sources release the file before destination creation.
 * The destination follows the same ownership rules as mm_chunky_compile. */
void *mm_chunky_compile_file(MMChunkyCompileWorkspace *, void *source_path, void *destination_path,
                            const MMFileTextConverter *, const MMChunkyCompileHost *);

typedef struct MMChunkyArchiveOutput
{
    const MMChunkArchiveProfile *profile;
    const MMFilenamePathHost *paths;
    void (*issue)(void *, int);
    MMCodecIssue codec_issue;
} MMChunkyArchiveOutput;

/* Compile a registered source into a C-owned archive using native paths.
 * Translation, lexer and assembly scratch use the C heap. Payloads use the
 * registered file services. Each compile starts with KCD2 and accepts the
 * built-in formats. The driver creates, closes and removes failed
 * output through the supplied archive and filename providers. Callbacks can
 * inspect workspace->reader during assembly.
 * Success requires both compilation and closing the output. */
int mm_chunky_compile_archive_file(MMChunkyCompileWorkspace *, MMFilenameValue *source, MMFilenameValue *destination,
                                  const MMFileTextConverter *, const MMChunkyCompileHost *,
                                  const MMChunkyArchiveOutput *);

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
