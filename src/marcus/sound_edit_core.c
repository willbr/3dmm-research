#include "sound_edit_core.h"
#include "archive_file.h"
#include "sound_catalog.h"
#include "mm/chunk_loading.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_sound.h"
#include "mm/movie_source_ids.h"
#include "mm/native_files.h"
#include "mm/preview_draft.h"
#include "mm/preview_frame.h"
#include "mm/preview_scene_sound.h"
#include "mm/preview_session.h"
#include "mm/sound_resource.h"
#include "sdl_wave.h"
#include <SDL3/SDL.h>
#include <string.h>

typedef struct MarcusSoundEditPlan
{
    MMU32 scene;
    MMMovieSoundArchiveCue cue;
    MMMovieSoundArchiveEdit values; /* Pointers are bound by the writer. */
    MMMovieTimingCue selected_actor_sound;
    size_t occurrence;
    int existing;
} MarcusSoundEditPlan;

static int same_actor_cue(const MMMovieTimingCue *left, const MMMovieTimingCue *right)
{
    return left->flags == right->flags && left->actor == right->actor && left->frame == right->frame &&
           left->style == right->style && left->motion_cel == right->motion_cel && left->source == right->source &&
           left->sound_type == right->sound_type && left->sound_number == right->sound_number &&
           left->child == right->child && left->volume == right->volume;
}

static int select_actor_cue(const MMMovieSoundSchedule *schedule, const MMMovieSoundSheetCue *entry,
                             MarcusSoundEditPlan *plan)
{
    MMMovieTimingScene origin;
    size_t i;
    if (entry->origin_scene >= mm_movie_sound_schedule_size(schedule))
        return 0;
    mm_movie_sound_schedule_source(schedule, entry->origin_scene, &origin);
    if (entry->source_row >= origin.cue_count || !same_actor_cue(&entry->source, origin.cues + entry->source_row))
        return 0;
    /* Equal cues retain event order in the scene's timing presentation. */
    for (i = 0; i < entry->source_row; ++i)
        if (same_actor_cue(origin.cues + i, &entry->source))
            ++plan->occurrence;
    plan->selected_actor_sound = entry->source;
    return 1;
}

/* Only READY publishes a plan. A missing cue returns FAILED without a message. */
static int plan_sound_edit(const MarcusSoundEditLive *live, const MarcusSoundChange *change,
                            const MarcusSoundOptions *options, MarcusSoundEditPlan *out, const char **message)
{
    MarcusSoundEditPlan plan = {0};
    const MarcusSoundAsset *asset = change->asset;
    const int music = options->style == MARCUS_SOUND_MUSIC;
    size_t scene = (size_t)live->selected;
    if (live->selected < 0 || options->volume < 0 || options->volume > 65536 ||
        options->style < MARCUS_SOUND_EFFECT || options->style > MARCUS_SOUND_MUSIC ||
        (options->loop != 0 && options->loop != 1) || (options->queue != 0 && options->queue != 1))
    {
        *message = "Choose a scene and valid sound settings.";
        return MARCUS_SOUND_EDIT_FAILED;
    }
    if (asset && music != (asset->style == MARCUS_SOUND_MUSIC))
    {
        *message = "Music uses MIDI; sampled sounds use Effects or Speech.";
        return MARCUS_SOUND_EDIT_FAILED;
    }
    if (!change->path && !asset)
    {
        const MMMovieSoundSheetCue *entry = marcus_sound_sheet_cue(live->sheet, change->row);
        const MMMovieTimingCue *cue;
        if (!entry)
            return MARCUS_SOUND_EDIT_FAILED;
        cue = &entry->source;
        scene = entry->origin_scene;
        plan.cue.actor_sound = (cue->flags & MM_TIMING_ACTOR_SOUND) != 0;
        plan.cue.queue = (cue->flags & MM_TIMING_QUEUE) != 0;
        if (!change->remove && music != (cue->style == MARCUS_SOUND_MUSIC))
        {
            *message = "Music uses MIDI; sampled sounds can switch between Effects and Speech.";
            return MARCUS_SOUND_EDIT_FAILED;
        }
        if (plan.cue.actor_sound && (options->frame != cue->frame || options->style != cue->style))
        {
            *message = "Actor sounds retain their animation binding and category.";
            return MARCUS_SOUND_EDIT_FAILED;
        }
        if (!change->remove && options->frame == cue->frame && options->volume == cue->volume &&
            options->style == cue->style && options->loop == ((cue->flags & MM_TIMING_LOOP) != 0) &&
            (!plan.cue.actor_sound || options->queue == plan.cue.queue))
            return MARCUS_SOUND_EDIT_UNCHANGED;
        if (plan.cue.actor_sound &&
            !select_actor_cue(mm_preview_session_seek_schedule(live->session), entry, &plan))
        {
            *message = "Cannot find the selected actor sound in the current movie timing.";
            return MARCUS_SOUND_EDIT_FAILED;
        }
        plan.existing = 1;
        plan.cue.frame = cue->frame;
        plan.cue.source = cue->source;
        plan.cue.actor = cue->actor;
        plan.cue.style = cue->style;
        plan.cue.cel = cue->motion_cel;
        plan.cue.child = cue->child;
        plan.cue.number = cue->sound_number;
    }
    if (scene >= live->count || options->frame < live->scenes[scene].first_frame || options->frame > live->scenes[scene].last_frame)
    {
        *message = "The cue frame must be inside its scene.";
        return MARCUS_SOUND_EDIT_FAILED;
    }
    plan.scene = (MMU32)live->scenes[scene].chunk;
    plan.values.frame = (MMI32)options->frame;
    plan.values.volume = (MMI32)options->volume;
    plan.values.style = options->style;
    plan.values.loop = options->loop;
    plan.values.queue = options->queue;
    plan.values.remove = change->remove;
    *out = plan;
    return MARCUS_SOUND_EDIT_READY;
}

