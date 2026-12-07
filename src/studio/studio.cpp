/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

//
//
//
// Studio control code
//
// Created: Jan, 10, 1995
//
//
//

#include <ctime>
#include <cstring>
#include <exception>
#include "studio.h"
#include "document_storage_host.h"
#include "mm/studio_movie_load.h"
#include "mm/studio_navigation.h"
#include "studio_resources.h"
#ifdef WIN
#include <shlobj.h>
#endif

ASSERTNAME
RTCLASS(Studio)
RTCLASS(StudioClientCallbacks)

struct Studio::ControlHost : DocumentStorageHost
{
    Studio &studio;
    const Command *toolCommand;
    PMovieView toolView = nullptr;
    static constexpr int supportsMovieOnly =
#ifdef KAUAI_SDL3
        1;
#else
        0;
#endif
    const MMStudioPlaybackServices services{this, supportsMovieOnly, Call};

    explicit ControlHost(Studio &studio, const Command *toolCommand = nullptr)
        : DocumentStorageHost(nullptr), studio(studio), toolCommand(toolCommand) {}

    static int Call(void *context, MMStudioPlaybackEffect effect, MMStudioPlaybackRequest *request)
    {
        static_assert(cidPauseUntilClick == MM_STUDIO_PAUSE_CLICK && cidPauseForSound == MM_STUDIO_PAUSE_SOUND &&
                      cidClearPause == MM_STUDIO_PAUSE_CLEAR, "Studio pause commands");
        static_assert(kdtimSecond == MM_PLAYBACK_TICKS_PER_SECOND, "Studio tooltip clock");
        static_assert(chttNone == MM_STUDIO_TOOL_NONE && chttCompose == MM_STUDIO_TOOL_COMPOSE &&
                          chttTboxSelect == MM_STUDIO_TOOL_TEXT_SELECT && chttTboxStory == MM_STUDIO_TOOL_TEXT_STORY &&
                          chttTboxScroll == MM_STUDIO_TOOL_TEXT_SCROLL &&
                          chttNormalizeRot == MM_STUDIO_TOOL_NORMALIZE_ROTATION && chttSooner == MM_STUDIO_TOOL_SOONER &&
                          chttRotateX == MM_STUDIO_TOOL_ROTATE_X && chttRotateY == MM_STUDIO_TOOL_ROTATE_Y &&
                          chttRotateZ == MM_STUDIO_TOOL_ROTATE_Z && chttSquash == MM_STUDIO_TOOL_SQUASH &&
                          chttShrink == MM_STUDIO_TOOL_SHRINK && chttSceneChopFwd == MM_STUDIO_TOOL_CHOP_FORWARD &&
                          chttSceneNuke == MM_STUDIO_TOOL_DELETE_SCENE && chttActorNuke == MM_STUDIO_TOOL_DELETE_ACTOR &&
                          chttSceneChopBack == MM_STUDIO_TOOL_CHOP_BACK &&
                          chttNormalizeSize == MM_STUDIO_TOOL_NORMALIZE_SIZE &&
                          chttRotateNorm == MM_STUDIO_TOOL_ROTATE_NORM &&
                          chttTransformNorm == MM_STUDIO_TOOL_TRANSFORM_NORM &&
                          chttRecordSameAction == MM_STUDIO_TOOL_RECORD_ACTION &&
                          chttActorEasel == MM_STUDIO_TOOL_ACTOR_EASEL && chttAction == MM_STUDIO_TOOL_ACTION &&
                          chttLooper == MM_STUDIO_TOOL_LOOPER && chttMatcher == MM_STUDIO_TOOL_MATCHER &&
                          chttSounder == MM_STUDIO_TOOL_SOUNDER && chttListener == MM_STUDIO_TOOL_LISTENER,
                      "Studio tool command values");
        static const long controls[] = {kidActorsActionBrowser, kidWorkspace, kidPlay, kidPausesSound, kidBackground,
                                        kidActorsSoonerButton, kidActorsLaterButton, kidActorsCover, kidTextsCover,
                                        kidSoundsCover, kidSettingsCover, kidScrollbarsCover, kidUndosCover, kidBooksCover,
                                        kidActorsCompose, kidActorsContinue, kidTextsSelect, kidSettingsBackground, kidUndo,
                                        kidActorsXY, kidActorsGround};
        static_assert(sizeof(controls) / sizeof(controls[0]) == MM_STUDIO_CONTROL_COUNT, "Studio control roles");
        static const long states[] = {kstDefault, kstFreeze, kstOpen, kstClosed, kstRecording, kstSelected, kstDisabled};
        static const long scripts[] = {kchidResetTools, kchidEnableSceneTools, kchidEnableActorTools, kchidEnableTboxTools,
                                       kchidResetXZAxisAndGround};
        auto &host = *static_cast<ControlHost *>(context);
        auto &studio = host.studio;
        auto app = static_cast<Application *>(vpappb);
        auto control = static_cast<PKidspaceGraphicObject>(request->control);
        if (effect == MM_STUDIO_PLAY_SCENE_BUSY && !request->value)
        {
            auto pending = host.exception;
            int ended = host.Guard([&] { app->EndLongOp(); return 1; });
            if (pending)
                host.exception = pending;
            return ended;
        }
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_PLAY_HAS_MOVIE:
                AssertNilOrPo(studio._pmvie, 0);
                return studio._pmvie != nullptr;
            case MM_STUDIO_PLAY_IS_PLAYING: return studio._pmvie && studio._pmvie->FPlaying();
            case MM_STUDIO_PLAY_HAS_SCENE: return studio._pmvie && studio._pmvie->Pscen();
            case MM_STUDIO_PLAY_SHIFT_HELD: return (app->GrfcustCur() & fcustShift) != 0;
            case MM_STUDIO_PLAY_FIND_CONTROL:
                request->control = app->Pkwa()->PgobFromHid(controls[request->role]);
                break;
            case MM_STUDIO_PLAY_HAS_CONTROL_STATE:
                return !control || !control->FIs(kclsKidspaceGraphicObject) || control->Sno() == states[request->value];
            case MM_STUDIO_PLAY_SET_CONTROL_STATE:
                if (!control || !control->FIs(kclsKidspaceGraphicObject))
                    return 0;
                AssertPo(control, 0);
                control->FChangeState(states[request->value]);
                break;
            case MM_STUDIO_PLAY_SET_WORKSPACE_FRONT:
                if (control && control->FIs(kclsKidspaceGraphicObject))
                {
                    AssertPo(control, 0);
                    control->SetZPlane(0);
                }
                break;
            case MM_STUDIO_PLAY_RUN_PAUSE_SCRIPT:
            {
                LegacyLong flag = FPure(request->value != 0);
                control->FRunScript((kstDefault << 16) | kchidSetPauseType, &flag, 1);
                break;
            }
            case MM_STUDIO_PLAY_READ_TOOLTIP: return app->FGetProp(kpridToolTipDelay, &request->value);
            case MM_STUDIO_PLAY_SET_TOOLTIP: app->FSetProp(kpridToolTipDelay, request->value); break;
            case MM_STUDIO_PLAY_BEGIN_MOVIE_ONLY:
#ifdef KAUAI_SDL3
                app->FBeginMovieOnlyPlayback();
#endif
                break;
            case MM_STUDIO_PLAY_END_MOVIE_ONLY:
#ifdef KAUAI_SDL3
                app->EndMovieOnlyPlayback();
#endif
                break;
            case MM_STUDIO_PLAY_TOGGLE: studio._pmvie->Play(); break;
            case MM_STUDIO_PLAY_EDIT_PAUSE: studio._pmvie->FPause(static_cast<WaitReason>(request->value), 0); break;
            case MM_STUDIO_PLAY_UNKNOWN_PAUSE: Bug("Unknown cid"); break;
            case MM_STUDIO_PLAY_STEP_ACTOR_TIME: return studio._pmvie->FStepActorTime(request->value);
            case MM_STUDIO_PLAY_SELECT_COMPOSE:
                static_cast<PMovieView>(studio._pmvie->PddgActive())->SetTool(toolCompose);
                break;
            case MM_STUDIO_PLAY_ACCELERATORS:
                if (request->value)
                    vpapp->EnableAccel();
                else
                    vpapp->DisableAccel();
                break;
            case MM_STUDIO_PLAY_SCROLL_AUTOADJUST:
                if (request->value)
                    studio._psmcc->Psscb()->EndNoAutoadjust();
                else
                    studio._psmcc->Psscb()->StartNoAutoadjust();
                break;
            case MM_STUDIO_PLAY_FIND_TOOL_VIEW:
                AssertNilOrPo(studio._pmvie, 0);
                host.toolView = nullptr;
                if (studio._pmvie)
                    host.toolView = static_cast<PMovieView>(request->value == MM_STUDIO_VIEW_FIRST ?
                                                            studio._pmvie->PddgGet(0) : studio._pmvie->PddgActive());
                return host.toolView != nullptr;
            case MM_STUDIO_PLAY_READ_TOOL: request->value = host.toolView->Tool(); break;
            case MM_STUDIO_PLAY_COPY_ACTION_COMMAND: studio._cmd = *host.toolCommand; break;
            case MM_STUDIO_PLAY_SET_TOOL: host.toolView->SetTool(request->value); break;
            case MM_STUDIO_PLAY_UNKNOWN_TOOL: Bug("You forgot to put this tool in SetTool."); break;
            case MM_STUDIO_PLAY_CONTROL_AVAILABLE: return control && control->FIs(kclsKidspaceGraphicObject);
            case MM_STUDIO_PLAY_RUN_TOOL_SCRIPT:
                if (control && control->FIs(kclsKidspaceGraphicObject))
                {
                    AssertPo(control, 0);
                    control->FRunScript((kstDefault << 16) | scripts[request->value]);
                }
                break;
            case MM_STUDIO_PLAY_READ_UNDO_MODE:
                request->value = studio._pmvie ? studio._pmvie->UndoMode() : static_cast<int>(undoDisabled);
                break;
            case MM_STUDIO_PLAY_READ_SCENE_COUNT:
                request->value = studio._pmvie ? studio._pmvie->Cscen() : 0;
                break;
            case MM_STUDIO_PLAY_UPDATE_ROLL_CALL: studio._psmcc->UpdateRollCall(); break;
            case MM_STUDIO_PLAY_HAS_SCENE_ACTORS:
            case MM_STUDIO_PLAY_HAS_SCENE_TEXT:
            {
                auto scene = studio._pmvie ? studio._pmvie->Pscen() : nullptr;
                return scene && (effect == MM_STUDIO_PLAY_HAS_SCENE_ACTORS ? scene->Cactr() : scene->Ctbox()) > 0;
            }
            case MM_STUDIO_PLAY_SET_MOVEMENT_PLANE:
                host.toolView->SetMovementPlane(static_cast<MMMovieMovementPlane>(request->value));
                break;
            case MM_STUDIO_PLAY_SET_RESPECT_GROUND: host.toolView->SetFRespectGround(request->value != 0); break;
            case MM_STUDIO_PLAY_TEXT_MODE: return host.toolView->FTextMode();
            case MM_STUDIO_PLAY_QUEUE_CLICK: vpcex->EnqueueCid(cidClicked, control, pvNil, pvNil); break;
            case MM_STUDIO_PLAY_SCENE_BUSY: app->BeginLongOp(); break;
            case MM_STUDIO_PLAY_ADD_BACKGROUND:
            case MM_STUDIO_PLAY_INSERT_ACTOR:
            {
                TAG tag;
                TagFromCore(&tag, *request->tag);
                return effect == MM_STUDIO_PLAY_ADD_BACKGROUND ? studio._pmvie->FAddScen(&tag) : studio._pmvie->FInsActr(&tag);
            }
            case MM_STUDIO_PLAY_INSERT_TEXT_BOX:
            {
                const auto &bounds = *request->text_bounds;
                RC rect;
                rect.Set(bounds.left, bounds.top, bounds.right, bounds.bottom);
                return studio._pmvie->FInsTbox(&rect, request->value != 0);
            }
            case MM_STUDIO_PLAY_QUEUE_SCENE:
            {
                Command command{};
                command.cid = cidNewScene;
                command.pcmh = &studio;
                const auto &background = *request->tag;
                const TAGOnFile wire{background.sid, 0, background.type, background.number};
                static_assert(sizeof(command.rglw) == sizeof(wire), "Studio scene command holds four tag words");
                std::memcpy(command.rglw, &wire, sizeof(wire));
                vpcex->EnqueueCmd(&command);
                break;
            }
            case MM_STUDIO_PLAY_MISSING_ACTOR_VIEW: Warn("No pmvu"); break;
            case MM_STUDIO_PLAY_START_ACTOR_PLACEMENT: host.toolView->StartPlaceActor(request->value != 0); break;
            case MM_STUDIO_PLAY_CHOOSE_ROLL_CALL: return studio._pmvie->FChooseArid(request->value);
            case MM_STUDIO_PLAY_CHANGE_CAMERA: return studio._pmvie->Pscen()->FChangeCam(request->value);
            case MM_STUDIO_PLAY_APPLY_ACTION:
            {
                auto actor = studio._pmvie->Pscen()->PactrSelected();
                return actor && actor->FSetAction(request->value, request->starting_cel, fFalse);
            }
            }
            return 1;
        });
    }
};

