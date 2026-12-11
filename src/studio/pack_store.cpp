/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "pack_archive.h"
#include "pack_hash.h"
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"
#include "mm/nick_sources.h"
#include "mm/stock_content.h"
#include "mm/stock_iso.h"
#include <algorithm>
#include <exception>
#include <fstream>
#include <memory>
#include <random>
#include <stdexcept>
namespace StudioPacks
{
namespace
{
namespace fs = std::filesystem;
std::string NewGeneration()
{
    std::random_device random;
    MMU32 words[4];
    for (auto &word : words)
        word = static_cast<MMU32>(random());
    char text[MM_MANAGED_GENERATION_BYTES];
    mm_managed_generation_format(words, text);
    return text;
}
const Definition &Def(Id id)
{
    return Definitions().at(std::size_t(id));
}
fs::path Checked(const fs::path &root, const std::string &folder, const std::string &generation)
{
    if (!mm_managed_generation_valid(generation.data(), generation.size()))
        throw std::runtime_error("Invalid managed pack generation");
    auto parent = root / folder;
    auto path = parent / generation;
    if (fs::is_symlink(parent) || fs::is_symlink(path))
        throw std::runtime_error("A managed pack path is a symbolic link");
    auto actualRoot = fs::weakly_canonical(root);
    auto actualPath = fs::weakly_canonical(path);
    auto relative = actualPath.lexically_relative(actualRoot);
    if (relative.empty() || relative.is_absolute() || *relative.begin() == "..")
        throw std::runtime_error("Managed pack path escaped its content folder");
    return path;
}
std::vector<const char *> NamePointers(const std::vector<std::string> &names)
{
    std::vector<const char *> pointers;
    pointers.reserve(names.size());
    for (const auto &name : names)
        pointers.push_back(name.c_str());
    return pointers;
}
MMWide FileSize(const fs::path &path)
{
    const auto size = fs::file_size(path);
    return {static_cast<MMU32>(size), mm_signed_word(static_cast<MMU32>(size >> 32))};
}
void FileInfo(const fs::path &path, bool withSize, MMManagedFileInfo &out)
{
    const auto status = fs::symlink_status(path);
    if (!fs::exists(status))
        out.type = MM_MANAGED_MISSING;
    else if (fs::is_regular_file(status))
    {
        out.type = MM_MANAGED_REGULAR;
        if (withSize)
            out.size = FileSize(path);
    }
    else
        out.type = MM_MANAGED_OTHER;
}
struct ManagedFiles
{
    const fs::path &directory;
    std::exception_ptr failure;

    template <class Operation> int Attempt(Operation operation, int onError = 0)
    {
        try
        {
            return operation(directory);
        }
        catch (...)
        {
            failure = std::current_exception();
            return onError;
        }
    }

    static int Stat(void *context, const char *name, int withSize, MMManagedFileInfo *out)
    {
        return static_cast<ManagedFiles *>(context)->Attempt([&](const fs::path &directory) {
            FileInfo(directory / name, withSize != 0, *out);
            return 1;
        });
    }

    static int HashOwned(void *context, const char *name, char *out)
    {
        return static_cast<ManagedFiles *>(context)->Attempt([&](const fs::path &directory) {
            const auto digest = HashFile(directory / name);
            std::copy_n(digest.c_str(), MM_SHA256_TEXT_BYTES, out);
            return 1;
        });
    }

    static int RemoveOwned(void *context, const char *name)
    {
        return static_cast<ManagedFiles *>(context)->Attempt(
            [&](const fs::path &directory) { return fs::remove(directory / name); }, -1);
    }

    static int FinishRemoval(void *context)
    {
        return static_cast<ManagedFiles *>(context)->Attempt([](const fs::path &directory) {
            fs::remove(directory / "pack.json");
            if (fs::is_empty(directory))
                fs::remove(directory);
            return 1;
        });
    }

    MMManagedServices Services()
    {
        return {this, Stat, HashOwned, RemoveOwned, FinishRemoval};
    }

