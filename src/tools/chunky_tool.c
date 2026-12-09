/* Standalone Chomp command and diagnostics adapted from Kauai.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "error_codes.h"
#include "mm/chunk_container.h"
#include "mm/chunky_command.h"
#include "mm/codec_registry.h"
#include "mm/error_stack.h"
#include "mm/masked_bitmap.h"
#include "mm/memory.h"
#include "mm/native_archive_file.h"
#include "mm/native_chunky_compile.h"
#include "mm/native_chunky_listing.h"
#include "mm/native_diagnostics.h"
#include "mm/native_named_file.h"
#include "mm/native_text.h"
#ifdef MM_CHOMP_GDI
#include "picture_gdi.h"
#endif
#include <stdio.h>
#include <wchar.h>

#ifdef MM_MOVIE_CHOMP
enum { MOVIE_CHOMP = 1 };
#else
enum { MOVIE_CHOMP = 0 };
#endif

typedef struct CommandFiles
{
    MMNativeRuntime *runtime;
    MMNativeFileService service;
} CommandFiles;

static void debug_warning(const char *file, int line, const char *message)
{
#ifdef DEBUG
    if (!MOVIE_CHOMP)
        fprintf(stderr, "%s(%d) : warning: %s\n", file, line, message);
#else
    (void)file;
    (void)line;
    (void)message;
#endif
}

static void debug_assertion(const char *file, int line, const char *message)
{
#ifdef DEBUG
    if (MOVIE_CHOMP)
        mm_native_diagnostics_record_assertion(message);
    else
        fprintf(stderr, "An assert occurred: \n   Message: %s\n   File: %s\n   Line: %d\n", message, file, line);
#else
    (void)file;
    (void)line;
    (void)message;
#endif
}

#define WARN(message) debug_warning(__FILE__, __LINE__, message)
#define ASSERTION(message) debug_assertion(__FILE__, __LINE__, message)

#ifdef DEBUG
static void print_error(void *context, MMI32 code, const char *file, MMI32 line)
{
    (void)context;
    fprintf(stderr, "%s(%ld) : warning: Error %ld\n", file, (long)line, (long)code);
}

static void report_overflow(void *context)
{
    (void)context;
    WARN("Warning: error code stack has filled");
}
#endif

static void debug_error(const char *file, int line, MMI32 code)
{
#ifdef DEBUG
    static MMErrorStackDebug errors;
    static const MMErrorStackHost host = {NULL, NULL, NULL, print_error, report_overflow, NULL, NULL};
    const MMErrorStackView view = mm_error_stack_debug_view(&errors);
    if (!MOVIE_CHOMP)
        mm_error_stack_push(&view, &host, code, file, line);
#else
    (void)file;
    (void)line;
    (void)code;
#endif
}

#define ERROR_CODE(code) debug_error(__FILE__, __LINE__, code)

static void report_codec(int issue)
{
    switch (issue)
    {
    case MM_CODEC_BAD_COMPRESSED_DATA: ASSERTION("bad compressed data"); break;
    case MM_CODEC_LINK_MEMORY: WARN("failed to allocate memory for links"); break;
    case MM_CODEC_WRONG_SIZE: ASSERTION("codec produced wrong size"); break;
    case MM_CODEC_HANDLE_WRONG_SIZE: ASSERTION("why is the final size larger?"); break;
    case MM_CODEC_HANDLE_SHRINK: ASSERTION("HQ shrink failed"); break;
    }
}

static void report_archive(void *context, int issue)
{
    (void)context;
    if (issue == MM_CONTAINER_ALREADY_OPEN)
        ASSERTION("trying to create an open file");
    else if (issue == MM_CONTAINER_INITIAL_OPTIONS)
        ASSERTION("initial container options failed");
    else
        ERROR_CODE(issue == MM_CONTAINER_OPEN_FAILED ? ercCflOpen : ercCflCreate);
}

static void report_storage(void *context, int issue)
{
    (void)context;
    switch (issue)
    {
    case MM_EDIT_LOW_MEMORY: WARN("memory failure in ChunkyFile::Delete - adjusting ref counts"); break;
    case MM_EDIT_CYCLE_RISK: WARN("Performing this adoption may cause a cycle"); break;
    case MM_EDIT_INDEX_OPERATION: ASSERTION("invalid chunk table mutation"); break;
    case MM_CHUNK_OWNER_FREE_RANGE: ASSERTION("bad free range"); break;
    case MM_CHUNK_OWNER_MAP_PRESENT: ASSERTION("free map already exists"); break;
    case MM_CHUNK_OWNER_EXTENT_LIMIT: ASSERTION("Requested FileLocation too big"); break;
    case MM_CHUNK_OWNER_MAP_UNREAD: ASSERTION("free map not read yet"); break;
    case MM_CHUNK_OWNER_TABLE_DISPOSAL: ASSERTION("invalid chunk table disposal"); break;
    default: ASSERTION("invalid chunk deletion reference"); break;
    }
}

static void report_file(void *context, int issue)
{
    (void)context;
    if (issue == MM_FILE_ISSUE_GENERAL)
        ERROR_CODE(ercFileGeneral);
    else if (issue == MM_FILE_ISSUE_PERMISSION)
        ERROR_CODE(ercFilePerm);
    else if (issue == MM_FILE_ISSUE_DELETE)
        WARN("Deleting temp file failed");
}

static void report_file_operation(void *context, int issue)
{
    (void)context;
    switch (issue)
    {
    case MM_FILE_OP_OPEN: ERROR_CODE(ercFileOpen); break;
    case MM_FILE_OP_CREATE: ERROR_CODE(ercFileCreate); break;
    case MM_FILE_OP_SWAP: ERROR_CODE(ercFileSwapNames); break;
    case MM_FILE_OP_RENAME: ERROR_CODE(ercFileRename); break;
    }
}

static void report_path(void *context, const MMFilenameValue *path, int issue)
{
    (void)context;
    (void)path;
    switch (issue)
    {
    case MM_FILENAME_GENERAL: ERROR_CODE(ercFniGeneral); break;
    case MM_FILENAME_DELETE: ERROR_CODE(ercFniDelete); break;
    case MM_FILENAME_RENAME: ERROR_CODE(ercFniRename); break;
    case MM_FILENAME_MISMATCH: ERROR_CODE(ercFniMismatch); break;
    case MM_FILENAME_HIDDEN: ERROR_CODE(ercFniHidden); break;
    case MM_FILENAME_DIR_CREATE: ERROR_CODE(ercFniDirCreate); break;
    }
}

static void path_failed(void *context)
{
    (void)context;
    ERROR_CODE(ercFniGeneral);
}

static void file_allocation_failed(void)
{
    ERROR_CODE(ercOomNew);
}

static void assert_file(void *context, int issue)
{
    (void)context;
    switch (issue)
    {
    case MM_FILE_CHECK_WRITE: ASSERTION("can't write to read only file"); break;
    case MM_FILE_CHECK_CREATE: ASSERTION("can't create an open file"); break;
    case MM_FILE_CHECK_EOF: ASSERTION("read past EOF"); break;
    }
}

static void assert_file_operation(void *context, int issue)
{
    (void)context;
    switch (issue)
    {
    case MM_FILE_OP_TEMP_OPEN: ASSERTION("can't open a file as temp"); break;
    case MM_FILE_OP_CREATE_OPEN: ASSERTION("trying to create an open file"); break;
    case MM_FILE_OP_SWAP_SELF: ASSERTION("Why are you calling FSwapNames on the same file?"); break;
    case MM_FILE_OP_SWAP_DIRECTORY: ASSERTION("trying to change directories with FSwapNames"); break;
    case MM_FILE_OP_RENAME_DIRECTORY: ASSERTION("trying to change directories with FRename"); break;
    case MM_FILE_OP_RECOVERY: ASSERTION("rename failure"); break;
    case MM_FILE_OP_RETAIN_NONPOSITIVE: ASSERTION("reference count not positive"); break;
    }
}

static void report_read_failure(void)
{
    WARN("read failed in fetch");
}

static void report_save_failure(void *context, int missing_main)
{
    (void)context;
    if (missing_main)
        ASSERTION("can't save a ChunkyFile that has no file attached!");
    else
        ERROR_CODE(ercCflSave);
}

static void report_setup_error(void *context, int issue)
{
    (void)context;
    if (issue == MM_CHUNKY_COMPILE_SOURCE_TRANSLATION_SIZE)
        ASSERTION("why did CchTranslateRgb fail?");
}

static void report_bitmap(void *context, int reason)
{
    static const char *const messages[] = {
        "bad bitmap file", "not an 8-bit bitmap", "bad compression type or bitmap file is wrong length",
        "Empty bitmap rectangle", "Bitmap data wrong size", "palette is wrong size", "compressed bitmap is bad"
    };
    (void)context;
    if (reason >= 0 && (unsigned)reason < sizeof(messages) / sizeof(*messages))
        WARN(messages[reason]);
}

static void report_mask(void *context, int reason)
{
    (void)context;
    if (reason == MM_MASKED_EMPTY)
        WARN("Empty source bitmap for MaskedBitmapMBMP");
    else
        ASSERTION("Wrong sized block");
}

static void bad_bitmap(void *context)
{
    (void)context;
    ERROR_CODE(ercMbmpCantOpenBitmap);
}

static void bitmap_memory_limit(void *context, MMU32 bytes, int resizing)
{
    (void)context;
    (void)bytes;
    ASSERTION(resizing ? "who's resizing a humongous block?" : "who's allocating a humongous block?");
}

static void bitmap_memory_failed(void *context, int resizing)
{
    (void)context;
    (void)resizing;
    ERROR_CODE(ercOomPv);
}

#ifndef MM_CHOMP_GDI
static void *unsupported_picture(void *context, void *filename, MMPixelRect *bounds)
{
    (void)context;
    (void)filename;
    (void)bounds;
    ERROR_CODE(ercGfxCantDraw);
    return NULL;
}
#endif

static void report_listing(MMChunkyDecompileIssue issue)
{
    if (issue == MM_CHUNKY_DECOMPILE_NAME)
    {
        ERROR_CODE(ercStnRead);
        WARN("bad String data");
    }
    else if (!MOVIE_CHOMP && issue == MM_CHUNKY_DECOMPILE_COLLECTION)
        WARN("file corrupt or not the requested collection");
}

static int decode_handle(void *context, void **handle)
{
    (void)context;
    return mm_codec_builtin_handle(mm_chunk_handle_services(), handle, 0, report_codec);
}

static MMU32 file_clock(void *context)
{
    const CommandFiles *files = context;
    MMU32 ticks = 0;
    mm_native_runtime_ticks(files->runtime, &ticks, NULL, NULL);
    return ticks;
}

static MMI32 temp_type(void *context)
{
    (void)context;
    return 0x544d50L; /* TMP */
}

