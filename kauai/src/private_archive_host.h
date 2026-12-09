#ifndef MM_PRIVATE_ARCHIVE_HOST_H
#define MM_PRIVATE_ARCHIVE_HOST_H
#include "kauai_core.h"
#include "mm/native_archive_file.h"

namespace Chunky
{
MMChunkOwnerFileIO KauaiChunkOwnerFileIO();
MMChunkArchiveProfile KauaiStandaloneChunkArchiveProfile();
int KauaiCompileChunkyFile(const MMChunkArchiveProfile &, const MMFilenamePathHost &,
                          MMFilenameValue *source, MMFilenameValue *destination, PMSNK errors);
}

inline MMPrivateArchiveProfile KauaiPrivateArchiveProfile()
{
#ifdef CHUNK_BIG_INDEX
    constexpr int expanded = 1;
#else
    constexpr int expanded = 0;
#endif
    return mm_native_archive_platform_profile(MacWin(1, 0), sizeof(achar) == 2, expanded, DebugShip(1, 0));
}
#endif
