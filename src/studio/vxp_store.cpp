// Licensed under the MIT License.
#include "studio_vxp_store.h"
#include "pack_archive.h"
#include "pack_hash.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <exception>
#include <fstream>
#include <map>
#include <random>
#include <stdexcept>
#include <sqlite3.h>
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
fs::path Checked(const fs::path &root, const std::string &hash)
{
    Require(hash.size() == 64 && std::all_of(hash.begin(), hash.end(),
                                             [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }),
            "Invalid VXP installation identity");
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
} // namespace
namespace
{
bool HashIdentity(const std::string &hash)
{
    return hash.size() == 64 && std::all_of(hash.begin(), hash.end(),
                                            [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

MMWide FileBytes(std::uintmax_t bytes)
{
    return {static_cast<MMU32>(bytes & 0xffffffffU), static_cast<MMI32>(bytes >> 32)};
}

sqlite3_int64 StoredBytes(MMWide bytes)
{
    return static_cast<sqlite3_int64>((std::uint64_t(bytes.high) << 32) | bytes.low);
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
void SqlCheck(int code, sqlite3 *db)
{
    if (code != SQLITE_OK)
        throw std::runtime_error(std::string("VXP catalog: ") + sqlite3_errmsg(db));
}
void Sql(sqlite3 *db, const char *sql)
{
    SqlCheck(sqlite3_exec(db, sql, nullptr, nullptr, nullptr), db);
}
struct Statement
{
    sqlite3 *db;
    sqlite3_stmt *value = nullptr;
    Statement(sqlite3 *db, const char *sql) : db(db)
    {
        SqlCheck(sqlite3_prepare_v2(db, sql, -1, &value, nullptr), db);
    }
    ~Statement()
    {
        sqlite3_finalize(value);
    }
    void Bind(int index, const std::string &text)
    {
        SqlCheck(sqlite3_bind_text(value, index, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT), db);
    }
    void Bind(int index, sqlite3_int64 number)
    {
        SqlCheck(sqlite3_bind_int64(value, index, number), db);
    }
    bool Row()
    {
        const int code = sqlite3_step(value);
        if (code == SQLITE_ROW)
            return true;
        if (code == SQLITE_DONE)
            return false;
        SqlCheck(code, db);
        return false;
    }
    void Done()
    {
        Require(!Row(), "Unexpected VXP catalog result");
    }
    std::string Text(int column) const
    {
        const auto bytes = sqlite3_column_text(value, column);
        return bytes ? std::string(reinterpret_cast<const char *>(bytes), sqlite3_column_bytes(value, column))
                     : std::string();
    }
    sqlite3_int64 Number(int column) const
    {
        return sqlite3_column_int64(value, column);
    }
};
struct Transaction
{
    sqlite3 *db;
    bool committed = false;
    explicit Transaction(sqlite3 *db, bool write = true) : db(db)
    {
        Sql(db, write ? "BEGIN IMMEDIATE" : "BEGIN");
    }
    ~Transaction()
    {
        if (!committed)
            sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
    }
    void Commit()
    {
        Sql(db, "COMMIT");
        committed = true;
    }
};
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

struct Store::Catalog
{
    std::unique_ptr<sqlite3, decltype(&sqlite3_close)> db{nullptr, sqlite3_close};
    explicit Catalog(const fs::path &root)
    {
        const auto path = root / "catalog.sqlite3";
        Require(!fs::is_symlink(path), "VXP catalog is a symbolic link");
        sqlite3 *opened = nullptr;
        const int code = sqlite3_open_v2(path.u8string().c_str(), &opened,
                                         SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
        db.reset(opened);
        SqlCheck(code, db.get());
        SqlCheck(sqlite3_busy_timeout(db.get(), 10000), db.get());
        Sql(db.get(), "PRAGMA foreign_keys=ON; PRAGMA journal_mode=WAL;");
        Sql(db.get(), "CREATE TABLE IF NOT EXISTS metadata(key TEXT PRIMARY KEY,value TEXT NOT NULL);"
                      "CREATE TABLE IF NOT EXISTS packages(hash TEXT PRIMARY KEY,position INTEGER NOT NULL,name TEXT "
                      "NOT NULL,folded TEXT NOT NULL UNIQUE,author TEXT NOT NULL,shortname TEXT NOT NULL,enabled "
                      "INTEGER NOT NULL,error TEXT NOT NULL);"
                      "CREATE TABLE IF NOT EXISTS files(package TEXT NOT NULL REFERENCES packages(hash) ON DELETE "
                      "CASCADE,name TEXT NOT NULL,filename TEXT NOT NULL,bytes INTEGER NOT NULL,hash TEXT NOT "
                      "NULL,stamp TEXT NOT NULL,verified INTEGER NOT NULL,PRIMARY KEY(package,name));");
    }
    bool Ready()
    {
        Statement query(db.get(), "SELECT value FROM metadata WHERE key='schema'");
        if (!query.Row())
            return false;
        Require(query.Text(0) == "1", "Unsupported VXP catalog schema");
        return true;
    }
    void Put(const Installation &entry, sqlite3_int64 position)
    {
        Statement package(db.get(),
                          "INSERT INTO packages VALUES(?,?,?,?,?,?,?,?) ON CONFLICT(hash) DO UPDATE SET "
                          "position=excluded.position,name=excluded.name,folded=excluded.folded,author=excluded.author,"
                          "shortname=excluded.shortname,enabled=excluded.enabled,error=excluded.error");
        package.Bind(1, entry.hash);
        package.Bind(2, position);
        package.Bind(3, entry.name);
        package.Bind(4, V::Fold(entry.name));
        package.Bind(5, entry.author);
        package.Bind(6, entry.shortName);
        package.Bind(7, sqlite3_int64(entry.enabled));
        package.Bind(8, entry.error);
        package.Done();
        Statement clear(db.get(), "DELETE FROM files WHERE package=?");
        clear.Bind(1, entry.hash);
        clear.Done();
        for (std::size_t i = 0; i < mm_vxp_files_count(entry.files.get()); ++i)
        {
            const auto &file = *mm_vxp_files_at(entry.files.get(), i);
            Statement insert(db.get(), "INSERT INTO files VALUES(?,?,?,?,?,?,?)");
            insert.Bind(1, entry.hash);
            insert.Bind(2, file.name);
            insert.Bind(3, file.filename);
            insert.Bind(4, StoredBytes(file.bytes));
            insert.Bind(5, file.hash);
            insert.Bind(6, file.stamp);
            insert.Bind(7, sqlite3_int64(file.verified));
            insert.Done();
        }
    }
    std::vector<Installation> Load(const fs::path &root, MMVmmPackageCatalog *identities)
    {
        Transaction snapshot(db.get(), false);
        std::vector<Installation> entries;
        std::map<std::string, std::size_t> indices;
        Statement packages(db.get(),
                           "SELECT hash,name,author,shortname,enabled,error FROM packages ORDER BY position,rowid");
        while (packages.Row())
        {
            const auto hash = packages.Text(0);
            Require(HashIdentity(hash) && entries.size() < 10000, "Invalid VXP catalog entry");
            Installation entry{
                packages.Text(1), packages.Text(2), hash, packages.Number(4) != 0, root / hash / "package.vxp", {}};
            entry.shortName = packages.Text(3);
            entry.error = packages.Text(5);
            entry.memberDirectory = entry.archive.parent_path();
            const MMVmmCatalogEntry identity{entry.hash.c_str(), entry.name.c_str(), entry.shortName.c_str(), entry.enabled};
            if (!mm_vmm_package_catalog_append(identities, &identity))
                throw std::bad_alloc();
            indices[hash] = entries.size();
            entries.push_back(std::move(entry));
        }
        Statement files(db.get(), "SELECT package,name,filename FROM files WHERE name<>'' ORDER BY package,name");
        while (files.Row())
        {
            const auto hash = files.Text(0), filename = files.Text(2);
            Require(indices.count(hash) && fs::u8path(filename) == fs::u8path(filename).filename() && filename != "." &&
                        filename != "..",
                    "Invalid VXP catalog member");
            auto &entry = entries[indices.at(hash)];
            if (!entry.files)
                entry.files = CreatePackageFiles();
            AppendFile(*entry.files, files.Text(1), filename, "", "", 0, false);
        }
        snapshot.Commit();
        return entries;
    }
    PackageFiles Files(const std::string &hash)
    {
        auto files = CreatePackageFiles();
        Statement query(db.get(),
                        "SELECT name,filename,bytes,hash,stamp,verified FROM files WHERE package=? ORDER BY name");
        query.Bind(1, hash);
        while (query.Row())
        {
            Require(query.Number(2) >= 0 && mm_vxp_files_count(files.get()) <= V::Limits{}.members,
                    "Invalid cached VXP size/count");
            AppendFile(*files, query.Text(0), query.Text(1), query.Text(3), query.Text(4),
                       static_cast<std::uintmax_t>(query.Number(2)), query.Number(5) != 0);
        }
        return files;
    }
    void Verified(const std::string &hash, const MMVxpFiles &files)
    {
        Transaction transaction(db.get());
        for (std::size_t i = 0; i < mm_vxp_files_count(&files); ++i)
        {
            const auto &file = *mm_vxp_files_at(&files, i);
            Statement update(db.get(),
                             "UPDATE files SET stamp=?,verified=1 WHERE package=? AND name=? AND hash=? "
                             "AND bytes=? AND filename=?");
            update.Bind(1, file.stamp);
            update.Bind(2, hash);
            update.Bind(3, file.name);
            update.Bind(4, file.hash);
            update.Bind(5, StoredBytes(file.bytes));
            update.Bind(6, file.filename);
            update.Done();
            Require(sqlite3_changes(db.get()) == 1, "VXP catalog changed during verification");
        }
        transaction.Commit();
    }
};
Store::Store(std::filesystem::path directory) : root(fs::absolute(std::move(directory)))
{
    fs::create_directories(root);
    root = fs::canonical(root);
    catalog = std::make_unique<Catalog>(root);
    if (!catalog->Ready())
    {
        Transaction migration(catalog->db.get());
        if (!catalog->Ready())
        {
            const auto legacy = root / "catalog.json";
            if (fs::exists(legacy))
            {
                Require(!fs::is_symlink(legacy) && fs::file_size(legacy) <= 4 * 1024 * 1024, "Invalid VXP catalog");
                std::ifstream stream(legacy);
                const auto rows = Json::parse(stream);
                Require(rows.is_array() && rows.size() <= 10000, "Invalid VXP catalog entries");
                sqlite3_int64 position = 0;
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
                    catalog->Put(metadata, position++);
                }
            }
            Sql(catalog->db.get(), "INSERT INTO metadata VALUES('schema','1')");
        }
        migration.Commit();
    }
    ReloadCatalog();
}
Store::~Store() = default;

void Store::ReloadCatalog()
{
    decltype(identities) snapshot(mm_vmm_package_catalog_create(), mm_vmm_package_catalog_close);
    if (!snapshot)
        throw std::bad_alloc();
    auto loaded = catalog->Load(root, snapshot.get());
    if (identities)
        mm_vmm_package_catalog_replace(identities.get(), snapshot.release());
    else
        identities = std::move(snapshot);
    entries.swap(loaded);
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
        Transaction transaction(catalog->db.get());
        Statement position(catalog->db.get(), "SELECT position,enabled FROM packages WHERE hash=?");
        position.Bind(1, hash);
        Require(position.Row(), "VXP is not installed");
        metadata.enabled = position.Number(1) != 0;
        catalog->Put(metadata, position.Number(0));
        transaction.Commit();
        ReloadCatalog();
        return metadata;
    }
    auto files = catalog->Files(hash);
    if (VerifyFiles(root, hash, files.get(), forceValidation))
        catalog->Verified(hash, *files);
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
        Transaction transaction(catalog->db.get());
        Statement next(catalog->db.get(), "SELECT COALESCE(MAX(position),-1)+1 FROM packages");
        Require(next.Row(), "Cannot allocate VXP catalog position");
        const auto position = next.Number(0);
        catalog->Put(metadata, position);
        transaction.Commit();
        ReloadCatalog();
        return metadata;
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
    Transaction transaction(catalog->db.get());
    Statement update(catalog->db.get(), "UPDATE packages SET enabled=? WHERE hash=?");
    update.Bind(1, sqlite3_int64(enabled));
    update.Bind(2, hash);
    update.Done();
    Require(sqlite3_changes(catalog->db.get()) == 1, "VXP is not installed");
    transaction.Commit();
    ReloadCatalog();
}
} // namespace StudioV3dmm