static void report_command(void *context, const char *message)
{
    (void)context;
    fputs(message, stderr);
}

static void write_compile_line(void *context, const void *line)
{
    (void)context;
#if defined(_WIN32) && defined(UNICODE)
    fwprintf(stderr, L"%ls\n", (const wchar_t *)line);
#else
    fprintf(stderr, "%s\n", (const char *)line);
#endif
}

static int compile_file(void *context, MMFilenameValue *source, MMFilenameValue *destination)
{
    return mm_native_chunky_compile(source, destination, context);
}

static int list_archive(void *context, MMChunkOwnerRead *reader, MMFileSink *sink)
{
    const MMNativeChunkyCompileHost *host = context;
    const MMChunkArchiveProfile *archive = host->output->profile;
    const MMPrivateArchiveProfile text = mm_native_archive_platform_profile(
        0, sizeof(MMNativePathChar) == 2, archive->expanded, archive->index.trash_unused);
    MMNativeListingOutput output;
    output.file = sink;
    output.stream = stdout;
    output.diagnostics = stderr;
    output.issue = report_listing;
    return MOVIE_CHOMP ? mm_native_movie_list(reader, &text, &output) : mm_native_chunky_list(reader, &text, &output);
}

int main(int argc, char **argv)
{
    MMBitmapImportDiagnostics bitmap = {NULL, report_bitmap, bad_bitmap, report_mask, NULL};
    MMMemoryHost bitmap_memory = {0};
    static const MMNativeNamedFileDiagnostics file_diagnostics = {
        report_file, NULL, NULL, assert_file,
#ifdef DEBUG
        1
#else
        0
#endif
    };
    static const unsigned short unicode_prefix = 0xfeff;
    CommandFiles files;
    MMFileRegistry registry;
    MMFileOpsHost operations = {0};
    MMFilenameNamingState sequence = {0};
    MMNativeFilename temp;
    MMFilenameValue directory = mm_native_filename_view(&temp);
    MMNativeFileNames names = {0};
    MMFilenamePathHost paths = mm_native_filename_path_host();
    MMPrivateArchiveProfile profile;
    MMChunkPayloadServices payloads = {0};
    MMChunkArchiveProfile archive;
    MMChunkyArchiveOutput output;
    MMNativeChunkyCompileHost compile = {0};
    MMChunkyCommand command = {0};
    MMRegisteredFile *remaining;
#ifdef MM_CHOMP_GDI
    MMPictureImportHost picture;
#else
    static const MMPictureImportHost picture = {NULL, 0, unsupported_picture, NULL, NULL, NULL};
#endif
    const int wide = sizeof(MMNativePathChar) == 2;
#ifdef DEBUG
    const int debug = 1;
#else
    const int debug = 0;
#endif
#ifdef CHUNK_BIG_INDEX
    const int expanded = 1;
#else
    const int expanded = 0;
#endif
    int result;

    if (!MOVIE_CHOMP)
    {
        fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (%s%s)\n", wide ? "Unicode" : "Ansi", debug ? "; Debug" : "");
        fputs("Copyright (C) Microsoft Corp 1995. All rights reserved.\n\n", stderr);
    }
    files.runtime = mm_native_runtime_create(NULL);
    if (!files.runtime || !mm_native_file_registry_init(&registry, NULL))
    {
        if (files.runtime)
            mm_native_runtime_destroy(files.runtime);
        fputs("Couldn't initialize file services\n", stderr);
        return 1;
    }
    mm_filename_owned_init(&directory, NULL);
    paths.issue = report_path;
    paths.value.failed = path_failed;
    names.naming.path = paths;
    names.naming.path.context = &files;
    names.naming.clock = file_clock;
    names.state = &sequence;
    names.temp_directory = &directory;
    names.temp_type = temp_type;
    operations.registry = &registry;
    operations.issue = report_file_operation;
    operations.assertion = debug ? assert_file_operation : NULL;
    mm_native_file_bind_names(&operations, &names);
    payloads.files = mm_native_file_service_init(&files.service, &operations, &file_diagnostics, file_allocation_failed);
    payloads.handles = mm_chunk_handle_services();
    payloads.decode = decode_handle;
    profile = mm_native_archive_platform_profile(0, wide, expanded, debug);
    archive = mm_native_chunk_archive_profile(&payloads, profile.encoding, expanded, debug);
    archive.io.issue = report_storage;
    output.profile = &archive;
    output.paths = &paths;
    output.issue = report_archive;
    output.codec_issue = report_codec;
    compile.output = &output;
    compile.write_line = write_compile_line;
    compile.setup_error = report_setup_error;
    compile.read_failed = report_read_failure;
    compile.save_error = report_save_failure;
    bitmap_memory.too_large = bitmap_memory_limit;
    bitmap_memory.failed = bitmap_memory_failed;
    bitmap.memory = &bitmap_memory;
    compile.bitmap = &bitmap;
#ifdef MM_CHOMP_GDI
    picture = mm_gdi_metafile_import_host(payloads.files);
    compile.include_search = 1;
#endif
    compile.picture = &picture;
    command.context = &compile;
    command.archive = &archive;
    command.paths = &paths;
    command.text = mm_native_text_host();
    command.path_unit = sizeof(MMNativePathChar);
    command.compile = compile_file;
    command.list = list_archive;
    command.report = report_command;
    command.archive_issue = report_archive;
    command.output_error = MOVIE_CHOMP ? "Couldn't write movie listing\n" : "Couldn't write chunky listing\n";
#ifdef _WIN32
    command.options = MM_CHUNKY_COMMAND_SLASH;
#endif
    if (MOVIE_CHOMP)
        command.options = MM_CHUNKY_COMMAND_SLASH | MM_CHUNKY_COMMAND_MOVIE_OPTION;
    else if (wide)
    {
        command.output_prefix = &unicode_prefix;
        command.output_prefix_size = sizeof(unicode_prefix);
    }
    result = mm_chunky_command(argc, argv, &command);
    mm_file_ops_shutdown(&files.service.operations);
    while ((remaining = mm_file_registry_first(&registry)) != NULL)
        mm_native_named_file_delete(remaining);
    mm_native_file_registry_dispose(&registry);
    mm_native_runtime_destroy(files.runtime);
    return result;
}
