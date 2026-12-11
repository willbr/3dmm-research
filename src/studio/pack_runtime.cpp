/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_pack_runtime.h"
#include "managed_pack_errors.h"
#include "studio_settings.h"
#include "mm/content_vfs.hpp"
#include "mm/managed_runtime.h"
#include "mm/stock_content.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <utility>
namespace StudioPacks
{
namespace
{
namespace fs = std::filesystem;
std::unique_ptr<Store> store;
Preferences active;
std::array<Info, 3> infos;
std::array<Info, 3> external;
StudioContent::Products legacy;
MM::Content::Vfs filesystem;
std::basic_string<KauaiSettings::NameChar> Native(const std::string &text)
{
    return {text.begin(), text.end()};
}
std::string Settings(bool write, const std::string &input = {})
{
    auto key = Native("Software\\Microsoft\\Microsoft Kids\\3D Movie Maker"), name = Native("ExpansionPacks");
    auto &backend = StudioSettings::IniBackend();
    KauaiSettings::Request request;
    request.type = KauaiSettings::Type::String;
    request.write = write;
    bool missing = false, wrong = false;
    if (write)
    {
        auto text = Native(input);
        text.push_back(0);
        if (!KauaiSettings::Access(backend, key.c_str(), name.c_str(), text.data(),
                                   std::uint32_t(text.size() * sizeof(text[0])), request))
            throw std::runtime_error("Cannot save expansion settings");
        return input;
    }
    std::vector<KauaiSettings::NameChar> buffer(16384);
    if (!KauaiSettings::Access(backend, key.c_str(), name.c_str(), buffer.data(),
                               std::uint32_t(buffer.size() * sizeof(buffer[0])), request, &missing, &wrong) ||
        wrong)
        throw std::runtime_error("Cannot read expansion settings");
    if (missing)
        return {};
    std::string result;
    for (auto c : buffer)
    {
        if (!c)
            break;
        if (c > 127)
            throw std::runtime_error("Invalid expansion setting text");
        result += char(c);
    }
    return result;
}
MMStockProduct ProductView(const StudioContent::Product &product) noexcept
{
    return {product.sourceId.data(), product.title.data(), product.sourceId.size(), product.title.size(),
            sizeof(StudioContent::Char)};
}
StudioContent::Text ProductText(const void *data, std::size_t count, unsigned unit)
{
    if (unit == sizeof(StudioContent::Char))
        return {static_cast<const StudioContent::Char *>(data), count};
    const auto *ascii = static_cast<const char *>(data);
    return {ascii, ascii + count};
}
Info External(const fs::path &contentRoot, std::size_t index)
{
    const auto &def = *mm_stock_expansion_definition(static_cast<MMStockExpansion>(index));
    struct DirectoryProbe
    {
        const fs::path &root;
        std::exception_ptr error;
    } lookup{contentRoot, {}};
    const char *folder;
    MMStockStatus status;
    const auto result = mm_stock_inspect_external(
        [](void *p, MMStockLocation, const char *child) {
            auto &host = *static_cast<DirectoryProbe *>(p);
            try { return fs::is_directory(host.root / child) ? MM_STOCK_READY : MM_STOCK_MISSING; }
            catch (...) { host.error = std::current_exception(); return MM_STOCK_ERROR; }
        },
        [](void *p, const char *child, MMVfsVisit *visit, void *receiver) -> int {
            auto &host = *static_cast<DirectoryProbe *>(p);
            try { return MM::Content::ReadDirectory(host.root / child, visit, receiver); }
            catch (...) { host.error = std::current_exception(); return MM_VFS_IO; }
        },
        &lookup, def.source_title, def.source_folder, def.archives, def.archive_count, &status, &folder);
    if (lookup.error)
        std::rethrow_exception(lookup.error);
    if (result == MM_VFS_MEMORY)
        throw std::bad_alloc();
    if (result != MM_VFS_OK)
        throw std::runtime_error(mm_vfs_error(result));
    if (!folder)
        return {};
    return {true, status == MM_STOCK_READY, (contentRoot / folder).u8string(), {}};
}

MMStockStatus StockStatus(const Info &info)
{
    if (info.valid)
        return MM_STOCK_READY;
    return info.installed ? MM_STOCK_INVALID : MM_STOCK_MISSING;
}

template <class Host, class Operation> int RunManaged(void *context, Operation operation, int failed = 0)
{
    auto &host = *static_cast<Host *>(context);
    try
    {
        return operation(host);
    }
    catch (...)
    {
        host.error = std::current_exception();
        return failed;
    }
}

struct StartupPacks
{
    const fs::path &content;
    ManagedPackErrors files;
    std::exception_ptr error;

