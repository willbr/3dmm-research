/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

  movie.cpp

  Author: Sean Selitrennikoff

  Date: August, 1994

  This file contains all functionality for movie manipulation.

  THIS IS A CODE REVIEWED FILE

    Basic movie private classes:

        Movie Scene actions Undo Object (MovieSceneUndo)

            BASE ---> UndoBase ---> MovieUndo ---> MovieSceneUndo


Note: The client of the movie engine should always do all actions through
Movie level APIs, it should never use accessor functions to maniplate Scenes,
Actors, Text boxes, etc.

***************************************************************************/

#include <cstdio>
#include <exception>
#include "soc.h"
#include "document_storage_host.h"
#include "resource_archive_host.h"
#include "engine_movie_graph.h"
#include "engine_movie_host.h"
#include "handle_services.h"
#include "movie_archive_host.h"
#include "mm/chunk_copy.h"
#include "studio_preferences.h"
#include "mm/actor_archive.h"
#include "mm/movie_archive_edit.h"
#include "mm/movie_sound_archive.h"
#include "mm/pixel_raster.h"
#include "engine_sound_writer.h"
ASSERTNAME

static_assert(kdtsSecond / kfps == MM_RECORD_FRAME_TICKS && ivNil == -1, "Actor recording gesture ABI");
static_assert(ksidInvalid == MM_MOVIE_VIEW_NO_TOOL_TAG, "Movie view tag default");
static_assert(BASED_FIXED && BR_SCALAR(0.001) == 65 && kdtsSecond == 1000 && sizeof(BRA) == 2,
              "Actor transform drag ABI");

static unsigned RecordGestureModifiers(long modifiers)
{
    return ((modifiers & fcustShift) ? MM_RECORD_GESTURE_SHIFT : 0) |
           ((modifiers & fcustCmd) ? MM_RECORD_GESTURE_COMMAND : 0);
}

static_assert(kdtimSecond == MM_PLAYBACK_TICKS_PER_SECOND && kdtimSecond / kfps == MM_PLAYBACK_FRAME_TICKS &&
                  kdtimSecond / 4 == MM_PLAYBACK_FADE_TICKS && kdtsSecond == 1000,
              "Playback clock contract");
static_assert(int(witNil) == MM_PLAYBACK_WAIT_NONE && int(witUntilClick) == MM_PLAYBACK_WAIT_CLICK &&
                  int(witUntilSnd) == MM_PLAYBACK_WAIT_SOUND && int(witForTime) == MM_PLAYBACK_WAIT_TIME &&
                  transNil == -1,
              "Playback enum contract");

const ChildChunkID kchidGstSource = 1;

//
//
// UNDO object for scene related actions:  Ins, New, and Rem
//
//
typedef class MovieSceneUndo *PMovieSceneUndo;

#define MovieSceneUndo_PAR MovieUndo

#define kclsMovieSceneUndo 'MUNS'
class MovieSceneUndo : public MovieSceneUndo_PAR
{
    RTCLASS_DEC
    MARKMEM
    ASSERT

  protected:
    MMMovieSceneUndoRecord _sceneUndo = {};
    bool _Apply(bool redo);
    MovieSceneUndo(void)
    {
    }

  public:
    static PMovieSceneUndo PmunsNew(void);
    ~MovieSceneUndo(void);

    MMMovieSceneUndoRecord *CoreState() { return &_sceneUndo; }

    virtual bool FDo(PDocumentBase pdocb);
    virtual bool FUndo(PDocumentBase pdocb);
};

//
//
//
//  BEGIN MOVIE
//
//
//

RTCLASS(Movie)
RTCLASS(MovieUndo)
RTCLASS(MovieSceneUndo)

BEGIN_CMD_MAP(Movie, CommandHandler)
ON_CID_ME(cidAlarm, &Movie::FCmdAlarm, pvNil)
ON_CID_ME(cidRender, &Movie::FCmdRender, pvNil)
ON_CID_GEN(cidSaveAndClose, pvNil, pvNil)
END_CMD_MAP_NIL()

static MMChunkOwnerRead *MovieArchiveReader(void *resources)
{
    return mm_resource_cache_reader(static_cast<MMResourceCache *>(resources));
}

static void MovieArchiveIssue(void *, int issue)
{
    switch (issue)
    {
    case MM_MOVIE_ARCHIVE_MISSING_CHILD: Bug("parent or child not there"); break;
    case MM_MOVIE_ARCHIVE_UNLINK_FAILED: Bug("chunk or child link missing"); break;
    case MM_MOVIE_ARCHIVE_DELETE_FAILED: Bug("chunk not deletable or missing"); break;
    case MM_MOVIE_ARCHIVE_MOVE_FAILED: Bug("src not a child or dest already a child"); break;
    }
}

MMMovieSaveServices Movie::_SaveServices(SaveHost *host)
{
    static_assert(kctgScen == MM_SAVE_SCENE && kctgGst == MM_SAVE_TABLE &&
        kctgMtrl == MM_SAVE_MATERIAL && kctgTmpl == MM_SAVE_TEMPLATE &&
        int(crepToss) == MM_RESOURCE_TOSS_PRIORITY &&
        ksidUseCrf == 0 && kchidGstSource == 1 && cnoNil == 0xffffffffU,
        "Movie save ABI");
    MMMovieSaveServices s = {};
    s.context = host;
    s.data = &_data;
    s.scenes = &_scenes;
    s.state = &_save;
    s.allocator = CollectionAllocator();
#ifdef BUG1848
    s.retry_enabled = 1;
#endif
    s.temporary_path = [](void *p) -> void * {
        auto h = static_cast<SaveHost *>(p);
        return h->temporary.FGetTemp() ? &h->temporary : nullptr;
    };
    s.unique_path = [](void *p, void *path) -> void * {
        auto h = static_cast<SaveHost *>(p);
        auto destination = static_cast<PFilename>(path);
        h->unique = *destination;
        return h->unique.FGetUnique(destination->Ftg()) ? &h->unique : nullptr;
    };
    s.create_resources = [](void *, void *path) -> void * {
        return OpenWorkingResourceCache(static_cast<PFilename>(path), true);
    };
    s.save = [](void *p, void *path) -> int {
        return KauaiSaveChunkOwner(MovieArchiveReader(p)->storage, kctgSoc, static_cast<PFilename>(path));
    };
    s.file_flags = KauaiChunkOwnerFileFlags();
    s.file_errors = KauaiChunkOwnerErrorServices();
    s.archive_options_issue = [](void *) { Assert(false, "failed to set movie archive options"); };
    s.find_file = [](void *, void *path) -> void * { return FileObject::PfilFromFni(static_cast<PFilename>(path)); };
    s.retain_saved = [](void *p) { static_cast<PFileObject>(p)->AddRef(); };
    s.release_saved = [](void *p) { auto file = static_cast<PFileObject>(p); ReleasePpo(&file); };
    s.flush_saved = [](void *p) {
        auto file = static_cast<PFileObject>(p);
        AssertPo(file, 0);
        file->Flush();
    };
    s.read_only = [](void *, void *p) -> int {
        String path;
        static_cast<PFilename>(p)->GetStnPath(&path);
        KauaiFiles::PathInfo info;
        return KauaiFiles::Info(path.Psz(), &info) == KauaiFiles::Status::Found && info.readOnly;
    };
    s.get_name = [](void *p, void *out) { static_cast<PFileObject>(p)->GetFni(static_cast<PFilename>(out)); };
    s.copy_path = [](void *p, void *out) { *static_cast<PFilename>(out) = *static_cast<PFilename>(p); };
    s.container_name = [](void *p) -> void * { return &static_cast<SaveHost *>(p)->movie->_containerName; };
    s.set_container_name = [](void *p, void *path) { static_cast<SaveHost *>(p)->movie->_containerName = *static_cast<PFilename>(path); };
    s.long_op = [](void *, int begin) { if (begin) vpappb->BeginLongOp(); else vpappb->EndLongOp(); };
    s.document_dirty = [](void *p, int dirty) { static_cast<SaveHost *>(p)->movie->_fDirty = dirty != 0; };
    s.write_scene = [](void *p, void *scene, MMU32 *number) -> int {
        const auto &data = static_cast<SaveHost *>(p)->movie->_data;
        return static_cast<PScene>(scene)->FWrite(static_cast<MMResourceCache *>(data.resources), number);
    };
    s.archive_issue = MovieArchiveIssue;
    s.tags = &TagManager::CoreServices();
    s.rollcall_changed = [](void *p) { static_cast<SaveHost *>(p)->movie->Pmcc()->UpdateRollCall(); };
    s.source_names = vptagm ? vptagm->CoreSourceNames() : nullptr;
    s.titles = mm_resource_cache_title_io(KauaiChunkOwnerTitleIO());
    s.clear_errors = [](void *) { vpers->Clear(); };
    s.save_error = [](void *) { PushErc(ercSocSaveFailure); };
    s.bad_file = [](void *) { PushErc(ercSocBadFile); };
    s.update_title = [](void *p, void *path) { static_cast<SaveHost *>(p)->movie->_SetTitle(static_cast<PFilename>(path)); };
    s.clear_undo = [](void *p) { static_cast<SaveHost *>(p)->movie->ClearUndo(); };
    s.is_vmm = [](void *path) -> int { return path && static_cast<PFilename>(path)->Ftg() == MM_SAVE_BUNDLE; };
    s.source_archive = [](void *, MMI32 source) -> int {
        Filename path;
        return vptagm && vptagm->SourceArchive(source, kftgContent, 0, &path);
    };
    s.actor_tag_issue = [](void *, int issue) {
        if (issue == MM_ACTOR_TAG_TEMPLATE_LINK)
            Bug("where's the child Template?");
        else
            Assert(false, "bad ThreeDTextF");
    };
    s.scene_tag_issue = [](void *, int start, int missing) {
        if (missing)
            Bug("no background event!?");
        else if (start)
            Bug("Bad event in start event list");
        else
            Bug("Bad event in frame event list");
    };
    s.material_reader = mm_brender_material_read;
    s.template_reader = mm_brender_template_read;
    s.purge_sounds = [](void *p) -> int { return static_cast<SaveHost *>(p)->movie->Pmcc()->FQueryPurgeSounds(); };
    s.bad_child = [](void *) { Bug("ChunkyFile returned bogus Ckid()"); };
    s.bad_sound_index = [](void *) { Bug("Should never fail"); };
    s.missing_scene = [](void *) { AssertDo(false, "Should never fail"); };
    s.missing_root = [](void *) { AssertDo(false, "Missing saved movie root"); };
    return s;
}

/****************************************************
 *
 * Constructor for movies.  This function is private, use PmvieNew()
 * for public construction.
 *
 ****************************************************/
Movie::Movie(void) : _clok(khidMvieClock)
{
    mm_movie_state_init(&_data, sizeof(achar));
    mm_movie_scenes_init(&_scenes);
    mm_movie_save_init(&_save);
    mm_playback_state_init(&_playback);
    mm_alarm_playback_init(&_runtime.transport);

    SetCundbMax(1);
}

Movie::SceneHost::SceneHost(PMovie movie)
    : paths(movie), save(movie->_SaveServices(&paths)), scenes(movie->_SceneServices(&save))
{
}

struct Movie::RuntimeHost
{
    SceneHost sceneHost;
    MMMovieOwnerServices owner;
    Filename working;

    explicit RuntimeHost(PMovie movie)
        : sceneHost(movie), owner(EngineMovieHost::OwnerServices())
    {
    }
};

static void RetainRuntimeRef(void *p) { static_cast<BASE *>(p)->AddRef(); }
static void ReleaseRuntimeRef(void *p) { static_cast<BASE *>(p)->Release(); }
static int MovieFadesDisabled(void *) { return CurrentStudioPreferences().disableAudioFades; }
static void SetMovieVolume(void *, MMI32 volume) { vpsndm->SetVlm(volume); }

static MMMovieContainerPrepare prepareMovieContainer;

void Movie::SetContainerPrepare(MMMovieContainerPrepare prepare)
{
    prepareMovieContainer = prepare;
}

MMMovieRuntimeServices Movie::_RuntimeServices(RuntimeHost *host)
{
    MMMovieRuntimeServices s = {};
    s.context = host;
    s.owner = &host->owner;
    s.save = &host->sceneHost.save;
    s.scenes = &host->sceneHost.scenes;
    s.prepare_container = prepareMovieContainer;
    s.container_working_path = &host->working;
    s.init_undo = [](void *p) -> int { return static_cast<RuntimeHost *>(p)->sceneHost.paths.movie->_FInitUndo(); };
    s.create_world = [](void *, void *p, int half) -> void * {
        auto client = static_cast<PMovieClientCallbacks>(static_cast<BASE *>(p));
        return static_cast<BASE *>(World::PbwldNew(client->Dxp(), client->Dyp(), half != 0, half != 0));
    };
    s.sound_allocator = KauaiCopyAllocator();
    s.sound_output = MovieSoundOutput(host->sceneHost.paths.movie);
#ifdef DEBUG
    s.sound_trash = 1;
#endif
    s.retain = RetainRuntimeRef;
    s.release = ReleaseRuntimeRef;
    s.discard_document = [](void *p) { static_cast<RuntimeHost *>(p)->sceneHost.paths.movie->Release(); };
    s.missing_saved_file = [](void *) { Bug("Hey, we just opened this file!"); };
    s.merge_sources = [](void *p, MMU32 root) { vptagm->FMergeMovieSources(static_cast<MMResourceCache *>(p), root); };
    s.cache_tags = [](void *, MMTagList *tags) -> int { return vptagm->FCacheTagList(tags); };
    s.resume_audio = [](void *) { if (vpsndm) vpsndm->ResumeAll(); };
    s.stop_playback = [](void *p) {
        auto client = static_cast<PMovieClientCallbacks>(static_cast<BASE *>(p));
        AssertPo(client, 0);
        client->EnableAccel();
        client->PlayStopped();
        vpsndm->StopAll();
    };
    s.audio_fades_disabled = MovieFadesDisabled;
    s.set_volume = SetMovieVolume;
    s.update_roll_call = [](void *p) { static_cast<PMovieClientCallbacks>(static_cast<BASE *>(p))->UpdateRollCall(); };
    return s;
}

void Movie::SetMcc(PMovieClientCallbacks pmcc)
{
    mm_movie_runtime_set_ref(&_runtime.client, static_cast<BASE *>(pmcc), RetainRuntimeRef, ReleaseRuntimeRef);
}

void Movie::SetThumbPalette(PDynamicArray palette)
{
    mm_movie_runtime_set_ref(&_runtime.thumbnail_palette, static_cast<BASE *>(palette), RetainRuntimeRef, ReleaseRuntimeRef);
}

/****************************************************
 *
 * Reads a movie from a file.
 *
 * Parameters:
 *  pmcc - Pointer to the movie client class block to use.
 *  pfni - File to read from.
 *  cno - ChunkNumber of the movie chunk, cnoNil if using
 *        the first one in the file.
 *
 * Returns:
 *  pvNil if failure, else a pointer to the movie object.
 *
 ****************************************************/
PMovie Movie::PmvieNew(bool fHalfMode, PMovieClientCallbacks pmcc, Filename *pfni, ChunkNumber cno)
{
    AssertNilOrPo(pfni, 0);
    AssertPo(pmcc, 0);

    auto movie = NewObj Movie;
    if (movie == pvNil)
        return pvNil;
    RuntimeHost host(movie);
    const auto services = _RuntimeServices(&host);
    return mm_movie_runtime_open(&movie->_runtime, static_cast<BASE *>(pmcc), pfni, cno, fHalfMode, &services)
               ? movie : pvNil;
}

/******************************************************************************
    Flush
        Ensures that the data has been written to disk.

************************************************************ PETED ***********/
void Movie::Flush(void)
{
    SaveHost host(this);
    auto services = _SaveServices(&host);
    mm_movie_save_flush(&services);
}

void Movie::ForceSaveAs(void)
{
    SaveHost host(this);
    auto services = _SaveServices(&host);
    mm_movie_save_release(1, &services);
}

/****************************************************
 *
 * Nuke unused sounds from the file
 * Msnd chunks exist as children of the movie chunk.
 * They are also children of any scene which uses
 * them.
 * Note: The ref count does not reflect how many
 * scene or actor events reference the sound.
 *
 * Parms:
 *    bool fPurgeAll -- if fFalse, only purge invalid sounds
 *
 ****************************************************/
void Movie::_DoSndGarbageCollection(bool fPurgeAll)
{
    AssertThis(0);
    SaveHost host(this);
    auto services = _SaveServices(&host);
    mm_movie_save_sounds(fPurgeAll, &services);
}

/****************************************************
 *
 * Destructor for movies.
 *
 ****************************************************/
Movie::~Movie(void)
{
    AssertBaseThis(0);
    RuntimeHost host(this);
    const auto services = _RuntimeServices(&host);
    mm_movie_runtime_dispose(&_runtime, &_playback, &services);
}

#ifdef DEBUG

/****************************************************
 * Mark memory used by the Movie
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void Movie::MarkMem(void)
{
    AssertThis(0);

    Movie_PAR::MarkMem();

    mm_resource_cache_mark(static_cast<MMResourceCache *>(_data.resources));

    MarkMemObj(static_cast<PFileObject>(_save.file));

    MarkPv(_data.actors.storage.buffers[0].data);
    MarkPv(_data.actors.storage.buffers[1].data);

    MarkMemObj(Pscen());

    MarkMemObj(Pbwld());

    MarkMemObj(Pmcc());

    const auto &sounds = _runtime.sounds;
    MarkPv(sounds.storage.buffers[0].data);
    for (MMU32 index = 0; index < sounds.count; ++index)
        mm_sound_owner_services()->mark_memory(mm_frame_sound_queue_at(&sounds, index)->sound);
    MarkMemObj(static_cast<PClock>(sounds.clock));

    MarkMemObj(static_cast<BASE *>(_runtime.thumbnail_palette));
}

/***************************************************************************
 *
 * Assert the validity of the Movie.
 *
 * Parameters:
 *	grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::AssertValid(LegacyUlong grf)
{
    Movie_PAR::AssertValid(fobjAllocated);

    AssertNilOrVarMem(static_cast<MMResourceCache *>(_data.resources));
    Assert(_data.actors.stride == sizeof(MMRollCallActor) + 4 &&
               _data.actors.count <= _data.actors.storage.buffers[1].capacity / _data.actors.stride,
           "bad movie roll call");
    AssertNilOrPo(Pbwld(), 0);
    AssertPo(&_clok, 0);
    AssertPo(Pmcc(), 0);
    if (_runtime.sounds.initialized)
    {
        Assert(_runtime.sounds.count <= _runtime.sounds.storage.buffers[0].capacity / sizeof(MMFrameSoundRequest),
               "Invalid sound request count");
        AssertNilOrPo(static_cast<PClock>(_runtime.sounds.clock), 0);
    }
}

#endif // DEBUG

/****************************************************
 *
 * Fetches the iarid'th actor in the movie.
 *
 * Parameters:
 *   iarid - The arid index to fetch.
 *   parid - Pointer to storage for the found arid.
 *	 pstn  - Pointer to the actors name.
 *	 pcactRef - Number of scenes the actor is in.
 *	 *ptagTmpl - Template tag
 * Returns:
 *	 fTrue if successful, else fFalse if out of range.
 *
 ****************************************************/
MMMovieRollCallServices Movie::_RollCallServices()
{
    static_assert(fbrwsProp == MM_MOVIE_PROP && fbrwsTdt == MM_MOVIE_TEXT && aridNil == -1, "Roll-call ABI");
    MMMovieRollCallServices s = {};
    s.context = this;
    s.data = &_data;
    s.actor_id = [](void *p) -> MMI32 { return static_cast<PActor>(p)->Arid(); };
    s.set_actor_id = [](void *p, MMI32 id) { static_cast<PActor>(p)->SetArid(id); };
    s.actor_tag = [](void *p, MMTag *out) {
        *out = static_cast<PActor>(p)->_owner.runtime.template_tag;
        if (out->sid != ksidUseCrf)
            out->cache = nullptr;
    };
    s.is_prop = [](void *p) -> int { return static_cast<PActor>(p)->FIsPropBrws(); };
    s.is_text = [](void *p) -> int { return static_cast<PActor>(p)->FIsTdt(); };
    s.tags = &TagManager::CoreServices();
    s.changed = [](void *p) { static_cast<PMovie>(p)->Pmcc()->UpdateRollCall(); };
    s.diagnostic = [](void *, int issue) {
        switch (issue)
        {
        case MM_ROLLCALL_NO_ACTOR: Bug("no such actor"); break;
        case MM_ROLLCALL_BAD_REMOVE: Bug("Tried to remove an invalid actor"); break;
        case MM_ROLLCALL_UNDERFLOW: Assert(false, "Too many removes"); break;
        }
    };
    return s;
}

MMMovieUndoServices Movie::_UndoServices()
{
    MMMovieUndoServices s = {};
    s.context = this;
    s.movie = this;
    s.state = [](void *, void *u) { return static_cast<PMovieUndo>(u)->CoreContext(); };
    s.validate = [](void *, void *u) { AssertPo(static_cast<PMovieUndo>(u), 0); };
    s.scene_index = [](void *p) -> MMI32 { return static_cast<PMovie>(p)->Iscen(); };
    s.frame = [](void *p) -> MMI32 { return static_cast<PMovie>(p)->Pscen()->Nfrm(); };
    s.commit = [](void *p, void *u) -> int { return static_cast<PMovie>(p)->DocumentBase::FAddUndo(static_cast<PMovieUndo>(u)); };
    s.clear = [](void *p) { static_cast<PMovie>(p)->Movie_PAR::ClearUndo(); };
    s.notify = [](void *p, int mode) { static_cast<PMovie>(p)->Pmcc()->SetUndo(mode); };
    return s;
}

