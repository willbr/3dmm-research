/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

  stdiobrw.cpp

  Author: ******

  Date: April, 1995

    Review Status: Reviewed

    This file contains the code which invokes browsers
    and applies browser selections.

    Studio Independent Browsers:
    BASE --> CommandHandler --> KidspaceGraphicObject	-->	BrowserDisplay  (Browser display class)
    BrowserDisplay --> BrowserList  (Browser list class; chunky based)
    BrowserDisplay --> BrowserText  (Browser text class)
    BrowserDisplay --> BrowserList --> BrowserNamedList  (Browser named list class)

    Studio Dependent Browsers:
    BrowserDisplay --> BrowserText --> BrowserAction  (Browser action class)
    BrowserDisplay --> BrowserList --> BrowserPropActor	(Browser prop/actor class)
    BrowserDisplay --> BrowserList --> BrowserBackground	(Browser background class)
    BrowserDisplay --> BrowserList --> BrowserCamera	(Browser camera class)
    BrowserDisplay --> BrowserList --> BrowserNamedList --> BrowserMusic (Browser music class)
    BrowserDisplay --> BrowserList --> BrowserNamedList --> BrowserMusic --> BrowserImportSound (Browser import sound class)

NOTE:  In this implementation, browsers are considered to be studio related.
If for any reason one wanted to decouple them from the studio, then	it would
be easy for browser.cpp to enqueue cids for
    1) SetTagTool and
    2) ApplySelection (which would take a browser identifying argument).
The studio (or anyone else) could then apply all browser based selections.

The chunky based browsers come in two categories:
    1) Content spanning potentially multiple products (eg, bkgds, actors)
    2) Content which is a child of an existing selection.
Browsers of type 1) are cno based.  They sort on the basis of the cno of the
thumbnail chunk. The contents of the thumbnail chunk then point to the cno
of the CD content.
Browsers of type 2) are chid based. They sort on the basis of the chid of the
thumbnail chunk.  The contents of the thumbnail chunk then point to the chid
of the CD content.

***************************************************************************/

#include <exception>
#include "soc.h"
#include "studio.h"
#include "document_storage_host.h"
#include "mm/sound_resource.h"

ASSERTNAME

/***************************************************************************
 *
 * Handle Browser Ready command
 * A Browser Ready command signals the invocation of an empty browser
 *
 * Parameters:
 *	pcmd - Pointer to the command to process.
 *	pcmd[0] = kid of Browser (type)
 *  pcmd[1] = kid first frame.  Thumb kid is this + kidBrowserThumbOffset
 *  pcmd[2] = kid of first control
 *  pcmd[3] = x,y offsets
 *
 * Returns:
 * 	fTrue if it handled the command, else fFalse.
 *
 **************************************************************************/
const long kglpbrcnGrow = 5;

struct Studio::BrowserLaunchHost : DocumentStorageHost
{
    Studio &studio;
    PCommand command;
    PBrowserDisplay browser = nullptr;
    PBrowserContext context = nullptr;
    const MMStudioBrowserLaunchServices services{this, Call};

    BrowserLaunchHost(Studio &studio, PCommand command)
        : DocumentStorageHost(nullptr), studio(studio), command(command) {}

    PBrowserRollCall &RollCall(const MMStudioBrowserLaunch &launch)
    {
        return launch.prop ? studio._pbrwrProp : studio._pbrwrActr;
    }

    PBrowserDisplay Create(const MMStudioBrowserLaunch &launch)
    {
        static_assert(stySfx == MM_SOUND_STYLE_EFFECT && stySpeech == MM_SOUND_STYLE_SPEECH &&
                          styMidi == MM_SOUND_STYLE_MUSIC && ksidInvalid == MM_STUDIO_BROWSER_NONE,
                      "Browser launch shares the sound styles and unset source");
        static const long soundGlasses[] = {kidFXGlass, kidSpeechGlass, kidMidiGlass};
        switch (launch.family)
        {
        case MM_STUDIO_BROWSER_BACKGROUNDS: return BrowserBackground::PbrwbNew(studio._pcrm);
        case MM_STUDIO_BROWSER_CAMERAS: return BrowserCamera::PbrwcNew(studio._pcrm);
        case MM_STUDIO_BROWSER_TEMPLATES:
            return BrowserPropActor::PbrwpNew(studio._pcrm, launch.prop ? kidPropGlass : kidActorGlass);
        case MM_STUDIO_BROWSER_ACTIONS: return BrowserAction::PbrwaNew(studio._pcrm);
        case MM_STUDIO_BROWSER_SOUNDS:
            return BrowserMusic::PbrwmNew(studio._pcrm, soundGlasses[launch.sound_style - MM_SOUND_STYLE_EFFECT],
                                          launch.sound_style, &studio);
        case MM_STUDIO_BROWSER_IMPORT_SOUNDS:
            return BrowserImportSound::PbrwiNew(studio._pcrm, kidSoundsImportGlass, launch.sound_style);
        case MM_STUDIO_BROWSER_ROLL_CALL:
            Assert(!RollCall(launch), "Roll Call browser already up");
            return RollCall(launch) ? nullptr : BrowserRollCall::PbrwrNew(studio._pcrm, launch.id);
        default:
            return nullptr;
        }
    }

