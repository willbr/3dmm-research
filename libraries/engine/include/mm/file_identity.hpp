/* Licensed under the MIT License. */
#ifndef MM_ENGINE_FILE_IDENTITY_HPP
#define MM_ENGINE_FILE_IDENTITY_HPP

#include "file_identity.h"
#include <filesystem>

namespace MM
{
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

}
#endif
