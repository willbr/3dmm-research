#include "archive_file.h"
#include "archive_diagnostics.h"
#include "journal_owner.h"
#include "player.h"
#include "sound_edit_core.h"
#include "storyboard_export.h"
#include "storyboard_store.h"
#include "mm/actor_archive.h"
#include "mm/caption_edit.h"
#include "mm/chunk_ops.h"
#include "mm/collections.h"
#include "mm/file_diagnostics.h"
#include "mm/movie_data.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_sound_archive.h"
#include "mm/movie_title.h"
#include "mm/native_files.h"
#include "mm/native_movie_publish.h"
#include "mm/native_path.h"
#include "mm/native_stage.h"
#include "mm/native_text.h"
#include "mm/scene_data.h"
#include "mm/string_ops.h"
#include "mm/text.h"
#include "mm/text_resource.h"
#include "mm/vxp_diagnostics.h"
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

MMPrivateArchiveProfile marcus_archive_profile(void)
{
#ifdef MAC
    const int mac = 1;
#else
    const int mac = 0;
#endif
#ifdef UNICODE
    const int wide = 1;
#else
    const int wide = 0;
#endif
#ifdef CHUNK_BIG_INDEX
    const int expanded = 1;
#else
    const int expanded = 0;
#endif
#ifdef DEBUG
    const int trash_unused = 1;
#else
    const int trash_unused = 0;
#endif
    return mm_native_archive_platform_profile(mac, wide, expanded, trash_unused);
}

static MMArchiveReaderOptions archive_options(const MMPrivateArchiveProfile *profile)
{
    MMArchiveReaderOptions options = {0};
    options.max_packed_bytes = 0x7fffffffUL;
    options.max_string_bytes = 64UL * 1024UL * 1024UL;
    options.encoding = profile->encoding;
    options.convert = profile->convert;
    options.legacy_name = profile->legacy_name;
    return options;
}

int marcus_archive_input_open_profile(MMNativeArchiveInput *input, const char *path, const MMPrivateArchiveProfile *profile)
{
    const MMArchiveReaderOptions options = archive_options(profile);
    return mm_native_archive_input_open_utf8(input, path, profile->expanded, MM_CHUNK_NAME_WIRE_BYTES, &options);
}

char *marcus_archive_child_path(const char *directory, const char *leaf)
{
    const size_t length = strlen(directory);
    char separator[2] = {0};
    char *path;
    int join = length && !mm_native_is_separator((MMNativePathChar)directory[length - 1]);
#ifdef _WIN32
    /* A bare drive refers to that drive's current directory. */
    if (length == 2 && directory[1] == ':' &&
        ((directory[0] >= 'A' && directory[0] <= 'Z') || (directory[0] >= 'a' && directory[0] <= 'z')))
        join = 0;
#endif
    if (join)
        separator[0] = (char)mm_native_separator();
    return SDL_asprintf(&path, "%s%s%s", directory, separator, leaf) >= 0 ? path : NULL;
}

MarcusFileLease *marcus_archive_stage_text(const char *temporary_parent, const MMPrivateArchiveProfile *profile,
                                           const MMTextAuthorName *name, const MMTextDescriptor *text)
{
    MarcusFileLease *file;
    MMPrivateArchive *archive;

    if (marcus_stage_lease(MARCUS_WORKING_MOVIE, temporary_parent, NULL, NULL, &file) != MM_VMM_OK)
        return NULL;
    archive = mm_native_private_archive_open_utf8(marcus_file_lease_path(file), MM_PRIVATE_ARCHIVE_CREATE, profile);
    if (archive)
    {
        const int saved = mm_private_archive_store_text_draft(archive, name, text, MM_MOVIE_CREATOR);
        mm_private_archive_close(archive);
        if (saved)
            return file;
    }
    marcus_file_lease_release(file);
    return NULL;
}

MMPrivateArchive *marcus_archive_open_draft(const MarcusArchiveDrafts *drafts, const void *file)
{
    const char *path = marcus_file_lease_path(file);
    return path ? mm_native_private_archive_open_utf8(path, MM_PRIVATE_ARCHIVE_READ, drafts->profile) : NULL;
}

typedef struct ArchiveName
{
    const MMTextHost *text;
    char *output;
    size_t available;
    int whole_characters;
} ArchiveName;

static int write_archive_name(void *p, const char *bytes, size_t count)
{
    ArchiveName *name = p;
    if (count > name->available)
    {
        if (name->whole_characters)
            name->available = 0;
        count = name->available;
    }
    memcpy(name->output, bytes, count);
    name->output += count;
    name->available -= count;
    *name->output = '\0';
    return 1;
}

static int encode_archive_text(ArchiveName *name, const void *text, size_t bytes, int encoding)
{
    unsigned short utf16[MM_STRING_MAX];
    const size_t units = mm_text_utf16(name->text, text, bytes, encoding, utf16, sizeof(utf16) / sizeof(*utf16));
    return mm_text_encode_utf8(utf16, units, name, write_archive_name);
}

size_t marcus_archive_name_utf8(MMArchiveReader *reader, MMU32 position, const MMPrivateArchiveProfile *profile,
                                const MMTextHost *text, char *output, size_t capacity, int whole_characters)
{
    ArchiveName name;
    MMMovieTitle title;
    const MMChunkTitleIO codec = mm_native_archive_title_codec(profile);
    if (!capacity)
        return 0;
    name.text = text;
    name.output = output;
    name.available = capacity - 1;
    name.whole_characters = whole_characters;
    *output = '\0';
    if (!mm_movie_title_init(&title, profile->unit) || !mm_archive_reader_title(reader, position, &title, &codec) ||
        encode_archive_text(&name, mm_movie_title_text(&title), title.count * title.unit, codec.encoding) != 1)
    {
        memset(output, 0, capacity);
        return 0;
    }
    return (size_t)(name.output - output);
}