struct Studio::TextFormatHost : DocumentStorageHost
{
    Studio &studio;
    PCommand command;
    PMovieView view = nullptr;
    PStringTable_GST fonts = nullptr;
    const MMStudioTextServices services{this, Call};

    TextFormatHost(Studio &studio, PCommand command) : DocumentStorageHost(nullptr), studio(studio), command(command) {}
    ~TextFormatHost() { ReleasePpo(&fonts); }

    static int Call(void *context, MMStudioTextEffect effect, MMStudioTextRequest *request)
    {
        auto &host = *static_cast<TextFormatHost *>(context);
        auto &studio = host.studio;
        auto movie = studio._pmvie;
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_TEXT_READ_SELECTION:
            {
                static_assert(kfchpOnn == MM_STUDIO_TEXT_HAVE_FONT && kfchpDypFont == MM_STUDIO_TEXT_HAVE_SIZE &&
                                  kfchpBold == MM_STUDIO_TEXT_HAVE_BOLD && kfchpItalic == MM_STUDIO_TEXT_HAVE_ITALIC,
                              "Text selection property flags");
                auto scene = movie ? movie->Pscen() : nullptr;
                if (!scene)
                    return 0;
                if (auto textbox = scene->PtboxSelected())
                {
                    CHP character{};
                    ulong properties;
                    textbox->FetchChpSel(&character, &properties);
                    request->properties = properties;
                    request->character.font = character.onn;
                    request->character.height = character.dypFont;
                    request->character.style = character.grfont;
                }
                break;
            }
            case MM_STUDIO_TEXT_READ_SYSTEM_FONT: request->value = vntl.OnnSystem(); break;
            case MM_STUDIO_TEXT_BEGIN_FONT_LIST:
                host.fonts = StringTable_GST::PgstNew(size(LegacyLong));
                return host.fonts != nullptr;
            case MM_STUDIO_TEXT_READ_FONT_COUNT: request->value = vntl.OnnMac(); break;
            case MM_STUDIO_TEXT_APPEND_FONT:
            {
                LegacyLong font = static_cast<LegacyLong>(request->value);
                String name;
                vntl.GetStn(font, &name);
                return host.fonts->FAddStn(&name, &font);
            }
            case MM_STUDIO_TEXT_SHOW_POPUP:
            {
                static const long controls[] = {kidTextFont, kidTextStyle, kidTextSize, kidTextColor, kidTextBkgdColor};
                static const ChunkTagOrType types[] = {ctgNil, kctgTyth, kctgTzth, kctgTcth, kctgTbth};
                static_assert(sizeof(controls) / sizeof(controls[0]) == MM_STUDIO_TEXT_FIELD_COUNT &&
                                  sizeof(types) / sizeof(types[0]) == MM_STUDIO_TEXT_FIELD_COUNT, "Text popup resources");
                long control = controls[request->field];
                if (request->field == MM_STUDIO_TEXT_FONT)
                    MenuPopupFont::PmpfntNew(studio._pcrm, kidBackground, control, host.command, request->selection, host.fonts);
                else
                {
                    ChunkIdentification root{types[request->field], cnoNil};
                    auto selection = request->by_index ? kbwsIndex : kbwsCnoRoot;
                    MenuPopup::PmpNew(kidBackground, control, studio._pcrm, host.command, selection, request->selection,
                                      ksidInvalid, root, ctgNil, &studio, request->result_command, fFalse);
                }
                break;
            }
            case MM_STUDIO_TEXT_FIND_VIEWS:
                host.view = movie ? static_cast<PMovieView>(movie->PddgActive()) : nullptr;
                return host.view && movie->PddgGet(0);
            case MM_STUDIO_TEXT_READ_STYLE: request->character.style = host.view->GrfontStyleTextCur(); break;
            case MM_STUDIO_TEXT_WRITE_DEFAULT:
                switch (request->field)
                {
                case MM_STUDIO_TEXT_FONT: movie->SetOnnTextCur(request->value); break;
                case MM_STUDIO_TEXT_SIZE: movie->SetDypFontTextCur(request->value); break;
                case MM_STUDIO_TEXT_STYLE: movie->SetStyleTextCur(request->character.style); break;
                case MM_STUDIO_TEXT_COLOR:
                case MM_STUDIO_TEXT_BACKGROUND:
                {
                    AbstractColor color(static_cast<byte>(request->value));
                    if (request->transparent)
                        color.SetToClear();
                    movie->SetPaintAcr(color);
                    break;
                }
                default: return 0;
                }
                break;
            case MM_STUDIO_TEXT_SELECT_TOOL: host.view->SetTool(request->tool); break;
            case MM_STUDIO_TEXT_SELECT_CURSOR: studio.SetCurs(request->tool); break;
            }
            return 1;
        });
    }
};

