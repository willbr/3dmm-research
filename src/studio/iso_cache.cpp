/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "iso_cache.h"
#include "mm/iso_cache_plan.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <sstream>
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
std::string Hex(std::uint64_t hash)
{
    std::ostringstream result;
    result << std::hex << std::setfill('0') << std::setw(16) << hash;
    return result.str();
}
std::string ReadText(const fs::path &path)
{
    std::error_code error;
    const auto bytes = fs::file_size(path, error);
    if (error || bytes > 1024 * 1024 || !fs::is_regular_file(path, error))
        return {};
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return {};
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
bool Complete(const fs::path &root, const MMIsoCachePlan *plan)
{
    std::error_code error;
    if (fs::is_symlink(root, error) || ReadText(root / ".complete-v1") != mm_iso_cache_manifest(plan))
        return false;
    for (std::size_t index = 0; index < mm_iso_cache_file_count(plan); ++index)
    {
        const auto &file = *mm_iso_cache_file_at(plan, index);
        const auto path = root / fs::u8path(file.path);
        if (fs::is_symlink(path, error) || !fs::is_regular_file(path, error) || fs::file_size(path, error) != file.bytes ||
            error)
            return false;
    }
    return true;
}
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
    const auto prefix = std::string("retail-v1-") + mm_iso_cache_key(plan.get());
    fs::create_directories(cache);
    fs::path destination;
    for (unsigned generation = 0; generation < 1000; ++generation)
    {
        destination = cache / (prefix + (generation ? "-" + std::to_string(generation) : ""));
        if (!fs::exists(destination))
            break;
        if (Complete(destination, plan.get()))
            return {destination / "Microsoft Kids", true};
        if (generation == 999)
            Fail("Too many incomplete ISO caches; select another cache directory");
    }
    // A private staging directory lets concurrent launches prepare safely.
    // No existing cache (which may contain user-edited samples) is deleted.
    fs::path staging;
    std::random_device random;
    for (unsigned attempt = 0; attempt < 100; ++attempt)
    {
        staging = cache / (".partial-" + prefix + "-" + Hex((std::uint64_t(random()) << 32) ^ random()));
        if (fs::create_directory(staging))
            break;
        if (attempt == 99)
            Fail("Cannot create ISO cache staging directory");
    }
    try
    {
        std::array<char, 1024 * 128> buffer;
        for (std::size_t index = 0; index < mm_iso_cache_file_count(plan.get()); ++index)
        {
            const auto &file = *mm_iso_cache_file_at(plan.get(), index);
            const auto path = staging / fs::u8path(file.path);
            fs::create_directories(path.parent_path());
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            if (!output)
                Fail("Cannot create ISO cache file");
            for (std::uint64_t offset = 0; offset < file.bytes;)
            {
                const auto count =
                    static_cast<std::size_t>((std::min)(file.bytes - offset, std::uint64_t(buffer.size())));
                if (file.data)
                    output.write(reinterpret_cast<const char *>(file.data + offset), count);
                else
                {
                    disc.Read(SectorOffset(file.sector) + offset, buffer.data(), count);
                    output.write(buffer.data(), count);
                }
                if (!output)
                    Fail("Cannot write ISO cache file");
                offset += count;
            }
            output.close();
            if (!output)
                Fail("Cannot finish ISO cache file");
        }
        fs::create_directories(staging / "Microsoft Kids/Users/Melanie");
        std::ofstream marker(staging / ".complete-v1", std::ios::binary);
        marker << mm_iso_cache_manifest(plan.get());
        marker.close();
        if (!marker)
            Fail("Cannot finish ISO cache manifest");
#ifdef _WIN32
        unsigned publicationRetries = 0;
#endif
        for (unsigned race = 0;; ++race)
        {
            std::error_code error;
            fs::rename(staging, destination, error);
            if (!error)
                return {destination / "Microsoft Kids", false};
#ifdef _WIN32
            // A scanner may briefly hold a newly extracted file without delete
            // sharing, preventing its parent directory from being renamed.
            if (!fs::exists(destination) && (error == std::errc::permission_denied || error.value() == 32) &&
                publicationRetries++ < 20)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                continue;
            }
#endif
            if (!fs::exists(destination) || race >= 1000)
                Fail("Cannot publish ISO cache: " + error.message());
            if (Complete(destination, plan.get()))
            {
                fs::remove_all(staging);
                return {destination / "Microsoft Kids", true};
            }
            destination = cache / (prefix + "-concurrent-" + std::to_string(race));
        }
    }
    catch (...)
    {
        std::error_code ignored;
        fs::remove_all(staging, ignored); // Only the private directory created above.
        throw;
    }
}
} // namespace StudioISO
