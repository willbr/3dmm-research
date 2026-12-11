/* Licensed under the MIT License. */
#ifndef STUDIO_ISO_CACHE_HOST_HPP
#define STUDIO_ISO_CACHE_HOST_HPP

#include "mm/native_iso_cache.h"

namespace StudioISO
{
[[noreturn]] void FailPathStatus(const char *path, int error);
[[noreturn]] void FailPrepare(MMNativeIsoCachePrepareResult, const MMNativeIsoCachePrepareFailure &,
                             const char *image, const char *parent);
}
#endif
