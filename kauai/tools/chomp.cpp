/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    CHOMP.CPP
    Main routine for Chomp, the chunky compiler

***************************************************************************/
#include "chomp.h"
#include "private_archive_host.h"
ASSERTNAME

static bool FListArchive(MMChunkOwnerRead *reader, PFilename destination, PMSNK errors)
{
    MessageSinkIO standardOutput(stdout);
    MessageSinkFile fileOutput;
    PMSNK output = &standardOutput;
    if (destination->Ftg() != ftgNil)
    {
        if (!fileOutput.FCreate(destination))
        {
            fprintf(stderr, "Couldn't create destination file\n\n");
            return false;
        }
        output = &fileOutput;
    }

    SourceEmitter emitter;
    emitter.Init(output, errors);
    return emitter.FDumpArchive(reader, nullptr, true);
}

/***************************************************************************
    Main routine for the stand-alone chunky compiler.  Returns non-zero
    iff there's an error.
***************************************************************************/
int main(int cpszs, char *prgpszs[])
{
    Filename fniSrc, fniDst;
    String stn;
    char *pszs;
    MessageSinkIO mssioError(stderr);
    bool fCompile = fTrue;

#ifdef UNICODE
    fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Unicode" Debug("; Debug") ")\n");
#else  //! UNICODE
    fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Ansi" Debug("; Debug") ")\n");
#endif //! UNICODE
    fprintf(stderr, "Copyright (C) Microsoft Corp 1995. All rights reserved.\n\n");

    for (prgpszs++; --cpszs > 0; prgpszs++)
    {
        pszs = *prgpszs;
        if (pszs[0] == '-'
#ifdef _WIN32
            || pszs[0] == '/'
#endif
        )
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

        const bool listed = FListArchive(mm_chunk_archive_reader(archive), &fniDst, &mssioError);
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

#ifdef DEBUG
bool _fEnableWarnings = fTrue;

/***************************************************************************
    Warning proc called by Warn() macro
***************************************************************************/
void WarnProc(PSZS pszsFile, LegacyLong lwLine, PSZS pszsMessage)
{
    if (_fEnableWarnings)
    {
        fprintf(stderr, "%s(%ld) : warning", pszsFile, static_cast<long>(lwLine));
        if (pszsMessage != pvNil)
        {
            fprintf(stderr, ": %s", pszsMessage);
        }
        fprintf(stderr, "\n");
    }
}

/***************************************************************************
    Returning true breaks into the debugger.
***************************************************************************/
bool FAssertProc(PSZS pszsFile, LegacyLong lwLine, PSZS pszsMessage, void *pv, LegacyLong cb)
{
    fprintf(stderr, "An assert occurred: \n");
    if (pszsMessage != pvNil)
        fprintf(stderr, "   Message: %s\n", pszsMessage);
    if (pv != pvNil)
    {
        fprintf(stderr, "   Address %p\n", pv);
        if (cb != 0)
        {
            fprintf(stderr, "   Value: ");
            switch (cb)
            {
            default: {
                byte *pb;
                byte *pbLim;

                for (pb = (byte *)pv, pbLim = pb + cb; pb < pbLim; pb++)
                    fprintf(stderr, "%02x", (int)*pb);
            }
            break;

            case 2:
                fprintf(stderr, "%04x", (int)*(short *)pv);
                break;

            case 4:
                fprintf(stderr, "%08x", *(LegacyUlong *)pv);
                break;
            }
            printf("\n");
        }
    }
    fprintf(stderr, "   File: %s\n", pszsFile);
    fprintf(stderr, "   Line: %ld\n", static_cast<long>(lwLine));

    return fFalse;
}
#endif // DEBUG