static int apply_actor_sound(const MarcusSoundEditLive *live, const MarcusSoundEditPlan *plan,
                             const MarcusSoundEditHost *host, const char **message)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    MMMovieSoundArchiveEdit edit = plan->values;
    MMPreviewActorSoundDraft draft;
    MMMovieActorTrackEdit track = {0};
    MMPreviewTrackDraftArchive archive;
    int status, result = MARCUS_SOUND_EDIT_FAILED;

    track.file = marcus_stage_actor_track(host->scene_files.archive.temporary_parent, &profile, &archive);
    if (!track.file)
        return result;
    edit.cue = &plan->cue;
    status = mm_preview_store_actor_sound_draft(archive.path, archive.profile, archive.creator,
                                                live->session, plan->scene, &edit, &plan->selected_actor_sound,
                                                plan->occurrence, &draft);
    *message = marcus_sound_edit_error(status);
    if (*message)
        goto done;
    track.scene = plan->scene;
    track.actor = draft.actor;
    track.with_route = draft.with_route != 0;
    track.last = draft.last;
    status = marcus_publish_actor_track(live->sources, live->retail_source, &track, NULL, &host->track);
    if (status == MARCUS_TRACK_MEMORY)
        result = MARCUS_SOUND_EDIT_MEMORY;
    else if (status == MARCUS_TRACK_SOURCE)
        *message = "No actor track source IDs are available.";
    else if (status == MARCUS_TRACK_OK && host->archive.refresh_playback(host->archive.context))
        result = MARCUS_SOUND_EDIT_APPLIED;
done:
    marcus_file_lease_release(track.file);
    return result;
}

static const char *write_scene_sound(const MarcusSceneArchiveSource *, const MarcusSceneSoundFiles *,
    MMMovieSceneArchiveEdit *, const MarcusSoundEditPlan *, const MarcusSoundChange *);

static int apply_scene_sound(const MarcusSoundEditLive *live, const MarcusSoundChange *change,
                             const MarcusSoundEditPlan *plan, const MarcusSoundEditHost *host, const char **message)
{
    MMMovieSceneArchiveEdit edit = {0};
    MarcusSceneArchiveSource source;
    int status;

    edit.scene = plan->scene;
    if (!mm_movie_source_ids_take(live->sources, live->retail_source, &edit.source))
    {
        *message = "No scene sound source IDs are available.";
        return MARCUS_SOUND_EDIT_FAILED;
    }
    source = marcus_scene_archive_source(live->archives, live->added, edit.scene);
    *message = write_scene_sound(&source, &host->scene_files, &edit, plan, change);
    if (*message)
        return MARCUS_SOUND_EDIT_FAILED;
    status = marcus_publish_scene_archive(live->archives, &edit, &host->archive);
    marcus_file_lease_release(edit.file);
    if (status == MARCUS_SCENE_EDIT_MEMORY)
        return MARCUS_SOUND_EDIT_MEMORY;
    return status == MARCUS_SCENE_EDIT_OK ? MARCUS_SOUND_EDIT_APPLIED : MARCUS_SOUND_EDIT_FAILED;
}

