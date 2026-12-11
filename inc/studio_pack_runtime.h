/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef STUDIO_PACK_RUNTIME_H
#define STUDIO_PACK_RUNTIME_H
#include "mm/stock_content.h"
#include "studio_packs.h"
#include "studio_content.h"
#include <memory>
namespace MM::Content
{
class Vfs;
}
namespace StudioPacks
{
void Initialize(const StudioContent::Text &contentRoot);
Store &ManagedStore();
const Preferences &ActivePreferences();
Preferences SavedPreferences();
void SavePreferences(const Preferences &preferences);
struct ProductCatalogue
{
    MMStockProductSnapshot *rows;
    StudioContent::Status status;
    std::uint32_t error;
};
// The row snapshot is borrowed until the next pack initialization.
ProductCatalogue Products() noexcept;
MM::Content::Vfs &Filesystem();
std::array<MMStockAccessState, MM_STOCK_EXPANSION_COUNT> AccessStates();
class Edits
{
    struct State;
    std::unique_ptr<State> state;

  public:
    Edits();
    ~Edits();
    Preference Value(std::size_t index) const;
    void SetEnabled(std::size_t index, bool enabled);
    Info Inspect(std::size_t index) const;
    bool Managed(std::size_t index) const;
    void Install(std::size_t index, const std::filesystem::path &source, const std::filesystem::path &baseISO,
                 const std::filesystem::path &fixups);
    void ToggleRemove(std::size_t index);
    void Commit();
};
} // namespace StudioPacks
#endif