    static void DirectoryError(void *context, MMManagedDirectoryOperation operation, const char *path,
                               const char *other, int error)
    {
        ManagedPackErrors::OperationError(&static_cast<StartupPacks *>(context)->files, operation, path, other, error);
    }

    static int Removed(void *context, MMStockExpansion pack, MMManagedResult result, std::size_t kept,
                       const char *detail)
    {
        return RunManaged<StartupPacks>(context, [&](auto &host) {
            active[pack].enabled = false;
            try
            {
                host.files.Check(result, detail);
                if (kept)
                    std::fprintf(stderr, "Expansion removal preserved changed files: %s\n",
                                 mm_stock_expansion_definition(pack)->label);
            }
            catch (const std::exception &failure)
            {
                std::fprintf(stderr, "Expansion removal pending: %s\n", failure.what());
            }
            host.files.failure = {};
            return 1;
        });
    }

    static int Project(void *context, MMStockExpansion pack, const MMManagedPreferenceView *row, const char *path,
                       MMManagedResult result, const char *detail)
    {
        return RunManaged<StartupPacks>(context, [&](auto &host) {
            auto &preference = active[pack];
            if (!row->generation_length)
                preference.generation.clear();
            preference.enabled = row->enabled != 0;
            preference.remove = row->remove != 0;
            preference.sourceId = row->source_id;
            Info info;
            info.installed = row->generation_length != 0;
            try
            {
                host.files.CheckInspection(info, path, result, detail);
            }
            catch (const std::exception &failure)
            {
                info.error = failure.what();
            }
            host.files.failure = {};
            infos[pack] = std::move(info);
            external[pack] = External(host.content, pack);
            return 1;
        });
    }

    static int Save(void *context)
    {
        return RunManaged<StartupPacks>(context, [](auto &) {
            SavePreferences(active);
            return 1;
        });
    }

