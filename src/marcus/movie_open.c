#include "movie_open.h"
#include "archive_file.h"
#include "sound_sheet.h"
#include "storyboard_store.h"
#include "waveform_core.h"
#include "mm/collections.h"
#include "mm/content_vfs.h"
#include "mm/movie_scene.h"
#include "mm/movie_undo.h"
#include "mm/native_text.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include "mm/preview_session.h"
#include "mm/scene_data.h"
#include "mm/vmm_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MovieRead
{
    MarcusMovieOpen *movie;
    MMMovieSourceIds *source_ids;
    MarcusSceneRows *scenes;
    MarcusActorNames *names;
    int memory;
} MovieRead;

void marcus_movie_open_input_close(MarcusMovieOpenInput *input)
{
    mm_vmm_dependency_list_close(input->dependencies);
    marcus_file_lease_release(input->archive);
    marcus_file_lease_release(input->selected);
    memset(input, 0, sizeof(*input));
}

static MMVmmResult prepare_bundle(MarcusMovieOpenInput *input, const MarcusMoviePaths *paths,
                                  const MMVmmFileBundle *bundle, const MarcusMovieInputServices *services)
{
    const char *parent = services->temporary_directory(services->context);
    const char *archive = paths->path;
    MMVmmWork *work;
    MMVmmResult result;
    if (!parent)
        return MM_VMM_WORK_DIRECTORY;
    work = mm_vmm_work_create(parent, "marcus-content-", &result);
    if (!work)
        return result;
    if (!services->mount_packages(services->context, input->dependencies, work))
        result = MM_VMM_READ_FAILED;
    if (result == MM_VMM_OK && !*paths->content_origin)
    {
        MMVmmSourceRange range;
        result = mm_vmm_source_open_range(bundle->source, bundle->ranges.movie_offset, bundle->ranges.movie_length, &range);
        if (result == MM_VMM_OK)
        {
            const MMVmmReader reader = mm_vmm_source_range_reader(&range);
            result = mm_vmm_work_stage_movie(work, &reader, &archive);
            mm_vmm_source_range_close(&range);
        }
    }
    if (result == MM_VMM_OK)
    {
        input->archive = marcus_file_lease_take_movie_work(work, archive, input->selected);
        return input->archive ? MM_VMM_OK : MM_VMM_NO_MEMORY;
    }
    mm_vmm_work_close(work);
    return result;
}

MMVmmResult marcus_movie_open_input(MarcusMovieOpenInput *out, const MarcusFileLease *selected,
                                   const MarcusMovieInputServices *services)
{
    const MarcusMoviePaths *paths = marcus_file_lease_movie_paths(selected);
    const char *source = *paths->content_origin ? paths->content_origin : paths->path;
    MarcusMovieOpenInput input = {0};
    MMVmmFileBundle bundle = {0};
    MMVmmResult result = *source ? mm_vmm_open_retained_file(source, MM_VMM_OUTPUT_ENTRY_LIMIT, 0, &bundle)
                                : MM_VMM_NOT_BUNDLE;
    input.selected = marcus_file_lease_pin(selected);
    if (result == MM_VMM_OK)
    {
        input.bundled = 1;
        input.dependencies = bundle.ranges.dependencies;
        result = prepare_bundle(&input, paths, &bundle, services);
        mm_vmm_source_close(bundle.source);
    }
    else if (result == MM_VMM_NOT_BUNDLE)
    {
        input.dependencies = mm_vmm_dependency_list_create(mm_vmm_source_close);
        input.archive = marcus_file_lease_pin(input.selected);
        result = input.dependencies &&
                 mm_vmm_dependency_list_add_library(input.dependencies, mm_vmm_library_name(MM_VMM_BASE_LIBRARY))
                     ? MM_VMM_OK : MM_VMM_NO_MEMORY;
    }
    if (result == MM_VMM_OK)
        *out = input;
    else
        marcus_movie_open_input_close(&input);
    return result;
}

void marcus_movie_state_init(MarcusMovieState *state)
{
    memset(state, 0, sizeof(*state));
    state->retail_source = MM_MOVIE_RETAIL_SOURCE_ID;
    state->orbit_object = -1;
}