const char *marcus_archive_directory_error(int status, int payload)
{
    switch (status)
    {
    case MM_ARCHIVE_DIRECTORY_ROOT: return "Invalid or unsupported record header.";
    case MM_ARCHIVE_DIRECTORY_SCENE: return "The movie has an invalid scene link or header.";
    case MM_ARCHIVE_DIRECTORY_SCENE_NAME: return "Movie scene is missing from the index.";
    case MM_ARCHIVE_DIRECTORY_SOURCE_LINK: return "The movie has an invalid source table link.";
    case MM_ARCHIVE_DIRECTORY_SOURCE_LIMIT: return "Source table exceeds this session's preview budget.";
    case MM_ARCHIVE_DIRECTORY_SOURCE_TABLE: return "Invalid movie source table.";
    case MM_ARCHIVE_DIRECTORY_SOURCE_ROW: return "Cannot read a movie source name.";
    case MM_ARCHIVE_DIRECTORY_MEMORY: return "Insufficient memory to read the movie directory.";
    case MM_ARCHIVE_DIRECTORY_INDEX: return "Cannot read the movie chunk index.";
    case MM_ARCHIVE_DIRECTORY_NO_SCENES: return "This document contains no movie scenes.";
    case MM_ARCHIVE_DIRECTORY_ROLLCALL: return "The movie roll-call record is invalid.";
    case MM_ARCHIVE_DIRECTORY_ROLLCALL_LIMIT: return "The movie roll-call table has too many entries.";
    case MM_ARCHIVE_DIRECTORY_PAYLOAD:
        switch (payload)
        {
        case MM_ARCHIVE_INVALID_POSITION: return "Chunk index is out of range.";
        case MM_ARCHIVE_MISSING_PAYLOAD: return "Cannot read this chunk.";
        case MM_ARCHIVE_BAD_PACKED_HEADER: return "Invalid compressed payload header.";
        case MM_ARCHIVE_PACKED_LIMIT: return "Packed payload exceeds this session's decode budget.";
        case MM_ARCHIVE_DECODE_FAILED: return "Cannot decode this payload.";
        case MM_ARCHIVE_INVALID_RECORD: return "Invalid or unsupported record header.";
        case MM_ARCHIVE_WRONG_TYPE: return "This chunk is not a General String Table.";
        case MM_ARCHIVE_STRING_LIMIT: return "String table exceeds this session's preview budget.";
        case MM_ARCHIVE_INVALID_STRINGS: return "Invalid or unsupported General String Table.";
        case MM_ARCHIVE_MEMORY: return "Insufficient memory to read the movie directory.";
        default: return "The legacy reader rejected this payload.";
        }
    default: return "Movie source names cannot be decoded.";
    }
}

typedef struct ActorArchives
{
    MMPrivateArchive *source, *destination;
} ActorArchives;

static int copy_actor_asset(void *p, MMU32 type, MMU32 number, MMU32 *copied)
{
    const ActorArchives *archives = p;
    return mm_private_archive_copy(archives->source, archives->destination, type, number, 0, copied);
}

static int clone_actor_track(void *p, MMU32 actor, MMU32 *copied)
{
    const ActorArchives *archives = p;
    return mm_private_archive_copy(archives->source, archives->destination, MM_ACTOR_CHUNK, actor, 1, copied);
}

static MMU32 actor_name(unsigned short *units, unsigned width, const MMTextHost *text, const char *ansi)
{
    MMStringValue name = {0};
    name.buffer = units;
    name.unit = width;
    mm_string_from_ansi(&name, text, ansi, strlen(ansi));
    return width == 1 ? *(const unsigned char *)units : units[0];
}

struct MarcusArchiveClipboard
{
    MMCollectionStorage sources;
    MMU32 source_count, actor, sounds;
    MMI32 frame;
    char name[MM_MOVIE_ACTOR_NAME_BYTES];
    int browser_flags;
};

static void clear_clipboard_sources(MarcusArchiveClipboard *clipboard)
{
    const MMMovieArchiveSource *sources;
    MMU32 i;
    sources = (const MMMovieArchiveSource *)clipboard->sources.buffers[0].data;
    for (i = 0; i < clipboard->source_count; ++i)
        free((void *)sources[i].name);
    mm_storage_dispose(&clipboard->sources);
}

void marcus_archive_clipboard_destroy(MarcusArchiveClipboard *clipboard)
{
    if (clipboard)
    {
        clear_clipboard_sources(clipboard);
        free(clipboard);
    }
}

static int clipboard_source_append(MarcusArchiveClipboard *clipboard, MMI32 id, const char *name, size_t bytes)
{
    MMArray array = {0};
    MMMovieArchiveSource row = {0};
    char *owned = malloc(bytes + 1);
    if (!owned)
        return 0;
    memcpy(owned, name, bytes + 1);
    row.id = id;
    row.name = owned;
    array.storage = &clipboard->sources;
    array.width = sizeof(row);
    array.count = clipboard->source_count;
    array.free_count = -1;
    clipboard->sources.min_grow[0] = clipboard->sources.buffers[0].capacity / 2;
    if (mm_array_add(&array, &row, NULL) != MM_STORAGE_OK)
    {
        free(owned);
        return 0;
    }
    clipboard->source_count = array.count;
    return 1;
}

typedef struct ClipboardSourceReader
{
    MarcusArchiveClipboard *clipboard;
    int out_of_memory;
} ClipboardSourceReader;

static int clipboard_source(void *p, const MMMovieSourceName *source, const MMArchiveNameView *name)
{
    ClipboardSourceReader *input = p;
    if (!clipboard_source_append(input->clipboard, source->id, name->text, name->bytes))
    {
        input->out_of_memory = 1;
        return 0;
    }
    return 1;
}

static const char *read_clipboard_sources(MarcusArchiveClipboard *clipboard, MMPrivateArchive *archive,
                                         const MMPrivateArchiveProfile *profile, const MMTextHost *text)
{
    static const char rootless_source[] = "3D Movie Maker/3DMOVIE";
    const MMArchiveReaderOptions options = archive_options(profile);
    MMArchiveNameProfile display = {0};
    ClipboardSourceReader input;
    MMArchiveDirectorySink sink = {NULL, NULL, NULL, clipboard_source, NULL, NULL};
    MMArchiveDirectoryError detail;
    MMArchiveReader *reader;
    int status = mm_archive_reader_open_owner(mm_private_archive_reader(archive), &options, NULL, &reader);
    if (status != MM_ARCHIVE_READ_OK)
        return status == MM_ARCHIVE_MEMORY ? "Insufficient memory to open archive." : "Cannot read the chunk index.";
    input.clipboard = clipboard;
    input.out_of_memory = 0;
    display.text = text;
    display.unit = profile->unit;
    display.display_encoding = profile->encoding;
    sink.context = &input;
    sink.names = &display;
    status = mm_archive_reader_directory(reader, &sink, &detail);
    if (status == MM_ARCHIVE_DIRECTORY_OK && !mm_archive_reader_movie(reader) &&
        !clipboard_source_append(clipboard, 1, rootless_source, sizeof(rootless_source) - 1))
        input.out_of_memory = 1;
    mm_archive_reader_close(reader);
    if (input.out_of_memory)
        status = MM_ARCHIVE_DIRECTORY_MEMORY;
    return status == MM_ARCHIVE_DIRECTORY_OK ? NULL : marcus_archive_directory_error(status, detail.payload_status);
}

