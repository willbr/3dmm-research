/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "iso_cache.h"
#include "mm/iso_cache_publish.h"
#ifndef _WIN32
#include "mm/native_files.h"
#include <cerrno>
#endif
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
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
std::string Lower(std::string value)
{
    for (auto &c : value)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return value;
}
bool Leaf(const std::string &name)
{
    return mm_iso_leaf(name.data(), name.size()) != 0;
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

std::uint64_t SectorOffset(MMU32 sector)
{
    return std::uint64_t(sector) * MM_ISO_SECTOR_BYTES;
}

class Disc
{
    std::ifstream file;
    std::uint64_t bytes;
    MMWide imageBytes;
    MMIsoRecord root;
    bool ReadAt(std::uint64_t offset, void *destination, std::size_t count)
    {
        file.clear();
        file.seekg(static_cast<std::streamoff>(offset));
        return bool(file.read(static_cast<char *>(destination), static_cast<std::streamsize>(count)));
    }
    static int ReadSector(void *context, MMU32 sector, unsigned char *destination)
    {
        return static_cast<Disc *>(context)->ReadAt(SectorOffset(sector), destination, MM_ISO_SECTOR_BYTES);
    }

  public:
    explicit Disc(const fs::path &path) : file(path, std::ios::binary), bytes(fs::file_size(path))
    {
        if (!file)
            Fail("Cannot read ISO image");
        // A 32-bit ISO sector plus a 32-bit byte count always fits below INT64_MAX.
        const auto limit = (std::min)(bytes, std::uint64_t(INT64_MAX));
        imageBytes = {MMU32(limit), MMI32(limit >> 32)};
        const auto result = mm_iso_read_root(imageBytes, ReadSector, this, &root);
        if (result != MM_ISO_OK)
            FailDecode(result);
    }
    void Read(std::uint64_t offset, void *destination, std::size_t count)
    {
        if (offset > bytes || count > bytes - offset)
            Fail("ISO read extends beyond the image");
        if (!ReadAt(offset, destination, count))
            Fail("Cannot read ISO contents");
    }
    std::vector<MMIsoRecord> List(const MMIsoRecord &directory)
    {
        if (!directory.directory || directory.bytes > MM_ISO_DIRECTORY_MAX_BYTES)
            Fail("Invalid ISO directory");
        std::vector<unsigned char> data(static_cast<std::size_t>(directory.bytes));
        if (!data.empty())
            Read(SectorOffset(directory.sector), data.data(), data.size());
        std::vector<MMIsoRecord> entries;
        std::set<std::string> names;
        std::size_t offset = 0;
        for (;;)
        {
            MMIsoRecord record;
            const auto result = mm_iso_next_record(imageBytes, data.data(), data.size(), &offset, &record);
            if (result == MM_ISO_END)
                break;
            if (result != MM_ISO_OK)
                FailDecode(result);
            if (!names.insert(Lower(record.name)).second || entries.size() >= 4096)
                Fail("Ambiguous or excessive ISO directory entries");
            entries.push_back(record);
        }
        return entries;
    }
    std::vector<MMIsoRecord> Root()
    {
        return List(root);
    }
};
class CacheFiles
{
    const fs::path &parent;
    Disc &disc;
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
        return Perform(context, -1, [&](CacheFiles &self) { return fs::exists(self.parent / directory); });
    }
    static int IsLink(void *context, const char *directory)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
            std::error_code error;
            return fs::is_symlink(self.parent / directory, error);
        });
    }
    static int FileInfo(void *context, const char *directory, const char *name, std::size_t *bytes, int *link)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
            auto path = self.parent / directory / fs::u8path(name);
            std::error_code error;
            if (link && (*link = fs::is_symlink(path, error)))
                return true;
            if (!fs::is_regular_file(path, error))
                return false;
            const auto size = fs::file_size(path, error);
            if (error || size > SIZE_MAX)
                return false;
            *bytes = static_cast<std::size_t>(size);
            return true;
        });
    }
    static int ReadFile(void *context, const char *directory, const char *name, void *buffer, std::size_t count)
    {
        return Perform(context, -1, [&](CacheFiles &self) {
            std::ifstream input(self.parent / directory / fs::u8path(name), std::ios::binary);
            return input.read(static_cast<char *>(buffer), static_cast<std::streamsize>(count)) &&
                   input.peek() == std::char_traits<char>::eof() && !input.bad();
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
        return Perform(context, -1, [&](CacheFiles &self) { return fs::create_directory(self.parent / staging); });
    }
    static int CopyFile(void *context, const char *staging, const MMIsoCacheFile *file)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            auto path = self.parent / staging / fs::u8path(file->path);
            fs::create_directories(path.parent_path());
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            if (!output)
                Fail("Cannot create ISO cache file");
            std::array<char, 1024 * 128> buffer;
            for (std::size_t offset = 0; offset < file->bytes;)
            {
                const auto count = (std::min)(file->bytes - offset, buffer.size());
                if (file->data)
                    output.write(reinterpret_cast<const char *>(file->data + offset), count);
                else
                {
                    self.disc.Read(SectorOffset(file->sector) + offset, buffer.data(), count);
                    output.write(buffer.data(), count);
                }
                if (!output)
                    Fail("Cannot write ISO cache file");
                offset += count;
            }
            output.close();
            if (!output)
                Fail("Cannot finish ISO cache file");
            return true;
        });
    }
    static int MakeDirectory(void *context, const char *staging, const char *name)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            fs::create_directories(self.parent / staging / fs::u8path(name));
            return true;
        });
    }
    static int WriteFile(void *context, const char *staging, const char *name, const void *buffer, std::size_t count)
    {
        return Perform(context, 0, [&](CacheFiles &self) {
            std::ofstream output(self.parent / staging / fs::u8path(name), std::ios::binary);
            output.write(static_cast<const char *>(buffer), static_cast<std::streamsize>(count));
            output.close();
            if (!output)
                Fail("Cannot finish ISO cache manifest");
            return true;
        });
    }
    static MMIsoCacheRename Rename(void *context, const char *staging, const char *destination)
    {
        return Perform(context, MM_ISO_CACHE_RENAME_IO, [&](CacheFiles &self) {
            const auto from = self.parent / staging, to = self.parent / destination;
#ifdef _WIN32
            fs::rename(from, to, self.renameError);
            if (!self.renameError)
                return MM_ISO_CACHE_RENAMED;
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
            fs::remove_all(self.parent / staging);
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
    std::map<std::string, MMIsoRecord> entries;
    for (const auto &folder : disc.Root())
        if (folder.directory && Lower(folder.name) == Lower(directory))
            for (const auto &entry : disc.List(folder))
                entries.emplace(Lower(entry.name), entry);
    std::map<std::string, std::vector<unsigned char>> result;
    for (const auto &name : names)
    {
        if (!Leaf(name))
            Fail("Invalid requested ISO filename");
        auto found = entries.find(Lower(name));
        if (found == entries.end() || found->second.directory || !found->second.bytes ||
            found->second.bytes > 256 * 1024 * 1024)
            Fail("Missing or invalid ISO file: " + name);
        auto &data = result[name];
        data.resize(std::size_t(found->second.bytes));
        disc.Read(SectorOffset(found->second.sector), data.data(), data.size());
    }
    return result;
}
Cache Prepare(const fs::path &image, const fs::path &cacheDirectory, const std::vector<Supplement> &supplements,
              ProductNames names)
{
    const auto source = fs::canonical(image);
    const auto cache = fs::absolute(cacheDirectory).lexically_normal();
    Disc disc(source);
    std::unique_ptr<MMIsoCachePlan, decltype(&mm_iso_cache_plan_destroy)> plan(
        mm_iso_cache_plan_create(names == ProductNames::Lowercase), mm_iso_cache_plan_destroy);
    if (!plan)
        throw std::bad_alloc();
    for (const auto &folder : disc.Root())
    {
        const auto kind = mm_iso_cache_folder(&folder);
        if (kind != MM_ISO_CACHE_SKIP)
            for (const auto &file : disc.List(folder))
                CheckPlan(mm_iso_cache_add_file(plan.get(), kind, &file));
    }
    if (const auto missing = mm_iso_cache_missing_file(plan.get()))
        Fail(std::string("ISO does not contain the retail 3D Movie Maker file ") + missing);

    const auto sourcePath = source.u8string();
    const auto sourceSize = std::to_string(fs::file_size(source));
    const auto sourceStamp = std::to_string(static_cast<long long>(fs::last_write_time(source).time_since_epoch().count()));
    std::vector<MMIsoCacheSupplement> inputs;
    inputs.reserve(supplements.size());
    for (const auto &supplement : supplements)
        inputs.push_back({supplement.name.data(), supplement.name.size(), supplement.data, supplement.bytes});
    CheckPlan(mm_iso_cache_finish(plan.get(), sourcePath.c_str(), sourceSize.c_str(), sourceStamp.c_str(), inputs.data(),
                                 inputs.size()));
    fs::create_directories(cache);
    return CacheFiles(cache, disc).Publish(plan.get());
}
} // namespace StudioISO