MMMovieEditServices Movie::_EditServices()
{
    static_assert(rOne == 65536 && vlmNil == -1 && styNil == 0 && styMidi == 4, "Movie edit scalar/sound ABI");
    MMMovieEditServices s = {};
    s.context = this; s.data = &_data; s.scenes = &_scenes;
    s.rollcall = _RollCallServices();
    s.selected_actor = [](void *p) -> void * { return static_cast<PScene>(p)->PactrSelected(); };
    s.actor_from_id = [](void *p, MMI32 id) -> void * { return static_cast<PScene>(p)->PactrFromArid(id); };
    s.select_actor = [](void *p, void *actor) { static_cast<PScene>(p)->SelectActr(static_cast<PActor>(actor)); };
    s.first_view = [](void *p) -> void * { return static_cast<PMovieView>(static_cast<PMovie>(p)->PddgGet(0)); };
    s.new_actor = [](void *, const MMTag *value) -> void * { TAG tag; TagFromCore(&tag, *value); return Actor::PactrNew(&tag); };
    s.actor_visible = [](void *p) -> int { return static_cast<PActor>(p)->FIsInView(); };
    s.stage = Actor::_BindStageEdit;
    s.actors = Actor::_OwnerServices();
    s.actor_undo = [](void *p) { return static_cast<PActor>(p)->_UndoCreateServices(); };
    s.transform = [](void *p) { return static_cast<PActor>(p)->_TransformEditServices(); };
    s.subroute = [](void *p) { return static_cast<PActor>(p)->_SubrouteEditServices(); };
    s.costume = [](void *p) { return static_cast<PActor>(p)->_CostumeEditServices(); };
    s.actor_sound = [](void *p) { return static_cast<PActor>(p)->_SoundEditServices(); };
    TrashVar(&s.sound_external_child);
    s.add_actor = [](void *p, void *actor) -> int { return static_cast<PScene>(p)->FAddActr(static_cast<PActor>(actor)); };
    s.remove_actor = [](void *p, MMI32 id) -> int { return static_cast<PScene>(p)->FRemActr(id); };
    s.scene_edit = [](void *p) { return static_cast<PScene>(p)->_EditServices(); };
    s.scene_properties = [](void *p) { return static_cast<PScene>(p)->_PropertyServices(); };
    s.frame = [](void *p) -> MMI32 { return static_cast<PScene>(p)->Nfrm(); };
    s.last_actor_undo = [](void *p) -> MMActorUndoState * {
        auto movie = static_cast<PMovie>(p);
        if (movie->CundbUndo() <= 0)
            return nullptr;
        auto undo = movie->_PundbGet(movie->_undoList.done - 1);
        return undo->FIs(kclsActorUndo) ? &static_cast<PActorUndo>(undo)->_undoState : nullptr;
    };
    s.place_actor = [](void *p, int entire, MMActorTrackEdit *entrance) {
        static_cast<PMovieView>(p)->StartPlaceActor(entire != 0, entrance);
    };
    s.route_paste = [](void *p) { return static_cast<PActor>(p)->_RoutePasteServices(); };
    s.long_op = [](void *, int begin) { if (begin) vpappb->BeginLongOp(); else vpappb->EndLongOp(); };
    s.cache_tag = [](void *, const MMTag *value, int background) -> int {
        Assert(value->sid >= 0, "Invalid sid");
        return background ? vptagm->FCacheBackground(*value) : mm_tag_cache_file(value, 1);
    };
    s.default_title = [](void *p) { static_cast<PMovie>(p)->_SetTitle(); };
    s.sounds_enabled = [](void *p) -> int { return static_cast<PMovie>(p)->FSoundsEnabled(); };
    s.play_sound = [](void *p) { mm_frame_sound_queue_play(static_cast<PMovie>(p)->SoundQueue()); };
    s.flush_sound = [](void *p) { mm_frame_sound_queue_clear(static_cast<PMovie>(p)->SoundQueue()); };
    s.fetch_sound = [](void *, const MMTag *value) -> void * { TAG tag; TagFromCore(&tag, *value); return EngineSound::Fetch(&tag); };
    s.sound_volume = [](void *p) -> MMI32 { return EngineSound::Volume(static_cast<PMovieSoundMSND>(p)); };
    s.sound_style = [](void *p) -> MMI32 { return EngineSound::Style(static_cast<PMovieSoundMSND>(p)); };
    s.release_sound = [](void *p) { mm_sound_owner_release(static_cast<PMovieSoundMSND>(p)); };
    s.dirty = [](void *p) { static_cast<PMovie>(p)->SetDirty(); };
    s.invalidate = [](void *p, int bars) { if (bars) static_cast<PMovie>(p)->InvalViewsAndScb(); else static_cast<PMovie>(p)->InvalViews(); };
    s.actor_nuked = [](void *p) { static_cast<PMovie>(p)->Pmcc()->ActorNuked(); };
    s.diagnostic = [](void *, int issue) {
        switch (issue)
        {
        case MM_MOVIE_EDIT_NO_ACTOR: PushErc(ercSocNoActrSelected); break;
        case MM_MOVIE_EDIT_BACKGROUND_FAILED: Bug("warning: set background failed."); break;
        }
    };
    return s;
}

bool Movie::FGetArid(long iarid, long *parid, PString pstn, long *pcactRef, PTAG ptagTmpl)
{
    AssertThis(0);
    AssertPvCb(parid, size(long));
    AssertVarMem(pcactRef);
    MMI32 id, refs;
    const void *name;
    MMU32 count;
    MMTag tag;
    if (!mm_movie_rollcall_get(&_data.actors, iarid, &id, &name, &count, &refs,
                                        ptagTmpl ? &tag : nullptr))
        return false;
    pstn->SetRgch(const_cast<achar *>(static_cast<const achar *>(name)), count);
    *parid = id; *pcactRef = refs;
    if (ptagTmpl) TagFromCore(ptagTmpl, tag);
    return true;
}

/****************************************************
 *
 * User chose arid in the roll call.  If actor
 * exists in this scene and is onstage, select it.
 * Else if actor is offstage, bring it onstage.
 * If actor is not in this scene, create and add it.
 *
 * Parameters:
 *	arid - The arid to search for, or create.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool Movie::FChooseArid(long arid)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    return mm_movie_choose_actor(arid, &services) != 0;
}

/****************************************************
 *
 * Return the arid of the selected actor.
 *
 * Parameters:
 *   None.
 *
 * Returns:
 *   Arid of the selected actor, else aridNil.
 *
 ****************************************************/
long Movie::AridSelected(void)
{
    AssertThis(0);
    const auto services = _EditServices();
    return mm_movie_selected_actor(&services);
}

/****************************************************
 *
 * Fetches the name of the actor with arid.
 *
 * Parameters:
 *   arid - The arid to fetch.
 *   pstn - Pointer to storage for the found name.
 *
 * Returns:
 *	 fTrue if successful, else fFalse if failure.
 *
 ****************************************************/
bool Movie::FGetName(long arid, PString pstn)
{
    AssertThis(0); AssertPo(pstn, 0);
    const void *name;
    MMU32 count;
    if (!FGetName(arid, &name, &count))
        return false;
    pstn->SetRgch(const_cast<achar *>(static_cast<const achar *>(name)), count);
    return true;
}

bool Movie::FGetName(long arid, const void **name, MMU32 *count)
{
    AssertThis(0);
    return mm_movie_rollcall_name(&_data.actors, arid, name, count) != 0;
}

/****************************************************
 *
 * Sets the name of the actor with arid.
 *
 * Parameters:
 *   arid - The arid to set.
 *   pstn - Pointer to the name.
 *
 * Returns:
 *	 fTrue if successful, else fFalse.
 *
 ****************************************************/
bool Movie::FNameActr(long arid, PString pstn)
{
    AssertPo(pstn, 0);
    return FNameActr(arid, pstn->Prgch(), pstn->Cch());
}

bool Movie::FNameActr(long arid, const achar *name, LegacyLong count)
{
    AssertThis(0); AssertIn(arid, 0, 500);
    const auto services = _RollCallServices();
    return mm_movie_rollcall_rename(arid, name, count, &services) != 0;
}

/****************************************************
 *
 * Identifies whether the mactr is in prop browser
 *
 * Parameters:
 *   imactr - index in the roll call
 *
 * Returns:
 *	 bool
 *
 ****************************************************/
bool Movie::FIsPropBrwsIarid(long iarid)
{
    AssertThis(0); AssertIn(iarid, 0, _data.actors.count);
    return mm_movie_rollcall_has(&_data.actors, iarid, MM_MOVIE_PROP) != 0;
}

/****************************************************
 *
 * Identifies whether the mactr is in 3dtext object
 *
 * Parameters:
 *   imactr - index in the roll call
 *
 * Returns:
 *	 bool
 *
 ****************************************************/
bool Movie::FIsIaridTdt(long iarid)
{
    AssertThis(0); AssertIn(iarid, 0, _data.actors.count);
    return mm_movie_rollcall_has(&_data.actors, iarid, MM_MOVIE_TEXT) != 0;
}

/****************************************************
 *
 * Sets the tag of the actor with arid.
 *
 * Parameters:
 *   arid - The arid to set.
 *   ptag - Pointer to the Template tag.
 *
 * Returns:
 *	 none
 *
 ****************************************************/
void Movie::ChangeActrTag(long arid, PTAG ptag)
{
    AssertThis(0); AssertIn(arid, 0, 500); AssertVarMem(ptag);
    const auto services = _RollCallServices();
    const auto tag = TagToCore(*ptag);
    mm_movie_rollcall_change_tag(arid, &tag, &services);
}

/****************************************************
 *
 * This adds an actor to the roll call, if not already there, or
 * adds a reference count if it already exists.
 *
 * Parameters:
 *   Pointer to the actor to add.
 *
 * Returns:
 *   fTrue if successful, else fFalse indicating out of resources.
 *
 ****************************************************/
bool Movie::FAddToRollCall(Actor *pactr, PString pstn)
{
    AssertThis(0); AssertPo(pactr, 0); AssertNilOrPo(pstn, 0);
    const auto services = _RollCallServices();
    return mm_movie_rollcall_add(pactr, pstn ? pstn->Prgch() : nullptr, pstn ? pstn->Cch() : 0, &services) != 0;
}

/****************************************************
 *
 * This removes an actor from the roll call, if the reference count
 * drops to zero, else it decrements the reference count.
 *
 * Parameters:
 *   Pointer to the actor to remove.
 *
 * Returns:
 *   None.
 *
 ****************************************************/
void Movie::RemFromRollCall(Actor *pactr, bool fDelIfOnlyRef)
{
    AssertThis(0); AssertPo(pactr, 0);
    const auto services = _RollCallServices();
    mm_movie_rollcall_remove(pactr, fDelIfOnlyRef, &services);
}

/****************************************************
 *
 * Changes the scene in the movie currently being referenced.
 *
 * Parameters:
 *	iscen - Scene number to go to.
 *
 * Returns:
 *
 *  fTrue, if successful, else fFalse, indicating the
 *  same scene is still open (if possible).
 *
 ****************************************************/
MMMovieSceneServices Movie::_SceneServices(const MMMovieSaveServices *save)
{
    static_assert(ivNil == -1, "Movie scene ABI");
    MMMovieSceneServices s = {};
    s.context = this;
    s.state = &_scenes;
    s.movie = &_data;
    s.working_save = save;
    s.stop_loops = [](void *) { vpsndm->StopAll(sqnNil, sclLoopWav); };
    s.memory_cleanup = [](void *) {
#ifdef WIN
        MEMORYSTATUS ms;
        ms.dwLength = size(MEMORYSTATUS);
        GlobalMemoryStatus(&ms);
        if (ms.dwMemoryLoad == 100)
        {
            vpappb->BeginLongOp();
            vptagm->ClearCache(sidNil, ftagmMemory);
            vpappb->EndLongOp();
        }
#endif
    };
    s.session.open_failed = EngineMovieHost::ReportOpenFailure;
    s.read = [](void *p, void *resources, MMU32 number, const MMMovieSession *session) -> void * {
        return Scene::PscenRead(static_cast<PMovie>(p), static_cast<MMResourceCache *>(resources), number, session);
    };
    s.create = [](void *p) -> void * { return Scene::PscenNew(static_cast<PMovie>(p)); };
    s.start = [](void *p) -> int { return static_cast<PScene>(p)->FPlayStartEvents(); };
    s.seek_first = [](void *p) -> int {
        auto scene = static_cast<PScene>(p);
        return scene->FGotoFrm(scene->NfrmFirst());
    };
    s.current_frame = [](void *p) -> MMI32 { return static_cast<PScene>(p)->Nfrm(); };
    s.seek_frame = [](void *p, MMI32 frame) -> int { return static_cast<PScene>(p)->FGotoFrm(frame); };
    s.close = [](void *p) { auto scene = static_cast<PScene>(p); Scene::Close(&scene); };
    s.retain = [](void *p) { static_cast<PScene>(p)->AddRef(); };
    s.release = [](void *p) { auto scene = static_cast<PScene>(p); ReleasePpo(&scene); };
    s.sound_frame = [](void *p) { static_cast<PScene>(p)->UpdateSndFrame(); };
    s.scene_change = [](void *p) { static_cast<PMovie>(p)->Pmcc()->SceneChange(); };
    s.invalidate = [](void *p) { static_cast<PMovie>(p)->InvalViewsAndScb(); };
    s.write = [](void *p, void *scene, MMU32 *number) -> int {
        const auto &data = static_cast<PMovie>(p)->_data;
        return static_cast<PScene>(scene)->FWrite(static_cast<MMResourceCache *>(data.resources), number);
    };
    s.archive_issue = MovieArchiveIssue;
    s.missing_link = [](void *) { Bug("Missing movie scene link"); };
    s.remove_actors = [](void *scene) { static_cast<PScene>(scene)->RemActrsFromRollCall(); };
    s.add_actors = [](void *scene) { static_cast<PScene>(scene)->FAddActrsToRollCall(); };
    s.dirty = [](void *p) { static_cast<PMovie>(p)->SetDirty(); };
    s.rollcall_changed = [](void *p) { static_cast<PMovie>(p)->Pmcc()->UpdateRollCall(); };
    s.switch_error = [](void *) { PushErc(ercSocSceneSwitch); };
    s.sounds_enabled = [](void *p) -> int { return static_cast<PMovie>(p)->FSoundsEnabled(); };
    s.play_sound = [](void *p) { mm_frame_sound_queue_play(static_cast<PMovie>(p)->SoundQueue()); };
    s.flush_sound = [](void *p) { mm_frame_sound_queue_clear(static_cast<PMovie>(p)->SoundQueue()); };
    s.new_undo = [](void *, MMMovieSceneUndoRecord **record) -> void * {
        const auto undo = MovieSceneUndo::PmunsNew();
        if (undo)
            *record = undo->CoreState();
        return undo;
    };
    s.undo_tags = &TagManager::CoreServices();
    s.snapshot = Scene::SnapshotServices();
    s.snapshot_text = KauaiMovieArchiveText();
    s.add_undo = [](void *p, void *undo) -> int { return static_cast<PMovie>(p)->FAddUndo(static_cast<PMovieSceneUndo>(undo)); };
    s.release_undo = [](void *p) { auto undo = static_cast<PMovieSceneUndo>(p); ReleasePpo(&undo); };
    s.clear_undo = [](void *p) { static_cast<PMovie>(p)->ClearUndo(); };
    return s;
}

bool Movie::FSwitchScen(long iscen)
{
    AssertThis(0);
    Assert(iscen == ivNil || FIn(iscen, 0, Cscen()), "iscen out of range");
    Assert(iscen == ivNil || _data.resources, "Invalid save file");
    SceneHost host(this);
    return mm_movie_scene_switch(iscen, &host.scenes) != 0;
}

/****************************************************
 *
 * Creates a new scene and inserts it as scene number iscen.
 *
 * Parameters:
 *	iscen - Scene number to insert the new scene as.
 *
 * Returns:
 *  fTrue, if successful, else fFalse.
 *
 ****************************************************/
bool Movie::FNewScenInsCore(long iscen)
{
    AssertThis(0);
    AssertIn(iscen, 0, Cscen() + 1);
    SceneHost host(this);
    return mm_movie_scene_new(iscen, &host.scenes) != 0;
}

/******************************************************************************
    Native resource primitives for the shared C movie sound controller.

************************************************************ PETED ***********/
static void MovieSoundIssue(void *, int fault)
{
    switch (fault)
    {
    case MM_SOUND_BAD_CHILD_ENUM: Bug("ChunkyFile returned bogus ckid"); break;
    case MM_SOUND_NO_CURRENT_SCENE: Bug("Scene chunk doesn't exist!"); break;
    case MM_SOUND_CANNOT_COPY: PushErc(ercSocCantCopyMsnd); break;
    case MM_SOUND_BAD_CHUNK_ENUM: Bug("Should never fail"); break;
    case MM_SOUND_MISSING_CHUNK: Bug("parent or child not there"); break;
    case MM_SOUND_DELETE_FAILED: Bug("chunk not deletable or missing"); break;
    default: Bug("Unknown movie sound diagnostic"); break;
    }
}

MMMovieSoundServices Movie::SoundServices(const MMMovieSaveServices *save)
{
    static_assert(kctgMvie==MM_SOUND_MOVIE && kctgScen==MM_SOUND_SCENE &&
        kctgMsnd==MM_SOUND_CHUNK && kctgSoc==MM_SOUND_CREATOR && kchidSnd==MM_SOUND_PAYLOAD_SLOT && ksidUseCrf==0,
        "Movie sound ABI");
    static_assert(sizeof(TAG)==sizeof(MMTag) && sizeof(ChunkNumber)==sizeof(MMU32) &&
        sizeof(ChildChunkID)==sizeof(MMU32),"Movie sound record ABI");
    MMMovieSoundServices s{};
    s.context = this;
    s.data = &_data;
    s.scenes = &_scenes;
    s.working_save = save;
    s.tags = &TagManager::CoreServices();
    s.invalidate_number = [](MMU32 *number) { (void)number; TrashVar(number); };
    s.bind_import = EngineSoundImportHost::Bind;
    s.bad_import = [](void *) { PushErc(ercSocBadSoundFile); };
    s.has_bad_sound_error=[](void *) { return int(vpers->FIn(ercSocBadSoundFile)); };
    s.mark_gc=[](void *p) { static_cast<PMovie>(p)->_fGCSndsOnClose=true; };
    s.diagnostic = MovieSoundIssue;
    return s;
}

/****************************************************
 *
 * Adopt the scene user sounds as children of the movie.
 * Msnds are children of the movie unless they are
 * unused and deleted when the movie closes.
 *
 * Parameters
 * pcfl
 * cnoScen
 *
 *	Returns:
 * success or failure
 *
 ****************************************************/
bool Movie::_FAdoptMsndInMvie(MMResourceCache *resources, ChunkNumber cnoScen)
{
    AssertThis(0);
    AssertVarMem(resources);
    const auto services = SoundServices();
    const auto edit = mm_resource_cache_writer(resources).edit;
    return mm_movie_sound_adopt(&edit, cnoScen, &services) != 0;
}

/****************************************************
 *
 * Resolves a sound tag & chid to be a current tag
 *
 * Note: Msnds are children of the current scene.
 * Due to sound import, the cno can change.
 *
 * Parameters
 * ptag (with *ptag.cno possibly out of date)
 * chid (valid only for user snd)
 * cnoScen (if cnoNil, use current scene's cno
 *
 *	Returns:
 * Updated *ptag
 *
 ****************************************************/
bool Movie::FResolveSndTag(PTAG ptag, ChildChunkID chid, ChunkNumber cnoScen, MMResourceCache *pcrf)
{
    AssertVarMem(ptag);
    MMTag tag = {ptag->sid, ptag->cache, ptag->ctg, ptag->cno};
    const bool ok = FResolveSndTag(tag, chid, cnoScen, pcrf);
    TagFromCore(ptag, tag);
    return ok;
}
bool Movie::FResolveSndTag(MMTag &tag, ChildChunkID chid, ChunkNumber cnoScen, MMResourceCache *pcrf)
{
    AssertThis(0);
    AssertNilOrVarMem(pcrf);
    const auto services = SoundServices();
    return mm_movie_sound_resolve(&tag, chid, cnoScen, pcrf, &services) != 0;
}
bool Movie::FSaveTagSnd(TAG *ptag)
{
    AssertVarMem(ptag);
    MMTag tag;
    std::memcpy(&tag, ptag, sizeof(tag));
    const auto services = SoundServices();
    const bool ok = mm_movie_sound_save(&tag, &services) != 0;
    std::memcpy(ptag, &tag, sizeof(tag));
    return ok;
}

/****************************************************
 *
 * Finds the chid (child of the current scene) for a
 * given sound tag.  Adopt it if not found.
 * Meaningful for user sounds only
 *
 * Parameters
 * cno
 *
 *	Returns:
 * Updated *pchid
 *
 ****************************************************/
bool Movie::FChidFromUserSndCno(ChunkNumber cno, ChildChunkID *pchid)
{
    AssertThis(0); AssertVarMem(pchid); const auto services=SoundServices();
    MMU32 child; std::memcpy(&child,pchid,sizeof(child)); bool ok=mm_movie_sound_child(cno,&child,&services)!=0;
    std::memcpy(pchid,&child,sizeof(child)); return ok;
}

/****************************************************
 *
 * Copies a sound file to the movie. (Importing snd)
 * Sounds are written as MovieSoundMSND children of the current
 * scene chunk
 *
 * Parameters:
 *	pfilSrc, sty
 *
 * Returns:
 *  *pcno = cno of chunk written
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FCopySndFileToMvie(PFileObject pfilSrc, long sty, ChunkNumber *pcno, PString pstn)
{
    AssertThis(0); AssertVarMem(pfilSrc); AssertVarMem(pcno); AssertNilOrPo(pstn,0); Assert(_data.resources,"Bad working file.");
    SaveHost host(this);
    const auto save = _SaveServices(&host);
    const auto services = SoundServices(&save);
    EngineSoundImportHost input(pfilSrc);
    MMU32 number;
    std::memcpy(&number, pcno, sizeof(number));
    const bool ok = mm_movie_sound_import(&input, sty, &number, pstn, &services) != 0;
    std::memcpy(pcno, &number, sizeof(number));
    return ok;
}

/****************************************************
 *
 * Copy Msnd chunk from the source movie cache to
 * current movie
 * Parameters:
 *	source : Source cache
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *	*pcnoDest
 *
 ****************************************************/
