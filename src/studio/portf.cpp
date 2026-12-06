/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

#include "studio.h"
#include "portfolio_host.h"
#include "mm/portfolio.h"
#include <exception>

ASSERTNAME

namespace
{
static_assert(kpfPortOpenMovie == MM_PORTFOLIO_OPEN_MOVIE &&
              kpfPortOpenSound == MM_PORTFOLIO_OPEN_SOUND &&
              kpfPortOpenTexture == MM_PORTFOLIO_OPEN_TEXTURE);
static_assert(fpfPortPrevMovie == int(MM_PORTFOLIO_PREVIEW_MOVIE) &&
              fpfPortPrevSound == int(MM_PORTFOLIO_PREVIEW_SOUND) &&
              fpfPortPrevTexture == int(MM_PORTFOLIO_PREVIEW_BITMAP));

constexpr MMPortfolioOpenDialogs OpenDialogs{
    {idsPortfOpenMovieTitle, idsPortfMovieFilterLabel, idsPortfMovieFilterExt,
     fpfPortPrevMovie, kwavPortOpenMovie, 1, 0},
    {idsPortfOpenSoundTitle, idsPortfSoundFilterLabel, idsPortfSoundMidiFilterExt,
     fpfPortPrevMovie | fpfPortPrevSound, kwavPortOpenSound, 1, 0},
    {idsPortfOpenSoundTitle, idsPortfSoundFilterLabel, idsPortfSoundWaveFilterExt,
     fpfPortPrevMovie | fpfPortPrevSound, kwavPortOpenSound, 1, 0},
    {idsPortfOpenTextureTitle, idsPortfTextureFilterLabel, idsPortfTextureFilterExt,
     fpfPortPrevTexture, cnoNil, 1, 0}
};

struct PortfolioDialogHost
{
    Filename *selection;
    StudioPortfolio::Request request;
    Filename users;
    String title;
    achar filter[2 * kcchMaxStn + 3];
    std::exception_ptr error;
    const MMPortfolioDialogServices services{this, Effect};

    explicit PortfolioDialogHost(Filename *selection) : selection(selection) {}

    bool Prepare(const MMPortfolioDialog &dialog)
    {
        if (dialog.users_directory)
        {
            vapp.GetFniUsers(&users);
            request.initialDirectory = &users;
        }

        String label, pattern;
        if (!vapp.FGetStnApp(dialog.title, &title) ||
            !vapp.FGetStnApp(dialog.filter_label, &label) ||
            !vapp.FGetStnApp(dialog.filter_pattern, &pattern))
            return false;
#ifdef KAUAI_SDL3
        if (dialog.filter_pattern == idsPortfMovieFilterExt)
        {
            label.SetSz(PszLit("3DMM movies (*.3mm, *.vmm)"));
            pattern.SetSz(PszLit("*.3mm;*.vmm"));
        }
#endif
        // The window backends expect two NUL-terminated strings followed by an extra NUL.
        const auto patternStart = label.Cch() + 1;
        const auto end = patternStart + pattern.Cch() + 1;
        label.GetSz(filter);
        pattern.GetSz(&filter[patternStart]);
        filter[end] = chNil;

        request.open = dialog.open != 0;
        request.filter = filter;
        request.title = title.Prgch();
        request.previews = dialog.previews;
        request.sound = dialog.sound;
        return true;
    }

    static int Effect(void *context, MMPortfolioDialogEffect effect, const MMPortfolioDialog *dialog, int value)
    {
        auto &host = *static_cast<PortfolioDialogHost *>(context);
        try
        {
            switch (effect)
            {
            case MM_PORTFOLIO_PREPARE: return host.Prepare(*dialog);
            case MM_PORTFOLIO_STOP_MOVIE_SOUNDS: StopAllMovieSounds(); break;
            case MM_PORTFOLIO_ENSURE_INTERACTIVE: vapp.EnsureInteractive(); break;
            case MM_PORTFOLIO_SET_ACTIVE: vapp.SetFInPortfolio(value != 0); break;
            case MM_PORTFOLIO_CHOOSE: return StudioPortfolio::Choose(host.selection, host.request);
            case MM_PORTFOLIO_STOP_DIALOG_SOUNDS: vpsndm->StopAll(sqnNil, sclNil); break;
            case MM_PORTFOLIO_CLOSED: vpcex->EnqueueCid(cidPortfolioClosed, 0, 0, value); break;
            case MM_PORTFOLIO_RESULT: vpcex->EnqueueCid(cidPortfolioResult, 0, 0, value); break;
            case MM_PORTFOLIO_REMEMBER: vapp.SetPortfolioDoc(host.selection); break;
            }
            return 1;
        }
        catch (...)
        {
            if (!host.error)
                host.error = std::current_exception();
            return -1;
        }
    }

    bool Finish(int status) const
    {
        if (error)
            std::rethrow_exception(error);
        return status > 0;
    }
};
} // namespace

bool FPortOpenCommand(LegacyLong kind, LegacyLong soundTarget, LegacyLong directory)
{
    Filename selection;
    PortfolioDialogHost host(&selection);
    const int status = mm_portfolio_open_command(kind, soundTarget == kidMidiGlass, directory == kpfPortDirUsers,
                                                 &OpenDialogs, &host.services);
    if (status == 0)
        Bug("Unrecognized portfolio open type.");
    return host.Finish(status);
}

bool FPortGetFniMovieOpen(Filename *selection)
{
    AssertVarMem(selection);
    PortfolioDialogHost host(selection);
    return host.Finish(mm_portfolio_choose_dialog(&OpenDialogs.movie, &host.services));
}

bool FPortGetFniMovieSave(Filename *selection, LegacyLong filterLabel, LegacyLong filterPattern, LegacyLong title,
                          achar *defaultExtension, PString defaultName)
{
    AssertVarMem(selection);
    AssertNilOrPo(defaultName, 0);
    const MMPortfolioDialog dialog{title, filterLabel, filterPattern, fpfPortPrevMovie, kwavPortSaveMovie, 0, 0};
    PortfolioDialogHost host(selection);
    host.request.defaultExtension = defaultExtension;
    host.request.defaultName = defaultName;
    return host.Finish(mm_portfolio_choose_dialog(&dialog, &host.services));
}

bool FPortGetFniOpen(Filename *selection, achar *filter, achar *title, Filename *initialDirectory,
                     LegacyUlong previews, ChunkNumber sound)
{
    StudioPortfolio::Request request;
    request.open = true;
    request.filter = filter;
    request.title = title;
    request.initialDirectory = initialDirectory;
    request.previews = previews;
    request.sound = sound;
    return StudioPortfolio::Choose(selection, request);
}