static MMActorArchiveHost clipboard_host(ActorArchives *archives, const MMMovieArchiveEditor *source,
    const MMMovieArchiveEditor *destination)
{
    MMActorArchiveHost host = {NULL, NULL, NULL, clone_actor_track, copy_actor_asset, NULL, NULL};
    host.context = archives;
    host.source = source;
    host.destination = destination;
    return host;
}

static int paste_error(MarcusClipboardError *error, const char *message)
{
    error->message = message;
    return 0;
}

typedef struct ClipboardMap
{
    MMMovieArchiveSourceMap map;
    void *context;
    MMMovieArchiveAssignSource *assign;
} ClipboardMap;

static int map_clipboard_source(void *context, MMI32 source, MMI32 *out)
{
    ClipboardMap *paste = context;
    return mm_movie_archive_map_live_source(&paste->map, source, out, paste->context, paste->assign);
}

static int transfer_clipboard_actor(const MarcusArchiveClipboard *clipboard, ActorArchives *archives,
    const MMMovieArchiveEditor *source, const MMMovieArchiveEditor *destination, const MMActorArchiveRequest *request,
    MMU32 movie, MMI32 retail, const MMTextHost *text, const MMMovieArchiveEditor *events,
    void *source_context, MMMovieArchiveAssignSource *assign, MMU32 number, MMActorHeader *header,
    MarcusClipboardError *error)
{
    ClipboardMap mapping = {0};
    MMMovieArchiveSourceMap *map = &mapping.map;
    MMActorArchiveHost host = clipboard_host(archives, source, destination);
    MMU32 actor;
    map->destination = destination;
    map->text = text;
    map->movie = movie;
    map->fallback_retail = retail;
    map->count = clipboard->source_count;
    if (map->count)
    {
        const size_t bytes = map->count * sizeof(*map->sources);
        map->sources = malloc(bytes);
        if (!map->sources)
            return paste_error(error, "Cannot allocate the movie content sources.");
        memcpy(map->sources, clipboard->sources.buffers[0].data, bytes);
    }
    mm_movie_archive_prepare_source_map(map);
    mapping.context = source_context;
    mapping.assign = assign;
    host.source_map = &mapping;
    host.map_source = map_clipboard_source;
    error->actor = mm_actor_archive_transfer_events(request, &host, events, &actor, header);
    error->source = map->result;
    free(map->sources);
    if (error->actor != MM_ACTOR_ARCHIVE_OK || error->source != MM_MOVIE_SOURCE_EDIT_OK)
        return 0;
    return actor == number || mm_chunk_move(&destination->edit, MM_ACTOR_CHUNK, actor, MM_ACTOR_CHUNK, number) == MM_CHUNK_OK ||
           paste_error(error, "Cannot assign the pasted actor's chunk number.");
}

static int transfer_archive_actor(ActorArchives *archives, const MMActorArchiveRequest *request,
    MMU32 movie, const MMPrivateArchiveProfile *profile, const MMTextHost *text,
    const MMMovieActorTrackEdit *track, MMPrivateArchive *draft, MMU32 actor, MMActorHeader *header,
    MarcusClipboardError *error)
{
    const MMMovieArchiveEditor source = mm_private_archive_editor(archives->source);
    const MMMovieArchiveEditor destination = mm_private_archive_editor(archives->destination);
    MarcusArchiveClipboard metadata = {0};
    MMMovieArchiveEditor events;
    int result = 0;
    if (draft)
        events = mm_private_archive_editor(draft);
    mm_storage_init(&metadata.sources, NULL);
    error->message = read_clipboard_sources(&metadata, archives->source, profile, text);
    if (!error->message)
        result = transfer_clipboard_actor(&metadata, archives, &source, &destination, request, movie,
                                          MM_MOVIE_RETAIL_SOURCE_ID, text, draft ? &events : NULL,
                                          NULL, NULL, actor, header, error);
    if (result && track && track->with_route &&
        mm_actor_archive_import_route(archives->destination, actor, draft, track->last) != MM_ACTOR_EDIT_ARCHIVE_OK)
        result = paste_error(error, "Cannot retain the edited actor route.");
    clear_clipboard_sources(&metadata);
    return result;
}

int marcus_archive_prepare_paste(const MarcusArchiveClipboard *clipboard, const char *track, const char *candidate,
    MMMovieActorMembership *member, MMI32 frame, MMI32 retail, void *context, MMMovieArchiveAssignSource *assign,
    const MMPrivateArchiveProfile *profile, const MMTextHost *text, MMU32 creator, MarcusClipboardError *error)
{
    ActorArchives archives;
    int pasted = 0;
    memset(error, 0, sizeof(*error));
    archives.source = mm_native_private_archive_open_utf8(track, MM_PRIVATE_ARCHIVE_READ, profile);
    archives.destination = mm_native_private_archive_open_utf8(candidate, MM_PRIVATE_ARCHIVE_CREATE, profile);
    if (!archives.source || !archives.destination)
        error->message = "Cannot open the movie or object working copy.";
    else
    {
        const MMMovieArchiveEditor source = mm_private_archive_editor(archives.source);
        const MMMovieArchiveEditor destination = mm_private_archive_editor(archives.destination);
        MMActorArchiveRequest request = {0};
        MMMovieArchiveRoot root;
        MMActorHeader header;
        error->scene = mm_movie_archive_ensure_root(&destination, &root);
        request.actor = clipboard->actor;
        request.actor_id = member->actor.actor_id;
        request.source_scene = clipboard->sounds;
        request.source_frame = clipboard->frame;
        request.destination_frame = frame;
        if (error->scene == MM_MOVIE_SCENE_ARCHIVE_OK &&
            (!destination.add(destination.context, MM_SCENE_CHUNK, 0, &request.destination_scene, NULL) ||
             request.destination_scene != 0))
            paste_error(error, "Cannot create the pasted actor's sound directory.");
        if (!error->message && error->scene == MM_MOVIE_SCENE_ARCHIVE_OK)
            pasted = transfer_clipboard_actor(clipboard, &archives, &source, &destination, &request, root.number,
                                             retail, text, NULL, context, assign, member->actor.number, &header, error);
        if (pasted && !mm_private_archive_save(archives.destination, creator))
            pasted = paste_error(error, "Cannot save the pasted object.");
        if (pasted)
        {
            member->membership = MM_ACTOR_MEMBERSHIP_ADDED;
            member->kind = MM_MOVIE_ACTOR_PASTED;
            member->actor.first = header.first_frame;
            member->actor.last = header.last_frame;
            member->actor.template_number = header.template_number;
            member->draft.source.browser_flags = (MMU32)clipboard->browser_flags;
            memcpy(member->draft.source.name, clipboard->name, strlen(clipboard->name) + 1);
        }
    }
    mm_private_archive_close(archives.destination);
    mm_private_archive_close(archives.source);
    return pasted;
}

