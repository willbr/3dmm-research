/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    CHOMP.CPP
    Main routine for Chomp, the chunky compiler

***************************************************************************/
#include "chomp.h"
#include "mm/native_chunky_listing.h"
ASSERTNAME

static void ReportListingIssue(MMChunkyDecompileIssue issue)
{
    if (issue == MM_CHUNKY_DECOMPILE_COLLECTION)
        Warn("file corrupt or not the requested collection");
    else if (issue == MM_CHUNKY_DECOMPILE_NAME)
        KauaiChunkOwnerTitleIO().bad_string(nullptr);
}

static int ListArchive(void *, MMChunkOwnerRead *reader, MMFileSink *sink)
{
    const auto profile = KauaiPrivateArchiveProfile();
    const MMNativeListingOutput output = {sink, stdout, stderr, ReportListingIssue};
    return mm_native_chunky_list(reader, &profile, &output);
}

/***************************************************************************
    Main routine for the stand-alone chunky compiler.  Returns non-zero
    iff there's an error.
***************************************************************************/
int main(int argc, char *argv[])
{
#ifdef UNICODE
    fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Unicode" Debug("; Debug") ")\n");
    static const wchar prefix = kchwUnicode;
    const void *outputPrefix = &prefix;
    const MMU32 prefixSize = sizeof(prefix);
#else
    fprintf(stderr, "\nMicrosoft (R) Chunky File Compiler (Ansi" Debug("; Debug") ")\n");
    const void *outputPrefix = nullptr;
    const MMU32 prefixSize = 0;
#endif
    fprintf(stderr, "Copyright (C) Microsoft Corp 1995. All rights reserved.\n\n");
#ifdef _WIN32
    const unsigned options = MM_CHUNKY_COMMAND_SLASH;
#else
    const unsigned options = 0;
#endif
    return KauaiRunChunkyCommand(argc, argv, options, ListArchive, outputPrefix, prefixSize,
                                "Couldn't write chunky listing\n");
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
