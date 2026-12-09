/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_pack_runtime.h"
#include "studio_vxp_store.h"
#include "studio_iso.h"
#include "utestres.h"
#include "handle_services.h"
#include "platform_text.h"
#include "text_utf8.h"
#include "sdl_host.h"
#include "sdl_dialog.h"
#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_video.h>
#include <algorithm>
#include <mutex>
#include <stdexcept>
#include "studio.h"
#include "studio_pack_options.h"
#include "studio_v3dmm.h"
#undef size
namespace StudioPacks
{
std::string UTF8(const void *text, std::size_t characters)
{
    if (!characters)
        return {};
#if !defined(_WIN32) && !defined(UNICODE)
    return {static_cast<const char *>(text), characters};
#else
#ifdef UNICODE
    const auto encoding = BigLittle(KauaiText::Encoding::Utf16BE, KauaiText::Encoding::Utf16LE);
#else
    const auto encoding = KauaiText::Encoding::WindowsAnsi;
#endif
    const auto bytes = characters * sizeof(achar);
    const auto count = KauaiText::ToUtf16(text, bytes, encoding, nullptr, 0);
    std::vector<std::uint16_t> units(count);
    std::string result;
    if (count && KauaiText::ToUtf16(text, bytes, encoding, units.data(), count))
        KauaiText::EncodeUtf8(units, result);
    return result;
#endif
}
std::string UTF8(PString text)
{
    return UTF8(text->Psz(), text->Cch());
}
namespace
{
bool ReadUTF8(const std::string &utf8, ZString &text, std::size_t &count)
{
#if !defined(_WIN32) && !defined(UNICODE)
    if (utf8.size() > kcchMaxStn || utf8.find('\0') != std::string::npos)
        return false;
    count = utf8.size();
    std::copy(utf8.begin(), utf8.end(), text);
#else
    std::vector<std::uint16_t> units;
    if (!KauaiText::DecodeUtf8(utf8, units))
        return false;
#ifdef UNICODE
    if (units.size() > kcchMaxStn)
        return false;
    count = units.size();
    std::copy(units.begin(), units.end(), text);
#else
    const auto encoding = BigLittle(KauaiText::Encoding::Utf16BE, KauaiText::Encoding::Utf16LE);
    count = KauaiText::ToAnsi(units.data(), units.size() * sizeof(units[0]), encoding, nullptr, 0);
    if (count > kcchMaxStn || (!units.empty() && !count))
        return false;
    if (count && !KauaiText::ToAnsi(units.data(), units.size() * sizeof(units[0]), encoding, text, count))
        return false;
#endif
#endif
    text[count] = 0;
    return true;
}
}
bool SetText(PString text, const std::string &utf8)
{
    ZString native;
    std::size_t count;
    if (!ReadUTF8(utf8, native, count))
        return false;
    text->SetSz(native);
    return UTF8(text) == utf8;
}
bool SetFilename(const MMFilenameValue *path, const std::string &utf8, FileType type)
{
    ZString native;
    std::size_t count;
    if (utf8.find('\0') != std::string::npos || !ReadUTF8(utf8, native, count) || UTF8(native, count) != utf8)
        return false;
    MMSourcePath storage;
    const auto input = mm_source_path_view(&storage, sizeof(achar));
    mm_string_value_set(&input.path, native, static_cast<MMI32>(count));
    const auto host = KauaiFilenamePathHost();
    return mm_filename_build(path, &host, &input.path, type) != 0;
}
TagSourceAccess ResolveSource(const void *longText, MMU32 longCount, const void *shortText, MMU32 shortCount,
                              const MMFilenameValue *path)
{
    const auto longName = UTF8(longText, longCount);
    const auto shortName = UTF8(shortText, shortCount);
    if (shortName == "v3dmm" || longName == "Virtual3dmm")
        return StudioV3dmm::SourceRoot(path) ? TagSourceAccess::Available : TagSourceAccess::Missing;
    std::string directory;
    auto access = Resolve(longName, shortName, directory);
    switch (access)
    {
    case Access::Available:
        return SetFilename(path, directory, kftgDir) ? TagSourceAccess::Available : TagSourceAccess::Missing;
    case Access::Disabled:
        return TagSourceAccess::Disabled;
    case Access::Missing:
        return TagSourceAccess::Missing;
    default:
        return TagSourceAccess::Legacy;
    }
}
namespace
{
void Alert(const std::string &message, const char *title = "Expansions")
{
    KauaiDialogs::Session session;
    if (session.InitAlert(message, title, KauaiDialogs::AlertButtons::ok))
        KauaiSDL::RunDialog(session);
}
void Put(PDialog dialog, LegacyLong control, const std::string &text)
{
    String native;
    if (!SetText(&native, text))
        throw std::runtime_error("This path is too long or cannot be represented by the movie engine");
    auto item = dialog->IditFromSit(control);
    if (!dialog->FPutStn(item, &native))
        throw std::runtime_error("Cannot update expansion options");
    dialog->SetValues(item, item + 1);
}
std::filesystem::path Get(PDialog dialog, LegacyLong control)
{
    auto item = dialog->IditFromSit(control);
    if (!dialog->FGetValues(item, item + 1))
        throw std::runtime_error("Cannot read the selected path");
    String native;
    dialog->GetStn(item, &native);
    auto text = UTF8(&native);
    if (text.empty())
        throw std::runtime_error("Choose an installation source first");
    return std::filesystem::u8path(text);
}
struct Selection
{
    std::mutex mutex;
    bool waiting = false, ready = false;
    LegacyLong control = 0;
    std::string path, error;
};
std::string MetadataText(const std::string &bytes)
{
    return StudioV3dmm::Display(bytes);
}
struct VxpManager
{
    std::string selected, appliedSelection;
    bool rightSelected = false;
    bool initialized = false;
    static PMovie Movie()
    {
        auto studio = vpapp->Pstdio();
        return studio ? studio->Pmvie() : nullptr;
    }
    void Refresh(PDialog dialog)
    {
        const auto &entries = StudioV3dmm::Packages().Entries();
        const auto applied = StudioV3dmm::AppliedPackages(Movie());
        const auto find = [&](const std::string &hash) -> const StudioV3dmm::Installation * {
            for (const auto &entry : entries)
                if (entry.hash == hash)
                    return &entry;
            return nullptr;
        };
        if (!find(selected) && !entries.empty())
            selected = entries.front().hash;
        if (std::find(applied.begin(), applied.end(), appliedSelection) == applied.end())
            appliedSelection = applied.empty() ? std::string() : applied.front();
        const auto fill = [&](LegacyLong control, const std::vector<std::string> &hashes,
                              const std::string &selection) {
            auto list = dialog->IditFromSit(control);
            dialog->ClearList(list);
            String blank;
            dialog->FPutStn(list, &blank);
            for (const auto &hash : hashes)
            {
                if (auto entry = find(hash))
                {
                    String name;
                    if (SetText(&name, MetadataText(entry->name)))
                        dialog->FAddToList(list, &name);
                    if (hash == selection)
                        dialog->FPutStn(list, &name);
                }
            }
            dialog->SetValues(list, list + 1);
        };
        std::vector<std::string> installed;
        for (const auto &entry : entries)
            installed.push_back(entry.hash);
        fill(IDC_VXP_LIST, installed, selected);
        fill(IDC_VXP_APPLIED, applied, appliedSelection);
        auto movie = Movie();
        const bool editable = movie && !movie->FPlaying();
        dialog->FEnableControl(IDC_VXP_APPLY, editable && find(selected) &&
                                                  std::find(applied.begin(), applied.end(), selected) == applied.end());
        dialog->FEnableControl(IDC_VXP_UNAPPLY, editable && !appliedSelection.empty());
        dialog->FEnableControl(IDC_VXP_APPLY_ALL, editable && applied.size() < entries.size());
        dialog->FEnableControl(IDC_VXP_UNAPPLY_ALL, editable && !applied.empty());
        const auto current = find(rightSelected ? appliedSelection : selected);
        Put(dialog, IDC_VXP_STATUS,
            current ? "Author: " + MetadataText(current->author) : "No portable packages selected");
        initialized = true;
    }
    void Changed(PDialog dialog, LegacyLong item)
    {
        DialogItem binding;
        dialog->GetDit(item, &binding);
        try
        {
            if (binding.sitMin == IDC_VXP_IMPORT)
            {
                Filename filename;
                if (FPortGetFniOpen(&filename, PszLit("V3DMM expansions\0*.vxp\0\0"),
                                    PszLit("Install a V3DMM expansion"), nullptr, 0, 0))
                {
                    String path;
                    filename.GetStnPath(&path);
                    auto entry = StudioV3dmm::Packages().Install(
                        MM::V3dmm::WholeFile(std::filesystem::u8path(UTF8(&path))));
                    selected = entry.hash;
                    rightSelected = false;
                }
            }
            else if ((binding.sitMin == IDC_VXP_LIST || binding.sitMin == IDC_VXP_APPLIED) &&
                     dialog->FGetValues(item, item + 1))
            {
                String text;
                dialog->GetStn(item, &text);
                rightSelected = binding.sitMin == IDC_VXP_APPLIED;
                for (const auto &entry : StudioV3dmm::Packages().Entries())
                    if (MetadataText(entry.name) == UTF8(&text))
                        (rightSelected ? appliedSelection : selected) = entry.hash;
            }
            else
            {
                auto applied = StudioV3dmm::AppliedPackages(Movie());
                if (binding.sitMin == IDC_VXP_APPLY)
                {
                    applied.push_back(selected);
                    appliedSelection = selected;
                }
                else if (binding.sitMin == IDC_VXP_UNAPPLY)
                    applied.erase(std::remove(applied.begin(), applied.end(), appliedSelection), applied.end());
                else if (binding.sitMin == IDC_VXP_APPLY_ALL)
                {
                    for (const auto &entry : StudioV3dmm::Packages().Entries())
                        if (std::find(applied.begin(), applied.end(), entry.hash) == applied.end())
                            applied.push_back(entry.hash);
                }
                else if (binding.sitMin == IDC_VXP_UNAPPLY_ALL)
                    applied.clear();
                StudioV3dmm::SetAppliedPackages(Movie(), applied);
            }
            Refresh(dialog);
        }
        catch (const std::exception &error)
        {
            Alert(error.what(), "V3DMM");
        }
    }
};
void SDLCALL Chosen(void *context, const char *const *files, int)
{
    std::unique_ptr<std::shared_ptr<Selection>> owner(static_cast<std::shared_ptr<Selection> *>(context));
    auto state = *owner;
    std::lock_guard<std::mutex> lock(state->mutex);
    if (!files)
        state->error = SDL_GetError();
    else if (files[0])
        state->path = files[0];
    state->ready = true;
    state->waiting = false;
}
} // namespace
struct Options::Impl
{
    Edits edits;
    VxpManager packages;
    std::shared_ptr<Selection> selection = std::make_shared<Selection>();
    bool refreshed = false;
    void Refresh(PDialog dialog)
    {
        for (std::size_t i = 0; i < 3; ++i)
        {
            auto info = edits.Inspect(i);
            auto &preference = edits.values[i];
            auto &active = ActivePreferences()[i];
            std::string status = !info.installed      ? "Not installed"
                                 : preference.remove  ? "Removal queued (undo)"
                                 : !info.valid        ? "Files missing or changed"
                                 : preference.enabled ? "Enabled"
                                                      : "Disabled";
            if (info.valid && !edits.Managed(i))
                status += " (external)";
            else if (info.valid && !preference.remove &&
                     (active.generation != preference.generation || active.enabled != preference.enabled))
                status = "Next launch: " + std::string(preference.enabled ? "enabled" : "disabled");
            Put(dialog, IDC_PACK_STATUS_NICK + LegacyLong(i), status);
            auto item = dialog->IditFromSit(IDC_PACK_NICK + LegacyLong(i));
            dialog->PutCheck(item, preference.enabled && info.valid && !preference.remove);
            dialog->SetValues(item, item + 1);
            dialog->FEnableControl(IDC_PACK_NICK + LegacyLong(i), info.valid && !preference.remove);
            dialog->FEnableControl(IDC_PACK_INSTALL_NICK + LegacyLong(i), !edits.Managed(i));
            dialog->FEnableControl(IDC_PACK_REMOVE_NICK + LegacyLong(i), edits.Managed(i));
        }
        refreshed = true;
    }
    void Browse(PDialog dialog, LegacyLong control)
    {
        {
            std::lock_guard<std::mutex> lock(selection->mutex);
            if (selection->waiting)
                return;
            selection->waiting = true;
            selection->ready = false;
            selection->path.clear();
            selection->error.clear();
            selection->control = control == IDC_PACK_BASE_BROWSE     ? IDC_PACK_BASE
                                 : control == IDC_PACK_FIXUPS_BROWSE ? IDC_PACK_FIXUPS
                                                                     : IDC_PACK_SOURCE;
        }
        auto context = new std::shared_ptr<Selection>(selection);
        auto window = SDL_GetWindowFromID(KauaiSDL::Main().WindowID());
        static const SDL_DialogFileFilter iso[] = {{"Disc images", "iso"}}, zip[] = {{"Image fixups", "zip"}};
        if (control == IDC_PACK_FOLDER)
            SDL_ShowOpenFolderDialog(Chosen, context, window, nullptr, false);
        else
            SDL_ShowOpenFileDialog(Chosen, context, window, control == IDC_PACK_FIXUPS_BROWSE ? zip : iso, 1, nullptr,
                                   false);
    }
};
Options::Options() : impl(new Impl)
{
}
Options::~Options() = default;
void Options::Initialize(PDialog dialog)
{
    String base;
    if (SetText(&base, StudioContent::CurrentISO().image))
        dialog->FPutStn(dialog->IditFromSit(IDC_PACK_BASE), &base);
    for (std::size_t i = 0; i < 3; ++i)
        dialog->PutCheck(dialog->IditFromSit(IDC_PACK_NICK + LegacyLong(i)),
                         impl->edits.values[i].enabled && impl->edits.Inspect(i).valid);
}
bool Options::Handle(PDialog dialog, LegacyLong item, bool &handled)
{
    handled = false;
    try
    {
        if (item < 0)
        {
            if (!impl->refreshed)
                impl->Refresh(dialog);
            if (!impl->packages.initialized)
                impl->packages.Refresh(dialog);
            std::string path, error;
            LegacyLong control = 0;
            {
                std::lock_guard<std::mutex> lock(impl->selection->mutex);
                if (impl->selection->ready)
                {
                    path = impl->selection->path;
                    error = impl->selection->error;
                    control = impl->selection->control;
                    impl->selection->ready = false;
                }
            }
            if (!error.empty())
                Alert(error);
            if (!path.empty())
                Put(dialog, control, path);
            return false;
        }
        DialogItem binding;
        dialog->GetDit(item, &binding);
        auto control = binding.sitMin;
        if (control == IDC_VXP_LIST || control == IDC_VXP_APPLIED || control == IDC_VXP_APPLY ||
            control == IDC_VXP_UNAPPLY || control == IDC_VXP_APPLY_ALL || control == IDC_VXP_UNAPPLY_ALL ||
            control == IDC_VXP_IMPORT)
        {
            handled = true;
            impl->packages.Changed(dialog, item);
            return false;
        }
        else if (control == 1)
        {
            handled = true;
            impl->edits.Commit();
            return true;
        }
        if (control >= IDC_PACK_NICK && control <= IDC_PACK_FRANKIE)
        {
            handled = true;
            if (dialog->FGetValues(item, item + 1))
                impl->edits.values[control - IDC_PACK_NICK].enabled = dialog->FGetCheck(item);
            impl->Refresh(dialog);
        }
        else if (control >= IDC_PACK_INSTALL_NICK && control <= IDC_PACK_INSTALL_FRANKIE)
        {
            handled = true;
            auto source = Get(dialog, IDC_PACK_SOURCE);
            std::filesystem::path base, fixups;
            if (control == IDC_PACK_INSTALL_NICK && !std::filesystem::is_directory(source))
            {
                base = Get(dialog, IDC_PACK_BASE);
                fixups = Get(dialog, IDC_PACK_FIXUPS);
            }
            impl->edits.Install(control - IDC_PACK_INSTALL_NICK, source, base, fixups);
            impl->Refresh(dialog);
        }
        else if (control >= IDC_PACK_REMOVE_NICK && control <= IDC_PACK_REMOVE_FRANKIE)
        {
            handled = true;
            impl->edits.ToggleRemove(control - IDC_PACK_REMOVE_NICK);
            impl->Refresh(dialog);
        }
        else if (control == IDC_PACK_FOLDER || control == IDC_PACK_ISO || control == IDC_PACK_BASE_BROWSE ||
                 control == IDC_PACK_FIXUPS_BROWSE)
        {
            handled = true;
            impl->Browse(dialog, control);
        }
    }
    catch (const std::exception &error)
    {
        handled = item >= 0;
        Alert(error.what());
    }
    return false;
}
} // namespace StudioPacks