bool Movie::FCopyMsndFromCrf(MMResourceCache *source, ChunkNumber cnoSrc, ChunkNumber *pcnoDest)
{
    AssertBaseThis(0);
    AssertVarMem(source);
    AssertVarMem(pcnoDest);
    SaveHost host(this);
    const auto save = _SaveServices(&host);
    const auto services = SoundServices(&save);
    MMU32 number;
    std::memcpy(&number, pcnoDest, sizeof(number));
    bool ok = mm_movie_sound_copy(source, cnoSrc, &number, &services) != 0;
    std::memcpy(pcnoDest, &number, sizeof(number));
    return ok;
}

/****************************************************
 *
 * Removes a scene from the movie.
 *
 * Parameters:
 *	iscen - Scene number to insert the new scene as.
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FRemScenCore(long iscen)
{
    AssertThis(0);
    AssertIn(iscen, 0, Cscen());
    Assert(_data.resources, "Bad working file.");
    SceneHost host(this);
    return mm_movie_scene_remove(iscen, &host.scenes) != 0;
}

/****************************************************
 *
 * Removes a scene from the movie and creates an
 * undo object for the action.  If it was the
 * currently open scene, then the scene is not open.
 * The next scene is opened.
 *
 * Parameters:
 *	iscen - Scene number to remove.
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FRemScen(long iscen)
{
    AssertThis(0);
    AssertIn(iscen, 0, Cscen());
    SceneHost host(this);
    return mm_movie_scene_remove_undoable(iscen, &host.scenes) != 0;
}

/****************************************************
 *
 * Adds a new material to the user's document.
 *
 * Parameters:
 *	pmtrl - Pointer to the material to add.
 *  ptag - Pointer to the tag for the file.
 *
 * Returns:
 *  fTrue if success, fFalse if couldn't add the material
 *
 ****************************************************/
MMMovieContentServices Movie::_ContentServices(const MMMovieSaveServices *save, const MMSceneContentServices *scene)
{
    MMMovieContentServices s = {};
    s.edit = _EditServices();
    s.working_save = save;
    s.caption_scene = scene;
    s.text_host = mm_kauai_template_host();
    mm_brender_text_generation_services(&s.text_generation);
    s.tags = &TagManager::CoreServices();
    s.change_template = [](void *p, const MMTag *value) -> int {
        return static_cast<PActor>(p)->FChangeTagTmpl(*value);
    };
    s.clone_text_body = [](void *body) {
        return mm_body_duplicate(body, &mm_kauai_body_renderer()->edit);
    };
    s.install_text_body = [](void *body, void *candidate) {
        mm_body_restore(body, candidate, &mm_kauai_body_renderer()->edit);
    };
    s.new_text_body = [](void *object) -> void * {
        return mm_brender_template_body(static_cast<PTemplate>(object));
    };
    s.publish_text_body = [](void *scene, void *previous, void *body) {
        const auto &renderer = mm_kauai_body_renderer()->edit.runtime;
        if (!mm_body_owner_state(static_cast<PBody>(previous))->shape.hidden)
            mm_body_hide(previous, &renderer);
        auto staged = static_cast<PBody>(body);
        const bool visible = !mm_body_owner_state(staged)->shape.hidden;
        if (visible)
            mm_body_hide(staged, &renderer);
        static_cast<PScene>(scene)->Pmvie()->Pbwld()->BindBody(staged);
        if (visible)
            mm_body_show(staged, &renderer);
    };
    s.text_replayed = [](void *scene, void *actor) {
        const auto content = static_cast<PScene>(scene)->_ContentServices();
        mm_scene_actor_replayed(actor, &content);
    };
    s.new_caption = [](void *scene, const void *bounds, int story) -> void * {
        return TextBox::PtboxNew(static_cast<PScene>(scene), const_cast<RC *>(static_cast<const RC *>(bounds)), story != 0);
    };
    s.default_font = [](void *p) -> MMI32 { return static_cast<PMovie>(p)->Pmcc()->DypTboxDef(); };
    s.caption_font = [](void *p, MMI32 font) { static_cast<PTBOX>(p)->SetDypFontDef(font); };
    s.attach_caption = [](void *p) { static_cast<PTBOX>(p)->AttachToMouse(); };
    s.release_caption = [](void *p) { auto caption = static_cast<PTBOX>(p); ReleasePpo(&caption); };
    s.hide_caption = [](void *p) -> int { return static_cast<PTBOX>(p)->FHide(); };
    s.visible_caption = [](void *p) -> int { return static_cast<PTBOX>(p)->FIsVisible(); };
    s.missing_caption = [](void *) { PushErc(ercSocNoTboxSelected); };
    return s;
}

bool Movie::FInsertMtrl(PMaterial_MTRL pmtrl, PTAG ptag)
{
    AssertThis(0); AssertPo(pmtrl, 0); AssertVarMem(ptag);
    SaveHost host(this);
    const auto save = _SaveServices(&host);
    const auto services = _ContentServices(&save);
    MMTag tag = {}; int written;
    bool ok = mm_movie_insert_material(pmtrl, &tag, &written, &services) != 0;
    if (written) TagFromCore(ptag, tag); else TrashVar(ptag);
    return ok;
}

/****************************************************
 *
 * Ensure an autosave file exists to use
 *
 * Parameters:
 *	Return the pcrf
 *
 * Returns:
 *  fTrue if success, fFalse if couldn't add the material
 *
 ****************************************************/
bool Movie::FEnsureAutosave(MMResourceCache **ppcrf)
{
    AssertThis(0);
    SaveHost host(this);
    auto services = _SaveServices(&host);
    return mm_movie_save_ensure(ppcrf, &services) != 0;
}

/****************************************************
 *
 * Adds a new 3-D Text object to the user's document.
 *
 * Parameters:
 *  pstn - ThreeDText text
 *  tdts - the ThreeDText shape
 *  ptagTdf - a tag to the ThreeDText's font
 *
 * Returns:
 *  fTrue if success, fFalse if couldn't add the ThreeDText
 *
 ****************************************************/
bool Movie::FInsTdt(PString pstn, long tdts, PTAG ptagTdf)
{
    AssertThis(0); AssertPo(pstn, 0); Assert(pstn->Cch() > 0, "can't insert 0-length ThreeDText");
    AssertIn(tdts, 0, tdtsLim); AssertVarMem(ptagTdf);
    SaveHost host(this);
    const auto save = _SaveServices(&host);
    const auto services = _ContentServices(&save);
    const MMStringValue name = {pstn->Pst(), sizeof(achar)};
    const auto font = TagToCore(*ptagTdf);
    return mm_movie_insert_text(&name, tdts, &font, &services) != 0;
}

/****************************************************
 *
 * Edits the ThreeDText attached to pactr.
 *
 * Parameters:
 *  pactr - Pointer to actor to change
 *  pstn - New ThreeDText text
 *	tdts - New ThreeDText shape
 *  ptagTdf - New ThreeDText font
 *
 * Returns:
 *  fTrue if success, fFalse if couldn't change the ThreeDText
 *
 ****************************************************/
bool Movie::FChangeActrTdt(PActor pactr, PString pstn, long tdts, PTAG ptagTdf, const MMActorCostumeBatch *costumes)
{
    AssertThis(0); AssertPo(pactr, 0); Assert(mm_template_owner_has_flag(pactr->Ptmpl(), MM_TEMPLATE_TEXT), "actor must be a ThreeDText");
    AssertPo(pstn, 0); AssertIn(tdts, 0, tdtsLim); AssertVarMem(ptagTdf);
    Assert(pactr == Pscen()->PactrSelected(), 0);
    SaveHost host(this);
    const auto save = _SaveServices(&host);
    const auto services = _ContentServices(&save);
    const MMStringValue name = {pstn->Pst(), sizeof(achar)};
    const auto font = ptagTdf ? TagToCore(*ptagTdf) : MMTag{};
    return mm_movie_change_text(pactr, &name, tdts, ptagTdf ? &font : nullptr, costumes, &services) != 0;
}

/****************************************************
 *
 * Closes and releases the current scene, if any
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if success, fFalse if couldn't autosave
 *
 ****************************************************/
bool Movie::_FCloseCurrentScene(void)
{
    AssertThis(0);
    SceneHost host(this);
    return mm_movie_scene_close(&host.scenes) != 0;
}

/****************************************************
 *
 * Saves a movie to the temp file assigned to the movie.
 *
 * Parameters:
 *	pfni - File to save to, pvNil if to use a temp file.
 *	pCleanRollCall - Should actors that are not used be removed?
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FAutoSave(PFilename pfni, bool fCleanRollCall)
{
    AssertThis(0);
    AssertNilOrVarMem(static_cast<MMResourceCache *>(_data.resources));
    AssertNilOrPo(pfni, ffniFile);
    SaveHost host(this);
    auto services = _SaveServices(&host);
    return mm_movie_autosave(pfni, fCleanRollCall, &services) != 0;
}

/****************************************************
 *
 * Gets the file name to save the document to.
 *
 * Parameters:
 *	pfni - A pointer to a place to store the name
 *
 * Returns:
 *  fFalse if the fni is valid, else fTrue *and*
 *  pfni filled in.
 *
 ****************************************************/
bool Movie::FGetFni(Filename *pfni)
{
    AssertThis(0);
    AssertPo(pfni, 0);
    SaveHost host(this);
    auto services = _SaveServices(&host);
    return mm_movie_save_name(pfni, &services) != 0;
}

/***************************************************************************
 *
 * Saves a movie.
 *
 * Parameters:
 *  cid - type of save command issued for save
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FSave(long cid)
{
    AssertThis(0);
    return Movie_PAR::FSave(mm_movie_save_command(cid, cidSave, cidSaveAs, &_save));
}

/****************************************************
 *
 * Saves a movie to the given fni.
 *
 * Parameters:
 *	pfni - File to write to.
 *  fSetFni - Should the file name be remembered.
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FSaveToFni(Filename *pfni, bool fSetFni)
{
    AssertThis(0);
    AssertNilOrPo(pfni, ffniFile);
    SaveHost host(this);
    auto services = _SaveServices(&host);
    return mm_movie_save_to(pfni, fSetFni, &services) != 0;
}

/***************************************************************************
 *
 * Called by docb.cpp to get an fni for a selected movie file using
 * the save portfolio.
 *
 * Parameters:
 *	pfni - fni for selected file
 *
 * Returns:
 *  TRUE  - User selected a file
 *  FALSE - User canceled, (or other error).
 *
 ***************************************************************************/
bool Movie::FGetFniSave(Filename *pfni)
{
    AssertThis(0);
    AssertVarMem(pfni);

    String title;
    GetName(&title);
    const bool selected = Pmcc()->GetFniSave(pfni, idsPortfMovieFilterLabel, idsPortfMovieFilterExt, idsPortfSaveMovieTitle,
                              (achar *)(_FNeedsContainer() ? PszLit("vmm") : ksz3mm), &title);
    AssertDo(mm_movie_title_set(&_data.title, title.Prgch(), title.Cch()), "bad movie title");
    return selected;
}

bool Movie::_FNeedsContainer()
{
    SaveHost host(this);
    auto services = _SaveServices(&host);
    return mm_movie_needs_container(&services) != 0;
}

/****************************************************
 *
 * Creates a new view on a movie.
 *
 * Parameters:
 *	pgcb - The creation block describing the gob placement
 *
 * Returns:
 *  A pointer to the view, otw pvNil on failure
 *
 ****************************************************/
PDocumentDisplayGraphicsObject Movie::PddgNew(PGraphicsObjectBlock pgcb)
{
    AssertThis(0);
    AssertVarMem(pgcb);
    return (MovieView::PmvuNew(this, pgcb, Pmcc()->Dxp(), Pmcc()->Dyp()));
}

/****************************************************
 *
 * Is not used.  Not supported.  Stubbed out here for
 * debugging.
 *
 * Parameters:
 *	None
 *
 * Returns:
 *  pvNil
 *
 ****************************************************/
PDocumentMDIWindow Movie::PdmdNew(void)
{
    Bug("Movie does not support DMDs, use multiple DDGs.");
    return (pvNil);
}

/****************************************************
 *
 * Adds a single item to the undo list
 *
 * Parameters:
 *	pmund - A pointer to a movie undo item.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool Movie::FAddUndo(PMovieUndo pmunb)
{
    AssertThis(0);
    const auto services = _UndoServices();
    return mm_movie_undo_add(pmunb, &services) != 0;
}

bool Movie::FReserveUndo()
{
    const MMDocumentUndoServices services{};
    return mm_document_undo_reserve_add(&_undoList, &services) == 1;
}

/****************************************************
 *
 * Clears out the undo buffer
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void Movie::ClearUndo(void)
{
    AssertThis(0);
    const auto services = _UndoServices();
    mm_movie_undo_clear(&services);
}

/***************************************************************************
 *
 * This routine changes the current camera view
 *
 * Parameters:
 *	icam - The new camera to use.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FChangeCam(long icam)
{
    AssertThis(0); AssertPo(Pscen(), 0); AssertIn(icam, 0, kccamMax);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    q.camera = icam;
    return mm_movie_edit_scene(MM_MOVIE_EDIT_CAMERA, &q, &services) != 0;
}

/***************************************************************************
 *
 * This command inserts a new text box into the open scene.
 *
 * Parameters:
 *	prc - The placement within the movie's view of the text box.
 *  fStory - Is this supposed to be a story text box?
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FInsTbox(RC *prc, bool fStory)
{
    AssertThis(0); AssertPvCb(prc, size(RC)); AssertPo(Pscen(), 0);
    const auto scene = Pscen()->_ContentServices();
    const auto services = _ContentServices(nullptr, &scene);
    return mm_movie_insert_caption(prc, fStory, &services) != 0;
}

/***************************************************************************
 *
 * This command removes the currently selected text box.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FNukeTbox(void)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto scene = Pscen()->_ContentServices();
    const auto services = _ContentServices(nullptr, &scene);
    return mm_movie_remove_caption(0, &services) != 0;
}

/***************************************************************************
 *
 * This command hides the currently selected text box at the current frame.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FHideTbox(void)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto scene = Pscen()->_ContentServices();
    const auto services = _ContentServices(nullptr, &scene);
    return mm_movie_remove_caption(1, &services) != 0;
}

/***************************************************************************
 *
 * This command selects the itbox'th text box in the current frame.
 *
 * Parameters:
 *	itbox - Index value of the text box to select.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::SelectTbox(long itbox)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto scene = Pscen()->_ContentServices();
    const auto services = _ContentServices(nullptr, &scene);
    mm_movie_select_caption(itbox, &services);
}

/***************************************************************************
 *
 * This sets the color to apply to a text box.
 *
 * Parameters:
 *  acr - The destination color.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
void Movie::SetPaintAcr(AbstractColor acr)
{
    AssertThis(0);

    PMovieView pmvu;

    pmvu = (PMovieView)PddgGet(0);
    AssertPo(pmvu, 0);
    pmvu->SetPaintAcr(acr);
}

/******************************************************************************
    SetDypFontTextCur
        Sets the current textbox font size

    Arguments:
        long dypFont  --  the new textbox font size

************************************************************ PETED ***********/
void Movie::SetDypFontTextCur(long dypFont)
{
    AssertThis(0);

    PmvuFirst()->SetDypFontTextCur(dypFont);
}

/******************************************************************************
    SetStyleTextCur
        Sets the current textbox font style

    Arguments:
        long grfont  --  the new textbox font style

************************************************************ PETED ***********/
void Movie::SetStyleTextCur(ulong grfont)
{
    AssertThis(0);

    PmvuFirst()->SetStyleTextCur(grfont);
}

/******************************************************************************
    SetOnnTextCur
        Sets the current textbox font face

    Arguments:
        long onn  -- the new textbox font face

************************************************************ PETED ***********/
void Movie::SetOnnTextCur(long onn)
{
    AssertThis(0);

    PmvuFirst()->SetOnnTextCur(onn);
}

/******************************************************************************
    PmvuCur
        Returns the active MovieView for this movie

************************************************************ PETED ***********/
PMovieView Movie::PmvuCur(void)
{
    AssertThis(0);
    PMovieView pmvu = (PMovieView)PddgActive();

    AssertPo(pmvu, 0);
    Assert(pmvu->FIs(kclsMovieView), "Current DocumentDisplayGraphicsObject isn't an MovieView");
    return pmvu;
}

/******************************************************************************
    PmvuFirst
        Returns the first MovieView for this movie

************************************************************ PETED ***********/
PMovieView Movie::PmvuFirst(void)
{
    AssertThis(0);
    PMovieView pmvu = (PMovieView)PddgGet(0);

    AssertPo(pmvu, 0);
    Assert(pmvu->FIs(kclsMovieView), "First DocumentDisplayGraphicsObject isn't an MovieView");
    return pmvu;
}

/***************************************************************************
 *
 * This command inserts a new actor.
 *
 * Parameters:
 *	ptag - The tag of the actor to create.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FInsActr(PTAG ptag)
{
    AssertThis(0); AssertPvCb(ptag, size(TAG)); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    const auto tag = TagToCore(*ptag);
    return mm_movie_insert_actor(&tag, &services) != 0;
}

/***************************************************************************
 *
 * Brings an actor on to the stage.
 *
 * Parameters:
 *	arid - Arid of the actor to bring on.  aridNil implies the
 *		currently selected actor.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FAddOnstage(long arid)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    return mm_movie_onstage(arid, &services) != 0;
}

/***************************************************************************
 *
 * Removes the selected actor from the current scene
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FRemActr()
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};

    return mm_movie_edit_actor(MM_MOVIE_EDIT_REMOVE, &q, &services) != 0;
}

/***************************************************************************
 *
 * Rotates selected actor by degrees around an axis.
 *
 * Parameters:
 *  axis - Brender axis to rotate around.
 *	xa - Degrees to rotate by in X.
 *	ya - Degrees to rotate by in Y.
 *	za - Degrees to rotate by in Z.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FRotateActr(BRA xa, BRA ya, BRA za, bool fFromHereFwd)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    q.rotation[0] = xa; q.rotation[1] = ya; q.rotation[2] = za; q.forward = fFromHereFwd;
    return mm_movie_edit_actor(MM_MOVIE_EDIT_ROTATE, &q, &services) != 0;
}

/***************************************************************************
 *
 * Squashes/Stretches the selected actor by a scalar.
 *
 * Parameters:
 *  brs - The scalar for squashing.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FSquashStretchActr(BRS brs)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    q.factor = brs;
    return mm_movie_edit_actor(MM_MOVIE_EDIT_SQUASH, &q, &services) != 0;
}

/***************************************************************************
 *
 * Drags the actor in time
 *
 * Parameters:
 *  nfrm - The destination frame number.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FSoonerLaterActr(long nfrm)
{
    AssertThis(0);
    const auto services = _EditServices();
    MMMovieEditRequest request{};
    request.frame = nfrm;
    return mm_movie_edit_actor(MM_MOVIE_EDIT_TIME, &request, &services) != 0;
}

bool Movie::FStepActorTime(long frames)
{
    AssertThis(0);
    const auto services = _EditServices();
    return mm_movie_step_actor_time(frames, &services) != 0;
}

/***************************************************************************
 *
 * Scales the selected actor by a scalar.
 *
 * Parameters:
 *  brs - The scalar for scaling.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FScaleActr(BRS brs)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    q.factor = brs;
    return mm_movie_edit_actor(MM_MOVIE_EDIT_SCALE, &q, &services) != 0;
}

/****************************************************
 *
 * Adds a sound to the background
 *
 * Parameters:
 *  ptag - tag to the MovieSoundMSND to insert
 *  fLoop - play snd over and over?
 *  fQueue - replace existing sounds, or queue afterwards?
 *  vlm - volume to play sound
 *  sty - sound type
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FAddBkgdSnd(PTAG ptag, tribool fLoop, tribool fQueue, long vlm, long sty)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    MMTag tag = {}; if (ptag) tag = TagToCore(*ptag); q.tag = ptag ? &tag : nullptr; q.loop = fLoop; q.queue = fQueue; q.volume = vlm; q.style = sty;
    return mm_movie_edit_scene(MM_MOVIE_EDIT_BACKGROUND_SOUND, &q, &services) != 0;
}

/****************************************************
 *
 * Adds a sound to an actor
 *
 * Parameters:
 *  pactr - actor to attach sound to
 *  ptag - tag to the MovieSoundMSND to insert
 *  fLoop - play snd over and over?
 *  fQueue - replace existing sounds, or queue afterwards?
 *  vlm - volume to use (vlmNil -> use pmsnd volume)
 *  sty - type to use (styNil -> use pmsnd sty)
 *
 * Returns:
 *  fFalse if there was a failure, else fTrue.
 *
 ****************************************************/
bool Movie::FAddActrSnd(PTAG ptag, tribool fLoop, tribool fQueue, tribool fActnCel, long vlm, long sty)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    MMTag tag = {}; if (ptag) tag = TagToCore(*ptag); q.tag = ptag ? &tag : nullptr; q.loop = fLoop; q.queue = fQueue; q.cel = fActnCel; q.volume = vlm; q.style = sty;
    return mm_movie_edit_actor(MM_MOVIE_EDIT_ACTOR_SOUND, &q, &services) != 0;
}

bool Movie::FApplyListenerEdits(PScene scene, PActor actor, const MMSoundLevelEdit *changes, MMU32 count)
{
    const auto services = _EditServices();
    const auto undo = _UndoServices();
    return mm_movie_edit_listener(scene, actor, changes, count, &services, &undo) != 0;
}