    bool Initialize(const MMStudioBrowserLaunch &launch)
    {
        const ChunkIdentification root{launch.root_type, launch.root_number};
        switch (launch.family)
        {
        case MM_STUDIO_BROWSER_ACTIONS:
            return static_cast<PBrowserText>(browser)->FInit(command, launch.selection, launch.first, &studio);
        case MM_STUDIO_BROWSER_IMPORT_SOUNDS:
            return static_cast<PBrowserImportSound>(browser)->FInit(command, root, &studio);
        case MM_STUDIO_BROWSER_ROLL_CALL:
            return static_cast<PBrowserRollCall>(browser)->FInit(command, launch.root_type, launch.first, &studio);
        default:
            return static_cast<PBrowserList>(browser)->FInit(command, launch.key, launch.selection, launch.source,
                                                            root, launch.child_type, &studio,
                                                            static_cast<PBrowserListContext>(context));
        }
    }

    static int Call(void *instance, MMStudioBrowserLaunchEffect effect, MMStudioBrowserLaunchRequest *request)
    {
        auto &host = *static_cast<BrowserLaunchHost *>(instance);
        auto &studio = host.studio;
        const auto &launch = request->browser;
        const auto pending = host.exception;
        const int status = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_LAUNCH_BUSY:
                if (request->enabled)
                    vapp.BeginLongOp();
                else
                    vapp.EndLongOp();
                break;
            case MM_STUDIO_LAUNCH_HAS_MOVIE:
                AssertNilOrPo(studio._pmvie, 0);
                return studio._pmvie != nullptr;
            case MM_STUDIO_LAUNCH_PREPARE_CONTEXTS:
                if (!studio._pglpbrcn)
                    studio._pglpbrcn = DynamicArray::PglNew(size(PBrowserContext), kglpbrcnGrow);
                return studio._pglpbrcn != nullptr;
            case MM_STUDIO_LAUNCH_HAS_SCENE: return studio._pmvie->Pscen() != nullptr;
            case MM_STUDIO_LAUNCH_CHECK_TEMPLATE_SCENE:
                Assert(studio._pmvie->Pscen(), "Actor browser requires scene");
                break;
            case MM_STUDIO_LAUNCH_READ_BACKGROUND:
            {
                auto scene = studio._pmvie->Pscen();
                auto background = scene->Pbkgd();
                Assert(background, "Pbkgd() Nil");
                TAG tag;
                if (!background || !scene->FGetTagBkgd(&tag))
                    return 0;
                request->tag = TagToCore(tag);
                request->background_number = mm_background_owner_binding(background)->number;
                request->camera = mm_background_owner_camera(background)->current;
                break;
            }
            case MM_STUDIO_LAUNCH_READ_ACTION:
            {
                auto scene = studio._pmvie->Pscen();
                auto actor = scene ? scene->PactrSelected() : nullptr;
                if (!actor)
                {
                    Bug("No actor selected in action browser");
                    return 0;
                }
                request->action = actor->AnidCur();
                break;
            }
            case MM_STUDIO_LAUNCH_READ_SOUND_TOOL:
            {
                auto view = static_cast<PMovieView>(studio._pmvie->PddgGet(0));
                if (!view)
                    return 0;
                request->tag = view->ToolTag();
                break;
            }
            case MM_STUDIO_LAUNCH_FIND_CONTEXT:
                host.context = studio._PbrcnFromBrwdid(launch.id);
                if (!host.context)
                    return 0;
                host.context->AddRef();
                break;
            case MM_STUDIO_LAUNCH_NEW_CONTEXT:
                host.context = NewObj BrowserListContext;
                return host.context != nullptr;
            case MM_STUDIO_LAUNCH_CREATE:
                host.browser = host.Create(launch);
                return host.browser != nullptr;
            case MM_STUDIO_LAUNCH_PREPARE_ACTIONS:
                return static_cast<PBrowserAction>(host.browser)->FBuildGst(studio._pmvie->Pscen());
            case MM_STUDIO_LAUNCH_PREPARE_ROLL_CALL:
                if (!studio._pglcmg)
                {
                    studio._pglcmg = DynamicArray::PglNew(size(GokdCnoMap), kglcmgGrow);
                    if (!studio._pglcmg)
                        return 0;
                    studio._pglcmg->SetMinGrow(kglcmgGrow);
                }
                break;
            case MM_STUDIO_LAUNCH_INITIALIZE:
                return host.Initialize(launch);
            case MM_STUDIO_LAUNCH_DRAW:
                return host.browser->FDraw();
            case MM_STUDIO_LAUNCH_SAVE_CONTEXT:
                if (studio._PbrcnFromBrwdid(launch.id))
                    return 1;
                if (!studio._pglpbrcn || !studio._pglpbrcn->FAdd(&host.context))
                    return 0;
                host.context = nullptr;
                break;
            case MM_STUDIO_LAUNCH_PUBLISH_ROLL_CALL:
                host.RollCall(launch) = static_cast<PBrowserRollCall>(host.browser);
                break;
            case MM_STUDIO_LAUNCH_DROP_CONTEXT: ReleasePpo(&host.context); break;
            case MM_STUDIO_LAUNCH_DROP_BROWSER: ReleasePpo(&host.browser); break;
            case MM_STUDIO_LAUNCH_VISIBLE:
                vpcex->EnqueueCid(cidBrowserVisible, pvNil, pvNil, request->enabled ? 1 : 0);
                break;
            case MM_STUDIO_LAUNCH_OPEN_SORTER:
                return SceneSorter::PscrtNew(launch.id, studio._pmvie, &studio, studio._pcrm) != nullptr;
            case MM_STUDIO_LAUNCH_SORTER_ERROR: PushErc(ercSocCantInitSceneSort); break;
            case MM_STUDIO_LAUNCH_UNKNOWN: RawRtn(); break;
            }
            return 1;
        });
        if (pending)
            host.exception = pending;
        return status;
    }
};