    static void ReadProduct(void *, std::size_t index, MMStockProduct *row) noexcept
    {
        *row = ProductView(legacy.entries[index]);
    }
};
} // namespace
Preferences SavedPreferences()
{
    return Parse(Settings(false));
}
void SavePreferences(const Preferences &preferences)
{
    Settings(true, Serialize(preferences));
}
Store &ManagedStore()
{
    if (!store)
        throw std::runtime_error("Expansion manager is not initialized");
    return *store;
}
MM::Content::Vfs &Filesystem()
{
    return filesystem;
}
const Preferences &ActivePreferences()
{
    return active;
}
void Initialize(const StudioContent::Text &contentRoot)
{
    auto overridePath = std::getenv("THREEDMM_PACK_DIR");
    auto root = overridePath && *overridePath ? fs::u8path(overridePath)
                                              : fs::u8path(StudioSettings::IniPath()).parent_path() / "content/packs";
    if (!root.is_absolute())
        throw std::runtime_error("THREEDMM_PACK_DIR must be absolute");
    store.reset(new Store(root));
    const auto text = Settings(false);
    active = Parse(text);
    legacy = StudioContent::ReadProducts(contentRoot.c_str());
    const fs::path contentPath(contentRoot);
    MMManagedPreferenceView packs[MM_STOCK_EXPANSION_COUNT];
    static_assert(std::tuple_size<Preferences>::value == MM_STOCK_EXPANSION_COUNT);
    for (std::size_t i = 0; i < active.size(); ++i)
    {
        const auto &row = active[i];
        packs[i] = {row.generation.data(), row.generation.size(), row.enabled, row.remove, row.sourceId};
    }
    StartupPacks startup{contentPath, {}, {}};
    const MMManagedStartupServices services{&startup, StartupPacks::DirectoryError, StartupPacks::Removed,
        StartupPacks::Project, StartupPacks::Save, legacy.status == StudioContent::Status::Ready ? legacy.entries.size() : 0,
        StartupPacks::ReadProduct};
    if (!mm_managed_startup(store->Root().u8string().c_str(), packs, text.empty(), &services))
        std::rethrow_exception(startup.error);
    filesystem = MM::Content::Vfs{};
    filesystem.MountRetail(contentPath, MM_STOCK_RETAIL_DISCOVER);
    for (std::size_t i = 0; i < 3; ++i)
    {
        struct CatalogueMount
        {
            const Info &managed, &external;
            std::exception_ptr error;

            const Info &Installation(MMStockLocation location) const
            {
                return location == MM_STOCK_MANAGED ? managed : external;
            }
        } host{infos[i], external[i], {}};
        const MMStockMount services{&host,
            [](void *p, MMStockLocation location, const char *) {
                return StockStatus(static_cast<CatalogueMount *>(p)->Installation(location));
            },
            [](void *p, MMStockLocation location, const char *, const char *source) -> int {
                auto &state = *static_cast<CatalogueMount *>(p);
                try
                {
                    filesystem.MountDirectory(source, fs::u8path(state.Installation(location).path));
                    return 1;
                }
                catch (...) { state.error = std::current_exception(); return -1; }
            }};
        const auto &definition = *mm_stock_expansion_definition(static_cast<MMStockExpansion>(i));
        if (!mm_stock_mount_expansion(MM_STOCK_CATALOGUE, active[i].enabled, active[i].remove,
                                      definition.source_title, definition.source_folder, &services))
            std::rethrow_exception(host.error);
    }
}
StudioContent::Products Products()
{
    if (legacy.status != StudioContent::Status::Ready)
        return legacy;

    std::vector<MMStockProduct> products;
    products.reserve(legacy.entries.size());
    for (const auto &product : legacy.entries)
        products.push_back(ProductView(product));
    std::array<MMStockExpansionProduct, MM_STOCK_EXPANSION_COUNT> packs;
    static_assert(std::tuple_size<decltype(packs)>::value == std::tuple_size<Preferences>::value);
    for (std::size_t i = 0; i < packs.size(); ++i)
    {
        packs[i] = {active[i].sourceId, infos[i].valid, external[i].valid, active[i].enabled, active[i].remove};
    }
    struct Publication
    {
        StudioContent::Products products;
        std::exception_ptr error;
    } publication;
    const auto status = mm_stock_publish_products(products.data(), products.size(), packs.data(),
        [](void *context, const MMStockProduct *row) noexcept -> int {
            auto &output = *static_cast<Publication *>(context);
            try
            {
                output.products.entries.push_back({ProductText(row->id, row->id_length, row->unit),
                                                   ProductText(row->title, row->title_length, row->unit)});
                return 1;
            }
            catch (...) { output.error = std::current_exception(); return 0; }
        }, &publication);
    if (publication.error)
        std::rethrow_exception(publication.error);
    switch (status)
    {
    case MM_STOCK_PRODUCTS_OK: return std::move(publication.products);
    case MM_STOCK_PRODUCTS_MEMORY: throw std::bad_alloc();
    case MM_STOCK_PRODUCTS_SOURCE_CONFLICT:
        throw std::runtime_error("An expansion source ID is already used by another product");
    case MM_STOCK_PRODUCTS_PORTABLE_CONFLICT:
        throw std::runtime_error("Source ID 6 is already assigned to a different product");
    default: throw std::runtime_error("Cannot publish the product list");
    }
}
Access Resolve(const std::string &longName, const std::string &shortName, std::string &path)
{
    static_assert(int(Access::Legacy) == MM_STOCK_ACCESS_LEGACY && int(Access::Available) == MM_STOCK_ACCESS_AVAILABLE &&
                  int(Access::Disabled) == MM_STOCK_ACCESS_DISABLED && int(Access::Missing) == MM_STOCK_ACCESS_MISSING);
    MMStockAccessState packs[MM_STOCK_EXPANSION_COUNT];
    for (std::size_t i = 0; i < active.size(); ++i)
        packs[i] = {active[i].enabled, active[i].remove, StockStatus(infos[i]), StockStatus(external[i]),
                    infos[i].path.c_str()};
    const char *managedPath = nullptr;
    const auto result = mm_stock_resolve_access(shortName.data(), shortName.size(), longName.data(), longName.size(),
                                                packs, &managedPath);
    if (managedPath)
        path = managedPath;
    return static_cast<Access>(result);
}
struct Edits::State
{
    MMManagedEdits edits;
    Store store;
    std::string root;
    std::exception_ptr error;

    explicit State(const Store &current) : store(current), root(store.Root().u8string()) {}

    static MMStockExpansion Pack(std::size_t index)
    {
        if (index >= MM_STOCK_EXPANSION_COUNT)
            throw std::out_of_range("Invalid expansion pack index");
        return static_cast<MMStockExpansion>(index);
    }

    static Preference PreferenceFrom(const MMManagedPreference &row)
    {
        return {row.generation, row.enabled != 0, row.remove != 0, row.source_id};
    }

    static void RecordPublishFailure(void *context, MMManagedResult result, const char *detail)
    {
        auto &files = *static_cast<ManagedPackErrors *>(context);
        files.Attempt([&] {
            files.Check(result, detail, "Staged content changed before installation");
            return 1;
        });
    }

    static void RecordDiscardFailure(void *context, MMManagedResult result, const char *detail)
    {
        auto &files = *static_cast<ManagedPackErrors *>(context);
        files.Attempt([&] {
            files.Check(result, detail);
            return 1;
        });
    }

    static void LogDiscardFailure(void *context, MMManagedResult result, const char *detail)
    {
        auto &files = *static_cast<ManagedPackErrors *>(context);
        try
        {
            files.Check(result, detail);
        }
        catch (const std::exception &error)
        {
            std::fprintf(stderr, "Pack staging preserved: %s\n", error.what());
        }
        catch (...)
        {
            std::fputs("Pack staging preserved: unexpected error\n", stderr);
        }
        files.failure = {};
    }