/***************************************************************************
 *
 * Adds a new scene after the current scene.
 *
 * Parameters:
 *	ptag - The tag of the scene to add.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FAddScen(PTAG ptag)
{
    AssertThis(0); AssertPvCb(ptag, size(TAG));
    const auto services = _EditServices();
    SceneHost host(this);
    const auto tag = TagToCore(*ptag);
    return mm_movie_add_background(&tag, &services, &host.scenes) != 0;
}

struct Movie::AlarmHost
{
    PMovie movie;
    PMovieView view;
};

MMAlarmPlaybackServices Movie::_AlarmServices(AlarmHost *host)
{
    MMAlarmPlaybackServices s = {};
    s.context = host;
    s.wall_time = [](void *) -> MMPlaybackU32 { return TsCurrent(); };
    s.clock_time = [](void *p) -> MMPlaybackU32 { return static_cast<AlarmHost *>(p)->movie->_clok.TimCur(); };
    s.start_clock = [](void *p, MMPlaybackU32 time) { static_cast<AlarmHost *>(p)->movie->_clok.Start(time); };
    s.stop_clock = [](void *p) { static_cast<AlarmHost *>(p)->movie->_clok.Stop(); };
    s.set_alarm = [](void *p, MMPlaybackI32 delay, int adjust) -> int {
        auto movie = static_cast<AlarmHost *>(p)->movie;
        return movie->_clok.FSetAlarm(delay, movie, 0, adjust != 0);
    };
    s.tracking = [](void *) -> int { return vpcex->PgobTracking() != pvNil; };
    s.pause_audio = [](void *, int paused) {
        if (vpsndm)
        {
            if (paused)
                vpsndm->PauseAll();
            else
                vpsndm->ResumeAll();
        }
    };
    s.audio_fades_disabled = MovieFadesDisabled;
    s.set_volume = SetMovieVolume;
    s.effect = [](void *p, MMAlarmPlaybackEffect effect, int value) {
        auto host = static_cast<AlarmHost *>(p);
        auto movie = host->movie;
        switch (effect)
        {
        case MM_ALARM_QUEUE_RENDER:
        {
            Command cmd = {};
            cmd.pcmh = movie;
            cmd.cid = cidRender;
            vpcex->EnqueueCmd(&cmd);
            break;
        }
        case MM_ALARM_INVALIDATE_VIEWS: movie->InvalViews(); break;
        case MM_ALARM_ENABLE_ACCELERATORS: movie->Pmcc()->EnableAccel(); break;
        case MM_ALARM_REMOVE: movie->_clok.RemoveCmh(movie); break;
        case MM_ALARM_CLEAR_PLAYING:
#ifdef DEBUG
            movie->SetFWriteBmps(false);
#endif
            break;
        case MM_ALARM_CLEAR_CLICK_PAUSE:
        {
            auto view = host->view ? host->view : static_cast<PMovieView>(movie->PddgGet(0));
            view->PauseUntilClick(false);
            break;
        }
        case MM_ALARM_RESET_SCENE:
        {
            auto scene = movie->Pscen();
            if (scene || value)
            {
                AssertPo(scene, 0);
                scene->Enable(fscenTboxes);
                scene->Disable(fscenPauses);
            }
            else
                Assert(movie->_scenes.index == ivNil, "Bogus scene state");
            break;
        }
        case MM_ALARM_REFRESH_VIEWS: movie->InvalViewsAndScb(); break;
        case MM_ALARM_STOP_SCENE:
            if (movie->Pscen() || value)
                movie->Pscen()->StopPlaying();
            break;
        case MM_ALARM_PLAYING_NOTICE: vpcex->EnqueueCid(cidMviePlaying, pvNil, pvNil, value); break;
        case MM_ALARM_SHORT_SOUNDS: movie->SoundQueue()->duration = MM_FRAME_SOUND_SHORT; break;
        case MM_ALARM_NOTIFY_STOPPED: movie->Pmcc()->PlayStopped(); break;
        case MM_ALARM_STOP_AUDIO: vpsndm->StopAll(); break;
        }
    };
    return s;
}

/***************************************************************************
 *
 * Plays a movie.
 *
 * Parameters:
 *	None
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::Play()
{
    AssertThis(0);
    if (mm_alarm_playback_stop_frozen(&_runtime.transport, &_playback))
    {
        FCmdRender(nullptr); // The frozen clock cannot deliver the ordinary stop alarm.
        return;
    }
    AlarmHost host{this, nullptr};
    const auto alarm = _AlarmServices(&host);
    MMPlayEvaluator evaluator;
    mm_play_init(&evaluator, &_playback);
    for (;;)
    {
        MMPlayCommand command{MM_PLAY_FINISHED, 0};
        AssertDo(mm_play_next(&evaluator, &command), "Unacknowledged play command");
        if (command.kind == MM_PLAY_FINISHED)
            return;
        MMPlaybackReply reply;
        mm_playback_reply_init(&reply);
        switch (command.kind)
        {
        case MM_PLAY_RENDER_STOP:
            FCmdRender(pvNil);
            break;
        case MM_PLAY_CHECK_SCENE:
            reply.value = Pscen() != pvNil;
            break;
        case MM_PLAY_RESET_SOUNDS:
            mm_frame_sound_queue_stop(SoundQueue());
            mm_frame_sound_queue_clear(SoundQueue());
            break;
        case MM_PLAY_QUERY_END:
            reply.value = Iscen() + 1 == Cscen() && Pscen()->Nfrm() == Pscen()->NfrmLast();
            break;
        case MM_PLAY_REWIND:
            reply.success = FSwitchScen(0);
            if (reply.success)
                reply.success = Pscen()->FGotoFrm(Pscen()->NfrmFirst());
            break;
        case MM_PLAY_READ_TIME:
            reply.timestamp = TsCurrent();
            break;
        case MM_PLAY_START_CLOCK:
            reply.success = mm_alarm_playback_start(&_runtime.transport, &_playback,
                                                    CurrentStudioPreferences().PlaybackFps(), &alarm);
            break;
        case MM_PLAY_PREPARE_SCENE:
            SoundQueue()->duration = MM_FRAME_SOUND_LONG;
            Pscen()->Enable(fscenPauses);
            Pscen()->SelectActr(pvNil);
            Pscen()->SelectTbox(pvNil);
            // Replay must precede prerendering: replayed camera changes invalidate it.
            reply.success = Pscen()->FReplayFrm(fscenPauses | fscenSounds | fscenActrs) && Pscen()->FStartPlaying();
            break;
        case MM_PLAY_NOTIFY_STOPPED:
            Pmcc()->PlayStopped();
            break;
        case MM_PLAY_STARTUP_FAILED:
            Pmcc()->PlayStopped();
            if (command.flag)
                SetFStopPlaying(true);
            else
                SetFPlaying(false);
            mm_frame_sound_queue_play(SoundQueue());
            SetFSoundsEnabled(_playback.oldSoundsEnabled);
            break;
        case MM_PLAY_DISABLE_ACCELERATORS:
            Pmcc()->DisableAccel();
            break;
        case MM_PLAY_QUERY_OPENING:
            reply.value = Iscen() == 0 && Pscen()->Nfrm() == Pscen()->NfrmFirst();
            break;
        case MM_PLAY_REFRESH_OPENING:
            InvalViewsAndScb();
            vpappb->UpdateMarked();
            break;
        case MM_PLAY_BACKGROUND_SOUND:
            Pscen()->PlayBkgdSnd();
            break;
        case MM_PLAY_DISPATCH_SOUNDS:
            if (command.flag)
                mm_frame_sound_queue_play(SoundQueue());
            else
                mm_frame_sound_queue_clear(SoundQueue());
            break;
        case MM_PLAY_FINISHED:
            break;
        }
        AssertDo(mm_play_complete(&evaluator, &reply), "No play command to complete");
    }
}

/***************************************************************************
 *
 * Handle an alarm going off.
 *
 * This routine simply enqueues a command to render a frame.  We do it this
 * way because the clock pre-empts commands in the command queue.  If the
 * user mouse clicks, we need to process those clicks.  The best way to do
 * that is by doing rendering via the command queue.
 *
 * Parameters:
 *	pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fTrue if it handled the command, else fFalse.
 *
 ***************************************************************************/
void Movie::SetUserPaused(bool paused)
{
    AlarmHost host{this, nullptr};
    const auto alarm = _AlarmServices(&host);
    mm_alarm_playback_set_paused(&_runtime.transport, &_playback, paused, &alarm);
}

void Movie::SetFIdleSeen(bool idle)
{
    AlarmHost host{this, nullptr};
    const auto alarm = _AlarmServices(&host);
    mm_alarm_playback_idle(&_runtime.transport, &_playback, idle, &alarm);
}

bool Movie::FCmdAlarm(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    if (pcmd->rglw[0] == khidMsqClock)
    {
        mm_frame_sound_queue_alarm(&_runtime.sounds);
        return true;
    }
    AlarmHost host{this, nullptr};
    const auto alarm = _AlarmServices(&host);
    mm_alarm_playback_alarm(&_runtime.transport, &_playback, &alarm);
    return true;
}

/***************************************************************************
 *
 * Handle rendering a frame.
 *
 * This routine gets a little busy.  The basic premise is to render a
 * frame one frame ahead of the one currently displayed.  This means
 * that only actor stuff gets done first, then when the frame is to be
 * displayed, textboxes and sounds get started.  If there is a scrolling
 * text box, then we play nothing else until the scrolling is done, and
 * (finally) pauses in the frame.
 *
 * Parameters:
 *	pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fTrue if it handled the command, else fFalse.
 *
 ***************************************************************************/
bool Movie::FCmdRender(PCommand pcmd)
{
    AssertThis(0);
    AssertNilOrVarMem(pcmd);
    if (mm_alarm_playback_defer_render(&_runtime.transport, &_playback))
        return true;
    const auto started = TsCurrent();
    PMovieView view = (PMovieView)PddgGet(0);
    AssertPo(view, 0);
    _playback.suppressAudioFades = MovieFadesDisabled(nullptr);
    AlarmHost host{this, view};
    const auto alarm = _AlarmServices(&host);
    MMPlaybackEvaluator evaluator;
    mm_playback_init(&evaluator, &_playback, started);
    for (;;)
    {
        MMPlaybackCommand command{MM_PLAYBACK_FINISHED, 0, 0};
        AssertDo(mm_playback_next(&evaluator, &command), "Unacknowledged playback command");
        if (command.kind == MM_PLAYBACK_FINISHED)
            return true;
        MMPlaybackReply reply;
        mm_playback_reply_init(&reply);
        switch (command.kind)
        {
        case MM_PLAYBACK_STOP:
            mm_alarm_playback_stop(&_runtime.transport, &_playback, &alarm);
            break;
        case MM_PLAYBACK_READ_VOLUME:
            reply.number = vpsndm->VlmCur();
            break;
        case MM_PLAYBACK_SET_VOLUME:
            vpsndm->SetVlm(command.value);
            break;
        case MM_PLAYBACK_SCROLL_TEXT:
            for (long index = 0;; ++index)
            {
                PTBOX caption = Pscen()->PtboxFromItbox(index);
                AssertNilOrPo(caption, 0);
                if (caption == pvNil)
                    break;
                if (caption->FNeedToScroll())
                {
                    caption->Scroll();
                    _playback.scrolling = true;
                    reply.value = true;
                }
            }
            if (_playback.unpaced)
            {
                vpappb->UpdateMarked();
#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
                ++_playbackTest.scrollSteps;
#endif
            }
            break;
        case MM_PLAYBACK_PRESENT_FRAME:
            Pscen()->Enable(fscenTboxes);
            Pscen()->Disable(fscenActrs);
            reply.success = Pscen()->FGotoFrm(Pscen()->Nfrm());
            Pscen()->Enable(fscenActrs);
            break;
        case MM_PLAYBACK_DISPLAY_FRAME:
            MarkViews();
#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
            if (_playbackFrameObserver)
                _playbackFrameObserver(this);
#endif
            Pmcc()->UpdateScrollbars();
            if (FSoundsEnabled())
                mm_frame_sound_queue_play(SoundQueue());
            else
                mm_frame_sound_queue_clear(SoundQueue());
            vpappb->UpdateMarked();
#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
            if (_playbackTest.active)
                _RecordPlaybackTestFrame();
#endif
            break;
        case MM_PLAYBACK_QUERY_SCROLLING:
            for (long index = 0;; ++index)
            {
                PTBOX caption = Pscen()->PtboxFromItbox(index);
                AssertNilOrPo(caption, 0);
                if (caption == pvNil)
                    break;
                if (caption->FNeedToScroll())
                {
                    reply.value = true;
                    break;
                }
            }
            break;
        case MM_PLAYBACK_SET_CLICK_PAUSE:
            view->PauseUntilClick(command.flag);
            break;
        case MM_PLAYBACK_QUERY_SOUND:
            reply.value = mm_frame_sound_queue_playing(SoundQueue(), 0);
            break;
        case MM_PLAYBACK_READ_TIME:
            reply.timestamp = TsCurrent();
            break;
        case MM_PLAYBACK_SET_ALARM:
            reply.success = mm_alarm_playback_schedule(&_runtime.transport, &_playback, started,
                                                       command.value, command.flag, &alarm);
            break;
        case MM_PLAYBACK_READ_POSITION:
            Pscen()->Disable(fscenTboxes);
            reply.position = {static_cast<LegacyLong>(Iscen()), static_cast<LegacyLong>(Cscen()),
                              static_cast<LegacyLong>(Pscen()->Nfrm()), static_cast<LegacyLong>(Pscen()->NfrmLast()),
                              Pscen()->Trans()};
            break;
        case MM_PLAYBACK_SWITCH_SCENE:
            if (_playback.unpaced)
                std::fprintf(stderr, "BATCH_SCENE_LOAD scene=%ld\n", static_cast<long>(command.value));
            reply.success = FSwitchScen(command.value);
            break;
        case MM_PLAYBACK_REPLAY_SCENE:
            AssertPo(Pscen(), 0);
            Pscen()->Disable(fscenTboxes);
            Pscen()->Enable(fscenPauses);
            reply.success = Pscen()->FReplayFrm(fscenPauses | fscenSounds | fscenActrs);
            if (reply.success)
                Pscen()->PlayBkgdSnd();
            break;
        case MM_PLAYBACK_ADVANCE_FRAME:
            if (_playback.unpaced)
                std::fprintf(stderr, "BATCH_FRAME scene=%ld frame=%ld\n", Iscen(), static_cast<long>(command.value));
            reply.success = Pscen()->FGotoFrm(command.value);
            break;
        case MM_PLAYBACK_RENDER_WORLD:
            RenderWorld();
            break;
        case MM_PLAYBACK_FINISHED:
            break;
        }
        if (_playback.unpaced && !reply.success)
        {
#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
            _playbackTest.failed = true;
            _playbackTest.error = "playback_command_failed";
            _playbackTest.failureCommand = static_cast<LegacyLong>(command.kind);
#endif
        }
        AssertDo(mm_playback_complete(&evaluator, &reply), "No playback command to complete");
    }
}

#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
bool Movie::FBeginPlaybackTest()
{
    if (FPlaying() || _playbackTest.active)
        return false;
    _playbackTest = MoviePlaybackTestProgress();
    _playbackTest.active = true;
    _playbackTest.started = TsCurrentSystem();
    _playbackTest.originalVolume = vpsndm->VlmCur();
    _playback.unpaced = true;
    _playback.skippedClickPauses = _playback.skippedTimedPauses = _playback.skippedSoundPauses = 0;
    vpsndm->SetVlm(0); // Keep asset loading/decoding, without audible playback.
    std::fprintf(stderr, "BATCH_START scenes=%ld\n", Cscen());
    if (!Cscen() || !FSwitchScen(0) || !Pscen()->FGotoFrm(Pscen()->NfrmFirst()))
    {
        _playbackTest.failed = true;
        _playbackTest.error = "cannot_prepare_first_scene";
        _FinishPlaybackTest();
        return false;
    }
    std::fprintf(stderr, "BATCH_FRAME scene=0 frame=%ld\n", Pscen()->NfrmFirst());
    Play();
    if (!FPlaying())
    {
        _playbackTest.failed = true;
        _playbackTest.error = "cannot_start_playback";
        _FinishPlaybackTest();
        return false;
    }
    return true;
}
void Movie::_RecordPlaybackTestFrame()
{
    auto &test = _playbackTest;
    if (test.scene != Iscen())
    {
        if (Iscen() != test.scene + 1 || (test.scene >= 0 && test.framesInScene !=
            static_cast<std::uint64_t>(std::int64_t(test.last) - test.first + 1)))
        {
            test.failed = true;
            test.error = "incomplete_scene_coverage";
            return;
        }
        test.scene = static_cast<LegacyLong>(Iscen());
        test.first = static_cast<LegacyLong>(Pscen()->NfrmFirst());
        test.last = static_cast<LegacyLong>(Pscen()->NfrmLast());
        test.framesInScene = 0;
        if (test.last < test.first)
        {
            test.failed = true;
            test.error = "invalid_scene_frame_range";
            return;
        }
        ++test.scenes;
        test.expectedFrames += std::uint64_t(std::int64_t(test.last) - test.first + 1);
        std::fprintf(stderr, "BATCH_SCENE scene=%ld first=%ld last=%ld\n", static_cast<long>(test.scene),
                     static_cast<long>(test.first), static_cast<long>(test.last));
    }
    if (std::int64_t(Pscen()->Nfrm()) != std::int64_t(test.first) + test.framesInScene)
    {
        test.failed = true;
        test.error = "nonsequential_movie_frame";
        return;
    }
    test.frame = static_cast<LegacyLong>(Pscen()->Nfrm());
    ++test.framesInScene;
    ++test.frames;
}
void Movie::_FinishPlaybackTest()
{
    if (FPlaying())
    {
        SetFStopPlaying(true);
        FCmdRender(pvNil);
    }
    _playbackTest.elapsed = TsCurrentSystem() - _playbackTest.started;
    _playbackTest.active = false;
    _playback.unpaced = false;
    vpsndm->StopAll();
    vpsndm->SetVlm(_playbackTest.originalVolume);
}
void Movie::StepPlaybackTest(LegacyLong frameBudget, LegacyUlong milliseconds)
{
    if (!_playbackTest.active)
        return;
    const auto start = TsCurrentSystem();
    const auto initial = _playbackTest.frames;
    do
    {
        ++_playbackTest.steps;
        FCmdRender(pvNil);
        if (vpers && vpers->Cerc())
        {
            _playbackTest.failed = true;
            _playbackTest.error = "playback_error_stack";
        }
        if (_playbackTest.failed || !FPlaying())
        {
            _playbackTest.complete = !_playbackTest.failed && _playbackTest.scenes == Cscen() &&
                _playbackTest.scene + 1 == Cscen() && _playbackTest.frame == _playbackTest.last &&
                _playbackTest.frames == _playbackTest.expectedFrames;
            if (!_playbackTest.complete && !_playbackTest.failed)
            {
                _playbackTest.failed = true;
                _playbackTest.error = "playback_stopped_before_end";
            }
            _FinishPlaybackTest();
            return;
        }
    } while (_playbackTest.frames - initial < static_cast<unsigned>(frameBudget) &&
             TsCurrentSystem() - start < milliseconds);
    _playbackTest.elapsed = TsCurrentSystem() - _playbackTest.started;
}
void Movie::StopPlaybackTest()
{
    if (!_playbackTest.active)
        return;
    _playbackTest.failed = true;
    _playbackTest.error = "cancelled";
    _FinishPlaybackTest();
}
#endif

/***************************************************************************
 *
 * This sets the costume of an actor.
 *
 * Parameters:
 *	ibprt - Id of the body part to set.
 *  ptag - Pointer to the tag of the costume, if fCustom != fTrue.
 *  cmid - The cmid of the costume, if fCustom == fTrue.
 *  fCustom - Is this a custom costume.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FCostumeActr(long ibprt, PTAG ptag, long cmid, tribool fCustom)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    MMTag tag = {}; if (ptag) tag = TagToCore(*ptag); q.tag = ptag ? &tag : nullptr; q.part = ibprt; q.costume = cmid; q.custom = fCustom;
    return mm_movie_edit_actor(MM_MOVIE_EDIT_COSTUME, &q, &services) != 0;
}

/***************************************************************************
 *
 * This inserts a pause into the scene right now.
 *
 * Parameters:
 *	wit - The type of pause to insert, or witNil to clear pauses.
 *  dts - Number of clock ticks to pause.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FPause(WaitReason wit, long dts)
{
    AssertThis(0); AssertPo(Pscen(), 0);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    q.reason = wit; q.delay = dts;
    return mm_movie_edit_scene(MM_MOVIE_EDIT_PAUSE, &q, &services) != 0;
}

static void ReleaseComposeCache(void *object)
{
    mm_resource_cache_release(static_cast<MMResourceCache *>(object));
}

static void ReleaseComposeThumbnail(void *object)
{
    mm_masked_owner_release(static_cast<PMaskedBitmapMBMP>(object));
}

MMMovieComposeServices Movie::_ComposeServices(const MMMovieSceneServices &scenes)
{
    static_assert(kctgMvie==0x4d564945U && kctgActr==0x41435452U && cnoNil==0xffffffffU, "Movie composition ABI");
    MMMovieComposeServices s = {};
    s.context = this;
    s.data = &_data;
    s.scenes = &_scenes;
    s.scene_control = scenes;
    s.allocator = CollectionAllocator();
    s.titles = KauaiChunkOwnerTitleIO();
    s.rollcall = EngineMovieHost::RollCallBinding();
    s.retain_scene = [](void *object) { static_cast<PScene>(object)->AddRef(); };
    s.release_scene = [](void *object) { static_cast<PScene>(object)->Release(); };
    s.retain_cache = [](void *object) { mm_resource_cache_retain(static_cast<MMResourceCache *>(object)); };
    s.release_cache = ReleaseComposeCache;
    s.retain_thumbnail = [](void *object) { mm_masked_owner_retain(static_cast<PMaskedBitmapMBMP>(object)); };
    s.release_thumbnail = ReleaseComposeThumbnail;
#ifdef BUG1929
    s.temporary_before_save=1;
#endif
    s.transition=[](void *p)->MMI32 { return static_cast<PScene>(p)->Trans(); };
    s.decode_thumbnail = [](void *, const MMReadStream *stream) -> void * {
        return ReadMaskedBitmap(stream);
    };
    s.thumbnail=[](void *p)->void* { return static_cast<PScene>(p)->PmbmpThumbnail(); };
    s.sound_issue = MovieSoundIssue;
    s.start_scene=[](void *p)->int { return static_cast<PScene>(p)->FPlayStartEvents(true); };
    s.add_actors=[](void *p)->int { return static_cast<PScene>(p)->FAddActrsToRollCall(); };
    s.remove_actors=[](void *p) { static_cast<PScene>(p)->RemActrsFromRollCall(true); };
    s.actor_tools=[](void *p) { static_cast<PMovie>(p)->Pmcc()->EnableActorTools(); };
    s.text_tools=[](void *p) { static_cast<PMovie>(p)->Pmcc()->EnableTboxTools(); };
    s.set_transition=[](void *p,MMI32 transition) { static_cast<PScene>(p)->SetTransitionCore(TRANS(transition)); };
    s.dirty=[](void *p) { static_cast<PMovie>(p)->SetDirty(); };
    s.scene_nuked=[](void *p) { static_cast<PMovie>(p)->Pmcc()->SceneNuked(); };
    s.invalidate=[](void *p) { static_cast<PMovie>(p)->InvalViewsAndScb(); };
    s.rollcall_changed=[](void *p) { static_cast<PMovie>(p)->Pmcc()->UpdateRollCall(); };
    s.diagnostic=[](void *,int issue) {
        switch(issue) {
        case MM_COMPOSE_MISSING_SCENE: AssertDo(false,"Not enough scene chunks for movie"); break;
        case MM_COMPOSE_BAD_BASE: Assert(false,"Invalid base movie descriptor"); break;
        case MM_COMPOSE_IMPORT_ACTORS: PushErc(ercSocNoImportRollCall); break;
        case MM_COMPOSE_REMOVE_ACTORS: PushErc(ercSocNoNukeRollCall); break;
        case MM_COMPOSE_MISSING_THUMBNAIL: Bug("Scene doesn't have a thumbnail"); break;
        case MM_COMPOSE_SCENE_ENUM: Bug("Can't guarantee validity of Movie's Scene children"); break;
        case MM_COMPOSE_SCENE_ORDER: Assert(false, "Found duplicate ChildChunkID in scene children"); break;
        case MM_COMPOSE_MISSING_COPY_ROOT: Bug("chunk not found"); break;
        }
    };
#ifdef DEBUG
    s.validate_children = 1;
#endif
    return s;
}


#ifdef DEBUG
/******************************************************************************
    MarkMem
        Marks memory used by the CompositeMovie

************************************************************ PETED ***********/
void CompositeMovie::MarkMem(void)
{
    for (MMU32 i = 0; i < movie_count; ++i)
    {
        MMComposeMovie movie;
        mm_composite_movie(this, i, &movie);
        mm_resource_cache_mark(static_cast<MMResourceCache *>(movie.resources));
    }
    for (MMU32 i = 0; i < scene_count; ++i)
    {
        MMComposeScene scene;
        mm_composite_scene(this, i, &scene);
        MarkMaskedBitmap(static_cast<PMaskedBitmapMBMP>(scene.thumbnail));
    }
    MarkPv(rows.buffers[0].data);
    MarkPv(rows.buffers[1].data);
}
#endif // DEBUG

