#ifndef KAUAI_CHUNKY_COMMAND_HOST_H
#define KAUAI_CHUNKY_COMMAND_HOST_H

#include "kauai_core.h"
#include "chcm.h"
#include "mssio.h"
#include "private_archive_host.h"
#include "mm/chunky_command.h"
#include <cstdio>

namespace Chunky {

inline int KauaiRunChunkyCommand(int argc, char *argv[], unsigned options, MMChunkyCommandList list,
                                const void *outputPrefix, MMU32 prefixSize, const char *outputError)
{
    Filename source, destination;
    auto sourcePath = source.CoreValue();
    auto destinationPath = destination.CoreValue();
    MessageSinkIO errors(stderr);
    const auto profile = KauaiChunkArchiveProfile();
    const MMChunkyCommand command = {
        static_cast<PMSNK>(&errors), options, &profile, &sourcePath, &destinationPath,
        [](void *, MMFilenameValue *path, const char *argument) -> int {
            String text;
            text.SetSzs(const_cast<char *>(argument));
            return static_cast<PFilename>(path->owner)->FBuildFromPath(&text);
        },
        [](void *context, const MMFilenameValue *src, const MMFilenameValue *dst) -> int {
            Compiler compiler;
            return compiler.FCompileFile(static_cast<PFilename>(src->owner), static_cast<PFilename>(dst->owner),
                                         static_cast<PMSNK>(context));
        },
        list,
        [](void *, const char *message) { std::fputs(message, stderr); },
        KauaiReportChunkConstructionIssue, outputPrefix, prefixSize, outputError
    };
    const int result = mm_chunky_command(argc, argv, &command);
    FileObject::ShutDown();
    return result;
}

} // namespace Chunky

#endif