    void Check(MMManagedResult result, const char *detail = nullptr, const char *changedMessage = nullptr) const
    {
        switch (result)
        {
        case MM_MANAGED_OK:
            return;
        case MM_MANAGED_MEMORY:
            throw std::bad_alloc();
        case MM_MANAGED_INVALID_JSON:
            throw std::runtime_error("The pack installation manifest is missing or invalid");
        case MM_MANAGED_MISSING_KEY:
            throw std::runtime_error(std::string("[json.exception.out_of_range.403] key '") + detail + "' not found");
        case MM_MANAGED_EXPECTED_OBJECT:
            throw std::runtime_error(std::string("[json.exception.type_error.304] cannot use at() with ") + detail);
        case MM_MANAGED_EXPECTED_STRING:
            throw std::runtime_error(std::string("[json.exception.type_error.302] type must be string, but is ") +
                                     detail);
        case MM_MANAGED_WRONG_PACK:
            throw std::runtime_error("The pack installation manifest does not match this pack");
        case MM_MANAGED_BAD_RECORD:
            throw std::runtime_error("Invalid owned-file record");
        case MM_MANAGED_FILE_CHANGED:
            throw std::runtime_error(changedMessage);
        case MM_MANAGED_REMOVE_FAILED:
            throw std::runtime_error("Cannot remove a managed pack file");
        case MM_MANAGED_AMBIGUOUS_SOURCE:
            throw std::runtime_error("Ambiguous source filenames");
        case MM_MANAGED_INVALID_SOURCE:
            throw std::runtime_error(std::string("Missing or invalid expansion file: ") + detail);
        case MM_MANAGED_HOST_ERROR:
            std::rethrow_exception(failure);
        }
    }

    auto Manifest(Id id) const
    {
        const auto path = directory / "pack.json";
        constexpr auto invalid = "The pack installation manifest is missing or invalid";
        if (fs::is_symlink(path) || !fs::is_regular_file(path))
            throw std::runtime_error(invalid);
        const auto size = fs::file_size(path);
        if (size > MM_MANAGED_MANIFEST_LIMIT)
            throw std::runtime_error(invalid);
        // Retain text-mode stream behavior and detect a length change during the read.
        std::ifstream stream(path);
        std::string text(static_cast<std::size_t>(size) + 1, '\0');
        stream.read(text.data(), text.size());
        if (stream.bad() || !stream.eof())
            throw std::runtime_error(invalid);
        text.resize(static_cast<std::size_t>(stream.gcount()));
        const auto &definition = Def(id);
        const auto names = NamePointers(definition.files);
        MMManagedManifest *decoded = nullptr;
        const char *detail = nullptr;
        const auto result = mm_managed_manifest_read(text.data(), text.size(), definition.key, names.data(),
                                                     names.size(), &decoded, &detail);
        Check(result, detail);
        return std::unique_ptr<MMManagedManifest, decltype(&mm_managed_manifest_destroy)>(decoded,
                                                                                       mm_managed_manifest_destroy);
    }
};
void ValidateArchive(const fs::path &path, MMU32 maxPackedBytes)
{
    const auto result = CheckArchive(path, maxPackedBytes, false);
    if (result == MM_CHUNK_ARCHIVE_GRAPH)
        throw std::runtime_error("Content archive has an invalid child graph");
    if (result == MM_CHUNK_ARCHIVE_PAYLOAD)
        throw std::runtime_error("Cannot decode content archive: " + path.filename().u8string());
    if (result != MM_CHUNK_ARCHIVE_OK)
        throw std::runtime_error("Invalid content archive: " + path.filename().u8string());
}

struct FolderStaging
{
    const fs::path &root;
    Staged &stage;
    const std::vector<fs::path> &sourcePaths;
    ManagedFiles files;

    static int SourceInfo(void *context, std::size_t index, MMManagedFileInfo *out)
    {
        auto &binding = *static_cast<FolderStaging *>(context);
        return binding.files.Attempt([&](const fs::path &) {
            FileInfo(binding.sourcePaths[index], true, *out);
            return 1;
        });
    }

    static int Reserve(void *context)
    {
        auto &binding = *static_cast<FolderStaging *>(context);
        return binding.files.Attempt([&](const fs::path &) {
            binding.stage.generation = NewGeneration();
            auto &path = binding.stage.path;
            path = Checked(binding.root, ".pending", binding.stage.generation);
            fs::create_directories(path.parent_path());
            if (!fs::create_directory(path))
                throw std::runtime_error("Pack staging directory already exists");
            return 1;
        });
    }

    static int Copy(void *context, std::size_t index, const char *name)
    {
        auto &binding = *static_cast<FolderStaging *>(context);
        return binding.files.Attempt([&](const fs::path &directory) {
            fs::copy_file(binding.sourcePaths[index], directory / name);
            return 1;
        });
    }

    static int Validate(void *context, const char *name, MMU32 maxPackedBytes)
    {
        return static_cast<FolderStaging *>(context)->files.Attempt([&](const fs::path &directory) {
            ValidateArchive(directory / name, maxPackedBytes);
            return 1;
        });
    }