/******************************************************************************
    FAddToCmvi
        Adds the movie and its scene descriptors to a composition.
        The caller can rearrange scenes and add other movies before applying it.

    Arguments:
        PCompositeMovie pcmvi     --  the CompositeMovie to add the movie to
        long iscendIns  --  the point at which to start inserting scenes

    Returns: fTrue if it was successful, fFalse otherwise

************************************************************ PETED ***********/
bool Movie::FAddToCmvi(PCompositeMovie pcmvi, long *piscendIns)
{
    AssertThis(0); AssertVarMem(pcmvi); AssertVarMem(piscendIns);
    MMI32 insertion = *piscendIns;
    SceneHost host(this);
    const auto services = _ComposeServices(host.scenes);
    bool ok = mm_movie_compose_add(pcmvi, &insertion, &services) != 0;
    *piscendIns = insertion;
    return ok;
}

/******************************************************************************
    FSetCmvi
        Rebuilds the movie based on the given CompositeMovie.  Any scenes
        marked for deletion are disowned by their Movie chunk.  Any scenes that
        refer to a movie file other than this Movie's auto save file are
        copied into this Movie's auto save file.  Scene chunks are given new
        CHIDs reflecting their new position within the movie.  The non-nuked
        scenes must appear in the composition in the order that they appear in the
        movie; other than that, there is no restriction on the order of the
        scenes (ie, nuked scenes can appear anywhere in the composition, even though
        currently the only client of this API keeps the nuked scenes at the
        end).

    Arguments:
        PCompositeMovie pcmvi -- the CompositeMovie that describes the new movie structure

    Returns: fTrue if it could accomplish all of the above, fFalse otherwise

************************************************************ PETED ***********/
bool Movie::FSetCmvi(PCompositeMovie pcmvi)
{
    AssertThis(0);
    AssertVarMem(pcmvi);
    SceneHost host(this);
    const auto services = _ComposeServices(host.scenes);
    return mm_movie_compose_apply(pcmvi, &services) != 0;
}

/******************************************************************************
    _FAddMvieToRollCall
        Updates roll call (including remapping arids for the actors found in
        the new movie) for a given Movie that's just been copied into this
        movie's file.

    Arguments:
        ChunkNumber cno       -- the ChunkNumber of the copied movie
        long aridMin  -- the new base arid for this movie's actors

    Returns: fTrue if it succeeds, fFalse otherwise

************************************************************ PETED ***********/
bool Movie::_FAddMvieToRollCall(ChunkNumber cno, long aridMin)
{
    AssertThis(0);
    SceneHost host(this);
    const auto services = _ComposeServices(host.scenes);
    return mm_movie_compose_merge(cno,aridMin,&services)!=0;
}

/******************************************************************************
    EmptyCmvi
        Releases the retained thumbnails, resources and descriptor storage.

************************************************************ PETED ***********/
void CompositeMovie::Empty(void)
{
    mm_composite_empty(this, ReleaseComposeCache, ReleaseComposeThumbnail);
}

/***************************************************************************
 *
 * This sets the transition type for the current scene.
 *
 * Parameters:
 *	trans - The transition type.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 **************************************************************************/
bool Movie::FSetTransition(TRANS trans)
{
    AssertThis(0); AssertPo(Pscen(), 0); AssertIn(trans, 0, transLim);
    const auto services = _EditServices();
    MMMovieEditRequest q = {};
    q.transition = trans;
    return mm_movie_edit_scene(MM_MOVIE_EDIT_TRANSITION, &q, &services) != 0;
}

bool Movie::_FPasteActorClipboard(const MMActorClipboard &clipboard)
{
    AssertThis(0);
    AssertPo(Pscen(), 0);
    SaveHost host(this);
    const auto save = _SaveServices(&host);
    auto scene = Pscen()->_ContentServices();
    scene.working_save = &save;
    auto edit = _EditServices();
    edit.paste_scene = &scene;
    MMActorClipboardServices services = {};
    services.movie_edit = &edit;
    return mm_actor_clipboard_paste(&clipboard, this, &edit.actors, &services) != 0;
}

/***************************************************************************
 *
 * This invalidates all the views on the movie.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::InvalViews(void)
{
    _RefreshViews(MM_MOVIE_REFRESH_VIEWS);
}

/***************************************************************************
 *
 * This invalidates scrollbars and all the views on the movie.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::InvalViewsAndScb(void)
{
    _RefreshViews(MM_MOVIE_REFRESH_SCROLLBARS);
}

void Movie::RenderWorld()
{
    auto scene = Pscen();
    Pbwld()->Render(MovieSession(), scene ? scene->PlaybackFrame() : nullptr);
}

/***************************************************************************
 *
 * This updates all the views on the movie, updates will happen
 * asap.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::MarkViews(void)
{
    _RefreshViews(MM_MOVIE_REFRESH_RENDERED);
}

void Movie::_RefreshViews(MMMovieViewRefresh refresh)
{
    AssertThis(0);

    struct RefreshHost : DocumentStorageHost
    {
        PMovie movie;
        explicit RefreshHost(PMovie movie) : DocumentStorageHost(nullptr), movie(movie) {}
    } host(this);
    const MMMovieViewRefreshServices services{&host, [](void *context, MMMovieViewRefreshEffect effect,
                                                      MMMovieViewRefreshRequest *request) {
        auto &h = *static_cast<RefreshHost *>(context);
        return h.Guard([&] {
            auto view = static_cast<PDocumentDisplayGraphicsObject>(request->view);
            switch (effect)
            {
            case MM_MOVIE_REFRESH_UPDATE_SCROLLBARS:
                h.movie->Pmcc()->UpdateScrollbars();
                break;
            case MM_MOVIE_REFRESH_RENDER_WORLD:
                h.movie->RenderWorld();
                break;
            case MM_MOVIE_REFRESH_CAPTURE_DEBUG:

#ifdef DEBUG
                if (h.movie->FWriteBmps())
                {
                    Filename fni;
                    String stn;
                    if (stn.FFormatSz(PszLit("cel%04d.dib"), h.movie->_lwBmp++) && fni.FBuildFromPath(&stn) &&
                        !h.movie->Pbwld()->FWriteBmp(&fni))
                        h.movie->SetFWriteBmps(fFalse);
                }
#endif // DEBUG
                break;
            case MM_MOVIE_REFRESH_ACTIVE_VIEW:
                request->active = h.movie->PddgActive();
                break;
            case MM_MOVIE_REFRESH_INVALIDATE:
                AssertPo(view, 0);
                view->InvalRc(nullptr, request->damage_mode);
                break;
            case MM_MOVIE_REFRESH_MARK_RENDERED:
                AssertPo(view, 0);
                h.movie->Pbwld()->MarkRenderedRegn(view, 0, 0);
                break;
            }
            return 1;
        });
    }};
    mm_movie_refresh_views(&_viewList, refresh, &services);
    host.Rethrow();
}

/***************************************************************************
 *
 * This returns the current name of the movie.
 *
 * Parameters:
 *	pstnTitle - An stn to copy the name into.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::GetName(PString pstnTitle)
{
    AssertThis(0);
    AssertPo(pstnTitle, 0);

    const auto &title = _data.title;
    pstnTitle->SetRgch(const_cast<achar *>(static_cast<const achar *>(mm_movie_title_text(&title))), title.count);
}

/******************************************************************************
    ResetTitle
        Resets the movie title to whatever it's normal default would be (either
        from the filename or from the MovieClientCallbacks string table).
************************************************************ PETED ***********/
void Movie::ResetTitle(void)
{
    AssertThis(0);

    Filename fni;

    mm_movie_title_set(&_data.title, nullptr, 0);
    _SetTitle(FGetFni(&fni) ? &fni : pvNil);
}

/***************************************************************************
 *
 * Updates the external action menu.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::BuildActionMenu()
{
    AssertThis(0);
    long arid = aridNil;

    if (pvNil != _scenes.open && pvNil != Pscen()->PactrSelected())
    {
        arid = Pscen()->PactrSelected()->Arid();
    }
    Pmcc()->ActorSelected(arid);
    Pmcc()->UpdateAction();
}

static_assert(static_cast<int>(transCut) == MM_GRAPHICS_MOVIE_CUT &&
              static_cast<int>(transFadeToBlack) == MM_GRAPHICS_MOVIE_FADE_BLACK &&
              static_cast<int>(transFadeToWhite) == MM_GRAPHICS_MOVIE_FADE_WHITE &&
              static_cast<int>(transDissolve) == MM_GRAPHICS_MOVIE_DISSOLVE &&
              static_cast<int>(transBlack) == MM_GRAPHICS_MOVIE_BLACK, "Authored movie transition values");

/***************************************************************************
 *
 * Does a transition.  Note that the rectangles should be the exact size
 * of the rendered area in order to get pushing, dissolve, etc to look perfect.
 *
 * Note: A cool fun number fact.  If you take a number from 1 - (klwPrime - 1),
 * multiply by klwPrimeRoot and modulo the result by klwPrime, you will get
 * a sequence of numbers which hits every number 1->(klwPrime-1) w/o repeating
 * until every number is hit.  This fact is used to create the dissolve effect.
 *
 * Parameters:
 *	pgnvDst - The destination GraphicsEnvironment.
 *	pgnvSrc - The source GraphicsEnvironment.
 *	prcDst - The clipping rectangle in the destination.
 *	prcSrc - The clipping rectangle in the source.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::DoTrans(PGraphicsEnvironment pgnvDst, PGraphicsEnvironment pgnvSrc, RC *prcDst, RC *prcSrc)
{
    AssertThis(0);
    AssertPo(pgnvDst, 0);
    AssertPo(pgnvSrc, 0);
    AssertVarMem(prcDst);
    AssertVarMem(prcSrc);

    PDynamicArray pglclrSystem = GraphicsPort::PglclrGetPalette();
    const auto background = Pscen() ? Pscen()->Pbkgd() : nullptr;
    if (background && pglclrSystem && pglclrSystem->IvMac())
    {
        static_assert(sizeof(Color) == 4, "Transition palettes use BGRX");
        AssertDo(mm_background_overlay_palette(mm_background_owner_resource(background),
                                               static_cast<unsigned char *>(pglclrSystem->QvGet(0)),
                                               pglclrSystem->IvMac()),
                 "Background palette too large");
    }

    struct TransitionHost
    {
        PGraphicsEnvironment dst, src;
        RC *dstRect, *srcRect;
        PDynamicArray palette;
        std::exception_ptr failure;
    } host{pgnvDst, pgnvSrc, prcDst, prcSrc, pglclrSystem, {}};
    const int result = mm_graphics_movie_transition_indexed(
        static_cast<MMI32>(_playback.transition), _playback.unpaced || CurrentStudioPreferences().cutTransitions, &host,
        [](void *p, MMGraphicsMovieIndexedOperation op, const MMGraphicsMovieTransition *effect) -> int {
            auto &h = *static_cast<TransitionHost *>(p);
            try
            {
                switch (op)
                {
                case MM_MOVIE_TRANSITION_FILL_BLACK: h.dst->FillRc(h.dstRect, kacrBlack); break;
                case MM_MOVIE_TRANSITION_SET_PALETTE: GraphicsPort::SetActiveColors(h.palette, fpalIdentity); break;
                case MM_MOVIE_TRANSITION_COPY: h.dst->CopyPixels(h.src, h.srcRect, h.dstRect); break;
                case MM_MOVIE_TRANSITION_DISSOLVE:
                    const auto shade = static_cast<byte>(effect->fill);
                    const auto fill = effect->fill < 0 ? kacrClear : AbstractColor(shade, shade, shade);
                    h.dst->Dissolve(0, 0, fill, h.src, h.srcRect, h.dstRect, effect->dissolve_phase_ms, h.palette);
                    break;
                }
                return 0;
            }
            catch (...) { h.failure = std::current_exception(); return -1; }
        });
    if (!result)
        Bug("bad trans");

    ReleasePpo(&pglclrSystem);
    if (host.failure)
        std::rethrow_exception(host.failure);

    _playback.transition = transNil;
}

static long QueryMovieObject(PScene scene, bool actor, bool location, long id)
{
    struct QueryHost : DocumentStorageHost
    {
        PScene scene;
        explicit QueryHost(PScene scene) : DocumentStorageHost(nullptr), scene(scene) {}
    } host(scene);
    const MMMovieObjectQueryServices services{&host, [](void *context, MMMovieObjectQueryEffect effect,
                                                      MMMovieObjectQueryRequest *request) {
        auto &h = *static_cast<QueryHost *>(context);
        return h.Guard([&] {
            switch (effect)
            {
            case MM_MOVIE_QUERY_FIND_ACTOR:
                request->object = h.scene->PactrFromArid(request->id);
                break;
            case MM_MOVIE_QUERY_FIND_TEXT:
                request->object = h.scene->PtboxFromItbox(request->id);
                break;
            case MM_MOVIE_QUERY_ACTOR_GEOMETRY: {
                auto actor = static_cast<PActor>(request->object);
                AssertPo(actor, 0);
                if (!actor->FIsInView())
                    return 0;
                LegacyLong x, y;
                RC bounds;
                actor->GetCenter(&x, &y);
                actor->GetRcBounds(&bounds);
                request->x = x;
                request->y = y;
                request->bounds = {bounds.xpLeft, bounds.ypTop, bounds.xpRight, bounds.ypBottom};
                break;
            }
            case MM_MOVIE_QUERY_PICK_ACTOR: {
                long part;
                request->picked = h.scene->PactrFromPt(request->x, request->y, &part);
                break;
            }
            case MM_MOVIE_QUERY_TEXT_ORIGIN: {
                auto text = static_cast<PTBOX>(request->object);
                AssertPo(text, 0);
                if (!text->FIsVisible())
                    return 0;
                RC bounds;
                text->GetRc(&bounds);
                request->x = bounds.xpLeft;
                request->y = bounds.ypTop;
                break;
            }
            }
            return 1;
        });
    }};
    if (scene)
        AssertPo(scene, 0);
    const MMU32 ticks = scene && actor && location ? TsCurrentSystem() : 0;
    MMI32 result;
    mm_movie_query_object(actor, location, id, ticks, scene ? &services : nullptr, &result);
    host.Rethrow();
    return result;
}

/***************************************************************************
 *
 * Used to query if an actor or tbox exists.
 *
 * Parameters:
 *	lwType - 1 if searching for an actor, else 0.
 *  lwId - Arid or Itbox to search for.
 *
 * Returns:
 *  1 if exists, else 0.
 *
 **************************************************************************/
long Movie::LwQueryExists(long lwType, long lwId)
{
    AssertThis(0);
    AssertIn(lwType, 0, 2);
    return QueryMovieObject(Pscen(), lwType == 1, false, lwId);
}

/***************************************************************************
 *
 * Used to query where an actor or tbox exists.
 *
 * Parameters:
 *	lwType - 1 if searching for an actor, else 0.
 *  lwId - Arid or Itbox to search for.
 *
 * Returns:
 *  -1 if nonexistent or non-visible, else x in high word, y in low word.
 *
 **************************************************************************/
long Movie::LwQueryLocation(long lwType, long lwId)
{
    AssertThis(0);
    AssertIn(lwType, 0, 2);
    return QueryMovieObject(Pscen(), lwType == 1, true, lwId);
}

/***************************************************************************
 *
 * Used to set the position within the movie.
 *
 * Parameters:
 *	lwScene - Scene to go to.
 *  lwFrame - Frame to go to.
 *
 * Returns:
 *  0 if successful, else -1.
 *
 **************************************************************************/
long Movie::LwSetMoviePos(long lwScene, long lwFrame)
{
    AssertThis(0);

    if (!FSwitchScen(lwScene))
    {
        return (-1);
    }

    if (!Pscen()->FGotoFrm(lwFrame))
    {
        return (-1);
    }

    InvalViewsAndScb();

    return (0);
}

/***************************************************************************
 *
 * Unused user sounds in this movie?
 *
 * Parms:
 *     bool pfHaveValid -- bool to take whether any of the unused sounds were
 *                         actually usable
 **************************************************************************/

bool Movie::FUnusedSndsUser(bool *pfHaveValid)
{
    AssertThis(0); AssertNilOrVarMem(pfHaveValid); const auto services=SoundServices(); int valid=0;
    bool unused=mm_movie_sound_unused(pfHaveValid?&valid:nullptr,&services)!=0;
    if (pfHaveValid) *pfHaveValid=valid!=0; return unused;
}

/***************************************************************************
 *
 * Used to set the title of the movie, based on a file name.
 *
 * Parameters:
 *  pfni - File name.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void Movie::_SetTitle(PFilename filename)
{
    struct Host { PMovie movie; PFilename filename; } host = {this, filename};
    const MMMovieTitleServices services = {&host,
        [](void *c, MMMovieTitle *title) {
            String value; static_cast<Host *>(c)->filename->GetLeaf(&value);
            AssertDo(mm_movie_title_set(title, value.Prgch(), value.Cch()), "bad leaf title");
        },
        [](void *c, MMMovieTitle *title) {
            String value; static_cast<Host *>(c)->movie->Pmcc()->GetStn(idsEngineDefaultTitle, &value);
            AssertDo(mm_movie_title_set(title, value.Prgch(), value.Cch()), "bad default title");
        },
        [](void *c, MMMovieTitle *title) {
            String value; value.SetRgch(const_cast<achar *>(static_cast<const achar *>(mm_movie_title_text(title))), title->count);
            static_cast<Host *>(c)->movie->Pmcc()->UpdateTitle(&value);
            AssertDo(mm_movie_title_set(title, value.Prgch(), value.Cch()), "bad notified title");
        }};
    mm_movie_title_choose(&_data.title, filename != nullptr, &services);
}

//
//
//
//  BEGIN MovieView GOODIES
//
//
//

BEGIN_CMD_MAP(MovieView, DocumentDisplayGraphicsObject)
ON_CID_GEN(cidCopyRoute, &MovieView::FCmdClip, pvNil)
ON_CID_GEN(cidCutTool, &MovieView::FCmdClip, pvNil)
ON_CID_GEN(cidShiftCut, &MovieView::FCmdClip, pvNil)
ON_CID_GEN(cidCopyTool, &MovieView::FCmdClip, pvNil)
ON_CID_GEN(cidShiftCopy, &MovieView::FCmdClip, pvNil)
ON_CID_GEN(cidPasteTool, &MovieView::FCmdClip, pvNil)
ON_CID_GEN(cidClose, pvNil, pvNil)
ON_CID_GEN(cidSave, &MovieView::FCmdSave, pvNil)
ON_CID_GEN(cidSaveAs, &MovieView::FCmdSave, pvNil)
ON_CID_GEN(cidSaveCopy, &MovieView::FCmdSave, pvNil)
ON_CID_GEN(cidIdle, &MovieView::FCmdIdle, pvNil)
ON_CID_GEN(cidRollOff, &MovieView::FCmdRollOff, pvNil)
ON_CID_GEN(cidKey, &MovieView::FCmdKeyCore, pvNil)
END_CMD_MAP_NIL()

RTCLASS(MovieView)

#ifdef KAUAI_SDL3
static void ReleaseMovieFramePort(void *value) noexcept
{
    auto port = static_cast<PGraphicsPort>(value);
    ReleasePpo(&port);
}
#endif

/****************************************************
 *
 * Destructor for movie view objects
 *
 ****************************************************/
MovieView::~MovieView(void)
{
    const auto undo = ActorMoveGroupUndo::DragUndoServices(nullptr);
    const auto actors = Actor::_OwnerServices();
    const MMMovieViewReleaseServices services{
#ifdef KAUAI_SDL3
        ReleaseMovieFramePort,
#else
        nullptr,
#endif
        mm_tag_local_cache_services(),
        &undo, &actors};
    mm_movie_view_dispose(&_viewState, &services);
}

