#include "chunky_command_host.h"
#include "mm/native_chunky_listing.h"

using Chunky::KauaiRunChunkyCommand;

static void ReportListingIssue(MMChunkyDecompileIssue issue)
{
    if (issue == MM_CHUNKY_DECOMPILE_NAME)
        Chunky::KauaiChunkOwnerTitleIO().bad_string(nullptr);
}

static int ListMovie(void *, MMChunkOwnerRead *reader, MMFileSink *sink)
{
    const auto profile = KauaiPrivateArchiveProfile();
    const MMNativeListingOutput output = {sink, stdout, stderr, ReportListingIssue};
    return mm_native_movie_list(reader, &profile, &output);
}

int main(int argc, char *argv[])
{
    return KauaiRunChunkyCommand(argc, argv, MM_CHUNKY_COMMAND_SLASH | MM_CHUNKY_COMMAND_MOVIE_OPTION, ListMovie,
                                nullptr, 0, "Couldn't write movie listing\n");
}