int marcus_apply_sound_edit(const MarcusSoundEditLive *live, const MarcusSoundChange *change,
                            const MarcusSoundEditHost *host, int *added_row, const char **message)
{
    const MarcusSoundOptions *options = change->options;
    MarcusSoundOptions removed;
    MarcusSoundEditPlan plan;
    int status;

    *message = NULL;
    if (change->remove)
    {
        const MMMovieSoundSheetCue *entry = marcus_sound_sheet_cue(live->sheet, change->row);
        const MMMovieTimingCue *cue;
        if (!entry)
            return MARCUS_SOUND_EDIT_FAILED;
        cue = &entry->source;
        removed.frame = cue->frame;
        removed.volume = cue->volume;
        removed.style = cue->style;
        removed.loop = (cue->flags & MM_TIMING_LOOP) != 0;
        removed.queue = (cue->flags & MM_TIMING_QUEUE) != 0;
        options = &removed;
    }
    if (!options)
        return MARCUS_SOUND_EDIT_FAILED;
    status = plan_sound_edit(live, change, options, &plan, message);
    if (status != MARCUS_SOUND_EDIT_READY)
        return status;
    if (!host->track.cancel_previews(host->track.context))
        return MARCUS_SOUND_EDIT_FAILED;
    status = plan.cue.actor_sound ? apply_actor_sound(live, &plan, host, message) :
                                   apply_scene_sound(live, change, &plan, host, message);
    if (status == MARCUS_SOUND_EDIT_APPLIED && added_row)
        *added_row = marcus_sound_sheet_last(live->sheet, options->frame, options->style);
    return status;
}

static int preview_volume_valid(long volume)
{
    return volume >= 0 && volume <= 65536;
}

static MMPreviewCue preview_cue(MMI32 source, MMU32 number, int style, long volume)
{
    MMPreviewCue cue = {0};
    cue.source = source;
    cue.type = MM_SOUND_TYPE;
    cue.number = number;
    cue.style = style;
    cue.volume = (MMI32)volume;
    cue.motion_cel = -1;
    return cue;
}

int marcus_sound_asset_cue(MarcusSoundCatalog *catalog, int index, long volume, const MMI32 *retail_source,
                           MMPreviewCue *cue, const MarcusSoundPreviewHost *host)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    const MarcusSoundAsset *asset;
    MMU32 number;
    int style;
    int status;

    if (!preview_volume_valid(volume))
        return MARCUS_SOUND_PREVIEW_FAILED;
    status = marcus_sound_catalog_load(catalog, host->directory, &profile);
    if (status != MARCUS_SOUND_CATALOG_OK)
        return status == MARCUS_SOUND_CATALOG_MEMORY ? MARCUS_SOUND_PREVIEW_CATALOG_MEMORY : MARCUS_SOUND_PREVIEW_CATALOG_OPEN;
    asset = marcus_sound_catalog_asset(catalog, index);
    if (!asset)
        return MARCUS_SOUND_PREVIEW_ASSET;
    number = (MMU32)asset->chunk;
    style = asset->style;
    if (!host->mount_retail(host->context))
        return MARCUS_SOUND_PREVIEW_FAILED;
    *cue = preview_cue(*retail_source, number, style, volume);
    return MARCUS_SOUND_PREVIEW_OK;
}

int marcus_sound_preview_asset(MarcusSoundCatalog *catalog, int index, long volume, const MMI32 *retail_source,
                                const MarcusSoundPreviewHost *host)
{
    MMPreviewCue cue;
    const int status = marcus_sound_asset_cue(catalog, index, volume, retail_source, &cue, host);
    if (status != MARCUS_SOUND_PREVIEW_OK)
        return status;
    return host->play(host->context, &cue) ? MARCUS_SOUND_PREVIEW_OK : MARCUS_SOUND_PREVIEW_FAILED;
}

int marcus_sound_preview_row(const MarcusSoundSheet *sheet, int index, long volume, const MarcusSoundPreviewHost *host)
{
    const MMMovieSoundSheetCue *row = marcus_sound_sheet_cue(sheet, index);
    MMPreviewCue cue;

    if (!row || !preview_volume_valid(volume))
        return MARCUS_SOUND_PREVIEW_FAILED;
    cue = mm_preview_timing_native_cue(&row->source);
    cue.volume = (MMI32)volume;
    return host->play(host->context, &cue) ? MARCUS_SOUND_PREVIEW_OK : MARCUS_SOUND_PREVIEW_FAILED;
}

