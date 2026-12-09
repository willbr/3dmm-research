#include "chunky_command_host.h"
#include "movie_archive_host.h"
#include "platform_text.h"
#include "mm/movie_listing.h"

using Chunky::KauaiRunChunkyCommand;

static int WriteListing(void *context, const char *format, va_list args)
{
    auto &sink = *static_cast<MMFileSink *>(context);
    if (!sink.file)
    {
        sink.failed = std::vfprintf(stdout, format, args) < 0;
        return !sink.failed;
    }

    char fragment[512];
    const int bytes = std::vsnprintf(fragment, sizeof(fragment), format, args);
    if (bytes < 0 || static_cast<size_t>(bytes) >= sizeof(fragment))
    {
        sink.failed = 1;
        return 0;
    }
#ifdef _WIN32
    char translated[2 * sizeof(fragment)];
    MMU32 length = 0;
    for (int index = 0; index < bytes; ++index)
    {
        if (fragment[index] == '\n')
            translated[length++] = '\r';
        translated[length++] = fragment[index];
    }
    mm_file_sink_write(&sink, translated, length);
#else
    mm_file_sink_write(&sink, fragment, static_cast<MMU32>(bytes));
#endif
    return !sink.failed;
}

static int ListMovie(void *, MMChunkOwnerRead *reader, MMFileSink *output)
{
    const auto titles = Chunky::KauaiChunkOwnerTitleIO();
    const MMMovieListingWriter writer = {
        output, WriteListing, [](void *, const char *message) { fprintf(stderr, "%s\n", message); },
        &titles, {sizeof(achar), koskCur, KauaiArchiveConvertText, nullptr}, KauaiText::Services(), MacWin(0, 1)
    };
    const bool listed = mm_movie_write_summary(reader, &writer) != 0;
    if (!output->file && std::fflush(stdout) != 0)
        output->failed = 1;
    return listed;
}

int main(int argc, char *argv[])
{
    return KauaiRunChunkyCommand(argc, argv, MM_CHUNKY_COMMAND_SLASH | MM_CHUNKY_COMMAND_MOVIE_OPTION, ListMovie,
                                nullptr, 0, "Couldn't write movie listing\n");
}