int marcus_movie_read_info(const MMPreviewSession *session, const MarcusSceneRows *scenes,
                            const MMPreviewObjectRows *objects, const MarcusSoundSheet *sounds, MarcusInfo *info)
{
    const MMPreviewLiveStatus *status = mm_preview_frame_asset_status(session);
    if (!info || session->playback.selected < 0)
        return 0;
    info->scene = session->playback.selected;
    info->scene_count = (int)scenes->count;
    info->object_count = (int)objects->count;
    info->first_frame = status->first;
    info->last_frame = status->last;
    info->frame = status->frame;
    info->camera = status->current_camera;
    info->camera_count = status->camera_count;
    info->sound_count = (int)sounds->model.cue_count;
    info->sound_track_count = (int)sounds->model.track_count;
    return 1;
}

int marcus_movie_ensure_resources(MarcusMovieState *state, int (*open_resources)(void *), void *context)
{
    if (!state->resources_ready && !open_resources(context))
        return 0;
    state->resources_ready = 1;
    return 1;
}

int marcus_movie_mount_archive(void *context, MMI32 source, const char *path, int *added)
{
    MarcusPreviewArchiveMount *mount = context;
    MMPreviewSession *session = *mount->session;
    const MMU32 before = session->mount_count;
    mount->status = mm_preview_session_add(session, source, path, strlen(path), mount->services);
    if (mount->status != MM_PREVIEW_SESSION_OK)
        return 0;
    *added = before != session->mount_count;
    return 1;
}

static MMMovieMountResult mount_source(const MarcusMovieSources *sources, const char *name, MMI32 id)
{
    return mm_movie_content_mount_source(sources->content(sources->context), name, id,
                                         sources->archive, sources->archive_context, NULL);
}

static void sources_changed(void *context)
{
    const MarcusMovieSources *sources = context;
    sources->retire_timing(sources->context);
    marcus_waveform_cache_clear(sources->waveforms);
}

static int mount_generated_archive(void *context, MMI32 source, const char *path, int *added)
{
    const MarcusMovieSources *sources = context;
    return sources->archive(sources->archive_context, source, path, added);
}

static int mount_generated_file(void *context, MMI32 source, const void *file, int *added)
{
    const char *path = marcus_file_lease_path(file);
    return path && mount_generated_archive(context, source, path, added);
}

static int prepare_generated_source(void *context, const char *name, const MMVfs **content)
{
    const MarcusMovieSources *sources = context;
    if (!sources->prepare_source(sources->context, name))
        return 0;
    *content = sources->content(sources->context);
    return 1;
}

MMMovieMountResult marcus_movie_mount_generated(MarcusMovieSources *sources, MMMovieSourceIds *ids, MMI32 source, void *file)
{
    MMMovieGeneratedMount mount = {0};
    mount.context = sources;
    mount.same_file = sources->same_file;
    mount.retain_file = marcus_file_lease_services()->retain;
    mount.mount_file = mount_generated_file;
    mount.prepare_source = prepare_generated_source;
    mount.mount_archive = mount_generated_archive;
    mount.sources_changed = sources_changed;
    return mm_movie_content_mount_generated(ids, source, file, marcus_file_lease_generated(file), &mount);
}

MMMovieMountResult marcus_movie_ensure_retail(MarcusMovieState *state, const MarcusRetailServices *host)
{
    MMMovieMountResult result;
    if (!marcus_movie_ensure_resources(state, host->open_resources, host->sources->context))
        return MM_MOVIE_MOUNT_FAILED;
    if (state->retail_prepared)
        return MM_MOVIE_MOUNT_OK;
    result = mount_source(host->sources, MM_MOVIE_RETAIL_SOURCE_NAME, state->retail_source);
    if (result == MM_MOVIE_MOUNT_OK)
    {
        sources_changed(host->sources);
        state->retail_prepared = 1;
    }
    return result;
}

static int keep_framing(MarcusMovieOpenMode mode)
{
    return mode == MARCUS_RESTORE_BASE;
}