    static int Size(void *context, const char *name, MMWide *out)
    {
        return static_cast<FolderStaging *>(context)->files.Attempt([&](const fs::path &directory) {
            *out = FileSize(directory / name);
            return 1;
        });
    }

    static int Hash(void *context, const char *name, char *out)
    {
        return ManagedFiles::HashOwned(&static_cast<FolderStaging *>(context)->files, name, out);
    }

    static int WriteManifest(void *context, const char *text, std::size_t bytes)
    {
        return static_cast<FolderStaging *>(context)->files.Attempt([&](const fs::path &directory) {
            std::ofstream stream(directory / "pack.json", std::ios::binary);
            stream.write(text, bytes);
            stream.close();
            if (!stream)
                throw std::runtime_error("Cannot save the pack manifest");
            return 1;
        });
    }

    static void DiscardFile(void *context, const char *name)
    {
        try
        {
            std::error_code ignored;
            fs::remove(static_cast<FolderStaging *>(context)->stage.path / name, ignored);
        }
        catch (...)
        {
            // Preserve the staging failure if preparing a cleanup path also fails.
        }
    }

    static void DiscardDirectory(void *context)
    {
        std::error_code ignored;
        fs::remove(static_cast<FolderStaging *>(context)->stage.path, ignored);
    }

    MMManagedStageServices Services()
    {
        return {this, SourceInfo, Reserve, Copy, Validate, Size, Hash, WriteManifest, DiscardFile, DiscardDirectory};
    }
};

struct IsoStaging
{
    Store &store;
    const fs::path &root, &iso, &baseISO, &fixups;
    Staged stage;
    fs::path temporary;
    ManagedFiles files{temporary, {}};

    static int Reserve(void *context)
    {
        auto &binding = *static_cast<IsoStaging *>(context);
        return binding.files.Attempt([&](const fs::path &) {
            binding.temporary = Checked(binding.root, ".imports", NewGeneration());
            fs::create_directories(binding.temporary.parent_path());
            if (!fs::create_directory(binding.temporary))
                throw std::runtime_error("ISO staging directory already exists");
            return 1;
        });
    }

    static int Import(void *context)
    {
        auto &binding = *static_cast<IsoStaging *>(context);
        return binding.files.Attempt([&](const fs::path &directory) {
            ImportISO(binding.stage.id, binding.iso, binding.baseISO, binding.fixups, directory);
            return 1;
        });
    }

    static int StageFolder(void *context)
    {
        auto &binding = *static_cast<IsoStaging *>(context);
        return binding.files.Attempt([&](const fs::path &directory) {
            binding.stage = binding.store.StageFolder(binding.stage.id, directory);
            return 1;
        });
    }

    static int RemoveImport(void *context, const char *name, int bestEffort)
    {
        auto &binding = *static_cast<IsoStaging *>(context);
        try
        {
            const auto path = name ? binding.temporary / name : binding.temporary;
            if (!bestEffort)
            {
                fs::remove(path);
                return 1;
            }
            std::error_code error;
            fs::remove(path, error);
            return !error;
        }
        catch (...)
        {
            if (!bestEffort)
                binding.files.failure = std::current_exception();
            return 0;
        }
    }

