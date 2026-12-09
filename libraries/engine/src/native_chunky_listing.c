#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "mm/native_chunky_listing.h"
#include "mm/movie_listing.h"
#include "mm/native_archive_file.h"
#include "mm/native_text.h"
#include "mm/script_opcodes.h"
#include "mm/string_ops.h"
#include <string.h>
#include <wchar.h>

enum { MOVIE_FRAGMENT_BYTES = 512 };

typedef struct Listing
{
    const MMPrivateArchiveProfile *profile;
    const MMNativeListingOutput *output;
} Listing;

static int write_stream(FILE *stream, const void *text, unsigned unit, int end_line)
{
    const unsigned short *native;
    wchar_t wide[MM_CHUNKY_LISTING_LINE_LIMIT + 1];
    size_t i;
    if (unit == 1)
        return fputs(text, stream) >= 0 && (!end_line || fputc('\n', stream) != EOF);
    native = text;
    for (i = 0; native[i]; ++i)
        wide[i] = native[i];
    wide[i] = 0;
    return fputws(wide, stream) >= 0 && (!end_line || fputwc(L'\n', stream) != WEOF);
}

static int windows_text(const Listing *listing)
{
    const int encoding = listing->profile->encoding;
    return encoding == MM_TEXT_WINDOWS || encoding == MM_TEXT_UTF16_LE;
}

static void write_chunky(const Listing *listing, const void *text, unsigned unit, int end_line)
{
    const MMNativeListingOutput *output = listing->output;
    MMFileSink *sink = output->file;
    if (sink->failed)
        return;
    if (sink->file)
    {
        static const char end8[] = {'\r', '\n'};
        static const unsigned short end16[] = {'\r', '\n'};
        mm_file_sink_write(sink, text, (MMU32)mm_string_zero_length(text, unit) * unit);
        if (end_line && !sink->failed)
            mm_file_sink_write(sink, unit == 1 ? (const void *)end8 : (const void *)end16,
                                windows_text(listing) ? unit * 2 : unit);
    }
    else if (!write_stream(output->stream, text, unit, end_line))
        sink->failed = 1;
}

static void listing_text(const Listing *listing, const void *text, size_t count,
                          unsigned unit, int end_line, int diagnostic)
{
    const unsigned native_unit = listing->profile->unit;
    unsigned short line[MM_CHUNKY_LISTING_LINE_LIMIT + 1];
    size_t i;
    if (count > MM_CHUNKY_LISTING_LINE_LIMIT)
        count = MM_CHUNKY_LISTING_LINE_LIMIT;
    if (unit == native_unit)
    {
        if (count)
            memcpy(line, text, count * unit);
    }
    else
        for (i = 0; i < count; ++i)
            line[i] = ((const unsigned char *)text)[i];
    memset((unsigned char *)line + count * native_unit, 0, native_unit);
    if (diagnostic)
    {
        if (listing->output->diagnostics)
            write_stream(listing->output->diagnostics, line, native_unit, 1);
    }
    else
        write_chunky(listing, line, native_unit, end_line);
}

static void listing_line(void *context, const void *text, size_t count, unsigned unit)
{
    listing_text(context, text, count, unit, 1, 0);
}

static void listing_script(void *context, const void *text, MMU32 count, int end_line)
{
    const Listing *listing = context;
    listing_text(listing, text, count, listing->profile->unit, end_line, 0);
}

static void listing_error(const Listing *listing, const char *message)
{
    if (message)
        listing_text(listing, message, strlen(message), 1, 1, 1);
}

static void listing_script_error(void *context, const char *message)
{
    listing_error(context, message);
    listing_error(context, "Dumping script failed");
}

static void listing_issue(void *context, MMChunkyDecompileIssue issue)
{
    const Listing *listing = context;
    if (issue == MM_CHUNKY_DECOMPILE_PAYLOAD)
        listing_error(listing, "Dumping chunk failed");
    else if (listing->output->issue)
        listing->output->issue(issue);
}

static void listing_bad_name(void *context)
{
    listing_issue(context, MM_CHUNKY_DECOMPILE_NAME);
}

static size_t listing_convert(void *context, const void *input, size_t bytes, int encoding,
                               void *output, size_t capacity)
{
    const Listing *listing = context;
    return listing->profile->convert(NULL, input, bytes, encoding, output, capacity);
}

static MMI32 listing_name_convert(void *context, const void *input, MMU32 bytes, int encoding,
                                   void *output, MMU32 capacity)
{
    return (MMI32)listing_convert(context, input, bytes, encoding, output, capacity);
}