static int replace_text(MMPrivateArchive *file, MMU32 actor, const MMMovieActorTextEdit *edit,
                        const MarcusArchiveDrafts *drafts, int retain_font, int *detail)
{
    ActorArchives archives;
    MMMovieArchiveEditor editor;
    MMActorAuthorHost host = {0};
    MMActorTextReplacement request;
    unsigned short units[257];
    int status;
    *detail = 0;
    archives.source = marcus_archive_open_draft(drafts, edit->file);
    if (!archives.source)
        return MARCUS_ARCHIVE_TEXT_OPEN;
    archives.destination = file;
    editor = mm_private_archive_editor(file);
    request.actor = actor;
    request.name = (const unsigned char *)units + editor.text_unit;
    request.characters = actor_name(units, editor.text_unit, drafts->text, edit->name.legacy);
    request.retail_font = edit->retail_font;
    request.retain_actor_font = retain_font && !edit->retail_font;
    request.custom_material = edit->custom_material;
    host.destination = &editor;
    host.text = drafts->text;
    host.context = &archives;
    host.copy = copy_actor_asset;
    status = mm_actor_archive_replace_text(&host, &request, detail);
    mm_private_archive_close(archives.source);
    return status;
}

typedef struct ActorAppearance
{
    MMPrivateArchive *file;
    const MMMovieActorTextEdit *text;
    const MMMovieActorTrackEdit *track;
    const MarcusArchiveDrafts *drafts;
    MarcusArchiveActorResult *result;
    int retain_font;
} ActorAppearance;

static int apply_appearance(void *p, MMU32 actor)
{
    const ActorAppearance *appearance = p;
    const MarcusArchiveDrafts *drafts = appearance->drafts;
    MarcusArchiveActorResult *result = appearance->result;
    if (appearance->track)
    {
        const MMMovieActorTrackEdit *edit = appearance->track;
        MMPrivateArchive *track = marcus_archive_open_draft(drafts, edit->file);
        result->track = track ? mm_actor_archive_import_events(appearance->file, actor, track)
                              : MM_ACTOR_EDIT_ARCHIVE_COPY;
        if (result->track == MM_ACTOR_EDIT_ARCHIVE_OK && edit->with_route)
            result->track = mm_actor_archive_import_route(appearance->file, actor, track, edit->last);
        mm_private_archive_close(track);
        if (result->track != MM_ACTOR_EDIT_ARCHIVE_OK)
            return 0;
    }
    if (appearance->text)
    {
        result->text = replace_text(appearance->file, actor, appearance->text, drafts,
                                    appearance->retain_font, &result->text_detail);
        if (result->text != MM_ACTOR_AUTHOR_OK)
            return 0;
    }
    return 1;
}

static int place_edits(MMPrivateArchive *file, const MarcusArchiveMovieEdits *edits,
                       const MarcusArchiveDrafts *drafts, MarcusArchiveActorResult *out)
{
    const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
    MMMoviePoseJournal merged;
    const MMMovieActorPoseEdit *rows;
    MMU32 i;
    int ready;
    mm_movie_pose_journal_init(&merged, NULL);
    ready = mm_movie_pose_journal_export(&merged, edits->poses, edits->texts, edits->tracks);
    if (ready)
    {
        rows = mm_movie_pose_journal_data(&merged);
        for (i = 0; i < merged.count; ++i)
        {
            const MMMovieActorPoseEdit *row = rows + i;
            const MMMovieActorMembership *member = mm_movie_membership_journal_find(edits->members, row->scene, row->actor);
            ActorAppearance appearance;
            appearance.file = file;
            appearance.text = mm_movie_text_journal_find(edits->texts, row->scene, row->actor);
            appearance.retain_font = member && member->kind == MM_MOVIE_ACTOR_PASTED;
            appearance.track = appearance.retain_font ? NULL :
                               mm_movie_track_journal_find(edits->tracks, row->scene, row->actor);
            appearance.drafts = drafts;
            appearance.result = out;
            out->status = mm_movie_actor_pose_store(row, &editor, &appearance, apply_appearance);
            if (out->status != MM_ACTOR_EDIT_ARCHIVE_OK)
                break;
        }
    }
    mm_movie_pose_journal_dispose(&merged);
    return ready;
}

static const char *embed_boards(MMPrivateArchive *file, const MarcusBoardStore *boards,
                               const MarcusArchiveDrafts *drafts)
{
    const MarcusStoredBoard *rows = marcus_board_store_data(boards);
    MMU32 i;
    for (i = 0; i < boards->count; ++i)
    {
        MMPrivateArchive *source = marcus_archive_open_draft(drafts, marcus_stored_board_file(rows + i));
        const char *error = source ? marcus_board_embed(file, source, rows + i) : "Cannot embed storyboard resources.";
        mm_private_archive_close(source);
        if (error)
            return error;
    }
    return NULL;
}

typedef struct ActorSources
{
    const char *templates;
    const MarcusArchiveDrafts *drafts;
    const MMPrivateArchiveProfile *profile;
    const MMMovieActorTrackJournal *tracks;
    MarcusClipboardError *paste_error;
} ActorSources;

static MMPrivateArchive *open_actor_source(void *p, const void *file)
{
    const ActorSources *sources = (const ActorSources *)p;
    if (file)
        return marcus_archive_open_draft(sources->drafts, file);
    return mm_native_private_archive_open_utf8(sources->templates, MM_PRIVATE_ARCHIVE_READ, sources->profile);
}

static int register_clipboard_actor(const MMMovieArchiveEditor *editor, const MMTextHost *text, MMU32 movie,
                                  const MMMovieActorMembership *member, const MMActorHeader *header,
                                  MMI32 first_frame, MarcusClipboardError *error)
{
    const char *name = member->draft.source.name;
    unsigned short units[MM_MOVIE_ACTOR_NAME_BYTES];
    char ansi[MM_MOVIE_ACTOR_NAME_BYTES];
    size_t count;
    MMActorArchiveName row = {0};
    MMActorArchivePlacement placement;
    if (mm_text_read_utf8(name, strlen(name), units, sizeof(units) / sizeof(*units), &count) != 1)
        return paste_error(error, "Cannot decode the pasted actor's name.");
    row.text = units;
    if (editor->text_unit == 1)
    {
        count = mm_text_ansi_from_units(text, units, count, ansi, sizeof(ansi), 0);
        if (editor->system == MM_TEXT_MAC)
            mm_text_map_bytes(ansi, count, 0);
        row.text = ansi;
    }
    row.characters = (MMU32)count;
    row.actor.actor_id = header->actor_id;
    row.actor.reference_count = 1;
    row.actor.source_id = header->source_id;
    row.actor.browser_flags = member->draft.source.browser_flags;
    row.actor.template_type = header->template_type;
    row.actor.template_number = header->template_number;
    placement.scene = member->actor.scene;
    placement.actor = member->actor.number;
    placement.first_frame = first_frame;
    placement.invalidate_thumbnail = 1;
    error->registration = mm_actor_archive_register(editor, movie, &placement, &row);
    return error->registration == MM_ACTOR_REGISTER_OK;
}