    static void DiscardStage(void *context)
    {
        auto &binding = *static_cast<IsoStaging *>(context);
        try
        {
            binding.store.Discard(binding.stage);
        }
        catch (...)
        {
            // Preserve the import cleanup error if the pending stage cannot be discarded.
        }
    }
};

unsigned Cleanup(const fs::path &directory, Id id)
{
    ManagedFiles files{directory, {}};
    auto manifest = files.Manifest(id);
    const auto services = files.Services();
    std::size_t kept;
    files.Check(mm_managed_cleanup(manifest.get(), &services, &kept));
    return static_cast<unsigned>(kept);
}
std::vector<std::string> NickOutputFiles()
{
    std::vector<std::string> files;
    files.reserve(MM_NICK_ARCHIVE_COUNT);
    for (std::size_t index = 0; index < MM_NICK_ARCHIVE_COUNT; ++index)
        files.emplace_back(mm_nick_output_name(index));
    return files;
}
void CheckPreferences(MMManagedPreferenceResult result, const char *detail = nullptr)
{
    switch (result)
    {
    case MM_MANAGED_PREF_OK:
        return;
    case MM_MANAGED_PREF_MEMORY:
        throw std::bad_alloc();
    case MM_MANAGED_PREF_LIMIT:
        throw std::runtime_error("Expansion settings are too large");
    case MM_MANAGED_PREF_INVALID:
        throw std::runtime_error("Invalid expansion settings");
    case MM_MANAGED_PREF_ROW:
        throw std::runtime_error("Invalid managed pack settings");
    case MM_MANAGED_PREF_MISSING_KEY:
        throw std::runtime_error(std::string("[json.exception.out_of_range.403] key '") + detail + "' not found");
    case MM_MANAGED_PREF_EXPECTED_OBJECT:
        throw std::runtime_error(std::string("[json.exception.type_error.304] cannot use at() with ") + detail);
    case MM_MANAGED_PREF_EXPECTED_STRING:
    case MM_MANAGED_PREF_EXPECTED_BOOLEAN:
    case MM_MANAGED_PREF_EXPECTED_NUMBER:
    {
        const auto expected = result == MM_MANAGED_PREF_EXPECTED_STRING ? "string"
                              : result == MM_MANAGED_PREF_EXPECTED_BOOLEAN ? "boolean"
                                                                           : "number";
        throw std::runtime_error(std::string("[json.exception.type_error.302] type must be ") + expected + ", but is " +
                                 detail);
    }
    case MM_MANAGED_PREF_INVALID_TEXT:
        throw std::runtime_error("Invalid UTF-8 in expansion generation");
    case MM_MANAGED_PREF_WRITE_FAILED:
        throw std::runtime_error("Cannot write expansion settings");
    }
}

struct PreferenceOutput
{
    std::string text;
    std::exception_ptr failure;