BEGIN_CMD_MAP(Studio, CommandHandler)
ON_CID_GEN(cidNew, &Studio::FCmdOpen, pvNil)
ON_CID_GEN(cidOpen, &Studio::FCmdOpen, pvNil)
ON_CID_GEN(cidXYAxis, &Studio::FCmdMovement, pvNil)
ON_CID_GEN(cidXZAxis, &Studio::FCmdMovement, pvNil)
ON_CID_GEN(cidSetTool, &Studio::FCmdSetTool, pvNil)
ON_CID_GEN(cidPlay, &Studio::FCmdPlay, pvNil)
ON_CID_GEN(cidNewScene, &Studio::FCmdCreateContent, pvNil)
ON_CID_GEN(cidRespectGround, &Studio::FCmdMovement, pvNil)
ON_CID_GEN(cidPauseUntilClick, &Studio::FCmdPause, pvNil)
ON_CID_GEN(cidPauseForSound, &Studio::FCmdPause, pvNil)
ON_CID_GEN(cidClearPause, &Studio::FCmdPause, pvNil)
ON_CID_GEN(cidBrowserReady, &Studio::FCmdBrowserReady, pvNil)
ON_CID_GEN(cidFrameScrollbar, &Studio::FCmdScroll, pvNil)
ON_CID_GEN(cidFrameThumb, &Studio::FCmdScroll, pvNil)
ON_CID_GEN(cidSceneScrollbar, &Studio::FCmdScroll, pvNil)
ON_CID_GEN(cidSceneThumb, &Studio::FCmdScroll, pvNil)
ON_CID_GEN(cidStartScroll, &Studio::FCmdScroll, pvNil)
ON_CID_GEN(cidEndScroll, &Studio::FCmdScroll, pvNil)
ON_CID_GEN(cidSooner, &Studio::FCmdSooner, pvNil)
ON_CID_GEN(cidLater, &Studio::FCmdLater, pvNil)
ON_CID_GEN(cidNewSpletter, &Studio::FCmdNewSpletter, pvNil)
ON_CID_GEN(cidTextBkgdColor, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextColor, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextFont, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextSize, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextStyle, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextSetColor, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextSetBkgdColor, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextSetFont, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextSetSize, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidTextSetStyle, &Studio::FCmdTextFormat, pvNil)
ON_CID_GEN(cidOpenSoundRecord, &Studio::FCmdOpenSoundRecord, pvNil)
ON_CID_GEN(cidToggleXY, &Studio::FCmdMovement, pvNil)
ON_CID_GEN(cidHelpBook, &Studio::FCmdHelpBook, pvNil)
ON_CID_GEN(cidMovieGoto, &Studio::FCmdMovieGoto, pvNil)
ON_CID_GEN(cidLoadProjectMovie, &Studio::FCmdLoadProjectMovie, pvNil)
ON_CID_GEN(cidSoundsEnabled, &Studio::FCmdSoundsEnabled, pvNil)
ON_CID_GEN(cidCreateTbox, &Studio::FCmdCreateContent, pvNil)
ON_CID_GEN(cidActorEaselOpen, &Studio::FCmdActorEaselOpen, pvNil)
ON_CID_GEN(cidListenerEaselOpen, &Studio::FCmdListenerEaselOpen, pvNil)
#ifdef DEBUG
ON_CID_GEN(cidWriteBmps, &Studio::FCmdWriteBmps, pvNil)
ON_CID_GEN(cidWriteBmpHires, &Studio::FCmdWriteBmpHires, pvNil)
#endif // DEBUG
END_CMD_MAP_NIL()

const long kcbCursorCache = 1024;

struct Studio::StartupHost : DocumentStorageHost
{
    Studio &studio;
    PFilename file;
    PMovie handoff = nullptr;
    PGraphicsObjectInterpreter interpreter = nullptr;
    PScript script = nullptr;
    PStudioScrollbars scrollbars = nullptr;
    const MMStudioStartupServices services{this, Effect};

    StartupHost(Studio &studio, PFilename file) : DocumentStorageHost(nullptr), studio(studio), file(file) {}

    static int Effect(void *context, MMStudioStartupEffect effect, int value)
    {
        auto &host = *static_cast<StartupHost *>(context);
        auto &studio = host.studio;
        const auto firstError = host.exception;
        const int result = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_STARTUP_CREATE_CLIENT:
                studio._psmcc = NewObj StudioClientCallbacks(kdxpWorkspace, kdypWorkspace, kcbStudioCache, pvNil,
                                                              &studio);
                return studio._psmcc != nullptr;
            case MM_STUDIO_STARTUP_TAKE_HANDOFF:
                host.handoff = vapp.PmvieRetrieve();
                return host.handoff != nullptr;
            case MM_STUDIO_STARTUP_BUSY:
                if (value)
                    vapp.BeginLongOp();
                else
                    vapp.EndLongOp();
                break;
            case MM_STUDIO_STARTUP_READ_STRINGS:
                if (auto cache = studio._pcrm->FindChunk(kctgGst, kcnoGstMisc))
                    studio._pgstMisc = StudioResources::ReadStringTable(cache, kcnoGstMisc);
                return studio._pgstMisc != nullptr;
            case MM_STUDIO_STARTUP_NEW_INTERPRETER:
                host.interpreter = vapp.Pkwa()->PscegNew(studio._pcrm, vapp.Pkwa());
                return host.interpreter != nullptr;
            case MM_STUDIO_STARTUP_PALETTE_COUNT: return studio._pcrm->Ccrf();
            case MM_STUDIO_STARTUP_TRY_PALETTE:
            {
                auto cache = mm_resource_manager_at(studio._pcrm->CoreManager(), value);
                studio._pglclr = StudioResources::ReadPalette(cache, kidPalette);
                return studio._pglclr != nullptr;
            }
            case MM_STUDIO_STARTUP_FETCH_SCRIPT:
                host.script = ScriptInterpreter::FetchScript(studio._pcrm->Resources(), kctgScript, kidStudio);
                return host.script != nullptr;
            case MM_STUDIO_STARTUP_RUN_SCRIPT:
            {
                LegacyLong noFade = value;
                if (host.interpreter->FRunScript(host.script, &noFade, 1))
                    return 1;
                vapp.TGiveAlertSz("Running script failed", bkOk, cokExclamation);
                return 0;
            }
            case MM_STUDIO_STARTUP_NEW_SCROLLBARS:
                host.scrollbars = StudioScrollbars::PsscbNew(studio._pmvie);
                if (!host.scrollbars)
                    return 0;
                studio._psmcc->SetSscb(host.scrollbars);
                break;
            case MM_STUDIO_STARTUP_REGISTER_HANDLER: return vpcex->FAddCmh(&studio, kcmhlStudio);
            case MM_STUDIO_STARTUP_RELEASE_SETUP:
                ReleasePpo(&host.scrollbars);
                ScriptInterpreter::ReleaseScript(&host.script);
                ReleasePpo(&host.interpreter);
                ReleasePpo(&studio._pbrwrActr);
                ReleasePpo(&studio._pbrwrProp);
                ReleasePpo(&studio._pglcmg);
                Assert(value, "Warning: Failed to open studio file..."
                              "do you have studio.chk in the working directory?");
                break;
            case MM_STUDIO_STARTUP_ADOPT_HANDOFF:
                host.handoff->SetMcc(studio._psmcc);
                return studio.FSetMovie(host.handoff);
            case MM_STUDIO_STARTUP_RESET_TITLE: host.handoff->ResetTitle(); break;
            case MM_STUDIO_STARTUP_LOAD_MOVIE: return studio.FLoadMovie(value ? host.file : nullptr);
            case MM_STUDIO_STARTUP_RELEASE_HANDOFF: ReleasePpo(&host.handoff); break;
            }
            return 1;
        });
        if (firstError)
            host.exception = firstError;
        return result;
    }
};

/***************************************************************************
    Create Studio and attach its initial movie.
***************************************************************************/
PStudio Studio::PstdioNew(long hid, PChunkyResourceManager pcrmStudio, PFilename pfniUserDoc, bool fFailIfDocOpenFailed)
{
    AssertPo(pcrmStudio, 0);
    AssertNilOrPo(pfniUserDoc, ffniFile);
    AssertPo(vapp.Pkwa(), 0);

    GraphicsObjectBlock block;
    block.Set(hid, vapp.Pkwa());
    auto studio = NewObj Studio(&block);
    if (!studio)
        return nullptr;

    studio->_pcrm = pcrmStudio;
    pcrmStudio->AddRef();

    StartupHost host(*studio, pfniUserDoc);
    const auto status = mm_studio_movie_startup(pfniUserDoc != nullptr, fFailIfDocOpenFailed, &host.services);
    if (status <= 0)
        ReleasePpo(&studio);
    host.Rethrow();
    AssertNilOrPo(studio, 0);
    return studio;
}

struct Studio::ShutdownHost : DocumentStorageHost
{
    Studio &studio;
    const MMStudioShutdownServices services{this, Effect};

    explicit ShutdownHost(Studio &studio) : DocumentStorageHost(nullptr), studio(studio) {}

    static int Effect(void *context, MMStudioShutdownEffect effect, int value)
    {
        auto &host = *static_cast<ShutdownHost *>(context);
        auto &studio = host.studio;
        const auto firstError = host.exception;
        const int result = host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_SHUTDOWN_HAS_MOVIE: return studio._pmvie != nullptr;
            case MM_STUDIO_SHUTDOWN_QUERY_CLOSE: return studio._pmvie->FCloseDoc(fFalse, fTrue);
            case MM_STUDIO_SHUTDOWN_UNBIND_SCROLLBARS:
                if (studio._psmcc && studio._psmcc->Psscb())
                    studio._psmcc->Psscb()->SetMvie(nullptr);
                break;
            case MM_STUDIO_SHUTDOWN_CLOSE_VIEWS: studio._pmvie->CloseAllDdg(); break;
            case MM_STUDIO_SHUTDOWN_DROP_MOVIE: ReleasePpo(&studio._pmvie); break;
            case MM_STUDIO_SHUTDOWN_BUSY:
                if (value)
                    vapp.BeginLongOp();
                else
                    vapp.EndLongOp();
                break;
            case MM_STUDIO_SHUTDOWN_PURGE: vptagm->ClearCache(); break;
            }
            return 1;
        });
        if (firstError)
            host.exception = firstError;
        return result;
    }
};

