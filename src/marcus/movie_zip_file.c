/* Licensed under the MIT License. */
#include "movie_zip.h"
#include "movie_stage.h"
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

static char *join_path(const char *directory, const char *leaf)
{
    const size_t length = strlen(directory);
    char separator[2] = {0};
    char *path = NULL;
    if (length && !mm_native_is_separator(directory[length - 1]))
        separator[0] = (char)mm_native_separator();
    if (SDL_asprintf(&path, "%s%s%s", directory, separator, leaf) < 0)
        return NULL;
    return path;
}

void marcus_zip_stage_close(MarcusZipStage *stage)
{
    MMU32 i;
    for (i = 0; i < stage->font_count; ++i)
    {
        mm_native_path_delete_utf8(stage->fonts[i]);
        SDL_free(stage->fonts[i]);
    }
    SDL_free(stage->fonts);
    if (stage->font_directory)
        mm_native_directory_remove_utf8(stage->font_directory);
    if (stage->movie_written)
        mm_native_path_delete_utf8(stage->movie);
    if (stage->directory)
        mm_native_directory_remove_utf8(stage->directory);
    SDL_free(stage->font_directory);
    SDL_free(stage->movie);
    SDL_free(stage->directory);
    memset(stage, 0, sizeof(*stage));
}

typedef struct ZipStageHost
{
    const char *temporary;
    MarcusZipStage *stage;
} ZipStageHost;

static MMMovieStageResult reserve_stage(void *context, const char *directory, const char *leaf)
{
    ZipStageHost *host = context;
    char *root = join_path(host->temporary, directory);
    char *movie;
    int status;
    if (!root)
        return MM_MOVIE_STAGE_ERROR;
    movie = join_path(root, leaf);
    status = movie ? mm_native_directory_create_exclusive_utf8(root) : MM_NATIVE_DIRECTORY_ERROR;
    if (status == MM_NATIVE_DIRECTORY_CREATED)
    {
        host->stage->directory = root;
        host->stage->movie = movie;
        return MM_MOVIE_STAGE_OK;
    }
    SDL_free(movie);
    SDL_free(root);
    return status == MM_NATIVE_DIRECTORY_EXISTS ? MM_MOVIE_STAGE_COLLISION : MM_MOVIE_STAGE_ERROR;
}

static const char *stage_error(MarcusZipExtractResult result, const MarcusZipEntry *font, const char **failed_member)
{
    switch (result)
    {
    case MARCUS_ZIP_EXTRACT_OK: return NULL;
    case MARCUS_ZIP_EXTRACT_CREATE: return "Cannot create the private movie file.";
    case MARCUS_ZIP_EXTRACT_DATA:
        if (font)
        {
            *failed_member = font->name;
            return "Cannot extract bundled font (data or CRC error): ";
        }
        return "Cannot extract the selected ZIP movie (data or CRC error).";
    case MARCUS_ZIP_EXTRACT_SIZE_CRC:
        if (font)
        {
            *failed_member = font->name;
            return "Bundled font does not match its ZIP size or CRC: ";
        }
        return "The extracted movie does not match its ZIP size or CRC.";
    case MARCUS_ZIP_EXTRACT_CANCELLED: return "Movie preparation cancelled.";
    case MARCUS_ZIP_EXTRACT_AMBIGUOUS:
        return font ? "Legacy-compressed duplicate font names cannot be selected unambiguously."
                    : "Legacy-compressed duplicate movie names cannot be selected unambiguously.";
    case MARCUS_ZIP_EXTRACT_LEGACY_UNAVAILABLE: return "This ZIP uses legacy compression. Install 7-Zip to open this movie.";
    case MARCUS_ZIP_EXTRACT_LEGACY_OUTPUT: return "Cannot read 7-Zip's movie output.";
    case MARCUS_ZIP_EXTRACT_LEGACY_FAILED:
        return "7-Zip could not extract this movie, or its size exceeded the ZIP declaration.";
    }
    return "Cannot extract ZIP content.";
}

static const char *stage_fonts(MarcusZipFile *file, const char *archive, int (*check)(void *), void *context,
                               MarcusZipStage *stage, const char **failed_member)
{
    const MarcusZipList *fonts = &file->catalog.fonts;
    const MarcusZipEntry *font;
    char leaf[sizeof("font-4294967295.dfont")], *path;
    const char *error;
    int length;
    MMU32 i;
    if (!fonts->count)
        return NULL;
    if (!marcus_zip_check_fonts(fonts))
        return "Bundled fonts must be unencrypted, at most 16 MiB each and 64 MiB in total.";
    path = join_path(stage->directory, "fonts");
    if (!path || mm_native_directory_create_exclusive_utf8(path) != MM_NATIVE_DIRECTORY_CREATED)
    {
        SDL_free(path);
        return "Cannot create the private font cache.";
    }
    stage->font_directory = path;
    stage->fonts = SDL_calloc(fonts->count, sizeof(*stage->fonts));
    if (!stage->fonts)
        return "Cannot allocate bundled font paths.";
    for (i = 0; i < fonts->count; ++i)
    {
        font = &fonts->items[i];
        length = SDL_snprintf(leaf, sizeof(leaf), "font-%lu%s", (unsigned long)font->slot, font->extension);
        path = length >= 0 && (size_t)length < sizeof(leaf) ? join_path(stage->font_directory, leaf) : NULL;
        if (!path)
            return "Cannot create the bundled font path.";
        error = stage_error(marcus_zip_extract_file(file, archive, fonts, font, path, check, context), font, failed_member);
        if (error)
        {
            SDL_free(path);
            return error;
        }
        stage->fonts[stage->font_count++] = path;
    }
    return NULL;
}

const char *marcus_zip_stage_movie(MarcusZipFile *file, const char *archive, MMU32 index, const char *temporary,
    int (*check)(void *), void *context, MarcusZipStage *result, const char **failed_member)
{
    const MarcusZipList *movies = &file->catalog.movies;
    const MarcusZipEntry *movie;
    MarcusZipStage stage = {0};
    ZipStageHost host;
    char leaf[sizeof("movie.vmm")];
    const char *error;
    int length;
    *failed_member = NULL;
    if (index >= movies->count)
        return "Select a movie from this ZIP before opening it.";
    movie = &movies->items[index];
    error = marcus_zip_check_movie(movie);
    if (error)
        return error;
    host.temporary = temporary;
    host.stage = &stage;
    length = SDL_snprintf(leaf, sizeof(leaf), "movie%s", movie->extension);
    if (!temporary || !*temporary || length < 0 || (size_t)length >= sizeof(leaf) ||
        !marcus_stage_reserve(MARCUS_WORKING_POSTER, NULL, leaf, reserve_stage, &host))
        return "Cannot create a private ZIP movie directory.";
    error = stage_error(marcus_zip_extract_file(file, archive, movies, movie, stage.movie, check, context),
                        NULL, failed_member);
    if (!error)
    {
        stage.movie_written = 1;
        error = stage_fonts(file, archive, check, context, &stage, failed_member);
    }
    if (error)
        marcus_zip_stage_close(&stage);
    else
        *result = stage;
    return error;
}
