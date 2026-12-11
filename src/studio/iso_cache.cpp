/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "iso_cache.h"
#include "mm/file_identity.hpp"
#include "iso_cache_host.hpp"
#include <cerrno>
#include <cstdlib>
#include <exception>
#include <map>
#include <memory>
#include <stdexcept>
namespace StudioISO
{
namespace
{
namespace fs = std::filesystem;
[[noreturn]] void Fail(const std::string &message)
{
    throw std::runtime_error(message);
}

[[noreturn]] void FailDecode(MMIsoResult result)
{
    switch (result)
    {
    case MM_ISO_SHORT_IMAGE:
        Fail("Cannot read ISO image");
    case MM_ISO_READ_FAILED:
        Fail("Cannot read ISO contents");
    case MM_ISO_SIGNATURE:
        Fail("Expected an ISO 9660 image");
    case MM_ISO_SECTOR_SIZE:
        Fail("Unsupported ISO sector size");
    case MM_ISO_TRUNCATED:
        Fail("ISO image is truncated");
    case MM_ISO_NO_PRIMARY:
        Fail("ISO primary volume descriptor is missing");
    case MM_ISO_RECORD:
        Fail("Unsupported or corrupt ISO directory record");
    case MM_ISO_ENDIAN:
        Fail("Inconsistent ISO directory record");
    case MM_ISO_EXTENT:
        Fail("ISO file extends beyond the image");
    case MM_ISO_VERSION:
        Fail("Unsupported ISO file version");
    case MM_ISO_FILENAME:
        Fail("Unsafe ISO filename");
    case MM_ISO_MEMORY:
        throw std::bad_alloc();
    case MM_ISO_DIRECTORY_SIZE:
        Fail("Invalid ISO directory");
    case MM_ISO_DIRECTORY_ENTRIES:
        Fail("Ambiguous or excessive ISO directory entries");
    case MM_ISO_REQUEST_NAME:
        Fail("Invalid requested ISO filename");
    case MM_ISO_REQUEST_FILE:
    case MM_ISO_OK:
    case MM_ISO_END:
        break;
    }
    Fail("Cannot decode ISO contents");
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
#ifdef _WIN32
        throw fs::filesystem_error("exists", fs::u8path(failure.path), error);
#else
        throw MM::FileStatusError(fs::u8path(failure.path), failure.native_error);
#endif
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
const char *CacheParent::Resolve(void *context) noexcept
{
    auto &parent = *static_cast<CacheParent *>(context);
    try
    {
        parent.path = fs::absolute(parent.directory).lexically_normal().u8string();
        return parent.path.c_str();
    }
    catch (...)
    {
        parent.error = std::current_exception();
        return nullptr;
    }
}

std::map<std::string, std::vector<unsigned char>> ReadFiles(const fs::path &image, const std::string &directory,
                                                            const std::vector<std::string> &names)
{
    std::map<std::string, std::vector<unsigned char>> result;
    struct MemberBuffers
    {
        const std::vector<std::string> &names;
        decltype(result) &files;
        std::exception_ptr error;
    } host{names, result, {}};
    const MMIsoMemberRequests requests{directory.data(), directory.size(), names.size(), &host,
        [](void *context, std::size_t index, std::size_t *length) noexcept {
            const auto &name = static_cast<MemberBuffers *>(context)->names[index];
            *length = name.size();
            return name.data();
        },
        [](void *context, std::size_t index, std::size_t bytes) noexcept -> void * {
            auto &host = *static_cast<MemberBuffers *>(context);
            try
            {
                auto &data = host.files[host.names[index]];
                data.resize(bytes);
                return data.data();
            }
            catch (...) { host.error = std::current_exception(); return nullptr; }
        }};
    std::size_t failed;
    int sizeError;
    const auto status = mm_native_iso_read_members_utf8(image.u8string().c_str(), &requests, &failed, &sizeError);
    if (host.error)
        std::rethrow_exception(host.error);
    if (status != MM_ISO_OK)
        FailRead(status, image, sizeError, status == MM_ISO_REQUEST_FILE ? names[failed].c_str() : nullptr);
    return result;
}

[[noreturn]] void FailRead(MMIsoResult result, const fs::path &image, int sizeError, const char *failedMember)
{
    if (sizeError)
        throw MM::FileMetadataError(image, true, sizeError);
    if (result == MM_ISO_REQUEST_FILE)
        Fail(std::string("Missing or invalid ISO file: ") + failedMember);
    FailDecode(result);
}
Cache Prepare(const fs::path &image, const fs::path &cacheDirectory, const std::vector<Supplement> &supplements,
              ProductNames names)
{
    CacheParent parent{cacheDirectory, {}, {}};
    const auto sourcePath = image.u8string();
    std::vector<MMIsoCacheSupplement> inputs;
    inputs.reserve(supplements.size());
    for (const auto &supplement : supplements)
        inputs.push_back({supplement.name.data(), supplement.name.size(), supplement.data, supplement.bytes});
    const MMNativeIsoCacheRequest request{sourcePath.c_str(), nullptr, CacheParent::Resolve, &parent, inputs.data(),
                                          inputs.size(), MM::ISOFileClock, names == ProductNames::Lowercase,
                                          MM::ISOFileClock == MM_FILE_CLOCK_GNU_NANOSECONDS};
    MMNativeIsoCachePrepareFailure failure;
    char *root = nullptr;
    int reused;
    const auto result = mm_native_iso_cache_prepare(&request, &root, &reused, &failure);
    const std::unique_ptr<char, decltype(&std::free)> product(root, std::free), source(failure.source, std::free),
        failedPath(failure.output.path, std::free);
    if (result != MM_NATIVE_ISO_CACHE_PREPARED)
        FailPrepare(result, failure, image, parent.error);
    return {fs::u8path(product.get()), reused != 0};
}

[[noreturn]] void FailPrepare(MMNativeIsoCachePrepareResult result, const MMNativeIsoCachePrepareFailure &failure,
                              const fs::path &image, const std::exception_ptr &parentError)
{
    switch (result)
    {
    case MM_NATIVE_ISO_CACHE_PREPARED:
        break;
    case MM_NATIVE_ISO_CACHE_PREPARE_MEMORY:
        throw std::bad_alloc();
    case MM_NATIVE_ISO_CACHE_PREPARE_SOURCE:
        throw MM::CanonicalFileError(image, failure.native_error);
    case MM_NATIVE_ISO_CACHE_PREPARE_PARENT:
        if (parentError)
            std::rethrow_exception(parentError);
        break;
    case MM_NATIVE_ISO_CACHE_PREPARE_DECODE:
        FailDecode(failure.scan.directory);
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
} // namespace StudioISO
