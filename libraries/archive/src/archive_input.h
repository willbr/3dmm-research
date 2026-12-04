#ifndef MM_ARCHIVE_INPUT_H
#define MM_ARCHIVE_INPUT_H

#include "mm/archive.h"
#include "mm/native_archive_file.h"
#include "mm/string_value.h"

namespace MM {
namespace Internal {

// Bind Kauai paths and live archive lookup to the C input.
class ArchiveInput
{
    MMNativeArchiveInput input = {};
    std::string path;

public:
    ArchiveInput() = default;
    ~ArchiveInput() { mm_native_archive_input_close(&input); }
    ArchiveInput(const ArchiveInput &) = delete;
    ArchiveInput &operator=(const ArchiveInput &) = delete;

    bool Open(const std::string &, Error &, int mode, const Options & = {}, bool checkLiveLinks = true,
              bool storedPath = false);
    static bool OpenNative(const char *, size_t, Error &, int mode, const Options &, bool checkLiveLinks,
                           MMNativeArchiveInput &, bool storedPath = false);
    void TransferTo(MMNativeArchiveInput &) noexcept;
    bool CanPreview() const { return input.reader && input.mode != MM_NATIVE_ARCHIVE_STORED; }
    const std::string &Path() const { return path; }
    MMArchiveReader *Reader() const { return input.reader; }
};

std::string ArchiveChunkName(MMArchiveReader *, MMU32 type, MMU32 number);
bool ArchiveCatalogError(int status, const MMChunkEntry &, Error &);
std::string ArchiveTextUtf8(const void *units, std::size_t count);
bool ArchiveTextUtf8(const MMStringValue &, std::string &out);

} // namespace Internal
} // namespace MM
#endif