static const char *write_sound_preview(const char *candidate, const MMPrivateArchiveProfile *, const char *path,
                                       int style);

int marcus_sound_preview_file(const char *path, int style, long volume, MMMovieSourceIds *sources, MMI32 retail_source,
                               const MarcusSoundPreviewHost *host, const char **message)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    MarcusFileLease *file;
    MMI32 source;
    MMPreviewCue cue;
    int status = MARCUS_SOUND_PREVIEW_FAILED;

    *message = NULL;
    if (!path || !preview_volume_valid(volume))
        return MARCUS_SOUND_PREVIEW_FAILED;
    if (marcus_stage_lease(MARCUS_WORKING_MOVIE, NULL, NULL, NULL, &file) != MM_VMM_OK)
        return MARCUS_SOUND_PREVIEW_FAILED;
    *message = write_sound_preview(marcus_file_lease_path(file), &profile, path, style);
    if (*message)
        goto done;
    if (!mm_movie_source_ids_take(sources, retail_source, &source))
        status = MARCUS_SOUND_PREVIEW_SOURCE;
    else if (host->mount_file(host->context, source, file))
    {
        cue = preview_cue(source, 0, style, volume);
        if (host->play(host->context, &cue))
            status = MARCUS_SOUND_PREVIEW_OK;
    }
done:
    marcus_file_lease_release(file);
    return status;
}

static int read_audio(void *context, MMU32 offset, void *bytes, size_t count)
{
    SDL_IOStream *input = context;
    return SDL_SeekIO(input, offset, SDL_IO_SEEK_SET) == offset && SDL_ReadIO(input, bytes, count) == count;
}

#ifdef _WIN32
static int check_sound_units(void *context, const unsigned short *units, size_t count)
{
    (void)context;
    (void)units;
    (void)count;
    return 1;
}
#endif

static int sound_title(const char *path, const MMPrivateArchiveProfile *profile, unsigned char *wire, MMChunkNameValue *title)
{
    MMNativePathChar leaf_data[MM_STRING_MAX + 2];
    MMStringValue leaf = {0};

#ifdef _WIN32
    if (!mm_text_decode_utf8(path, strlen(path), NULL, check_sound_units))
        return 0;
#endif
    leaf.buffer = leaf_data;
    leaf.unit = sizeof(MMNativePathChar);
    /* Retain the legacy ANSI interpretation used by native sound chunk names. */
    return mm_native_archive_filename(path, NULL, &leaf) &&
           mm_chunk_name_encode(&leaf, profile->encoding, wire, MM_CHUNK_NAME_WIRE_BYTES, title);
}

static int sound_path_is_midi(const char *path)
{
    const char *leaf = path;
    const char *p, *extension;
#ifdef _WIN32
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':')
        leaf += 2;
#endif
    for (p = leaf; *p; ++p)
        if (mm_native_is_separator((MMNativePathChar)*p))
            leaf = p + 1;
    extension = strrchr(leaf, '.');
    return extension && extension != leaf &&
           (!SDL_strcasecmp(extension, ".mid") || !SDL_strcasecmp(extension, ".midi"));
}

static const char *import_sound(MMPrivateArchive *file, const char *path, const MMPrivateArchiveProfile *profile,
                                int style, MMU32 *sound)
{
    unsigned char wire[MM_CHUNK_NAME_WIRE_BYTES];
    MMChunkNameValue title;
    SDL_IOStream *input;
    const char *error = NULL;
    Sint64 length;
    int midi, written;
    if (!sound_title(path, profile, wire, &title))
        return "Invalid sound file path.";
    input = SDL_IOFromFile(path, "rb");
    if (!input)
        return "Cannot open the audio file.";
    length = SDL_GetIOSize(input);
    midi = sound_path_is_midi(path);
    if (length <= 0 || length > 64 * 1024 * 1024L)
        error = "Audio files must be between 1 byte and 64 MiB.";
    else if (midi != (style == MARCUS_SOUND_MUSIC))
        error = "Music cues use MIDI files; WAV/MP3 audio uses Effects or Speech.";
    else
    {
        const MMArchiveWriter writer = mm_private_archive_writer(file);
        MMSoundImportSource source = {0};
        source.stream.context = input;
        source.stream.length = (MMU32)length;
        source.stream.read_at = read_audio;
        source.name = title;
        source.midi = midi;
        source.wave = mm_sdl_wave_import;
        written = mm_sound_import(&source, style, sound, &writer);
        if (midi && written == MM_SOUND_BAD_MIDI)
            error = "Cannot import this MIDI file.";
        else if (!midi && written == MM_WAVE_BAD_AUDIO)
            error = "Cannot decode this WAV or MP3 file.";
        else if (written <= 0)
            error = "Cannot encode this sound in the native movie format.";
    }
    SDL_CloseIO(input);
    return error;
}