Studio::~Studio(void)
{
    FinishShutdown(false);
    ReleasePpo(&_psmcc);
    ReleasePpo(&_pcrm);
    ReleasePpo(&_pgstMisc);
    ReleasePpo(&_pbrwrActr);
    ReleasePpo(&_pbrwrProp);
    ReleasePpo(&_pglcmg);
    ReleasePpo(&_pglclr);
    ReleaseBrcn();

    PGraphicsObject pgobStudio = ((Application *)vpappb)->Pkwa()->PgobFromHid(kidBackground);
    ReleasePpo(&pgobStudio);
}

struct Studio::MovieLoadHost : DocumentStorageHost
{
    Studio &studio;
    Filename selection;
    PFilename file = &selection;
    ChunkNumber chunk = cnoNil;
    long projectString = 0;
    PMovie candidate = nullptr;
    PMovie previous = nullptr;
    PMovieView view = nullptr;
    PBackground previousBackground = nullptr;
    int savedLeaveOn = 0;
    bool bound = false;
#ifdef BUG1959
    const MMStudioMovieLoadServices services{this, 1, Effect};
#else
    const MMStudioMovieLoadServices services{this, 0, Effect};
#endif

    explicit MovieLoadHost(Studio &studio) : DocumentStorageHost(nullptr), studio(studio) {}

    static PBackground BackgroundOf(PMovie movie)
    {
        const auto scene = movie ? movie->Pscen() : nullptr;
        return scene ? scene->Pbkgd() : nullptr;
    }

    static void CloseMovie(PMovie &movie)
    {
        if (movie)
            movie->CloseAllDdg();
        ReleasePpo(&movie);
    }

    void Title(PMovie movie)
    {
        String name;
        movie->GetName(&name);
        studio.UpdateTitle(&name);
    }

    void RollBack()
    {
        if (!bound)
            return;
        auto failed = studio._pmvie;
        studio._pmvie = previous;
        previous = nullptr;
        bound = false;
        studio._psmcc->Psscb()->SetMvie(studio._pmvie);
        CloseMovie(failed);
        if (studio._pmvie)
            Title(studio._pmvie);
        else
            ReleasePpo(&studio._ptgobTitle);
        studio._psmcc->UpdateRollCall();
        if (studio._pmvie)
            studio._SetToolStates();
    }

    void RetirePrevious()
    {
        const auto background = BackgroundOf(studio._pmvie);
        const bool shared = background && background == previousBackground;
        Assert(!shared || mm_background_owner_references(background) > 1, "Not enough refs for Background");
        CloseMovie(previous);
        if (shared)
        {
            const auto world = studio._pmvie->Pbwld()->BackgroundServices();
            mm_brender_background_lights_on(background, &world);
        }
        previousBackground = nullptr;
        bound = false;
    }

    bool FindProject()
    {
        String leaf;
        if (!vapp.Pkwa()->Pstrg()->FGet(projectString, &leaf))
        {
            Bug("Missing string in FCmdLoadProjectMovie");
            return false;
        }
        vapp.GetFniMelanie(&selection);
        if (!selection.FSetLeaf(&leaf))
            return false;
        if (selection.TExists() == tYes)
            return true;
        PushErc(ercSocMissingMelanieDoc);
        return false;
    }

    static int Effect(void *context, MMStudioMovieLoadEffect effect, int value)
    {
        auto &host = *static_cast<MovieLoadHost *>(context);
        auto &studio = host.studio;
        const auto firstError = host.exception;
        const int status = host.Guard([&]() -> int {
            const auto movie = studio._pmvie;
            switch (effect)
            {
            case MM_STUDIO_MOVIE_HAS_CURRENT: return movie != nullptr;
            case MM_STUDIO_MOVIE_QUERY_CLOSE: return movie->FCloseDoc(fFalse, fTrue);
            case MM_STUDIO_MOVIE_FLUSH: movie->Flush(); break;
            case MM_STUDIO_MOVIE_KEEP_LIGHTS:
                if (value)
                {
                    host.previousBackground = BackgroundOf(movie);
                    if (host.previousBackground)
                    {
                        auto resource = mm_background_owner_resource(host.previousBackground);
                        host.savedLeaveOn = resource->leave_on;
                        resource->leave_on = 1;
                    }
                }
                else if (host.previousBackground)
                    mm_background_owner_resource(host.previousBackground)->leave_on = host.savedLeaveOn;
                break;
            case MM_STUDIO_MOVIE_CREATE:
                host.candidate = Movie::PmvieNew(vapp.FSlowCPU(), studio._psmcc, value ? host.file : nullptr,
                                                value ? host.chunk : cnoNil);
                return host.candidate != nullptr;
            case MM_STUDIO_MOVIE_BUSY:
                if (value)
                    vapp.BeginLongOp();
                else
                    vapp.EndLongOp();
                break;
            case MM_STUDIO_MOVIE_BIND:
                if (!studio._psmcc->Psscb() || !host.candidate)
                    return 0;
                host.previous = movie;
                studio._pmvie = host.candidate;
                host.candidate = nullptr;
                host.bound = true;
                studio._psmcc->Psscb()->SetMvie(nullptr);
                break;
            case MM_STUDIO_MOVIE_NEW_VIEW:
            {
                auto workspace = vapp.Pkwa()->PgobFromHid(kidWorkspace);
                if (!workspace)
                    return 0;
                RC absolute(0, 0, 0, 0), relative(krelZero, krelZero, krelOne, krelOne);
                GraphicsObjectBlock block;
                block.Set(khidDdg, workspace, fgobNil, kginDefault, &absolute, &relative);
                host.view = static_cast<PMovieView>(movie->PddgNew(&block));
                return host.view != nullptr;
            }
            case MM_STUDIO_MOVIE_SET_TITLE: host.Title(movie); break;
            case MM_STUDIO_MOVIE_SET_THUMB_PALETTE: movie->SetThumbPalette(studio._pglclr); break;
            case MM_STUDIO_MOVIE_HAS_SCENES: return movie->Cscen() > 0;
            case MM_STUDIO_MOVIE_SELECT_SCENE: return movie->FSwitchScen(0);
            case MM_STUDIO_MOVIE_ENABLE_CONTENT_TOOLS: studio.EnableActorTools(); studio.EnableTboxTools(); break;
            case MM_STUDIO_MOVIE_BIND_SCROLLBARS: studio._psmcc->Psscb()->SetMvie(movie); break;
            case MM_STUDIO_MOVIE_RESET_TOOL: host.view->SetTool(toolDefault); break;
            case MM_STUDIO_MOVIE_UPDATE_ROLL_CALL: studio._psmcc->UpdateRollCall(); break;
            case MM_STUDIO_MOVIE_OPEN_SETTINGS:
            {
                auto cover = vapp.Pkwa()->PgobFromHid(kidSettingsCover);
                if (cover && cover->FIs(kclsKidspaceGraphicObject))
                    static_cast<PKidspaceGraphicObject>(cover)->FChangeState(kstOpen);
                break;
            }
            case MM_STUDIO_MOVIE_REFRESH_TOOLS: studio._SetToolStates(); break;
            case MM_STUDIO_MOVIE_COMMIT_CONTAINER: return movie->CommitContainer();
            case MM_STUDIO_MOVIE_DROP_BROWSERS: studio.ReleaseBrcn(); break;
            case MM_STUDIO_MOVIE_SHOW_SCENE_TOOLS:
            {
                auto background = vapp.Pkwa()->PgobFromHid(kidBackground);
                if (background && background->FIs(kclsKidspaceGraphicObject))
                {
                    auto control = static_cast<PKidspaceGraphicObject>(background);
                    control->FRunScript((kstDefault << 16) | kchidOpenDoorsAll);
                    control->FRunScript((kstDefault << 16) | kchidPopoutSceneTools);
                }
                break;
            }
            case MM_STUDIO_MOVIE_ROLL_BACK: host.RollBack(); break;
            case MM_STUDIO_MOVIE_RETIRE_PREVIOUS: host.RetirePrevious(); break;
            case MM_STUDIO_MOVIE_DROP_CANDIDATE: ReleasePpo(&host.candidate); break;
            case MM_STUDIO_MOVIE_PURGE_FILES: vptagm->ClearCache(sidNil, ftagmFile); break;
            case MM_STUDIO_MOVIE_DISARM_CAST: studio._fDisplayCast = fFalse; break;
            case MM_STUDIO_MOVIE_FIND_CAST:
            {
                String title;
                title = PszLit("3dmovie.ms");
                return vptagm->FFindFile(vapp.SidProduct(), &title, &host.selection, fFalse);
            }
            case MM_STUDIO_MOVIE_PICK_FILE: return studio.FGetFniMovieOpen(&host.selection);
            case MM_STUDIO_MOVIE_PLAY_CAST: vpcex->EnqueueCid(cidPlay, &studio); break;
            case MM_STUDIO_MOVIE_FIND_PROJECT: return host.FindProject();
            case MM_STUDIO_MOVIE_PROJECT_ERROR: PushErc(ercSocCantLoadMelanieDoc); break;
            case MM_STUDIO_MOVIE_PROJECT_AUTOSAVE: return movie->FEnsureAutosave();
            case MM_STUDIO_MOVIE_PROJECT_SAVE_AS: movie->ForceSaveAs(); break;
            case MM_STUDIO_MOVIE_PROJECT_RESULT: vpcex->EnqueueCid(cidProjectMovieLoaded, pvNil, pvNil, value); break;
            }
            return 1;
        });
        if (firstError)
            host.exception = firstError;
        return status;
    }
};