bool Studio::FCmdBrowserReady(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    static const long ids[MM_STUDIO_LAUNCH_COUNT] = {
        kidBrwsBackground, kidBrwsCamera, kidBrwsProp, kidBrwsActor, kidBrwsAction, kidSSorterBackground,
        kidBrwsFX, kidBrwsSpeech, kidBrwsMidi, kidBrwsImportFX, kidBrwsImportSpeech, kidBrwsImportMidi,
        kidRollCallProp, kidRollCallActor
    };
    BrowserLaunchHost host(*this, pcmd);
    mm_studio_browser_launch(pcmd->rglw[0], vapp.SidProduct(), ids, &host.services);
    host.Rethrow();
    return fTrue;
}

/***************************************************************************
 *
 * Destroy browser context (when Studio destructs)
 *
 **************************************************************************/
void Studio::ReleaseBrcn(void)
{
    long ipbrcn;
    PBrowserContext pbrcn;

    if (pvNil == _pglpbrcn)
        return;

    for (ipbrcn = 0; ipbrcn < _pglpbrcn->IvMac(); ipbrcn++)
    {
        _pglpbrcn->Get(ipbrcn, &pbrcn);
        ReleasePpo(&pbrcn);
    }
    ReleasePpo(&_pglpbrcn);
}

/***************************************************************************
 *
 * Locate a browser pbrwd
 *
 **************************************************************************/
PBrowserContext Studio::_PbrcnFromBrwdid(long brwdid)
{
    AssertThis(0);
    if (!_pglpbrcn)
        return pvNil;

    for (long ipbrcn = 0; ipbrcn < _pglpbrcn->IvMac(); ++ipbrcn)
    {
        PBrowserContext pbrcn;
        _pglpbrcn->Get(ipbrcn, &pbrcn);
        if (pbrcn->state.id == brwdid)
        {
            return pbrcn;
        }
    }
    return pvNil;
}

/***************************************************************************
 *
 * Apply a Camera Selection.	(Browser callback)
 * thumSelect is an index and a chid
 *
 **************************************************************************/
void BrowserCamera::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    _pstdio->ChooseCamera(thumSelect);
}

/***************************************************************************
 *
 * Apply a Background Selection.	(Browser callback)
 * thumSelect is a cno
 *
 **************************************************************************/
void BrowserBackground::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    _pstdio->ChooseBackground(static_cast<MMI32>(sid), static_cast<ChunkNumber>(thumSelect));
}

/***************************************************************************
 *
 * Apply an Actor Selection.
 *
 * thumSelect is a cno
 *
 *
 **************************************************************************/
void BrowserPropActor::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    _pstdio->ChooseActorTemplate(static_cast<MMI32>(sid), static_cast<ChunkNumber>(thumSelect));
}

/***************************************************************************
 *
 * Apply an Action Selection.
 *
 * thumSelect is a chid
 *
 **************************************************************************/
void BrowserAction::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    _pstdio->ChooseAction(thumSelect, _celnStart);
}

/***************************************************************************
 *
 * Apply a Roll Call Selection.
 * thumSelect equals ithum
 *
 **************************************************************************/
void BrowserRollCall::_ApplySelection(long thumSelect, long sid)
{
    AssertThis(0);
    auto movie = _pstdio->Pmvie();
    MMI32 actor;
    if (movie && mm_movie_rollcall_browser_row(movie->ActorRollCall(), _ctg == kctgPrth, thumSelect, &actor) >= 0)
        _pstdio->ChooseRollCallActor(actor, _applyingSelection);
}