static MMChunkTitleIO listing_titles(Listing *listing)
{
    MMChunkTitleIO names = mm_native_archive_title_codec(listing->profile);
    names.context = listing;
    names.convert = listing_name_convert;
    names.read = mm_chunk_owner_title_read;
    names.bad_string = listing_bad_name;
    return names;
}

static int bind_listing(Listing *listing, const MMChunkOwnerRead *reader, const MMPrivateArchiveProfile *profile,
                        const MMNativeListingOutput *output)
{
    if (!reader || !profile || !profile->convert || (profile->unit != 1 && profile->unit != 2) ||
        !output || !output->file || (!output->file->file && !output->stream))
        return 0;
    listing->profile = profile;
    listing->output = output;
    return 1;
}

static int finish_listing(const MMNativeListingOutput *output, int listed)
{
    if (!output->file->file && fflush(output->stream) != 0)
        output->file->failed = 1;
    return listed && !output->file->failed;
}

int mm_native_chunky_list(MMChunkOwnerRead *reader, const MMPrivateArchiveProfile *profile,
                          const MMNativeListingOutput *output)
{
    Listing binding;
    MMScriptHost script;
    MMChunkyScriptListing scripts = {
        NULL, MM_SCRIPT_KIDSPACE_CURRENT, MM_SCRIPT_KIDSPACE_MINIMUM, listing_script, listing_script_error
    };
    MMChunkyCollectionListing collections;
    MMChunkTitleIO names;
    MMChunkyDecompile source = {0};
    if (!bind_listing(&binding, reader, profile, output))
        return 0;
    script = mm_native_archive_script_host(profile);
    scripts.host = &script;
    collections.context = &binding;
    collections.write_line = listing_line;
    collections.convert_string = listing_convert;
    collections.native_unit = profile->unit;
    collections.native_system = profile->encoding;
    collections.windows_system = profile->unit == 2 ? MM_TEXT_UTF16_LE : MM_TEXT_WINDOWS;
    collections.windows_is_native = windows_text(&binding);
    names = listing_titles(&binding);
    source.chunks = mm_chunk_owner_access(reader->storage);
    source.archive = reader;
    source.payloads = &reader->payloads;
    source.names = &names;
    source.listing = &collections;
    source.scripts = &scripts;
    source.issue = listing_issue;
    return finish_listing(output, mm_chunky_decompile(&source));
}

static void write_movie_fragment(MMFileSink *sink, const char *fragment, MMU32 bytes)
{
#ifdef _WIN32
    char translated[2 * MOVIE_FRAGMENT_BYTES];
    MMU32 i, length = 0;
    for (i = 0; i < bytes; ++i)
    {
        if (fragment[i] == '\n')
            translated[length++] = '\r';
        translated[length++] = fragment[i];
    }
    mm_file_sink_write(sink, translated, length);
#else
    mm_file_sink_write(sink, fragment, bytes);
#endif
}

static int movie_format(void *context, const char *format, va_list args)
{
    const Listing *listing = context;
    const MMNativeListingOutput *output = listing->output;
    MMFileSink *sink = output->file;
    if (!sink->failed)
    {
        if (!sink->file)
            sink->failed = vfprintf(output->stream, format, args) < 0;
        else
        {
            char fragment[MOVIE_FRAGMENT_BYTES];
            const int bytes = vsnprintf(fragment, sizeof(fragment), format, args);
            if (bytes < 0 || (size_t)bytes >= sizeof(fragment))
                sink->failed = 1;
            else
                write_movie_fragment(sink, fragment, (MMU32)bytes);
        }
    }
    return !sink->failed;
}

static void movie_diagnostic(void *context, const char *message)
{
    const Listing *listing = context;
    if (listing->output->diagnostics)
        fprintf(listing->output->diagnostics, "%s\n", message);
}

int mm_native_movie_list(MMChunkOwnerRead *reader, const MMPrivateArchiveProfile *profile,
                         const MMNativeListingOutput *output)
{
    Listing binding;
    MMChunkTitleIO names;
    MMMovieListingWriter writer = {0};
    if (!bind_listing(&binding, reader, profile, output))
        return 0;
    names = listing_titles(&binding);
    writer.context = &binding;
    writer.format = movie_format;
    writer.diagnostic = movie_diagnostic;
    writer.titles = &names;
    writer.text.unit = profile->unit;
    writer.text.system = profile->encoding;
    writer.text.convert = profile->convert;
    writer.native_text = mm_native_text_host();
    writer.windows_is_native = windows_text(&binding);
    return finish_listing(output, mm_movie_write_summary(reader, &writer));
}