static int copy_archived_actor(MMPrivateArchive *file, const MarcusArchiveActorCopy *copy,
    const MMMovieActorMembership *member, const MMMovieActorTrackEdit *track, const MarcusArchiveDrafts *drafts,
    const MMPrivateArchiveProfile *profile, MMU32 movie, const MMMovieActorMembership *target,
    MarcusClipboardError *error)
{
    const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
    ActorArchives archives;
    MMPrivateArchive *events = NULL;
    MMActorArchiveRequest request = {0};
    MMActorHeader header;
    int result = 0;
    archives.destination = file;
    archives.source = member ? marcus_archive_open_draft(drafts, member->draft.source.file) :
                               mm_native_private_archive_open_utf8(copy->movie, MM_PRIVATE_ARCHIVE_READ, profile);
    if (!archives.source)
        return paste_error(error, "Cannot open the selected actor's archive.");
    request.actor = (MMU32)copy->object->chunk;
    request.actor_id = target->actor.actor_id;
    request.source_scene = member ? 0 : copy->scene;
    request.destination_scene = target->actor.scene;
    if (!member)
    {
        const MMMovieArchiveEditor source = mm_private_archive_editor(archives.source);
        if (!mm_actor_archive_find(&source, copy->scene, request.actor_id, &request.actor))
        {
            paste_error(error, "Cannot find the selected object in the movie.");
            goto done;
        }
    }
    if (track && !(events = marcus_archive_open_draft(drafts, track->file)))
    {
        paste_error(error, "Cannot open the copied actor's edited events.");
        goto done;
    }
    result = transfer_archive_actor(&archives, &request, movie, profile, drafts->text, track, events,
                                    target->actor.number, &header, error) &&
             register_clipboard_actor(&editor, drafts->text, movie, target, &header, copy->first, error);
done:
    mm_private_archive_close(events);
    mm_private_archive_close(archives.source);
    return result;
}

static int copy_sourced_actor(MMPrivateArchive *file, const MarcusArchiveActorCopy *copy,
    const MMMovieActorMembership *actor, const MarcusArchiveDrafts *drafts, const MMPrivateArchiveProfile *profile,
    MarcusArchiveCopyResult *out)
{
    const void *lease = actor->draft.source.file;
    MMPrivateArchive *library = lease ? marcus_archive_open_draft(drafts, lease) :
        mm_native_private_archive_open_utf8(copy->templates, MM_PRIVATE_ARCHIVE_READ, profile);
    if (!library)
        return paste_error(&out->transfer, "Cannot open the selected object's template library.");
    out->insertion = mm_movie_actor_store_source(file, library, drafts->text, actor, &out->status, &out->detail);
    mm_private_archive_close(library);
    return out->insertion == MM_MOVIE_ACTORS_STORED;
}

static int write_clipboard_actor(MarcusArchiveClipboard *clipboard, MMPrivateArchive *file,
    const MarcusArchiveActorCopy *copy, const MarcusArchiveDrafts *drafts,
    const MMPrivateArchiveProfile *profile, MarcusArchiveCopyResult *out)
{
    const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
    const MMU32 number = (MMU32)copy->object->chunk;
    const MMMovieActorMembership *member = mm_movie_membership_journal_find(copy->members, copy->scene, number);
    const MMMovieActorPoseEdit *pose = mm_movie_pose_journal_find(copy->poses, copy->scene, number);
    const MMMovieActorTextEdit *text = mm_movie_text_journal_find(copy->texts, copy->scene, number);
    const MMMovieActorTrackEdit *track = mm_movie_track_journal_find(copy->tracks, copy->scene, number);
    const int sourced = member && member->kind == MM_MOVIE_ACTOR_SOURCE;
    MMMovieActorMembership target = {0};
    MMMovieArchiveRoot root;
    MMSceneState scene;
    ActorAppearance appearance = {0};
    MMMovieActorPoseEdit edit = {0};
    if (member && (member->membership != MM_ACTOR_MEMBERSHIP_ADDED || member->kind == MM_MOVIE_ACTOR_CAPTURED))
        return paste_error(&out->transfer, "The selected actor is unavailable.");
    out->transfer.scene = mm_movie_archive_ensure_root(&editor, &root);
    if (out->transfer.scene != MM_MOVIE_SCENE_ARCHIVE_OK)
        return 0;
    if (!mm_scene_init(&scene, editor.text_unit))
        return paste_error(&out->transfer, "Cannot initialize the clipboard scene.");
    scene.currentFrame = scene.firstFrame = copy->first;
    scene.lastFrame = copy->last;
    if (!mm_scene_archive_create(&editor, &scene, &clipboard->sounds))
        return paste_error(&out->transfer, "Cannot create the object clipboard scene.");
    if (sourced)
        target = *member;
    target.actor.scene = clipboard->sounds;
    target.actor.number = 0;
    target.actor.actor_id = (MMI32)copy->object->actor_id;
    target.draft.source.browser_flags = (MMU32)clipboard->browser_flags;
    if (sourced)
    {
        if (!copy_sourced_actor(file, copy, &target, drafts, profile, out))
            return 0;
    }
    else
    {
        memcpy(target.draft.source.name, clipboard->name, strlen(clipboard->name) + 1);
        if (!copy_archived_actor(file, copy, member, track, drafts, profile, root.number, &target, &out->transfer))
            return 0;
    }
    appearance.file = file;
    appearance.text = text;
    appearance.track = sourced ? track : NULL;
    appearance.drafts = drafts;
    appearance.result = &out->pose;
    appearance.retain_font = 1;
    if (pose || text || appearance.track)
    {
        if (pose)
            edit = *pose;
        else
        {
            edit.shape.rotation[0] = edit.shape.rotation[4] = edit.shape.rotation[8] = 1;
            edit.shape.scale[0] = edit.shape.scale[1] = edit.shape.scale[2] = 1;
        }
        edit.scene = target.actor.scene;
        edit.actor = target.actor.number;
        out->pose.status = mm_movie_actor_pose_store(&edit, &editor, &appearance, apply_appearance);
        if (out->pose.status != MM_ACTOR_EDIT_ARCHIVE_OK)
            return 0;
    }
    if (!mm_actor_archive_find(&editor, target.actor.scene, target.actor.actor_id, &clipboard->actor))
        return paste_error(&out->transfer, "Cannot find the actor in the clipboard.");
    out->transfer.message = read_clipboard_sources(clipboard, file, profile, drafts->text);
    return out->transfer.message == NULL;
}

