/* Licensed under the MIT License. */
#ifndef MM_ISO_DIAGNOSTICS_HPP
#define MM_ISO_DIAGNOSTICS_HPP
#include "file_identity.hpp"
#include "iso9660.h"
#include <stdexcept>

namespace MM
{
[[noreturn]] inline void ThrowIsoDecodeError(MMIsoResult result)
{
    if (result == MM_ISO_MEMORY)
        throw std::bad_alloc();
    throw std::runtime_error(mm_iso_decode_error(result));
}

[[noreturn]] inline void ThrowIsoReadError(MMIsoResult result, const std::filesystem::path &image, int sizeError,
                                          const char *failedMember)
{
    if (sizeError)
        throw FileMetadataError(image, true, sizeError);
    if (result == MM_ISO_REQUEST_FILE)
        throw std::runtime_error(std::string("Missing or invalid ISO file: ") + failedMember);
    ThrowIsoDecodeError(result);
}
}
#endif
