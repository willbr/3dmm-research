#include "preview_cache.h"
#include "preview_process.h"
#include "preview_worker.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>

MarcusPreviewCache::MarcusPreviewCache(const std::filesystem::path &directory,
    const std::vector<std::filesystem::path> &sources, std::size_t fileLimit)
    : directory(directory), fileLimit(fileLimit), available(!directory.empty())
{
    std::uint64_t hash = 14695981039346656037ull;
    auto add = [&](const std::string &value) {
        for (const unsigned char byte : value) { hash ^= byte; hash *= 1099511628211ull; }
        hash ^= 0; hash *= 1099511628211ull;
    };
    add("Marcus background preview v1");
    for (const auto &source : sources)
    {
        std::error_code ec;
        const auto path = std::filesystem::weakly_canonical(source, ec);
        add((ec ? source : path).u8string());
        const auto size = std::filesystem::file_size(source, ec);
        if (ec) { available = false; add("missing"); continue; }
        add(std::to_string(size));
        const auto modified = std::filesystem::last_write_time(source, ec);
        if (ec) { available = false; add("unreadable"); continue; }
        add(std::to_string(modified.time_since_epoch().count()));
    }
    std::ostringstream name;
    name << std::hex << std::setfill('0') << std::setw(16) << hash;
    key = name.str();
}

std::filesystem::path MarcusPreviewCache::File(unsigned long chunk) const
{ return directory / (key + "-" + std::to_string(chunk) + ".mpr"); }

bool MarcusPreviewCache::Load(unsigned long chunk, BrowserPreview &preview) const
{
    MarcusPreviewReply reply{};
    const std::unique_ptr<MarcusPreviewReply, decltype(&marcus_preview_reply_dispose)> owner(&reply,
                                                                                           marcus_preview_reply_dispose);
    if (!Load(chunk, reply)) return false;
    try { preview = PreviewFromPacket(reply.packet); }
    catch (const std::exception &) { return false; }
    return true;
}

bool MarcusPreviewCache::Load(unsigned long chunk, MarcusPreviewReply &reply) const
{
    if (!available) return false;
    std::ifstream input(File(chunk), std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < MARCUS_PREVIEW_HEADER_BYTES || size > 5 * 1024 * 1024) return false;
    const auto length = static_cast<std::size_t>(size);
    std::unique_ptr<unsigned char, decltype(&std::free)> bytes(static_cast<unsigned char *>(std::malloc(length)), std::free);
    if (!bytes) return false;
    input.seekg(0);
    if (!input.read(reinterpret_cast<char *>(bytes.get()), length)) return false;
    MarcusPreviewPacket packet;
    if (marcus_preview_wire_read(bytes.get(), length, &packet) != MARCUS_PREVIEW_WIRE_OK ||
        packet.error.size || !packet.rgba.size) return false;
    marcus_preview_reply_dispose(&reply);
    reply.bytes = bytes.release();
    reply.packet = packet;
    return true;
}

void MarcusPreviewCache::Trim(const std::filesystem::path &newest) const
{
    if (!fileLimit) return;
    std::error_code ec;
    std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> older;
    for (std::filesystem::directory_iterator entry(directory, ec), end; !ec && entry != end; entry.increment(ec))
    {
        const auto &path = entry->path();
        if (path == newest || path.extension() != ".mpr") continue;
        std::error_code timeError;
        if (!std::filesystem::is_regular_file(entry->symlink_status(timeError))) continue;
        const auto time = entry->last_write_time(timeError);
        if (!timeError) older.emplace_back(time, path);
    }
    if (older.size() < fileLimit) return;
    std::sort(older.begin(), older.end());
    for (std::size_t i = 0; i <= older.size() - fileLimit; ++i)
        std::filesystem::remove(older[i].second, ec);
}

void MarcusPreviewCache::Store(unsigned long chunk, const BrowserPreview &preview) const
{
    Store(chunk, PreviewPacketView(preview));
}

void MarcusPreviewCache::Store(unsigned long chunk, const MarcusPreviewPacket &packet) const
{
    if (!available || packet.error.size || !packet.rgba.size) return;
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    if (ec) return;
    const auto destination = File(chunk);
    const auto temporary = destination.u8string() + "." + std::to_string(SDL_GetTicksNS()) + ".tmp";
    bool written = false;
    {
        std::ofstream output(std::filesystem::u8path(temporary), std::ios::binary | std::ios::trunc);
        if (output && WritePreview(output, packet)) { output.close(); written = bool(output); }
    }
    if (written && SDL_RenamePath(temporary.c_str(), destination.u8string().c_str()))
    {
        Trim(destination);
        return;
    }
    std::filesystem::remove(std::filesystem::u8path(temporary), ec);
}