const char *marcus_sound_edit_error(int status)
{
    static const char *const messages[] = {
        NULL,
        "Cannot find movie root.",
        "Cannot link imported sound.",
        "Cannot retain imported sound.",
        "Cannot read scene sound events.",
        "Invalid scene events.",
        "Cannot decode or encode the scene sound packet.",
        "The sound cue could not be found.",
        "Cannot allocate the sound edit.",
        "Cannot write scene sound events.",
        "Cannot link scene sound events.",
        "Cannot read sound owner.",
        "Cannot read actor sound track.",
        "Cannot write actor sound events.",
        "Cannot copy sound owner or its children.",
        "Cannot link sound owner."
    };
    if (status < 0 || (size_t)status >= sizeof(messages) / sizeof(*messages))
        return "Cannot apply the native sound edit.";
    return messages[status];
}

static const char *write_scene_sound(const MarcusSceneArchiveSource *source, const MarcusSceneSoundFiles *host,
    MMMovieSceneArchiveEdit *draft, const MarcusSoundEditPlan *plan, const MarcusSoundChange *change)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    const MarcusSceneArchiveFiles *files = &host->archive;
    const MMMovieSceneArchiveEdit *prior = source->mounted;
    MarcusFileLease *candidate;
    MMPrivateArchive *file = marcus_scene_archive_stage(source, files, &profile, &candidate);
    MMPrivateArchive *base = NULL;
    const char *error = NULL;
    MMU32 added = 0;
    if (!file)
        return "Cannot open the scene sound draft.";
    if (!prior)
    {
        const char *path = marcus_scene_archive_path(source, files);
        if (path && *path)
            base = mm_native_private_archive_open_utf8(path, MM_PRIVATE_ARCHIVE_READ, &profile);
        if (!path || (*path && !base))
            error = "Cannot open the authored scene for editing.";
    }
    if (!error && change->asset)
    {
        const char *path = host->library_path;
        MMPrivateArchive *library = path ? mm_native_private_archive_open_utf8(path, MM_PRIVATE_ARCHIVE_READ, &profile) : NULL;
        if (!library || !mm_private_archive_copy(library, file, MM_SOUND_TYPE, change->asset->chunk, 0, &added))
            error = "Cannot copy the selected built-in sound.";
        mm_private_archive_close(library);
    }
    else if (!error && change->path)
        error = import_sound(file, change->path, &profile, plan->values.style, &added);
    if (!error)
    {
        MMMovieSoundArchiveEdit edit = plan->values;
        const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
        const MMMovieArchiveEditor saved = base ? mm_private_archive_editor(base) : editor;
        edit.cue = plan->existing ? &plan->cue : NULL;
        edit.added = change->path || change->asset ? &added : NULL;
        error = marcus_sound_edit_error(mm_scene_sound_draft_write(&editor, base ? &saved : NULL, plan->scene,
            prior ? &prior->chunk : NULL, prior ? prior->source : 0, draft->source, &edit, &draft->chunk));
    }
    if (!error && !mm_private_archive_save(file, MM_SOUND_CREATOR))
        error = "Cannot save sound edits.";
    mm_private_archive_close(file);
    mm_private_archive_close(base);
    if (error)
        marcus_file_lease_release(candidate);
    else
        draft->file = candidate;
    return error;
}

static const char *write_sound_preview(const char *candidate, const MMPrivateArchiveProfile *profile, const char *path,
                                       int style)
{
    MMPrivateArchive *file = mm_native_private_archive_open_utf8(candidate, MM_PRIVATE_ARCHIVE_CREATE, profile);
    const char *error;
    MMU32 sound = 0;
    if (!file)
        return "Cannot prepare this audio file.";
    error = import_sound(file, path, profile, style, &sound);
    if (!error && (sound != 0 || !mm_private_archive_save(file, MM_SOUND_CREATOR)))
        error = "Cannot prepare this audio file.";
    mm_private_archive_close(file);
    return error;
}
