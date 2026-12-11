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
    const char *message;
    switch (result)
    {
    case MM_ISO_SHORT_IMAGE: message = "Cannot read ISO image"; break;
    case MM_ISO_READ_FAILED: message = "Cannot read ISO contents"; break;
    case MM_ISO_SIGNATURE: message = "Expected an ISO 9660 image"; break;
    case MM_ISO_SECTOR_SIZE: message = "Unsupported ISO sector size"; break;
    case MM_ISO_TRUNCATED: message = "ISO image is truncated"; break;
    case MM_ISO_NO_PRIMARY: message = "ISO primary volume descriptor is missing"; break;
    case MM_ISO_RECORD: message = "Unsupported or corrupt ISO directory record"; break;
    case MM_ISO_ENDIAN: message = "Inconsistent ISO directory record"; break;
    case MM_ISO_EXTENT: message = "ISO file extends beyond the image"; break;
    case MM_ISO_VERSION: message = "Unsupported ISO file version"; break;
    case MM_ISO_FILENAME: message = "Unsafe ISO filename"; break;
    case MM_ISO_MEMORY: throw std::bad_alloc();
    case MM_ISO_DIRECTORY_SIZE: message = "Invalid ISO directory"; break;
    case MM_ISO_DIRECTORY_ENTRIES: message = "Ambiguous or excessive ISO directory entries"; break;
    case MM_ISO_REQUEST_NAME: message = "Invalid requested ISO filename"; break;
    default: message = "Cannot decode ISO contents"; break;
    }
    throw std::runtime_error(message);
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
