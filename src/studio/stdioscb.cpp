/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */
/*****************************************************************************\
 *	stdioscb.cpp
 *
 *	Author: ******
 *	Date: March, 1995
 *
 *	This file contains the studio scrollbars class StudioScrollbars.  These are the frame
 *	and scene scrollbar master controls.
 *
\*****************************************************************************/

#include "soc.h"
#include "studio.h"
#include "document_storage_host.h"
ASSERTNAME

using GraphicalObjectRepresentation::fgokNoAnim;

/*****************************************************************************\
 *
 *	The studio scrollbars class.
 *
\*****************************************************************************/

RTCLASS(StudioScrollbars)

struct StudioScrollbars::ScrollHost : DocumentStorageHost
{
    StudioScrollbars &scrollbars;
    PScene frameScene = nullptr;
    PKidspaceGraphicObject soundThumb = nullptr;
    const MMStudioScrollServices services{this, Call};

    explicit ScrollHost(StudioScrollbars &scrollbars) : DocumentStorageHost(nullptr), scrollbars(scrollbars) {}

    static int Call(void *context, MMStudioScrollEffect effect, MMStudioScrollRequest *request)
    {
        auto &host = *static_cast<ScrollHost *>(context);
        auto &scrollbars = host.scrollbars;
        auto movie = scrollbars._pmvie;
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_SCROLL_FLUSH_FRAME: vpcex->FlushCid(cidFrameScrollbar); break;
            case MM_STUDIO_SCROLL_READ_RANGE:
                if (!movie)
                    return 0;
                if (request->scene)
                {
                    request->first = 0;
                    request->last = movie->Cscen() - 1;
                    request->current = movie->Iscen();
                }
                else
                {
                    host.frameScene = movie->Pscen();
                    if (!host.frameScene)
                        return 0;
                    request->first = host.frameScene->NfrmFirst();
                    request->last = host.frameScene->NfrmLast();
                    request->current = host.frameScene->Nfrm();
                }
                break;
            case MM_STUDIO_SCROLL_HAS_TRACK:
                return vapp.Pkwa()->PgobFromHid(request->scene ? kidSceneScrollbar : kidFrameScrollbar) != nullptr;
            case MM_STUDIO_SCROLL_READ_THUMB_WIDTH:
            case MM_STUDIO_SCROLL_READ_TRACK_WIDTH:
            {
                const long kid = effect == MM_STUDIO_SCROLL_READ_THUMB_WIDTH
                                     ? (request->scene ? kidSceneThumb : kidFrameThumb)
                                     : (request->scene ? kidSceneScrollbar : kidFrameScrollbar);
                const auto object = vapp.Pkwa()->PgobFromHid(kid);
                if (!object)
                    return 0;
                RC bounds;
                object->GetRc(&bounds, cooLocal);
                request->value = bounds.Dxp();
                break;
            }
            case MM_STUDIO_SCROLL_MOVE_THUMB:
            {
                auto thumb = (PKidspaceGraphicObject)vapp.Pkwa()->PgobFromHid(request->scene ? kidSceneThumb : kidFrameThumb);
                if (thumb)
                {
                    RC position;
                    thumb->GetPos(&position, pvNil);
                    thumb->FSetRep(chidNil, fgokNoAnim, ctgNil, request->value - position.xpLeft, 0, 0);
                }
                break;
            }
            case MM_STUDIO_SCROLL_IS_PLAYING: return movie->FPlaying();
            case MM_STUDIO_SCROLL_SHOW_COUNTER:
            {
                String number;
                number.FFormatSz(PszLit("%4d"), static_cast<LegacyLong>(request->value));
                const auto label = request->scene ? MM_STUDIO_SCROLL_LABEL_SCENE : MM_STUDIO_SCROLL_LABEL_FRAME;
                scrollbars._labels[label]->SetText(&number);
                break;
            }
            case MM_STUDIO_SCROLL_PLAY_TOOL_SOUND: movie->Pmcc()->PlayUISound(request->value); break;
            case MM_STUDIO_SCROLL_SEEK:
                return request->scene ? movie->FSwitchScen(request->value) : host.frameScene->FGotoFrm(request->value);
            case MM_STUDIO_SCROLL_SOUNDS_ENABLED: return movie->FSoundsEnabled();
            case MM_STUDIO_SCROLL_DRAIN_SOUNDS:
                if (request->value)
                    mm_frame_sound_queue_play(movie->SoundQueue());
                else
                    mm_frame_sound_queue_clear(movie->SoundQueue());
                break;
            case MM_STUDIO_SCROLL_UPDATE: scrollbars.Update(); break;
            case MM_STUDIO_SCROLL_READ_SOUND_MARKER:
            {
                const auto thumb = vapp.Pkwa()->PgobFromHid(kidFrameThumb);
                if (!thumb || !thumb->FIs(kclsKidspaceGraphicObject))
                {
                    Bug("Missing or invalid thumb GraphicsObject");
                    return 0;
                }
                host.soundThumb = static_cast<PKidspaceGraphicObject>(thumb);
                const auto state = host.soundThumb->Sno();
                if (state == kst1)
                    request->value = MM_STUDIO_SCROLL_SOUND_QUIET;
                else if (state == kst2)
                    request->value = MM_STUDIO_SCROLL_SOUND_CUE;
                else
                    request->value = MM_STUDIO_SCROLL_SOUND_UNSET;
                break;
            }
            case MM_STUDIO_SCROLL_WRITE_SOUND_MARKER:
                host.soundThumb->FChangeState(request->value == MM_STUDIO_SCROLL_SOUND_CUE ? kst2 : kst1);
                break;
            }
            return 1;
        });
    }
};