MarcusArchiveClipboard *marcus_archive_copy_object(const char *candidate, const MarcusArchiveActorCopy *copy,
    const MarcusArchiveDrafts *drafts, const MMPrivateArchiveProfile *profile, MMU32 creator, MarcusArchiveCopyResult *out)
{
    MarcusArchiveClipboard *clipboard;
    MMPrivateArchive *file;
    int ready;
    memset(out, 0, sizeof(*out));
    clipboard = calloc(1, sizeof(*clipboard));
    if (!clipboard)
    {
        out->transfer.message = "Insufficient memory for the object clipboard.";
        return NULL;
    }
    mm_storage_init(&clipboard->sources, NULL);
    clipboard->frame = copy->frame;
    clipboard->browser_flags = copy->object->text ? 2 : copy->object->prop ? 1 : 0;
    memcpy(clipboard->name, copy->object->name, strlen(copy->object->name) + 1);
    file = mm_native_private_archive_open_utf8(candidate, MM_PRIVATE_ARCHIVE_CREATE, profile);
    ready = file && write_clipboard_actor(clipboard, file, copy, drafts, profile, out);
    if (!file)
        out->transfer.message = "Cannot create the object clipboard.";
    else if (ready && !mm_private_archive_save(file, creator))
        ready = paste_error(&out->transfer, "Cannot save the object clipboard.");
    mm_private_archive_close(file);
    if (ready)
        return clipboard;
    marcus_archive_clipboard_destroy(clipboard);
    return NULL;
}

static int store_pasted_actor(void *p, MMPrivateArchive *destination, const MMMovieActorMembership *member)
{
    const ActorSources *sources = p;
    const MMTextHost *text = sources->drafts->text;
    const MMMovieArchiveEditor editor = mm_private_archive_editor(destination);
    const MMMovieActorTrackEdit *track = mm_movie_track_journal_find(sources->tracks, member->actor.scene, member->actor.number);
    MarcusClipboardError *error = sources->paste_error;
    ActorArchives archives;
    MMPrivateArchive *track_file = NULL;
    MMMovieArchiveRoot root;
    MMSceneState scene;
    MMActorArchiveRequest request = {0};
    MMActorHeader header;
    int result = 0;
    archives.destination = destination;
    archives.source = open_actor_source(p, member->draft.source.file);
    if (!archives.source)
        return paste_error(error, "Cannot open the pasted actor draft.");
    if (track)
    {
        track_file = open_actor_source(p, track->file);
        if (!track_file)
        {
            paste_error(error, "Cannot open the pasted actor's edited events.");
            goto done;
        }
    }
    if (!mm_scene_archive_read_header(&editor, member->actor.scene, &scene))
    {
        paste_error(error, "Cannot read the pasted actor's scene.");
        goto done;
    }
    error->scene = mm_movie_archive_ensure_root(&editor, &root);
    if (error->scene != MM_MOVIE_SCENE_ARCHIVE_OK)
        goto done;
    request.actor = member->actor.number;
    request.actor_id = member->actor.actor_id;
    request.destination_scene = member->actor.scene;
    result = transfer_archive_actor(&archives, &request, root.number, sources->profile, text, track, track_file,
                                    member->actor.number, &header, error) &&
             register_clipboard_actor(&editor, text, root.number, member, &header, scene.firstFrame, error);
done:
    mm_private_archive_close(track_file);
    mm_private_archive_close(archives.source);
    return result;
}

static int store_scene_sounds(MMPrivateArchive *file, const MMMovieSceneArchiveJournal *sounds, const MMMovieSceneOrder *order,
                              const MarcusArchiveDrafts *drafts)
{
    const MMMovieSceneArchiveEdit *rows = mm_movie_scene_archive_journal_data(sounds);
    const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
    const MMMovieSessionGraph graph = mm_movie_owner_graph(mm_private_archive_reader(file));
    MMMovieArchiveRoot root;
    MMU32 i;
    int status;
    if (mm_movie_archive_ensure_root(&editor, &root) != MM_MOVIE_SCENE_ARCHIVE_OK)
        return MM_SOUND_ARCHIVE_ROOT;
    if (!mm_movie_archive_link_imported_sounds(&graph, root.number, &editor.edit))
        return MM_SOUND_ARCHIVE_ADOPT_SCENE;
    for (i = 0; i < sounds->count; ++i)
        if (mm_movie_scene_order_has(order, rows[i].scene))
        {
            MMPrivateArchive *draft = marcus_archive_open_draft(drafts, rows[i].file);
            if (!draft)
                return MM_SOUND_ARCHIVE_READ_FRAMES;
            status = mm_scene_sound_draft_store(file, rows[i].scene, draft, rows[i].source, rows[i].chunk);
            mm_private_archive_close(draft);
            if (status != MM_SOUND_ARCHIVE_OK)
                return status;
        }
    return MM_SOUND_ARCHIVE_OK;
}

static int store_scene_captions(MMPrivateArchive *file, const MMMovieSceneArchiveJournal *captions,
                                const MMMovieSceneOrder *order, const MarcusArchiveDrafts *drafts)
{
    const MMMovieSceneArchiveEdit *rows = mm_movie_scene_archive_journal_data(captions);
    MMU32 i;
    for (i = 0; i < captions->count; ++i)
        if (mm_movie_scene_order_has(order, rows[i].scene))
        {
            MMPrivateArchive *draft = marcus_archive_open_draft(drafts, rows[i].file);
            int status;
            if (!draft)
                return MM_SCENE_ARCHIVE_TEXT_READ_START;
            status = mm_scene_caption_copy(draft, rows[i].chunk, file, rows[i].scene);
            mm_private_archive_close(draft);
            if (status != MM_SCENE_ARCHIVE_TEXT_OK)
                return status;
        }
    return MM_SCENE_ARCHIVE_TEXT_OK;
}

