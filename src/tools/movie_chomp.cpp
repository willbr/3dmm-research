#include "kauai_core.h"
#include "chcm.h"
#include "handle_services.h"
#include "mssio.h"
#include "movie_archive_host.h"
#include "platform_text.h"
#include "private_archive_host.h"
#include "mm/file_owner.h"
#include "mm/file_sink.h"
#include "mm/movie_listing.h"
#include <cstdio>

ASSERTNAME
using namespace Chunky;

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

static bool ListMovie(MMChunkOwnerRead *reader, Filename &destination)
{
    MMFileSink output;
    mm_file_sink_init(&output, KauaiWorkingFileServices(), nullptr, 0);
    if (destination.Ftg() != ftgNil)
    {
        auto path = destination.CoreValue();
        if (!mm_file_sink_create(&output, &path, MM_FILE_WRITE | MM_FILE_DENY_WRITE) || output.failed)
        {
            mm_file_sink_set_file(&output, nullptr);
            fprintf(stderr, "Couldn't create destination file\n\n");
            return false;
        }
    }

    const auto titles = KauaiChunkOwnerTitleIO();
    const MMMovieListingWriter writer = {
        &output, WriteListing, [](void *, const char *message) { fprintf(stderr, "%s\n", message); },
        &titles, {sizeof(achar), koskCur, KauaiArchiveConvertText, nullptr}, KauaiText::Services(), MacWin(0, 1)
    };
    const bool listed = mm_movie_write_summary(reader, &writer) != 0;
    bool written = !output.failed;
    if (output.file)
    {
        mm_block_file_flush(output.files, output.file);
        written = written && mm_block_file_error(output.files, output.file) == MM_FILE_ERROR_NONE;
        mm_file_sink_set_file(&output, nullptr);
    }
    else
        written = std::fflush(stdout) == 0 && written;
    if (!written)
        fprintf(stderr, "Couldn't write movie listing\n");
    return listed && written;
}


/***************************************************************************
    Main routine for the stand-alone chunky compiler.  Returns non-zero
    iff there's an error.
***************************************************************************/
int __cdecl main(int cpszs, char *prgpszs[])
{
    Filename fniSrc, fniDst;
    String stn;
    char *pszs;
    MessageSinkIO mssioError(stderr);
    bool fCompile = fTrue;
    bool fCompileMovie = fFalse;

// #ifdef UNICODE
//     fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Unicode; " Debug("Debug; ") __DATE__ "; " __TIME__ ")\n");
// #else  //! UNICODE
//     fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Ansi; " Debug("Debug; ") __DATE__ "; " __TIME__ ")\n");
// #endif //! UNICODE
    // fprintf(stderr, "Copyright (C) Microsoft Corp 1995. All rights reserved.\n\n");

    for (prgpszs++; --cpszs > 0; prgpszs++)
    {
        pszs = *prgpszs;
        if (pszs[0] == '-' || pszs[0] == '/')
        {
            // option
            switch (pszs[1])
            {
            case 'c':
            case 'C':
                fCompile = fTrue;
                break;

            case 'd':
            case 'D':
                fCompile = fFalse;
                break;

            case 'm':
            case 'M':
                fCompileMovie = fTrue;
                break;

            default:
                fprintf(stderr, "Bad command line option\n\n");
                goto LUsage;
            }

            if (pszs[2] != 0)
            {
                fprintf(stderr, "Bad command line option\n\n");
                goto LUsage;
            }
            continue;
        }

        if (fniDst.Ftg() != ftgNil)
        {
            fprintf(stderr, "Too many files specified\n\n");
            goto LUsage;
        }
        stn.SetSzs(pszs);
        if (!fniDst.FBuildFromPath(&stn))
        {
            fprintf(stderr, "Bad file name\n\n");
            goto LUsage;
        }
        if (fniSrc.Ftg() == ftgNil)
        {
            fniSrc = fniDst;
            fniDst.SetNil();
        }
    }

    if (fniSrc.Ftg() == ftgNil)
    {
        fprintf(stderr, "Missing source file name\n\n");
        goto LUsage;
    }

    if (fCompile)
    {
        Compiler chcm;

        if (fniDst.Ftg() == ftgNil)
        {
            fprintf(stderr, "Missing destination file name\n\n");
            goto LUsage;
        }
        const bool compiled = chcm.FCompileFile(&fniSrc, &fniDst, &mssioError);
        FileObject::ShutDown();
        return !compiled;
    }
    else
    {
        const auto profile = KauaiChunkArchiveProfile();
        auto source = fniSrc.CoreValue();
        auto archive = mm_chunk_archive_open_named(&profile, &source, 0, nullptr, KauaiReportChunkConstructionIssue);
        if (!archive)
        {
            fprintf(stderr, "Couldn't open source file as a chunky file\n\n");
            goto LUsage;
        }

        const bool listed = ListMovie(mm_chunk_archive_reader(archive), fniDst);
        const bool closed = mm_chunk_archive_close(archive) == MM_CHUNK_OK;
        FileObject::ShutDown();
        return !(listed && closed);
    }

    // print usage
LUsage:
    fprintf(stderr, "%s",
            "Usage:\n"
            "   chomp [/c] <srcTextFile> <dstChunkFile>  - compile chunky file\n"
            "   chomp /d <srcChunkFile> [<dstTextFile>]  - decompile chunky file\n\n");

    FileObject::ShutDown();
    return 1;
}