    static int Write(void *context, const char *text, std::size_t size)
    {
        auto &buffer = *static_cast<PreferenceOutput *>(context);
        try
        {
            buffer.text.assign(text, size);
            return 1;
        }
        catch (...)
        {
            buffer.failure = std::current_exception();
            return 0;
        }
    }
};
} // namespace
const std::array<Definition, 3> &Definitions()
{
    static const std::array<Definition, 3> definitions = {
        {{Id::Nickelodeon,
          mm_managed_pack_key(MM_STOCK_NICK),
          "Nickelodeon",
          "N3DMM EXPANSION",
          "N3DMMExp",
          mm_managed_pack_default_source(MM_STOCK_NICK),
          NickOutputFiles()},
         {Id::Doraemon,
          mm_managed_pack_key(MM_STOCK_DORAEMON),
          "Doraemon",
          "Doraemon Character Kit",
          "DORAEMON",
          mm_managed_pack_default_source(MM_STOCK_DORAEMON),
          [] {
              const auto batch = mm_stock_doraemon_iso();
              return std::vector<std::string>(batch.names, batch.names + batch.count);
          }()},
         {Id::Frankie,
          mm_managed_pack_key(MM_STOCK_FRANKIE),
          "Frankie's Expansion",
          "Expansions",
          "EXPANSIONS",
          mm_managed_pack_default_source(MM_STOCK_FRANKIE),
          {"3DFONTPACK1.3CN", "3DFONTPACK1.3TH", "MTRLPACK1-2.3CN", "MTRLPACK1.3CN", "MTRLPACK1.3TH",
           "MTRLPACK1old.3CN", "SCENEPACK1.3CN", "SCENEPACK1.3TH", "SOLIDMTRLPACK.3CN", "SOLIDMTRLPACK.3TH",
           "SOUNDPACK1.3CN", "SOUNDPACK1.3TH", "TMPLPACK1.3CN", "TMPLPACK1actors.3TH", "WACKYDINGS.3CN",
           "WACKYDINGS.3TH"}}}};
    return definitions;
}
int Identify(const std::string &sourceName)
{
    static_assert(int(Id::Nickelodeon) == MM_STOCK_NICK && int(Id::Doraemon) == MM_STOCK_DORAEMON &&
                  int(Id::Frankie) == MM_STOCK_FRANKIE);
    return mm_stock_expansion_identify(sourceName.data(), sourceName.size());
}
std::string Serialize(const Preferences &preferences)
{
    static_assert(std::tuple_size<Preferences>::value == MM_STOCK_EXPANSION_COUNT);
    MMManagedPreferenceView values[MM_STOCK_EXPANSION_COUNT];
    for (std::size_t i = 0; i < preferences.size(); ++i)
    {
        const auto &row = preferences[i];
        values[i] = {row.generation.data(), row.generation.size(), row.enabled, row.remove, row.sourceId};
    }
    PreferenceOutput buffer;
    const auto result = mm_managed_preferences_write(values, PreferenceOutput::Write, &buffer);
    if (buffer.failure)
        std::rethrow_exception(buffer.failure);
    CheckPreferences(result);
    return std::move(buffer.text);
}
Preferences Parse(const std::string &text)
{
    MMManagedPreference values[MM_STOCK_EXPANSION_COUNT];
    const char *detail = nullptr;
    const auto decoded = mm_managed_preferences_read(text.data(), text.size(), values, &detail);
    CheckPreferences(decoded, detail);
    Preferences result;
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = {values[i].generation, values[i].enabled != 0, values[i].remove != 0, values[i].source_id};
    return result;
}
Store::Store(fs::path directory) : root(fs::absolute(directory).lexically_normal())
{
}
Info Store::Inspect(Id id, const Preference &preference, bool hashes) const
{
    Info info;
    if (preference.generation.empty())
        return info;
    info.installed = true;
    try
    {
        auto directory = Checked(root, Def(id).key, preference.generation);
        info.path = directory.u8string();
        ManagedFiles files{directory, {}};
        auto manifest = files.Manifest(id);
        const auto services = files.Services();
        files.Check(mm_managed_verify(manifest.get(), &services,
                                      hashes ? MM_MANAGED_INSPECT_CONTENT : MM_MANAGED_INSPECT_SIZE),
                    nullptr, "A managed pack file is missing or changed");
        info.valid = true;
    }
    catch (const std::exception &error)
    {
        info.error = error.what();
    }
    return info;
}
Staged Store::StageFolder(Id id, const fs::path &source)
{
    std::vector<fs::path> sourcePaths;
    std::vector<std::string> sourceNames;
    for (const auto &entry : fs::directory_iterator(source))
    {
        sourcePaths.push_back(entry.path());
        sourceNames.push_back(entry.path().filename().u8string());
    }
    const auto inputs = NamePointers(sourceNames);
    const auto &definition = Def(id);
    const auto names = NamePointers(definition.files);
    Staged stage{id, {}, {}};
    FolderStaging binding{root, stage, sourcePaths, {stage.path, {}}};
    const auto services = binding.Services();
    const char *detail = nullptr;
    const auto result = mm_managed_stage(definition.key, names.data(), names.size(), inputs.data(), inputs.size(),
                                         &services, &detail);
    binding.files.Check(result, detail);
    return stage;
}
Staged Store::StageISO(Id id, const fs::path &iso, const fs::path &baseISO, const fs::path &fixups)
{
    const auto names = NamePointers(Def(id).files);
    IsoStaging binding{*this, root, iso, baseISO, fixups, {id, {}, {}}, {}};
    const MMManagedIsoStageServices services{&binding, IsoStaging::Reserve, IsoStaging::Import, IsoStaging::StageFolder,
                                             IsoStaging::RemoveImport, IsoStaging::DiscardStage};
    binding.files.Check(mm_managed_stage_iso(names.data(), names.size(), &services));
    return std::move(binding.stage);
}
void Store::Publish(Staged &stage)
{
    if (stage.path.empty())
        return;
    if (stage.path != Checked(root, ".pending", stage.generation))
        throw std::runtime_error("Invalid staged pack path");
    ManagedFiles files{stage.path, {}};
    auto manifest = files.Manifest(stage.id);
    const auto services = files.Services();
    files.Check(mm_managed_verify(manifest.get(), &services, MM_MANAGED_PUBLISH), nullptr,
                "Staged content changed before installation");
    auto destination = Checked(root, Def(stage.id).key, stage.generation);
    fs::create_directories(destination.parent_path());
    if (fs::exists(destination))
        throw std::runtime_error("Pack generation already exists");
    fs::rename(stage.path, destination);
    stage.path.clear();
}
void Store::Discard(Staged &stage)
{
    if (stage.generation.empty())
        return;
    auto path = stage.path.empty() ? Checked(root, Def(stage.id).key, stage.generation)
                                   : Checked(root, ".pending", stage.generation);
    if (fs::exists(path))
        Cleanup(path, stage.id);
    stage.path.clear();
    stage.generation.clear();
}
unsigned Store::Remove(Id id, const Preference &preference)
{
    if (preference.generation.empty())
        return 0;
    auto path = Checked(root, Def(id).key, preference.generation);
    if (!fs::exists(path))
        return 0;
    // A prior removal may have finished before preferences could be saved.
    // Without the ownership manifest all remaining files must be preserved.
    if (!fs::exists(path / "pack.json"))
        return fs::is_empty(path) ? (fs::remove(path), 0u) : 1u;
    return Cleanup(path, id);
}
} // namespace StudioPacks