bool Studio::FCmdLoadProjectMovie(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    MovieLoadHost host(*this);
    host.projectString = pcmd->rglw[0];
    mm_studio_movie_project_command(&host.services);
    host.Rethrow();
    return fTrue;
}

bool Studio::FLoadMovie(PFilename pfni, ChunkNumber cno)
{
    AssertBaseThis(0);
    AssertNilOrPo(pfni, 0);
    MovieLoadHost host(*this);
    host.file = pfni;
    host.chunk = cno;
    const auto result = mm_studio_movie_load(pfni != nullptr, &host.services);
    host.Rethrow();
    return result == MM_STUDIO_MOVIE_LOADED;
}

bool Studio::FSetMovie(PMovie movie)
{
    AssertPo(movie, 0);
    if (movie == _pmvie)
        return true;
    MovieLoadHost host(*this);
    host.candidate = movie;
    movie->AddRef();
    const auto result = mm_studio_movie_adopt(&host.services);
    host.Rethrow();
    return result == MM_STUDIO_MOVIE_LOADED;
}

// Apply Studio's movement and ground controls through the C89 controller.
bool Studio::FCmdMovement(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    static_assert(cidXYAxis == MM_STUDIO_MOVEMENT_XY && cidXZAxis == MM_STUDIO_MOVEMENT_XZ &&
                      cidRespectGround == MM_STUDIO_MOVEMENT_RESPECT_GROUND && cidToggleXY == MM_STUDIO_MOVEMENT_TOGGLE_PLANE,
                  "Studio movement commands");
    ControlHost host(*this);
    mm_studio_movement_command(pcmd->cid, pcmd->rglw[0], &host.services);
    host.Rethrow();
    return fTrue;
}

/***************************************************************************
 *
 * Handle changing the current tool.
 *
 * Parameters:
 *  pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fTrue if it handled the command, else fFalse.
 *
 **************************************************************************/
bool Studio::FCmdSetTool(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    ControlHost host(*this, pcmd);
    mm_studio_tool_command(pcmd->rglw[0], &host.services);
    host.Rethrow();
    return fTrue;
}

/***************************************************************************
 *
 * Handle Play command
 *
 * Parameters:
 *  pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fTrue if it handled the command, else fFalse.
 *
 **************************************************************************/
bool Studio::FCmdPlay(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    ControlHost host(*this);
    mm_studio_play_command(&_dtimToolTipDelay, &host.services);
    host.Rethrow();
    return fTrue;
}

bool Studio::FCmdCreateContent(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    static_assert(cidNewScene == MM_STUDIO_CREATE_SCENE && cidCreateTbox == MM_STUDIO_CREATE_TEXT_BOX,
                  "Studio creation commands");
    static_assert(offsetof(TAGOnFile, sid) == 0 && offsetof(TAGOnFile, ctg) == 8 && offsetof(TAGOnFile, cno) == 12,
                  "Studio scene tag word order");
    static_assert(kxpDefaultTbox == MM_BOX_DEFAULT_LEFT && kypDefaultTbox == MM_BOX_DEFAULT_TOP &&
                      kdxpDefaultTbox == MM_BOX_DEFAULT_WIDTH && kdypDefaultTbox == MM_BOX_DEFAULT_HEIGHT,
                  "Studio text-box bounds");

    MMI32 arguments[4];
    static_assert(sizeof(arguments) == sizeof(pcmd->rglw), "Studio creation command arguments");
    std::memcpy(arguments, pcmd->rglw, sizeof(arguments));
    ControlHost host(*this);
    int handled = mm_studio_create_command(pcmd->cid, arguments, &host.services);
    host.Rethrow();
    return handled > 0;
}

void Studio::ChooseBackground(MMI32 source, ChunkNumber number)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_choose_background(source, number, &host.services);
    host.Rethrow();
}

void Studio::ChooseActorTemplate(MMI32 source, ChunkNumber number)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_choose_actor_template(source, number, &host.services);
    host.Rethrow();
}

void Studio::ChooseRollCallActor(MMI32 id, int &applyingSelection)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_choose_rollcall_actor(id, &applyingSelection, &host.services);
    host.Rethrow();
}

void Studio::ChooseCamera(long camera)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_choose_camera(camera, &host.services);
    host.Rethrow();
}

void Studio::FinishCameraBrowser()
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_finish_camera_browser(&host.services);
    host.Rethrow();
}

void Studio::ChooseAction(long action, long startingCel)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_choose_action(action, startingCel, &host.services);
    host.Rethrow();
}

/***************************************************************************
 *
 * Handle setting the pause.
 *
 * Parameters:
 *  pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fTrue if it handled the command, else fFalse.
 *
 **************************************************************************/
bool Studio::FCmdPause(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    ControlHost host(*this);
    mm_studio_pause_command(pcmd->cid, &host.services);
    host.Rethrow();
    return fTrue;
}

/***************************************************************************
    Open an existing or new chunky file for editing.
    Handles cidNew and cidOpen.
***************************************************************************/
bool Studio::FCmdOpen(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    MovieLoadHost host(*this);
    switch (pcmd->cid)
    {
    case cidNew:
        mm_studio_movie_new_command(_fDisplayCast && (vpappb->GrfcustCur() & fcustShift), &host.services);
        break;
    case cidOpen:
        mm_studio_movie_open_command(&host.services);
        break;
    default:
        Bug("why are we here?");
        return fFalse;
    }
    host.Rethrow();
    return fTrue;
}

/******************************************************************************
    FCmdScroll
        Handles scrollbar commands.

    Author: ******

    Returns: nothing

******************************************************************************/
bool Studio::FCmdScroll(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    AssertVarMem(_psmcc);
    if (pvNil == _psmcc->Psscb())
    {
        // absorb the cmd since there is no scrollbar
        return fTrue;
    }

    return _psmcc->Psscb()->FCmdScroll(pcmd);
}

/******************************************************************************
    FCmdSooner
        Handles the soonering an actor

    returns fTrue.

******************************************************************************/
bool Studio::FCmdSooner(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    ControlHost host(*this);
    mm_studio_actor_timing_step(-1, &host.services);
    host.Rethrow();
    return fTrue;
}

/******************************************************************************
    FCmdSooner
        Handles the soonering an actor

    returns fTrue.

******************************************************************************/
bool Studio::FCmdLater(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    ControlHost host(*this);
    mm_studio_actor_timing_step(1, &host.services);
    host.Rethrow();
    return fTrue;
}

struct Studio::EaselLaunchHost : DocumentStorageHost
{
    Studio &studio;
    PBrowserContentList fonts = nullptr;
    const MMStudioEaselLaunchServices services{this, Effect};

    explicit EaselLaunchHost(Studio &studio) : DocumentStorageHost(nullptr), studio(studio) {}

    bool Launch(MMStudioEaselLaunch command, long argument = 0)
    {
        mm_studio_easel_launch(command, argument, &services);
        Rethrow();
        return fTrue;
    }

    static int Effect(void *context, MMStudioEaselLaunchEffect effect, MMStudioEaselLaunchRequest *request)
    {
        auto &host = *static_cast<EaselLaunchHost *>(context);
        const auto pending = host.exception;
        const int status = host.Guard([&] { return host.Apply(effect, *request); });
        if (pending)
            host.exception = pending;
        return status;
    }