typedef struct MovieSave
{
    const MarcusArchiveMovieSave *save;
    MarcusArchiveSaveError *error;
    const char *source;
    char *destination, *templates;
    MMMovieCopyFormat format;
    MarcusArchiveDrafts drafts;
    const MMVmmDependencyList *dependencies;
    MMVmmWriteHooks bundle_checks;
    int bundle_error_reported;
    int edited;
} MovieSave;

static int save_failed(MarcusArchiveSaveError *error, const char *message)
{
    error->message = message;
    return 0;
}

int marcus_archive_requires_vmm(const MarcusBoardStore *boards, int bundled, const MMVmmDependencyList *dependencies)
{
    return boards->count || bundled || (dependencies && mm_vmm_dependency_list_has_embedded(dependencies));
}

static MMMovieCopyResult copy_format(char *destination, int needs_bundle, MMMovieCopyFormat *format, const char **append)
{
    char *leaf = destination + mm_native_stage_parent_bytes(destination);
    const char *suffix;
    MMMovieCopyResult result;
#ifdef _WIN32
    /* A stream name is outside the filename's extension. */
    char *stream = strchr(leaf, ':');
    if (stream)
        *stream = 0;
#endif
    suffix = strrchr(leaf, '.');
    if (!suffix || suffix == leaf || !strcmp(leaf, ".."))
        suffix = "";
    result = mm_movie_copy_format(suffix, needs_bundle, format, append);
#ifdef _WIN32
    if (stream)
        *stream = ':';
#endif
    return result;
}

static int matches_destination(const char *source, const char *destination)
{
    return *source && mm_native_file_match_utf8(NULL, source, destination) == MM_NATIVE_FILE_SAME;
}

static int prepare_movie_copy(MovieSave *movie)
{
    const MarcusArchiveMovieSave *save = movie->save;
    MarcusArchiveSaveError *error = movie->error;
    const MarcusMoviePaths *base = marcus_file_lease_movie_paths(save->base);
    const char *append;
    int path_error = 0;
    int needs_bundle;
    MMMovieCopyResult decision;
    if (!save->path || !save->has_scenes)
        return save_failed(error, "Add a scene before saving a movie copy.");
#ifdef _WIN32
    /* The former Windows path adapter let suffix inference supply the leaf. */
    if (!*save->path)
        movie->destination = mm_diagnostic_join(&save->path, 1);
    else
#endif
        movie->destination = mm_native_absolute_path_utf8_result(save->path, &path_error);
    if (!movie->destination)
    {
        if (path_error && !mm_file_error_is_memory(path_error))
            error->owned = mm_file_absolute_error(save->path, path_error);
        return save_failed(error, error->owned);
    }
    needs_bundle = marcus_archive_requires_vmm(save->edits->boards, save->bundled, save->dependencies);
    decision = copy_format(movie->destination, needs_bundle, &movie->format, &append);
    if (decision == MM_MOVIE_COPY_BAD_EXTENSION)
        return save_failed(error, "Save the movie copy with a .3mm or .vmm extension.");
    if (decision == MM_MOVIE_COPY_BUNDLE_REQUIRED)
        return save_failed(error, "This movie includes storyboard or V3DMM content. Save it with a .vmm filename.");
    if (append)
    {
        char *previous = movie->destination;
        const char *parts[2];
        parts[0] = previous;
        parts[1] = append;
        movie->destination = mm_diagnostic_join(parts, 2);
        free(previous);
        if (!movie->destination)
            return 0;
    }
    movie->source = marcus_file_lease_movie_paths(save->archive)->path;
    if (matches_destination(base->path, movie->destination))
        return save_failed(error, "Choose a different filename for Save copy; the current movie is open.");
    if (matches_destination(base->content_origin, movie->destination))
        return save_failed(error, "Choose a different filename for Save copy; the current bundle is open.");
    if (matches_destination(movie->source, movie->destination))
        return save_failed(error, "Choose a different filename for Save copy; the current movie is open.");
    if (save->edits->members->additions)
    {
        movie->templates = mm_native_child_path_utf8(save->content_directory, "tmpls.3cn");
        if (!movie->templates)
            return 0;
    }
    return 1;
}

static int edit_failed(MarcusArchiveSaveError *error, const char *message)
{
    return save_failed(error, message ? message : "Cannot write the movie save candidate.");
}

static int save_movie_edits(void *context, MMPrivateArchive *file)
{
    const MovieSave *movie = context;
    const MarcusArchiveMovieSave *save = movie->save;
    const MarcusArchiveMovieEdits *edits = save->edits;
    const MarcusArchiveDrafts *drafts = &movie->drafts;
    MarcusArchiveSaveError *error = movie->error;
    const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
    MarcusArchiveActorResult actor = {0};
    MarcusClipboardError paste = {0};
    ActorSources actor_sources;
    MMMovieActorMembershipSource sources;
    int status = 0, detail = 0;
    const char *board_error;
    int result = mm_movie_scene_order_store(edits->order, edits->scenes, file, drafts->text,
                                            *movie->source ? 1 : MM_MOVIE_RETAIL_SOURCE_ID, &status);
    if (result == MM_MOVIE_SCENES_SOURCE)
        return edit_failed(error, marcus_movie_source_error(status));
    if (result == MM_MOVIE_SCENES_MEMORY)
        return 0;
    if (result != MM_MOVIE_SCENES_STORED)
        return edit_failed(error, marcus_scene_archive_error(status));
    if (edits->sounds && edits->sounds->count)
    {
        status = store_scene_sounds(file, edits->sounds, edits->order, drafts);
        if (status != MM_SOUND_ARCHIVE_OK)
            return edit_failed(error, marcus_sound_edit_error(status));
    }
    board_error = embed_boards(file, edits->boards, drafts);
    if (board_error)
        return save_failed(error, board_error);
    if (edits->captions && edits->captions->count)
    {
        status = store_scene_captions(file, edits->captions, edits->order, drafts);
        if (status != MM_SCENE_ARCHIVE_TEXT_OK)
            return edit_failed(error, marcus_archive_caption_error(status));
    }
    status = mm_movie_range_journal_store(edits->ranges, &editor);
    if (status != MM_SCENE_ARCHIVE_EDIT_OK)
        return edit_failed(error, marcus_scene_frame_error(status));
    actor_sources.templates = movie->templates ? movie->templates : "";
    actor_sources.drafts = drafts;
    actor_sources.profile = drafts->profile;
    actor_sources.tracks = edits->tracks;
    actor_sources.paste_error = &paste;
    sources.context = &actor_sources;
    sources.open = open_actor_source;
    sources.paste = store_pasted_actor;
    result = mm_movie_membership_journal_store(edits->members, edits->order, NULL, file, drafts->text, &sources,
                                               &status, &detail);
    switch (result)
    {
    case MM_MOVIE_ACTORS_STORED: break;
    case MM_MOVIE_ACTORS_LIBRARY: return save_failed(error, "Cannot open the prop library.");
    case MM_MOVIE_ACTORS_DRAFT: return save_failed(error, "Cannot open the 3D text template.");
    case MM_MOVIE_ACTORS_NAME: return edit_failed(error, marcus_archive_text_name_error(status));
    case MM_MOVIE_ACTORS_REMOVE: return save_failed(error, "Cannot remove an actor from the movie working copy.");
    case MM_MOVIE_ACTORS_PASTE: return edit_failed(error, marcus_archive_clipboard_error(&paste));
    default: return edit_failed(error, marcus_actor_author_error(status, detail));
    }
    if (!place_edits(file, edits, drafts, &actor))
        return 0;
    if (actor.status != MM_ACTOR_EDIT_ARCHIVE_OK)
        return edit_failed(error, marcus_actor_appearance_error(&actor));
    status = mm_movie_camera_journal_store(edits->cameras, &editor);
    if (status != MM_SCENE_ARCHIVE_EDIT_OK)
        return edit_failed(error, marcus_scene_frame_error(status));
    if (!mm_movie_archive_ensure_empty_rollcall(&editor))
        return save_failed(error, "Cannot write the movie's empty roll call.");
    return 1;
}