struct StudioScrollbars::SetupHost : DocumentStorageHost
{
    PMovie movie;
    PStudioScrollbars scrollbars = nullptr;
    const MMStudioScrollSetupServices services{this, Effect};

    explicit SetupHost(PMovie movie) : DocumentStorageHost(nullptr), movie(movie) {}

    static int Effect(void *context, MMStudioScrollSetupEffect effect, MMStudioScrollLabel label)
    {
        auto &host = *static_cast<SetupHost *>(context);
        const auto pending = host.exception;
        const int result = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_SCROLL_NEW_CONTROLS:
                host.scrollbars = NewObj StudioScrollbars(host.movie);
                return host.scrollbars != nullptr;
            case MM_STUDIO_SCROLL_NEW_LABEL:
            {
                static const long parents[] = {kidFrameText, kidSceneText, kidFps};
                const auto parent = vapp.Pkwa()->PgobFromHid(parents[label]);
                if (!parent)
                    return 0;
                RC absolute(0, 0, 0, 0), relative(0, 0, krelOne, krelOne);
                GraphicsObjectBlock block;
                block.Set(GraphicsObject::HidUnique(), parent, fgobNil, kginDefault, &absolute, &relative);
                auto &object = host.scrollbars->_labels[label];
                object = NewObj TextGraphicsObject(&block);
                return object != nullptr;
            }
            case MM_STUDIO_SCROLL_DROP_LABEL:
                ReleasePpo(&host.scrollbars->_labels[label]);
                break;
            case MM_STUDIO_SCROLL_DROP_CONTROLS:
                ReleasePpo(&host.scrollbars);
                break;
            }
            return 1;
        });
        if (pending)
            host.exception = pending;
        return result;
    }
};

/*****************************************************************************\
 *
 *	Constructor for the studio scrollbars.  This function is private; use
 *	PsscbNew() for public construction.
 *
\*****************************************************************************/
StudioScrollbars::StudioScrollbars(PMovie pmvie) : _pmvie(pmvie) {}

/*****************************************************************************\
 *
 *	Public constructor for the studio scrollbars.
 *
 *	Parameters:
 *		pmvie	-- the owner movie
 *
 *	Returns:
 *		A pointer to the scrollbars object, pvNil if failed.
 *
\*****************************************************************************/
PStudioScrollbars StudioScrollbars::PsscbNew(PMovie pmvie)
{
    AssertNilOrPo(pmvie, 0);

    SetupHost host(pmvie);
#ifdef SHOW_FPS
    constexpr bool showFps = true;
#else
    constexpr bool showFps = false;
#endif
    const auto status = mm_studio_scroll_setup(showFps, &host.services);
    host.Rethrow();
    AssertNilOrPo(host.scrollbars, 0);
    return status > 0 ? host.scrollbars : nullptr;
}

