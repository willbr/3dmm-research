/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_pack_runtime.h"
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
#include <set>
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
std::string Narrow(const StudioContent::Text &text)
{
    return {text.begin(), text.end()};
}
MMStockProduct ProductView(const StudioContent::Product &product)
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
    const auto &def = Definitions()[index];
    struct DirectoryProbe
    {
        const fs::path &root;
        std::exception_ptr error;
    } lookup{contentRoot, {}};
    const char *folder;
    const auto status = mm_stock_find_directory(
        [](void *p, MMStockLocation, const char *child) {
            auto &host = *static_cast<DirectoryProbe *>(p);
            try { return fs::is_directory(host.root / child) ? MM_STOCK_READY : MM_STOCK_MISSING; }
            catch (...) { host.error = std::current_exception(); return MM_STOCK_ERROR; }
        }, &lookup, MM_STOCK_CONTENT, def.sourceTitle, def.sourceFolder, &folder);
    if (lookup.error)
        std::rethrow_exception(lookup.error);
    if (status != MM_STOCK_READY)
        return {};
    const auto path = contentRoot / folder;
    Info info{true, true, path.u8string(), {}};
    std::set<std::string> names;
    for (const auto &entry : fs::directory_iterator(path))
    {
        auto name = entry.path().filename().u8string();
        for (auto &c : name)
            if (c >= 'a' && c <= 'z')
                c += 'A' - 'a';
        if (entry.is_regular_file())
            names.insert(name);
    }
    for (auto name : def.files)
    {
        for (auto &c : name)
            if (c >= 'a' && c <= 'z')
                c += 'A' - 'a';
        info.valid &= names.count(name) > 0;
    }
    return info;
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
    const fs::path &root;
    std::exception_ptr error;

    static int Remove(void *context, MMStockExpansion pack, const MMManagedPreferenceView *row)
    {
        return RunManaged<StartupPacks>(context, [&](auto &) {
            auto &preference = active[pack];
            preference.enabled = row->enabled != 0;
            try
            {
                if (store->Remove(Id(pack), preference))
                    std::fprintf(stderr, "Expansion removal preserved changed files: %s\n", Definitions()[pack].title);
                return 1;
            }
            catch (const std::exception &failure)
            {
                std::fprintf(stderr, "Expansion removal pending: %s\n", failure.what());
                return 0;
            }
        }, -1);
    }

    static int Inspect(void *context, MMStockExpansion pack, const MMManagedPreferenceView *row)
    {
        return RunManaged<StartupPacks>(context, [&](auto &host) {
            auto &preference = active[pack];
            if (!row->generation_length)
                preference.generation.clear();
            preference.enabled = row->enabled != 0;
            preference.remove = row->remove != 0;
            infos[pack] = store->Inspect(Id(pack), preference);
            external[pack] = External(host.root, pack);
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
    auto text = Settings(false);
    active = Parse(text);
    legacy = StudioContent::ReadProducts(contentRoot.c_str());
    if (text.empty() && legacy.status == StudioContent::Status::Ready)
        for (const auto &product : legacy.entries)
        {
            const auto view = ProductView(product);
            const auto index = mm_stock_product_expansion(&view);
            if (index == MM_STOCK_UNKNOWN_EXPANSION)
                continue;
            try
            {
                auto text = Narrow(product.sourceId);
                std::size_t end = 0;
                auto id = std::stoi(text, &end);
                if (end == text.size() && id > 0)
                    active[index].sourceId = id;
            }
            catch (...)
            {
            }
        }
    const fs::path contentPath(contentRoot);
    MMManagedPreferenceView packs[MM_STOCK_EXPANSION_COUNT];
    static_assert(std::tuple_size<Preferences>::value == MM_STOCK_EXPANSION_COUNT);
    for (std::size_t i = 0; i < active.size(); ++i)
    {
        const auto &row = active[i];
        packs[i] = {row.generation.data(), row.generation.size(), row.enabled, row.remove, row.sourceId};
    }
    StartupPacks startup{contentPath, {}};
    const MMManagedStartupServices services{&startup, StartupPacks::Remove, StartupPacks::Inspect, StartupPacks::Save};
    if (!mm_managed_startup(packs, text.empty(), &services))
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
                const auto &info = static_cast<CatalogueMount *>(p)->Installation(location);
                if (info.valid)
                    return MM_STOCK_READY;
                return info.installed ? MM_STOCK_INVALID : MM_STOCK_MISSING;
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
        const auto &definition = Definitions()[i];
        if (!mm_stock_mount_expansion(MM_STOCK_CATALOGUE, active[i].enabled, active[i].remove,
                                      definition.sourceTitle, definition.sourceFolder, &services))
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
        const auto &definition = Definitions()[i];
        packs[i] = {definition.sourceTitle, definition.sourceFolder, active[i].sourceId,
                    infos[i].valid, external[i].valid, active[i].enabled, active[i].remove};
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
    int index = Identify(shortName);
    if (index < 0)
        index = Identify(longName);
    if (index < 0)
        return Access::Legacy;
    if (!active[index].enabled && (infos[index].installed || external[index].installed))
        return Access::Disabled;
    if (active[index].remove)
        return Access::Disabled;
    if (infos[index].installed)
    {
        path = infos[index].path;
        return infos[index].valid ? Access::Available : Access::Missing;
    }
    return Access::Legacy;
}
Edits::Edits() : original(SavedPreferences()), values(original)
{
    for (std::size_t i = 0; i < 3; ++i)
        beforeRemoval[i] = values[i].remove ? active[i].enabled : values[i].enabled;
}
Edits::~Edits()
{
    for (auto &stage : staged)
        try
        {
            ManagedStore().Discard(stage);
        }
        catch (const std::exception &error)
        {
            std::fprintf(stderr, "Pack staging preserved: %s\n", error.what());
        }
}
Info Edits::Inspect(std::size_t index) const
{
    if (!staged.at(index).generation.empty())
        return {true, true, staged[index].path.u8string(), {}};
    auto info = ManagedStore().Inspect(Id(index), values.at(index));
    return info.installed ? info : external.at(index);
}
bool Edits::Managed(std::size_t index) const
{
    return !values.at(index).generation.empty() || !staged.at(index).generation.empty();
}
void Edits::Install(std::size_t index, const fs::path &source, const fs::path &baseISO, const fs::path &fixups)
{
    if (Managed(index))
        throw std::runtime_error("This pack already has a managed installation");
    staged.at(index) = fs::is_directory(source) ? ManagedStore().StageFolder(Id(index), source)
                                                : ManagedStore().StageISO(Id(index), source, baseISO, fixups);
    values[index].generation = staged[index].generation;
    values[index].enabled = true;
    values[index].remove = false;
}
void Edits::ToggleRemove(std::size_t index)
{
    if (!staged.at(index).generation.empty())
    {
        ManagedStore().Discard(staged[index]);
        values[index] = original[index];
        return;
    }
    if (!Managed(index))
        throw std::runtime_error("External installations are read-only; the port cannot uninstall them");
    if (values[index].remove)
    {
        values[index].remove = false;
        values[index].enabled = beforeRemoval[index];
    }
    else
    {
        beforeRemoval[index] = values[index].enabled;
        values[index].remove = true;
        values[index].enabled = false;
    }
}
void Edits::Commit()
{
    struct CommitHost
    {
        std::array<Staged, MM_STOCK_EXPANSION_COUNT> &stages;
        const Preferences &values;
        std::exception_ptr error;
    } host{staged, values, {}};
    Preferences committed = values;
    int pending[MM_STOCK_EXPANSION_COUNT];
    for (std::size_t i = 0; i < staged.size(); ++i)
        pending[i] = !staged[i].generation.empty() && !staged[i].path.empty();
    const MMManagedCommitServices services{
        &host,
        [](void *context, MMStockExpansion pack) {
            return RunManaged<CommitHost>(context, [&](auto &binding) {
                ManagedStore().Publish(binding.stages[pack]);
                return 1;
            });
        },
        [](void *context) {
            return RunManaged<CommitHost>(context, [](auto &binding) {
                SavePreferences(binding.values);
                return 1;
            });
        },
        [](void *context, MMStockExpansion pack) {
            auto &stage = static_cast<CommitHost *>(context)->stages[pack];
            stage.path.clear();
            stage.generation.clear();
        }};
    if (!mm_managed_commit(pending, &services))
        std::rethrow_exception(host.error);
    original = std::move(committed);
}
} // namespace StudioPacks