static void report_bundle_error(void *context, MMVxpResult status, MMZip *zip, MMU32 failed)
{
    MovieSave *movie = context;
    MarcusArchiveSaveError *error = movie->error;
    free(error->owned);
    error->owned = mm_vxp_package_error_message(status, zip, failed);
    error->message = error->owned;
    movie->bundle_error_reported = 1;
}

static int write_bundle(const MovieSave *movie, const char *bundle_movie, const char *candidate)
{
    const MarcusArchiveMovieSave *save = movie->save;
    MarcusArchiveSaveError *error = movie->error;
    MMVmmResult status;
    const char *preparation_error = NULL;
    if (save->edits->boards->count)
    {
        MarcusStoryboardExport request;
        MarcusStoryboardExportResult result;
        request.inner_movie = bundle_movie;
        request.candidate = candidate;
        request.destination = movie->destination;
        request.boards = save->edits->boards;
        request.drafts = &movie->drafts;
        request.dependencies = movie->dependencies;
        request.write_checks = &movie->bundle_checks;
        request.content = save->content;
        preparation_error = marcus_storyboard_export(&request, &result);
        if (result.entropy != MM_NATIVE_ENTROPY_OK)
        {
            error->owned = mm_native_entropy_error(result.entropy, result.entropy_error);
            return save_failed(error, error->owned);
        }
        status = result.written;
    }
    else
        status = mm_vmm_write_movie_candidate(bundle_movie, candidate, movie->destination,
                                              movie->dependencies, NULL, &movie->bundle_checks);
    if (movie->bundle_error_reported)
        return 0;
    if (status != MM_VMM_OK)
        return save_failed(error, mm_vmm_error(status));
    if (preparation_error)
        return save_failed(error, preparation_error);
    return 1;
}

static int write_movie_copy(void *context, const char *candidate, const char *inner)
{
    const MovieSave *movie = context;
    const int bundle = movie->format == MM_MOVIE_COPY_BUNDLE;
    if (movie->edited || !bundle)
    {
        const int status = mm_native_archive_write_copy_utf8(movie->source, bundle ? inner : candidate,
            movie->drafts.profile, MM_MOVIE_CREATOR, context, movie->edited ? save_movie_edits : NULL);
        switch (status)
        {
        case MM_NATIVE_ARCHIVE_SAVE_OK: break;
        case MM_NATIVE_ARCHIVE_SAVE_MEMORY:
        case MM_NATIVE_ARCHIVE_SAVE_EDIT: return 0;
        case MM_NATIVE_ARCHIVE_SAVE_COPY:
            return save_failed(movie->error, "Cannot copy the source movie into the save candidate.");
        case MM_NATIVE_ARCHIVE_SAVE_OPEN:
            return save_failed(movie->error, "Cannot open the movie save candidate.");
        default: return save_failed(movie->error, "Cannot write the movie save candidate.");
        }
    }
    return !bundle || write_bundle(movie, movie->edited ? inner : movie->source, candidate);
}

static int publish_movie_copy(MovieSave *movie)
{
    const MarcusArchiveMovieEdits *edits = movie->save->edits;
    MMVmmDependencyList *fallback = NULL;
    MMMoviePublishResult status;
    if (movie->format == MM_MOVIE_COPY_BUNDLE && !movie->dependencies)
    {
        fallback = mm_vmm_dependency_list_create(mm_vmm_source_close);
        if (!fallback || !mm_vmm_dependency_list_add_library(fallback, mm_vmm_library_name(MM_VMM_BASE_LIBRARY)))
        {
            mm_vmm_dependency_list_close(fallback);
            return 0;
        }
        movie->dependencies = fallback;
    }
    movie->edited = !*movie->source || edits->order->ready || edits->scenes->count || edits->boards->count ||
        edits->ranges->count || edits->members->count || edits->poses->count || edits->texts->count ||
        edits->tracks->count || edits->cameras->count || edits->sounds->count || edits->captions->count;
    status = mm_native_movie_publish_utf8(movie->destination, movie, write_movie_copy);
    mm_vmm_dependency_list_close(fallback);
    switch (status)
    {
    case MM_MOVIE_PUBLISH_OK: return 1;
    case MM_MOVIE_PUBLISH_WRITE_FAILED: return 0;
    case MM_MOVIE_PUBLISH_STAGE_FAILED:
        return save_failed(movie->error, "Cannot reserve movie save staging in the destination directory.");
    case MM_MOVIE_PUBLISH_REPLACE_FAILED:
        return save_failed(movie->error, "Cannot replace the destination movie.");
    }
    return save_failed(movie->error, "Cannot write the movie copy.");
}

int marcus_archive_save_movie(const MarcusArchiveMovieSave *save, MarcusArchiveSaveError *error)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    MovieSave movie = {0};
    int saved;
    memset(error, 0, sizeof(*error));
    movie.save = save;
    movie.error = error;
    movie.drafts.profile = &profile;
    movie.drafts.text = mm_native_text_host();
    movie.dependencies = save->dependencies;
    movie.bundle_checks.context = &movie;
    movie.bundle_checks.package_error = report_bundle_error;
    saved = prepare_movie_copy(&movie) && publish_movie_copy(&movie);
    free(movie.templates);
    free(movie.destination);
    return saved;
}
