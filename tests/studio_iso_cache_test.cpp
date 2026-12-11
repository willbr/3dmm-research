/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_iso_cache_test_support.h"
#include "mm/iso_cache_publish.h"
#include "mm/native_content.h"
#include "mm/native_files.h"
#include "mm/native_iso_cache.h"
#include "mm/native_iso_discovery.h"
#include "mm/native_path.h"
#include "mm/string_value.h"
#if defined(_WINDOWS_) || defined(_INC_WINDOWS)
#error ISO cache interfaces must not import Windows SDK headers
#endif
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>
namespace fs = std::filesystem;
static void Check(bool value, int line)
{
    if (!value)
        throw std::runtime_error("ISO cache check failed at line " + std::to_string(line));
}
#define CHECK(value) Check((value), __LINE__)
static void Both32(unsigned char *p, std::uint32_t value)
{
    for (int i = 0; i < 4; ++i)
    {
        p[i] = static_cast<unsigned char>(value >> (i * 8));
        p[7 - i] = p[i];
    }
}
static std::vector<unsigned char> Record(const std::string &name, unsigned sector, unsigned bytes, bool directory)
{
    std::vector<unsigned char> result(33 + name.size() + (name.size() % 2 == 0));
    result[0] = static_cast<unsigned char>(result.size());
    Both32(result.data() + 2, sector);
    Both32(result.data() + 10, bytes);
    result[25] = directory ? 2 : 0;
    result[28] = result[31] = 1;
    result[32] = static_cast<unsigned char>(name.size());
    std::copy(name.begin(), name.end(), result.begin() + 33);
    return result;
}
static std::string Read(const fs::path &path)
{
    std::ifstream input(path, std::ios::binary);
    CHECK(input.good());
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
static void Write(const fs::path &path, const void *data, std::size_t bytes)
{
    std::ofstream output(path, std::ios::binary);
    output.write(static_cast<const char *>(data), bytes);
    output.close();
    CHECK(output.good());
}
static void CheckDiscovery(const fs::path &root)
{
    const auto executable = root / "exe", current = root / "current";
    const auto exePath = executable.u8string(), cwdPath = current.u8string();
    const auto cwdIso = current / "fallback.IsO", exeIso = executable / fs::u8path(u8"r\u00e9tail.ISO");
    const auto check = [&](MMSourceIsoResult expected, const fs::path &path = {}) {
        char previous[] = "previous";
        char *selected = previous;
        const auto result = mm_native_discover_iso(exePath.c_str(), cwdPath.c_str(), &selected);
        const std::unique_ptr<char, decltype(&std::free)> owned(selected == previous ? nullptr : selected, std::free);
        CHECK(result == expected);
        if (expected == MM_SOURCE_ISO_FOUND)
            CHECK(owned && fs::u8path(owned.get()) == path);
        else
            CHECK(selected == previous);
    };
    check(MM_SOURCE_ISO_NONE);
    fs::create_directories(current / "folder.iso");
    Write(current / ".iso", "ignored", 7);
    Write(current / "wrong.iso.txt", "ignored", 7);
    check(MM_SOURCE_ISO_NONE);
    Write(cwdIso, "", 0);
    check(MM_SOURCE_ISO_FOUND, cwdIso);
    fs::create_directories(executable);
    Write(exeIso, "", 0);
    Write(current / "second.iso", "", 0);
    check(MM_SOURCE_ISO_FOUND, exeIso);
    Write(executable / "second.iso", "", 0);
    check(MM_SOURCE_ISO_AMBIGUOUS);
    fs::remove(executable / "second.iso");
    fs::remove(exeIso);
    check(MM_SOURCE_ISO_AMBIGUOUS);
#ifndef _WIN32
    fs::remove(current / "second.iso");
    fs::create_symlink(cwdIso, executable / "link.iso");
    check(MM_SOURCE_ISO_FOUND, executable / "link.iso");
#endif
}

struct BootstrapFixture
{
    std::string executable, current, preferences, cache, trace;
    const char *image = nullptr, *soundfont = nullptr, *fonts = nullptr;
    std::string expectedImage, product;
    fs::path expectedCache;
    const MMStringValue *output = nullptr;
    const MMNativeIsoStartup *startup = nullptr;
    MMNativeIsoStatus previous{};
    const char *preparedImage = nullptr, *preparedProduct = nullptr;
    int reused = 0;
    char failure = 0;
    char borrowed[1024];

    bool Step(char step)
    {
        trace += step;
        return step != failure;
    }

    static const char *Environment(void *context, const char *name)
    {
        auto &fixture = *static_cast<BootstrapFixture *>(context);
        const char *value;
        if (!std::strcmp(name, "THREEDMM_ISO"))
        {
            fixture.Step('I');
            value = fixture.image;
        }
        else if (!std::strcmp(name, "THREEDMM_CACHE_DIR"))
        {
            fixture.Step('C');
            value = fixture.cache.c_str();
        }
        else if (!std::strcmp(name, "KAUAI_SOUNDFONT"))
        {
            fixture.Step('S');
            value = fixture.soundfont;
        }
        else
        {
            CHECK(!std::strcmp(name, "KAUAI_FONT_PATH"));
            fixture.Step('F');
            value = fixture.fonts;
        }
        // The next read invalidates the value previously borrowed by the coordinator.
        CHECK(!value || std::strlen(value) < sizeof(fixture.borrowed));
        std::strcpy(fixture.borrowed, value ? value : "");
        return value ? fixture.borrowed : nullptr;
    }

    static const char *Directory(void *context, MMNativeIsoDirectory kind)
    {
        auto &fixture = *static_cast<BootstrapFixture *>(context);
        if (kind == MM_NATIVE_ISO_EXECUTABLE_DIRECTORY)
            return fixture.Step('E') ? fixture.executable.c_str() : nullptr;
        if (kind == MM_NATIVE_ISO_WORKING_DIRECTORY)
            return fixture.Step('W') ? fixture.current.c_str() : nullptr;
        CHECK(kind == MM_NATIVE_ISO_PREFERENCE_DIRECTORY);
        return fixture.Step('D') ? fixture.preferences.c_str() : nullptr;
    }

    bool OutputEquals(const std::string &expected) const
    {
        return mm_string_value_count(output) == static_cast<MMI32>(expected.size()) &&
               !std::memcmp(static_cast<const char *>(output->buffer) + 1, expected.data(), expected.size());
    }

    void CheckPrevious() const
    {
        const auto status = mm_native_iso_status(startup);
        CHECK(status.image == previous.image && status.root == previous.root &&
              status.used == previous.used && status.reused == previous.reused);
    }

    static MMNativeIsoCachePrepareResult Prepare(void *context, const MMNativeIsoCacheRequest *request,
                                                 MMNativeIsoCachePrepared *prepared, MMNativeIsoCachePrepareFailure *failure)
    {
        auto &fixture = *static_cast<BootstrapFixture *>(context);
        fixture.CheckPrevious();
        CHECK(fixture.expectedImage == request->image && fixture.expectedCache == fs::u8path(request->parent));
        *failure = {};
        if (!fixture.Step('P'))
            return MM_NATIVE_ISO_CACHE_PREPARE_DECODE;
        prepared->product = mm_native_child_path_utf8("", fixture.product.c_str());
        prepared->source = mm_native_child_path_utf8("", request->image);
        CHECK(prepared->product && prepared->source);
        fixture.preparedImage = prepared->source;
        fixture.preparedProduct = prepared->product;
        prepared->reused = fixture.reused;
        return MM_NATIVE_ISO_CACHE_PREPARED;
    }

    static void PrepareError(void *context, const MMNativeIsoCacheRequest *request, MMNativeIsoCachePrepareResult result,
                             const MMNativeIsoCachePrepareFailure *failure)
    {
        auto &fixture = *static_cast<BootstrapFixture *>(context);
        CHECK(result == MM_NATIVE_ISO_CACHE_PREPARE_DECODE && !failure->source);
        CHECK(fixture.expectedImage == request->image && fixture.expectedCache == fs::u8path(request->parent));
        fixture.Step('p');
    }
    static void AssetError(void *, const char *, int) { CHECK(false); }

    static int SetAsset(void *context, const char *variable, const char *path)
    {
        auto &fixture = *static_cast<BootstrapFixture *>(context);
        fixture.CheckPrevious();
        CHECK(fixture.OutputEquals("previous"));
        const auto generation = fs::u8path(fixture.product).parent_path();
        if (!std::strcmp(variable, "KAUAI_SOUNDFONT"))
        {
            CHECK(fs::u8path(path) == generation / "assets/GeneralUserGS.sf2");
            return fixture.Step('s');
        }
        CHECK(!std::strcmp(variable, "KAUAI_FONT_PATH") && fs::u8path(path) == generation / "fonts");
        return fixture.Step('f');
    }
};

static void CheckBootstrap(const fs::path &root)
{
    BootstrapFixture fixture;
    const auto current = root / "working", preferences = root / "preferences", explicitCache = root / "cache override";
    const auto generation = root / "generation";
    const auto product = (generation / "Microsoft Kids").u8string();
    fs::create_directories(generation / "Microsoft Kids");
    fs::create_directories(generation / "assets");
    fs::create_directories(generation / "fonts");
    Write(generation / "assets/GeneralUserGS.sf2", "bank", 4);
    fixture.product = product;
    char storage[MM_STOCK_CONTENT_ROOT_LIMIT + 2]{};
    const MMStringValue output{storage, 1, nullptr, nullptr};
    fixture.output = &output;
    MMNativeIsoStartup startup{};
    fixture.startup = &startup;
    const auto empty = mm_native_iso_status(&startup);
    CHECK(!empty.used && !empty.reused && !*empty.image && !*empty.root);
    fixture.executable = (root / "exe").u8string();
    fixture.current = current.u8string();
    fixture.preferences = preferences.u8string();
    const MMNativeIsoBootstrap services{&fixture, BootstrapFixture::Environment, BootstrapFixture::Directory,
        MM_FILE_CLOCK_GNU_NANOSECONDS, nullptr, BootstrapFixture::Prepare, BootstrapFixture::PrepareError,
        BootstrapFixture::SetAsset, BootstrapFixture::AssetError};
    const auto checkRequest = [&](bool expected, const char *trace) {
        fixture.trace.clear();
        CHECK(static_cast<bool>(mm_native_iso_has_request(&startup, services.environment, services.context)) == expected);
        CHECK(fixture.trace == trace);
    };
    const auto check = [&](MMNativeIsoBootstrapResult expected, const char *trace, bool automatic = false) {
        int error = -1;
        fixture.trace.clear();
        fixture.previous = mm_native_iso_status(&startup);
        mm_string_value_set(&output, "previous", 8);
        CHECK(mm_native_bootstrap_iso(&startup, automatic, &services, &output, &error) == expected);
        CHECK(fixture.trace == trace && !error);
        CHECK(fixture.OutputEquals(expected == MM_NATIVE_ISO_BOOTSTRAP_READY ? fixture.product : "previous"));
        if (expected == MM_NATIVE_ISO_BOOTSTRAP_READY)
        {
            const auto status = mm_native_iso_status(&startup);
            CHECK(status.used && status.reused == fixture.reused);
            CHECK(status.image == fixture.preparedImage && status.root == fixture.preparedProduct);
            CHECK(status.image == fixture.expectedImage && status.root == fixture.product);
        }
        else
            fixture.CheckPrevious();
    };
    checkRequest(false, "I");
    check(MM_NATIVE_ISO_BOOTSTRAP_NONE, "I");
    const unsigned short invalidPath[] = {0xd800};
    CHECK(mm_native_iso_set_request(&startup, invalidPath, 1, sizeof(invalidPath[0])));
    fixture.image = "environment.iso";
    checkRequest(true, "");
    int encodingError = 0;
    CHECK(mm_native_bootstrap_iso(&startup, true, &services, &output, &encodingError) ==
          MM_NATIVE_ISO_BOOTSTRAP_ENCODING);
    CHECK(encodingError && fixture.trace.empty());
    CHECK(mm_native_iso_set_request(&startup, nullptr, 0, 0));
    checkRequest(true, "I");
    fixture.image = nullptr;
    check(MM_NATIVE_ISO_BOOTSTRAP_NONE, "IEW", true);
    fixture.failure = 'W';
    check(MM_NATIVE_ISO_BOOTSTRAP_WORKING_DIRECTORY, "IEW", true);
    fixture.failure = 0;
    fs::create_directories(current);
    Write(current / "first.iso", "", 0);
    Write(current / "second.ISO", "", 0);
    check(MM_NATIVE_ISO_BOOTSTRAP_AMBIGUOUS, "IEW", true);
    fs::remove(current / "second.ISO");

    fixture.expectedImage = (current / "first.iso").u8string();
    fixture.expectedCache = preferences / "iso-cache";
    check(MM_NATIVE_ISO_BOOTSTRAP_READY, "IEWCDPSsFf", true);

    fixture.image = fixture.expectedImage.c_str();
    fixture.failure = 'D';
    check(MM_NATIVE_ISO_BOOTSTRAP_PREFERENCE_DIRECTORY, "ICD");
    fixture.failure = 0;
    fixture.cache = "relative";
    check(MM_NATIVE_ISO_BOOTSTRAP_CACHE_OVERRIDE, "IC");
    fixture.cache = explicitCache.u8string();
    fixture.expectedCache = explicitCache;
    fixture.soundfont = "custom.sf2";
    fixture.fonts = "custom-fonts";
    check(MM_NATIVE_ISO_BOOTSTRAP_READY, "ICPSF");

    char command[] = "command line.iso";
    const std::string complete = "CPSsFf";
    fixture.expectedImage = command;
    fixture.image = "environment.iso";
    CHECK(mm_native_iso_set_request(&startup, command, sizeof(command) - 1, 1));
    std::memset(command, 'x', sizeof(command));
    CHECK(!mm_native_iso_set_request(&startup, command, 1, 0));
    CHECK(!mm_native_iso_set_request(&startup, command, static_cast<std::size_t>(-1), 1));
    checkRequest(true, "");
    fixture.soundfont = "";
    fixture.fonts = nullptr;
    fixture.failure = 'P';
    check(MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR, "CPp", true);
    fixture.failure = 0;
    fixture.product = product + std::string(MM_STOCK_CONTENT_ROOT_LIMIT, 'x');
    check(MM_NATIVE_ISO_BOOTSTRAP_ROOT_INVALID, "CP", true);
    fixture.product = product;
    for (const char failure : std::string("sf"))
    {
        fixture.failure = failure;
        check(MM_NATIVE_ISO_BOOTSTRAP_HOST_ERROR, complete.substr(0, complete.find(failure) + 1).c_str(), true);
    }
    fixture.failure = 0;
    fixture.reused = 1;
    check(MM_NATIVE_ISO_BOOTSTRAP_READY, complete.c_str(), true);
    fs::remove(generation / "assets/GeneralUserGS.sf2");
    check(MM_NATIVE_ISO_BOOTSTRAP_READY, "CPSFf", true);
    CHECK(mm_native_iso_set_request(&startup, "", 0, 1));
    fixture.image = nullptr;
    check(MM_NATIVE_ISO_BOOTSTRAP_NONE, "I");
    CHECK(mm_native_iso_set_request(&startup, "clear.iso", 9, 1));
    mm_native_iso_startup_clear(&startup);
    checkRequest(false, "I");
    const auto cleared = mm_native_iso_status(&startup);
    CHECK(!cleared.used && !cleared.reused && !*cleared.image && !*cleared.root);
}
static std::vector<unsigned char> Fixture(bool unsafe = false, bool multiExtent = false)
{
    std::vector<unsigned char> image(64 * 2048);
    auto pvd = image.data() + 16 * 2048;
    pvd[0] = pvd[6] = 1;
    std::memcpy(pvd + 1, "CD001", 5);
    Both32(pvd + 80, 64);
    pvd[129] = pvd[130] = 8;
    const auto self = std::string(1, '\0'), parent = std::string(1, '\1');
    auto root = Record(self, 18, 2048, true);
    std::copy(root.begin(), root.end(), pvd + 156);
    const auto directory = [&](unsigned sector, const std::vector<std::vector<unsigned char>> &entries) {
        auto offset = sector * 2048;
        for (const auto &record : entries)
        {
            std::copy(record.begin(), record.end(), image.begin() + offset);
            offset += static_cast<unsigned>(record.size());
        }
    };
    directory(18, {root, Record(parent, 18, 2048, true), Record("3DMOVIE", 19, 2048, true),
                   Record("SAMPLES", 20, 2048, true), Record("SETUP", 21, 2048, true), Record("PSS", 22, 2048, true)});
    std::vector<std::vector<unsigned char>> product = {Record(self, 19, 2048, true), Record(parent, 18, 2048, true)};
    unsigned sector = 24;
    for (const auto name :
         {"3DMOVIE.CHK", "BLDGDATA.CHK", "BLDGHD.CHK", "BUILDING.CHK", "STUDIO.CHK", "SHARED.CHK", "SHARECD.CHK",
          "HELP.CHK", "HELPAUD.CHK", "TMPLS.3CN", "BKGDS.3CN", "MTRLS.3CN", "TDFS.3CN", "SNDS.3CN", "3DMOVIE.EXE"})
    {
        const auto content = std::string("ISO ") + name;
        const auto filename = unsafe && sector == 24 ? "../ESCAPE.CHK" : name;
        auto record = Record(std::string(filename) + ";1", sector, static_cast<unsigned>(content.size()), false);
        if (multiExtent && sector == 24)
            record[25] |= 0x80;
        product.push_back(record);
        std::copy(content.begin(), content.end(), image.begin() + sector++ * 2048);
    }
    product.push_back(Record(".EXE;1", 44, 6, false));
    product.push_back(Record("3DMM.HLP;1", 45, 4, false));
    std::memcpy(image.data() + 44 * 2048, "hidden", 6);
    std::memcpy(image.data() + 45 * 2048, "help", 4);
    directory(19, product);
    directory(20, {Record(self, 20, 2048, true), Record(parent, 18, 2048, true), Record("BONGO.3MM;1", 40, 6, false)});
    std::memcpy(image.data() + 40 * 2048, "sample", 6);
    directory(21, {Record(self, 21, 2048, true), Record(parent, 18, 2048, true), Record("COMIC.TTF;1", 41, 4, false)});
    std::memcpy(image.data() + 41 * 2048, "font", 4);
    directory(22, {Record("3Dmm.TXT;1", 46, 7, false), Record("OTHER.TXT;1", 47, 5, false)});
    std::memcpy(image.data() + 46 * 2048, "support", 7);
    std::memcpy(image.data() + 47 * 2048, "other", 5);
    return image;
}
template <class Callback> static void Reject(Callback callback, const char *message = nullptr)
{
    bool failed = false;
    try
    {
        callback();
    }
    catch (const std::exception &error)
    {
        CHECK(!message || std::strcmp(error.what(), message) == 0);
        failed = true;
    }
    CHECK(failed);
}
static void CheckWideExtents()
{
    constexpr MMU32 sector = 0x200000; // A 4 GiB byte offset with 2048-byte sectors.
    auto image = Fixture();
    auto descriptor = image.data() + 16 * MM_ISO_SECTOR_BYTES;
    Both32(descriptor + 80, sector);
    const auto root = Record(std::string(1, '\0'), sector, 2048, true);
    std::copy(root.begin(), root.end(), descriptor + 156);
    const auto read = [](void *context, MMU32 index, unsigned char *output) -> int {
        if (index != 16)
            return 0;
        std::memcpy(output, context, MM_ISO_SECTOR_BYTES);
        return 1;
    };
    MMIsoRecord record = {};
    CHECK(mm_iso_read_root({2048, 1}, read, descriptor, &record) == MM_ISO_OK);
    CHECK(record.sector == sector && record.bytes == 2048 && record.directory);
    CHECK(mm_iso_read_root({2047, 1}, read, descriptor, &record) == MM_ISO_EXTENT);
    CHECK(mm_iso_read_root({0xffffffffU, 0}, read, descriptor, &record) == MM_ISO_TRUNCATED);
}

static void CheckDirectoryAdmission()
{
    constexpr MMU32 highSector = 0x200000;
    constexpr MMWide imageSize = {0x20000000, 1};
    std::vector<unsigned char> contents(100 * MM_ISO_SECTOR_BYTES);
    std::size_t position = 0;
    const auto append = [&](const std::vector<unsigned char> &record) {
        const auto remaining = MM_ISO_SECTOR_BYTES - position % MM_ISO_SECTOR_BYTES;
        if (record.size() > remaining)
            position += remaining;
        CHECK(position + record.size() <= contents.size());
        std::copy(record.begin(), record.end(), contents.begin() + position);
        position += record.size();
    };
    const auto read = [](void *context, MMWide at, void *output, std::size_t count) -> int {
        const auto &bytes = *static_cast<const std::vector<unsigned char> *>(context);
        if (at.low || at.high != 1 || count > bytes.size())
            return 0;
        std::memcpy(output, bytes.data(), count);
        return 1;
    };
    append(Record("Z-LARGE", 24, 256 * 1024 * 1024 + 1, false));
    append(Record("A-LIMIT", 25, 256 * 1024 * 1024, false));
    append(Record("EMPTY", 26, 0, false));
    append(Record("NESTED", 30, 2048, true));
    const MMIsoRecord root = {highSector, MMU32(contents.size()), true, {}};
    MMIsoDirectory *raw = nullptr;
    CHECK(mm_iso_read_directory(imageSize, read, &contents, &root, &raw) == MM_ISO_OK);
    std::unique_ptr<MMIsoDirectory, decltype(&mm_iso_directory_destroy)> directory(raw, mm_iso_directory_destroy);
    CHECK(mm_iso_directory_count(raw) == 4);
    CHECK(std::strcmp(mm_iso_directory_at(raw, 0)->name, "Z-LARGE") == 0);
    const MMIsoRecord *selected = nullptr;
    CHECK(mm_iso_select_file(raw, "a-LiMiT", 7, &selected) == MM_ISO_OK && selected->sector == 25);
    CHECK(mm_iso_select_file(raw, "z-large", 7, &selected) == MM_ISO_REQUEST_FILE && selected->sector == 25);
    CHECK(mm_iso_select_file(raw, "empty", 5, &selected) == MM_ISO_REQUEST_FILE);
    CHECK(mm_iso_select_file(raw, "NeStEd", 6, &selected) == MM_ISO_REQUEST_FILE);
    const auto nested = mm_iso_find_folder(raw, "nested", 6);
    CHECK(nested && nested->sector == 30);
    CHECK(!mm_iso_find_folder(raw, "nested\0x", 8));

    append(Record("a-limit", 27, 1, false));
    contents[position] = 1; // A duplicate must be rejected before the later malformed record.
    CHECK(mm_iso_read_directory(imageSize, read, &contents, &root, &raw) == MM_ISO_DIRECTORY_ENTRIES);
    CHECK(raw == directory.get());

    std::fill(contents.begin(), contents.end(), 0);
    position = 0;
    for (unsigned index = 0; index < 4096; ++index)
        append(Record("F" + std::to_string(index), 24, 1, false));
    MMIsoDirectory *full = nullptr;
    CHECK(mm_iso_read_directory(imageSize, read, &contents, &root, &full) == MM_ISO_OK);
    CHECK(mm_iso_directory_count(full) == 4096);
    mm_iso_directory_destroy(full);
    append(Record("EXCESS", 24, 1, false));
    CHECK(mm_iso_read_directory(imageSize, read, &contents, &root, &raw) == MM_ISO_DIRECTORY_ENTRIES);
    CHECK(raw == directory.get());
}

struct IsoReadLog
{
    const std::vector<unsigned char> &image;
    std::vector<MMU32> sectors;
    MMU32 failed = 0;

    static int Read(void *context, MMWide at, void *output, std::size_t count)
    {
        auto &log = *static_cast<IsoReadLog *>(context);
        if (at.high || at.low > log.image.size() || count > log.image.size() - at.low ||
            log.sectors.size() == log.sectors.capacity())
            return 0;
        const auto sector = at.low / MM_ISO_SECTOR_BYTES;
        log.sectors.push_back(sector);
        if (sector == log.failed)
            return 0;
        std::memcpy(output, log.image.data() + at.low, count);
        return 1;
    }
};

static void CheckCacheScan()
{
    auto image = Fixture();
    IsoReadLog log{image, {}};
    log.sectors.reserve(6);
    const auto replaceDirectory = [&](MMU32 sector, const std::vector<std::vector<unsigned char>> &records) {
        auto cursor = image.begin() + sector * MM_ISO_SECTOR_BYTES;
        std::fill_n(cursor, MM_ISO_SECTOR_BYTES, 0);
        for (const auto &record : records)
            cursor = std::copy(record.begin(), record.end(), cursor);
    };
    const auto product = Record("3DMOVIE", 19, MM_ISO_SECTOR_BYTES, true);
    const auto samples = Record("SAMPLES", 20, MM_ISO_SECTOR_BYTES, true);
    const auto setup = Record("SETUP", 21, MM_ISO_SECTOR_BYTES, true);
    const auto support = Record("PSS", 22, MM_ISO_SECTOR_BYTES, true);
    const auto ignored = Record("IGNORED", 23, MM_ISO_SECTOR_BYTES, true);
    const MMIsoRecord root = {18, MM_ISO_SECTOR_BYTES, true, {}};
    MMIsoCachePlan *plan = nullptr;
    const auto scan = [&] {
        log.sectors.clear();
        return mm_iso_cache_scan_disc(0, {MMU32(image.size()), 0}, IsoReadLog::Read, &log, &root, &plan);
    };
    replaceDirectory(18, {ignored, product, samples, setup, support});
    image[23 * MM_ISO_SECTOR_BYTES] = 1; // This directory is outside the cache selection.
    auto result = scan();
    CHECK(result.directory == MM_ISO_OK && result.cache == MM_ISO_CACHE_OK && !result.missing_file);
    CHECK(plan && mm_iso_cache_file_count(plan) == 19);
    CHECK((log.sectors == std::vector<MMU32>{18, 19, 20, 21, 22}));
    std::unique_ptr<MMIsoCachePlan, decltype(&mm_iso_cache_plan_destroy)> saved(plan, mm_iso_cache_plan_destroy);

    replaceDirectory(22, {Record("3Dmm.HLP;1", 46, 7, false)}); // Conflicts with the product archive.
    image[20 * MM_ISO_SECTOR_BYTES] = 1; // A distinct decoding error in the samples directory.
    replaceDirectory(18, {product, support, samples, setup});
    result = scan();
    CHECK(result.directory == MM_ISO_OK && result.cache == MM_ISO_CACHE_DUPLICATE && !result.missing_file);
    CHECK(plan == saved.get() && (log.sectors == std::vector<MMU32>{18, 19, 22}));
    replaceDirectory(18, {product, samples, setup, support});
    result = scan();
    CHECK(result.directory == MM_ISO_RECORD && result.cache == MM_ISO_CACHE_OK && !result.missing_file);
    CHECK(plan == saved.get() && (log.sectors == std::vector<MMU32>{18, 19, 20}));

    replaceDirectory(18, {setup, ignored});
    log.failed = 21;
    result = scan();
    CHECK(result.directory == MM_ISO_READ_FAILED && result.cache == MM_ISO_CACHE_OK && !result.missing_file);
    CHECK(plan == saved.get() && (log.sectors == std::vector<MMU32>{18, 21}));
    log.failed = 0;
    result = scan();
    CHECK(result.directory == MM_ISO_OK && result.cache == MM_ISO_CACHE_OK && result.missing_file);
    CHECK(!std::strcmp(result.missing_file, "3dmovie.chk") && plan == saved.get());
    CHECK((log.sectors == std::vector<MMU32>{18, 21}));
}

static void CheckMemberRequests()
{
    auto image = Fixture();
    IsoReadLog log{image, {}};
    log.sectors.reserve(6);
    const MMIsoRecord root = {18, MM_ISO_SECTOR_BYTES, true, {}};
    struct Requests
    {
        const char *names[4];
        char data[4][32] = {};
        std::size_t sizes[4] = {};
        std::size_t reject = 4;
    } host{{"bldgdata.chk", "TMPLS.3CN", "BLDGDATA.CHK", "bldgdata.chk"}};
    MMIsoMemberRequests requests{"3dMoViE", 7, 4, &host,
        [](void *context, std::size_t index, std::size_t *length) {
            const auto name = static_cast<Requests *>(context)->names[index];
            *length = std::strlen(name);
            return name;
        },
        [](void *context, std::size_t index, std::size_t bytes) -> void * {
            auto &host = *static_cast<Requests *>(context);
            if (index == host.reject || bytes > sizeof(host.data[index]))
                return nullptr;
            host.sizes[index] = bytes;
            return host.data[index];
        }};
    constexpr std::size_t unassigned = 99;
    std::size_t failed = unassigned;
    const auto read = [&] {
        log.sectors.clear();
        failed = unassigned;
        return mm_iso_read_members({MMU32(image.size()), 0}, IsoReadLog::Read, &log, &root, &requests, &failed);
    };
    CHECK(read() == MM_ISO_OK && failed == unassigned);
    CHECK((log.sectors == std::vector<MMU32>{18, 19, 25, 33, 25, 25}));
    CHECK(std::string(host.data[0], host.sizes[0]) == "ISO BLDGDATA.CHK");
    CHECK(std::string(host.data[1], host.sizes[1]) == "ISO TMPLS.3CN");
    CHECK(std::string(host.data[2], host.sizes[2]) == "ISO BLDGDATA.CHK");
    CHECK(std::string(host.data[3], host.sizes[3]) == "ISO BLDGDATA.CHK");

    host.names[1] = "missing.chk";
    host.names[2] = "../invalid.chk";
    CHECK(read() == MM_ISO_REQUEST_FILE && failed == 1);
    CHECK((log.sectors == std::vector<MMU32>{18, 19, 25}));
    host.reject = 0;
    CHECK(read() == MM_ISO_MEMORY && failed == 0);
    CHECK((log.sectors == std::vector<MMU32>{18, 19}));
    host.reject = 4;
    log.failed = 25;
    CHECK(read() == MM_ISO_READ_FAILED && failed == 0);
    CHECK((log.sectors == std::vector<MMU32>{18, 19, 25}));
    log.failed = 0;

    requests.count = 0;
    image[19 * MM_ISO_SECTOR_BYTES] = 1;
    CHECK(read() == MM_ISO_RECORD && failed == unassigned);
    CHECK((log.sectors == std::vector<MMU32>{18, 19}));
}

struct CacheRace
{
    const MMIsoCachePlan *plan;
    bool concurrent = false, complete = false, blocked = false, copyFails = false, linkedFile = false;
    unsigned reservations = 0, copies = 0, renames = 0, waits = 0, discards = 0;

    MMIsoCacheServices Services()
    {
        MMIsoCacheServices services = {};
        services.context = this;
        services.exists = [](void *context, const char *) -> int {
            const auto &race = *static_cast<CacheRace *>(context);
            return race.concurrent && race.renames >= 2;
        };
        services.is_link = [](void *, const char *) -> int { return 0; };
        services.file_info = [](void *context, const char *, const char *name, std::size_t *bytes, int *link) -> int {
            const auto &race = *static_cast<CacheRace *>(context);
            if (!race.complete)
                return 0;
            if (!std::strcmp(name, ".complete-v1"))
                *bytes = std::strlen(mm_iso_cache_manifest(race.plan));
            else
            {
                *bytes = 0;
                *link = race.linkedFile;
            }
            return 1;
        };
        services.read_file = [](void *context, const char *, const char *, void *buffer, std::size_t count) -> int {
            const auto &race = *static_cast<CacheRace *>(context);
            std::memcpy(buffer, mm_iso_cache_manifest(race.plan), count);
            return 1;
        };
        services.nonce = [](void *, char *hex) -> int {
            std::memcpy(hex, "0123456789abcdef", 17);
            return 1;
        };
        services.reserve = [](void *context, const char *name) -> int {
            auto &race = *static_cast<CacheRace *>(context);
            if (std::strncmp(name, ".partial-retail-v1-", 19))
                return -1;
            return ++race.reservations > 1;
        };
        services.copy_file = [](void *context, const char *, const MMIsoCacheFile *) -> int {
            auto &race = *static_cast<CacheRace *>(context);
            ++race.copies;
            return !race.copyFails;
        };
        services.make_directory = [](void *, const char *, const char *name) -> int {
            return !std::strcmp(name, "Microsoft Kids/Users/Melanie");
        };
        services.write_file = [](void *context, const char *, const char *name, const void *bytes,
                                 std::size_t count) -> int {
            const auto &race = *static_cast<CacheRace *>(context);
            const char *manifest = mm_iso_cache_manifest(race.plan);
            return race.copies == mm_iso_cache_file_count(race.plan) && !std::strcmp(name, ".complete-v1") &&
                   count == std::strlen(manifest) && !std::memcmp(bytes, manifest, count);
        };
        services.rename = [](void *context, const char *, const char *) {
            auto &race = *static_cast<CacheRace *>(context);
            ++race.renames;
            if (race.renames == 1 || race.blocked)
                return MM_ISO_CACHE_RENAME_TRANSIENT;
            return race.concurrent && race.renames == 2 ? MM_ISO_CACHE_RENAME_FAILED : MM_ISO_CACHE_RENAMED;
        };
        services.wait = [](void *context, unsigned milliseconds) -> int {
            ++static_cast<CacheRace *>(context)->waits;
            return milliseconds == 50;
        };
        services.discard = [](void *context, const char *name) -> int {
            ++static_cast<CacheRace *>(context)->discards;
            return !std::strncmp(name, ".partial-retail-v1-", 19);
        };
        return services;
    }
};

static void CheckPublication()
{
    std::unique_ptr<MMIsoCachePlan, decltype(&mm_iso_cache_plan_destroy)> plan(mm_iso_cache_plan_create(0),
                                                                             mm_iso_cache_plan_destroy);
    CHECK(bool(plan));
    for (const auto name : {"3DMOVIE.CHK", "BLDGDATA.CHK", "BLDGHD.CHK", "BUILDING.CHK", "STUDIO.CHK", "SHARED.CHK",
                            "SHARECD.CHK", "HELP.CHK", "HELPAUD.CHK", "TMPLS.3CN", "BKGDS.3CN", "MTRLS.3CN",
                            "TDFS.3CN", "SNDS.3CN"})
    {
        MMIsoRecord record = {};
        std::memcpy(record.name, name, std::strlen(name) + 1);
        CHECK(mm_iso_cache_add_file(plan.get(), MM_ISO_CACHE_PRODUCT, &record) == MM_ISO_CACHE_OK);
    }
    CHECK(!mm_iso_cache_missing_file(plan.get()));
    CHECK(mm_iso_cache_finish(plan.get(), "fixture.iso", "65536", "1", nullptr, 0) == MM_ISO_CACHE_OK);
    const auto base = std::string("retail-v1-") + mm_iso_cache_key(plan.get());

    CacheRace winner{plan.get()};
    winner.concurrent = winner.complete = true;
    auto services = winner.Services();
    MMIsoCachePublication result = {};
    CHECK(mm_iso_cache_publish(plan.get(), &services, &result) == MM_ISO_CACHE_PUBLISHED);
    CHECK(result.reused && result.directory == base);
    CHECK(winner.reservations == 2 && winner.renames == 2 && winner.waits == 1 && winner.discards == 1);

    CacheRace existingLink{plan.get()};
    existingLink.concurrent = existingLink.complete = existingLink.linkedFile = true;
    services = existingLink.Services();
    CHECK(mm_iso_cache_publish(plan.get(), &services, &result) == MM_ISO_CACHE_PUBLISHED);
    CHECK(!result.reused && result.directory == base + "-concurrent-1");
    CHECK(existingLink.renames == 3 && existingLink.waits == 1 && existingLink.discards == 0);

    const auto published = std::string(result.directory);
    CacheRace blocked{plan.get()};
    blocked.blocked = true;
    services = blocked.Services();
    CHECK(mm_iso_cache_publish(plan.get(), &services, &result) == MM_ISO_CACHE_RENAME_EXHAUSTED);
    CHECK(!result.reused && result.directory == published);
    CHECK(blocked.waits == 20 && blocked.renames == 21 && blocked.discards == 1);

    CacheRace incomplete{plan.get()};
    incomplete.copyFails = true;
    services = incomplete.Services();
    CHECK(mm_iso_cache_publish(plan.get(), &services, &result) == MM_ISO_CACHE_PUBLISH_IO);
    CHECK(!result.reused && result.directory == published);
    CHECK(incomplete.copies == 1 && incomplete.renames == 0 && incomplete.discards == 1);
}

static void CheckPreparationOrder(const fs::path &shortImage, const fs::path &missing)
{
    const auto missingPath = missing.u8string();
    const auto imagePath = shortImage.u8string();
    MMNativeIsoCacheRequest request{};
    request.image = missingPath.c_str();
#ifdef _WIN32
    request.parent = "invalid-\xf0\x9f";
#else
    request.parent = "";
#endif
    MMNativeIsoCachePrepareFailure failure;
    char previous[] = "previous";
    MMNativeIsoCachePrepared prepared{previous, previous, -1};
    CHECK(mm_native_iso_cache_prepare(&request, &prepared, &failure) == MM_NATIVE_ISO_CACHE_PREPARE_SOURCE);
    CHECK(failure.native_error && !failure.source && !failure.output.path);
    request.image = imagePath.c_str();
    CHECK(mm_native_iso_cache_prepare(&request, &prepared, &failure) == MM_NATIVE_ISO_CACHE_PREPARE_PARENT);
    CHECK(failure.native_error && !failure.source && !failure.output.path);
    CHECK(prepared.product == previous && prepared.source == previous && prepared.reused == -1);
}

static void CheckBundledAssets(const fs::path &product)
{
    const auto productPath = product.u8string();
    for (const auto *name : {"assets/bank.sf2", "fonts"})
    {
        int error = -1;
        char *path = nullptr;
        const auto result = mm_native_iso_cache_asset_path(productPath.c_str(), name, &path, &error);
        const std::unique_ptr<char, decltype(&std::free)> asset(path, std::free);
        CHECK(result == MM_FILE_PATH_FOUND && !error && asset);
        CHECK(fs::u8path(asset.get()) == product.parent_path() / name);
    }
    int error = -1;
    char previous[] = "previous";
    char *path = previous;
    CHECK(mm_native_iso_cache_asset_path(productPath.c_str(), "assets/missing.sf2", &path, &error) ==
          MM_FILE_PATH_MISSING);
    CHECK(path == previous && !error);
}

static StudioISO::Cache PrepareFixture(const fs::path &image, const fs::path &cache,
                                       const std::vector<StudioISO::Supplement> &supplements = {},
                                       StudioISO::ProductNames names = StudioISO::ProductNames::Disc)
{
    return StudioISO::Prepare(image.u8string().c_str(), cache.u8string().c_str(), supplements, names);
}

int main(int argc, char **argv)
{
    try
    {
        CHECK(argc == 2);
        CheckWideExtents();
        CheckDirectoryAdmission();
        CheckCacheScan();
        CheckMemberRequests();
        CheckPublication();
        const auto root = fs::absolute(fs::path(argv[1])) / ("run-" + std::to_string(std::random_device()()));
        fs::create_directories(root);
        CheckDiscovery(root / "discovery");
        CheckBootstrap(root / "bootstrap");
        const auto image = root / fs::u8path(u8"r\u00e9tail image.iso"), cache = root / "cache";
        auto bytes = Fixture();
        Write(image, bytes.data(), bytes.size());
        const auto stageRoot = fs::canonical(root);
        const auto stage = stageRoot / ".partial-retail-v1-test";
        const auto stagePath = stage.u8string();
        const auto stageParent = stageRoot.u8string();
        const auto stageName = stage.filename().u8string();
        int stageError;
        const auto parents = stageRoot / "nested parents" / "assets";
        const auto parentPath = parents.u8string();
        CHECK(mm_native_directory_ensure_utf8(parentPath.c_str(), &stageError) == 1);
        CHECK(!stageError && fs::is_directory(parents));
        CHECK(mm_native_directory_ensure_utf8(parentPath.c_str(), &stageError) == 1 && !stageError);
        CHECK(mm_native_directory_reserve_utf8(stagePath.c_str(), &stageError) == MM_NATIVE_DIRECTORY_CREATED);
        CHECK(!stageError);
        CHECK(mm_native_directory_reserve_utf8(stagePath.c_str(), &stageError) == MM_NATIVE_DIRECTORY_EXISTS);
        CHECK(!stageError);
        Write(stage / "partial.chk", "partial", 7);
        CHECK(mm_native_iso_cache_discard(stageParent.c_str(), stageName.c_str()) == 0);
        CHECK(!fs::exists(stage));
        CHECK(mm_native_iso_cache_discard(stageParent.c_str(), stageName.c_str()) == 0);
        Write(stage, "occupied", 8);
        const auto blockedChild = (stage / "nested").u8string();
        CHECK(mm_native_directory_ensure_utf8(stagePath.c_str(), &stageError) == 0 && stageError);
        CHECK(mm_native_directory_ensure_utf8(blockedChild.c_str(), &stageError) < 1 && stageError);
        CHECK(mm_native_directory_reserve_utf8(stagePath.c_str(), &stageError) == MM_NATIVE_DIRECTORY_ERROR);
        CHECK(stageError && Read(stage) == "occupied");
        CHECK(mm_native_iso_cache_discard(stageParent.c_str(), stageName.c_str()) != 0);
        CHECK(Read(stage) == "occupied");
        const std::unique_ptr<MMIsoCachePlan, decltype(&mm_iso_cache_plan_destroy)> occupiedPlan(
            mm_iso_cache_plan_create(0), mm_iso_cache_plan_destroy);
        CHECK(occupiedPlan && mm_iso_cache_finish(occupiedPlan.get(), "retail.iso", "1", "2", nullptr, 0) ==
                                  MM_ISO_CACHE_OK);
        MMNativeIsoCacheFailure blockedCache;
        char *published = nullptr;
        int reused = -1;
        CHECK(mm_native_iso_cache_publish(occupiedPlan.get(), nullptr, stagePath.c_str(), &published, &reused,
                                          &blockedCache) == MM_ISO_CACHE_PUBLISH_IO);
        const std::unique_ptr<char, decltype(&std::free)> blockedPath(blockedCache.path, std::free);
        CHECK(!published && reused == -1 && blockedCache.operation == MM_NATIVE_ISO_CACHE_CREATE_PARENT);
        CHECK(blockedCache.occupied_leaf && blockedCache.native_error && blockedPath &&
              fs::u8path(blockedPath.get()) == stage && Read(stage) == "occupied");
        fs::remove(stage);
        const auto mutableImage = root / "mutable image.iso";
        Write(mutableImage, bytes.data(), bytes.size());
        MMNativeIsoImage openImage{};
        int sizeError;
        const auto mutablePath = mutableImage.u8string();
        CHECK(mm_native_iso_open(&openImage, mutablePath.c_str(), &sizeError) == MM_ISO_OK && !sizeError);
        unsigned char prefix[8];
        CHECK(mm_native_iso_read_extent(&openImage, 16, 0, prefix, sizeof(prefix)) == MM_ISO_OK);
        CHECK(!std::memcmp(prefix + 1, "CD001", 5));
        MMIsoCacheFile asset{};
        asset.sector = 16;
        asset.bytes = sizeof(prefix);
        const auto output = root / "asset.chk";
        const auto outputPath = output.u8string();
        const auto missingParent = (root / "missing/asset.chk").u8string();
        CHECK(mm_native_iso_cache_write_asset(&openImage, missingParent.c_str(), &asset) ==
              MM_NATIVE_ISO_CACHE_CREATE_ERROR);
        CHECK(mm_native_iso_cache_write_asset(&openImage, outputPath.c_str(), &asset) == MM_NATIVE_ISO_CACHE_WRITTEN);
        CHECK(Read(output) == std::string(reinterpret_cast<const char *>(prefix), sizeof(prefix)));
        CHECK(mm_native_iso_read_extent(&openImage, 0xffffffffUL, 0, prefix, sizeof(prefix)) == MM_ISO_EXTENT);
        fs::resize_file(mutableImage, 16 * MM_ISO_SECTOR_BYTES + 3);
        CHECK(mm_native_iso_read_extent(&openImage, 16, 0, prefix, sizeof(prefix)) == MM_ISO_READ_FAILED);
        CHECK(mm_native_iso_cache_write_asset(&openImage, outputPath.c_str(), &asset) == MM_NATIVE_ISO_CACHE_READ_ERROR);
        CHECK(Read(output).empty());
        mm_native_iso_close(&openImage);
        CHECK(mm_native_iso_open(&openImage, mutablePath.c_str(), &sizeError) == MM_ISO_SHORT_IMAGE && !sizeError);
        CHECK(!openImage.input.file);
        CheckPreparationOrder(mutableImage, root / "missing.iso");
        const auto requested = StudioISO::ReadFiles(image, "3dMoViE", {"bldgdata.chk", "BLDGDATA.CHK", "bldgdata.chk"});
        CHECK(requested.size() == 2 && requested.at("bldgdata.chk") == requested.at("BLDGDATA.CHK"));
        const auto &member = requested.at("bldgdata.chk");
        CHECK(std::string(member.begin(), member.end()) == "ISO BLDGDATA.CHK");
        Reject([&] { StudioISO::ReadFiles(image, std::string("3DMOVIE\0x", 9), {"BLDGDATA.CHK"}); },
               "Missing or invalid ISO file: BLDGDATA.CHK");
        Reject([&] { StudioISO::ReadFiles(image, "missing", {"../BLDGDATA.CHK"}); }, "Invalid requested ISO filename");
        Reject([&] { StudioISO::ReadFiles(image, "3DMOVIE", {"mIsSiNg.ChK", "../BLDGDATA.CHK"}); },
               "Missing or invalid ISO file: mIsSiNg.ChK");
        const unsigned char bank[] = {2, 4, 6, 8};
        const std::vector<StudioISO::Supplement> supplements = {{"assets/empty.chk", nullptr, 0},
                                                                 {"assets/bank.sf2", bank, sizeof(bank)}};
        const auto first = PrepareFixture(image, cache, supplements);
        CHECK(!first.reused && first.source == fs::canonical(image).u8string());
        const auto firstRoot = fs::u8path(first.root);
        CheckBundledAssets(firstRoot);
        const auto relativeRoot = root.lexically_relative(fs::current_path());
        const auto equivalent = (relativeRoot.empty() ? root : relativeRoot) / "absent" / ".." / "cache" / ".";
        const auto warm = PrepareFixture(image.parent_path() / "." / image.filename(), equivalent, supplements);
        CHECK(warm.reused && warm.root == first.root && warm.source == first.source && !fs::exists(root / "absent"));
        CHECK(Read(firstRoot / "3D Movie Maker/BLDGDATA.CHK") == "ISO BLDGDATA.CHK");
        CHECK(Read(firstRoot / "Users/Melanie/BONGO.3MM") == "sample");
        CHECK(Read(firstRoot.parent_path() / "fonts/COMIC.TTF") == "font");
        CHECK(Read(firstRoot.parent_path() / "assets/bank.sf2") ==
              std::string(reinterpret_cast<const char *>(bank), 4));
        CHECK(Read(firstRoot.parent_path() / "assets/empty.chk").empty());
        CHECK(Read(firstRoot / "3D Movie Maker/.EXE") == "hidden");
        CHECK(Read(firstRoot / "3D Movie Maker/3Dmm.TXT") == "support");
        CHECK(!fs::exists(firstRoot / "3D Movie Maker/OTHER.TXT"));
        CHECK(!fs::exists(firstRoot / "3D Movie Maker/3DMOVIE.EXE"));
        const auto lowercase = PrepareFixture(image, cache, supplements, StudioISO::ProductNames::Lowercase);
        const auto lowercaseRoot = fs::u8path(lowercase.root);
        CHECK(!lowercase.reused && lowercase.root != first.root);
        const auto canonical = fs::canonical(image);
        const auto path = canonical.u8string();
        const auto size = std::to_string(fs::file_size(canonical));
        const auto modified = std::to_string(static_cast<long long>(fs::last_write_time(canonical).time_since_epoch().count()));
        const MMIsoCacheSupplement legacyInputs[] = {{"assets/empty.chk", 16, nullptr, 0},
                                                       {"assets/bank.sf2", 15, bank, sizeof(bank)}};
        for (const bool lower : {false, true})
        {
            const std::unique_ptr<MMIsoCachePlan, decltype(&mm_iso_cache_plan_destroy)> legacy(
                mm_iso_cache_plan_create(lower), mm_iso_cache_plan_destroy);
            CHECK(legacy && mm_iso_cache_finish(legacy.get(), path.c_str(), size.c_str(), modified.c_str(),
                                               legacyInputs, 2) == MM_ISO_CACHE_OK);
            const auto expected = std::string("retail-v1-") + mm_iso_cache_key(legacy.get());
            CHECK((lower ? lowercaseRoot : firstRoot).parent_path().filename() == expected);
        }
        CHECK(Read(lowercaseRoot / "3D Movie Maker/bldgdata.chk") == "ISO BLDGDATA.CHK");
        const auto manifest = Read(lowercaseRoot.parent_path() / ".complete-v1");
        const auto markerPath = (lowercaseRoot.parent_path() / ".complete-v1").u8string();
        std::size_t markerSize = 0;
        int markerLink = -1;
        CHECK(mm_native_iso_cache_file_info(markerPath.c_str(), &markerSize, &markerLink));
        CHECK(!markerLink && markerSize == manifest.size());
        std::vector<char> markerBytes(markerSize + 1);
        CHECK(mm_native_iso_cache_read_manifest(markerPath.c_str(), markerBytes.data(), markerSize));
        CHECK(!std::memcmp(markerBytes.data(), manifest.data(), markerSize));
        CHECK(!mm_native_iso_cache_read_manifest(markerPath.c_str(), markerBytes.data(), markerSize - 1));
        CHECK(!mm_native_iso_cache_read_manifest(markerPath.c_str(), markerBytes.data(), markerSize + 1));
        CHECK(manifest.find("assets/bank.sf2\t4\nassets/empty.chk\t0\n") != std::string::npos);
        CHECK(manifest.find("Microsoft Kids/3D Movie Maker/3dmm.hlp\t4\nMicrosoft Kids/3D Movie Maker/3Dmm.TXT\t7\n") !=
              std::string::npos);
        CHECK(PrepareFixture(image, cache, supplements, StudioISO::ProductNames::Lowercase).reused);
        const auto stamp = fs::last_write_time(firstRoot / "3D Movie Maker/BLDGDATA.CHK");
        const auto second = PrepareFixture(image, cache, supplements);
        CHECK(second.reused && second.root == first.root);
        CHECK(fs::last_write_time(firstRoot / "3D Movie Maker/BLDGDATA.CHK") == stamp);
        Write(firstRoot / "3D Movie Maker/BKGDS.3CN", "", 0);
        const auto repaired = PrepareFixture(image, cache, supplements);
        CHECK(!repaired.reused && repaired.root != first.root);
        CHECK(Read(fs::u8path(repaired.root) / "3D Movie Maker/BKGDS.3CN") == "ISO BKGDS.3CN");
        CHECK(fs::exists(firstRoot)); // Existing caches and user changes are preserved.
        CHECK(PrepareFixture(image, cache, supplements).root == repaired.root);
        CHECK(PrepareFixture(image, cache).root !=
              repaired.root); // Changed supplemental resources invalidate cache.
        Reject([&] { PrepareFixture(image, cache, {{"../escape", bank, sizeof(bank)}}); });
        Reject([&] { PrepareFixture(image, cache, {{std::string("assets/a\0b", 10), bank, 4}}); },
               "Invalid supplemental cache file");
        Reject([&] { PrepareFixture(image, cache, {{"microsoft kids/3D movie maker/bldgdata.chk", bank, 4}}); },
               "Supplement would replace an ISO asset");
        const auto original = Read(image);
        for (const auto malformed : {Fixture(true), Fixture(false, true), std::vector<unsigned char>(512)})
        {
            const auto invalid = root / "invalid.iso";
            Write(invalid, malformed.data(), malformed.size());
            Reject([&] { PrepareFixture(invalid, cache); });
        }
        bytes[16 * 2048 + 1] = 'X';
        const auto invalid = root / "bad-signature.iso";
        Write(invalid, bytes.data(), bytes.size());
        Reject([&] { PrepareFixture(invalid, cache); });
        bytes = Fixture();
        bytes.resize(bytes.size() - 2048);
        Write(invalid, bytes.data(), bytes.size());
        Reject([&] { PrepareFixture(invalid, cache); }, "ISO image is truncated");
        bytes = Fixture();
        std::memcpy(bytes.data() + 22 * MM_ISO_SECTOR_BYTES + 33, "3Dmm.HLP", 8);
        Write(invalid, bytes.data(), bytes.size());
        Reject([&] { PrepareFixture(invalid, cache); }, "Duplicate retail file in ISO");

        bytes = Fixture();
        auto descriptor = bytes.data() + 16 * MM_ISO_SECTOR_BYTES;
        std::copy_n(descriptor, MM_ISO_SECTOR_BYTES, descriptor + MM_ISO_SECTOR_BYTES);
        descriptor[0] = 0; // A boot descriptor before the primary one.
        auto primary = descriptor + MM_ISO_SECTOR_BYTES;
        Both32(primary + 158, 60);
        Both32(primary + 166, 2 * MM_ISO_SECTOR_BYTES);
        auto directory = bytes.data() + 18 * MM_ISO_SECTOR_BYTES;
        auto padded = bytes.data() + 60 * MM_ISO_SECTOR_BYTES;
        std::copy_n(directory, 68, padded); // Self and parent, then sector padding.
        std::copy_n(directory + 68, MM_ISO_SECTOR_BYTES - 68, padded + MM_ISO_SECTOR_BYTES);
        const auto split = root / "split-directory.iso";
        Write(split, bytes.data(), bytes.size());
        const auto extracted = PrepareFixture(split, cache);
        CHECK(Read(fs::u8path(extracted.root) / "3D Movie Maker/BLDGDATA.CHK") == "ISO BLDGDATA.CHK");
        const auto rejectImage = [&](const char *message) {
            Write(invalid, bytes.data(), bytes.size());
            Reject([&] { PrepareFixture(invalid, cache); }, message);
        };
        descriptor[0] = 255;
        rejectImage("ISO primary volume descriptor is missing");
        descriptor[0] = 0;
        auto folder = padded + MM_ISO_SECTOR_BYTES;
        folder[9] ^= 1;
        rejectImage("Inconsistent ISO directory record");
        folder[9] ^= 1;
        Both32(folder + 10, 46 * MM_ISO_SECTOR_BYTES);
        rejectImage("ISO file extends beyond the image");
        Both32(folder + 10, MM_ISO_SECTOR_BYTES);
        for (int i = 0; i < 8; ++i)
        {
            std::copy_n(directory, 34, padded + i * 250);
            padded[i * 250] = 250;
        }
        std::copy_n(directory, 34, padded + 2000);
        padded[2000] = 47;
        padded[2047] = 34;
        rejectImage("Unsupported or corrupt ISO directory record");
        const auto concurrent = root / "concurrent-cache";
        auto task = [&] { return PrepareFixture(image, concurrent); };
        auto left = std::async(std::launch::async, task), right = std::async(std::launch::async, task);
        const auto a = left.get(), b = right.get();
        CHECK(a.root == b.root && a.reused != b.reused);
        CHECK(Read(image) == original);
        std::puts("ISO cache: retail assets, samples/fonts, reuse, repair, supplements, malformed input and "
                  "concurrency passed");
        return 0;
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
