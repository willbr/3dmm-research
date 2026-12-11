/* Licensed under the MIT License. */
#ifndef STUDIO_ISO_CACHE_HOST_HPP
#define STUDIO_ISO_CACHE_HOST_HPP

#include "mm/native_iso_cache.h"
#include <filesystem>

namespace StudioISO
{
[[noreturn]] void FailPrepare(MMNativeIsoCachePrepareResult, const MMNativeIsoCachePrepareFailure &,
                             const std::filesystem::path &image, const std::filesystem::path &parent);
}
#endif