static void swap_document(const MarcusMovieDocumentView *live, const MarcusMovieDocumentView *staged)
{
    const MarcusSceneRows scenes = *live->scenes;
    const MarcusSceneRows base_scenes = *live->base_scenes;
    const MMMovieSceneOrder base_order = *live->base_order;
    const MMPreviewObjectRows objects = *live->objects;
    const MarcusSoundSheet sound_sheet = *live->sound_sheet;
    mm_movie_source_ids_swap(live->sources, staged->sources);
    *live->scenes = *staged->scenes;
    *staged->scenes = scenes;
    *live->base_scenes = *staged->base_scenes;
    *staged->base_scenes = base_scenes;
    *live->base_order = *staged->base_order;
    *staged->base_order = base_order;
    *live->objects = *staged->objects;
    *staged->objects = objects;
    marcus_actor_names_swap(live->names, staged->names);
    marcus_actor_names_swap(live->base_names, staged->base_names);
    *live->sound_sheet = *staged->sound_sheet;
    *staged->sound_sheet = sound_sheet;
    live->state->edit_ids = staged->state->edit_ids;
    live->state->resources_ready = staged->state->resources_ready;
    live->state->retail_prepared = staged->state->retail_prepared;
    live->state->retail_source = staged->state->retail_source;
}

void marcus_movie_open_publish(MarcusMovieOpenMode mode, const MarcusMovieDocumentView *live,
                               const MarcusMovieDocumentView *staged, const MarcusMoviePublication *host)
{
    host->retire_workers(host->context);
    host->swap_host_document(host->context);
    swap_document(live, staged);
    host->clear_animations(host->context);
    marcus_waveform_cache_clear(host->waveforms);
    mm_movie_placement_clear(host->placements);
    mm_preview_owned_frame_clear(host->frame);
    mm_preview_owned_frame_clear(host->camera_thumbnail);
    mm_preview_owned_frame_clear(host->scene_thumbnail);
    mm_preview_owned_frame_clear(host->storyboard_frame);
    mm_preview_owned_frame_clear(host->actor_preview);
    host->bind_fonts(host->context);
    mm_preview_session_reset_playback(host->preview);
    mm_graphics_movie_frames_forget(&host->preview->playback.presentation.frames);
    if (!keep_framing(mode))
    {
        host->reset_mix(host->context);
        live->state->inspection_lens.matched = 0;
        live->state->orbit_object = -1;
    }
    if (mode == MARCUS_OPEN_MOVIE)
    {
        marcus_snapshot_clear(host->undo);
        live->state->modified = 0;
    }
    ++live->state->document;
}

void marcus_movie_open_init(MarcusMovieOpen *movie)
{
    memset(movie, 0, sizeof(*movie));
    mm_storage_init(&movie->sources, NULL);
    movie->retail_source = MM_MOVIE_RETAIL_SOURCE_ID;
}

static const MarcusMovieSource *movie_sources(const MarcusMovieOpen *movie)
{
    return (const MarcusMovieSource *)movie->sources.buffers[0].data;
}

int marcus_movie_open_begin(MarcusMovieOpenMode mode, const MMArchiveMovieIds *live_ids, MMI32 live_source_cursor,
                            const MarcusMovieDocumentView *staged, void *context, void (*retain_journals)(void *))
{
    const MMArchiveMovieIds empty = {0};
    if (mode == MARCUS_RELOAD_MOVIE)
        retain_journals(context);
    staged->state->edit_ids = empty;
    if (mode == MARCUS_RELOAD_MOVIE || mode == MARCUS_RESTORE_BASE)
    {
        staged->state->edit_ids = *live_ids;
        mm_movie_source_ids_limit(staged->sources, live_source_cursor);
    }
    return keep_framing(mode);
}

