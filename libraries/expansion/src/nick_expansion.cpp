/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/nick_expansion.h"
#include "mm/file_identity.hpp"
#include "nick_native_paths.h"
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace MM
{
namespace
{
namespace fs = std::filesystem;
[[noreturn]] void Fail(const std::string &message)
{
    throw std::runtime_error(message);
}
struct ArchivePaths
{
    const std::string sourceName, secondaryName, outputName;
    MMNickNativeError nativeIssue{};
    MMNickNativePaths native;

    ArchivePaths(const fs::path &source, const fs::path &secondary, const fs::path &destination)
        : sourceName(source.u8string()), secondaryName(secondary.u8string()),
          outputName(destination.u8string()),
          native{sourceName.c_str(), secondaryName.c_str(), outputName.c_str(), &nativeIssue}
    {}

    ~ArchivePaths() { std::free(nativeIssue.path); }

    MMNickReconstructionHost Host()
    {
        return mm_nick_native_host(&native);
    }

    void Check(bool ok, const MMNickReconstructionError &issue)
    {
        if (!ok)
        {
            mm_nick_native_capture_error(&native, &issue);
            ThrowNickNativeError(nativeIssue);
        }
    }
};

} // namespace

[[noreturn]] void ThrowNickNativeError(MMNickNativeError &error)
{
    const std::unique_ptr<char, decltype(&std::free)> path(error.path, std::free);
    error.path = nullptr;
    const auto native = NativeFileError(error.native_error);
    switch (error.result)
    {
    case MM_NICK_NATIVE_RECONSTRUCTION:
        Fail(std::string(error.message) + (path ? fs::u8path(path.get()).string() : std::string{}));
    case MM_NICK_NATIVE_MEMORY:
        throw std::bad_alloc();
    case MM_NICK_NATIVE_STATUS:
        throw FileStatusError(fs::u8path(path.get()), error.native_error);
    case MM_NICK_NATIVE_ABSOLUTE:
        if (native == std::errc::not_enough_memory)
            throw std::bad_alloc();
#if defined(__GLIBCXX__) && !defined(_WIN32)
        throw fs::filesystem_error("cannot make absolute path", fs::u8path(path.get()), native);
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error("in absolute", fs::u8path(path.get()), native);
#else
        throw fs::filesystem_error("absolute", fs::u8path(path.get()), native);
#endif
    case MM_NICK_NATIVE_ENCODING:
        if (native == std::errc::not_enough_memory)
            throw std::bad_alloc();
        throw std::system_error(native);
    case MM_NICK_NATIVE_PATH_LIMIT:
        Fail("Archive path exceeds the core's 255-byte limit");
    case MM_NICK_NATIVE_OUTPUT_EXISTS:
        Fail("Output already exists: " + fs::u8path(path.get()).string());
    case MM_NICK_NATIVE_STAGE_OCCUPIED:
        Fail(error.message);
    case MM_NICK_NATIVE_STAGE_SCAN:
#if defined(__GLIBCXX__) && !defined(_WIN32)
        throw fs::filesystem_error("cannot check if file is empty", fs::u8path(path.get()), native);
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error("in directory_iterator::directory_iterator(...)", fs::u8path(path.get()), native);
#else
        throw fs::filesystem_error("is_empty", fs::u8path(path.get()), native);
#endif
    case MM_NICK_NATIVE_LIST_OPEN:
#if defined(__GLIBCXX__) && !defined(_WIN32)
        throw fs::filesystem_error("directory iterator cannot open directory", fs::u8path(path.get()), native);
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error("in directory_iterator::directory_iterator(...)", fs::u8path(path.get()), native);
#else
        throw fs::filesystem_error("directory_iterator::directory_iterator", fs::u8path(path.get()), native);
#endif
    case MM_NICK_NATIVE_LIST_NEXT:
#if defined(__GLIBCXX__) && !defined(_WIN32)
        throw fs::filesystem_error("directory iterator cannot advance", native);
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error(std::string("in directory_iterator::operator++(): at root \"") + path.get() + '"',
                                   native);
#else
        throw fs::filesystem_error("directory_iterator::operator++", native);
#endif
    case MM_NICK_NATIVE_FIXUP_STATUS:
#ifdef _WIN32
        throw fs::filesystem_error("directory_entry::status", fs::u8path(path.get()), native);
#else
        throw FileStatusError(fs::u8path(path.get()), error.native_error);
#endif
    case MM_NICK_NATIVE_FIXUP_SIZE:
#if defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error("in file_size", fs::u8path(path.get()), native);
#else
        throw FileMetadataError(fs::u8path(path.get()), true, error.native_error);
#endif
    case MM_NICK_NATIVE_OK:
        break;
    }
    Fail("Cannot convert expansion archives");
}

bool ConvertNickExpansion(const std::string &source, const std::string &baseResources, const std::string &output,
                          NickConversionStats &stats, std::string &error)
{
    stats = {};
    error.clear();
    try
    {
        MMNickReconstructionStats converted;
        MMNickNativeError issue;
        const bool ok = mm_nick_native_convert_utf8(fs::path(source).u8string().c_str(),
                                                   fs::path(baseResources).u8string().c_str(),
                                                   fs::path(output).u8string().c_str(), &converted, &issue);
        stats = {converted.archives, converted.chunks, converted.images, converted.palettes};
        if (!ok)
            ThrowNickNativeError(issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool CompareNickExpansion(const std::string &actual, const std::string &reference, NickComparison &comparison,
                          std::string &error)
{
    comparison = {};
    error.clear();
    try
    {
        ArchivePaths paths{actual, reference, {}};
        const auto host = paths.Host();
        const auto profile = mm_nick_native_profile();
        MMNickComparison compared;
        MMNickReconstructionError issue;
        const bool ok = mm_nick_compare(&host, &profile, &compared, &issue);
        comparison = {compared.archives, compared.chunks, compared.images, compared.other, {}};
        if (compared.first_archive)
            comparison.firstDifference = std::string(compared.first_archive) + ":" + std::to_string(compared.first_type) +
                                         ":" + std::to_string(compared.first_number);
        paths.Check(ok, issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool ExportNickImages(const std::string &source, const std::string &output, std::string &error)
{
    error.clear();
    try
    {
        MMNickNativeError issue;
        if (mm_nick_native_export_images_utf8(fs::path(source).u8string().c_str(), fs::path(output).u8string().c_str(),
                                              nullptr, nullptr, &issue) < 0)
            ThrowNickNativeError(issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool ReplaceNickImages(const std::string &source, const std::string &images, const std::string &output,
                       std::string &error)
{
    error.clear();
    try
    {
        MMNickNativeError issue;
        if (!mm_nick_native_replace_images_utf8(fs::path(source).u8string().c_str(),
                                               fs::path(images).u8string().c_str(),
                                               fs::path(output).u8string().c_str(), &issue))
            ThrowNickNativeError(issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool StreamNickNonImageState(const std::string &source, int (*write)(void *, const void *, std::size_t),
                             void *context, std::string &error)
{
    error.clear();
    try
    {
        MMNickNativeError issue;
        if (!mm_nick_native_stream_state_utf8(fs::path(source).u8string().c_str(), write, context, &issue))
            ThrowNickNativeError(issue);
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

bool WriteNickNonImageState(const std::string &source, const std::string &output, std::string &error)
{
    error.clear();
    try
    {
        if (fs::exists(output))
            Fail("State output already exists");
        std::ofstream stream(output, std::ios::binary);
        const auto write = [](void *context, const void *bytes, std::size_t length) noexcept -> int {
            auto &file = *static_cast<std::ofstream *>(context);
            return bool(file.write(static_cast<const char *>(bytes), length));
        };
        return StreamNickNonImageState(source, write, &stream, error);
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}
} // namespace MM
