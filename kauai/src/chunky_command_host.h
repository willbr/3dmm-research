#ifndef KAUAI_CHUNKY_COMMAND_HOST_H
#define KAUAI_CHUNKY_COMMAND_HOST_H

#include "kauai_core.h"
#include "chcm.h"
#include "handle_services.h"
#include "mssio.h"
#include "private_archive_host.h"
#include "mm/chunky_command.h"
#include "mm/native_text.h"
#include <cstdio>

namespace Chunky {

inline int KauaiRunChunkyCommand(int argc, char *argv[], unsigned options, MMChunkyCommandList list,
                                const void *outputPrefix, MMU32 prefixSize, const char *outputError)
{
    MessageSinkIO errors(stderr);
    const auto profile = KauaiStandaloneChunkArchiveProfile();
    const auto paths = KauaiFilenamePathHost();
    const MMChunkyCommand command = {
        static_cast<PMSNK>(&errors), options, &profile, &paths, mm_native_text_host(), sizeof(achar),
        [](void *context, MMFilenameValue *src, MMFilenameValue *dst) -> int {
            Compiler compiler;
            return compiler.FCompileFile(*src, *dst, static_cast<PMSNK>(context));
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