    static void Check(MMManagedEditResult result, const std::exception_ptr &failure)
    {
        switch (result)
        {
        case MM_MANAGED_EDIT_OK:
            return;
        case MM_MANAGED_EDIT_ALREADY_MANAGED:
            throw std::runtime_error("This pack already has a managed installation");
        case MM_MANAGED_EDIT_READ_ONLY:
            throw std::runtime_error("External installations are read-only; the port cannot uninstall them");
        case MM_MANAGED_EDIT_FAILED:
            std::rethrow_exception(failure);
        }
    }
};

Edits::Edits() : state(std::make_unique<State>(ManagedStore()))
{
    const auto saved = SavedPreferences();
    MMManagedPreference rows[MM_STOCK_EXPANSION_COUNT]{};
    int enabled[MM_STOCK_EXPANSION_COUNT];
    for (std::size_t i = 0; i < saved.size(); ++i)
    {
        const auto &row = saved[i];
        std::copy_n(row.generation.c_str(), row.generation.size() + 1, rows[i].generation);
        rows[i].enabled = row.enabled;
        rows[i].remove = row.remove;
        rows[i].source_id = row.sourceId;
        enabled[i] = active[i].enabled;
    }
    mm_managed_edits_init(&state->edits, rows, enabled);
}

Edits::~Edits()
{
    ManagedPackErrors errors;
    const MMManagedEditFiles files{state->root.c_str(), &errors, ManagedPackErrors::OperationError,
                                    State::LogDiscardFailure};
    mm_managed_edits_cancel(&state->edits, &files);
    mm_managed_edits_dispose(&state->edits);
}

Preference Edits::Value(std::size_t index) const
{
    return State::PreferenceFrom(state->edits.values[State::Pack(index)]);
}

void Edits::SetEnabled(std::size_t index, bool enabled)
{
    mm_managed_edits_enable(&state->edits, State::Pack(index), enabled);
}

Info Edits::Inspect(std::size_t index) const
{
    const auto pack = State::Pack(index);
    if (mm_managed_edits_has_stage(&state->edits, pack))
    {
        const char *path = mm_managed_edits_pending_path(&state->edits, pack);
        return {true, true, path ? path : "", {}};
    }
    auto info = state->store.Inspect(Id(pack), State::PreferenceFrom(state->edits.values[pack]));
    return info.installed ? info : external[pack];
}

bool Edits::Managed(std::size_t index) const
{
    return mm_managed_edits_is_managed(&state->edits, State::Pack(index)) != 0;
}

void Edits::Install(std::size_t index, const fs::path &source, const fs::path &baseISO, const fs::path &fixups)
{
    struct InstallHost
    {
        State &state;
        const fs::path &source, &baseISO, &fixups;
    } host{*state, source, baseISO, fixups};
    const auto result = mm_managed_edits_install(
        &state->edits, State::Pack(index),
        [](void *context, MMStockExpansion pack) -> MMManagedStage * {
            auto &host = *static_cast<InstallHost *>(context);
            MMManagedStage *native = nullptr;
            RunManaged<State>(&host.state, [&](auto &owner) {
                auto stage = fs::is_directory(host.source)
                                 ? owner.store.StageFolder(Id(pack), host.source)
                                 : owner.store.StageISO(Id(pack), host.source, host.baseISO, host.fixups);
                native = stage.stage.release();
                return 1;
            });
            return native;
        },
        &host);
    State::Check(result, state->error);
}

void Edits::ToggleRemove(std::size_t index)
{
    ManagedPackErrors errors;
    const MMManagedEditFiles files{state->root.c_str(), &errors, ManagedPackErrors::OperationError,
                                    State::RecordDiscardFailure};
    State::Check(mm_managed_edits_toggle_remove(&state->edits, State::Pack(index), &files), errors.failure);
}

void Edits::Commit()
{
    ManagedPackErrors errors;
    const MMManagedEditFiles files{state->root.c_str(), &errors, ManagedPackErrors::OperationError,
                                    State::RecordPublishFailure};
    const auto committed = mm_managed_edits_commit(
        &state->edits, &files,
        [](void *context, const MMManagedPreference *rows) {
            return RunManaged<State>(context, [&](auto &) {
                Preferences preferences;
                for (std::size_t i = 0; i < preferences.size(); ++i)
                    preferences[i] = State::PreferenceFrom(rows[i]);
                SavePreferences(preferences);
                return 1;
            });
        }, state.get());
    if (!committed)
        std::rethrow_exception(errors.failure ? errors.failure : state->error);
}
} // namespace StudioPacks
