/* Licensed under the MIT License. */
#include "movie_zip.h"
#include "mm/native_files.h"
#include <SDL3/SDL.h>
#include <string.h>

void marcus_zip_close_file(MarcusZipFile *file)
{
    marcus_zip_catalog_clear(&file->catalog);
    mm_zip_close(file->zip);
    mm_native_input_close(&file->input);
    memset(file, 0, sizeof(*file));
}

const char *marcus_zip_open_file(MarcusZipFile *file, const char *path, int (*cancelled)(void *), void *context)
{
    char signature[4] = {0};
    const MMWide start = {0, 0}, signature_length = {sizeof(signature), 0};
    const char *error = NULL;
    if (!mm_native_input_open(&file->input, path))
        return "Cannot open the movie or ZIP file.";
    if (!mm_native_input_range(&file->input, start, file->input.length, &file->range) ||
        (mm_wide_compare(file->range.length, signature_length) >= 0 &&
         !mm_native_input_read_at(&file->range, start, signature, sizeof(signature))))
        error = "Cannot read the movie or ZIP file.";
    else if (marcus_zip_signature(path, signature))
    {
        if (mm_zip_open_range(&file->range, &file->zip) != MM_ZIP_OK)
            error = "Invalid ZIP archive.";
        else
            error = marcus_zip_catalog_read(file->zip, cancelled, context, &file->catalog);
    }
    if (error)
        marcus_zip_close_file(file);
    return error;
}

typedef struct ZipFileOutput
{
    void *file, *context;
    int (*cancelled)(void *);
    int interrupted;
    MMZipOutput output;
} ZipFileOutput;

static int cancelled(ZipFileOutput *sink)
{
    if (!sink->interrupted && sink->cancelled && sink->cancelled(sink->context))
        sink->interrupted = 1;
    return sink->interrupted;
}

static int append(void *context, const void *bytes, size_t count)
{
    ZipFileOutput *sink = context;
    return !cancelled(sink) && mm_native_file_write_exact(sink->file, bytes, count);
}

/* The installed decoder writes a single member to the pipe. The caller's
 * private output receives it through the same size and CRC checks as Miniz. */
static SDL_Process *start_decoder(const char *archive, const char *member)
{
    static const char *const programs[] = {"7z", "7zz", "C:/Program Files/7-Zip/7z.exe",
                                           "C:/Program Files (x86)/7-Zip/7z.exe"};
    const char *args[] = {NULL, "x", "-so", "-spd", "-p-", "--", NULL, NULL, NULL};
    SDL_Process *process;
    SDL_PropertiesID properties;
    size_t i;
    args[6] = archive;
    args[7] = member;
    for (i = 0; i < sizeof(programs) / sizeof(programs[0]); ++i)
    {
        properties = SDL_CreateProperties();
        if (!properties)
            return NULL;
        args[0] = programs[i];
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER, SDL_PROCESS_STDIO_NULL);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER, SDL_PROCESS_STDIO_NULL);
        process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (process)
            return process;
    }
    return NULL;
}

static int read_decoder(SDL_IOStream *output, ZipFileOutput *sink, Uint64 deadline)
{
    unsigned char bytes[65536];
    MMZipSize offset = {0, 0};
    size_t count;
    SDL_IOStatus state;
    while (!cancelled(sink) && SDL_GetTicks() < deadline)
    {
        count = SDL_ReadIO(output, bytes, sizeof(bytes));
        if (count)
        {
            offset.low = sink->output.written;
            if (!mm_zip_output_write(&sink->output, offset, bytes, count))
                return 0;
            continue;
        }
        state = SDL_GetIOStatus(output);
        if (state != SDL_IO_STATUS_NOT_READY)
            return state == SDL_IO_STATUS_EOF;
        SDL_Delay(5);
    }
    return 0;
}

static MarcusZipExtractResult legacy_extract(const char *archive, const MarcusZipEntry *member, ZipFileOutput *sink)
{
    SDL_Process *process = start_decoder(archive, member->name);
    Uint64 deadline;
    SDL_IOStream *output;
    MarcusZipExtractResult result = MARCUS_ZIP_EXTRACT_LEGACY_FAILED;
    int status, exited = 0;
    if (!process)
        return MARCUS_ZIP_EXTRACT_LEGACY_UNAVAILABLE;
    deadline = SDL_GetTicks() + 60000;
    output = SDL_GetProcessOutput(process);
    if (!output)
        result = MARCUS_ZIP_EXTRACT_LEGACY_OUTPUT;
    else if (read_decoder(output, sink, deadline))
    {
        while (!cancelled(sink) && SDL_GetTicks() < deadline)
        {
            if (SDL_WaitProcess(process, false, &status))
            {
                exited = 1;
                if (!status)
                    result = MARCUS_ZIP_EXTRACT_OK;
                break;
            }
            SDL_Delay(5);
        }
    }
    if (!exited && !SDL_WaitProcess(process, false, &status))
    {
        SDL_KillProcess(process, true);
        SDL_WaitProcess(process, true, &status);
    }
    SDL_DestroyProcess(process);
    return result;
}

MarcusZipExtractResult marcus_zip_extract_file(MarcusZipFile *file, const char *archive, const MarcusZipList *list,
    const MarcusZipEntry *entry, const char *target, int (*check)(void *), void *context)
{
    ZipFileOutput sink = {0};
    MarcusZipExtractResult result = MARCUS_ZIP_EXTRACT_OK;
    int closed;
    if (!entry->member.supported && !marcus_zip_legacy_unambiguous(list, entry))
        return MARCUS_ZIP_EXTRACT_AMBIGUOUS;
    sink.file = mm_native_file_create_output(target);
    if (!sink.file)
        return MARCUS_ZIP_EXTRACT_CREATE;
    sink.cancelled = check;
    sink.context = context;
    mm_zip_output_init(&sink.output, entry->member.bytes.low, append, &sink);
    if (entry->member.supported)
    {
        if (!mm_zip_extract(file->zip, entry->slot, mm_zip_output_write, &sink.output))
            result = MARCUS_ZIP_EXTRACT_DATA;
    }
    else
        result = legacy_extract(archive, entry, &sink);
    closed = mm_native_file_close_checked(sink.file);
    if (sink.interrupted)
        result = MARCUS_ZIP_EXTRACT_CANCELLED;
    else if (result == MARCUS_ZIP_EXTRACT_OK && (!closed || !mm_zip_output_complete(&sink.output, entry->member.crc)))
        result = MARCUS_ZIP_EXTRACT_SIZE_CRC;
    if (result != MARCUS_ZIP_EXTRACT_OK)
        mm_native_path_delete_utf8(target);
    return result;
}
