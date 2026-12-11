/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "iso_cache.h"
#include "mm/file_identity.hpp"
#include "mm/native_iso_cache.h"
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
void CheckPlan(MMIsoCacheResult result)
{
    switch (result)
    {
    case MM_ISO_CACHE_OK:
        return;
    case MM_ISO_CACHE_MEMORY:
        throw std::bad_alloc();
    case MM_ISO_CACHE_DUPLICATE:
        Fail("Duplicate retail file in ISO");
    case MM_ISO_CACHE_BAD_SUPPLEMENT:
        Fail("Invalid supplemental cache file");
    case MM_ISO_CACHE_SUPPLEMENT_CONFLICT:
        Fail("Supplement would replace an ISO asset");
    }
}

using CachePlan = std::unique_ptr<MMIsoCachePlan, decltype(&mm_iso_cache_plan_destroy)>;

class Disc
{
    MMNativeIsoImage image{};

  public:
    explicit Disc(const fs::path &path)
    {
        int sizeError;
        const auto result = mm_native_iso_open(&image, path.u8string().c_str(), &sizeError);
        if (sizeError)
            throw MM::FileMetadataError(path, true, sizeError);
        if (result != MM_ISO_OK)
            FailDecode(result);
    }
    ~Disc() { mm_native_iso_close(&image); }
    Disc(const Disc &) = delete;
    Disc &operator=(const Disc &) = delete;

    MMIsoCachePublishResult Publish(const MMIsoCachePlan *plan, const char *directory, char **root, int *reused,
                                    MMNativeIsoCacheFailure *failure) const
    {
        return mm_native_iso_cache_publish(plan, &image, directory, root, reused, failure);
    }
    MMIsoResult ReadMembers(const MMIsoMemberRequests &requests, std::size_t &failed)
    {
        return mm_iso_read_members(image.range.length, mm_native_input_read_at, &image.range, &image.root,
                                   &requests, &failed);
    }
    CachePlan ScanCache(ProductNames names)
    {
        MMIsoCachePlan *plan;
        const auto result = mm_iso_cache_scan_disc(names == ProductNames::Lowercase, image.range.length,
                                                   mm_native_input_read_at, &image.range, &image.root, &plan);
        if (result.directory != MM_ISO_OK)
            FailDecode(result.directory);
        CheckPlan(result.cache);
        if (result.missing_file)
            Fail(std::string("ISO does not contain the retail 3D Movie Maker file ") + result.missing_file);
        return CachePlan(plan, mm_iso_cache_plan_destroy);
    }
};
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

Cache PublishCache(const Disc &disc, const MMIsoCachePlan *plan, const fs::path &directory)
{
    MMNativeIsoCacheFailure failure;
    char *root = nullptr;
    int reused;
    const auto result = disc.Publish(plan, directory.u8string().c_str(), &root, &reused, &failure);
    const std::unique_ptr<char, decltype(&std::free)> product(root, std::free), failedPath(failure.path, std::free);
    switch (result)
    {
    case MM_ISO_CACHE_PUBLISHED:
        return {fs::u8path(product.get()), reused != 0};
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
std::map<std::string, std::vector<unsigned char>> ReadFiles(const fs::path &image, const std::string &directory,
                                                            const std::vector<std::string> &names)
{
    Disc disc(image);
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
    const auto status = disc.ReadMembers(requests, failed);
    if (host.error)
        std::rethrow_exception(host.error);
    if (status == MM_ISO_REQUEST_FILE)
        Fail("Missing or invalid ISO file: " + names[failed]);
    if (status != MM_ISO_OK)
        FailDecode(status);
    return result;
}
Cache Prepare(const fs::path &image, const fs::path &cacheDirectory, const std::vector<Supplement> &supplements,
              ProductNames names)
{
    const auto sourcePath = MM::ResolveFilePath(image, false);
    const auto source = fs::u8path(sourcePath.get());
    const auto cache = fs::absolute(cacheDirectory).lexically_normal();
    Disc disc(source);
    auto plan = disc.ScanCache(names);

    const auto identity = MM::ReadFileMetadata(source, sourcePath.get(), MM::ISOFileClock);
    std::vector<MMIsoCacheSupplement> inputs;
    inputs.reserve(supplements.size());
    for (const auto &supplement : supplements)
        inputs.push_back({supplement.name.data(), supplement.name.size(), supplement.data, supplement.bytes});
    CheckPlan(mm_iso_cache_finish(plan.get(), sourcePath.get(), identity.size, identity.modified, inputs.data(),
                                 inputs.size()));
    return PublishCache(disc, plan.get(), cache);
}
} // namespace StudioISO