/*****************************************************************************\
 *
 *	FCmdScroll
 *		Handles scrollbar commands.  Cids to the StudioScrollbars are enqueued
 *		in the following format:
 *
 *		EnqueueCid(cid, khidSscb, chtt, param1, param2, param3);
 *
 *		where: cid  = cidFrameScrollbar or cidSceneScrollbar
 *		       chtt = the tool type
 *
 *	Parameters:
 *		pcmd -- pointer to command info
 *
 *	Returns:
 *		fTrue if the command was handled
 *
\*****************************************************************************/
bool StudioScrollbars::FCmdScroll(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    static_assert(cidFrameScrollbar == MM_STUDIO_SCROLL_FRAME && cidSceneScrollbar == MM_STUDIO_SCROLL_SCENE &&
                      cidStartScroll == MM_STUDIO_SCROLL_START && cidFrameThumb == MM_STUDIO_SCROLL_FRAME_THUMB &&
                      cidSceneThumb == MM_STUDIO_SCROLL_SCENE_THUMB && fcustCmd == MM_STUDIO_MOD_COMMAND,
                  "Studio scroll commands");
    static_assert(chttFButtonFW == MM_STUDIO_SCROLL_NEXT_FRAME && chttFButtonRW == MM_STUDIO_SCROLL_PREVIOUS_FRAME &&
                      chttSButtonFW == MM_STUDIO_SCROLL_NEXT_SCENE && chttSButtonRW == MM_STUDIO_SCROLL_PREVIOUS_SCENE &&
                      chttButtonFWEnd == MM_STUDIO_SCROLL_LAST && chttButtonRWEnd == MM_STUDIO_SCROLL_FIRST &&
                      chttScrollbar == MM_STUDIO_SCROLL_TRACK && chttThumb == MM_STUDIO_SCROLL_THUMB,
                  "Studio scroll operations");

    ScrollHost host(*this);
    int handled = mm_studio_scroll_command(pcmd->cid, pcmd->rglw[0], pcmd->rglw[1], pcmd->rglw[2] != 0,
                                          &_scrollState, &host.services);
    host.Rethrow();
    return handled > 0;
}

/*****************************************************************************\
 *
 *	Update
 *		Update the studio scrollbars.
 *
 *	Parameters:
 *		None.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::Update(void)
{
    AssertThis(0);

    ScrollHost host(*this);
    const int refreshed = mm_studio_scroll_refresh(&_scrollState, &host.services);
    host.Rethrow();
#ifdef SHOW_FPS
    if (refreshed <= 0)
        return;
    MMI32 whole, hundredths;
    if (mm_studio_scroll_sample_fps(&_fps, TsCurrent(), _pmvie->TsStart(), _pmvie->Cnfrm(), &whole, &hundredths))
    {
        String label;
        label.FFormatSz(PszLit("%2d.%02d fps"), static_cast<LegacyLong>(whole), static_cast<LegacyLong>(hundredths));
        _labels[MM_STUDIO_SCROLL_LABEL_FPS]->SetText(&label);
    }
#else
    (void)refreshed;
#endif
}

/*****************************************************************************\
 *
 *	Change the owner movie for these scroll bars
 *
 *	Parameters:
 *		pmvie - new movie
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::SetMvie(PMovie pmvie)
{
    _pmvie = pmvie;
    Update();
}

/*****************************************************************************\
 *
 *	Start a period of no autoadjusting on the scroll bars
 *
 *	Parameters:
 *		Nothing.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::StartNoAutoadjust(void)
{
    AssertThis(0);

    Assert(_pmvie && _pmvie->Pscen(), "Bad scene");
    ScrollHost host(*this);
    mm_studio_scroll_autoadjust(&_scrollState, 0, &host.services);
    host.Rethrow();
}

void StudioScrollbars::EndNoAutoadjust(void)
{
    AssertThis(0);
    ScrollHost host(*this);
    mm_studio_scroll_autoadjust(&_scrollState, 1, &host.services);
    host.Rethrow();
}

void StudioScrollbars::SetSndFrame(bool fSoundInFrame)
{
    ScrollHost host(*this);
    mm_studio_scroll_sound_marker(fSoundInFrame, &host.services);
    host.Rethrow();
}

#ifdef DEBUG

/*****************************************************************************\
 *
 *	Mark memory used by the StudioScrollbars
 *
 *	Parameters:
 *		None.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::MarkMem(void)
{
    AssertThis(0);

    StudioScrollbars_PAR::MarkMem();
}

/*****************************************************************************\
 *
 *	Assert the validity of the StudioScrollbars
 *
 *	Parameters:
 *		grf - bit array of options.
 *
 *	Returns:
 *		Nothing.
 *
\*****************************************************************************/
void StudioScrollbars::AssertValid(LegacyUlong grf)
{
    StudioScrollbars_PAR::AssertValid(fobjAllocated);
}

#endif // DEBUG
