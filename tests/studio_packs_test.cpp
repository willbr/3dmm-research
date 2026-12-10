/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "pack_hash.h"
#include "iso_cache.h"
#include "mm/nick_expansion.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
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
void ManifestValidation(Store &store, const Definition &def, const Preference &pref, const fs::path &installed)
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
        const auto info = store.Inspect(def.id, pref, true);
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
    Check(store.Inspect(def.id, pref, true).valid);

    auto foreign = original;
    const auto name = foreign.find(def.files.back());
    Check(name != std::string::npos);
    foreign.insert(name + def.files.back().size(), "\\u0000");
    Write(path, foreign);
    Reject([&] { store.Remove(def.id, pref); });
    Check(fs::exists(installed / def.files.front()) && fs::exists(installed / def.files.back()));
    Write(path, original);
}
void ManifestBytes(const Definition &def, const fs::path &pending)
{
    std::string expected = "{\n  \"files\": [";
    bool first = true;
    for (const auto &name : def.files)
    {
        if (!first)
            expected += ',';
        first = false;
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
    Check(Identify("N3DMMExp") == 0 && Identify("DORAEMON") == 1 && Identify("Expansions") == 2 &&
          Identify("unknown") == -1);
    PreferenceSettings();
    Fixture(root / "fixture.3cn");
    Store store(root / "store");
    for (const auto &def : Definitions())
    {
        auto source = root / def.key;
        fs::create_directory(source);
        auto firstSourceName = def.files.front();
        for (auto &character : firstSourceName)
            if (character >= 'A' && character <= 'Z')
                character += 'a' - 'A';
        for (const auto &name : def.files)
            fs::copy_file(root / "fixture.3cn", source / (name == def.files.front() ? firstSourceName : name));
        Write(source / "installer.exe", "unrelated source sentinel");
        auto stage = store.StageFolder(def.id, source);
        auto pending = stage.path;
        Check(fs::exists(pending / "pack.json") && !fs::exists(pending / "installer.exe"));
        ManifestBytes(def, pending);
        store.Discard(stage);
        Check(!fs::exists(pending));
        stage = store.StageFolder(def.id, source);
        auto generation = stage.generation;
        store.Publish(stage);
        Preference pref;
        pref.generation = generation;
        auto info = store.Inspect(def.id, pref, true);
        Check(info.valid);
        auto installed = fs::u8path(info.path);
        Check(HashFile(installed / def.files.front()) == HashFile(source / firstSourceName));
        if (def.id == Id::Nickelodeon)
            ManifestValidation(store, def, pref, installed);
        Write(installed / "my-file.txt", "preserve unknown files");
        {
            const auto changed = installed / def.files.front();
            Write(changed, std::string(fs::file_size(changed), 'x'));
        }
        Check(store.Inspect(def.id, pref).valid);
        Check(!store.Inspect(def.id, pref, true).valid);
        Check(fs::remove(installed / def.files[1]));
        Check(!store.Inspect(def.id, pref).valid);
        Check(store.Remove(def.id, pref) == 1);
        Check(fs::exists(installed / "my-file.txt") && fs::exists(installed / def.files.front()));
        Check(!fs::exists(installed / def.files.back()) && fs::exists(source / "installer.exe"));
        Check(store.Remove(def.id, pref) == 1); // Retry after manifest removal preserves unknown data.
        stage.generation.clear();
        auto rollback = store.StageFolder(def.id, source);
        pref.generation = rollback.generation;
        store.Publish(rollback);
        auto published = store.Inspect(def.id, pref).path;
        store.Discard(rollback);
        Check(!fs::exists(fs::u8path(published)));
#ifdef _WIN32
        auto lockedStage = store.StageFolder(def.id, source);
        pref.generation = lockedStage.generation;
        store.Publish(lockedStage);
        auto lockedPath = fs::u8path(store.Inspect(def.id, pref).path);
        {
            std::ifstream locked(lockedPath / def.files[1], std::ios::binary);
            Check(bool(locked));
            Reject([&] { store.Remove(def.id, pref); });
            Check(!fs::exists(lockedPath / def.files.front()) && fs::exists(lockedPath / "pack.json"));
        }
        Check(store.Remove(def.id, pref) == 0 && !fs::exists(lockedPath));
#endif
        Write(source / def.files.back(), "bad archive");
        Reject([&] { store.StageFolder(def.id, source); });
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
            Check(MM::CompareNickExpansion(stage.path.string(), argv[5], result, error));
            Check(!result.imageDifferences && !result.otherDifferences &&
                  (fixture ? result.chunks > 0 : result.chunks == 11082));
            std::printf("Nickelodeon: %llu chunks, identical decoded pixels and metadata.\n",
                        static_cast<unsigned long long>(result.chunks));
            store.Discard(stage);
            Reject([&] { store.StageISO(Id::Nickelodeon, argv[2], argv[3], argv[2]); }); // Not a fixup ZIP.
        }
        else if (argc == 4 && std::string(argv[1]) == "--dora")
        {
            Store store(root / "store");
            auto stage = store.StageISO(Id::Doraemon, argv[2], {}, {});
            auto originals = StudioISO::ReadFiles(argv[2], "CONTENTS", Definitions()[1].files);
            for (const auto &file : originals)
                Check(HashFile(stage.path / file.first) == Hash(file.second.data(), file.second.size()));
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