    int Apply(MMStudioEaselLaunchEffect effect, MMStudioEaselLaunchRequest &request)
    {
        auto actor = static_cast<PActor>(request.actor);
        switch (effect)
        {
        case MM_STUDIO_EASEL_READ_SELECTION: {
            const auto scene = studio._pmvie ? studio._pmvie->Pscen() : nullptr;
            if (!scene)
                return 0;
            actor = scene->PactrSelected();
            request.actor = actor;
            request.actor_template = actor ? actor->Ptmpl() : nullptr;
            return 1;
        }
        case MM_STUDIO_EASEL_BEGIN_BUSY: vapp.BeginLongOp(); return 1;
        case MM_STUDIO_EASEL_END_BUSY: vapp.EndLongOp(); return 1;
        case MM_STUDIO_EASEL_OPEN_FONTS: {
            ChunkIdentification root{request.font_thumbnail_type, cnoNil};
            fonts = BrowserContentList::PbclNew(nullptr, &root, ctgNil, nullptr, fTrue);
            if (!fonts)
                return 0;
            request.fonts = fonts->Pglthd()->CoreRows();
            return 1;
        }
        case MM_STUDIO_EASEL_CLOSE_FONTS:
            ReleasePpo(&fonts);
            request.fonts = {};
            return 1;
        case MM_STUDIO_EASEL_CACHE_FONT: {
            TAG font;
            TagFromCore(&font, request.font);
            return vptagm->FCacheTagToHD(&font);
        }
        case MM_STUDIO_EASEL_OPEN_NEW_TEXT: {
            String name;
            TAG font;
            vapp.GetStnProduct(&name);
            TagFromCore(&font, request.font);
            return EaselText::PesltNew(studio._pcrm, studio._pmvie, nullptr, &name, request.shape, &font) != nullptr;
        }
        case MM_STUDIO_EASEL_OPEN_TEXT_ACTOR:
            return EaselText::PesltNew(studio._pcrm, studio._pmvie, actor) != nullptr;
        case MM_STUDIO_EASEL_OPEN_COSTUME:
            return EaselActor::PeslaNew(studio._pcrm, studio._pmvie, actor) != nullptr;
        case MM_STUDIO_EASEL_OPEN_RECORDER: {
            String name;
            return EaselRecord::PeslrNew(studio._pcrm, studio._pmvie, request.speech != 0, &name) != nullptr;
        }
        case MM_STUDIO_EASEL_OPEN_LISTENER:
            return EaselListen::PesllNew(studio._pcrm, studio._pmvie, actor) != nullptr;
        }
        return 0;
    }
};

/******************************************************************************
    FCmdNewSpletter
        Handles creating new spletters.

    returns fTrue.

******************************************************************************/
bool Studio::FCmdNewSpletter(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    return EaselLaunchHost(*this).Launch(MM_STUDIO_EASEL_LAUNCH_NEW_TEXT);
}

/******************************************************************************
    Start the sound recording easel
******************************************************************************/
bool Studio::FCmdOpenSoundRecord(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    return EaselLaunchHost(*this).Launch(MM_STUDIO_EASEL_LAUNCH_RECORDER, pcmd->rglw[0]);
}

/******************************************************************************
    SceneChange
        Callback to handle a change of scene.

    Returns: nothing

************************************************************ PETED ***********/
void Studio::SceneChange(void)
{
}

bool Studio::FCmdTextFormat(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    static_assert(cidTextFont == MM_STUDIO_TEXT_OPEN_FONT && cidTextStyle == MM_STUDIO_TEXT_OPEN_STYLE &&
                      cidTextSize == MM_STUDIO_TEXT_OPEN_SIZE && cidTextColor == MM_STUDIO_TEXT_OPEN_COLOR &&
                      cidTextBkgdColor == MM_STUDIO_TEXT_OPEN_BACKGROUND && cidTextSetFont == MM_STUDIO_TEXT_SET_FONT &&
                      cidTextSetStyle == MM_STUDIO_TEXT_SET_STYLE && cidTextSetSize == MM_STUDIO_TEXT_SET_SIZE &&
                      cidTextSetColor == MM_STUDIO_TEXT_SET_COLOR && cidTextSetBkgdColor == MM_STUDIO_TEXT_SET_BACKGROUND,
                  "Studio text format commands");
    TextFormatHost host(*this, pcmd);
    int handled = mm_studio_text_format_command(pcmd->cid, pcmd->rglw[0], pcmd->rglw[1], &host.services);
    host.Rethrow();
    return handled > 0;
}

/***************************************************************************
    Load a cursor only.  Do not set the tool permanently.  Used for
    roll over cursors.
***************************************************************************/
void Studio::SetCurs(long tool)
{
    static const long cursors[] = {
        kcrsDefault, kcrsHand, kcrsActionBrowser, kcrsCompose, kcrsComposeAll, kcrsTweak,
        kcrsRotateX, kcrsRotateY, kcrsRotateZ, kcrsCostume, kcrsSquashStretch, kcrsSoonerLater,
        kcrsResize, kcrsNormalizeRot, kcrsNormalizeSize, kcrsRecord, kcrsCutObject, kcrsCopyObject,
        kcrsCopyRte, kcrsPasteRte, kcrsNuke, kcrsSceneChop, kcrsSceneChopBack, kcrsIBeam,
        kcrsTboxMove, kcrsTboxUpDown, kcrsTboxLeftRight, kcrsTboxFalling, kcrsTboxRising, kcrsCutText,
        kcrsCopyText, kcrsPasteText, kcrsPaintText, kcrsFillBkgd, kcrsTboxStory, kcrsTboxCredit,
        kcrsTboxFont, kcrsTboxFontSize, kcrsTboxFontStyle, kcrsSounder, kcrsLooper, kcrsMatcher, kcrsListener
    };
    static_assert(sizeof(cursors) / sizeof(cursors[0]) == MM_STUDIO_CURSOR_COUNT, "Studio cursor resources");
    MMStudioRolloverCursor cursor = mm_studio_rollover_cursor(tool);
    if (cursor == MM_STUDIO_CURSOR_NONE)
    {
        Bug("Unknown tool type");
        return;
    }

    auto pcurs = (PCursor)_pcrm->PbacoFetch('GGCR', cursors[cursor], Cursor::FReadCurs);
    if (pcurs)
    {
        vpappb->SetCurs(pcurs);
        ReleasePpo(&pcurs);
    }
}