int marcus_movie_open_admit(const MarcusMovieOpen *movie, MarcusMovieState *staged, MarcusMovieOpenMode mode,
                            MMI32 live_scene, int has_movie,
                            const MarcusMovieAdmission *host)
{
    const MarcusMovieSource *sources = movie_sources(movie);
    const MMI32 scene = mode == MARCUS_RELOAD_MOVIE ? live_scene : has_movie ? 0 : -1;
    unsigned flags = MM_MOVIE_SCENE_INITIAL;
    MMU32 i;
    staged->resources_ready = 1;
    staged->retail_prepared = movie->retail_prepared != 0;
    staged->retail_source = movie->retail_source;
    for (i = 0; i < movie->source_count; ++i)
    {
        const MMMovieMountResult result = mount_source(host->sources, sources[i].name, sources[i].id);
        if (result == MM_MOVIE_MOUNT_MEMORY)
            return MARCUS_MOVIE_ADMIT_MEMORY;
        if (result != MM_MOVIE_MOUNT_OK && result != MM_MOVIE_MOUNT_EMPTY)
            return MARCUS_MOVIE_ADMIT_FAILED;
    }
    if (mode == MARCUS_RELOAD_MOVIE)
    {
        if (!host->apply_edits(host->context))
            return MARCUS_MOVIE_ADMIT_FAILED;
    }
    else if (!host->mount_boards(host->context))
        return MARCUS_MOVIE_ADMIT_FAILED;
    if (keep_framing(mode))
        flags |= MM_MOVIE_SCENE_KEEP_FRAMING;
    return scene < 0 || host->select(host->context, scene, flags) ? MARCUS_MOVIE_ADMIT_OK : MARCUS_MOVIE_ADMIT_FAILED;
}

void marcus_movie_open_dispose(MarcusMovieOpen *movie)
{
    const MarcusMovieSource *sources = movie_sources(movie);
    MMU32 i;
    for (i = 0; i < movie->source_count; ++i)
        free(sources[i].name);
    mm_storage_dispose(&movie->sources);
    movie->source_count = 0;
}

static int read_source(void *context, const MMMovieSourceName *source, const MMArchiveNameView *name)
{
    MovieRead *read = context;
    MarcusMovieOpen *movie = read->movie;
    MMArray array = {0};
    MarcusMovieSource row;
    char key[MM_MOVIE_SOURCE_NAME_BYTES];
    row.name_bytes = name->bytes;
    if (mm_movie_source_ids_add(read->source_ids, source->id, NULL) == MM_MOVIE_SOURCE_ID_MEMORY ||
        !(row.name = malloc(row.name_bytes + 1)))
    {
        read->memory = 1;
        return 0;
    }
    row.id = source->id;
    memcpy(row.name, name->text, row.name_bytes + 1);
    array.storage = &movie->sources;
    array.width = sizeof(row);
    array.count = movie->source_count;
    array.free_count = -1;
    movie->sources.min_grow[0] = movie->sources.buffers[0].capacity / 2;
    if (mm_array_add(&array, &row, NULL) != MM_STORAGE_OK)
    {
        free(row.name);
        read->memory = 1;
        return 0;
    }
    movie->source_count = array.count;
    if (!movie->retail_prepared && mm_vfs_source_key_counted(row.name, row.name_bytes, key, sizeof(key)) &&
        !strcmp(key, MM_MOVIE_RETAIL_SOURCE_NAME))
    {
        movie->retail_prepared = 1;
        movie->retail_source = source->id;
    }
    return 1;
}

static int read_scene(void *context, MMU32 slot, const MMMovieSessionScene *scene, const MMArchiveNameView *name)
{
    MovieRead *read = context;
    MarcusSceneRows *scenes = read->scenes;
    const size_t index = scenes->count;
    size_t bytes = name->bytes;
    MarcusScene *row;
    (void)slot;
    scenes->storage.min_grow[0] = scenes->storage.buffers[0].capacity / 2;
    if (!marcus_scene_rows_resize(scenes, index + 1))
    {
        read->memory = 1;
        return 0;
    }
    row = (MarcusScene *)scenes->storage.buffers[0].data + index;
    memset(row, 0, sizeof(*row));
    row->chunk = scene->number;
    row->first_frame = scene->first_frame;
    row->last_frame = scene->last_frame;
    row->transition = scene->transition;
    if (bytes >= sizeof(row->name))
    {
        bytes = sizeof(row->name) - 1;
        while (bytes && ((unsigned char)name->text[bytes] & 0xc0) == 0x80)
            --bytes;
    }
    if (bytes)
        memcpy(row->name, name->text, bytes);
    else
        sprintf(row->name, "Scene %lu", (unsigned long)(index + 1));
    return 1;
}

static int read_actor(void *context, MMI32 actor, const void *text, MMU32 units, const MMArchiveNameView *name)
{
    MovieRead *read = context;
    (void)text;
    (void)units;
    if (marcus_actor_names_set(read->names, actor, name->text, name->bytes))
        return 1;
    read->memory = 1;
    return 0;
}