/***************************************************************************
 *
 * Create a new mvu.
 *
 * Parameters:
 *	pmvie - Pointer to the creating movie.
 *  pgcb - Pointer to the creation block describing placement, etc.
 *	dxp - Width of the rendered area.
 *	dyp - Height of the rendered area.
 *
 * Returns:
 *  A pointer to the view, otw pvNil on failure
 *
 ***************************************************************************/
MovieView *MovieView::PmvuNew(PMovie pmvie, PGraphicsObjectBlock pgcb, long dxp, long dyp)
{
    AssertPo(pmvie, 0);
    AssertVarMem(pgcb);
    long dimensions[] = {dxp, dyp};
    return static_cast<PMovieView>(_PddgFinishCreate(
        NewObj MovieView(pmvie, pgcb),
        [](PDocumentDisplayGraphicsObject owner, void *context) {
            auto view = static_cast<PMovieView>(owner);
            auto size = static_cast<const long *>(context);
            mm_movie_view_init(&view->_viewState, size[0], size[1]);
        },
        dimensions));
}

/***************************************************************************
 *
 * Set the tool type
 *
 * Parameters:
 *	tool - The new tool to use.
 *
 * Returns:
 *  None.
 *
 ***************************************************************************/
void MovieView::SetTool(long tool)
{
    AssertThis(0);
    AssertPo(Pmvie(), 0);
    AssertNilOrPo(Pmvie()->Pscen(), 0);

    struct ToolHost : DocumentStorageHost
    {
        PMovieView view;
        explicit ToolHost(PMovieView view) : DocumentStorageHost(nullptr), view(view) {}

        static int Call(void *context, MMMovieToolOperation operation, MMMovieToolRequest *request)
        {
            auto &host = *static_cast<ToolHost *>(context);
            auto view = host.view;
            auto scene = static_cast<PScene>(request->scene);
            auto actor = static_cast<PActor>(request->actor);
            auto box = static_cast<PTBOX>(request->text);
            return host.Guard([&] {
                switch (operation)
                {
                case MM_MOVIE_TOOL_FIND_SCENE:
                    request->scene = view->Pmvie()->Pscen();
                    break;
                case MM_MOVIE_TOOL_READ_SELECTION:
                    AssertNilOrPo(scene->PactrSelected(), 0);
                    AssertNilOrPo(scene->PtboxSelected(), 0);
                    request->actor = scene->PactrSelected();
                    request->text = scene->PtboxSelected();
                    break;
                case MM_MOVIE_TOOL_READ_TEMPLATE:
                    request->actor_template = actor->Ptmpl();
                    break;
                case MM_MOVIE_TOOL_MISSING_TEMPLATE:
                    Assert(false, "missing tool template");
                    break;
                case MM_MOVIE_TOOL_UNKNOWN:
                    Bug("Unknown tool type");
                    break;
                case MM_MOVIE_TOOL_END_TIMING:
                    view->Pmvie()->Pmcc()->EndSoonerLater();
                    break;
                case MM_MOVIE_TOOL_RESTORE_TIMING:
                    return int(mm_actor_owner_freeze_time(&actor->_owner, 0));
                case MM_MOVIE_TOOL_HIGHLIGHT:
                    actor->Hilite();
                    break;
                case MM_MOVIE_TOOL_INVALIDATE:
                    view->Pmvie()->InvalViewsAndScb();
                    break;
                case MM_MOVIE_TOOL_RESELECT_ACTOR:
                    scene->SelectActr(actor);
                    break;
                case MM_MOVIE_TOOL_RESELECT_TEXT:
                    scene->SelectTbox(box);
                    break;
                case MM_MOVIE_TOOL_SET_TEXT_FORMAT:
                    switch (request->tool)
                    {
                    case toolTboxPaintText: return int(box->FSetAcrText(view->AcrPaint()));
                    case toolTboxFont: return int(box->FSetOnnText(view->OnnTextCur()));
                    case toolTboxSize: return int(box->FSetDypFontText(view->DypFontTextCur()));
                    case toolTboxStyle: return int(box->FSetStyleText(view->GrfontStyleTextCur()));
                    }
                    break;
                case MM_MOVIE_TOOL_TEXT_SOUND:
                    box->Pscen()->Pmvie()->Pmcc()->PlayUISound(request->tool);
                    break;
                }
                return 1;
            });
        }
    };

    ToolHost host(this);
    const MMMovieToolServices services{&host, ToolHost::Call};
    mm_movie_view_set_tool(&_viewState, tool, &services);
    host.Rethrow();
}

void MovieView::SetTagTool(PTAG tag)
{
    AssertThis(0);
    AssertNilOrVarMem(tag);
    const auto tags = mm_tag_local_cache_services();
    if (tag && tag->sid != ksidInvalid)
    {
        Assert(tag->sid >= 0, "Invalid sid");
        if (tag->sid == ksidUseCrf)
            AssertVarMem(tag->cache);
        const auto value = TagToCore(*tag);
        mm_movie_view_set_tool_tag(&_viewState, &value, tags);
    }
    else
        mm_movie_view_set_tool_tag(&_viewState, nullptr, tags);
}

#ifdef KAUAI_SDL3
static RC MovieFrameRect(const MMPixelRect &bounds)
{
    return RC(bounds.left, bounds.top, bounds.right, bounds.bottom);
}

PGraphicsPort MovieView::PgptSuperSizeFrame(bool redraw, bool indexed)
{
    const auto scale = Pmvie()->Pbwld()->RenderScale();
    struct FrameHost : DocumentStorageHost
    {
        PMovieView view;
        explicit FrameHost(PMovieView view) : DocumentStorageHost(nullptr), view(view) {}
    } host(this);
    const MMMovieViewFrameServices services{
        &host,
        [](void *context, MMPixelRect *out) {
            auto &h = *static_cast<FrameHost *>(context);
            return h.Guard([&] {
                RC native;
                h.view->GetRc(&native, cooLocal);
                *out = {native.xpLeft, native.ypTop, native.xpRight, native.ypBottom};
                return 1;
            });
        },
        [](void *context, const MMPixelRect *bounds, int depth, void **out) {
            auto &h = *static_cast<FrameHost *>(context);
            return h.Guard([&] {
                auto high = MovieFrameRect(*bounds);
                const auto port = GraphicsPort::PgptNewOffscreen(&high, depth);
                if (!port)
                    PushErc(ercGfxCantDraw);
                *out = port;
                return int(port != nullptr);
            });
        },
        ReleaseMovieFramePort,
        [](void *context, void *port, const MMPixelRect *bounds) {
            auto &h = *static_cast<FrameHost *>(context);
            return h.Guard([&] {
                auto high = MovieFrameRect(*bounds);
                h.view->DrawTree(static_cast<PGraphicsPort>(port), &high, nullptr, fgobNoVis);
                return 1;
            });
        },
        [](void *context, void *indexedPort, void *rgbPort, const MMPixelRect *bounds) {
            auto &h = *static_cast<FrameHost *>(context);
            return h.Guard([&] {
                auto high = MovieFrameRect(*bounds);
                GraphicsEnvironment source(static_cast<PGraphicsPort>(indexedPort));
                GraphicsEnvironment color(static_cast<PGraphicsPort>(rgbPort));
                color.CopyPixels(&source, &high, &high);
                return 1;
            });
        }};
    void *port;
    mm_movie_view_cached_frame(&_viewState.frame_cache, scale, redraw, indexed, &services, &port);
    host.Rethrow();
    return static_cast<PGraphicsPort>(port);
}

bool MovieView::FDrawSubtree(PGraphicsEnvironment pgnv, RC *prcClip, ulong grfgob)
{
    auto imagePort = PgptSuperSizeFrame(!(grfgob & fgobUseCache), pgnv->Pgpt()->CbitPixel() == 8);
    if (!imagePort)
        return false;
    GraphicsEnvironment image(imagePort);
    RC native;
    GetRc(&native, cooLocal);
    RC source = *prcClip;
    auto scaled = MovieFrameRect(_viewState.frame_cache.bounds);
    source.Map(&native, &scaled);
    pgnv->CopyPixels(&image, &source, prcClip);
    return true;
}
#endif

/***************************************************************************
 *
 * Draw this view.
 *
 * Parameters:
 *	pgnv - The environment to write to.
 *  prcClip - The clipping rectangle.
 *
 * Returns:
 *  None.
 *
 ***************************************************************************/
void MovieView::Draw(PGraphicsEnvironment pgnv, RC *prcClip)
{
    AssertThis(0);
    AssertPo(pgnv, 0);
    AssertVarMem(prcClip);

    struct DrawHost : DocumentStorageHost
    {
        PMovie movie;
        PGraphicsEnvironment graphics;
        DrawHost(PMovie movie, PGraphicsEnvironment graphics)
            : DocumentStorageHost(nullptr), movie(movie), graphics(graphics) {}
    } host(Pmvie(), pgnv);

    const MMMovieViewDrawServices services{&host, [](void *context, MMMovieViewDrawOperation operation,
                                                   MMMovieViewDrawRequest *request) {
        auto &h = *static_cast<DrawHost *>(context);
        return h.Guard([&] {
            const auto &bounds = request->bounds;
            RC rc(bounds.left, bounds.top, bounds.right, bounds.bottom);
            switch (operation)
            {
            case MM_MOVIE_DRAW_FILL_MARGIN:
                h.graphics->FillRc(&rc, kacrWhite);
                break;
            case MM_MOVIE_DRAW_FILL_EMPTY:
                h.graphics->FillRc(&rc, kacrBlack);
                break;
            case MM_MOVIE_DRAW_HAS_SCENE:
                return int(h.movie->Pscen() != nullptr);
            case MM_MOVIE_DRAW_RENDER_WORLD:
                h.movie->RenderWorld();
                break;
            case MM_MOVIE_DRAW_BLIT_WORLD:
                h.movie->Pbwld()->Draw(h.graphics, &rc, 0, 0);
                break;
            case MM_MOVIE_DRAW_TEXT_FRAME:
                h.graphics->FrameRcApt(&rc, &vaptLtGray, kacrBlack, kacrWhite);
                break;
            case MM_MOVIE_DRAW_READ_POSE:
            {
                const auto scene = h.movie->Pscen();
                const auto actor = scene ? scene->PactrSelected() : nullptr;
                const auto body = actor ? actor->Pbody() : nullptr;
                if (!body)
                    return 0;
                // The live transform tracks movement before the route is committed.
                request->pose = mm_body_origin(&mm_body_owner_state(body)->shape);
                break;
            }
            case MM_MOVIE_DRAW_POSE_LABEL:
            {
                String label;
                const auto &pose = request->pose;
                label.FFormatSz(PszLit("X=%d Y=%d Z=%d"), static_cast<int>(pose.dxr), static_cast<int>(pose.dyr),
                                static_cast<int>(pose.dzr));
                h.graphics->DrawStn(&label, request->x, request->y, kacrBlack, kacrWhite);
                break;
            }
            }
            return 1;
        });
    }};
    const MMPixelRect clip{prcClip->xpLeft, prcClip->ypTop, prcClip->xpRight, prcClip->ypBottom};
    mm_movie_view_draw(&_viewState, &clip, _fShowPoseReadout, &services);
    host.Rethrow();
}

/***************************************************************************
 *
 * Warps the cursor to the center of this gob and anchors the next sample there.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *	None.
 *
 **************************************************************************/
void MovieView::WarpCursToCenter(void)
{
    AssertThis(0);

    mm_movie_view_center_pointer(&_viewState);
    vpappb->PositionCurs(this, _viewState.pointer.x, _viewState.pointer.y);
}

/***************************************************************************
 *
 * Warps the cursor to the center of the given actor.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *	None.
 *
 **************************************************************************/
void MovieView::WarpCursToActor(PActor pactr)
{
    AssertThis(0);
    AssertPo(pactr, 0);

    PT pt;

    pactr->GetCenter(&pt.xp, &pt.yp);
    vpappb->PositionCurs(this, pt.xp, pt.yp);
}

/***************************************************************************
 *
 * Call this function when you have the cursor hidden and you want to
 * "reset" its position after using the mouse position to adjust an actor.
 * It updates the pointer anchor and recenters the cursor near the edge. The
 * actor doesn't seem to hit an invisible "wall" just because the (hidden)
 * cursor has hit the edge of the screen.
 *
 * Parameters:
 *	(xp, yp): current cursor position
 *
 * Returns:
 *	None.
 *
 **************************************************************************/
void MovieView::AdjustCursor(long xp, long yp)
{
    AssertThis(0);

    RC rc;

    GetRc(&rc, cooLocal);
    const MMPixelRect bounds{rc.xpLeft, rc.ypTop, rc.xpRight, rc.ypBottom};
    if (mm_movie_view_adjust_pointer(&_viewState, xp, yp, &bounds))
        vpappb->PositionCurs(this, _viewState.pointer.x, _viewState.pointer.y);
}

bool MovieView::_fShowPoseReadout = fFalse;

static void SetMovieKeyRepeat(bool slow)
{
#if defined(KAUAI_SDL3)
    const MMMovieKeyRepeatServices services{
        nullptr, [](void *, int enabled) { vpappb->SetSlowKeyRepeat(enabled != 0); }, nullptr, nullptr, 0, 0};
    mm_movie_key_repeat_set(nullptr, slow, slow && CurrentStudioPreferences().normalKeyRepeat, &services);
#elif defined(WIN)
    static MMMovieKeyRepeat repeat;
    const MMMovieKeyRepeatServices services{
        nullptr, nullptr,
        [](void *, MMMovieKeyRepeatSetting setting, MMU32 *value) -> int {
            UINT current;
            const UINT action = setting == MM_MOVIE_KEY_REPEAT_DELAY ? SPI_GETKEYBOARDDELAY : SPI_GETKEYBOARDSPEED;
            if (!SystemParametersInfo(action, 0, &current, fFalse))
                return 0;
            *value = current;
            return 1;
        },
        [](void *, MMMovieKeyRepeatSetting setting, MMU32 value) -> int {
            const UINT action = setting == MM_MOVIE_KEY_REPEAT_DELAY ? SPI_SETKEYBOARDDELAY : SPI_SETKEYBOARDSPEED;
            return SystemParametersInfo(action, value, pvNil, fFalse) != 0;
        },
        klwMax, 0};
    if (!mm_movie_key_repeat_set(&repeat, slow, slow && CurrentStudioPreferences().normalKeyRepeat, &services))
        Bug("could not change keyboard repeat settings");
#else
    (void)slow;
#endif
}

/***************************************************************************
 *
 * Slows down keyboard auto-repeat as much as possible.  Saves user's
 * previous setting so it can be restored in RestoreKeyboardRepeat.
 *
 * Parameters:
 *  none
 *
 * Returns
 *  none
 *
 **************************************************************************/
void MovieView::SlowKeyboardRepeat(void)
{
    SetMovieKeyRepeat(true);
}

/***************************************************************************
 *
 * Restores the keyboard auto-repeat to the user's previous setting.
 *
 * Parameters:
 *  none
 *
 * Returns
 *  none
 *
 **************************************************************************/
void MovieView::RestoreKeyboardRepeat(void)
{
    SetMovieKeyRepeat(false);
}

struct MovieView::TrackHost : DocumentStorageHost
{
    MovieView *view;
    PCMD_MOUSE command;
    const MMMovieTrackServices services{this, Call};

    explicit TrackHost(MovieView *view, PCMD_MOUSE command = nullptr)
        : DocumentStorageHost(nullptr), view(view), command(command) {}

    static int Call(void *context, MMMovieTrackOperation operation)
    {
        auto &host = *static_cast<TrackHost *>(context);
        auto view = host.view;
        return host.Guard([&] {
            switch (operation)
            {
            case MM_MOVIE_TRACK_EXPECT_FREE:
                Assert(vpcex->PgobTracking() == pvNil, "mouse already being tracked!");
                break;
            case MM_MOVIE_TRACK_EXPECT_SELF:
                Assert(vpcex->PgobTracking() == view, "not tracking mouse!");
                break;
            case MM_MOVIE_TRACK_CAPTURE:
                vpcex->TrackMouse(view);
                break;
            case MM_MOVIE_TRACK_CONFINE:
                // Placement captures with the button up. Keep clicks inside the view.
                vpappb->ConfineCurs(view);
                break;
            case MM_MOVIE_TRACK_SAMPLE_CLOCK:
                view->_viewState.pointer.last_sample = TsCurrent();
                break;
            case MM_MOVIE_TRACK_SLOW_KEYS:
                SlowKeyboardRepeat();
                break;
            case MM_MOVIE_TRACK_DOWN:
                return view->_MouseDown(host.command, host.services);
            case MM_MOVIE_TRACK_DRAG:
                return view->_MouseDrag(host.command);
            case MM_MOVIE_TRACK_UP:
                return view->_MouseUp(host.command, host.services);
            case MM_MOVIE_TRACK_DISCARD_UNDO:
                view->_DiscardMoveUndo();
                break;
            case MM_MOVIE_TRACK_RELEASE:
                vpcex->EndMouseTracking();
                break;
            case MM_MOVIE_TRACK_UNCONFINE:
                vpappb->ConfineCurs(nullptr);
                break;
            case MM_MOVIE_TRACK_REFRESH_POSE:
                if (_fShowPoseReadout)
                {
                    // The per-frame dirty region covers the actor, so redraw the pose once on release.
                    RC readout;
                    readout.Set(0, 0, 200, 24);
                    view->InvalRc(&readout, kginSysInval);
                }
                break;
            case MM_MOVIE_TRACK_RESTORE_KEYS:
                RestoreKeyboardRepeat();
                break;
            }
            return 1;
        });
    }
};

/***************************************************************************
 * Bind the platform and roll-call effects for entering and ending placement.
 **************************************************************************/
struct MovieView::PlaceHost : TrackHost
{
    const MMActorOwnerServices actors = Actor::_OwnerServices();
    const MMActorPlacementEditServices edit;
    const MMMoviePlacementServices placement{this, &services, &actors, &edit, Call};

    explicit PlaceHost(MovieView *view) : TrackHost(view), edit(Scene::_PlacementServices(view->Pmvie())) {}

    static int Call(void *context, MMMoviePlacementOperation operation, MMMoviePlacementRequest *request)
    {
        auto &host = *static_cast<PlaceHost *>(context);
        auto view = host.view;
        auto movie = view->Pmvie();
        return host.Guard([&] {
            switch (operation)
            {
            case MM_MOVIE_PLACE_SELECTED_ACTOR:
            {
                auto scene = movie->Pscen();
                AssertNilOrPo(scene, 0);
                auto actor = scene ? scene->PactrSelected() : nullptr;
                AssertNilOrPo(actor, 0);
                request->actor = actor;
                break;
            }
            case MM_MOVIE_PLACE_HIDE_CURSOR:
                vpappb->HideCurs();
                break;
            case MM_MOVIE_PLACE_SHOW_CURSOR:
                vpappb->ShowCurs();
                break;
            case MM_MOVIE_PLACE_WARP_CENTER:
                view->WarpCursToCenter();
                break;
            case MM_MOVIE_PLACE_SET_TOOL:
                view->SetTool(request->tool);
                break;
            case MM_MOVIE_PLACE_NEW_ACTOR:
                movie->Pmcc()->NewActor();
                break;
            case MM_MOVIE_PLACE_ANNOUNCE_TOOL:
                movie->Pmcc()->ChangeTool(request->tool);
                break;
            }
            return 1;
        });
    }
};

void MovieView::StartPlaceActor(bool fEntireScene, MMActorTrackEdit *entrance)
{
    AssertThis(0);
    PlaceHost host(this);
    mm_movie_view_begin_placement(&_viewState, fEntireScene, entrance, &host.placement);
    host.Rethrow();
}

void MovieView::EndPlaceActor()
{
    AssertThis(0);
    PlaceHost host(this);
    mm_movie_view_end_placement(&_viewState, &host.placement);
    host.Rethrow();
}

static int MovieViewClipboardFormat(void *, int kind, void **owned)
{
    long cls = kind == MM_MOVIE_CLIP_ACTOR ? kclsActorClipboard : kclsTextBoxClipboard;
    PDocumentBase document;
    if (!vpclip->FGetFormat(cls, owned ? &document : pvNil))
        return 0;
    if (owned)
        *owned = document;
    return 1;
}

static int MovieViewClipboardIsRoute(void *document)
{
    return static_cast<PActorClipboard>(static_cast<PDocumentBase>(document))->FRouteOnly();
}

static void MovieViewReleaseClipboard(void *document)
{
    static_cast<PDocumentBase>(document)->Release();
}

struct MovieView::HoverHost : DocumentStorageHost
{
    PMovieView view;
    explicit HoverHost(PMovieView view) : DocumentStorageHost(nullptr), view(view) {}

    static int Call(void *context, MMMovieHoverOperation operation, MMMovieHoverRequest *request)
    {
        auto &host = *static_cast<HoverHost *>(context);
        auto movie = host.view->Pmvie();
        auto earlierError = operation == MM_MOVIE_HOVER_RELEASE_CLIPBOARD ? host.exception : std::exception_ptr{};
        const auto earlierStatus = host.status;
        const int result = host.Guard([&] {
            switch (operation)
            {
            case MM_MOVIE_HOVER_HAS_SCENE:
                return int(movie->Pscen() != nullptr);
            case MM_MOVIE_HOVER_IS_PLAYING:
                return int(movie->FPlaying());
            case MM_MOVIE_HOVER_HIT_ACTOR:
            {
                long part;
                auto actor = movie->Pscen()->PactrFromPt(request->x, request->y, &part);
                AssertNilOrPo(actor, 0);
                request->actor = actor;
                break;
            }
            case MM_MOVIE_HOVER_CURSOR:
                movie->Pmcc()->SetCurs(request->cursor);
                break;
            case MM_MOVIE_HOVER_CLIPBOARD:
                return MovieViewClipboardFormat(nullptr, MM_MOVIE_CLIP_ACTOR, &request->document);
            case MM_MOVIE_HOVER_ROUTE_ONLY:
                return MovieViewClipboardIsRoute(request->document);
            case MM_MOVIE_HOVER_RELEASE_CLIPBOARD:
                MovieViewReleaseClipboard(request->document);
                break;
            case MM_MOVIE_HOVER_STOP_SOUND:
                mm_frame_sound_queue_stop(movie->SoundQueue());
                break;
            case MM_MOVIE_HOVER_REPLAY_ACTOR:
                return int(static_cast<PActor>(request->actor)->FReplayFrame(fscenSounds));
            case MM_MOVIE_HOVER_REPLAY_SCENE:
                return int(movie->Pscen()->FReplayFrm(fscenSounds));
            case MM_MOVIE_HOVER_PLAY_SOUND:
                mm_frame_sound_queue_play(movie->SoundQueue());
                break;
            case MM_MOVIE_HOVER_UNKNOWN:
                Bug("Unknown tool type");
                break;
            }
            return 1;
        });
        if (earlierError)
        {
            host.exception = earlierError;
            host.status = earlierStatus;
        }
        return result;
    }
};

