/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    CHOMP.CPP
    Main routine for Chomp, the chunky compiler

***************************************************************************/
#include "chomp.h"
ASSERTNAME

class CommandListingFile : public MessageSink
{
    MMFileSink &_output;

  public:
    explicit CommandListingFile(MMFileSink &output) : _output(output) {}

    void Report(PZString text) override
    {
        if (!_output.failed)
            mm_file_sink_write(&_output, text, static_cast<MMU32>(CchSz(text)) * sizeof(achar));
    }

    void ReportLine(PZString text) override
    {
        const achar end[] = {kchReturn, kchLineFeed};
        Report(text);
        if (!_output.failed)
            mm_file_sink_write(&_output, end, MacWin(sizeof(achar), sizeof(end)));
    }

    bool FError() override { return _output.failed != 0; }
};

static int ListArchive(void *context, MMChunkOwnerRead *reader, MMFileSink *sink)
{
    struct ListingSinks
    {
        PMSNK output, errors;
    };
    MessageSinkIO stdoutSink(stdout);
    CommandListingFile namedSink(*sink);
    ListingSinks sinks = {sink->file ? static_cast<PMSNK>(&namedSink) : &stdoutSink, static_cast<PMSNK>(context)};
    const MMNativeChunkyListing output = {
        &sinks,
        [](void *context, const void *text, int endLine) {
            const auto destination = static_cast<ListingSinks *>(context)->output;
            const auto line = const_cast<PZString>(static_cast<const achar *>(text));
            if (endLine)
                destination->ReportLine(line);
            else
                destination->Report(line);
        },
        [](void *context, const void *text) {
            static_cast<ListingSinks *>(context)->errors->ReportLine(
                const_cast<PZString>(static_cast<const achar *>(text)));
        },
        [](void *, MMChunkyDecompileIssue issue) {
            if (issue == MM_CHUNKY_DECOMPILE_COLLECTION)
                Warn("file corrupt or not the requested collection");
            else if (issue == MM_CHUNKY_DECOMPILE_NAME)
                KauaiChunkOwnerTitleIO().bad_string(nullptr);
        }
    };
    const auto profile = KauaiPrivateArchiveProfile();
    const bool listed = mm_native_archive_list_chunky(reader, &profile, &output) != 0;
    if (!sink->file && (std::fflush(stdout) != 0 || stdoutSink.FError()))
        sink->failed = 1;
    return listed;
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
