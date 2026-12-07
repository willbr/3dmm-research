/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "mm/nick_expansion.h"
#include "nick_images.h"
#include "nick_metadata.h"
#include <algorithm>
#include <cstdint>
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
#include "mm/material_resource.h"
#include "mm/native_archive_file.h"

namespace MM
{
namespace
{
namespace fs = std::filesystem;
using Byte = unsigned char;
using Bytes = std::vector<Byte>;
using Key = std::pair<MMU32, MMU32>;
constexpr MMU32 colorTable = 'GLCR', materialThumbnail = 'MTTH', propThumbnail = 'PRTH';
constexpr MMU32 customMaterial = 'CMTL', studioCreator = 'SOC ';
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
struct Names
{
    const char *disc, *expansion;
};
constexpr Names files[] = {{"ACTOR.NTH", "NICKACTOR.3TH"}, {"BKGDS.3CN", "NICKBKGDS.3CN"},
                           {"BKGDS.NTH", "NICKBKGDS.3TH"}, {"MTRL.NTH", "NICKMTRL.3TH"},
                           {"MTRLS.3CN", "NICKMTRLS.3CN"}, {"PROP.NTH", "NICKPROP.3TH"},
                           {"SNDS.3CN", "NICKSNDS.3CN"},   {"SOUND.NTH", "NICKSOUND.3TH"},
                           {"TDFS.3CN", "NICKTDFS.3CN"},   {"TMPLS.3CN", "NICKTMPLS.3CN"}};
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
    options.max_packed_bytes = 128U * 1024 * 1024;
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
void CheckImage(MMNickImageResult result)
{
    if (const auto *message = mm_nick_image_error(result))
        Fail(message);
}
MMNickPalette BasePalette(const fs::path &path)
{
    auto resources = Read(path);
    auto found = resources.find({colorTable, 0});
    if (found == resources.end())
        Fail("Missing base palette");
    const auto &bytes = found->second.data;
    MMNickPalette palette;
    CheckImage(mm_nick_base_palette(bytes.data(), bytes.size(), &palette));
    return palette;
}
void RemoveTree(Chunks &chunks, Key key)
{
    auto found = chunks.find(key);
    if (found == chunks.end())
        Fail("Expected browser entry is missing");
    auto children = found->second.children;
    chunks.erase(found);
    for (const auto &child : children)
    {
        Key target{child.type, child.number};
        bool shared = false;
        for (const auto &entry : chunks)
            for (const auto &link : entry.second.children)
                shared |= Key{link.type, link.number} == target;
        if (!shared)
            RemoveTree(chunks, target);
    }
}
void Renumber(Chunks &chunks, const std::map<Key, Key> &mapping)
{
    Chunks output;
    for (auto &entry : chunks)
    {
        auto key = entry.first;
        auto found = mapping.find(key);
        if (found != mapping.end())
            key = found->second;
        for (auto &child : entry.second.children)
        {
            found = mapping.find({child.type, child.number});
            if (found != mapping.end())
            {
                child.type = found->second.first;
                child.number = found->second.second;
            }
        }
        if (!output.emplace(key, std::move(entry.second)).second)
            Fail("Browser renumbering collision");
    }
    chunks.swap(output);
}
void Metadata(Chunks &chunks, const std::string &role)
{
    if (role == "MTRL.NTH")
    {
        for (MMU32 i = 0x1e99c; i <= 0x1e9a8; ++i)
            RemoveTree(chunks, {materialThumbnail, i});
        for (MMU32 i : {0x1eba0u, 0x1eba3u, 0x1eba4u, 0x1eba8u, 0x1ebacu, 0x1ebb0u, 0x1ebb1u, 0x1ebbcu, 0x1ebbeu,
                              0x1ebc1u, 0x1ebc8u, 0x1ebc9u, 0x1ebcfu})
            RemoveTree(chunks, {materialThumbnail, i});
        std::map<Key, Key> moves;
        for (const auto &entry : chunks)
            if (entry.first.first == materialThumbnail)
                for (const auto &child : entry.second.children)
                    if (child.type == 'GOKD')
                        moves[{child.type, child.number}] = {'GOKD', entry.first.second};
        Renumber(chunks, moves);
    }
    if (role == "PROP.NTH")
        RemoveTree(chunks, {propThumbnail, 0x11010});
    if (role == "BKGDS.NTH")
    {
        std::map<Key, Key> moves;
        for (const auto &entry : chunks)
            if (entry.first.first == 'GOKD')
                moves[entry.first] = {'GOKD', entry.first.second + 0xd6d8};
        Renumber(chunks, moves);
    }
    constexpr Byte materialBases[] = {87, 23, 15, 127, 111, 143, 95, 79, 71, 39, 87, 79, 103};
    constexpr Byte costumeBases[] = {87, 23, 15, 127, 111, 143, 95, 79, 31, 39, 63, 79, 103};
    constexpr const char *materialNames[] = {"Orange",     "Grey",   "Black",  "Green", "Dark Yellow",
                                             "Teal",       "Purple", "Maroon", "Blue",  "Light Blue",
                                             "Bright Red", "Pink",   "Yellow"};
    constexpr const char *costumeNames[] = {"Orange",     "White", "Grey/Black",  "Green", "Aqua", "Purple",
                                            "Violet Red", "Blue",  "Bright Aqua", "Red",   "Pink", "Green Yellow"};
    for (auto &entry : chunks)
    {
        const auto key = entry.first;
        auto &chunk = entry.second;
        if (role == "SOUND.NTH")
            std::replace(chunk.name.begin(), chunk.name.end(), char(0x92), '\'');
        if ((role == "MTRLS.3CN" || role == "TMPLS.3CN") && key.first == MM_MATERIAL_CHUNK && key.second >= 0x1e99c &&
            key.second <= 0x1e9a8)
        {
            CheckImage(mm_nick_windows_header(chunk.data.data(), chunk.data.size()));
            if (chunk.data.size() != 20)
                Fail("Invalid solid material header");
            const auto i = key.second - 0x1e99c;
            chunk.data[14] = role == "MTRLS.3CN" ? materialBases[i] : costumeBases[i];
            chunk.data[15] = 7;
            if (role == "MTRLS.3CN")
                chunk.name = materialNames[i];
        }
        if (role == "TMPLS.3CN" && key.first == customMaterial)
        {
            if (key.second == 0x11024)
                chunk.name = "Yellow";
            else if (key.second >= 0x421b2 && key.second <= 0x421c8 && !(key.second % 2))
                chunk.name = costumeNames[(key.second - 0x421b2) / 2];
        }
        if (role == "TMPLS.3CN" && key == Key{MM_MATERIAL_CHUNK, 0x22221})
            for (auto &child : chunk.children)
                if (child.type == 'TMAP' && child.number == 0x222e3)
                    child.number = 0x222d2;
        if (role == "TMPLS.3CN" && key.first == 'TMAP' && chunk.name.empty())
            for (const auto &labels : Internal::nickTextureLabels)
                if (key.second >= labels.first && key.second <= labels.last)
                {
                    chunk.name = std::to_string(labels.label + key.second - labels.first);
                    break;
                }
    }
}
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
        const auto sourcePalette = BasePalette(fs::path(source) / "NICK3D.CHK");
        const auto targetPalette = BasePalette(baseResources);
        MMNickImageMaps maps;
        mm_nick_image_maps(&sourcePalette, &targetPalette, &maps);
        for (const auto &names : files)
            if (!fs::is_regular_file(fs::path(source) / names.disc))
                Fail(std::string("Missing disc file: ") + names.disc);
        for (const auto &names : files)
        {
            auto chunks = Read(fs::path(source) / names.disc);
            const std::string role = names.disc;
            const bool background = role.compare(0, 5, "BKGDS") == 0;
            Metadata(chunks, role);
            for (auto &entry : chunks)
            {
                const auto type = entry.first.first;
                auto &bytes = entry.second.data;
                if (type == 'TMAP')
                {
                    CheckImage(mm_nick_texture(bytes.data(), bytes.size(), &maps));
                    ++stats.images;
                }
                else if (type == 'MBMP')
                {
                    CheckImage(mm_nick_bitmap(bytes.data(), bytes.size(), &maps, background));
                    ++stats.images;
                }
                else if (type == colorTable)
                {
                    CheckImage(mm_nick_background_palette(bytes.data(), bytes.size(), &targetPalette));
                    ++stats.palettes;
                }
            }
            Write(fs::path(output) / names.expansion, chunks);
            stats.chunks += chunks.size();
            ++stats.archives;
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
        for (const auto &names : files)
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
        for (const auto &names : files)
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
        for (const auto &names : files)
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
                    if (bytes > 128 * 1024 * 1024)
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
        for (const auto &names : files)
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
