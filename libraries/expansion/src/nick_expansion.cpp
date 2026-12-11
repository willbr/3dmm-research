/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/nick_expansion.h"
#include "mm/file_identity.hpp"
#include "nick_native_paths.h"
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <set>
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
    const fs::path output;
    const std::string sourceName, secondaryName, outputName;
    MMNickNativeError nativeIssue{};
    MMNickNativePaths native;
    std::exception_ptr failure;

    ArchivePaths(const fs::path &source, const fs::path &secondary, const fs::path &destination)
        : output(destination), sourceName(source.u8string()), secondaryName(secondary.u8string()),
          outputName(destination.u8string()),
          native{sourceName.c_str(), secondaryName.c_str(), outputName.c_str(), &nativeIssue}
    {}

    ~ArchivePaths() { std::free(nativeIssue.path); }

    static int WriteImage(void *context, const char *name, const void *bytes, MMU32 length) noexcept
    {
        auto &paths = *static_cast<ArchivePaths *>(context);
        try
        {
            std::ofstream stream(paths.output / name, std::ios::binary);
            if (length)
                stream.write(static_cast<const char *>(bytes), length);
            return bool(stream);
        }
        catch (...)
        {
            paths.failure = std::current_exception();
            return 0;
        }
    }

    MMNickReconstructionHost Host()
    {
        return mm_nick_native_host(&native);
    }

    void Check(bool ok, const MMNickReconstructionError &issue)
    {
        if (failure)
            std::rethrow_exception(failure);
        if (!ok)
        {
            mm_nick_native_capture_error(&native, &issue);
            ThrowNickNativeError(nativeIssue);
        }
    }
};

struct FixupFiles
{
    ArchivePaths &paths;
    fs::path directory;
    std::set<std::string> pending;

    static int Size(void *context, const char *name, MMU32 *length) noexcept
    {
        auto &files = *static_cast<FixupFiles *>(context);
        try
        {
            if (!files.pending.erase(name))
                return 0;
            const auto bytes = fs::file_size(files.directory / name);
            const auto limit = (std::numeric_limits<MMU32>::max)();
            *length = bytes > limit ? limit : static_cast<MMU32>(bytes);
            return 1;
        }
        catch (...)
        {
            files.paths.failure = std::current_exception();
            return -1;
        }
    }

    static int Read(void *context, const char *name, void *bytes, MMU32 length) noexcept
    {
        auto &files = *static_cast<FixupFiles *>(context);
        try
        {
            std::ifstream stream(files.directory / name, std::ios::binary);
            return bool(stream.read(static_cast<char *>(bytes), length));
        }
        catch (...)
        {
            files.paths.failure = std::current_exception();
            return 0;
        }
    }

    static int HasPending(void *context) noexcept
    {
        return !static_cast<FixupFiles *>(context)->pending.empty();
    }
};

void EmptyDirectory(const fs::path &path)
{
    if (!fs::is_directory(path) || !fs::is_empty(path))
        Fail("Output must be an existing empty directory");
}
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
        Fail("Conversion output must be an existing empty directory");
    case MM_NICK_NATIVE_STAGE_SCAN:
#if defined(__GLIBCXX__) && !defined(_WIN32)
        throw fs::filesystem_error("cannot check if file is empty", fs::u8path(path.get()), native);
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error("in directory_iterator::directory_iterator(...)", fs::u8path(path.get()), native);
#else
        throw fs::filesystem_error("is_empty", fs::u8path(path.get()), native);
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
        EmptyDirectory(output);
        ArchivePaths paths{source, {}, output};
        const auto host = paths.Host();
        const auto profile = mm_nick_native_profile();
        MMNickReconstructionError issue;
        paths.Check(mm_nick_export_images(&host, &profile, ArchivePaths::WriteImage, &paths, &issue), issue);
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
        EmptyDirectory(output);
        ArchivePaths paths{source, {}, output};
        FixupFiles files{paths, images, {}};
        for (const auto &entry : fs::directory_iterator(files.directory))
        {
            if (!entry.is_regular_file() || entry.is_symlink())
                Fail("Unexpected image fixup input");
            files.pending.insert(entry.path().filename().string());
        }
        const auto host = paths.Host();
        const auto profile = mm_nick_native_profile();
        const MMNickFixupHost fixups{&files, FixupFiles::Size, FixupFiles::Read, FixupFiles::HasPending};
        MMNickReconstructionError issue;
        paths.Check(mm_nick_replace_images(&host, &profile, &fixups, &issue), issue);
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
        ArchivePaths paths{source, {}, {}};
        const auto host = paths.Host();
        const auto profile = mm_nick_native_profile();
        MMNickReconstructionError issue;
        paths.Check(mm_nick_write_state(&host, &profile, write, context, &issue), issue);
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