static const char *read_directory(MarcusMovieOpen *movie, MMArchiveReader *reader, const MarcusMovieDocumentView *staged,
                                  const MMPrivateArchiveProfile *profile, const struct MMTextHost *text)
{
    static const MMArchiveMovieOpenSink callbacks = {{NULL, NULL, read_scene, read_source, NULL, NULL}, read_actor};
    MMArchiveMovieOpenSink sink = callbacks;
    MMArchiveDirectoryError detail;
    MMArchiveMovieIds authored_ids;
    const MMChunkTitleIO titles = mm_native_archive_title_codec(profile);
    MarcusSceneRows *scenes = staged->base_scenes;
    MMArchiveNameProfile display;
    MarcusSceneRows prepared;
    MovieRead read;
    const char *problem = NULL;
    int status;
    if (!marcus_scene_rows_init(&prepared, &scenes->storage.allocator))
        return "Insufficient memory to read the movie directory.";
    display.titles = &titles;
    display.text = text;
    display.unit = profile->unit;
    display.display_encoding = profile->encoding;
    read.movie = movie;
    read.source_ids = staged->sources;
    read.scenes = &prepared;
    read.names = staged->base_names;
    read.memory = 0;
    sink.directory.context = &read;
    sink.directory.names = &display;
    status = mm_archive_reader_scene_order(reader, &sink, staged->base_order, &authored_ids, &detail);
    if (read.memory || status == MM_ARCHIVE_DIRECTORY_MEMORY)
        problem = "Insufficient memory to read the movie directory.";
    else if (status != MM_ARCHIVE_DIRECTORY_OK)
        problem = marcus_archive_directory_error(status, detail.payload_status);
    else if (!movie->retail_prepared && !mm_movie_source_ids_retail_alias(staged->sources, &movie->retail_source))
        problem = "No retail source ID is available.";
    else
    {
        const MarcusSceneRows previous = *scenes;
        mm_archive_movie_ids_merge(&staged->state->edit_ids, &authored_ids);
        *scenes = prepared;
        prepared = previous;
    }
    marcus_scene_rows_dispose(&prepared);
    return problem;
}

typedef struct BoardPreparation
{
    const MarcusMoviePreparation *host;
    MMMovieSourceIds *sources;
    MMI32 retail_source;
    const char *problem;
    int rebuilt;
} BoardPreparation;

static int rebuild_board(void *context, MMU32 scene, const MarcusBoardWire *board)
{
    BoardPreparation *prepare = context;
    MMI32 source;
    if (!mm_movie_source_ids_take(prepare->sources, prepare->retail_source, &source))
    {
        prepare->problem = "No background source IDs are available.";
        return 0;
    }
    if (!prepare->host->rebuild_board(prepare->host->context, scene, source, board))
        return 0;
    prepare->rebuilt = 1;
    return 1;
}

const char *marcus_movie_open_prepare(MarcusMovieOpen *movie, MMArchiveReader *reader, MarcusMovieOpenMode mode,
                                     const MarcusMovieDocumentView *staged, const MarcusMoviePreparation *host)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    const char *problem = read_directory(movie, reader, staged, &profile, mm_native_text_host());
    const MarcusMovieSource *sources;
    BoardPreparation boards;
    MMU32 i;
    int status;
    if (problem)
        return problem;
    if (!marcus_scene_rows_copy(staged->scenes, staged->base_scenes) ||
        !marcus_actor_names_copy(staged->names, staged->base_names))
        return "Insufficient memory to prepare the movie directory.";
    sources = movie_sources(movie);
    for (i = 0; i < movie->source_count; ++i)
        if (!host->prepare_source(host->context, sources + i))
            return "Cannot prepare movie content.";
    if (mode == MARCUS_RELOAD_MOVIE)
        return NULL;

    boards.host = host;
    boards.sources = staged->sources;
    boards.retail_source = movie->retail_source;
    boards.problem = NULL;
    boards.rebuilt = 0;
    status = marcus_board_read_archive(reader, rebuild_board, &boards);
    if (boards.problem)
        return boards.problem;
    if (status == MARCUS_BOARD_WIRE_OK && boards.rebuilt && !host->attach_boards(host->context))
        status = MARCUS_BOARD_READ_STOPPED;
    return marcus_board_read_error(status);
}
