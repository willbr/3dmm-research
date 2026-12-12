#include "preview_cache.h"
#include "preview_worker.h"
#include "mm/native_stage.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>

void Check(bool value, const char *message) { if (!value) throw std::runtime_error(message); }
using Cache = std::unique_ptr<MarcusPreviewCache, decltype(&marcus_preview_cache_destroy)>;
Cache MakeCache(const std::filesystem::path &directory, std::initializer_list<std::filesystem::path> sources,
               std::size_t limit = 0)
{
    std::vector<std::string> names;
    for (const auto &source : sources) names.push_back(source.u8string());
    std::vector<const char *> paths;
    for (const auto &name : names) paths.push_back(name.c_str());
    Cache cache(marcus_preview_cache_create(directory.u8string().c_str(), paths.data(), paths.size(), limit),
                marcus_preview_cache_destroy);
    Check(bool(cache), "Cannot create the cache.");
    return cache;
}

#if defined(_WIN32) && defined(_MSC_VER)
std::string WindowsV1Key(std::initializer_list<std::filesystem::path> sources)
{
    std::uint64_t hash = 14695981039346656037ull;
    const auto add = [&](const std::string &field) {
        for (const unsigned char byte : field) { hash ^= byte; hash *= 1099511628211ull; }
        hash *= 1099511628211ull;
    };
    add("Marcus background preview v1");
    for (const auto &source : sources)
    {
        add(std::filesystem::weakly_canonical(source).u8string());
        add(std::to_string(std::filesystem::file_size(source)));
        add(std::to_string(std::filesystem::last_write_time(source).time_since_epoch().count()));
    }
    std::ostringstream name;
    name << std::hex << std::setfill('0') << std::setw(16) << hash;
    return name.str();
}
#endif

int main(int argc, char **argv)
{
    try
    {
        Check(argc == 2 && SDL_Init(0), "Initialization failed.");
        const auto parent = std::filesystem::absolute(std::filesystem::u8path(argv[1]));
        std::filesystem::create_directories(parent);
        int stageStatus;
        const std::unique_ptr<MMNativeStage, decltype(&mm_native_stage_remove_tree)> stage(
            mm_native_stage_open(parent.u8string().c_str(), "cache-test-", nullptr, &stageStatus),
            mm_native_stage_remove_tree);
        Check(stage && stageStatus == MM_NATIVE_STAGE_OK, "Cannot reserve the cache test directory.");
        const auto root = std::filesystem::u8path(mm_native_stage_directory(stage.get()));
        const auto source = root / std::filesystem::u8path(u8"backgrounds-\u6f22.3cn"), decoder = root / "decoder";
        std::ofstream(source) << "content";
        std::ofstream(decoder) << "decoder";
        const auto directory = root / "cache";
        const auto cache = MakeCache(directory, {source, decoder});
        BrowserPreview preview;
        preview.width = 2; preview.height = 1; preview.rgba = {1, 2, 3, 255, 4, 5, 6, 255};
        const auto key = std::string(marcus_preview_cache_key(cache.get()));
        const auto file = directory / (key + "-42.mpr");
        const auto store = [&](const Cache &target, unsigned long chunk) {
            const auto packet = PreviewPacketView(preview);
            marcus_preview_cache_store(target.get(), chunk, &packet);
        };
        MarcusPreviewReply reply{};
        const std::unique_ptr<MarcusPreviewReply, decltype(&marcus_preview_reply_dispose)> owner(&reply,
            marcus_preview_reply_dispose);
        const auto load = [&](const Cache &target, unsigned long chunk) {
            return marcus_preview_cache_load(target.get(), chunk, &reply);
        };
#if defined(_WIN32) && defined(_MSC_VER)
        const auto oldKey = WindowsV1Key({source, decoder});
        Check(oldKey == key, "The Windows v1 key changed.");
        std::filesystem::create_directories(directory);
        {
            std::ofstream old(directory / (oldKey + "-42.mpr"), std::ios::binary);
            Check(WritePreview(old, preview), "Cannot seed the legacy cache.");
        }
#else
        store(cache, 42);
#endif
        // A newly constructed cache represents a later application launch.
        const auto reopened = MakeCache(directory, {source, decoder});
        Check(key == marcus_preview_cache_key(reopened.get()) && load(reopened, 42), "Persistent cache miss.");
        const auto loaded = PreviewFromPacket(reply.packet);
        Check(loaded.width == 2 && loaded.height == 1 && loaded.rgba == preview.rgba, "Pixels changed.");
        const auto *firstReply = reply.bytes;
        Check(!load(cache, 43) && reply.bytes == firstReply, "A cache miss replaced the last image.");
        preview.error = "Temporary failure";
        store(cache, 43);
        Check(!load(cache, 43), "Failure cached.");
        preview.error.clear();
        preview.rgba.pop_back();
        store(cache, 43);
        Check(!load(cache, 43), "Malformed preview cached.");
        preview.rgba.push_back(255);
        std::ofstream(file, std::ios::binary | std::ios::trunc) << "broken";
        Check(!load(cache, 42), "Truncated file accepted.");
        { std::ofstream oversized(file, std::ios::binary | std::ios::trunc); oversized.seekp(6 * 1024 * 1024); oversized.put(0); }
        Check(!load(cache, 42), "Oversized file accepted.");
        store(cache, 42);
        Check(load(cache, 42), "Corrupt entry was not replaced.");
        const auto conflict = directory / (key + "-44.mpr");
        std::filesystem::create_directory(conflict);
        store(cache, 44);
        Check(std::filesystem::is_directory(conflict) && !load(cache, 44), "Publication replaced a directory.");
        for (const auto &entry : std::filesystem::directory_iterator(directory))
            Check(entry.path().filename().u8string().find("mpr-") != 0, "Cache staging was left behind.");
        // Same-size edits must invalidate by modification time, too.
        std::filesystem::last_write_time(source, std::filesystem::last_write_time(source) + std::chrono::seconds(2));
        const auto edited = MakeCache(directory, {source, decoder});
        const auto editedKey = std::string(marcus_preview_cache_key(edited.get()));
        Check(editedKey != key && !load(edited, 42), "Source edit reused stale pixels.");
        store(edited, 42);
        std::ofstream(decoder, std::ios::app) << "new build";
        const auto rebuilt = MakeCache(directory, {source, decoder});
        const auto rebuiltKey = std::string(marcus_preview_cache_key(rebuilt.get()));
        Check(rebuiltKey != editedKey && !load(rebuilt, 42), "Decoder build reused stale pixels.");
        const auto other = root / "other.3cn";
        std::filesystem::copy_file(source, other, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::last_write_time(other, std::filesystem::last_write_time(source));
        Check(rebuiltKey != marcus_preview_cache_key(MakeCache(directory, {other, decoder}).get()), "Source path ignored.");
        const auto missing = MakeCache(directory, {root / "missing.3cn"});
        store(missing, 42);
        Check(!load(missing, 42), "Missing sources cached.");
        const auto unwritable = MakeCache(source, {source});
        store(unwritable, 42);
        Check(!load(unwritable, 42), "Unwritable cache accepted.");
        const auto bounded = MakeCache(root / "bounded", {source}, 1);
        store(bounded, 42);
        store(bounded, 43);
        Check(!load(bounded, 42) && load(bounded, 43), "Cache did not evict an older preview.");
        SDL_Quit();
        return 0;
    }
    catch (const std::exception &e) { std::cerr << e.what() << '\n'; SDL_Quit(); return 1; }
}
