/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FILE_IDENTITY_HPP
#define MM_ENGINE_FILE_IDENTITY_HPP

#include "file_identity.h"
#include "native_path.h"
#include <filesystem>

namespace MM
{
#ifdef _WIN32
inline constexpr auto CacheFileClock = MM_FILE_CLOCK_WINDOWS_FILETIME;
inline constexpr auto ISOFileClock = CacheFileClock;
#elif defined(__GLIBCXX__)
inline constexpr auto CacheFileClock = MM_FILE_CLOCK_GNU_NANOSECONDS;
inline constexpr auto ISOFileClock = CacheFileClock;
#else
inline constexpr auto CacheFileClock = MM_FILE_CLOCK_UNIX_NANOSECONDS;
// The retail ISO cache historically stored its libc++ timestamp as long long.
inline constexpr auto ISOFileClock = MM_FILE_CLOCK_UNIX_NANOSECONDS_64;
#endif

inline std::error_code NativeFileError(int code)
{
#ifdef _WIN32
    return {code, std::system_category()};
#else
    return {code, std::generic_category()};
#endif
}

inline std::filesystem::filesystem_error CanonicalFileError(const std::filesystem::path &path, int error)
{
#if defined(_LIBCPP_VERSION) && !defined(_WIN32)
    return {"canonical", path, path.is_absolute() ? std::filesystem::path{} : std::filesystem::current_path(),
            NativeFileError(error)};
#elif defined(__GLIBCXX__) && !defined(_WIN32)
    return {"cannot make canonical path", path, NativeFileError(error)};
#else
    return {"canonical", path, NativeFileError(error)};
#endif
}

inline std::filesystem::filesystem_error FileStatusError(const std::filesystem::path &path, int error)
{
#if defined(_LIBCPP_VERSION) && !defined(_WIN32)
    return {"posix_stat: failed to determine attributes for the specified path", path, NativeFileError(error)};
#else
    return {"status", path, NativeFileError(error)};
#endif
}

inline std::filesystem::filesystem_error FileMetadataError(const std::filesystem::path &path, bool size, int error)
{
#if defined(__GLIBCXX__) && !defined(_WIN32)
    const auto operation = size ? "cannot get file size" : "cannot get file time";
#else
    const auto operation = size ? "file_size" : "last_write_time";
#endif
    return {operation, path, NativeFileError(error)};
}

inline MMWide ReadFileSize(const std::filesystem::path &path)
{
    MMWide bytes;
    if (const auto error = mm_native_path_file_size_utf8(path.u8string().c_str(), &bytes))
        throw FileMetadataError(path, true, error);
    return bytes;
}

}
#endif
