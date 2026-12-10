/* Preview session replacement, runtime lease and content source ownership. */
#ifndef MM_ENGINE_PREVIEW_SESSION_H
#define MM_ENGINE_PREVIEW_SESSION_H
#include "caption_raster.h"
#include "caption_scene.h"
#include "graphics_transition.h"
#include "movie_scene_journal.h"
#include "native_archive_file.h"
#include "playback.h"
#include "preview_camera.h"
#include "preview_live.h"
#include "preview_media.h"
#include "preview_playback.h"
#include "preview_scene_sound.h"
#include "scene_thumbnail.h"
#include "source.h"
#include "tag.h"
#ifdef __cplusplus
extern "C"
{
#endif
    struct MMPreviewSession;
    /* Callbacks may be null. play borrows the committed scene and cue and
     * returns 1 on success or 0 on failure. pending reports an active one-shot. */
    typedef struct MMPreviewPlaybackAudio
    {
        void *context;
        int (*play)(void *, struct MMPreviewSession *, const MMPreviewCue *, MMAudioCounter offset);
        void (*update)(void *, int playing);
        int (*pending)(void *);
        void (*cut)(void *);
        void (*stop)(void *);
        /* WAVE duration in seconds using the output's decoder. Supplying
         * this callback enables the full active-voice seek schedule. */
        MMPreviewWaveMeasure *measure_wave;
        /* Clear queued audio during a seek while retaining the device's run state. */
        void (*clear)(void *);
        int (*audition)(void *, struct MMPreviewSession *, const MMPreviewCue *);
    } MMPreviewPlaybackAudio;
    typedef struct MMPreviewSeekAnalysis
    {
        const MMMovieSceneOrder *order;
        const MMMovieRangeJournal *ranges;
        const MMCaptionFonts *fonts;
        void *context;
        MMPreviewWaveMeasure *measure_wave;
        const MMMovieSceneDefinitions *added;
    } MMPreviewSeekAnalysis;
    struct MMPreviewObjectRows;
    typedef struct MMPreviewDocumentSelection
    {
        void *context;
        struct MMPreviewObjectRows *objects;
        void (*clear_view)(void *);
        int (*admit)(void *, MMU32 scene, int keep_framing);
        void (*reset_framing)(void *);
        void (*capture_failed)(void *, int storage_status);
        int (*read_sounds)(void *, MMI32 index);
    } MMPreviewDocumentSelection;
    typedef int MMPreviewPlaybackSelect(void *, MMI32 index, MMU32 scene, int continuing);
    typedef struct MMPreviewPlaybackHost
    {
        void *context;
        int (*seek_frame)(void *, MMI32 frame);
        MMPreviewPlaybackSelect *select_scene;
        int (*present_outgoing)(void *);
        MMGraphicsMoviePaletteSource palette;
        /* Editors may supply their effective scene order and prepare the audio
         * schedule from the same journal before the session restores voices. */
        const MMMovieSceneOrder *order;
        const MMCaptionFonts *fonts;
        int (*cancel_previews)(void *);
        int (*prepare_audio)(void *, MMI32 scene);
        int *caption_layout_status;
        MMU32 (*ticks)(void);
        const MMPreviewDocumentSelection *document_selection;
    } MMPreviewPlaybackHost;
    typedef struct MMPreviewSceneHost
    {
        const MMPreviewLiveServices *live;
        const struct MMBackgroundPreviewServices *background;
        MMPreviewActorView *actor_view;
        MMU32 (*model_faces)(const void *);
        int (*load_actor)(void *, MMU32 scene, MMU32 actor, const MMMovieSceneJournal *, void **);
        const struct MMPreviewAdmissionTag *background_override;
        const struct MMPreviewSessionPresentationHost *presentation;
        struct MMPreviewAdmission *diagnostic;
        int (*pose_actor)(void *, void *actor, const MMMovieActorPoseEdit *, MMPreviewOrbit *, MMI32 object);
    } MMPreviewSceneHost;
    typedef struct MMPreviewSessionPlayback
    {
        MMMovieSceneOrder directory;
        MMI32 selected;
        MMPreviewSceneSound sound;
        MMPreviewPlaybackAudio audio;
        MMMovieSoundSchedule *schedule;
        struct MMPreviewSoundTimings *sound_timings;
        MMPreviewPlayback presentation;
        MMI32 presented_frame;
    } MMPreviewSessionPlayback;
    typedef struct MMPreviewSession
    {
        MMSourceCatalogue sources;
        MMCollectionStorage mounts;
        MMU32 mount_count;
        MMNativeArchiveInput assets, resources;
        MMResourceCache *cache;
        unsigned char palette[1024];
        int running;
        MMPreviewOrbit orbit;
        MMPreviewLive live;
        MMMovieSceneEdits scene_edits;
        MMMovieSceneArchiveJournal scene_sounds;
        MMMovieSceneArchiveJournal scene_captions;
        MMArchiveMovieIds edit_ids;
        int edit_ids_ready;
        MMPreviewSessionPlayback playback;
        MMCaptionScene captions;
        MMCaptionRasterCache caption_rasters;
        MMCaptionFonts caption_fonts;
        MMTag missing_resource;
        int has_missing_resource;
    } MMPreviewSession;

    /* A zero-initialized provider opens stored UTF-8 paths and uses C resource
     * caches. Studio supplies its live archive lookup and cache services here.
     * An override returns 1/0, -1 for allocation or -2 for another exception. */
    typedef struct MMPreviewArchiveProvider
    {
        void *context;
        int (*open)(void *, const char *, size_t, MMNativeArchiveInput *);
        MMResourceServices cache;
        /* Zero keeps native UTF-16 for stored movie strings. */
        int encoding;
    } MMPreviewArchiveProvider;

    typedef struct MMPreviewSessionServices
    {
        void *context;
        void (*begin)(void *);
        int (*healthy)(void *);
        int (*report)(void *, int result, const MMChunkEntry *failed);
        /* Optional metadata preparation on the borrowed path-opened reader. */
        int (*prepare_archive)(void *, MMArchiveReader *);
        /* Optional setup of a host view before consuming the prepared archive. */
        int (*prepare_candidate)(void *, MMPreviewSession *);
        /* Optional notification after C takes the prepared archive. */
        void (*assets_taken)(void *);
        MMPreviewArchiveProvider archives;
        /* Stage a decoded shade without changing state on failure. The
         * replacement's previous shade is returned as an owned handle.
         * A first open passes NULL and lets the runtime own the new shade. */
        int (*shade_stage)(void *, const MMReadStream *, void **previous);
        void (*shade_finish)(void *, void *previous, int published);
        /* Start the whole renderer or unwind a partial start. Zero means busy. */
        int (*runtime_begin)(void *);
        void (*actor_release)(void *, void *);
        /* Release shared renderer resources after all session objects. */
        void (*runtime_end)(void *);
        /* Mount dependencies and admit a scene on the prepared candidate.
         * The candidate may borrow the current session's runtime here. */
        int (*admit)(void *, MMPreviewSession *candidate);
    } MMPreviewSessionServices;
    enum
    {
        MM_PREVIEW_SESSION_OK,
        MM_PREVIEW_SESSION_EXTERNAL,
        MM_PREVIEW_SESSION_MEMORY,
        MM_PREVIEW_SESSION_EXCEPTION,
        MM_PREVIEW_SESSION_TRANSFER,
        MM_PREVIEW_SESSION_PALETTE_MISSING,
        MM_PREVIEW_SESSION_PALETTE,
        MM_PREVIEW_SESSION_RUNTIME,
        MM_PREVIEW_SESSION_CACHE,
        MM_PREVIEW_SESSION_SHADE,
        MM_PREVIEW_SESSION_CONTENT_ARGUMENT,
        MM_PREVIEW_SESSION_CONTENT_CACHE,
        MM_PREVIEW_SESSION_BUDGET_HEADER,
        MM_PREVIEW_SESSION_BUDGET_LIMIT,
        MM_PREVIEW_SESSION_ARCHIVE_PATH,
        MM_PREVIEW_SESSION_ARCHIVE_OPEN
    };
    /* Open a movie, resource archive, or content library. The caller owns the
     * input. A failed stored open leaves it intact. NULL uses the C provider. */
    int mm_preview_archive_open(const MMPreviewArchiveProvider *, const char *, size_t, MMNativeArchiveInput *);
    /* Owns the movie and resource archives, mounted cache managers and paths.
     * All calls are synchronous and confined to one thread. Admission can
     * mount content and select a scene on the borrowed candidate. Fallible
     * services return 1/0, -1 allocation, -2 other exception.
     * report formats errors before candidate disposal. Only BUDGET_LIMIT supplies a chunk.
     * Candidates are released on every failure. The C open publishes the
     * candidate and releases the previous owner after cache/shade setup
     * and admission succeed.
     * On replacement, C finishes the staged shade after disposing the
     * rejected candidate or the replaced session.
     * Failed replacements keep the old session.
     * Source IDs/paths append in registration order; duplicate ID/path is a no-op.
     * Root sid zero precedes registered sources; a matching ID without the requested
     * chunk does not stop lookup. Resolved caches and graphs borrow the session.
     * Disposal clears live assets/tables, releases source cache managers and mount paths,
     * then releases the root cache, shared
     * material/shade state, depth backend, runtime and main archives in that order. */
    int mm_preview_session_init(MMPreviewSession *, const MMStorageAllocator *);
    MMPreviewSession *mm_preview_session_create(void);
    void mm_preview_session_destroy(MMPreviewSession *, const MMPreviewSessionServices *);
    void mm_preview_session_dispose(MMPreviewSession *, const MMPreviewSessionServices *);
    void mm_preview_session_clear(MMPreviewSession *, int preserve_framing, const MMPreviewLiveServices *);
    /* Scene admission keeps the last missing resource available for diagnostics. */
    void mm_preview_session_clear_scene(MMPreviewSession *, int preserve_framing, const MMPreviewLiveServices *);
    MMMovieSceneSource mm_preview_session_scene_source(const MMPreviewSession *);
    /* Select an original or virtual scene using a committed or staged edit journal.
     * The host loads renderer actors using live->context and returns 1/0 or
     * -1 for allocation failure. Its release callback must also accept actors
     * retained from a previous admission in the session. The session collects
     * captions and sound events.
     * With no journal, inspect the chunk or live definition directly, retaining
     * partial admission diagnostics and applying preview-only prop definitions. */
    int mm_preview_session_admit_scene(MMPreviewSession *, MMU32 scene, int preserve_framing,
                                       const MMMovieSceneJournal *, const MMPreviewSceneHost *);
    /* Inspect a stored ACTR, SCEN or BKGD by chunk number. */
    int mm_preview_session_inspect_asset(MMPreviewSession *, MMU32 type, MMU32 number, int preserve_framing,
                                          const MMPreviewSceneHost *);
    /* Edit an actor in the open scene. Appearance replacements are evaluated
     * before exchange. The pose callback commits or rolls back the actor and orbit. */
    int mm_preview_session_edit_actor(MMPreviewSession *, MMU32 scene, MMU32 actor,
                                      const MMMovieSceneJournal *, int replace, const MMPreviewSceneHost *);
    /* Stage all scene actors at the current frame, then exchange them together. */
    int mm_preview_session_replace_scene_actors(MMPreviewSession *, MMU32 scene, const MMMovieSceneJournal *,
                                                const MMPreviewSceneHost *);
    /* Project the journal's membership onto the current scene, preserving the
     * current frame. The optional selection is remapped with the native orbit. */
    int mm_preview_session_sync_actor_membership(MMPreviewSession *, const MMMovieSceneJournal *, MMI32 *selection,
                                                 const MMPreviewSceneHost *);
    /* Apply mounted edits and publish document definitions for timing only
     * after actor reconciliation succeeds. Return 2 if actor timing changed. */
    int mm_preview_session_apply_actor_membership(MMPreviewSession *, const MMMovieSceneJournal *,
                                                  const MMMovieActorTrackJournal *, MMI32 *selection,
                                                  const MMPreviewSceneHost *);
    int mm_preview_session_seek_frame(MMPreviewSession *, MMI32 frame, const MMPreviewLiveServices *);
    typedef struct MMPreviewCursorSeek
    {
        void *context;
        int (*cancel_previews)(void *);
        struct MMPreviewObjectRows *objects;
    } MMPreviewCursorSeek;
    typedef enum MMPreviewCursorSeekResult
    {
        MM_PREVIEW_CURSOR_SEEK_REJECTED,
        MM_PREVIEW_CURSOR_SEEK_EVALUATION,
        MM_PREVIEW_CURSOR_SEEK_CAPTURE,
        MM_PREVIEW_CURSOR_SEEK_OK
    } MMPreviewCursorSeekResult;
    /* Cancel previews before validating the selection and frame. Evaluate
     * the frame, reset playback, then capture the visible object rows.
     * On capture failure the evaluated frame and reset playback remain
     * live. Detail receives the MM_PREVIEW_LIVE or MM_STORAGE failure. */
    MMPreviewCursorSeekResult mm_preview_session_seek_cursor(MMPreviewSession *, long frame,
        const MMPreviewLiveServices *, const MMPreviewCursorSeek *, int *detail);
    int mm_preview_session_apply_camera_edits(MMPreviewSession *, const MMPreviewLiveCameraEdits *,
                                              const MMPreviewLiveServices *, const MMPreviewLiveServices *recovery);
    /* Restore bounds and camera cuts for the attached scene as one view.
     * Evaluate the current frame within those bounds. The caller retains
     * control of playback and any subsequent seek to the saved playhead.
     * A null camera journal uses the authored camera track. */
    int mm_preview_session_restore_scene_view(MMPreviewSession *, const MMMovieSceneRange *,
                                              const MMMovieCameraJournal *, const MMPreviewLiveServices *);
    int mm_preview_session_apply_scene_edits(MMPreviewSession *, MMU32 scene, const MMMovieSceneJournal *,
                                             int opening, const MMPreviewLiveServices *);
    typedef struct MMPreviewSceneOrderServices
    {
        void *context;
        MMPreviewActorView *actor_view;
        const MMPreviewLiveServices *live;
        int (*admit)(void *, MMU32 scene, const MMMovieSceneJournal *);
    } MMPreviewSceneOrderServices;
    /* Apply an edited order before it enters history. If replacing the
     * active scene fails, reopen it from the installed journal and seek
     * its prior frame. Return 1 on success, 0 on rejection or -1 on an
     * admission allocation failure. Admission returns MM_PREVIEW_ADMIT_*. */
    int mm_preview_session_apply_scene_order(MMPreviewSession *, const MMMovieSceneJournal *,
                                            const MMPreviewSceneOrderServices *);
    /* Load the original movie order, including validation of the source table.
     * Failure leaves the order unpublished. Return an MM_PREVIEW_ADMIT status. */
    int mm_preview_session_load_playback_order(MMPreviewSession *);
    const MMMovieSceneOrder *mm_preview_session_playback_order(const MMPreviewSession *);
    int mm_preview_session_scene_at(MMPreviewSession *, MMU32 index, MMMovieSessionScene *);
    void mm_preview_session_stop_audio(MMPreviewSession *);
    /* Replace the audio binding after stopping the old output. A null binding
     * detaches it. Audio and caption font changes invalidate seek timing. */
    void mm_preview_session_playback_audio(MMPreviewSession *, const MMPreviewPlaybackAudio *);
    int mm_preview_session_audition_sound(MMPreviewSession *, const MMPreviewCue *);
    int mm_preview_session_caption_fonts(MMPreviewSession *, const MMCaptionFonts *);
    /* Notify the session after applying an edit to the view, while the
     * previous journal is still installed. Failed edits do not call this. */
    void mm_preview_session_scene_edit_applied(MMPreviewSession *, MMU32 scene, const MMU32 *actor,
                                               int scene_list, const MMMovieSceneJournal *next);
    /* Publish actor timing from a host's native edit snapshot after its sources
     * are mounted. Results follow mm_movie_scene_journal_timing_actors. */
    int mm_preview_session_timing_actors(MMPreviewSession *, const MMMovieActorMembershipJournal *,
                                         const MMMovieActorTrackJournal *);
    /* Copy mounted draft identities and refresh the active scene's playback cues.
     * Returns 2 on change, 1 if unchanged, or <=0 on failure. */
    int mm_preview_session_scene_sounds(MMPreviewSession *, const MMMovieSceneArchiveJournal *);
    int mm_preview_session_scene_captions(MMPreviewSession *, const MMMovieSceneArchiveJournal *);
    struct MMMovieSoundArchiveEdit;
    struct MMActorTrackArchive;
    typedef struct MMPreviewActorSoundDraft
    {
        MMU32 actor;
        MMI32 last;
        int with_route;
    } MMPreviewActorSoundDraft;
    /* Write the selected cue edit from its origin scene without changing the
     * current scene or its journal. Return an MM_SOUND_ARCHIVE result. */
    int mm_preview_session_write_actor_sound_draft(MMPreviewSession *, MMU32 scene, const struct MMMovieSoundArchiveEdit *,
        const MMMovieTimingCue *, size_t occurrence, const struct MMActorTrackArchive *, MMPreviewActorSoundDraft *);
    void mm_preview_session_reset_playback(MMPreviewSession *);
    void mm_preview_session_stop_playback(MMPreviewSession *);
    void mm_preview_session_seek_playback(MMPreviewSession *);
    void mm_preview_session_select_playback_view(MMPreviewSession *, int keep_audio);
    /* The session owns the published seek schedule. Readers borrow it until
     * the next timing edit, publication or session replacement. */
    const MMMovieSoundSchedule *mm_preview_session_seek_schedule(const MMPreviewSession *);
    void mm_preview_session_seek_schedule_rate(MMPreviewSession *, double fps);
    /* Transfer a detached schedule and release the previous owner. */
    void mm_preview_session_install_seek_schedule(MMPreviewSession *, MMMovieSoundSchedule *);
    /* A null schedule selects the session's published schedule. A detached
     * schedule can use prospective range edits during staging. */
    int mm_preview_session_extend_seek_schedule(MMPreviewSession *, MMMovieSoundSchedule *, size_t,
                                                const MMPreviewSeekAnalysis *, int *layout_status);
    int mm_preview_session_stage_seek_schedule(const MMPreviewSession *, const MMMovieSceneOrder *,
                                              const MMMovieRangeJournal *, MMMovieSoundSchedule **);
    /* Replace an initialized detached draft and return its detached schedule.
     * Both outputs stay intact on failure. The schedule slot starts empty. */
    int mm_preview_session_stage_range_edit(const MMPreviewSession *, const MMMovieSceneOrder *,
                                            const MMMovieRangeJournal *, const MMMovieSceneRange *,
                                            MMMovieRangeJournal *draft, MMMovieSoundSchedule **);
    /* Use the caller's scene identity and the live frame's camera key.
     * Leave the output intact if the camera index is out of range. */
    int mm_preview_session_prepare_camera_edit(const MMPreviewSession *, MMU32 scene, unsigned long camera,
                                                MMMovieCameraEdit *);
    struct MMMovieRangeEdit;
    typedef struct MMPreviewRangeExtension
    {
        void *context;
        int (*cancel_previews)(void *);
        int (*prepare)(void *, const struct MMMovieRangeEdit *);
        int (*finish_frame)(void *, int seek_status);
        void (*abandon)(void *);
        void (*publish)(void *);
    } MMPreviewRangeExtension;
    enum { MM_PREVIEW_RANGE_DIRECTION = -1, MM_PREVIEW_RANGE_BOUNDARY = -2, MM_PREVIEW_RANGE_BOUNDS = -3 };
    /* Reserve the document edit before changing live bounds. Finish receives
     * the native seek status before recovery and captures the successful view.
     * Rejection restores the prior bounds and frame or abandons the view.
     * Callbacks are synchronous, return 1/0 where applicable, and never unwind. */
    int mm_preview_session_extend_range(MMPreviewSession *, int direction, const MMPreviewLiveServices *,
                                        const MMPreviewRangeExtension *);
    int mm_preview_session_update_seek_schedule(MMPreviewSession *, const MMMovieSceneOrder *, const MMMovieRangeJournal *);
    /* Select by playback index through a scene loader that returns an
     * MM_PREVIEW_ADMIT status. The session owns audio and cursor reset. */
    int mm_preview_session_playback_select(MMPreviewSession *, MMI32 index, void *, MMPreviewPlaybackSelect *);
    /* Select from the document's effective order with MM_MOVIE_SCENE flags.
     * Admission enters the scene at its authored opening frame. The session
     * publishes the selection after object capture and sound preparation.
     * Callbacks are synchronous. Admission and sound callbacks return 1/0
     * or a negative exception status without unwinding through C. */
    int mm_preview_session_select_document_scene(MMPreviewSession *, const MMMovieSceneOrder *, MMI32 index,
                                                 unsigned flags, const MMPreviewDocumentSelection *);
    /* Poll one committed frame. Host callbacks return success as 1 except
     * select_scene, which returns an MM_PREVIEW_ADMIT status. The ordered
     * scene list may already be loaded. present_outgoing publishes the
     * current frame on request for animated transitions. */
    int mm_preview_session_playback_update(MMPreviewSession *, int playing, int loop_scene, double elapsed, int click,
                                           const MMPreviewPlaybackHost *, MMPolledMovieResult *);
    /* Reuse or extend seek timing for the committed frame, then restore its
     * active voices. Analysis preserves the session's missing-resource report. */
    int mm_preview_session_restore_audio(MMPreviewSession *);
    /* Submit the selected scene and live actor cues and report the authored
     * frame wait. A null play callback evaluates waits alone. Return 1 on
     * success, 0 on submission failure or -1 on actor cue allocation failure. */
    int mm_preview_session_enter_playback_frame(MMPreviewSession *, MMI32 frame, int restore_music, double fps,
                                                 void *, MMPreviewSoundPlay *, MMPolledFrameWait *);
    /* The slot owns a C-allocated session or is empty. The open has exclusive
     * access to the slot until it returns. C consumes a prepared input once
     * candidate preparation succeeds, even if admission fails. */
    int mm_preview_session_open(MMPreviewSession **, MMNativeArchiveInput *prepared, const char *resources_path,
                                size_t path_bytes, int require_asset, int preserve_framing,
                                const MMPreviewSessionServices *);
    /* Own the path-opened movie for the duration of preparation and admission.
     * A null movie path opens resources alone. Preparation runs before renderer
     * setup. The host supplies any diagnostic for a rejected preparation. */
    int mm_preview_session_open_file(MMPreviewSession **, const char *movie_path, size_t movie_bytes,
                                     const char *resources_path, size_t resource_bytes, int preserve_framing,
                                     const MMPreviewSessionServices *);
    int mm_preview_session_add(MMPreviewSession *, MMI32 source_id, const char *path, size_t path_bytes,
                               const MMPreviewSessionServices *);
    /* Borrow a mounted path and source ID in lookup order. */
    int mm_preview_session_content_at(const MMPreviewSession *, MMU32 index, MMI32 *source_id,
                                      const char **path, size_t *path_bytes);
    /* Lookup misses record the key for host diagnostics until live scene clear.
     * The cache resolver accepts the session as the renderer's context. */
    MMResourceCache *mm_preview_session_resolve_cache(void *session, MMI32 source_id,
                                                      MMU32 type, MMU32 number);
    MMTagServices mm_preview_session_tag_services(MMPreviewSession *);
    void *mm_preview_session_fetch_resource(MMPreviewSession *, const MMTag *, MMResourceBlockReader,
                                            const MMResourceObjectServices *);
    /* Resolve the same ordered sources by their chunk graph, for readers that
     * need the payload and have no use for the renderer's resource cache. */
    /* Failure leaves the output unchanged. */
    int mm_preview_session_resolve_graph(MMPreviewSession *, MMI32 source_id, MMU32 type, MMU32 number,
                                         MMMovieSessionGraph *out);
    enum
    {
        MM_PREVIEW_PRESENTATION_SCENE, MM_PREVIEW_PRESENTATION_TIMING, MM_PREVIEW_PRESENTATION_SOUNDS,
        MM_PREVIEW_PRESENTATION_AUDIO_TIMING
    };
    typedef struct MMPreviewSessionPresentationHost
    {
        void (*begin)(void);
        void (*bad_string)(void *);
    } MMPreviewSessionPresentationHost;
    /* Read the retained scene without selecting or seeking it. Virtual scenes
     * have no stored rows. Timing modes use the session's actor edit journal
     * unless the sink supplies an actor override. Audio timing omits captions.
     * Timing resets before admission and before decoding stored rows. Return
     * the decoder or sink status. */
    int mm_preview_session_presentation(const MMPreviewSession *, MMU32 type, MMU32 number, int mode,
                                         const MMPreviewSessionPresentationHost *,
                                         const MMPreviewOwnedPresentationOutput *);
    /* Load and publish the selected scene's owned playback captions and cues.
     * Failure clears playback presentation. Return 1, 0 on decode failure,
     * or -1 on allocation failure. */
    int mm_preview_session_load_playback_presentation(MMPreviewSession *, const MMPreviewSessionPresentationHost *);
    /* Read a saved thumbnail without changing selection or the playhead.
     * Virtual scenes and missing THUM links succeed without calling image.
     * An absent archive or non-scene type returns MM_SCENE_THUMBNAIL_ARGUMENT. */
    int mm_preview_session_thumbnail(const MMPreviewSession *, MMU32 type, MMU32 number, void (*begin)(void),
                                      void *context, MMSceneThumbnailImage *image);
    /* Resolve the cue in its current scene and report the resolved sound
     * number on failure. source publishes to the receiver after decoding. */
    int mm_preview_session_sound(MMPreviewSession *, const MMPreviewCue *, const MMPreviewAudioServices *,
                                 void (*source)(void *, MMI32), MMU32 *resolved);
    /* Optionally return the resolved native chunk number for diagnostics. */
    int mm_preview_session_sound_owned(MMPreviewSession *, const MMPreviewCue *, MMPreviewOwnedAudio *, MMU32 *resolved);
    /* Describe a cue for schedule and waveform reads. Successful reads share
     * cached metadata until the archive graph or WAVE measurement service
     * changes. Unavailable media still publishes a descriptor. Returns 1 on
     * publication, -1 for allocation failure, or -2 for a provider failure. */
    int mm_preview_session_sound_timing(MMPreviewSession *, const MMPreviewCue *, void *measure_context,
                                        MMPreviewWaveMeasure *, MMMovieAudioTiming *);
    struct MMMovieTitle;
    /* Read a counted MSND title through the selected cache's native codec.
     * A local scene child overrides the cue number. Missing titles clear out. */
    int mm_preview_session_sound_title(MMPreviewSession *, const MMPreviewCue *, struct MMMovieTitle *out);
    /* Copy the title to a native counted string with matching character units. */
    int mm_preview_session_sound_name(MMPreviewSession *, const MMPreviewCue *, const struct MMStringValue *out);
    /* A null tag selects the current root asset. A supplied tag resolves an
     * embedded or mounted background by its exact source and chunk key. */
    int mm_preview_session_background(MMPreviewSession *, const MMTag *, int replace,
                                      const struct MMBackgroundPreviewServices *);
#ifdef __cplusplus
}
#endif
#endif