/***************************************************************************
    Tell the play button to go back to Play
***************************************************************************/
void Studio::PlayStopped(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_play_stopped(_dtimToolTipDelay, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine changed the tool, now change the UI
***************************************************************************/
void Studio::ChangeTool(long tool)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_tool_changed(tool, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine deleted the scene.
***************************************************************************/
void Studio::SceneNuked(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_scene_removed(&host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine Undeleted a scene.
***************************************************************************/
void Studio::SceneUnnuked(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_scene_restored(&host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine deleted an actor.
***************************************************************************/
void Studio::ActorNuked(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_actor_removed(&host.services);
    host.Rethrow();
}

/***************************************************************************
    Enables/Disables the tools
***************************************************************************/
void Studio::_SetToolStates(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_refresh_tool_states(&host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine inserted the first actor into the movie.
***************************************************************************/
void Studio::EnableActorTools(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_enable_content_tools(false, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine inserted the first actor into the movie.
***************************************************************************/
void Studio::EnableTboxTools(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_enable_content_tools(true, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine has a new selected textbox.
***************************************************************************/
void Studio::TboxSelected(void)
{
    AssertThis(0);
}

/***************************************************************************
    The movie engine has a new undo buffer state
***************************************************************************/
void Studio::SetUndo(long undo)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_undo_indicator(undo, &host.services);
    host.Rethrow();
}

/***************************************************************************
    Put up the costume changer or 3D text easel for the selected actor.
***************************************************************************/
void Studio::ActorEasel(bool *pfActrChanged)
{
    AssertThis(0);
    AssertVarMem(pfActrChanged);

    vpcex->EnqueueCid(cidActorEaselOpen);
    *pfActrChanged = fFalse;
}

/***************************************************************************
    Put up the costume changer / 3-D Text easel.  Returns fTrue if user
    made changes, else fFalse.
***************************************************************************/
bool Studio::FCmdActorEaselOpen(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    return EaselLaunchHost(*this).Launch(MM_STUDIO_EASEL_LAUNCH_ACTOR);
}

/***************************************************************************
    This frame has a pause type.
***************************************************************************/
void Studio::PauseType(WaitReason wit)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_pause_indicator(wit, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine is recording
***************************************************************************/
void Studio::Recording(bool fRecording, bool fRecord)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_recording_indicator(fRecording, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine has an actor ready to be sooner/latered
***************************************************************************/
void Studio::StartSoonerLater(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_actor_timing_begin(&_actorTimingActive, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine has completed a sooner/later
***************************************************************************/
void Studio::EndSoonerLater(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_actor_timing_end(&_actorTimingActive, &host.services);
    host.Rethrow();
}

/***************************************************************************
    The movie engine has placed an actor.
***************************************************************************/
void Studio::NewActor(void)
{
    AssertThis(0);
    ControlHost host(*this);
    mm_studio_actor_placed(&host.services);
    host.Rethrow();
}

/***************************************************************************
    The RollCall needs a mapping from Tmpl ChunkNumber's to the KidspaceGraphicObjectDescriptor thumb cno
***************************************************************************/
bool Studio::FAddCmg(ChunkNumber cnoTmpl, ChunkNumber cnoGokd)
{
    AssertThis(0);

    GokdCnoMap cmg;

#ifdef DEBUG
    long icmg;
    for (icmg = 0; icmg < _pglcmg->IvMac(); icmg++)
    {
        _pglcmg->Get(icmg, &cmg);
        if (cmg.cnoTmpl == cnoTmpl)
        {
            Warn("Duplicate actor cno in content");
            return fTrue;
        }
    }
#endif // DEBUG

    cmg.cnoTmpl = cnoTmpl;
    cmg.cnoGokd = cnoGokd;
    return _pglcmg->FAdd(&cmg);
}

/***************************************************************************
    Return the cnoGokd corres to the cnoTmpl
***************************************************************************/
ChunkNumber Studio::CnoGokdFromCnoTmpl(ChunkNumber cnoTmpl)
{
    AssertThis(0);

    long icmg;
    GokdCnoMap cmg;

    for (icmg = 0; icmg < _pglcmg->IvMac(); icmg++)
    {
        _pglcmg->Get(icmg, &cmg);
        if (cmg.cnoTmpl == cnoTmpl)
            return cmg.cnoGokd;
    }

    return cnoNil;
}

/***************************************************************************
    The movie engine needs the action browser for the currently selected actor
***************************************************************************/
void Studio::StartActionBrowser(void)
{
    AssertThis(0);
    AssertPo(_pmvie->Pscen(), 0);
    AssertPo(_pmvie->Pscen()->PactrSelected(), 0);

    PKidspaceGraphicObject pgok;
    Command cmd;

    pgok = (PKidspaceGraphicObject)((Application *)vpappb)->Pkwa()->PgobFromHid(kidBackground);

    if (pgok != pvNil)
    {
        cmd = _cmd;
        cmd.cid = cidBrowserReady;
        cmd.pcmh = this;
        cmd.rglw[0] = kidBrwsAction;
        vpcex->EnqueueCmd(&cmd);
    }
}

/***************************************************************************
    Start the listener easel
***************************************************************************/
void Studio::StartListenerEasel(void)
{
    AssertThis(0);

    vpcex->EnqueueCid(cidListenerEaselOpen);
}

/***************************************************************************
    Start the listener easel
***************************************************************************/
bool Studio::FCmdListenerEaselOpen(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    return EaselLaunchHost(*this).Launch(MM_STUDIO_EASEL_LAUNCH_LISTENER);
}

bool Studio::FPrepareShutdown()
{
    AssertThis(0);
    ShutdownHost host(*this);
    const int status = mm_studio_prepare_shutdown(&host.services);
    host.Rethrow();
    return status > 0;
}

void Studio::FinishShutdown(bool clearCache)
{
    ShutdownHost host(*this);
    mm_studio_finish_shutdown(clearCache, &host.services);
    host.Rethrow();
}

/***************************************************************************
    Static function to stop the action button animation
***************************************************************************/
void Studio::PauseActionButton(void)
{
    PKidspaceGraphicObject pgok;

    pgok = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kidActorsActionBrowser);
    if (pgok != pvNil && pgok->FIs(kclsKidspaceGraphicObject))
    {
        AssertPo(pgok, 0);
        pgok->FChangeState(kstFreeze);
    }
}

/***************************************************************************
    Static function to resume the action button animation
***************************************************************************/
void Studio::ResumeActionButton(void)
{
    PKidspaceGraphicObject pgok;

    pgok = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kidActorsActionBrowser);
    if (pgok != pvNil && pgok->FIs(kclsKidspaceGraphicObject))
    {
        AssertPo(pgok, 0);
        pgok->FChangeState(kstDefault);
    }
}

/***************************************************************************
    The movie engine is using the tool, now play the sound
***************************************************************************/
void Studio::PlayUISound(long tool, long grfcust)
{
    AssertThis(0);

    // Keep Studio's existing suppression of tool cues.
    static constexpr bool playToolSounds = false;
    if (!playToolSounds)
        return;

    static_assert(fcustCmd == MM_STUDIO_MOD_COMMAND && fcustShift == MM_STUDIO_MOD_SHIFT, "Studio tool modifiers");
    static const long resources[] = {
        kcnoUndoWav, kcnoRedoWav, kcnoMoveWav, kcnoMove1Wav, kcnoMoveAllWav, kcnoSelectWav,
        kcnoSPlayWav, kcnoSLoopWav, kcnoSActWav, kcnoRemScnWav, kcnoRemActrWav, kcnoRemWBoxWav,
        kcnoRemAftrWav, kcnoRemBfrWav, kcnoWScrOffWav, kcnoWScrOnWav, kcnoWColorWav, kcnoWBgClrWav,
        kcnoWFontWav, kcnoWSizeWav, kcnoWStyleWav, kcnoSFreezeWav, kcnoRotateWav, kcnoGrowWav,
        kcnoShrinkWav, kcnoStretchWav, kcnoSquashWav, kcnoCBackRWav, kcnoCBackSWav, kcnoRecordWav,
        kcnoAddFrameWav, kcnoGoNextFWav, kcnoGoPrevFWav, kcnoGoNextSWav, kcnoGoPrevSWav, kcnoPasteWav,
        kcnoCutWav, kcnoCopyWav, kcnoCopyPWav
    };
    static_assert(sizeof(resources) / sizeof(resources[0]) == MM_STUDIO_SOUND_COUNT, "Studio tool sound resources");
    _fStopUISound = fFalse;
    MMStudioToolSound sound;
    int selected = mm_studio_tool_sound(tool, static_cast<MMU32>(grfcust), &sound);
    if (selected < 0)
        Bug("No Sound for this tool");
    if (selected <= 0)
        return;

    _fStopUISound = sound.stop_on_release != 0;
    long cno = resources[sound.cue];
    if (auto cache = _pcrm->FindChunk(kctgWave, cno))
        vpsndm->SiiPlay({cache, nullptr}, kctgWave, cno, ksqnNone, kvlmFull, sound.repeat, 0, 0, ksclUISound);
}

/***************************************************************************
    The movie engine is done using the tool, now stop the sound
***************************************************************************/
void Studio::StopUISound(void)
{
    AssertThis(0);

    if (_fStopUISound)
    {
        vpsndm->StopAll(sqnNil, ksclUISound);
    }
}

/***************************************************************************
    Read a Misc Studio stn
***************************************************************************/
bool Studio::FGetStnMisc(long ids, PString pstn)
{
    AssertBaseThis(0);
    LegacyLong key = ids;
    return _pgstMisc && _pgstMisc->FFindExtra(&key, pstn);
}

void Studio::GetStnMisc(long ids, PString pstn)
{
    AssertDo(FGetStnMisc(ids, pstn), "Invalid studio.cht or ids");
}

/******************************************************************************
    FCmdHelpBook
        Command handler to bring up the help book

    Arguments:
        PCommand pcmd  --  the command to process

    Returns:  fTrue; always handles the command

************************************************************ SEANSE ***********/
bool Studio::FCmdHelpBook(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    PKidspaceGraphicObject pgok;

    pgok = (PKidspaceGraphicObject)vpapp->Pkwa()->PgobFromHid(kidBook);

    if (pgok != pvNil && pgok->FIs(kclsKidspaceGraphicObject))
    {
        AssertPo(pgok, 0);
        vpcex->EnqueueCid(cidClicked, pgok, pvNil, pvNil);
    }

    return fTrue;
}

/******************************************************************************
    FCmdMovieGoto
        Command handler to force the movie to a specific scene and frame number

    Arguments:
        PCommand pcmd  --  the command to process

    Returns:  fTrue; always handles the command

************************************************************ SEANSE ***********/
bool Studio::FCmdMovieGoto(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    _pmvie->LwSetMoviePos(pcmd->rglw[0], pcmd->rglw[1]);
    return fTrue;
}

/******************************************************************************
    FCmdSoundsEnabled
        Command handler to enabled/disable movie sounds.

    Arguments:
        PCommand pcmd  --  the command to process

    Returns:  fTrue; always handles the command

************************************************************ SEANSE ***********/
bool Studio::FCmdSoundsEnabled(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    _pmvie->SetFSoundsEnabled(FPure(pcmd->rglw[0]));
    return fTrue;
}

struct Studio::TitleHost : DocumentStorageHost
{
    Studio &studio;
    PString title;
    String sizeText;
    const MMStudioTitleServices services{this, Effect};

    TitleHost(Studio &studio, PString title) : DocumentStorageHost(nullptr), studio(studio), title(title) {}

    static int Effect(void *context, MMStudioTitleEffect effect, MMStudioTitleRequest *request)
    {
        auto &host = *static_cast<TitleHost *>(context);
        auto &studio = host.studio;
        return host.Guard([&]() -> int {
            switch (effect)
            {
            case MM_STUDIO_TITLE_CREATE_CONTROL:
                studio._ptgobTitle = TextGraphicsObject::PtgobCreate(kidName, idsStudioFont, tavCenter);
                return studio._ptgobTitle != nullptr;
            case MM_STUDIO_TITLE_READ_SIZE:
            {
                if (!studio.FGetStnMisc(idsMovieNameDypFont, &host.sizeText))
                    return 0;
                request->size_string = {host.sizeText.Pst(), sizeof(achar), nullptr, nullptr};
                break;
            }
            case MM_STUDIO_TITLE_APPLY_SIZE: studio._ptgobTitle->SetFontSize(request->size); break;
            case MM_STUDIO_TITLE_REPORT_BAD_SIZE: Warn("Update Movie Name font size failed"); break;
            case MM_STUDIO_TITLE_PUBLISH: studio._ptgobTitle->SetText(host.title); break;
            }
            return 1;
        });
    }
};

/****************************************************
 * Updates the title display
 *
 * Parameters:
 *  pstnTitle - The new title to display.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void Studio::UpdateTitle(PString pstnTitle)
{
    AssertThis(0);
    AssertPo(pstnTitle, 0);

    TitleHost host(*this, pstnTitle);
    mm_studio_title_display(_ptgobTitle != nullptr, &host.services);
    host.Rethrow();
}

#ifdef DEBUG
/******************************************************************************
        Tells the movie to write bitmaps as it plays, and plays the movie.
************************************************************ PETED ***********/
bool Studio::FCmdWriteBmps(PCommand pcmd)
{
    if (_pmvie != pvNil)
    {
        AssertPo(_pmvie, 0);
        _pmvie->SetFWriteBmps(fTrue);
        vpcex->EnqueueCid(cidPlay, this);
    }
    return fTrue;
}

/******************************************************************************
        Write a single supersampled (4x viewport) BMP of the current scene.
        Camera and actors come from the live state; the live working buffers
        are not disturbed, so this is safe to invoke at any time.
******************************************************************************/
bool Studio::FCmdWriteBmpHires(PCommand pcmd)
{
    static LegacyLong _lwHiresBmp = 0;
    const long kscaleHires = 4;

    if (_pmvie == pvNil || pvNil == _pmvie->Pbwld())
        return fTrue;
    AssertPo(_pmvie, 0);

#ifdef WIN
    // Avoid landing in cwd: when launched from "Program Files (x86)\Microsoft
    // Kids", relative writes get UAC-virtualized into AppData\Local\
    // VirtualStore\... which is invisible to the user. Ask the shell for the
    // user's actual Desktop folder (CSIDL_DESKTOPDIRECTORY honors OneDrive
    // redirection -- USERPROFILE\Desktop is wrong on a redirected setup).
    // Filename includes a wall-clock timestamp + per-session counter so a
    // fresh launch cannot collide with leftovers from previous sessions
    // (FileObject::PfilCreate fails on existing files -- "internal error 103").
    achar szDesktop[MAX_PATH];
    HRESULT hrDesktop = SHGetFolderPath(NULL, CSIDL_DESKTOPDIRECTORY, NULL, SHGFP_TYPE_CURRENT, szDesktop);
    SYSTEMTIME st;
    GetLocalTime(&st);
    String stn;
    if (SUCCEEDED(hrDesktop))
    {
        String stnDesktop;
        stnDesktop.SetSz(szDesktop);
        if (!stn.FFormatSz(PszLit("%s\\hires_%04d%02d%02d_%02d%02d%02d_%04d.bmp"),
                           &stnDesktop, (long)st.wYear, (long)st.wMonth, (long)st.wDay,
                           (long)st.wHour, (long)st.wMinute, (long)st.wSecond, _lwHiresBmp++))
            return fTrue;
    }
    else if (!stn.FFormatSz(PszLit("hires_%04d%02d%02d_%02d%02d%02d_%04d.bmp"),
                            (long)st.wYear, (long)st.wMonth, (long)st.wDay,
                            (long)st.wHour, (long)st.wMinute, (long)st.wSecond, _lwHiresBmp++))
    {
        return fTrue;
    }

#else
    // POSIX has no shell Desktop-folder contract. Use the current working
    // directory, as in the native fallback, and report the resolved path below.
    const std::time_t now = std::time(nullptr);
    std::tm st;
    String stn;
#ifdef _WIN32
    const bool haveTime = localtime_s(&st, &now) == 0;
#else
    const bool haveTime = localtime_r(&now, &st) != nullptr;
#endif
    if (now == static_cast<std::time_t>(-1) || !haveTime ||
        !stn.FFormatSz(PszLit("hires_%04d%02d%02d_%02d%02d%02d_%04d.bmp"),
                       static_cast<LegacyLong>(st.tm_year + 1900), static_cast<LegacyLong>(st.tm_mon + 1),
                       static_cast<LegacyLong>(st.tm_mday), static_cast<LegacyLong>(st.tm_hour),
                       static_cast<LegacyLong>(st.tm_min), static_cast<LegacyLong>(st.tm_sec), _lwHiresBmp++))
        return fTrue;
#endif

    Filename fni;
    if (!fni.FBuildFromPath(&stn))
        return fTrue;
    bool fOk = _pmvie->Pbwld()->FWriteBmpScaled(&fni, kscaleHires);
    String stnPath;
    fni.GetStnPath(&stnPath);
    if (fOk)
        printf("hires screenshot saved: %s\n", stnPath.Psz());
    else
        printf("hires screenshot failed: %s\n", stnPath.Psz());
    fflush(stdout);
    return fTrue;
}
#endif // DEBUG

#ifdef DEBUG

/****************************************************
 * Mark memory used by the Studio
 *
 * Parameters:
 *  None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void Studio::MarkMem(void)
{
    AssertThis(0);
    Studio_PAR::MarkMem();
    MarkMemObj(_pmvie);
    MarkMemObj(_psmcc);
    MarkMemObj(_pcrm);
    MarkMemObj(_pgstMisc);
    MarkMemObj(_pglpbrcn);
    MarkMemObj(_pbrwrActr);
    MarkMemObj(_pbrwrProp);
    MarkMemObj(_pglcmg);
    MarkMemObj(_pglclr);
    MarkMemObj(_ptgobTitle);

    //
    // Mark browser objects
    //
    long ipbrcn;
    PBrowserContext pbrcn;

    if (_pglpbrcn != pvNil)
    {
        for (ipbrcn = 0; ipbrcn < _pglpbrcn->IvMac(); ipbrcn++)
        {
            _pglpbrcn->Get(ipbrcn, &pbrcn);
            MarkMemObj(pbrcn);
        }
    }
}

/***************************************************************************
 *
 * Assert the validity of the Studio.
 *
 * Parameters:
 *  grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Studio::AssertValid(LegacyUlong grf)
{
    Studio_PAR::AssertValid(fobjAllocated);
    AssertNilOrPo(_pmvie, 0);
    AssertPo(_pcrm, 0);
    AssertPo(_pgstMisc, 0);
    AssertNilOrPo(_pbrwrActr, 0);
    AssertNilOrPo(_pbrwrProp, 0);
    AssertNilOrPo(_pglcmg, 0);
    AssertNilOrPo(_pglclr, 0);
    AssertNilOrPo(_pglpbrcn, 0);
    AssertNilOrPo(_ptgobTitle, 0);
}

#endif // DEBUG

/***************************************************************************
    Constructor for StudioClientCallbacks.
***************************************************************************/
StudioClientCallbacks::StudioClientCallbacks(long dxp, long dyp, long cbCache, PStudioScrollbars psscb, PStudio pstdio) : MovieClientCallbacks(dxp, dyp, cbCache)
{
    AssertNilOrPo(psscb, 0);
    // Note: Would like to do an AssertPo here but can't
    // the studio isn't necessarily set up yet.
    AssertBasePo(pstdio, 0);

    _psscb = psscb;
    if (pvNil != _psscb)
        _psscb->AddRef();
    _pstdio = pstdio;
    _dypTextTbox = 0;
}

/***************************************************************************
 *
 * Update RollCall
 *
 **************************************************************************/
void StudioClientCallbacks::UpdateRollCall(void)
{
    AssertThis(0);

    bool fUpdateActr, fUpdateProp;
    long aridSel;

    aridSel = _pstdio->AridSelected();

    if (_pstdio->PbrwrActr() != pvNil)
    {
        fUpdateActr = !_pstdio->PbrwrActr()->FApplyingSel();
        if (!fUpdateActr)
            aridSel = aridNil;
    }
    else
        fUpdateActr = fFalse;
    if (_pstdio->PbrwrProp() != pvNil)
    {
        fUpdateProp = !_pstdio->PbrwrProp()->FApplyingSel();
        if (!fUpdateProp)
            aridSel = aridNil;
    }
    else
        fUpdateProp = fFalse;

    if (fUpdateActr)
        _pstdio->PbrwrActr()->FUpdate(aridSel, _pstdio);

    if (fUpdateProp)
        _pstdio->PbrwrProp()->FUpdate(aridSel, _pstdio);
}

/******************************************************************************
    DypTextDef
        Retrieve a default text size for a textbox in a movie.
************************************************************ PETED ***********/
long StudioClientCallbacks::DypTboxDef(void)
{
    if (_dypTextTbox == 0)
    {
        String stn;

        _pstdio->GetStnMisc(idsTboxDypFont, &stn);
        if (!stn.FGetLw(&_dypTextTbox) || _dypTextTbox <= 0)
            _dypTextTbox = vapp.DypTextDef();
    }
    return _dypTextTbox;
}

/******************************************************************************
    FQueryPurgeSounds
        Displays a query to the user, asking whether to purge unused imported
        sounds in the file.

    Returns: fTrue if the user wants the sounds purged

************************************************************ PETED ***********/
bool StudioClientCallbacks::FQueryPurgeSounds(void)
{
    AssertThis(0);

    String stnMsg;

    AssertDo(vapp.FGetStnApp(idsPurgeSounds, &stnMsg), "String not present");
    return vapp.TModal(vapp.PcrmAll(), ktpcQueryPurgeSounds, &stnMsg, bkYesNo) == tYes;
}

#ifdef DEBUG
/***************************************************************************
    Assert the validity of the StudioClientCallbacks
***************************************************************************/
void StudioClientCallbacks::AssertValid(LegacyUlong grf)
{
    StudioClientCallbacks_PAR::AssertValid(0);
    AssertPo(_psscb, 0);
}

/***************************************************************************
    Mark memory used by the StudioClientCallbacks
***************************************************************************/
void StudioClientCallbacks::MarkMem(void)
{
    AssertThis(0);
    StudioClientCallbacks_PAR::MarkMem();
    MarkMemObj(_psscb);
}

#endif // DEBUG