/***************************************************************************
 *
 * Track the mouse moves and set the cursor appropriately.
 *
 * Parameters:
 *	pcmd - The command information.
 *
 * Returns:
 *  fTrue - indicating that the command was processed.
 *
 ***************************************************************************/
bool MovieView::FCmdMouseMove(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    AssertPo(Pmvie(), 0);

    const unsigned modifiers = ((pcmd->grfcust & fcustCmd) ? MM_MOVIE_HOVER_COMMAND : 0) |
                               ((pcmd->grfcust & fcustShift) ? MM_MOVIE_HOVER_SHIFT : 0);
    const MMMovieHoverInput input{pcmd->xp, pcmd->yp, modifiers};
    HoverHost host(this);
    const MMMovieHoverServices services{&host, HoverHost::Call};
    const auto handled = mm_movie_view_hover(&_viewState, &input, &services);
    host.Rethrow();
    return handled > 0;
}

/***************************************************************************
 *
 * Track the mouse and do the appropriate command.
 *
 * Parameters:
 *	pcmdTrack - The command information.
 *
 * Returns:
 *  fTrue - indicating that the command was processed.
 *
 ***************************************************************************/
bool MovieView::FCmdTrackMouse(PCMD_MOUSE pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    Assert(pcmd->cid == cidMouseDown || pcmd->cid == cidTrackMouse, 0);

    TrackHost host(this, pcmd);
    const int result = mm_movie_view_track_mouse(&_viewState, pcmd->cid == cidMouseDown,
                                               (pcmd->grfcust & fcustMouse) != 0, &host.services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
 *
 * Notify script that an actor was clicked.  Note that we sometimes call
 * this function with fDown fFalse even though the user hasn't mouseup'ed
 * yet, because of bringing up easels on mousedown.
 *
 * Parameters:
 *	pactr - the actor that was clicked
 *  fDown - fTrue if we're mousedown'ing the actor, fFalse if mouseup
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void MovieView::_ActorClicked(PActor pactr, bool fDown)
{
    AssertThis(0);
    AssertPo(pactr, 0);

    ulong grftmpl = 0;

    if (mm_template_owner_has_flag(pactr->Ptmpl(), MM_TEMPLATE_TEXT))
    {
        grftmpl |= ftmplTdt;
    }

    if (mm_template_owner_has_flag(pactr->Ptmpl(), MM_TEMPLATE_PROP))
    {
        grftmpl |= ftmplProp;
    }

    if (fDown)
    {
        vpcex->EnqueueCid(cidActorClickedDown, pvNil, pvNil, pactr->Arid(), mm_template_owner_binding(pactr->Ptmpl())->number, grftmpl);
    }
    else
    {
        vpcex->EnqueueCid(cidActorClicked, pvNil, pvNil, pactr->Arid(), mm_template_owner_binding(pactr->Ptmpl())->number, grftmpl);
    }
}

MMSceneActorPointerView MovieView::_ActorPointerView()
{
    return {
        this,
        [](void *p, MMI32 x, MMI32 y, MMI32 *part) -> void * {
            long native = *part;
            auto hit = static_cast<PMovieView>(p)->Pmvie()->Pscen()->PactrFromPt(x, y, &native);
            *part = native;
            return hit;
        },
        [](void *, void *p, MMI32 x, MMI32 y, MMI32 *part) {
            auto actor = static_cast<PActor>(p);
            long native = *part;
            const bool hit = actor->FIsInView() && actor->FPtIn(x, y, &native);
            *part = native;
            return int(hit);
        },
        [](void *p, void *actor) { static_cast<PMovieView>(p)->_ActorClicked(static_cast<PActor>(actor), true); },
        [](void *p) { static_cast<PMovieView>(p)->Pmvie()->Pbwld()->MarkDirty(); },
        [](void *p) { static_cast<PMovieView>(p)->Pmvie()->MarkViews(); }};
}

#ifdef DEBUG
static bool WriteActorPlaceFile(PBackground background, BRS xrPlace, BRS yrPlace, BRS zrPlace)
{
    mm_kauai_background_validate(background);
    Assert(yrPlace == rZero, "are you sure you want non-zero Y?");

    String stnFile;
    Filename fni;
    PFileObject pfil = pvNil;
    String stnData;
    FilePosition fp;
    LegacyLong xr1 = BrScalarToInt(xrPlace);
    LegacyLong xr2 = LwAbs((long)(1000000.0 * BrScalarToFloat(xrPlace - BrIntToScalar(xr1))));
    LegacyLong yr1 = BrScalarToInt(yrPlace);
    LegacyLong yr2 = LwAbs((long)(1000000.0 * BrScalarToFloat(yrPlace - BrIntToScalar(yr1))));
    LegacyLong zr1 = BrScalarToInt(zrPlace);
    LegacyLong zr2 = LwAbs((long)(1000000.0 * BrScalarToFloat(zrPlace - BrIntToScalar(zr1))));

    String name;
    name.SetSt(static_cast<PPascalString>(mm_background_owner_name(background).buffer));
    const auto camera = static_cast<LegacyLong>(mm_background_owner_camera(background)->current) + 1;
    if (!stnFile.FFormatSz("%s-cam.1-%d.pos", &name, camera))
        goto LFail;
    if (!fni.FBuildFromPath(&stnFile))
        goto LFail;
    if (fni.TExists() == tYes)
        pfil = FileObject::PfilOpen(&fni, ffilWriteEnable);
    else
        pfil = FileObject::PfilCreate(&fni);
    if (!pfil || !stnData.FFormatSz("NEW_ACTOR_POS %d.%06d %d.%06d %d.%06d\n\r", xr1, xr2, yr1, yr2, zr1, zr2))
        goto LFail;
    if ((fp = pfil->FpMac()) > 0)
        fp--; // Overwrite the previous string's terminating null.
    if (!pfil->FWriteRgb(stnData.Psz(), stnData.Cch() + 1, fp))
        goto LFail;
    ReleasePpo(&pfil);
    return fTrue;
LFail:
    ReleasePpo(&pfil);
    return fFalse;
}
#endif

struct MovieView::PressHost : DocumentStorageHost
{
    MovieView *view;
    PCMD_MOUSE command;

    PressHost(MovieView *view, PCMD_MOUSE command) : DocumentStorageHost(nullptr), view(view), command(command) {}

    static int Call(void *context, MMMoviePressOperation operation, MMMoviePressRequest *request)
    {
        auto &host = *static_cast<PressHost *>(context);
        auto view = host.view;
        auto movie = view->Pmvie();
        auto actor = static_cast<PActor>(request->actor);
        const auto loop = static_cast<tribool>(request->loop);
        const auto queue = static_cast<tribool>(request->queue);
        return host.Guard([&] {
            switch (operation)
            {
            case MM_MOVIE_PRESS_RESET_SELECTION:
            {
                const auto actors = Actor::_OwnerServices();
                mm_scene_actor_pointer_reset(&view->_viewState.selection, &actors);
                break;
            }
            case MM_MOVIE_PRESS_IS_PLAYING:
                return int(movie->FPlaying());
            case MM_MOVIE_PRESS_HAS_SCENE:
                AssertPo(movie, 0);
                AssertNilOrPo(movie->Pscen(), 0);
                return int(movie->Pscen() != nullptr);
            case MM_MOVIE_PRESS_PICK_ACTOR:
            {
                const auto selection = movie->Pscen()->_SelectionServices();
                const auto actors = Actor::_OwnerServices();
                const auto pointer = view->_ActorPointerView();
                actor = static_cast<PActor>(mm_scene_actor_pointer_down(&view->_viewState.selection, &request->pointer,
                                                                        &request->part, &selection, &actors, &pointer));
                request->actor = actor;
#ifdef DEBUG
                const long keys = fcustShift | fcustCmd | fcustOption;
                if (actor && (vpappb->GrfcustCur(fFalse) & keys) == keys)
                {
                    const auto origin = mm_body_origin(&mm_body_owner_state(actor->Pbody())->shape);
                    if (!WriteActorPlaceFile(movie->Pscen()->Pbkgd(), origin.dxr, origin.dyr, origin.dzr))
                        Bug("ouch.  bkgd write failed.");
                    else
                        Warn("Wrote bkgd actor start point.");
                }
#endif
                break;
            }
            case MM_MOVIE_PRESS_REMEMBER_POINTER:
                view->_grfcust = host.command->grfcust;
                view->_viewState.pointer.last_sample = TsCurrent();
                break;
            case MM_MOVIE_PRESS_BAD_SCENE_SOUND:
                PushErc(ercSocBadSceneSound);
                break;
            case MM_MOVIE_PRESS_ADD_SCENE_SOUND:
            case MM_MOVIE_PRESS_ADD_ACTOR_SOUND:
            {
                TAG sound;
                TagFromCore(&sound, *request->sound_tag);
                if (operation == MM_MOVIE_PRESS_ADD_SCENE_SOUND)
                    return int(movie->FAddBkgdSnd(&sound, loop, queue, vlmNil, styNil));
                return int(movie->FAddActrSnd(&sound, loop, queue, static_cast<tribool>(request->cel), vlmNil, styNil));
            }
            case MM_MOVIE_PRESS_ACTOR_CLICKED:
                view->_ActorClicked(actor, fFalse);
                break;
            case MM_MOVIE_PRESS_OPEN_LISTENER:
                movie->Pmcc()->StartListenerEasel();
                break;
            case MM_MOVIE_PRESS_UI_SOUND:
                movie->Pmcc()->PlayUISound(view->Tool(), request->with_modifiers ? view->_grfcust : 0);
                break;
            case MM_MOVIE_PRESS_REMOVE_SCENE:
                return int(movie->FRemScen(movie->Iscen()));
            case MM_MOVIE_PRESS_UPDATE_ROLL_CALL:
                movie->Pmcc()->UpdateRollCall();
                break;
            case MM_MOVIE_PRESS_SCENE_REMOVED:
                movie->Pmcc()->SceneNuked();
                break;
            case MM_MOVIE_PRESS_INVALIDATE_BARS:
                movie->InvalViewsAndScb();
                break;
            case MM_MOVIE_PRESS_REMOVE_ACTOR:
                return int(movie->FRemActr());
            case MM_MOVIE_PRESS_CHOP_SCENE:
                return int(request->backwards ? movie->Pscen()->FChopBack() : movie->Pscen()->FChop());
            case MM_MOVIE_PRESS_CLIPBOARD:
                view->_ClipboardClick(request->clipboard, request->paste_hit != 0);
                break;
            case MM_MOVIE_PRESS_DESELECT_TEXT:
                movie->Pscen()->SelectTbox(pvNil);
                break;
            case MM_MOVIE_PRESS_FREEZE_TIME:
                return mm_actor_owner_freeze_time(&actor->_owner, 1);
            case MM_MOVIE_PRESS_HIGHLIGHT_ACTOR:
                actor->Hilite();
                break;
            case MM_MOVIE_PRESS_HIDE_CURSOR:
                vpappb->HideCurs();
                break;
            case MM_MOVIE_PRESS_CAPTURE_DRAG_UNDO:
                movie->Pscen()->CaptureActorDragUndo(&view->_viewState.drag.undo, actor, true, request->transform != 0);
                break;
            case MM_MOVIE_PRESS_NORMALIZE_ROTATION:
                return int(actor->FNormalize(fnormRotate));
            case MM_MOVIE_PRESS_NORMALIZE_SIZE:
                return int(actor->FNormalize(fnormSize));
            case MM_MOVIE_PRESS_READ_TEMPLATE:
                request->actor_template = actor->Ptmpl();
                break;
            case MM_MOVIE_PRESS_START_RECORDING:
            {
                const auto recording = view->_RecordGestureServices();
                const auto transaction = actor->_TransactionServices();
                const auto actorRecording = actor->_RecordServices();
                return mm_actor_record_gesture_start(&view->_viewState.recording, request->modifiers,
                                                    &actorRecording, &transaction, &recording);
            }
            case MM_MOVIE_PRESS_SELECT_ACTOR:
                movie->Pscen()->SelectActr(actor);
                break;
            case MM_MOVIE_PRESS_OPEN_ACTION:
                movie->Pmcc()->StartActionBrowser();
                break;
            case MM_MOVIE_PRESS_COSTUME:
                return int(movie->FCostumeActr(request->part, nullptr, view->CmidTool(), tribool::tYes));
            case MM_MOVIE_PRESS_ACTOR_EASEL:
            {
                bool changed = false;
                movie->Pmcc()->ActorEasel(&changed);
                return int(changed);
            }
            case MM_MOVIE_PRESS_SET_DIRTY:
                movie->SetDirty();
                break;
            case MM_MOVIE_PRESS_CLEAR_UNDO:
                movie->ClearUndo();
                break;
            case MM_MOVIE_PRESS_UNKNOWN:
                Bug("Tool unknown on mouse down");
                break;
            case MM_MOVIE_PRESS_SOUNDS_ENABLED:
                return int(movie->FSoundsEnabled());
            case MM_MOVIE_PRESS_PLAY_SOUND:
                mm_frame_sound_queue_play(movie->SoundQueue());
                break;
            case MM_MOVIE_PRESS_CLEAR_SOUND:
                mm_frame_sound_queue_clear(movie->SoundQueue());
                break;
            case MM_MOVIE_PRESS_MARK_VIEWS:
                movie->MarkViews();
                break;
            }
            return 1;
        });
    }
};

int MovieView::_MouseDown(CMD_MOUSE *pcmd, const MMMovieTrackServices &tracking)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    PressHost host(this, pcmd);
    const MMMoviePressInput input{pcmd->xp, pcmd->yp, RecordGestureModifiers(pcmd->grfcust)};
    const MMMoviePressServices services{&host, &tracking, PressHost::Call};
    const int status = mm_movie_view_mouse_down(&_viewState, &input, &services);
    host.Rethrow();
    return status;
}

void MovieView::_DiscardMoveUndo()
{
    const auto undo = ActorMoveGroupUndo::DragUndoServices(nullptr);
    mm_actor_drag_undo_discard(&_viewState.drag.undo, &undo);
}

void MovieView::_SampleActorDrag(const MMSceneActorPointerInput &pointer, const MMMovieActorDragInput &sample)
{
    auto movie = Pmvie();
    const auto edit = movie->_EditServices();
    const auto undo = ActorMoveGroupUndo::DragUndoServices(movie);
    const auto selection = movie->Pscen()->_SelectionServices();
    const auto actors = Scene::_GroupTransformServices();
    struct DragFeedback
    {
        PMovieView view;
        long x, y;
    } feedback{this, pointer.x, pointer.y};
    const MMMovieActorDragServices services{
        &selection, &actors, &edit, &undo, &feedback,
        [](void *p) {
            const auto &feedback = *static_cast<DragFeedback *>(p);
            feedback.view->AdjustCursor(feedback.x, feedback.y);
        },
        [](void *p, int alternate) {
            auto view = static_cast<DragFeedback *>(p)->view;
            auto client = view->Pmvie()->Pmcc();
            client->StopUISound();
            client->PlayUISound(view->Tool(), alternate ? fcustShift : 0);
        },
        [](void *p) { static_cast<DragFeedback *>(p)->view->Pmvie()->Pbwld()->MarkDirty(); },
        [](void *p) { static_cast<DragFeedback *>(p)->view->Pmvie()->MarkViews(); }};
    mm_movie_actor_drag_sample(&_viewState.drag, &sample, &services);
}

MMActorRecordGestureServices MovieView::_RecordGestureServices()
{
    MMActorRecordGestureServices services{};
    services.context = this;
    services.clock_now = [](void *) { return MMU32(TsCurrent()); };
    services.hide_cursor = [](void *) { vpappb->HideCurs(); };
    services.recording_started = [](void *p, int replace) {
        static_cast<PMovieView>(p)->Pmvie()->Pmcc()->Recording(true, replace != 0);
    };
    return services;
}

struct MovieView::DragHost : DocumentStorageHost
{
    MovieView *view;
    PScene scene = nullptr;
    PActor actor = nullptr;

    explicit DragHost(MovieView *view) : DocumentStorageHost(nullptr), view(view) {}

    static int Call(void *context, MMMovieDragOperation operation, MMMovieDragRequest *request)
    {
        auto &host = *static_cast<DragHost *>(context);
        auto view = host.view;
        auto movie = view->Pmvie();
        return host.Guard([&] {
            switch (operation)
            {
            case MM_MOVIE_DRAG_IS_PLAYING:
                return int(movie->FPlaying());
            case MM_MOVIE_DRAG_IS_MINIMIZED:
                return int(movie->Pmcc()->FMinimized());
            case MM_MOVIE_DRAG_HAS_SCENE:
                AssertPo(movie, 0);
                host.scene = movie->Pscen();
                AssertNilOrPo(host.scene, 0);
                return int(host.scene != nullptr);
            case MM_MOVIE_DRAG_RESOLVE_SELECTION:
            {
                const auto selection = host.scene->_SelectionServices();
                const auto actors = Actor::_OwnerServices();
                const auto undo = ActorMoveGroupUndo::DragUndoServices(movie);
                return mm_scene_actor_pointer_drag(&view->_viewState.selection, &request->pointer,
                                                   &view->_viewState.drag.undo, &selection, &actors, &undo);
            }
            case MM_MOVIE_DRAG_SELECTED_ACTOR:
                host.actor = host.scene->PactrSelected();
                AssertNilOrPo(host.actor, 0);
                request->actor = host.actor ? &host.actor->_owner : nullptr;
                break;
            case MM_MOVIE_DRAG_CLOCK:
                request->tick = TsCurrent();
                break;
            case MM_MOVIE_DRAG_DEPTH_KEYS:
#ifdef WIN
                request->up = GetKeyState(VK_UP) < 0;
                request->down = GetKeyState(VK_DOWN) < 0;
#endif
                break;
            case MM_MOVIE_DRAG_CAMERA:
#ifdef MAC
                if (!request->camera)
                    RawRtn();
#endif
                request->camera = mm_background_owner_camera(host.scene->Pbkgd());
                break;
            case MM_MOVIE_DRAG_PLACE_ACTOR:
                return int(host.scene->FMoveActorPlacement(view->_viewState.placement, request->sample.world,
                                                           request->sample.ground != 0));
            case MM_MOVIE_DRAG_WORLD_DIRTY:
                movie->Pbwld()->MarkDirty();
                break;
            case MM_MOVIE_DRAG_MARK_VIEWS:
                movie->MarkViews();
                break;
            case MM_MOVIE_DRAG_ADJUST_POINTER:
                view->AdjustCursor(request->pointer.x, request->pointer.y);
                break;
            case MM_MOVIE_DRAG_TRANSFORM:
                view->_SampleActorDrag(request->pointer, request->sample);
                break;
            case MM_MOVIE_DRAG_RECORD:
            {
                const auto recording = view->_RecordGestureServices();
                const auto actorRecording = host.actor->_RecordServices();
                return mm_actor_record_gesture_sample(&view->_viewState.recording, &request->sample.world,
                    request->modifiers, request->sample.ground, request->tick, &actorRecording, &recording);
            }
            case MM_MOVIE_DRAG_UPDATE_SCROLLBARS:
                movie->Pmcc()->UpdateScrollbars();
                break;
            case MM_MOVIE_DRAG_RECORD_CANCELLED:
                movie->Pmcc()->Recording(false, view->FRecordDefault());
                break;
            case MM_MOVIE_DRAG_UNKNOWN:
                Bug("Tool unknown on mouse move");
                break;
            }
            return 1;
        });
    }
};

int MovieView::_MouseDrag(CMD_MOUSE *pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

#ifdef WIN
    const bool keyboardDepth = true;
#else
    const bool keyboardDepth = false;
#endif
    DragHost host(this);
    const MMMovieDragInput input{pcmd->xp, pcmd->yp, RecordGestureModifiers(pcmd->grfcust),
                                 RecordGestureModifiers(_grfcust)};
    const MMMovieDragServices services{&host, keyboardDepth, DragHost::Call};
    const int status = mm_movie_view_mouse_drag(&_viewState, &input, &services);
    host.Rethrow();
    return status;
}

struct MovieView::MouseUpHost : DocumentStorageHost
{
    MovieView *view;

    explicit MouseUpHost(MovieView *view) : DocumentStorageHost(nullptr), view(view) {}

    static int Call(void *context, MMMovieMouseUpOperation operation, MMMovieMouseUpRequest *request)
    {
        auto &host = *static_cast<MouseUpHost *>(context);
        auto view = host.view;
        auto movie = view->Pmvie();
        auto scene = static_cast<PScene>(request->scene);
        auto actor = static_cast<PActor>(request->actor);
        return host.Guard([&] {
            switch (operation)
            {
            case MM_MOVIE_MOUSE_UP_RESOLVE_SELECTION:
            {
                auto current = movie->Pscen();
                const auto selection = current ? current->_SelectionServices() : MMSceneSelectionServices{};
                const auto actors = Actor::_OwnerServices();
                const auto pointer = view->_ActorPointerView();
                return mm_scene_actor_pointer_up(&view->_viewState.selection, request->x, request->y,
                                                 current ? &selection : nullptr, &actors, &pointer);
            }
            case MM_MOVIE_MOUSE_UP_CLEAR_MODIFIERS:
                AssertPo(movie, 0);
                view->_grfcust = fcustNil;
                break;
            case MM_MOVIE_MOUSE_UP_SCHEDULE_RESUME:
                Assert(movie->FPlaying(), "Bad Pause type");
                return int(movie->Pclok()->FSetAlarm(0, movie));
            case MM_MOVIE_MOUSE_UP_REQUEST_STOP:
                movie->SetFStopPlaying(fTrue);
                break;
            case MM_MOVIE_MOUSE_UP_DISPATCH_ALARM:
            {
                Command cmd;
                cmd.pcmh = movie;
                cmd.cid = cidAlarm;
                cmd.rglw[0] = khidMvieClock;
                movie->FCmdAlarm(&cmd);
                break;
            }
            case MM_MOVIE_MOUSE_UP_IS_PLAYING:
                return int(movie->FPlaying());
            case MM_MOVIE_MOUSE_UP_STOP_UI_SOUND:
                movie->Pmcc()->StopUISound();
                break;
            case MM_MOVIE_MOUSE_UP_READ_SCENE:
                request->scene = movie->Pscen();
                AssertNilOrPo(static_cast<PScene>(request->scene), 0);
                break;
            case MM_MOVIE_MOUSE_UP_SELECTED_ACTOR:
                request->actor = scene->PactrSelected();
                AssertNilOrPo(static_cast<PActor>(request->actor), 0);
                break;
            case MM_MOVIE_MOUSE_UP_ACTOR_CLICKED:
                view->_ActorClicked(actor, fFalse);
                break;
            case MM_MOVIE_MOUSE_UP_SET_COMPOSE:
                AssertPo(actor, 0);
                view->SetTool(toolCompose);
                break;
            case MM_MOVIE_MOUSE_UP_ANNOUNCE_COMPOSE:
                movie->Pmcc()->ChangeTool(toolCompose);
                break;
            case MM_MOVIE_MOUSE_UP_FINISH_PLACEMENT:
                return int(scene->FFinishActorPlacement(&view->_viewState.placement));
            case MM_MOVIE_MOUSE_UP_WARP_CENTER:
                view->WarpCursToCenter();
                break;
            case MM_MOVIE_MOUSE_UP_WARP_ACTOR:
                view->WarpCursToActor(actor);
                break;
            case MM_MOVIE_MOUSE_UP_SHOW_CURSOR:
                vpappb->ShowCurs();
                break;
            case MM_MOVIE_MOUSE_UP_ACTOR_PLACED:
                vpcex->EnqueueCid(cidActorPlaced, pvNil, pvNil, actor->Arid());
                break;
            case MM_MOVIE_MOUSE_UP_READ_TEMPLATE:
                request->actor_template = actor->Ptmpl();
                break;
            case MM_MOVIE_MOUSE_UP_COMMIT_RECORDING:
            {
                const auto transaction = actor->_TransactionServices();
                const auto recording = actor->_RecordServices();
                return mm_actor_record_gesture_end(&view->_viewState.recording, &recording, &transaction);
            }
            case MM_MOVIE_MOUSE_UP_INVALIDATE_BARS:
                movie->InvalViewsAndScb();
                break;
            case MM_MOVIE_MOUSE_UP_RECORDING_STOPPED:
                movie->Pmcc()->Recording(fFalse, view->FRecordDefault());
                break;
            case MM_MOVIE_MOUSE_UP_CAPTURE_TIMING_UNDO:
            {
                Assert(actor->FTimeFrozen(), "Something odd is going on");
                const auto actors = Actor::_OwnerServices();
                const auto undo = ActorMoveGroupUndo::DragUndoServices(movie);
                mm_actor_time_undo_begin(actor, scene->Nfrm(), &actors, &undo);
                break;
            }
            case MM_MOVIE_MOUSE_UP_WORLD_DIRTY:
                movie->Pbwld()->MarkDirty();
                break;
            case MM_MOVIE_MOUSE_UP_MARK_VIEWS:
                movie->MarkViews();
                break;
            case MM_MOVIE_MOUSE_UP_START_SOONER_LATER:
                movie->Pmcc()->StartSoonerLater();
                break;
            case MM_MOVIE_MOUSE_UP_UNKNOWN:
                Bug("Tool unknown on mouse up");
                break;
            case MM_MOVIE_MOUSE_UP_FIND_ACTOR:
                request->actor = scene->PactrFromArid(request->actor_id);
                break;
            case MM_MOVIE_MOUSE_UP_CANCEL_RECORDING:
            {
                const auto recording = actor ? actor->_RecordServices() : MMActorRecordServices{};
                mm_actor_record_gesture_cancel(&view->_viewState.recording, actor ? &recording : nullptr);
                break;
            }
            }
            return 1;
        });
    }
};

int MovieView::_MouseUp(CMD_MOUSE *pcmd, const MMMovieTrackServices &tracking)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    MouseUpHost host(this);
    const MMMovieMouseUpServices services{&host, &tracking, MouseUpHost::Call};
    const int status = mm_movie_view_mouse_up(&_viewState, pcmd->xp, pcmd->yp, &services);
    host.Rethrow();
    return status;
}

