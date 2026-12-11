/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "iso_cache_host.hpp"
#include "iso_cache_diagnostics.h"
#include "mm/file_identity.hpp"
#include "mm/iso_diagnostics.hpp"
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <new>
#include <stdexcept>
#include <string>
#include <system_error>
namespace StudioISO
{
namespace
{
namespace fs = std::filesystem;
[[noreturn]] void Fail(const std::string &message)
{
    throw std::runtime_error(message);
}

[[noreturn]] void FailPlan(MMIsoCacheResult result)
{
    switch (result)
    {
    case MM_ISO_CACHE_OK:
        break;
    case MM_ISO_CACHE_MEMORY:
        throw std::bad_alloc();
    case MM_ISO_CACHE_DUPLICATE:
        Fail("Duplicate retail file in ISO");
    case MM_ISO_CACHE_BAD_SUPPLEMENT:
        Fail("Invalid supplemental cache file");
    case MM_ISO_CACHE_SUPPLEMENT_CONFLICT:
        Fail("Supplement would replace an ISO asset");
    }
    Fail("Cannot prepare ISO cache");
}

[[noreturn]] void FailAsset(MMNativeIsoCacheOutput result)
{
    switch (result)
    {
    case MM_NATIVE_ISO_CACHE_CREATE_ERROR:
        Fail("Cannot create ISO cache file");
    case MM_NATIVE_ISO_CACHE_EXTENT_ERROR:
        Fail("ISO read extends beyond the image");
    case MM_NATIVE_ISO_CACHE_READ_ERROR:
        Fail("Cannot read ISO contents");
    case MM_NATIVE_ISO_CACHE_WRITE_ERROR:
        Fail("Cannot write ISO cache file");
    case MM_NATIVE_ISO_CACHE_CLOSE_ERROR:
        Fail("Cannot finish ISO cache file");
    case MM_NATIVE_ISO_CACHE_WRITTEN:
        Fail("Cannot prepare ISO cache");
    }
    Fail("Cannot prepare ISO cache");
}

[[noreturn]] void FailPublicationIO(const MMNativeIsoCacheFailure &failure)
{
    const auto error = MM::NativeFileError(failure.native_error);
#if defined(__GLIBCXX__) && !defined(_WIN32)
    constexpr auto create = "cannot create directory";
    constexpr auto createParents = "cannot create directories";
    constexpr auto remove = "cannot remove all";
#else
    constexpr auto create = "create_directory";
    constexpr auto createParents = "create_directories";
    constexpr auto remove = "remove_all";
#endif
    switch (failure.operation)
    {
    case MM_NATIVE_ISO_CACHE_EXISTS:
        FailPathStatus(failure.path, failure.native_error);
    case MM_NATIVE_ISO_CACHE_CREATE_PARENT:
#if defined(__GLIBCXX__) && !defined(_WIN32)
        if (failure.occupied_leaf)
            throw fs::filesystem_error(createParents, fs::u8path(failure.path), MM::NativeFileError(ENOTDIR));
#endif
        throw fs::filesystem_error(createParents, fs::u8path(failure.path), error);
    case MM_NATIVE_ISO_CACHE_RESERVE:
        throw fs::filesystem_error(create, fs::u8path(failure.path), error);
    case MM_NATIVE_ISO_CACHE_ASSET:
        FailAsset(failure.asset_error);
    case MM_NATIVE_ISO_CACHE_MANIFEST:
        Fail("Cannot finish ISO cache manifest");
    case MM_NATIVE_ISO_CACHE_DISCARD:
        if (!failure.path)
            Fail("Cannot remove ISO cache staging directory");
        throw fs::filesystem_error(remove, fs::u8path(failure.path), error);
    case MM_NATIVE_ISO_CACHE_NONCE_OPEN:
#if defined(__GLIBCXX__) && !defined(_WIN32)
        Fail("random_device::random_device(const std::string&): device not available");
#else
        throw std::system_error(error, "random_device failed to open /dev/urandom");
#endif
    case MM_NATIVE_ISO_CACHE_NONCE_READ:
#ifdef _WIN32
        throw std::out_of_range("invalid random_device value");
#elif defined(__GLIBCXX__)
        Fail("random_device could not be read");
#else
        throw std::system_error(error, "random_device failed to read /dev/urandom");
#endif
    case MM_NATIVE_ISO_CACHE_DIAGNOSTIC_MEMORY:
        throw std::bad_alloc();
    case MM_NATIVE_ISO_CACHE_NO_FAILURE:
        break;
    }
    Fail("Cannot prepare ISO cache");
}

[[noreturn]] void FailPublication(MMIsoCachePublishResult result, const MMNativeIsoCacheFailure &failure)
{
    switch (result)
    {
    case MM_ISO_CACHE_PUBLISHED:
        break;
    case MM_ISO_CACHE_PUBLISH_IO:
        FailPublicationIO(failure);
    case MM_ISO_CACHE_PUBLISH_MEMORY:
        throw std::bad_alloc();
    case MM_ISO_CACHE_GENERATIONS_EXHAUSTED:
        Fail("Too many incomplete ISO caches; select another cache directory");
    case MM_ISO_CACHE_STAGES_EXHAUSTED:
        Fail("Cannot create ISO cache staging directory");
    case MM_ISO_CACHE_RENAME_EXHAUSTED:
        Fail("Cannot publish ISO cache: " + MM::NativeFileError(failure.rename_error).message());
    }
    Fail("Cannot prepare ISO cache");
}

} // namespace

[[noreturn]] void FailPrepare(MMNativeIsoCachePrepareResult result, const MMNativeIsoCachePrepareFailure &failure,
                             const char *image, const char *parent)
{
    switch (result)
    {
    case MM_NATIVE_ISO_CACHE_PREPARED:
        break;
    case MM_NATIVE_ISO_CACHE_PREPARE_MEMORY:
        throw std::bad_alloc();
    case MM_NATIVE_ISO_CACHE_PREPARE_SOURCE:
        throw MM::CanonicalFileError(fs::u8path(image), failure.native_error);
    case MM_NATIVE_ISO_CACHE_PREPARE_PARENT:
        if (failure.native_error)
            throw fs::filesystem_error("absolute", fs::u8path(parent), MM::NativeFileError(failure.native_error));
        break;
    case MM_NATIVE_ISO_CACHE_PREPARE_DECODE:
        MM::ThrowIsoDecodeError(failure.scan.directory);
    case MM_NATIVE_ISO_CACHE_PREPARE_SIZE:
    case MM_NATIVE_ISO_CACHE_PREPARE_TIME:
        throw MM::FileMetadataError(fs::u8path(failure.source), result == MM_NATIVE_ISO_CACHE_PREPARE_SIZE,
                                    failure.native_error);
    case MM_NATIVE_ISO_CACHE_PREPARE_PLAN:
        FailPlan(failure.scan.cache);
    case MM_NATIVE_ISO_CACHE_PREPARE_REQUIRED:
        Fail(std::string("ISO does not contain the retail 3D Movie Maker file ") + failure.scan.missing_file);
    case MM_NATIVE_ISO_CACHE_PREPARE_PUBLICATION:
        FailPublication(failure.publication, failure.output);
    }
    Fail("Cannot prepare ISO cache");
}

[[noreturn]] void FailPathStatus(const char *path, int error)
{
#ifdef _WIN32
    throw fs::filesystem_error("exists", fs::u8path(path), MM::NativeFileError(error));
#else
    throw MM::FileStatusError(fs::u8path(path), error);
#endif
}
} // namespace StudioISO

namespace
{
template <class Diagnose> void ReportStudioISOError(Diagnose diagnose)
{
    try
    {
        diagnose();
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "ISO content error: %s\n", error.what());
    }
    catch (...)
    {
        std::fprintf(stderr, "ISO content error: Cannot prepare ISO cache\n");
    }
}
}

MMFileClock studio_iso_file_clock(void)
{
    return MM::ISOFileClock;
}

void studio_iso_report_prepare_error(void *, const MMNativeIsoCacheRequest *request,
                                     MMNativeIsoCachePrepareResult result, const MMNativeIsoCachePrepareFailure *failure)
{
    ReportStudioISOError([&] { StudioISO::FailPrepare(result, *failure, request->image, request->parent); });
}

void studio_iso_report_asset_error(void *, const char *path, int error)
{
    ReportStudioISOError([&] { StudioISO::FailPathStatus(path, error); });
}

void studio_iso_report_conversion_error(int error)
{
    ReportStudioISOError([&] { throw std::system_error(MM::NativeFileError(error), "Cannot encode the ISO path"); });
}

void studio_iso_report_memory_error(void)
{
    ReportStudioISOError([] { throw std::bad_alloc(); });
}
