/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "iso_cache.h"
#include "mm/file_identity.hpp"
#include "mm/iso_cache_publish.h"
#include "mm/native_files.h"
#include "mm/native_iso_cache.h"
#ifndef _WIN32
#include <cerrno>
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <exception>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <thread>
namespace StudioISO
{
namespace
{
namespace fs = std::filesystem;
[[noreturn]] void Fail(const std::string &message)
{
    throw std::runtime_error(message);
}

void EnsureDirectory(const fs::path &path)
{
    int error;
    const auto result = mm_native_directory_ensure_utf8(path.u8string().c_str(), &error);
    if (result > 0)
        return;
#if defined(__GLIBCXX__) && !defined(_WIN32)
    if (!result)
        error = ENOTDIR;
    constexpr auto operation = "cannot create directories";
#else
    constexpr auto operation = "create_directories";
#endif
    throw fs::filesystem_error(operation, path, MM::NativeFileError(error));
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

    void WriteAsset(const fs::path &path, const MMIsoCacheFile *file)
    {
        switch (mm_native_iso_cache_write_asset(&image, path.u8string().c_str(), file))
        {
        case MM_NATIVE_ISO_CACHE_WRITTEN:
            return;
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
        }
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
class CacheFiles
{
    const fs::path &parent;
    Disc &disc;
    std::string stageParent;
    std::optional<std::random_device> random;
    std::error_code renameError;
    std::exception_ptr failure;

    template <class Result, class Callback> static Result Perform(void *context, Result failed, Callback callback)
    {
        auto &self = *static_cast<CacheFiles *>(context);
        try
        {
            return callback(self);
        }
        catch (...)
        {
            if (!self.failure)
                self.failure = std::current_exception();
            return failed;
        }
    }
    static int Exists(void *context, const char *directory)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
            const auto path = self.parent / directory;
            int error;
            const auto exists = mm_native_path_exists_utf8(path.u8string().c_str(), &error);
            if (exists < 0)
#ifdef _WIN32
                throw fs::filesystem_error("exists", path, MM::NativeFileError(error));
#else
                throw MM::FileStatusError(path, error);
#endif
            return exists;
        });
    }
    static int IsLink(void *context, const char *directory)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
            const auto path = self.parent / directory;
            return mm_native_path_is_symlink_utf8(path.u8string().c_str());
        });
    }
    static int FileInfo(void *context, const char *directory, const char *name, std::size_t *bytes, int *link)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
            const auto path = self.parent / directory / fs::u8path(name);
            return mm_native_iso_cache_file_info(path.u8string().c_str(), bytes, link);
        });
    }
    static int ReadFile(void *context, const char *directory, const char *name, void *buffer, std::size_t count)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
            const auto path = self.parent / directory / fs::u8path(name);
            return mm_native_iso_cache_read_manifest(path.u8string().c_str(), buffer, count);
        });
    }
    static int Nonce(void *context, char *hex)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            if (!self.random)
                self.random.emplace();
            const auto high = (*self.random)();
            auto nonce = (std::uint64_t(high) << 32) ^ (*self.random)();
            constexpr char digits[] = "0123456789abcdef";
            for (std::size_t i = 16; i != 0; --i)
            {
                hex[i - 1] = digits[nonce & 15];
                nonce >>= 4;
            }
            hex[16] = '\0';
            return true;
        });
    }
    static int Reserve(void *context, const char *staging)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
#if defined(__GLIBCXX__) && !defined(_WIN32)
            constexpr auto operation = "cannot create directory";
#else
            constexpr auto operation = "create_directory";