static long NativeClipboardTool(int tool)
{
    switch (tool)
    {
    case MM_MOVIE_CLIP_CUT: return toolCutObject;
    case MM_MOVIE_CLIP_COPY: return toolCopyObject;
    case MM_MOVIE_CLIP_PASTE: return toolPasteObject;
    case MM_MOVIE_CLIP_ROUTE: return toolCopyRte;
    default: Bug("Bad clipboard tool"); return toolDefault;
    }
}

static int MovieClipboardCommand(long cid)
{
    switch (cid)
    {
    case cidCut: return MM_MOVIE_CLIP_CUT;
    case cidCopy: return MM_MOVIE_CLIP_COPY;
    case cidPaste: return MM_MOVIE_CLIP_PASTE;
    case cidCopyRoute: return MM_MOVIE_CLIP_ROUTE;
    case cidCutTool: return MM_MOVIE_CLIP_CUT_TOOL;
    case cidCopyTool: return MM_MOVIE_CLIP_COPY_TOOL;
    case cidPasteTool: return MM_MOVIE_CLIP_PASTE_TOOL;
    case cidShiftCut: return MM_MOVIE_CLIP_SHIFT_CUT;
    case cidShiftCopy: return MM_MOVIE_CLIP_SHIFT_COPY;
    default: return MM_MOVIE_CLIP_UNKNOWN;
    }
}

MMMovieClipboardServices MovieView::_ClipboardServices(ClipboardHost *host)
{
    MMMovieClipboardServices s = {};
    s.context = host;
    s.scene = [](void *p) -> void * { return static_cast<ClipboardHost *>(p)->view->Pmvie()->Pscen(); };
    s.text_mode = [](void *p) -> int { return static_cast<ClipboardHost *>(p)->view->FTextMode(); };
    s.shift = [](void *p) -> int { return (static_cast<ClipboardHost *>(p)->view->_grfcust & fcustShift) != 0; };
    s.set_shift = [](void *p, int shift) { static_cast<ClipboardHost *>(p)->view->_grfcust = shift ? fcustShift : fcustNil; };
    s.selected_text = [](void *scene) -> void * { return static_cast<PScene>(scene)->PtboxSelected(); };
    s.selected_actor = [](void *scene) -> void * { return static_cast<PScene>(scene)->PactrSelected(); };
    s.text_visible = [](void *text) -> int { return static_cast<PTBOX>(text)->FIsVisible(); };
    s.text_selected = [](void *text) -> int { return static_cast<PTBOX>(text)->FTextSelected(); };
    s.actor_visible = [](void *actor) -> int { return static_cast<PActor>(actor)->FIsInView(); };
    s.empty = [](void *) -> int { return vpclip->FDocIsClip(pvNil); };
    s.format = MovieViewClipboardFormat;
    s.route_only = MovieViewClipboardIsRoute;
    s.copy_actor = [](void *actor, int route, int throughEnd) -> void * {
        return static_cast<PDocumentBase>(ActorClipboard::PaclpNew(static_cast<PActor>(actor), route != 0, throughEnd != 0));
    };
    s.publish = [](void *, void *document) { vpclip->Set(static_cast<PDocumentBase>(document)); };
    s.release = MovieViewReleaseClipboard;
    s.scene_sounds_enabled = [](void *scene) -> int { return !(static_cast<PScene>(scene)->GrfScen() & fscenSounds); };
    s.scene_sounds = [](void *scene, int enabled) {
        if (enabled)
            static_cast<PScene>(scene)->Enable(fscenSounds);
        else
            static_cast<PScene>(scene)->Disable(fscenSounds);
    };
    s.delete_actor = [](void *actor, int throughEnd) -> int {
        return static_cast<PActor>(actor)->FDelete(throughEnd != 0);
    };
    s.dirty = [](void *scene) { static_cast<PScene>(scene)->MarkDirty(); };
    s.invalidate = [](void *p) { static_cast<ClipboardHost *>(p)->view->Pmvie()->InvalViews(); };
    s.paste_actor = [](void *p, void *document) {
        auto actor = static_cast<PActorClipboard>(static_cast<PDocumentBase>(document));
        actor->FPaste(static_cast<ClipboardHost *>(p)->view->Pmvie());
    };
    s.paste_text = [](void *scene, void *document) -> int {
        auto text = static_cast<PTextBoxClipboard>(static_cast<PDocumentBase>(document));
        return text->FPaste(static_cast<PScene>(scene));
    };
    s.enable_text = [](void *p) { static_cast<ClipboardHost *>(p)->view->Pmvie()->Pmcc()->EnableTboxTools(); };
    s.cue = [](void *p, int tool) {
        static_cast<ClipboardHost *>(p)->view->Pmvie()->Pmcc()->PlayUISound(NativeClipboardTool(tool));
    };
    s.set_tool = [](void *p, int tool) { static_cast<ClipboardHost *>(p)->view->SetTool(NativeClipboardTool(tool)); };
    s.queue_text = [](void *p, void *text) {
        Command cmd = *static_cast<ClipboardHost *>(p)->command;
        cmd.pcmh = static_cast<PTBOX>(text)->PddgGet(0);
        vpcex->EnqueueCmd(&cmd);
    };
    s.queue_generic = [](void *p, int cid) {
        Command cmd = *static_cast<ClipboardHost *>(p)->command;
        switch (cid)
        {
        case MM_MOVIE_CLIP_CUT: cmd.cid = cidCut; break;
        case MM_MOVIE_CLIP_COPY: cmd.cid = cidCopy; break;
        case MM_MOVIE_CLIP_PASTE: cmd.cid = cidPaste; break;
        default: Bug("Bad generic clipboard command"); return;
        }
        vpcex->EnqueueCmd(&cmd);
    };
    s.diagnostic = [](void *, int code) {
        switch (code)
        {
        case MM_MOVIE_CLIP_NO_ACTOR: PushErc(ercSocNoActrSelected); break;
        case MM_MOVIE_CLIP_NO_SCENE: PushErc(ercSocNoScene); break;
        case MM_MOVIE_CLIP_UNSUPPORTED: PushErc(ercSocCannotPasteThatHere); break;
        default: Bug("Unknown command"); break;
        }
    };
    return s;
}

bool MovieView::FCmdClip(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    ClipboardHost host = {this, pcmd};
    auto services = _ClipboardServices(&host);
    mm_movie_clipboard_command(MovieClipboardCommand(pcmd->cid), &services);
    return fTrue;
}

void MovieView::_ClipboardClick(int tool, bool hitActor)
{
    ClipboardHost host = {this, pvNil};
    auto services = _ClipboardServices(&host);
    mm_movie_clipboard_click(tool, hitActor, &services);
}

/***************************************************************************
 *
 * Handles the Undo and Redo commands.
 *
 * Parameters:
 *  pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fTrue if it processed the command, else fFalse.
 *
 **************************************************************************/
bool MovieView::FCmdUndo(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    struct UndoHost : DocumentStorageHost
    {
        PMovie movie;
        explicit UndoHost(PMovie movie) : DocumentStorageHost(nullptr), movie(movie) {}
    } host(Pmvie());
    const MMMovieViewUndoServices services{
        &host,
        [](void *p, MMMovieViewTool tool) {
            auto &h = *static_cast<UndoHost *>(p);
            return h.Guard([&] { h.movie->Pmcc()->PlayUISound(tool); return 1; });
        },
        [](void *p, int redo) {
            auto &h = *static_cast<UndoHost *>(p);
            return h.Guard([&] { return int(redo ? h.movie->FRedo() : h.movie->FUndo()); });
        },
        [](void *p, int mode) {
            auto &h = *static_cast<UndoHost *>(p);
            return h.Guard([&] { h.movie->Pmcc()->SetUndo(mode); return 1; });
        },
        [](void *p) {
            auto &h = *static_cast<UndoHost *>(p);
            return h.Guard([&] { h.movie->InvalViewsAndScb(); return 1; });
        }};

    const int result = mm_movie_view_undo(&host.movie->_undoList, pcmd->cid != cidUndo, &services);
    host.Rethrow();
    return result > 0;
}

struct MovieViewSaveHost : DocumentStorageHost
{
    PMovie movie;
    PApplicationBase app;
    const MMMovieViewSaveServices services{this, Call};

    explicit MovieViewSaveHost(PMovie movie) : DocumentStorageHost(nullptr), movie(movie), app(vpappb) {}

    static int Call(void *context, MMMovieViewSaveOperation operation, MMI32 value)
    {
        auto &host = *static_cast<MovieViewSaveHost *>(context);
        const auto firstError = host.exception;
        const auto firstStatus = host.status;
        const int result = host.Guard([&] {
            switch (operation)
            {
            case MM_MOVIE_VIEW_SAVE_EMPTY:
                PushErc(ercSocSaveFailure);
                break;
            case MM_MOVIE_VIEW_SAVE_DOCUMENT:
                return int(host.movie->FSave(value));
            case MM_MOVIE_VIEW_SAVE_DIRTY:
                return int(host.movie->FDirty());
            case MM_MOVIE_VIEW_SAVE_UNUSED_SOUNDS:
                return int(host.movie->FUnusedSndsUser());
            case MM_MOVIE_VIEW_SAVE_QUERY_CLOSE:
                return int(host.movie->FQueryClose(value));
            case MM_MOVIE_VIEW_SAVE_BEGIN_LONG_OP:
                host.app->BeginLongOp();
                break;
            case MM_MOVIE_VIEW_SAVE_CLOSE_VIEWS:
                host.movie->CloseAllDdg();
                break;
            case MM_MOVIE_VIEW_SAVE_END_LONG_OP:
                host.app->EndLongOp();
                break;
            }
            return 1;
        });
        if (firstError)
        {
            host.exception = firstError;
            host.status = firstStatus;
        }
        return result;
    }
};

bool MovieView::FCloseDoc(bool fAssumeYes, bool fSaveDDG)
{
    AssertThis(0);

    const auto movie = Pmvie();
    MovieViewSaveHost host(movie);
    const int result = mm_movie_view_close(&movie->_data, &movie->_save, cidSave,
                                          fAssumeYes, fSaveDDG, &host.services);
    host.Rethrow();
    return result > 0;
}

bool MovieView::FCmdSave(PCommand pcmd)
{
    const auto movie = Pmvie();
    MovieViewSaveHost host(movie);
    const int result = mm_movie_view_save(&movie->_data, pcmd->cid, &host.services);
    host.Rethrow();
    return result > 0;
}

/***************************************************************************
 *
 * Note that we have had an idle loop.
 *
 * Parameters:
 *	pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fFalse.
 *
 ***************************************************************************/
bool MovieView::FCmdIdle(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    Pmvie()->SetFIdleSeen(fTrue);
    return (fFalse);
}

/***************************************************************************
 *
 * Note that the mouse is no longer on the view.
 *
 * Parameters:
 *	pcmd - Pointer to the command to process.
 *
 * Returns:
 *  fFalse.
 *
 ***************************************************************************/
bool MovieView::FCmdRollOff(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);

    HoverHost host(this);
    const MMMovieHoverServices services{&host, HoverHost::Call};
    const auto handled = mm_movie_view_roll_off(&_viewState, &services);
    host.Rethrow();
    return handled > 0;
}

bool MovieView::FCmdKey(PCMD_KEY pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    static_assert(kvkEscape == MM_MOVIE_KEY_ESCAPE, "Movie-view Escape key ABI");

    struct KeyHost : DocumentStorageHost
    {
        MovieView *view;
        explicit KeyHost(MovieView *view) : DocumentStorageHost(nullptr), view(view) {}
    } host(this);
    const auto edits = Scene::_SelectionTagEditServices(Pmvie());
    const MMMovieKeyServices services{
        &host, &edits,
        [](void *p, MMSceneSelectionServices *selection) {
            auto &host = *static_cast<KeyHost *>(p);
            return host.Guard([&] {
                const auto scene = host.view->Pmvie()->Pscen();
                if (!scene)
                    return 0;
                *selection = scene->_SelectionServices();
                return 1;
            });
        },
        [](void *p, void *actor) {
            auto &host = *static_cast<KeyHost *>(p);
            return host.Guard([&] {
                host.view->WarpCursToActor(static_cast<PActor>(actor));
                return 1;
            });
        },
        [](void *p) {
            auto &host = *static_cast<KeyHost *>(p);
            return host.Guard([&] {
                host.view->Pmvie()->Pbwld()->MarkDirty();
                return 1;
            });
        }};
    const unsigned modifiers = ((pcmd->grfcust & fcustCmd) ? MM_MOVIE_KEY_COMMAND : 0) |
                               ((pcmd->grfcust & fcustShift) ? MM_MOVIE_KEY_SHIFT : 0);
    const int handled = mm_movie_view_key(&_viewState, pcmd->vk, modifiers, &services);
    host.Rethrow();
    return handled > 0 || MovieView_PAR::FCmdKey(pcmd);
}

#ifdef DEBUG
/***************************************************************************
 *
 * Assert the validity of the MovieView.
 *
 * Parameters:
 *  grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void MovieView::AssertValid(LegacyUlong grf)
{
    MovieView_PAR::AssertValid(fobjAllocated);
}

/***************************************************************************
 *
 * Mark memory used by the MovieView
 *
 * Parameters:
 *  None.
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void MovieView::MarkMem(void)
{
    AssertThis(0);
    MovieView_PAR::MarkMem();
    MarkMemObj(Pmvie());
    MarkMemObj(static_cast<PUndoBase>(_viewState.drag.undo.single));
    MarkMemObj(static_cast<PUndoBase>(_viewState.drag.undo.group));
    MarkMemObj(static_cast<PActor>(_viewState.selection.target));
    MarkMemObj(static_cast<PActor>(_viewState.placement.actor));
    Actor::_MarkTrack(_viewState.placement.entrance.before.track);
    Actor::_MarkTrack(_viewState.recording.previous.track);
#ifdef KAUAI_SDL3
    MarkMemObj(static_cast<PGraphicsPort>(_viewState.frame_cache.rgb));
    MarkMemObj(static_cast<PGraphicsPort>(_viewState.frame_cache.indexed));
#endif
}
#endif // DEBUG

//
//
//
// UNDO STUFF
//
//
//

/****************************************************
 *
 * Public constructor for movie undo objects for scene
 * related commands.
 *
 * Parameters:
 *	None.
 *
 * Returns:
 *  pvNil if failure, else a pointer to the movie undo.
 *
 ****************************************************/
PMovieSceneUndo MovieSceneUndo::PmunsNew()
{
    PMovieSceneUndo pmuns;
    pmuns = NewObj MovieSceneUndo();
    return (pmuns);
}

/****************************************************
 *
 * Destructor for movies undo objects
 *
 ****************************************************/
MovieSceneUndo::~MovieSceneUndo(void)
{
    AssertBaseThis(0);
    mm_movie_scene_undo_dispose(&_sceneUndo, &TagManager::CoreServices());
}

/****************************************************
 *
 * Does a command stored in an undo object.
 *
 * Parameters:
 *	pdocb - The owning document.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool MovieSceneUndo::_Apply(bool redo)
{
    Movie::SceneHost host(Pmvie());
    MMMovieSceneUndoServices s = {};
    s.scenes = &host.scenes;
    s.scene_edit = [](void *p) -> MMSceneEditServices {
        return static_cast<PScene>(p)->_EditServices();
    };
    s.notify = [](void *p, int removed) {
        auto client = static_cast<PMovie>(p)->Pmcc();
        if (removed) client->SceneNuked();
        else client->SceneUnnuked();
    };
    s.unknown = [](void *) { Bug("Unknown scene undo operation"); };
    return mm_movie_scene_undo(&_sceneUndo, redo, &s) != 0;
}

bool MovieSceneUndo::FDo(PDocumentBase pdocb)
{
    AssertThis(0);
    return _Apply(true);
}

/****************************************************
 *
 * Undoes a command stored in an undo object.
 *
 * Parameters:
 *	pdocb - The owning document.
 *
 * Returns:
 *  fTrue if successful, else fFalse.
 *
 ****************************************************/
bool MovieSceneUndo::FUndo(PDocumentBase pdocb)
{
    AssertThis(0);
    return _Apply(false);
}

#ifdef DEBUG
/****************************************************
 * Mark memory used by the MovieSceneUndo
 *
 * Parameters:
 * 	None.
 *
 * Returns:
 *  None.
 *
 ****************************************************/
void MovieSceneUndo::MarkMem(void)
{
    AssertThis(0);
    MovieSceneUndo_PAR::MarkMem();
    if (_sceneUndo.operation == MM_MOVIE_INSERT_SCENE && !_sceneUndo.saved.background.sid)
        mm_resource_cache_mark(static_cast<MMResourceCache *>(_sceneUndo.saved.background.cache));
}

/***************************************************************************
 *
 * Assert the validity of the MovieSceneUndo.
 *
 * Parameters:
 *  grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void MovieSceneUndo::AssertValid(LegacyUlong)
{
    if (_sceneUndo.operation == MM_MOVIE_INSERT_SCENE && !_sceneUndo.saved.background.sid)
        AssertNilOrVarMem(static_cast<MMResourceCache *>(_sceneUndo.saved.background.cache));
}
#endif // DEBUG

#ifdef DEBUG
/***************************************************************************
 *
 * Assert the validity of the MovieUndo.
 *
 * Parameters:
 *  grf - Bit field of options
 *
 * Returns:
 *  None.
 *
 **************************************************************************/
void MovieUndo::AssertValid(LegacyUlong grf)
{
    MovieUndo_PAR::AssertValid(fobjAllocated);
    AssertPo(Pmvie(), 0);
}
#endif // DEBUG
