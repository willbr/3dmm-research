/* Licensed under the MIT License. */
#ifndef STUDIO_ISO_CACHE_HOST_HPP
#define STUDIO_ISO_CACHE_HOST_HPP

#include "mm/native_iso_cache.h"
#include <exception>
#include <filesystem>
#include <string>

namespace StudioISO
{
struct CacheParent
{
    std::filesystem::path directory;
    std::string path;
    std::exception_ptr error;

    static const char *Resolve(void *context) noexcept;
};

[[noreturn]] void FailPrepare(MMNativeIsoCachePrepareResult, const MMNativeIsoCachePrepareFailure &,
                              const std::filesystem::path &image, const std::exception_ptr &parentError);
[[noreturn]] void FailRead(MMIsoResult, const std::filesystem::path &image, int sizeError, const char *failedMember);
}
#endif