#endif
            int error;
            const auto path = self.parent / staging;
            const std::unique_ptr<char, decltype(&std::free)> canonical(
                mm_native_canonical_stage_parent_utf8(self.parent.u8string().c_str(), &error), std::free);
            if (!canonical)
                throw fs::filesystem_error(operation, path, MM::NativeFileError(error));
            self.stageParent = canonical.get();
            const auto status = mm_native_directory_reserve_utf8(path.u8string().c_str(), &error);
            if (status == MM_NATIVE_DIRECTORY_ERROR)
                throw fs::filesystem_error(operation, path, MM::NativeFileError(error));
            return status == MM_NATIVE_DIRECTORY_CREATED ? 1 : 0;
        });
    }
    static int CopyFile(void *context, const char *staging, const MMIsoCacheFile *file)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            const auto path = self.parent / staging / fs::u8path(file->path);
            EnsureDirectory(path.parent_path());
            self.disc.WriteAsset(path, file);
            return true;
        });
    }
    static int MakeDirectory(void *context, const char *staging, const char *name)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            EnsureDirectory(self.parent / staging / fs::u8path(name));
            return true;
        });
    }
    static int WriteFile(void *context, const char *staging, const char *name, const void *buffer, std::size_t count)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            const auto path = self.parent / staging / fs::u8path(name);
            if (!mm_native_iso_cache_write_manifest(path.u8string().c_str(), buffer, count))
                Fail("Cannot finish ISO cache manifest");
            return true;
        });
    }
    static MMIsoCacheRename Rename(void *context, const char *staging, const char *destination)
    {
        return Perform(context, MM_ISO_CACHE_RENAME_IO, [&](CacheFiles &self) {
            const auto from = self.parent / staging, to = self.parent / destination;
#ifdef _WIN32
            int error;
            if (mm_native_directory_rename_utf8(from.u8string().c_str(), to.u8string().c_str(), &error))
                return MM_ISO_CACHE_RENAMED;
            self.renameError = MM::NativeFileError(error);
            // A scanner may briefly prevent a completed directory from being renamed.
            if (self.renameError == std::errc::permission_denied || self.renameError.value() == 32)
                return MM_ISO_CACHE_RENAME_TRANSIENT;
#else
            if (mm_native_directory_publish_utf8(from.c_str(), to.c_str()))
                return MM_ISO_CACHE_RENAMED;
            self.renameError = std::error_code(errno, std::generic_category());
#endif
            return MM_ISO_CACHE_RENAME_FAILED;
        });
    }
    static int Wait(void *context, unsigned milliseconds)
    {
        return Perform(context, 0, [&](CacheFiles &) {
            std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
            return true;
        });
    }
    static int Discard(void *context, const char *staging)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            const auto error = mm_native_iso_cache_discard(self.stageParent.c_str(), staging);
            if (error < 0)
                Fail("Cannot remove ISO cache staging directory");
            if (error)
            {
#if defined(__GLIBCXX__) && !defined(_WIN32)
                constexpr auto operation = "cannot remove all";
#else
                constexpr auto operation = "remove_all";
#endif
                throw fs::filesystem_error(operation, self.parent / staging, MM::NativeFileError(error));
            }
            return true;
        });
    }

  public:
    CacheFiles(const fs::path &directory, Disc &source) : parent(directory), disc(source) {}

    Cache Publish(const MMIsoCachePlan *plan)
    {
        const MMIsoCacheServices services = {this, Exists, IsLink, FileInfo, ReadFile, Nonce, Reserve, CopyFile,
                                             MakeDirectory, WriteFile, Rename, Wait, Discard};
        MMIsoCachePublication publication;
        switch (mm_iso_cache_publish(plan, &services, &publication))
        {
        case MM_ISO_CACHE_PUBLISHED:
            return {parent / publication.directory / "Microsoft Kids", publication.reused != 0};
        case MM_ISO_CACHE_PUBLISH_IO:
            if (failure)
                std::rethrow_exception(failure);
            Fail("Cannot prepare ISO cache");
        case MM_ISO_CACHE_PUBLISH_MEMORY:
            throw std::bad_alloc();
        case MM_ISO_CACHE_GENERATIONS_EXHAUSTED:
            Fail("Too many incomplete ISO caches; select another cache directory");
        case MM_ISO_CACHE_STAGES_EXHAUSTED:
            Fail("Cannot create ISO cache staging directory");
        case MM_ISO_CACHE_RENAME_EXHAUSTED:
            Fail("Cannot publish ISO cache: " + renameError.message());
        }
        Fail("Cannot prepare ISO cache");
    }
};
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
    EnsureDirectory(cache);
    return CacheFiles(cache, disc).Publish(plan.get());
}
} // namespace StudioISO
