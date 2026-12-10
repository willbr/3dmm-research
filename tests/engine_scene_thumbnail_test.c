#include "mm/scene_thumbnail.h"
#include "mm/movie_save.h"
#include "mm/chunk_storage.h"
#include "mm/codec.h"
#include "mm/collections.h"
#include "mm/playback.h"
#include "mm/scene_sound.h"
#include "engine_resource_block_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(x))                                                                                                      \
        {                                                                                                              \
            fprintf(stderr, "Scene thumbnail: %d\n", __LINE__);                                                        \
            exit(1);                                                                                                   \
        }                                                                                                              \
    } while (0)
typedef struct Port
{
    int refs, locked, width, height;
} Port;
typedef struct Host
{
    MMSceneOwner owner;
    MMMovieSaveState save_state;
    MMTextBoxState caption;
    MMPlaybackState playback;
    void *caption_member;
    int movie, view, actor, text, old_bitmap, new_bitmap, pixels;
    Port ports[2];
    int trace[128], traces, has_view, muted, mode, mode_changes, fail_port, port_calls, fail_seek, seek_calls,
        fail_bitmap;
    int old_refs, new_refs, copy_live, actor_hilited, text_selected;
    int published, pauses, sounds;
    MMI32 camera, drawn_camera;
    MMU32 initial_mask;
} Host;
static void event(Host *h, int n)
{
    CHECK(h->traces < 128);
    h->trace[h->traces++] = n;
}
static void expect(Host *h, const int *values, int n)
{
    CHECK(h->traces == n && !memcmp(h->trace, values, n * sizeof(*values)));
    h->traces = 0;
}
static MMI32 time(void *p)
{
    event((Host *)p, 3);
    return 123;
}
static void mute(void *p)
{
    Host *h = (Host *)p;
    event(h, 4);
    h->muted = 1;
}
static void resume(void *p, MMI32 value)
{
    Host *h = (Host *)p;
    CHECK(value == 123 && h->muted && !h->copy_live && !h->ports[0].refs && !h->ports[1].refs);
    CHECK(h->owner.runtime.disabled == h->initial_mask);
    event(h, 5);
    h->muted = 0;
}
static void *view(void *p)
{
    Host *h = (Host *)p;
    CHECK(h->muted);
    event(h, 6);
    return h->has_view ? &h->view : NULL;
}
static void dimensions(void *p, MMI32 *w, MMI32 *h)
{
    event((Host *)p, 8);
    *w = 320;
    *h = 240;
}
static void *new_port(void *p, const MMMaskedRect *r)
{
    Host *h = (Host *)p;
    int i = h->port_calls++;
    CHECK(i < 2);
    event(h, 9 + i);
    CHECK(!r->left && !r->top);
    CHECK(r->right == (i ? 144 : 320) && r->bottom == (i ? 81 : 240));
    if (h->fail_port == i + 1)
        return NULL;
    h->ports[i].refs = 1;
    h->ports[i].width = r->right;
    h->ports[i].height = r->bottom;
    return h->ports + i;
}
static void palette(void *p, void *port)
{
    Host *h = (Host *)p;
    CHECK(port == h->ports + 1 && h->owner.runtime.disabled == h->initial_mask);
    event(h, 11);
}
static void release_port(void *p, void *port)
{
    Host *h = (Host *)p;
    Port *v = (Port *)port;
    CHECK(v->refs > 0);
    --v->refs;
    event(h, v == h->ports ? 12 : 13);
    CHECK(h->owner.runtime.disabled == (h->fail_port == 2 ? h->initial_mask : h->initial_mask | 3U));
}
static int caption_view_count(void *p, MMTextBoxOperation operation, MMTextBoxRequest *request)
{
    Host *h = p;
    CHECK(operation == MM_TBOX_VIEW_COUNT);
    request->value = 0;
    return h->seek_calls == h->fail_seek ? -3 : 1;
}
static int with_caption(void *p, MMTextBoxRuntimeApply apply, void *context)
{
    Host *h = p;
    MMTextBoxRuntime box = {0};
    MMTextBoxRuntimeServices services = {0};
    MMI32 frame = *(const MMI32 *)context;
    CHECK(frame == h->owner.data.currentFrame && h->owner.runtime.publication.phase == MM_MOVIE_FRAME_PREPARED);
    event(h, frame == h->owner.data.firstFrame ? 14 : 15);
    services.context = h;
    services.call = caption_view_count;
    return apply(context, &h->caption, &box, &services);
}
static int idle(void *p)
{
    CHECK(((Host *)p)->muted);
    return 0;
}
static void seek_notice(void *p, int kind, int value)
{
    Host *h = p;
    (void)value;
    CHECK(h->muted && h->owner.runtime.disabled == (h->initial_mask | 3U));
    if (kind == MM_SCENE_INVALIDATE)
    {
        CHECK(h->owner.runtime.publication.phase == MM_MOVIE_FRAME_COMMITTED &&
              h->owner.runtime.publication.frame == h->owner.data.currentFrame);
        ++h->published;
    }
    else
        CHECK(kind == MM_SCENE_RESET_PAUSE || kind == MM_SCENE_SOUND_INDICATOR);
}
static int set_camera(void *p, MMBackgroundOwner *background, MMI32 camera)
{
    Host *h = p;
    CHECK(background == h->owner.background);
    h->camera = camera;
    return 1;
}
static void pause_type(void *p, int type)
{
    Host *h = p;
    CHECK(type == MM_PLAYBACK_WAIT_TIME);
    ++h->pauses;
}
static void play_sound(void *p, MMSceneSound *packet, MMU32 start)
{
    Host *h = p;
    CHECK(packet && start == 0);
    ++h->sounds;
}
static void bind_runtime(void *p, MMSceneRuntimeServices *out)
{
    Host *h = p;
    MMSceneRuntimeServices runtime = {0};
    ++h->seek_calls;
    CHECK(h->muted && h->owner.runtime.disabled == (h->initial_mask | 3U));
    CHECK(h->copy_live == (h->seek_calls == 2) && h->ports[0].refs == 1 && h->ports[1].refs == 1);
    runtime.context = runtime.events.context = h;
    runtime.events.owner = &h->owner;
    runtime.events.with_caption = with_caption;
    runtime.events.set_camera = set_camera;
    runtime.events.pause_type = pause_type;
    runtime.events.play_sound = play_sound;
    runtime.events.playback = &h->playback;
    runtime.playing = runtime.recording = idle;
    runtime.notice = seek_notice;
    *out = runtime;
}
static int mode(void *p, void *v)
{
    Host *h = (Host *)p;
    CHECK(v == &h->view);
    event(h, 16);
    return h->mode;
}
static int selection_mode(void *p)
{
    return ((Host *)p)->mode;
}
static void hilite(void *p, void *object, int value)
{
    Host *h = (Host *)p;
    CHECK(object == &h->actor);
    h->actor_hilited = value;
}
static int text_selected(void *p, void *object)
{
    Host *h = (Host *)p;
    CHECK(object == &h->text);
    return h->text_selected;
}
static void select_text(void *p, void *object, int value)
{
    Host *h = (Host *)p;
    CHECK(object == &h->text);
    h->text_selected = value;
}
static void invalidate(void *p)
{
    Host *h = (Host *)p;
    CHECK(h->muted && h->owner.data.currentFrame == h->owner.data.firstFrame);
}
static void action_menu(void *p)
{
    Host *h = (Host *)p;
    if (!h->mode)
        event(h, h->owner.selected_actor ? 19 : 17);
}
static void text_notice(void *p)
{
    Host *h = (Host *)p;
    event(h, h->owner.selected_text ? 20 : 18);
}
static void draw(void *p, void *v, void *port, const MMMaskedRect *r)
{
    Host *h = (Host *)p;
    CHECK(v == &h->view && port == h->ports && r->right == 320 && r->bottom == 240);
    CHECK(h->muted && h->owner.data.currentFrame == h->owner.data.firstFrame);
    CHECK(!(h->mode ? h->owner.selected_text : h->owner.selected_actor));
    CHECK(!h->actor_hilited && !h->text_selected);
    h->drawn_camera = h->camera;
    event(h, 21);
    if (h->mode_changes)
        h->mode = !h->mode;
}
static void copy(void *p, void *src, void *dst, const MMMaskedRect *a, const MMMaskedRect *b)
{
    Host *h = (Host *)p;
    CHECK(src == h->ports && dst == h->ports + 1 && a->right == 320 && b->right == 144 && b->bottom == 81);
    if (h->mode)
        CHECK(h->owner.selected_text == &h->text && h->text_selected && !h->actor_hilited);
    else
        CHECK(h->owner.selected_actor == &h->actor && h->actor_hilited && !h->text_selected);
    CHECK(!h->copy_live);
    h->copy_live = 1;
    ++h->ports[0].refs;
    ++h->ports[1].refs;
    event(h, 22);
}
static void end_copy(void *p)
{
    Host *h = (Host *)p;
    CHECK(h->copy_live && h->owner.runtime.disabled == h->initial_mask);
    CHECK(h->ports[0].refs == 1 && h->ports[1].refs == 1);
    h->copy_live = 0;
    --h->ports[1].refs;
    --h->ports[0].refs;
    event(h, 23);
}
static void release_bitmap(void *p, void *bitmap)
{
    Host *h = (Host *)p;
    CHECK(bitmap == &h->old_bitmap && h->owner.owned[MM_SCENE_THUMBNAIL] == bitmap && h->old_refs == 1);
    --h->old_refs;
    event(h, 24);
}
static MMI32 stride(void *p, void *port)
{
    Host *h = (Host *)p;
    CHECK(port == h->ports + 1 && h->copy_live && !h->old_refs);
    event(h, 27);
    return 144;
}
static void *lock(void *p, void *port)
{
    Host *h = (Host *)p;
    CHECK(port == h->ports + 1 && !h->ports[1].locked);
    h->ports[1].locked = 1;
    event(h, 28);
    return &h->pixels;
}
static void *bitmap(void *p, const void *pixels, MMI32 row, const MMMaskedRect *r, int transparent)
{
    Host *h = (Host *)p;
    CHECK(pixels == &h->pixels && row == 144 && r->bottom == 81 && transparent == 250);
    CHECK(h->ports[1].locked && !h->owner.owned[MM_SCENE_THUMBNAIL] && !h->old_refs);
    event(h, 29);
    if (h->fail_bitmap)
        return NULL;
    h->new_refs = 1;
    return &h->new_bitmap;
}
static void unlock(void *p, void *port)
{
    Host *h = (Host *)p;
    CHECK(port == h->ports + 1 && h->ports[1].locked);
    CHECK(h->owner.owned[MM_SCENE_THUMBNAIL] == (h->fail_bitmap ? NULL : &h->new_bitmap));
    h->ports[1].locked = 0;
    event(h, 30);
}
static MMBackgroundOwner *background;
static MMSceneThumbnailServices init(Host *h)
{
    MMSceneThumbnailServices s;
    memset(h, 0, sizeof(*h));
    memset(&s, 0, sizeof(s));
    CHECK(mm_scene_owner_init(&h->owner, &h->movie, 1, NULL));
    mm_scene_owner_set_movie(&h->owner, &h->movie, &h->save_state);
    h->owner.data.currentFrame = 5;
    h->owner.data.lastFrame = 9;
    h->caption.current = h->owner.data.currentFrame;
    h->caption_member = h;
    h->owner.members[MM_SCENE_TEXTS].count = 1;
    h->owner.members[MM_SCENE_TEXTS].storage.buffers[0].data = (unsigned char *)&h->caption_member;
    mm_playback_state_init(&h->playback);
    h->initial_mask = h->owner.runtime.disabled = 128;
    h->has_view = h->old_refs = 1;
    mm_movie_save_mark_edit(&h->save_state, 1);
    h->owner.background = background;
    h->owner.owned[MM_SCENE_THUMBNAIL] = &h->old_bitmap;
    h->owner.selected_actor = &h->actor;
    h->owner.selected_text = &h->text;
    h->actor_hilited = h->text_selected = 1;
    s.context = h;
    s.owner = &h->owner;
    s.owners.context = h;
    s.owners.release_thumbnail = release_bitmap;
    s.selection.context = h;
    s.selection.owner = &h->owner;
    s.selection.view_mode = selection_mode;
    s.selection.hilite = hilite;
    s.selection.text_selected = text_selected;
    s.selection.select_text = select_text;
    s.selection.invalidate = invalidate;
    s.selection.action_menu = action_menu;
    s.selection.text_notice = text_notice;
    s.sound_time = time;
    s.mute = mute;
    s.resume = resume;
    s.view = view;
    s.dimensions = dimensions;
    s.new_port = new_port;
    s.palette = palette;
    s.release_port = release_port;
    s.bind_runtime = bind_runtime;
    s.text_mode = mode;
    s.draw = draw;
    s.copy_context = h;
    s.copy = copy;
    s.end_copy = end_copy;
    s.row_bytes = stride;
    s.lock = lock;
    s.bitmap = bitmap;
    s.unlock = unlock;
    return s;
}
static void test_gates(void)
{
    Host h;
    MMSceneThumbnailServices s;
    int i;
    for (i = 0; i < 5; ++i)
    {
        s = init(&h);
        if (i == 0)
            h.owner.background = NULL;
        if (i == 1)
            h.has_view = 0;
        if (i == 2)
            mm_movie_save_mark_edit(&h.save_state, 0);
        if (i == 3)
            h.fail_port = 1;
        if (i == 4)
            h.fail_port = 2;
        CHECK(mm_scene_thumbnail(&s) == &h.old_bitmap && h.old_refs == 1);
        CHECK(h.owner.data.currentFrame == 5 && !h.new_refs && !h.muted);
        CHECK(h.owner.selected_actor == &h.actor && h.owner.selected_text == &h.text);
        if (i < 3)
        {
            const int e[] = {3, 4, 6, 5};
            expect(&h, e, sizeof(e) / sizeof(*e));
        }
        if (i == 3)
        {
            const int e[] = {3,  4,  6,  8, 9, 5};
            expect(&h, e, sizeof(e) / sizeof(*e));
        }
        if (i == 4)
        {
            const int e[] = {3,  4,  6,  8, 9, 10, 12, 5};
            expect(&h, e, sizeof(e) / sizeof(*e));
        }
    }
}
static void add_capture_events(Host *h)
{
    MMSceneTrack *track = &h->owner.tracks[MM_SCENE_FRAMES];
    MMSceneTrackEvent row = {0};
    MMSceneSound sound = {0, 2, 0, 0};
    MMI32 pause[2] = {MM_PLAYBACK_WAIT_TIME, 12};
    MMI32 camera;
    for (camera = 1; camera <= 2; ++camera)
    {
        row.frame = camera == 1 ? 1 : 5;
        row.kind = MM_SCENE_CHANGE_CAMERA;
        CHECK(mm_scene_track_insert(track, track->rows.count, sizeof(camera), &camera, &row));
        row.kind = MM_SCENE_PLAY_SOUND;
        CHECK(mm_scene_track_insert(track, track->rows.count, sizeof(sound), &sound, &row));
        row.kind = MM_SCENE_PAUSE;
        CHECK(mm_scene_track_insert(track, track->rows.count, sizeof(pause), pause, &row));
    }
    h->owner.runtime.next_event = (MMI32)track->rows.count;
    h->camera = 2;
}

