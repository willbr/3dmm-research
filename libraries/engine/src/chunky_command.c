/* Command parsing adapted from the standalone Kauai Chomp tool.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/chunky_command.h"
#include "mm/file_owner.h"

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

static int list_archive(const MMChunkyCommand *command, int named_output)
{
    MMChunkArchive *archive;
    MMChunkOwnerRead *reader;
    MMFileSink output;
    int listed, written, closed;

    archive = mm_chunk_archive_open_named(command->archive, command->source, 0,
                                          command->context, command->archive_issue);
    if (!archive)
        return usage(command, "Couldn't open source file as a chunky file\n\n");

    reader = mm_chunk_archive_reader(archive);
    mm_file_sink_init(&output, reader->payloads.files, command->output_prefix, command->output_prefix_size);
    if (named_output &&
        (!mm_file_sink_create(&output, command->destination, MM_FILE_WRITE | MM_FILE_DENY_WRITE) || output.failed))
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
    int i, paths = 0, compile = 1;
    const char *argument;
    if (!command || !command->archive || !command->source || !command->destination ||
        !command->build_path || !command->compile || !command->list || !command->report || !command->output_error)
        return 1;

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
        if (!command->build_path(command->context, paths ? command->destination : command->source, argument))
            return usage(command, "Bad file name\n\n");
        ++paths;
    }

    if (!paths)
        return usage(command, "Missing source file name\n\n");
    if (!compile)
        return list_archive(command, paths == 2);
    if (paths == 1)
        return usage(command, "Missing destination file name\n\n");
    return !command->compile(command->context, command->source, command->destination);
}
