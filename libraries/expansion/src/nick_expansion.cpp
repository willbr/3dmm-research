/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/nick_expansion.h"
#include "mm/stock_iso_diagnostics.h"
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
struct NativeError : MMNickNativeError
{
    ~NativeError() { std::free(path); }
};

struct ArchivePaths
{
    const std::string sourceName, secondaryName, outputName;
    NativeError nativeIssue{};
    MMNickNativePaths native;

    ArchivePaths(const fs::path &source, const fs::path &secondary, const fs::path &destination)
        : sourceName(source.u8string()), secondaryName(secondary.u8string()),
          outputName(destination.u8string()),
          native{sourceName.c_str(), secondaryName.c_str(), outputName.c_str(), &nativeIssue}
    {}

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

[[noreturn]] void ThrowNickNativeError(const MMNickNativeError &error)
{
    const std::unique_ptr<char, decltype(&std::free)> message(mm_nick_native_error_message(&error), std::free);
    if (!message)
        throw std::bad_alloc();
    throw std::runtime_error(message.get());
}

bool ConvertNickExpansion(const std::string &source, const std::string &baseResources, const std::string &output,
                          NickConversionStats &stats, std::string &error)
{
    stats = {};
    error.clear();
    try
    {
        MMNickReconstructionStats converted;
        NativeError issue{};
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
        NativeError issue{};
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
        NativeError issue{};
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
        NativeError issue{};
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