static void test_render(void)
{
    Host h;
    MMSceneThumbnailServices s;
    int i;
    for (i = 0; i < 3; ++i)
    {
        s = init(&h);
        if (i == 2)
        {
            mm_movie_save_mark_edit(&h.save_state, 0);
            h.save_state.documentDirty = 1;
        }
        h.mode = i == 1;
        h.mode_changes = i == 2;
        if (!i)
            add_capture_events(&h);
        CHECK(mm_scene_thumbnail(&s) == &h.new_bitmap && h.new_refs == 1 && !h.old_refs);
        CHECK(h.owner.data.currentFrame == 5 && h.caption.current == 5 && h.seek_calls == 2 && h.published == 2 &&
              !h.muted);
        {
            int e[] = {3,  4,  6,  8,  9,  10, 11, 14, 16, 17, 21, 16,
                       19, 22, 24, 27, 28, 29, 30, 12, 13, 15, 23, 5};
            if (i == 1)
                e[9] = 18;
            if (i > 0)
                e[12] = 20;
            expect(&h, e, sizeof(e) / sizeof(*e));
        }
        if (!i)
        {
            CHECK(h.drawn_camera == 1 && h.camera == 2 && h.owner.runtime.next_event == 6);
            CHECK(h.pauses == 2 && !h.sounds && h.playback.wait == MM_PLAYBACK_WAIT_NONE && !h.playback.pauseTicks);
            mm_scene_track_dispose(&h.owner.tracks[MM_SCENE_FRAMES]);
        }
    }
    s = init(&h);
    h.fail_seek = 1;
    CHECK(mm_scene_thumbnail(&s) == &h.old_bitmap && h.old_refs == 1 && h.owner.data.currentFrame == 1);
    CHECK(h.caption.current == 5 && !h.published && h.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
    {
        const int e[] = {3,  4,  6,  8, 9, 10, 11, 14, 12, 13, 5};
        expect(&h, e, sizeof(e) / sizeof(*e));
    }
    s = init(&h);
    h.fail_bitmap = 1;
    CHECK(!mm_scene_thumbnail(&s) && !h.old_refs && !h.new_refs && h.owner.data.currentFrame == 5);
    CHECK(h.trace[h.traces - 2] == 23 && h.trace[h.traces - 1] == 5);
    s = init(&h);
    h.fail_seek = 2;
    CHECK(mm_scene_thumbnail(&s) == &h.new_bitmap && h.owner.data.currentFrame == 5 && h.seek_calls == 2);
    CHECK(h.caption.current == 1 && h.published == 1 && h.owner.runtime.publication.phase == MM_MOVIE_FRAME_PARTIAL);
    s = init(&h);
    h.owner.data.currentFrame = 1;
    CHECK(mm_scene_thumbnail(&s) == &h.new_bitmap && !h.seek_calls);
    s = init(&h);
    h.owner.data.currentFrame = 10;
    CHECK(mm_scene_thumbnail(&s) == &h.new_bitmap && h.owner.data.currentFrame == 1 && h.seek_calls == 1);
    s = init(&h);
    h.owner.data.currentFrame = 0;
    CHECK(mm_scene_thumbnail(&s) == &h.new_bitmap && h.owner.data.currentFrame == 1 && h.seek_calls == 1);
    s = init(&h);
    h.owner.data.currentFrame = 9;
    CHECK(mm_scene_thumbnail(&s) == &h.new_bitmap && h.owner.data.currentFrame == 9 && h.seek_calls == 2);
}
static void test_edit_publication(void)
{
    Host h;
    MMMovieSaveState other = {0};
    MMSceneThumbnailServices t = init(&h);
    mm_movie_save_mark_edit(&h.save_state, 0);
    mm_scene_owner_mark_edit(t.owner);
    CHECK(h.save_state.autosaveDirty && !h.save_state.documentDirty);
    mm_movie_save_mark_edit(&h.save_state, 0);
    mm_scene_owner_set_movie(t.owner, NULL, NULL);
    mm_scene_owner_mark_edit(t.owner);
    CHECK(!mm_movie_save_dirty(&h.save_state) && !t.owner->movie);
    mm_scene_owner_set_movie(t.owner, &other, &other);
    other.documentDirty = 1;
    mm_scene_owner_mark_edit(t.owner);
    CHECK(other.autosaveDirty && other.documentDirty && !mm_movie_save_dirty(&h.save_state));
}
typedef struct ThumbnailArchive
{
    MMChunkEntry chunks[4];
    unsigned char bytes[1600], image[4];
    int missing, reads, images;
} ThumbnailArchive;

static int archived_entry(void *context, MMU32 position, MMChunkEntry *entry)
{
    const ThumbnailArchive *archive = context;
    *entry = archive->chunks[position];
    return 1;
}

static int archived_child(void *context, MMU32 parent, MMU32 index, MMChunkChild *child)
{
    (void)context;
    CHECK(parent == 2 && index == 0);
    child->type = MM_SCENE_THUMBNAIL_TYPE;
    child->number = 6;
    child->slot = 0;
    return 1;
}

static int locate_archived_thumbnail(void *context, MMU32 type, MMU32 number, MMBlockFile *out, int *packed)
{
    ThumbnailArchive *archive = context;
    const MMChunkEntry *entry = archive->chunks + (type == MM_SCENE_THUMBNAIL_TYPE ? 3 : number ? 1 : 0);
    CHECK(entry->type == type && entry->number == number);
    if (type == MM_SCENE_THUMBNAIL_TYPE)
    {
        ++archive->reads;
        if (archive->missing)
            return 0;
    }
    out->file = archive;
    out->offset = entry->offset;
    out->length = entry->bytes;
    *packed = (entry->flags & MM_CHUNK_PACKED) != 0;
    return 1;
}

static int read_archived_bytes(void *context, void *file, MMU32 offset, void *out, size_t bytes)
{
    const ThumbnailArchive *archive = context;
    CHECK(file == context && offset <= sizeof(archive->bytes) && bytes <= sizeof(archive->bytes) - offset);
    memcpy(out, archive->bytes + offset, bytes);
    return 1;
}

static int refuse_archive_write(void *context, void *file, MMU32 offset, const void *bytes, size_t count)
{
    (void)context; (void)file; (void)offset; (void)bytes; (void)count;
    return 0;
}

static int write_thumbnail_fixture(void *context, MMU32 offset, const void *bytes, size_t count)
{
    memcpy((unsigned char *)context + offset, bytes, count);
    return 1;
}

static unsigned char *archive_image(void *context, MMU32 width, MMU32 height)
{
    ThumbnailArchive *archive = context;
    CHECK(width == 1 && height == 1);
    ++archive->images;
    return archive->image;
}

static int render_archived(ThumbnailArchive *archive, int poster, MMU32 packed_limit)
{
    MMChunkAccess chunks = {NULL, 4, archived_entry, archived_child};
    MMChunkPayloadServices payload = {0};
    MMArchiveReaderOptions options = {0};
    MMSceneThumbnailPreview preview;
    ResourceTestBlock block;
    unsigned char fallback[1024] = {0};
    int status;
    fallback[5 * 4] = 21;
    fallback[5 * 4 + 2] = 23;
    chunks.context = archive;
    resource_block_init(&block, archive, read_archived_bytes, refuse_archive_write);
    payload.handles = mm_chunk_handle_services();
    payload.files = &block.files;
    payload.locate = locate_archived_thumbnail;
    options.max_packed_bytes = packed_limit;
    CHECK(mm_archive_reader_open(&chunks, archive, &payload, &options, &preview.archive) == MM_ARCHIVE_READ_OK);
    preview.resources = preview.archive;
    preview.context = archive;
    preview.image = archive_image;
    preview.palette = fallback;
    status = poster ? mm_scene_thumbnail_poster(6, &preview) : mm_scene_thumbnail_preview(4, &preview);
    mm_archive_reader_close(preview.archive);
    return status;
}

static void test_archived_thumbnail(void)
{
    ThumbnailArchive archive = {0};
    MMChunkEntry palette = {0x474c4352UL, 0, 0, 1036, 0, 0, 0, 0};
    MMChunkEntry preferred = {0x474c4352UL, 0x20001UL, 1036, 1, 0, 0, 0, 0};
    MMChunkEntry scene = {MM_SCENE_CHUNK, 4, 0, 0, 0, 1, 0, 0};
    MMChunkEntry thumbnail = {MM_SCENE_THUMBNAIL_TYPE, 6, 1052, 0, MM_CHUNK_PACKED, 0, 0, 0};
    const MMMaskedRect bounds = {0, 0, 1, 1};
    const unsigned char pixel = 5;
    unsigned char wire[128], *packed = archive.bytes + thumbnail.offset;
    MMStorageWriter writer = {NULL, 0, write_thumbnail_fixture};
    MMCollectionHeader header = {0};
    MMMaskedOwner *bitmap = mm_masked_owner_new(&pixel, 1, 1, &bounds, 0, 0, 0, 0, 0, NULL);
    MMI32 encoded;
    CHECK(bitmap);
    writer.context = wire;
    writer.length = mm_masked_owner_bitmap(bitmap)->bytes;
    CHECK(writer.length <= sizeof(wire) && mm_masked_owner_write(bitmap, &writer));
    mm_masked_owner_release(bitmap);
    memcpy(packed, "KCD2", 4);
    packed[7] = (unsigned char)writer.length;
    CHECK(mm_codec_encode(MM_CODEC_KCD2, wire, writer.length, packed + 8,
                          sizeof(archive.bytes) - thumbnail.offset - 8, &encoded, NULL) == MM_DATA_OK);
    thumbnail.bytes = 8 + (MMU32)encoded;
    archive.chunks[0] = palette;
    archive.chunks[1] = preferred;
    archive.chunks[2] = scene;
    archive.chunks[3] = thumbnail;
    header.kind = MM_COLLECTION_ARRAY;
    header.big_endian = mm_masked_native_big_endian();
    header.width = 4;
    header.count = 256;
    CHECK(mm_collection_header_write(&header, archive.bytes, palette.bytes) == MM_STORAGE_OK);
    archive.bytes[12 + 5 * 4] = 31;
    archive.bytes[12 + 5 * 4 + 2] = 33;

    CHECK(render_archived(&archive, 0, 1024) == MM_SCENE_THUMBNAIL_OK && archive.images == 1 &&
          archive.image[0] == 23 && archive.image[2] == 21 && archive.image[3] == 255);
    CHECK(render_archived(&archive, 1, 1024) == MM_SCENE_THUMBNAIL_OK && archive.images == 2 &&
          archive.image[0] == 33 && archive.image[2] == 31 && archive.image[3] == 255);
    header.count = 1;
    archive.chunks[1].bytes = 16;
    CHECK(mm_collection_header_write(&header, archive.bytes + preferred.offset, 16) == MM_STORAGE_OK);
    CHECK(render_archived(&archive, 1, 1024) == MM_SCENE_THUMBNAIL_OK && archive.images == 2);
    CHECK(render_archived(&archive, 0, 8) == MM_SCENE_THUMBNAIL_DECODE && archive.images == 2);
    archive.missing = 1;
    CHECK(render_archived(&archive, 1, 1024) == MM_SCENE_THUMBNAIL_READ && archive.images == 2);
    archive.missing = 0;
    archive.reads = 0;
    archive.chunks[3].bytes = 1024UL * 1024UL + 1;
    CHECK(render_archived(&archive, 0, 1024) == MM_SCENE_THUMBNAIL_READ && !archive.reads);
}

int main(void)
{
    static const MMBackgroundOwnerHost host = {0};
    background = mm_background_owner_create(&host);
    CHECK(background);
    test_gates();
    test_render();
    test_edit_publication();
    test_archived_thumbnail();
    mm_background_owner_release(background);
    puts("Scene thumbnail policy passed");
    return 0;
}
