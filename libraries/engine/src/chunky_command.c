/* Command parsing adapted from the standalone Kauai Chomp tool.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/chunky_command.h"
#include "mm/file_owner.h"
#include "mm/filename_owned.h"
#include "mm/string_ops.h"
#include "mm/string_wire.h"

typedef union CommandFilename
{
    MMFilenameOwned8 narrow;
    MMFilenameOwned16 wide;
} CommandFilename;

static int build_path(const MMChunkyCommand *command, const MMFilenameValue *path, const char *argument)
{
    unsigned short text[MM_STRING_MAX + 2];
    MMStringValue input = {NULL, 0, NULL, NULL};
    input.buffer = text;
    input.unit = command->path_unit;
    return mm_string_from_ansi(&input, command->text, argument, mm_string_zero_length(argument, 1)) &&
           mm_filename_build(path, command->paths, &input, MM_FILENAME_NIL);
}

static int usage(const MMChunkyCommand *command, const char *message)
{
    command->report(command->context, message);
    command->report(command->context,
        "Usage:\n"
        "   chomp [/c] <srcTextFile> <dstChunkFile>  - compile chunky file\n"
        "   chomp /d <srcChunkFile> [<dstTextFile>]  - decompile chunky file\n\n");
    return 1;
}

static int valid_option(const MMChunkyCommand *command, const char *argument, int *compile)
{
    if (!argument[1] || argument[2])
        return 0;
    switch (argument[1])
    {
    case 'c': case 'C': *compile = 1; return 1;
    case 'd': case 'D': *compile = 0; return 1;
    case 'm': case 'M': return (command->options & MM_CHUNKY_COMMAND_MOVIE_OPTION) != 0;
    }
    return 0;
}

static int list_archive(const MMChunkyCommand *command, MMFilenameValue *source, MMFilenameValue *destination)
{
    MMChunkArchive *archive;
    MMChunkOwnerRead *reader;
    MMFileSink output;
    int listed, written, closed;

    archive = mm_chunk_archive_open_named(command->archive, source, 0, command->context, command->archive_issue);
    if (!archive)
        return usage(command, "Couldn't open source file as a chunky file\n\n");

    reader = mm_chunk_archive_reader(archive);
    mm_file_sink_init(&output, reader->payloads.files, command->output_prefix, command->output_prefix_size);
    if (destination &&
        (!mm_file_sink_create(&output, destination, MM_FILE_WRITE | MM_FILE_DENY_WRITE) || output.failed))
    {
        command->report(command->context, "Couldn't create destination file\n\n");
        listed = 0;
    }
    else
    {
        listed = command->list(command->context, reader, &output);
        if (output.file)
        {
            mm_block_file_flush(output.files, output.file);
            if (mm_block_file_error(output.files, output.file) != MM_FILE_ERROR_NONE)
                output.failed = 1;
        }
        if (output.failed)
            command->report(command->context, command->output_error);
    }
    written = !output.failed;
    mm_file_sink_set_file(&output, NULL);
    closed = mm_chunk_archive_close(archive) == MM_CHUNK_OK;
    return !(listed && written && closed);
}

int mm_chunky_command(int argc, char *const argv[], const MMChunkyCommand *command)
{
    CommandFilename src, dst;
    MMFilenameValue source, destination;
    int i, paths = 0, compile = 1;
    const char *argument;
    if (!command || !command->archive || !command->paths || (command->path_unit != 1 && command->path_unit != 2) ||
        !command->compile || !command->list || !command->report || !command->output_error)
        return 1;
    source = command->path_unit == 1 ? mm_filename_owned8_view(&src.narrow, NULL) :
                                      mm_filename_owned16_view(&src.wide, NULL);
    destination = command->path_unit == 1 ? mm_filename_owned8_view(&dst.narrow, NULL) :
                                           mm_filename_owned16_view(&dst.wide, NULL);
    mm_filename_owned_init(&source, NULL);
    mm_filename_owned_init(&destination, NULL);

    for (i = 1; i < argc; ++i)
    {
        argument = argv[i];
        if (argument[0] == '-' || (argument[0] == '/' && (command->options & MM_CHUNKY_COMMAND_SLASH)))
        {
            if (!valid_option(command, argument, &compile))
                return usage(command, "Bad command line option\n\n");
            continue;
        }
        if (paths == 2)
            return usage(command, "Too many files specified\n\n");
        if (!build_path(command, paths ? &destination : &source, argument))
            return usage(command, "Bad file name\n\n");
        ++paths;
    }

    if (!paths)
        return usage(command, "Missing source file name\n\n");
    if (!compile)
        return list_archive(command, &source, paths == 2 ? &destination : NULL);
    if (paths == 1)
        return usage(command, "Missing destination file name\n\n");
    return !command->compile(command->context, &source, &destination);
}
