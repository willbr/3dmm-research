/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/nick_expansion.h"
#include "nick_reconstruct.h"
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>
#include "mm/archive_reader.h"
#include "mm/native_archive_file.h"

namespace MM
{
namespace
{
namespace fs = std::filesystem;
using Byte = unsigned char;
using Bytes = std::vector<Byte>;
using Key = std::pair<MMU32, MMU32>;
constexpr MMU32 colorTable = 'GLCR', studioCreator = 'SOC ';
bool ImageType(MMU32 type)
{
    return type == 'TMAP' || type == 'MBMP' || type == colorTable;
}
struct Chunk
{
    Bytes data;
    std::string name;
    bool loner = false, forest = false;
    std::vector<MMChunkChild> children;
};
using Chunks = std::map<Key, Chunk>;
using File = std::unique_ptr<MMPrivateArchive, decltype(&mm_private_archive_close)>;
[[noreturn]] void Fail(const std::string &message)
{
    throw std::runtime_error(message);
}
MMPrivateArchiveProfile ArchiveProfile()
{
#ifdef MAC
    constexpr int mac = 1;
#else
    constexpr int mac = 0;
#endif
#ifdef CHUNK_BIG_INDEX
    constexpr int expanded = 1;
#else
    constexpr int expanded = 0;
#endif
#ifdef DEBUG
    constexpr int trashUnused = 1;
#else
    constexpr int trashUnused = 0;
#endif
    // Reconstruction's canonical labels are narrow, including on wide-path builds.
    return mm_native_archive_platform_profile(mac, 0, expanded, trashUnused);
}
File OpenArchive(const fs::path &path, int mode, const MMPrivateArchiveProfile &profile)
{
    const auto absolute = fs::absolute(path);
    const auto value = absolute.string();
    if (value.size() > MM_STRING_MAX)
        Fail("Archive path exceeds the core's 255-byte limit");
#ifdef UNICODE
    return File(mm_native_private_archive_open_utf8(absolute.u8string().c_str(), mode, &profile),
                mm_private_archive_close);
#else
    return File(mm_native_private_archive_open(value.c_str(), mode, &profile), mm_private_archive_close);
#endif
}
Chunks Read(const fs::path &path)
{
    const auto profile = ArchiveProfile();
    const auto file = OpenArchive(path, MM_PRIVATE_ARCHIVE_READ, profile);
    if (!file)
        Fail("Cannot read chunky archive: " + path.string());
    const auto owner = mm_private_archive_reader(file.get());
    MMArchiveReaderOptions options = {};
    options.max_packed_bytes = MM_NICK_MAX_PAYLOAD;
    MMArchiveReader *opened;
    if (mm_archive_reader_open_owner(owner, &options, &opened) != MM_ARCHIVE_READ_OK)
        Fail("Cannot read chunky archive index: " + path.string());
    const std::unique_ptr<MMArchiveReader, decltype(&mm_archive_reader_close)> reader(opened, mm_archive_reader_close);
    const auto access = mm_archive_reader_access(reader.get());
    const auto titles = mm_native_archive_title_codec(&profile);
    Chunks chunks;
    for (MMU32 i = 0; i < access.count; ++i)
    {
        MMChunkEntry entry;
        MMReadStream payload;
        if (mm_chunk_at(&access, i, &entry) != MM_CHUNK_OK ||
            mm_archive_reader_payload(reader.get(), i, &payload) != MM_ARCHIVE_READ_OK ||
            payload.length > options.max_packed_bytes)
            Fail("Cannot decode chunk: " + path.string());
        Chunk chunk;
        chunk.data.resize(payload.length);
        if (payload.length && !mm_read_exact(&payload, 0, chunk.data.data(), payload.length))
            Fail("Cannot read chunk payload: " + path.string());
        MMMovieTitle label;
        mm_movie_title_init(&label, profile.unit);
        if (mm_archive_reader_title(reader.get(), i, &label, &titles))
            chunk.name.assign(static_cast<const char *>(mm_movie_title_text(&label)), label.count);
        chunk.loner = (entry.flags & MM_CHUNK_LONER) != 0;
        chunk.forest = (entry.flags & MM_CHUNK_FOREST) != 0;
        for (MMU32 childIndex = 0; childIndex < entry.child_count; ++childIndex)
        {
            MMChunkChild child;
            if (mm_chunk_child_at(&access, i, childIndex, &child) != MM_CHUNK_OK)
                Fail("Cannot read chunk child");
            chunk.children.push_back(child);
        }
        chunks.emplace(Key{entry.type, entry.number}, std::move(chunk));
    }
    return chunks;
}
void Write(const fs::path &path, const Chunks &chunks)
{
    if (fs::exists(path))
        Fail("Output already exists: " + path.string());
    const auto profile = ArchiveProfile();
    const auto file = OpenArchive(path, MM_PRIVATE_ARCHIVE_CREATE, profile);
    if (!file)
        Fail("Cannot create output archive: " + path.string());
    const auto writer = mm_private_archive_writer(file.get());
    const auto write = [](void *context, const MMStorageWriter *out) -> int {
        const auto bytes = static_cast<const Bytes *>(context);
        return !out->length || out->write_at(out->context, 0, bytes->data(), bytes->size());
    };
    for (const auto &entry : chunks)
    {
        auto key = entry.first;
        const auto &chunk = entry.second;
        if (mm_chunk_put_payload(&writer, key.first, key.second, chunk.data.size(), write,
                                 const_cast<Bytes *>(&chunk.data)) != MM_CHUNK_OK)
            Fail("Cannot write output chunk");
        unsigned char wire[MM_CHUNK_NAME_WIRE_BYTES];
        MMU32 count = 0;
        if (!chunk.name.empty() && !profile.legacy_name(nullptr, chunk.name.c_str(), wire, sizeof(wire), &count))
            Fail("Cannot encode output chunk name");
        const MMChunkNameValue name = {wire, count, static_cast<MMU32>(chunk.name.size())};
        if (mm_chunk_name_set_key(&writer.edit, &writer.names, key.first, key.second, &name) != MM_CHUNK_OK)
            Fail("Cannot write output chunk name");
    }
    for (const auto &entry : chunks)
    {
        auto key = entry.first;
        for (const auto &child : entry.second.children)
        {
            if (mm_chunk_adopt(&writer.edit, key.first, key.second, &child, 0) != MM_CHUNK_OK)
                Fail("Invalid output chunk link");
        }
    }
    // Clearing a loner bit deletes a chunk with no parents. Restore flags only
    // after the complete graph has been adopted, including later-sorted parents.
    for (const auto &entry : chunks)
    {
        const auto [type, number] = entry.first;
        if (mm_chunk_set_flag(&writer.edit, type, number, MM_CHUNK_FOREST, entry.second.forest) != MM_CHUNK_OK ||
            mm_chunk_set_flag(&writer.edit, type, number, MM_CHUNK_LONER, entry.second.loner) != MM_CHUNK_OK)
            Fail("Cannot write output chunk flags");
    }
    if (!mm_private_archive_save(file.get(), studioCreator))
        Fail("Cannot save output archive");
}
struct ReconstructionPaths
{
    fs::path disc, base, output;
    std::exception_ptr failure;

