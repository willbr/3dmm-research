/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "pack_archive.h"
#include "pack_hash.h"
#include "mm/file_identity.hpp"
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"
#include "mm/stock_content.h"
#include "mm/stock_iso_diagnostics.hpp"
#include <algorithm>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>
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
const MMStockExpansionDefinition &Def(Id id)
{
    static_assert(int(Id::Nickelodeon) == MM_STOCK_NICK && int(Id::Doraemon) == MM_STOCK_DORAEMON &&
                  int(Id::Frankie) == MM_STOCK_FRANKIE);
    if (const auto *definition = mm_stock_expansion_definition(static_cast<MMStockExpansion>(id)))
        return *definition;
    throw std::out_of_range("Unknown stock expansion");
}
fs::path Checked(const fs::path &root, const std::string &folder, const std::string &generation)
{
    char *path = nullptr;
    int error;
    const auto result = mm_managed_generation_path_utf8(root.u8string().c_str(), folder.c_str(), generation.data(),
                                                        generation.size(), &path, &error);
    const std::unique_ptr<char, decltype(&std::free)> owned(path, std::free);
    switch (result)
    {
    case MM_MANAGED_PATH_OK:
        return fs::u8path(path);
    case MM_MANAGED_PATH_MEMORY:
        throw std::bad_alloc();
    case MM_MANAGED_PATH_INVALID:
        throw std::runtime_error("Invalid managed pack generation");
    case MM_MANAGED_PATH_LINK:
        throw std::runtime_error("A managed pack path is a symbolic link");
    case MM_MANAGED_PATH_OUTSIDE_ROOT:
        throw std::runtime_error("Managed pack path escaped its content folder");
    case MM_MANAGED_PATH_STATUS:
        throw fs::filesystem_error("symlink_status", fs::u8path(path), MM::NativeFileError(error));
    case MM_MANAGED_PATH_CANONICAL:
        throw MM::CanonicalFileError(fs::u8path(path), error);
    }
    throw std::runtime_error("Cannot check managed pack path");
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

    void DirectoryError(MMManagedDirectoryOperation operation, const char *path, const char *other,
                        int error, const char *collision)
    {
        Attempt([&](const fs::path &) -> int {
#if defined(__GLIBCXX__) && !defined(_WIN32)
            constexpr auto createParents = "cannot create directories", create = "cannot create directory",
                           remove = "cannot remove", rename = "cannot rename";
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
            constexpr auto createParents = "in create_directories", create = "in create_directory",
                           remove = "in remove", rename = "in rename";
#else
            constexpr auto createParents = "create_directories", create = "create_directory",
                           remove = "remove", rename = "rename";
#endif
            switch (operation)
            {
            case MM_MANAGED_DIRECTORY_GENERATION:
                throw std::runtime_error("Invalid managed pack generation");
            case MM_MANAGED_DIRECTORY_LINK:
                throw std::runtime_error("A managed pack path is a symbolic link");
            case MM_MANAGED_DIRECTORY_OUTSIDE_ROOT:
                throw std::runtime_error("Managed pack path escaped its content folder");
            case MM_MANAGED_DIRECTORY_CREATE_PARENT:
                throw fs::filesystem_error(createParents, fs::u8path(path), MM::NativeFileError(error));
            case MM_MANAGED_DIRECTORY_CANONICAL:
                throw MM::CanonicalFileError(fs::u8path(path), error);
            case MM_MANAGED_DIRECTORY_PATH_STATUS:
                throw fs::filesystem_error("symlink_status", fs::u8path(path), MM::NativeFileError(error));
            case MM_MANAGED_DIRECTORY_CREATE:
                throw fs::filesystem_error(create, fs::u8path(path), MM::NativeFileError(error));
            case MM_MANAGED_DIRECTORY_COLLISION:
                throw std::runtime_error(collision);
            case MM_MANAGED_DIRECTORY_REMOVE:
                throw fs::filesystem_error(remove, other ? fs::u8path(path) / other : fs::u8path(path),
                                           MM::NativeFileError(error));
            case MM_MANAGED_DIRECTORY_PUBLISH_COLLISION:
                throw std::runtime_error("Pack generation already exists");
            case MM_MANAGED_DIRECTORY_RENAME:
                throw fs::filesystem_error(rename, fs::u8path(path), fs::u8path(other), MM::NativeFileError(error));
            }
            return 0;
        });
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
        MMManagedManifest *decoded = nullptr;
        const char *detail = nullptr;
        const auto result = mm_managed_manifest_read(text.data(), text.size(), definition.key, definition.archives,
                                                     definition.archive_count, &decoded, &detail);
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

    static const char *Generate(void *context)
    {
        auto &binding = *static_cast<FolderStaging *>(context);
        const int ready = binding.files.Attempt([&](const fs::path &) {
            binding.stage.generation = NewGeneration();
            return 1;
        });
        return ready ? binding.stage.generation.c_str() : nullptr;
    }

    static void DirectoryError(void *context, MMManagedDirectoryOperation operation, const char *path,
                               const char *other, int error)
    {
        static_cast<FolderStaging *>(context)->files.DirectoryError(operation, path, other, error,
                                                                   "Pack staging directory already exists");
    }

    static int StagePath(void *context, const char *directory)
    {
        auto &binding = *static_cast<FolderStaging *>(context);
        return binding.files.Attempt([&](const fs::path &) {
            binding.stage.path = fs::u8path(directory);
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

    MMManagedStageServices Services()
    {
        return {this, SourceInfo, Generate, DirectoryError, StagePath, Copy, Validate, Size, Hash, WriteManifest};
    }
};

struct PackPublication
{
    const Staged &stage;
    ManagedFiles files{stage.path, {}};

    static void DirectoryError(void *context, MMManagedDirectoryOperation operation, const char *path,
                               const char *other, int error)
    {
        static_cast<PackPublication *>(context)->files.DirectoryError(operation, path, other, error,
                                                                      "Pack generation already exists");
    }

    static int LoadPending(void *context, const char *directory, MMManagedManifest **out, MMManagedServices *services)
    {
        auto &binding = *static_cast<PackPublication *>(context);
        return binding.files.Attempt([&](const fs::path &path) {
            if (path != fs::u8path(directory))
                throw std::runtime_error("Invalid staged pack path");
            auto manifest = binding.files.Manifest(binding.stage.id);
            *services = binding.files.Services();
            *out = manifest.release();
            return 1;
        });
    }
};

struct IsoStaging
{
    Store &store;
    Staged stage;
    ManagedFiles files{store.Root(), {}};

    static void DirectoryError(void *context, MMManagedDirectoryOperation operation, const char *path,
                               const char *other, int error)
    {
        static_cast<IsoStaging *>(context)->files.DirectoryError(operation, path, other, error,
                                                                "ISO staging directory already exists");
    }

    static void ImportError(void *context, const MMStockIsoSource *source, const char *output,
                            MMStockIsoResult result, const MMStockIsoImportError *error)
    {
        auto &binding = *static_cast<IsoStaging *>(context);
        binding.files.Attempt([&](const fs::path &) -> int {
            MM::ThrowStockIsoError(*source, output, result, *error);
        });
    }

    static int StageFolder(void *context, const char *directory)
    {
        auto &binding = *static_cast<IsoStaging *>(context);
        return binding.files.Attempt([&](const fs::path &) {
            binding.stage = binding.store.StageFolder(binding.stage.id, fs::u8path(directory));
            return 1;
        });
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
    Staged stage{id, {}, {}};
    FolderStaging binding{stage, sourcePaths, {stage.path, {}}};
    const auto services = binding.Services();
    const char *detail = nullptr;
    const auto result = mm_managed_stage(root.u8string().c_str(), definition.key, definition.archives,
                                        definition.archive_count, inputs.data(), inputs.size(), &services, &detail);
    binding.files.Check(result, detail);
    return stage;
}
Staged Store::StageISO(Id id, const fs::path &iso, const fs::path &baseISO, const fs::path &fixups)
{
    Def(id);
    const auto image = iso.u8string(), base = baseISO.u8string(), corrections = fixups.u8string();
    const MMStockIsoSource source{static_cast<MMStockExpansion>(id), image.c_str(), base.c_str(), corrections.c_str()};
    const auto storeRoot = root.u8string(), generation = NewGeneration();
    IsoStaging binding{*this, {id, {}, {}}};
    const MMManagedIsoStageServices services{&binding, IsoStaging::DirectoryError, IsoStaging::ImportError,
                                             IsoStaging::StageFolder, IsoStaging::DiscardStage};
    binding.files.Check(mm_managed_stage_iso(&source, storeRoot.c_str(), generation.c_str(), &services));
    return std::move(binding.stage);
}
void ImportISO(Id id, const fs::path &iso, const fs::path &baseISO, const fs::path &fixups, const fs::path &output)
{
    struct ImportError : MMStockIsoImportError
    {
        ~ImportError() { mm_stock_iso_error_dispose(this); }
    } error{};
    const auto image = iso.u8string(), base = baseISO.u8string(), corrections = fixups.u8string();
    const auto directory = output.u8string();
    const MMStockIsoSource source{static_cast<MMStockExpansion>(id), image.c_str(), base.c_str(), corrections.c_str()};
    const auto result = mm_stock_import_iso(source.pack, source.image, source.base_image, source.fixups_path,
                                            directory.c_str(), &error);
    if (result != MM_STOCK_ISO_OK)
        MM::ThrowStockIsoError(source, directory.c_str(), result, error);
}
void Store::Publish(Staged &stage)
{
    if (stage.path.empty())
        return;
    PackPublication binding{stage};
    const MMManagedPublishServices services{&binding, PackPublication::DirectoryError, PackPublication::LoadPending};
    const auto result = mm_managed_publish(root.u8string().c_str(), Def(stage.id).key, stage.generation.data(),
                                          stage.generation.size(), &services);
    binding.files.Check(result, nullptr, "Staged content changed before installation");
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
