/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "studio_iso_cache_test_support.h"
#include "mm/managed_pack.h"
#include "mm/nick_expansion.h"
#include "mm/stock_content.h"
#include "mm/sha256.h"
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include "soc_core.h"
#undef size
ASSERTNAME
namespace fs = std::filesystem;
using namespace StudioPacks;
void WarnProc(schar *file, LegacyLong line, schar *message)
{
    std::fprintf(stderr, "%s:%d %s\n", file, int(line), message);
}
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    WarnProc(file, line, message);
    std::exit(2);
}
void Check(bool value)
{
    if (!value)
        throw std::runtime_error("Pack test failed");
}

std::string Digest(const MMSha256 &hash)
{
    char text[MM_SHA256_TEXT_BYTES];
    mm_sha256_digest(&hash, text);
    return text;
}

std::string Hash(const void *bytes, std::size_t size)
{
    MMSha256 hash;
    mm_sha256_init(&hash);
    mm_sha256_update(&hash, bytes, size);
    return Digest(hash);
}

std::string HashFile(const fs::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    Check(bool(stream));
    MMSha256 hash;
    mm_sha256_init(&hash);
    std::array<char, 65536> buffer;
    while (stream)
    {
        stream.read(buffer.data(), buffer.size());
        mm_sha256_update(&hash, buffer.data(), std::size_t(stream.gcount()));
    }
    Check(stream.eof());
    return Digest(hash);
}
template <class F> void Reject(F action)
{
    bool rejected = false;
    try
    {
        action();
    }
    catch (const std::exception &)
    {
        rejected = true;
    }
    Check(rejected);
}
void Write(const fs::path &path, const std::string &text)
{
    std::ofstream out(path, std::ios::binary);
    out << text;
    Check(bool(out));
}
std::string Read(const fs::path &path)
{
    std::ifstream stream(path, std::ios::binary);
    Check(bool(stream));
    return {std::istreambuf_iterator<char>(stream), {}};
}
void Fixture(const fs::path &path)
{
    auto absolute = fs::absolute(path).string();
    String text;
    text.SetSzs(absolute.data());
    Filename name;
    Check(name.FBuildFromPath(&text));
    auto file = ChunkyFile::PcflCreate(&name, fcflWriteEnable);
    byte bytes[] = {1, 3, 5, 7};
    Check(file && file->FPutPv(bytes, 4, 'TEST', 1) && file->FSave(kctgSoc));
    ReleasePpo(&file);
}
void ManifestValidation(Store &store, Id id, const MMStockExpansionDefinition &def, const Preference &pref,
                        const fs::path &installed)
{
    const auto path = installed / "pack.json";
    const auto original = Read(path);
    const auto sizeStart = original.find("\"size\": ") + sizeof("\"size\": ") - 1;
    const auto sizeEnd = original.find_first_not_of("0123456789", sizeStart);
    Check(sizeStart < sizeEnd && sizeEnd != std::string::npos);
    const auto firstSize = original.substr(sizeStart, sizeEnd - sizeStart);
    const auto verifySize = [&](const char *value, const char *error) {
        auto manifest = original;
        manifest.replace(sizeStart, sizeEnd - sizeStart, value);
        Write(path, manifest);
        const auto info = store.Inspect(id, pref, true);
        Check(!info.valid && info.error == error);
    };
    for (auto invalid : {"-0", "1.0", "true", "18446744073709551616"})
        verifySize(invalid, "Invalid owned-file record");
    for (auto admitted : {"9223372036854775808", "18446744073709551615"})
        verifySize(admitted, "A managed pack file is missing or changed");

    auto repeated = original;
    repeated.replace(sizeStart, sizeEnd - sizeStart, "-0, \"s\\u0069ze\": " + firstSize);
    repeated.insert(1, "\"schema\": false, \"ignored\": {\"nested\": [\"escaped \\\" quote\"]},");
    Write(path, "\xef\xbb\xbf" + repeated + std::string("\0trailing", 9));
    Check(store.Inspect(id, pref, true).valid);

    std::string crlf;
    for (char c : original)
    {
        if (c == '\n')
            crlf += '\r';
        crlf += c;
    }
    Write(path, crlf);
    Check(store.Inspect(id, pref, true).valid);
#ifdef _WIN32
    Write(path, crlf + '\x1a' + "ignored after text EOF");
    Check(store.Inspect(id, pref, true).valid);
#endif
    Write(path, crlf + std::string(MM_MANAGED_MANIFEST_LIMIT + 1 - crlf.size(), ' '));
    const auto tooLarge = store.Inspect(id, pref, true);
    Check(!tooLarge.valid && fs::u8path(tooLarge.path) == installed &&
          tooLarge.error == "The pack installation manifest is missing or invalid");

    auto foreign = original;
    const std::string lastName = def.archives[def.archive_count - 1];
    const auto name = foreign.find(lastName);
    Check(name != std::string::npos);
    foreign.insert(name + lastName.size(), "\\u0000");
    Write(path, foreign);
    Reject([&] { store.Remove(id, pref); });
    Check(fs::exists(installed / def.archives[0]) && fs::exists(installed / lastName));
    Write(path, original);
}
void ManifestBytes(const MMStockExpansionDefinition &def, const fs::path &pending)
{
    std::string expected = "{\n  \"files\": [";
    for (std::size_t i = 0; i < def.archive_count; ++i)
    {
        if (i)
            expected += ',';
        const std::string name = def.archives[i];
        const auto path = pending / name;
        expected += "\n    {\n      \"name\": \"" + name + "\",\n      \"sha256\": \"" + HashFile(path) +
                    "\",\n      \"size\": " + std::to_string(fs::file_size(path)) + "\n    }";
    }
    expected += "\n  ],\n  \"pack\": \"" + std::string(def.key) + "\",\n  \"schema\": \"3dmm-managed-pack-1\"\n}\n";
    Check(Read(pending / "pack.json") == expected);
}
void PreferenceSettings()
{
    const std::string defaults =
        "{\"doraemon\":{\"enabled\":true,\"generation\":\"\",\"remove\":false,\"source\":4},"
        "\"frankie\":{\"enabled\":true,\"generation\":\"\",\"remove\":false,\"source\":5},"
        "\"nickelodeon\":{\"enabled\":true,\"generation\":\"\",\"remove\":false,\"source\":3}}";
    Check(Serialize(Parse("")) == defaults && Serialize(Parse(defaults)) == defaults);
    Check(Serialize(Parse("{\n" + std::string(16381, ' ') + "}")) == defaults);
    Reject([] { Parse("{" + std::string(16383, ' ') + "}"); });
    const std::string escaped = "\xef\xbb\xbf"
                                "{\"doraemon\":false,\"dor\\u0061emon\":{\"generation\":\"\",\"enabled\":false,"
                                "\"remove\":true,\"source\":0,\"s\\u006furce\":4294967297},\"ignored\":[null]}";
    const auto saved = Parse(escaped + std::string("\0trailing", 9));
    Check(saved[0].sourceId == 3 && saved[1].sourceId == 1 && !saved[1].enabled && saved[1].remove &&
          saved[2].sourceId == 5);

    const std::string row = "{\"frankie\":{\"generation\":\"g-0123456789abcdef0123456789abcdef\","
                            "\"enabled\":true,\"remove\":false,\"source\":";
    for (const auto *source : {"true", "1.9", "-4294967295", "9223372036854775809"})
        Check(Parse(row + source + "}}")[2].sourceId == 1);
    for (const auto *source : {"false", "0.9", "\"7\"", "2147483648.0", "18446744073709551616"})
        Reject([&] { Parse(row + source + "}}"); });
    Reject([] {
        Parse("{\"nickelodeon\":{\"generation\":\"../../bad\",\"enabled\":true,\"remove\":false,\"source\":3}}");
    });
    Reject([] { Parse("{\"doraemon\":{\"generation\":\"\",\"enabled\":1,\"remove\":false,\"source\":4}}"); });
    Reject([] { Parse("{\"doraemon\":{\"generation\":\"\\u0000\",\"enabled\":true,\"remove\":false,\"source\":4}}"); });

    auto arbitrary = Parse("");
    arbitrary[0].generation = std::string("\"\n\0", 3) + "\xc3\xa9";
    Check(Serialize(arbitrary).find("\"generation\":\"\\\"\\n\\u0000\xc3\xa9\"") != std::string::npos);
}
void Lifecycle(const fs::path &root)
{
    Check(Hash(nullptr, 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    Check(Hash("abc", 3) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    std::string million(1000000, 'a');
    Check(Hash(million.data(), million.size()) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    Write(root / "hash.bin", million);
    Check(HashFile(root / "hash.bin") == Hash(million.data(), million.size()));
    PreferenceSettings();
    Fixture(root / "fixture.3cn");
    Store store(root / "store");
    for (const auto id : {Id::Nickelodeon, Id::Doraemon, Id::Frankie})
    {
        const auto &def = *mm_stock_expansion_definition(static_cast<MMStockExpansion>(id));
        const auto firstName = def.archives[0], lastName = def.archives[def.archive_count - 1];
        auto source = root / def.key;
        fs::create_directory(source);
        if (id == Id::Nickelodeon)
        {
            Reject([&] { store.StageFolder(id, source); });
            Check(!fs::exists(store.Root() / ".pending"));
        }
        std::string firstSourceName = firstName;
        for (auto &character : firstSourceName)
            if (character >= 'A' && character <= 'Z')
                character += 'a' - 'A';
        for (std::size_t i = 0; i < def.archive_count; ++i)
            fs::copy_file(root / "fixture.3cn", source / (i == 0 ? firstSourceName : def.archives[i]));
        Write(source / "installer.exe", "unrelated source sentinel");
        auto stage = store.StageFolder(id, source);
        auto pending = stage.PendingPath();
        Check(fs::exists(pending / "pack.json") && !fs::exists(pending / "installer.exe"));
        ManifestBytes(def, pending);
        store.Discard(stage);
        Check(!fs::exists(pending));
        stage = store.StageFolder(id, source);
        pending = stage.PendingPath();
        const std::string generation = stage.Generation();
        if (id == Id::Nickelodeon)
        {
            const auto correctPath = stage.PendingPath();
            Store wrongStore(root / "unowned");
            Reject([&] { wrongStore.Publish(stage); });
            Reject([&] { wrongStore.Discard(stage); });
            auto moved = std::move(stage);
            store.Discard(stage);
            stage = std::move(moved);
            Check(stage.PendingPath() == correctPath && !fs::exists(wrongStore.Root()));
            const auto destinationParent = store.Root() / def.key;
            const auto stagedArchive = correctPath / firstName;
            const auto contents = Read(stagedArchive);
            Write(stagedArchive, std::string(contents.size(), 'x'));
            Reject([&] { store.Publish(stage); });
            Check(stage.PendingPath() == correctPath && !fs::exists(destinationParent));
            Write(stagedArchive, contents);
            const auto collision = destinationParent / generation;
            fs::create_directories(collision);
            Reject([&] { store.Publish(stage); });
            Check(stage.PendingPath() == correctPath && fs::exists(correctPath / "pack.json"));
            Check(fs::is_empty(collision) && fs::remove(collision));
        }
        store.Publish(stage);
        Check(stage.PendingPath().empty() && !fs::exists(pending));
        Preference pref;
        pref.generation = generation;
        auto info = store.Inspect(id, pref, true);
        Check(info.valid);
        auto installed = fs::u8path(info.path);
        Check(HashFile(installed / firstName) == HashFile(source / firstSourceName));
        if (id == Id::Nickelodeon)
            ManifestValidation(store, id, def, pref, installed);
        Write(installed / "my-file.txt", "preserve unknown files");
        {
            const auto changed = installed / firstName;
            Write(changed, std::string(fs::file_size(changed), 'x'));
        }
        Check(store.Inspect(id, pref).valid);
        Check(!store.Inspect(id, pref, true).valid);
        Check(fs::remove(installed / def.archives[1]));
        Check(!store.Inspect(id, pref).valid);
        Check(store.Remove(id, pref) == 1);
        Check(fs::exists(installed / "my-file.txt") && fs::exists(installed / firstName));
        Check(!fs::exists(installed / lastName) && fs::exists(source / "installer.exe"));
        Check(store.Remove(id, pref) == 1); // Retry after manifest removal preserves unknown data.
        stage = {};
        auto rollback = store.StageFolder(id, source);
        pref.generation = rollback.Generation();
        store.Publish(rollback);
        auto published = store.Inspect(id, pref).path;
        store.Discard(rollback);
        Check(!fs::exists(fs::u8path(published)));
#ifdef _WIN32
        auto lockedStage = store.StageFolder(id, source);
        pref.generation = lockedStage.Generation();
        store.Publish(lockedStage);
        auto lockedPath = fs::u8path(store.Inspect(id, pref).path);
        {
            std::ifstream locked(lockedPath / def.archives[1], std::ios::binary);
            Check(bool(locked));
            Reject([&] { store.Remove(id, pref); });
            Check(!fs::exists(lockedPath / firstName) && fs::exists(lockedPath / "pack.json"));
        }
        Check(store.Remove(id, pref) == 0 && !fs::exists(lockedPath));
#endif
        Write(source / lastName, "bad archive");
        Reject([&] { store.StageFolder(id, source); });
        Check(fs::is_empty(root / "store/.pending"));
    }
}
int main(int argc, char **argv)
{
    try
    {
        if (argc < 2)
            return 2;
        auto root = fs::absolute(argv[argc - 1]);
        root /= "run-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        fs::create_directories(root);
        if (argc == 2)
            Lifecycle(root);
        else if (argc == 7 && (std::string(argv[1]) == "--nick" || std::string(argv[1]) == "--nick-fixture"))
        {
            const bool fixture = std::string(argv[1]) == "--nick-fixture";
            Store store(root / "store");
            auto stage = store.StageISO(Id::Nickelodeon, argv[2], argv[3], argv[4]);
            MM::NickComparison result;
            std::string error;
            Check(MM::CompareNickExpansion(stage.PendingPath().string(), argv[5], result, error));
            Check(!result.imageDifferences && !result.otherDifferences &&
                  (fixture ? result.chunks > 0 : result.chunks == 11082));
            if (fixture)
            {
                const auto direct = root / "direct";
                fs::create_directory(direct);
                ImportISO(Id::Nickelodeon, argv[2], argv[3], argv[4], direct);
                std::size_t count = 0;
                for (const auto &entry : fs::directory_iterator(direct))
                {
                    Check(entry.is_regular_file());
                    ++count;
                }
                Check(count == mm_stock_expansion_definition(MM_STOCK_NICK)->archive_count);
            }
            std::printf("Nickelodeon: %llu chunks, identical decoded pixels and metadata.\n",
                        static_cast<unsigned long long>(result.chunks));
            store.Discard(stage);
            Reject([&] { store.StageISO(Id::Nickelodeon, argv[2], argv[3], argv[2]); }); // Not a fixup ZIP.
        }
        else if (argc == 4 && std::string(argv[1]) == "--dora")
        {
            Store store(root / "store");
            auto stage = store.StageISO(Id::Doraemon, argv[2], {}, {});
            const auto &def = *mm_stock_expansion_definition(MM_STOCK_DORAEMON);
            const std::vector<std::string> names(def.archives, def.archives + def.archive_count);
            auto originals = StudioISO::ReadFiles(argv[2], "CONTENTS", names);
            for (const auto &file : originals)
                Check(HashFile(stage.PendingPath() / file.first) == Hash(file.second.data(), file.second.size()));
            store.Discard(stage);
            std::puts("Doraemon: all eight imported archives match original disc bytes.");
        }
        else
            return 2;
        std::puts("Pack tests passed.");
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
