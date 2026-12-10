// Licensed under the MIT License.
#include "studio_vxp_store.h"
#include "pack_archive.h"
#include "pack_hash.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <exception>
#include <fstream>
#include <random>
#include <stdexcept>
#include <set>
namespace StudioV3dmm
{
namespace
{
namespace fs = std::filesystem;
namespace V = MM::V3dmm;
using Json = nlohmann::json;
void Require(bool value, const std::string &message)
{
    if (!value)
        throw std::runtime_error(message);
}
bool HashIdentity(const std::string &hash)
{
    return mm_sha256_text_valid(hash.data(), hash.size()) != 0;
}

fs::path Checked(const fs::path &root, const std::string &hash)
{
    Require(HashIdentity(hash), "Invalid VXP installation identity");
    auto path = root / hash;
    Require(!fs::is_symlink(path), "VXP installation is a symbolic link");
    Require(fs::weakly_canonical(path).parent_path() == fs::canonical(root), "VXP installation escaped its store");
    return path;
}
void Validate(const fs::path &path)
{
    const auto result = StudioPacks::CheckArchive(path, 256u * 1024 * 1024, path.extension() == ".3th");
    Require(result != MM_CHUNK_ARCHIVE_GRAPH, "VXP content has an invalid child graph");
    Require(result != MM_CHUNK_ARCHIVE_PAYLOAD, "Invalid VXP chunk payload");
    Require(result == MM_CHUNK_ARCHIVE_OK, "Invalid VXP chunky content");
}
MMWide FileBytes(std::uintmax_t bytes)
{
    return {static_cast<MMU32>(bytes & 0xffffffffU), static_cast<MMI32>(bytes >> 32)};
}

void AppendFile(MMVxpFiles &files, const std::string &name, const std::string &filename,
                const std::string &hash, const std::string &stamp, std::uintmax_t bytes, bool verified)
{
    Require(name.find('\0') == std::string::npos && filename.find('\0') == std::string::npos &&
                hash.find('\0') == std::string::npos,
            "Invalid VXP cached filename or hash");
    const MMVxpFile row{name.c_str(), filename.c_str(), hash.c_str(), stamp.c_str(), FileBytes(bytes),
                        verified && stamp.find('\0') == std::string::npos};
    if (!mm_vxp_files_append(&files, &row))
        throw std::bad_alloc();
}
[[noreturn]] void ThrowCatalogError(const MMVxpDbError &error)
{
    if (error.memory)
        throw std::bad_alloc();
    throw std::runtime_error(error.message);
}

void CheckCatalog(const MMVxpDatabase &catalog, bool ok)
{
    if (!ok)
        ThrowCatalogError(*mm_vxp_db_error(&catalog));
}

MMVxpInstallation DatabaseRow(const Installation &entry)
{
    return {entry.hash.c_str(), entry.name.c_str(), entry.author.c_str(),
            entry.shortName.c_str(), entry.error.c_str(), entry.enabled};
}

Installation ReadMetadata(const fs::path &root, const std::string &hash, bool enabled)
{
    const auto directory = Checked(root, hash);
    const auto archive = directory / "package.vxp";
    Require(!fs::is_symlink(archive), "Installed VXP archive is a symbolic link");
    const auto range = V::WholeFile(archive);
    const auto package = V::ReadPackage(range);
    const auto manifestPath = directory / "content.json";
    Require(!fs::is_symlink(manifestPath) && fs::file_size(manifestPath) <= 4 * 1024 * 1024,
            "Invalid VXP content manifest");
    std::ifstream stream(manifestPath);
    const auto manifest = Json::parse(stream);
    Require(manifest.is_object(), "Invalid VXP content hashes");
    Installation result{package.name, package.author, hash, enabled, archive, CreatePackageFiles(),
                        package.shortName, {}, directory};
    AppendFile(*result.files, "", "package.vxp", hash, "", range.length, false);
    for (const auto &member : package.members)
    {
        const auto extension = V::Extension(member.name);
        if (extension != ".3cn" && extension != ".3th")
            continue;
        const auto filename = std::to_string(member.index) + extension;
        const auto expected = manifest.at(filename).get<std::string>();
        Require(HashIdentity(expected), "Invalid installed VXP content hash");
        AppendFile(*result.files, member.name, filename, expected, "", member.bytes, false);
    }
    mm_vxp_files_sort(result.files.get());
    return result;
}

int ReadLegacyCatalog(const fs::path &root, MMVxpDbImportRow *append, void *writer)
{
    const auto legacy = root / "catalog.json";
    if (!fs::exists(legacy))
        return 1;
    Require(!fs::is_symlink(legacy) && fs::file_size(legacy) <= 4 * 1024 * 1024, "Invalid VXP catalog");
    std::ifstream stream(legacy);
    const auto rows = Json::parse(stream);
    Require(rows.is_array() && rows.size() <= 10000, "Invalid VXP catalog entries");
    std::set<std::string> hashes;
    for (const auto &row : rows)
    {
        const auto hash = row.at("hash").get<std::string>();
        Require(HashIdentity(hash), "Invalid VXP installation identity");
        Require(hashes.insert(hash).second, "Duplicate VXP catalog identity");
        const auto enabled = row.at("enabled").get<bool>();
        Installation metadata;
        try
        {
            metadata = ReadMetadata(root, hash, enabled);
        }
        catch (const std::exception &error)
        {
            metadata = {hash, "", hash, enabled, root / hash / "package.vxp", {}};
            metadata.error = error.what();
            // Keep a readable package's name even if its manifest is broken.
            try
            {
                const auto package = V::ReadPackage(V::WholeFile(metadata.archive));
                metadata.name = package.name;
                metadata.shortName = package.shortName;
            }
            catch (const std::exception &)
            {
            }
        }
        const auto entry = DatabaseRow(metadata);
        if (!append(writer, &entry, metadata.files.get()))
            return 0;
    }
    return 1;
}

std::string Stamp(const fs::path &path)
{
    return std::to_string(fs::last_write_time(path).time_since_epoch().count());
}
bool VerifyFiles(const fs::path &root, const std::string &hash, MMVxpFiles *files, bool force)
{
    struct FileAccess
    {
        fs::path directory, path;
        std::string stamp;
        std::exception_ptr error;
    } access{Checked(root, hash), {}, {}, {}};
    const MMVxpFileServices services{&access,
        [](void *context, const MMVxpFile *file, MMVxpFileObservation *observation) noexcept -> int {
            auto &state = *static_cast<FileAccess *>(context);
            try
            {
                state.path = state.directory / fs::u8path(file->filename);
                if (fs::is_symlink(state.path) || !fs::is_regular_file(state.path))
                    return 0;
                const auto bytes = FileBytes(fs::file_size(state.path));
                if (mm_wide_compare(file->bytes, bytes))
                    return 0;
                state.stamp = Stamp(state.path);
                *observation = {bytes, state.stamp.c_str()};
                return 1;
            }
            catch (...) { state.error = std::current_exception(); return 0; }
        },
        [](void *context, const MMVxpFile *, char *output) noexcept -> int {
            auto &state = *static_cast<FileAccess *>(context);
            try
            {
                const auto digest = StudioPacks::HashFile(state.path);
                std::copy_n(digest.c_str(), MM_SHA256_TEXT_BYTES, output);
                return 1;
            }
            catch (...) { state.error = std::current_exception(); return 0; }
        }};
    int changed;
    const auto result = mm_vxp_files_verify(files, force, &services, &changed);
    if (access.error)
        std::rethrow_exception(access.error);
    switch (result)
    {
    case MM_VXP_FILES_OK: return changed != 0;
    case MM_VXP_FILES_EMPTY: throw std::runtime_error("Installed VXP has no cached files");
    case MM_VXP_FILES_INVALID: throw std::runtime_error("Invalid VXP cached filename or hash");
    case MM_VXP_FILES_MISSING: throw std::runtime_error("Installed VXP content is missing or changed: " + access.path.u8string());
    case MM_VXP_FILES_HASH_READ: throw std::runtime_error("Cannot hash file: " + access.path.u8string());
    case MM_VXP_FILES_HASH_CHANGED: throw std::runtime_error("Installed VXP content has changed: " + access.path.u8string());
    case MM_VXP_FILES_UNSTABLE: throw std::runtime_error("Installed VXP changed during verification");
    case MM_VXP_FILES_MEMORY: throw std::bad_alloc();
    }
    throw std::runtime_error("Cannot verify VXP files");
}
} // namespace

PackageFiles CreatePackageFiles()
{
    auto *files = mm_vxp_files_create();
    if (!files)
        throw std::bad_alloc();
    return {files, mm_vxp_files_close};
}

fs::path Installation::MemberPath(const std::string &name) const
{
    const auto *file = mm_vxp_files_find(files.get(), name.c_str());
    if (!file || !*file->name || name.find('\0') != std::string::npos)
        throw std::out_of_range("VXP member is missing");
    return memberDirectory / fs::u8path(file->filename);
}

Store::Store(std::filesystem::path directory) : root(fs::absolute(std::move(directory)))
{
    fs::create_directories(root);
    root = fs::canonical(root);
    const auto path = root / "catalog.sqlite3";
    Require(!fs::is_symlink(path), "VXP catalog is a symbolic link");
    MMVxpDbError error;
    catalog.reset(mm_vxp_db_open(path.u8string().c_str(), &error));
    if (!catalog)
        ThrowCatalogError(error);

    struct LegacyInput
    {
        const fs::path &root;
        std::exception_ptr error;
    } input{root, {}};
    const auto read = [](void *context, MMVxpDbImportRow *append, void *writer) noexcept -> int {
        auto &legacy = *static_cast<LegacyInput *>(context);
        try { return ReadLegacyCatalog(legacy.root, append, writer); }
        catch (...) { legacy.error = std::current_exception(); return 0; }
    };
    const int ready = mm_vxp_db_migrate(catalog.get(), read, &input);
    if (input.error)
        std::rethrow_exception(input.error);
    CheckCatalog(*catalog, ready);
    ReloadCatalog();
}
Store::~Store() = default;

void Store::ReloadCatalog()
{
    decltype(identities) snapshot(mm_vmm_package_catalog_create(), mm_vmm_package_catalog_close);
    if (!snapshot)
        throw std::bad_alloc();
    struct CatalogView
    {
        const fs::path &root;
        std::vector<Installation> entries;
        std::exception_ptr error;
    } view{root, {}, {}};
    const auto visit = [](void *context, const MMVxpInstallation *row, MMVxpFiles *members) noexcept -> int {
        auto &state = *static_cast<CatalogView *>(context);
        try
        {
            PackageFiles files(members, mm_vxp_files_close);
            auto directory = state.root / row->hash;
            state.entries.push_back({row->name, row->author, row->hash, row->enabled != 0, directory / "package.vxp",
                                     std::move(files), row->short_name, row->error, std::move(directory)});
            return 1;
        }
        catch (...) { state.error = std::current_exception(); return 0; }
    };
    const int loaded = mm_vxp_db_read(catalog.get(), snapshot.get(), visit, &view);
    if (view.error)
        std::rethrow_exception(view.error);
    CheckCatalog(*catalog, loaded);
    if (identities)
        mm_vmm_package_catalog_replace(identities.get(), snapshot.release());
    else
        identities = std::move(snapshot);
    entries.swap(view.entries);
}

Installation Store::Resolve(const std::string &hash, bool forceValidation)
{
    Require(HashIdentity(hash), "VXP is not installed");
    const auto slot = mm_vmm_package_catalog_find(identities.get(), hash.c_str());
    Require(slot != MM_VMM_NO_CATALOG_ENTRY, "VXP is not installed");
    const auto &found = entries[slot];
    if (!found.error.empty())
    {
        // A failed legacy metadata import must not permanently poison a package
        // that has since been repaired or reinstalled at its original location.
        auto metadata = ReadMetadata(root, hash, found.enabled);
        VerifyFiles(root, hash, metadata.files.get(), true);
        const auto entry = DatabaseRow(metadata);
        int enabled;
        CheckCatalog(*catalog, mm_vxp_db_repair(catalog.get(), &entry, metadata.files.get(), &enabled));
        metadata.enabled = enabled != 0;
        ReloadCatalog();
        return metadata;
    }
    auto *records = mm_vxp_db_files(catalog.get(), hash.c_str());
    CheckCatalog(*catalog, records != nullptr);
    PackageFiles files(records, mm_vxp_files_close);
    if (VerifyFiles(root, hash, files.get(), forceValidation))
        CheckCatalog(*catalog, mm_vxp_db_verified(catalog.get(), hash.c_str(), files.get()));
    auto result = found;
    result.files = std::move(files);
    return result;
}
Installation Store::Install(const MM::V3dmm::Range &source)
{
    auto package = V::ReadPackage(source);
    auto stage = root / (".pending-" + std::to_string(std::random_device{}()));
    Require(fs::create_directory(stage), "Cannot create VXP staging directory");
    std::vector<fs::path> owned;
    try
    {
        auto archive = stage / "package.vxp";
        owned.push_back(archive);
        V::Copy(source, archive);
        package = V::ReadPackage(V::WholeFile(archive));
        auto hash = StudioPacks::HashFile(archive);
        for (const auto &entry : entries)
            if (V::Fold(entry.name) == V::Fold(package.name))
            {
                Require(entry.hash == hash, "A different VXP with this name is already installed: " + package.name);
                fs::remove(archive);
                fs::remove(stage);
                return Resolve(entry.hash);
            }
        auto destination = Checked(root, hash);
        if (!fs::exists(destination))
        {
            // Record every potential member before extraction, including partial writes.
            for (const auto &member : package.members)
            {
                auto ext = V::Extension(member.name);
                if (ext == ".3cn" || ext == ".3th")
                    owned.push_back(stage / (std::to_string(member.index) + ext));
            }
            auto files = V::Materialize(V::WholeFile(archive), stage);
            Json manifest = Json::object();
            for (const auto &file : files)
            {
                Validate(file.second);
                manifest[file.second.filename().u8string()] = StudioPacks::HashFile(file.second);
            }
            owned.push_back(stage / "content.json");
            std::ofstream record(owned.back(), std::ios::binary);
            record << manifest.dump(2) << '\n';
            record.close();
            Require(bool(record), "Cannot save VXP content hashes");
            fs::rename(stage, destination);
            owned.clear();
        }
        else
        {
            fs::remove(archive);
            fs::remove(stage);
        }
        auto metadata = ReadMetadata(root, hash, true);
        VerifyFiles(root, hash, metadata.files.get(), true);
        const auto entry = DatabaseRow(metadata);
        int created;
        CheckCatalog(*catalog, mm_vxp_db_install(catalog.get(), &entry, metadata.files.get(), &created));
        ReloadCatalog();
        return created ? metadata : Resolve(hash);
    }
    catch (...)
    {
        // No recursive deletion; preserve anything not created by this import.
        for (const auto &path : owned)
        {
            std::error_code ignored;
            fs::remove(path, ignored);
        }
        std::error_code ignored;
        if (fs::is_directory(stage, ignored) && fs::is_empty(stage, ignored))
            fs::remove(stage, ignored);
        throw;
    }
}
void Store::SetEnabled(const std::string &hash, bool enabled)
{
    Require(HashIdentity(hash), "VXP is not installed");
    CheckCatalog(*catalog, mm_vxp_db_set_enabled(catalog.get(), hash.c_str(), enabled));
    ReloadCatalog();
}
} // namespace StudioV3dmm
