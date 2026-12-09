#ifndef KAUAI_CHUNKY_COMMAND_HOST_H
#define KAUAI_CHUNKY_COMMAND_HOST_H

#include "kauai_core.h"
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
    struct CompileContext
    {
        const MMChunkArchiveProfile &archive;
        const MMFilenamePathHost &paths;
        PMSNK errors;
    };
    MessageSinkIO errors(stderr);
    const auto profile = KauaiStandaloneChunkArchiveProfile();
    const auto paths = KauaiFilenamePathHost();
    CompileContext context = {profile, paths, &errors};
    const MMChunkyCommand command = {
        &context, options, &profile, &paths, mm_native_text_host(), sizeof(achar),
        [](void *context, MMFilenameValue *src, MMFilenameValue *dst) -> int {
            const auto &compile = *static_cast<CompileContext *>(context);
            return KauaiCompileChunkyFile(compile.archive, compile.paths, src, dst, compile.errors);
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