    fs::path Path(MMNickPathKind kind, const char *name) const
    {
        if (kind == MM_NICK_DISC_PATH)
            return disc / name;
        if (kind == MM_NICK_BASE_PATH)
            return base;
        if (kind == MM_NICK_OUTPUT_PATH)
            return output / name;
        return name;
    }

    static int HasDiscFile(void *context, const char *name) noexcept
    {
        auto &paths = *static_cast<ReconstructionPaths *>(context);
        try
        {
            return fs::is_regular_file(paths.disc / name);
        }
        catch (...)
        {
            paths.failure = std::current_exception();
            return 0;
        }
    }

    static MMPrivateArchive *Open(void *context, MMNickPathKind kind, const char *name,
                                  const MMPrivateArchiveProfile *profile) noexcept
    {
        auto &paths = *static_cast<ReconstructionPaths *>(context);
        try
        {
            const auto path = paths.Path(kind, name);
            const bool writing = kind == MM_NICK_OUTPUT_PATH;
            if (writing && fs::exists(path))
                Fail("Output already exists: " + path.string());
            return OpenArchive(path, writing ? MM_PRIVATE_ARCHIVE_CREATE : MM_PRIVATE_ARCHIVE_READ, *profile).release();
        }
        catch (...)
        {
            paths.failure = std::current_exception();
            return nullptr;
        }
    }
};
} // namespace

bool ConvertNickExpansion(const std::string &source, const std::string &baseResources, const std::string &output,
                          NickConversionStats &stats, std::string &error)
{
    stats = {};
    error.clear();
    try
    {
        if (!fs::is_directory(output) || !fs::is_empty(output))
            Fail("Conversion output must be an existing empty directory");
        ReconstructionPaths paths{source, baseResources, output, {}};
        const MMNickReconstructionHost host{&paths, ReconstructionPaths::HasDiscFile, ReconstructionPaths::Open};
        const auto profile = ArchiveProfile();
        MMNickReconstructionStats converted;
        MMNickReconstructionError issue;
        const bool ok = mm_nick_reconstruct(&host, &profile, &converted, &issue);
        stats = {converted.archives, converted.chunks, converted.images, converted.palettes};
        if (paths.failure)
            std::rethrow_exception(paths.failure);
        if (!ok)
        {
            std::string message = issue.message;
            if (issue.path != MM_NICK_NO_PATH)
                message += paths.Path(issue.path, issue.name).string();
            Fail(message);
        }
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
        for (const auto &names : mm_nick_archives)
        {
            auto a = Read(fs::path(actual) / names.expansion), b = Read(fs::path(reference) / names.expansion);
            std::set<Key> keys;
            for (const auto &entry : a)
                keys.insert(entry.first);
            for (const auto &entry : b)
                keys.insert(entry.first);
            for (auto key : keys)
            {
                bool other = !a.count(key) || !b.count(key), image = false;
                if (!other)
                {
                    const auto &x = a.at(key), &y = b.at(key);
                    other = x.name != y.name || x.loner != y.loner || x.forest != y.forest ||
                            x.children.size() != y.children.size();
                    if (!other)
                        for (std::size_t i = 0; i < x.children.size(); ++i)
                        {
                            const auto &u = x.children[i], &v = y.children[i];
                            other |= u.slot != v.slot || u.type != v.type || u.number != v.number;
                        }
                    if (x.data != y.data)
                    {
                        image = ImageType(key.first);
                        other |= !image;
                    }
                }
                comparison.otherDifferences += other;
                comparison.imageDifferences += image;
                if ((other || image) && comparison.firstDifference.empty())
                    comparison.firstDifference = std::string(names.expansion) + ":" + std::to_string(key.first) + ":" +
                                                 std::to_string(key.second);
                ++comparison.chunks;
            }
            ++comparison.archives;
        }
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}

namespace
{
std::string ImageName(unsigned archive, Key key)
{
    std::ostringstream name;
    name << archive << '-' << std::hex << std::setfill('0') << std::setw(8) << key.first << '-' << std::setw(8)
         << key.second << ".bin";
    return name.str();
}
void EmptyDirectory(const fs::path &path)
{
    if (!fs::is_directory(path) || !fs::is_empty(path))
        Fail("Output must be an existing empty directory");
}
} // namespace
bool ExportNickImages(const std::string &source, const std::string &output, std::string &error)
{
    error.clear();
    try
    {
        EmptyDirectory(output);
        unsigned index = 0;
        for (const auto &names : mm_nick_archives)
        {
            auto chunks = Read(fs::path(source) / names.expansion);
            for (const auto &entry : chunks)
                if (ImageType(entry.first.first))
                {
                    std::ofstream stream(fs::path(output) / ImageName(index, entry.first), std::ios::binary);
                    stream.write(reinterpret_cast<const char *>(entry.second.data.data()), entry.second.data.size());
                    if (!stream)
                        Fail("Cannot export decoded image chunk");
                }
            ++index;
        }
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
        std::set<std::string> pending;
        for (const auto &entry : fs::directory_iterator(images))
        {
            if (!entry.is_regular_file() || entry.is_symlink())
                Fail("Unexpected image fixup input");
            pending.insert(entry.path().filename().string());
        }
        unsigned index = 0;
        for (const auto &names : mm_nick_archives)
        {
            auto chunks = Read(fs::path(source) / names.expansion);
            for (auto &entry : chunks)
                if (ImageType(entry.first.first))
                {
                    const auto name = ImageName(index, entry.first);
                    if (!pending.erase(name))
                        continue;
                    const auto path = fs::path(images) / name;
                    const auto bytes = fs::file_size(path);
                    if (bytes > MM_NICK_MAX_PAYLOAD)
                        Fail("Image fixup is too large");
                    entry.second.data.resize(std::size_t(bytes));
                    std::ifstream stream(path, std::ios::binary);
                    if (!stream.read(reinterpret_cast<char *>(entry.second.data.data()), bytes))
                        Fail("Cannot read image fixup");
                }
            Write(fs::path(output) / names.expansion, chunks);
            ++index;
        }
        if (!pending.empty())
            Fail("Fixup does not identify an existing image chunk");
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
        const auto word = [&](std::uint32_t value) {
            const char bytes[] = {char(value), char(value >> 8), char(value >> 16), char(value >> 24)};
            stream.write(bytes, sizeof(bytes));
        };
        stream.write("NICKSTATE1", 10);
        for (const auto &names : mm_nick_archives)
        {
            auto chunks = Read(fs::path(source) / names.expansion);
            word(std::uint32_t(chunks.size()));
            for (const auto &entry : chunks)
            {
                const auto &chunk = entry.second;
                word(entry.first.first);
                word(entry.first.second);
                word((chunk.loner ? 1u : 0u) | (chunk.forest ? 2u : 0u));
                word(std::uint32_t(chunk.name.size()));
                stream.write(chunk.name.data(), chunk.name.size());
                word(std::uint32_t(chunk.children.size()));
                for (const auto &child : chunk.children)
                {
                    word(child.slot);
                    word(child.type);
                    word(child.number);
                }
                if (ImageType(entry.first.first))
                    word(0);
                else
                {
                    word(std::uint32_t(chunk.data.size()));
                    stream.write(reinterpret_cast<const char *>(chunk.data.data()), chunk.data.size());
                }
            }
        }
        if (!stream)
            Fail("Cannot write canonical non-image state");
        return true;
    }
    catch (const std::exception &failure)
    {
        error = failure.what();
        return false;
    }
}
} // namespace MM
