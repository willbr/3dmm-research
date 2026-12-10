#include "caption_catalog.h"
#include "archive_file.h"
#include "caption_playback.h"
#include "movie_fonts.h"
#include "studio_caption_fonts.h"
#include "mm/caption_render.h"
#include "mm/caption_scene.h"
#include "mm/file_font_host.h"
#include "mm/movie_data.h"
#include "mm/movie_source_ids.h"
#include "mm/native_archive_file.h"
#include "mm/native_text.h"
#include "mm/preview_frame.h"
#include "mm/preview_media.h"
#include "mm/preview_session.h"
#include "mm/scene_data.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#define RGB 0x01000000UL
#define CLEAR 0xffffffffUL

MarcusCaptionList *marcus_caption_catalog_create(unsigned long document, MMU32 scene, MMI32 first, MMI32 last,
                                                 MMI32 current)
{
    MarcusCaptionList *list = calloc(1, sizeof(*list));
    MarcusCaptionOptions *value;
    if (!list)
        return NULL;
    list->document = document;
    list->scene = scene;
    list->first_frame = first;
    list->last_frame = last;
    value = &list->defaults;
    value->x = 32;
    value->y = MM_CAPTION_HEIGHT - 88;
    value->width = MM_CAPTION_WIDTH - 2 * value->x;
    value->height = 56;
    value->first_frame = current - first + 1;
    value->last_frame = last - first + 1;
    value->through_end = value->transparent = 1;
    value->font_size = 20;
    value->alignment = 2;
    value->ink = 0xffffffUL;
    memcpy(value->font, "Arial", sizeof("Arial"));
    return list;
}

static void clear_rows(MarcusCaptionEntry *rows, int count)
{
    int i;
    for (i = 0; i < count; ++i)
        free(rows[i].text);
    free(rows);
}

static void clear_fonts(char **names, int count)
{
    int i;
    for (i = 0; i < count; ++i)
        free(names[i]);
    free(names);
}

void marcus_captions_destroy(MarcusCaptionList *list)
{
    if (list)
    {
        clear_rows(list->entries, list->count);
        clear_fonts(list->font_names, list->font_count);
        free(list);
    }
}

int marcus_caption_count(const MarcusCaptionList *list)
{
    return list ? list->count : 0;
}

const MarcusCaptionEntry *marcus_caption_catalog_entry(const MarcusCaptionList *list, int index)
{
    return list && index >= 0 && index < list->count ? &list->entries[index] : NULL;
}

const char *marcus_caption(const MarcusCaptionList *list, int index, MarcusCaptionOptions *options)
{
    const MarcusCaptionEntry *entry;
    if (list && index == -1)
    {
        if (options)
            *options = list->defaults;
        return "";
    }
    entry = marcus_caption_catalog_entry(list, index);
    if (!entry)
        return NULL;
    if (options)
        *options = entry->options;
    return entry->text;
}

int marcus_caption_catalog_current(const MarcusCaptionList *list, unsigned long document, const MarcusSceneRows *scenes,
                                    MMI32 selected)
{
    const MarcusScene *rows = (const MarcusScene *)scenes->storage.buffers[0].data;
    return list && list->document == document && selected >= 0 && (size_t)selected < scenes->count &&
           list->scene == (MMU32)rows[selected].chunk;
}

int marcus_caption_catalog_hit(const MarcusCaptionList *list, const MMCaptionPresentation *presentation, MMI32 x, MMI32 y,
                               const MMU32 *hidden)
{
    MMU32 chunk;
    int i;
    if (!mm_caption_presentation_hit(presentation, x, y, hidden, &chunk))
        return -1;
    for (i = 0; i < list->count; ++i)
        if (list->entries[i].chunk == chunk)
            return i;
    return -1;
}

enum { TARGET_NONE, TARGET_NEW, TARGET_AUTHORED };

void marcus_caption_target_set(MarcusCaptionTarget *target, const MarcusCaptionList *list, int index,
                               unsigned long document, const MarcusSceneRows *scenes, MMI32 selected,
                               int prepared_draft)
{
    const MarcusCaptionEntry *entry = marcus_caption_catalog_entry(list, index);
    if (!marcus_caption_catalog_current(list, document, scenes, selected) ||
        (!entry && !(prepared_draft && index == -1)))
    {
        target->kind = TARGET_NONE;
        return;
    }
    target->document = document;
    target->scene = selected;
    target->kind = entry ? TARGET_AUTHORED : TARGET_NEW;
    target->chunk = entry ? entry->chunk : 0;
}

const MMU32 *marcus_caption_target_resolve(const MarcusCaptionTarget *target, unsigned long document, MMI32 selected,
                                         int *editing)
{
    const int active = target->kind != TARGET_NONE && target->document == document && target->scene == selected;
    if (editing)
        *editing = active;
    return active && target->kind == TARGET_AUTHORED ? &target->chunk : NULL;
}

const char *marcus_caption_font_name(const MarcusCaptionList *list, int index)
{
    return list && index >= 0 && index < list->font_count ? list->font_names[index] : NULL;
}

int marcus_caption_query_hit(const MarcusCaptionQuery *view, const MarcusCaptionList *list, MMI32 x, MMI32 y)
{
    const MMU32 *hidden;
    if (!marcus_caption_catalog_current(list, view->document, view->scenes, view->selected))
        return -1;
    hidden = marcus_caption_target_resolve(view->target, view->document, view->selected, NULL);
    return marcus_caption_catalog_hit(list, &view->captions->presentation, x, y, hidden);
}

const char *marcus_caption_query_font(const MarcusCaptionQuery *view, const MarcusCaptionList *list, int index)
{
    if (!marcus_caption_catalog_current(list, view->document, view->scenes, view->selected))
        return NULL;
    return marcus_caption_font_name(list, index);
}

const MarcusCaptionStop *marcus_caption_query_positions(const MMCaptionScene *captions, int *count, int *scroll)
{
    if (captions && count && scroll)
        return mm_caption_scene_stops(captions, count, scroll);
    if (count)
        *count = 0;
    if (scroll)
        *scroll = 0;
    return NULL;
}

int marcus_caption_catalog_valid_edit(const MarcusCaptionList *list, int index, const MarcusCaptionOptions *options,
                                      const char *text, int allow_delete)
{
    if (!list || index < -1 || index >= list->count)
        return 0;
    if (!text)
        return allow_delete && index >= 0;
    return options && memchr(options->font, 0, sizeof(options->font));
}

void marcus_caption_live_select(const MarcusCaptionLive *live, MMCaptionScene *captions,
                                const MarcusCaptionList *list, int index)
{
    mm_caption_scene_clear_draft(captions);
    marcus_caption_target_set(live->target, list, index, live->document, live->scenes, live->selected, 0);
}

static int prepare_caption_draft(const MarcusCaptionList *, int index, const MarcusCaptionOptions *, const char *text,
                                 const MarcusSceneArchiveSource *, const MarcusCaptionArchiveHost *, MMPreviewOwnedCaption *,
                                 int *detail);

static MarcusCaptionArchiveHost caption_archive_host(const MarcusCaptionLiveHost *live)
{
    MarcusCaptionArchiveHost host;
    host.archive = live->files;
    host.encoding = mm_native_text_host();
    host.bad_string = live->bad_string;
    host.creator = MM_MOVIE_CREATOR;
    return host;
}

int marcus_caption_live_draft(const MarcusCaptionLive *live, const MarcusCaptionList *list, int index,
                              const MarcusCaptionOptions *options, const char *text, const MarcusCaptionLiveHost *host,
                              int *layout_status, int *detail)
{
    MarcusCaptionArchiveHost archive;
    MMPreviewOwnedCaption draft = {0};
    MarcusSceneArchiveSource source;
    int status;

    *layout_status = 0;
    *detail = 0;
    if (!marcus_caption_catalog_current(list, live->document, live->scenes, live->selected) ||
        !marcus_caption_catalog_valid_edit(list, index, options, text, 0))
        return MARCUS_CAPTION_CATALOG_INPUT;
    archive = caption_archive_host(host);
    source = marcus_scene_archive_source(live->archives, live->added, list->scene);
    status = prepare_caption_draft(list, index, options, text, &source, &archive, &draft, detail);
    if (status == MARCUS_CAPTION_CATALOG_OK)
        *layout_status = marcus_caption_install_draft(host->draft_scene, &draft, host->fonts);
    mm_preview_owned_caption_dispose(&draft);
    if (status != MARCUS_CAPTION_CATALOG_OK)
        return status;
    if (*layout_status)
        return MARCUS_CAPTION_CATALOG_FAILED;
    marcus_caption_target_set(live->target, list, index, live->document, live->scenes, live->selected, 1);
    return MARCUS_CAPTION_CATALOG_OK;
}

int marcus_caption_live_edit(const MarcusCaptionLive *live, const MarcusCaptionList *list, int index,
                             const MarcusCaptionOptions *options, const char *text, const MarcusCaptionLiveHost *host,
                             int *detail)
{
    MarcusCaptionArchiveHost archive;
    MMMovieSceneArchiveEdit edit = {0};
    MarcusSceneArchiveSource source;
    int status;

    *detail = 0;
    if (!marcus_caption_catalog_current(list, live->document, live->scenes, live->selected))
        return MARCUS_CAPTION_CATALOG_STALE;
    if (!marcus_caption_catalog_valid_edit(list, index, options, text, 1))
        return MARCUS_CAPTION_CATALOG_INPUT;
    if (!host->cancel_previews(host->context))
        return MARCUS_CAPTION_CATALOG_CANCELLED;
    archive = caption_archive_host(host);
    edit.scene = list->scene;
    source = marcus_scene_archive_source(live->archives, live->added, edit.scene);
    status = marcus_caption_catalog_save(list, index, options, text, &source, &archive,
                                        &edit.chunk, &edit.file, detail);
    if (status != MARCUS_CAPTION_CATALOG_OK)
        return status;
    if (!mm_movie_source_ids_take(live->sources, live->retail_source, &edit.source))
        return MARCUS_CAPTION_CATALOG_SOURCE;
    status = marcus_publish_scene_archive(&edit, &host->archive);
    if (status == MARCUS_SCENE_EDIT_MEMORY)
        return MARCUS_CAPTION_CATALOG_MEMORY;
    return status == MARCUS_SCENE_EDIT_OK ? MARCUS_CAPTION_CATALOG_OK : MARCUS_CAPTION_CATALOG_FAILED;
}

static void caption_input(MMCaptionEditInput *out, const MarcusCaptionOptions *value, const char *text)
{
    MMCaptionEditOptions *options = &out->options;
    options->x = value->x;
    options->y = value->y;
    options->width = value->width;
    options->height = value->height;
    options->first = value->first_frame;
    options->last = value->last_frame;
    options->through_end = value->through_end;
    options->scrolling = value->scrolling;
    options->font_size = value->font_size;
    options->bold = value->bold;
    options->italic = value->italic;
    options->alignment = value->alignment;
    options->transparent = value->transparent;
    options->ink = value->ink;
    options->paper = value->paper;
    out->font = value->font;
    out->text = text;
}

static int prepare_caption_draft(const MarcusCaptionList *list, int index, const MarcusCaptionOptions *options,
                                 const char *text, const MarcusSceneArchiveSource *archive_source,
                                 const MarcusCaptionArchiveHost *host, MMPreviewOwnedCaption *out, int *detail)
{
    const MarcusCaptionEntry *entry = marcus_caption_catalog_entry(list, index);
    const unsigned short order = 1;
    MMMovieArchiveEditor editor = {0};
    MMRichTextArchive archive;
    MMCaptionDraftSource source;
    MMCaptionEditInput value, before;
    MMPrivateArchive *file = NULL;
    caption_input(&value, options, text);
    if (entry)
    {
        const char *path = marcus_scene_archive_path(archive_source, &host->archive);
        file = path && *path ? mm_native_private_archive_open_utf8(path, MM_PRIVATE_ARCHIVE_READ, host->archive.drafts.profile) : NULL;
        if (!file)
            return MARCUS_CAPTION_CATALOG_OPEN;
        editor = mm_private_archive_editor(file);
        archive = mm_private_archive_rich_text(file, &editor);
        caption_input(&before, &entry->options, entry->text);
    }
    else
    {
        editor.text_unit = host->archive.drafts.profile->unit;
        editor.system = host->archive.drafts.profile->encoding;
        editor.big_endian = *(const unsigned char *)&order == 0;
        archive = mm_rich_text_file_archive(&editor, NULL, host->archive.drafts.profile->swapped_unicode_encoding);
    }
    source.archive = &archive;
    source.encoding = host->encoding;
    source.first = list->first_frame;
    source.last = list->last_frame;
    source.original = entry ? &entry->chunk : NULL;
    source.bad_string = host->bad_string;
    *detail = mm_caption_edit_draft(&source, &value, entry ? &before : NULL, out);
    mm_private_archive_close(file);
    if (*detail == MM_CAPTION_EDIT_PREVIEW_MEMORY)
        return MARCUS_CAPTION_CATALOG_MEMORY;
    return *detail == MM_CAPTION_EDIT_OK ? MARCUS_CAPTION_CATALOG_OK : MARCUS_CAPTION_CATALOG_EDIT;
}

static int caption_draft_scene(MMPrivateArchive *file, const MarcusSceneArchiveSource *source, const MarcusCaptionArchiveHost *host,
                               const MarcusCaptionList *list, MMU32 *number, int *detail)
{
    const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
    MMSceneState scene;
    MMPrivateArchive *base;
    const char *path;
    if (source->mounted)
    {
        *number = source->mounted->chunk;
        return MARCUS_CAPTION_CATALOG_OK;
    }
    if (!mm_scene_init(&scene, editor.text_unit))
        return MARCUS_CAPTION_CATALOG_SAVE;
    scene.firstFrame = scene.currentFrame = list->first_frame;
    scene.lastFrame = list->last_frame;
    if (!mm_scene_archive_create(&editor, &scene, number))
        return MARCUS_CAPTION_CATALOG_SAVE;
    path = marcus_scene_archive_path(source, &host->archive);
    if (!path)
        return MARCUS_CAPTION_CATALOG_OPEN;
    if (!*path)
        return MARCUS_CAPTION_CATALOG_OK;
    base = mm_native_private_archive_open_utf8(path, MM_PRIVATE_ARCHIVE_READ, host->archive.drafts.profile);
    if (!base)
        return MARCUS_CAPTION_CATALOG_OPEN;
    *detail = mm_scene_caption_copy(base, list->scene, file, *number);
    mm_private_archive_close(base);
    return *detail == MM_SCENE_ARCHIVE_TEXT_OK ? MARCUS_CAPTION_CATALOG_OK : MARCUS_CAPTION_CATALOG_ARCHIVE;
}

int marcus_caption_catalog_save(const MarcusCaptionList *list, int index, const MarcusCaptionOptions *options,
                                const char *text, const MarcusSceneArchiveSource *source, const MarcusCaptionArchiveHost *host,
                                MMU32 *draft_scene, void **draft_file, int *detail)
{
    const MarcusCaptionEntry *entry = marcus_caption_catalog_entry(list, index);
    MMCaptionEditInput value, before;
    MMCaptionEditPlan plan;
    MMSceneArchiveText original;
    MMCaptionArchiveChange change;
    MMPrivateArchive *file;
    void *candidate = NULL;
    MMU32 number;
    int edit, scene, status;
    if (!marcus_caption_catalog_valid_edit(list, index, options, text, 1))
        return MARCUS_CAPTION_CATALOG_INPUT;
    if (text)
    {
        caption_input(&value, options, text);
        if (entry)
            caption_input(&before, &entry->options, entry->text);
        edit = mm_caption_edit_plan(&value, entry ? &before : NULL, MARCUS_CAPTION_UTF8_CAPACITY, &plan);
        if (edit == MM_CAPTION_EDIT_NO_CHANGE)
            return MARCUS_CAPTION_CATALOG_NO_CHANGE;
        if (edit != MM_CAPTION_EDIT_OK)
        {
            *detail = edit;
            return MARCUS_CAPTION_CATALOG_EDIT;
        }
    }
    file = marcus_scene_archive_stage(source, &host->archive, &candidate);
    if (!file)
        return MARCUS_CAPTION_CATALOG_OPEN;
    status = caption_draft_scene(file, source, host, list, &number, detail);
    if (status != MARCUS_CAPTION_CATALOG_OK)
        goto done;
    if (entry)
    {
        const MMMovieArchiveEditor editor = mm_private_archive_editor(file);
        const MMChunkAccess chunks = mm_chunk_edit_access(&editor.edit);
        original.slot = entry->slot;
        if (mm_chunk_link_number(&chunks, MM_SCENE_CHUNK, number, entry->slot, MM_TEXT_BOX, &original.number) != MM_CHUNK_OK ||
            (source->mounted && original.number != entry->chunk))
        {
            *detail = MM_SCENE_ARCHIVE_TEXT_CHANGED;
            status = MARCUS_CAPTION_CATALOG_ARCHIVE;
            goto done;
        }
    }
    change.scene = number;
    change.first = list->first_frame;
    change.last = list->last_frame;
    change.original = entry ? &original : NULL;
    change.plan = text ? &plan : NULL;
    change.encoding = host->encoding;
    scene = mm_caption_edit_private_archive(file, &change, &edit);
    if (edit != MM_CAPTION_EDIT_OK)
    {
        *detail = edit;
        status = MARCUS_CAPTION_CATALOG_EDIT;
    }
    else if (scene != MM_SCENE_ARCHIVE_TEXT_OK)
    {
        *detail = scene;
        status = MARCUS_CAPTION_CATALOG_ARCHIVE;
    }
    else
        status = mm_private_archive_save(file, host->creator) ? MARCUS_CAPTION_CATALOG_OK : MARCUS_CAPTION_CATALOG_SAVE;
    if (status == MARCUS_CAPTION_CATALOG_OK)
    {
        *draft_scene = number;
        *draft_file = candidate;
    }
done:
    mm_private_archive_close(file);
    return status;
}

typedef struct UTF8Buffer
{
    char *next;
    size_t remaining;
} UTF8Buffer;

static int write_utf8(void *p, const char *bytes, size_t count)
{
    UTF8Buffer *out = p;
    if (count > out->remaining)
        return 0;
    memcpy(out->next, bytes, count);
    out->next += count;
    out->remaining -= count;
    return 1;
}

static int editor_text(const MMRichTextState *body, const MMRichTextArchive *archive, const MMTextHost *encoding,
                       char **out, int *detail)
{
    const size_t limit = MARCUS_CAPTION_UTF8_CAPACITY - 1;
    MMRichTextStream stream;
    MMCaptionText words = {0};
    size_t length, capacity;
    UTF8Buffer buffer;
    char *text;
    int encoded;
    mm_rich_text_archive_stream(&stream, archive, &body->text);
    *detail = mm_caption_edit_load_text(&stream.stream, encoding, body->text_system, &words);
    if (*detail != MM_CAPTION_EDIT_OK)
        return MARCUS_CAPTION_CATALOG_EDIT;
    length = mm_caption_edit_normalize(words.text, words.count, 10);
    capacity = length <= limit / 3 ? length * 3 : limit;
    text = malloc(capacity + 1);
    if (!text)
    {
        mm_caption_edit_dispose_text(&words);
        return MARCUS_CAPTION_CATALOG_MEMORY;
    }
    buffer.next = text;
    buffer.remaining = capacity;
    encoded = mm_text_encode_utf8(words.text, length, &buffer, write_utf8);
    mm_caption_edit_dispose_text(&words);
    if (!encoded || memchr(text, 0, (size_t)(buffer.next - text)))
    {
        free(text);
        return encoded ? MARCUS_CAPTION_CATALOG_TEXT_LIMIT : MARCUS_CAPTION_CATALOG_UTF8;
    }
    *buffer.next = 0;
    *out = text;
    return MARCUS_CAPTION_CATALOG_OK;
}

static int editor_format(MarcusCaptionOptions *out, const MMTextBoxState *box, const MMRichTextState *body,
                         const MarcusCaptionList *list, const MMTextHost *encoding, int native_system,
                         const MMPreviewSession *session, int *detail)
{
    MMCaptionEditOptions fields;
    unsigned short units[MM_STRING_MAX];
    UTF8Buffer font;
    size_t length;
    MMU32 i, count;
    *detail = mm_caption_edit_read_box(box, list->first_frame, list->last_frame, &fields);
    if (*detail != MM_CAPTION_EDIT_OK)
        return MARCUS_CAPTION_CATALOG_EDIT;
    out->x = fields.x;
    out->y = fields.y;
    out->width = fields.width;
    out->height = fields.height;
    out->first_frame = fields.first;
    out->last_frame = fields.last;
    out->through_end = fields.through_end;
    out->scrolling = fields.scrolling;
    out->font_size = body->defaults.height;
    out->transparent = body->defaults.background == CLEAR;
    out->paper = out->transparent ? 0 : mm_preview_frame_presentation_colour(session, body->defaults.background) & 0xffffffUL;
    length = mm_text_utf16(encoding, mm_movie_title_text(&body->font), body->font.count * body->font.unit,
                           native_system, units, sizeof(units) / sizeof(*units));
    if (body->font.count && !length)
    {
        *detail = MM_CAPTION_EDIT_ENCODING;
        return MARCUS_CAPTION_CATALOG_EDIT;
    }
    font.next = out->font;
    font.remaining = sizeof(out->font) - 1;
    if (!mm_text_encode_utf8(units, length, &font, write_utf8))
        return MARCUS_CAPTION_CATALOG_FONT_LIMIT;
    *font.next = 0;
    count = mm_text_collection_count(body->properties);
    for (i = 0; i < count; ++i)
    {
        MMU32 property[2];
        if (!mm_text_collection_property(body->properties, i, property) || (property[0] & 0xffffffUL))
            continue;
        switch (property[0] >> 24)
        {
        case MM_CAPTION_STYLE:
            out->bold = (property[1] & 1) != 0;
            out->italic = (property[1] & 2) != 0;
            break;
        case MM_CAPTION_FOREGROUND:
            out->ink = mm_preview_frame_presentation_colour(session, RGB + property[1]) & 0xffffffUL;
            break;
        case MM_CAPTION_ALIGNMENT:
            out->alignment = property[1] >> 24;
            break;
        }
    }
    return MARCUS_CAPTION_CATALOG_OK;
}

static int load_catalog(MarcusCaptionList *list, MMPrivateArchive *file, MMU32 archive_scene, const MMTextHost *encoding,
                        int native_system, const MMPreviewSession *session, int *detail)
{
    MMMovieArchiveEditor editor = mm_private_archive_editor(file);
    MMRichTextArchive archive = mm_private_archive_rich_text(file, &editor);
    MMSceneArchiveText *links;
    MarcusCaptionEntry *rows = NULL;
    MMU32 count, i;
    int status = MARCUS_CAPTION_CATALOG_OK;
    *detail = mm_scene_archive_list_text(&editor, archive_scene, &links, &count);
    if (*detail != MM_SCENE_ARCHIVE_TEXT_OK)
        return MARCUS_CAPTION_CATALOG_ARCHIVE;
    if (count > INT_MAX || (size_t)count > (size_t)-1 / sizeof(*rows) ||
        (count && !(rows = calloc(count, sizeof(*rows)))))
        status = MARCUS_CAPTION_CATALOG_MEMORY;
    for (i = 0; status == MARCUS_CAPTION_CATALOG_OK && i < count; ++i)
    {
        MMTextChunk chunk;
        MMTextBoxState box;
        MMRichTextState body;
        rows[i].slot = links[i].slot;
        rows[i].chunk = links[i].number;
        mm_rich_text_init(&body, editor.text_unit, editor.system);
        if (mm_text_box_read(&box, rows[i].chunk, &chunk, &editor) <= 0 ||
            mm_rich_text_archive_read(&body, &chunk, &archive) <= 0)
            status = MARCUS_CAPTION_CATALOG_BOX;
        else
        {
            status = editor_text(&body, &archive, encoding, &rows[i].text, detail);
            if (status == MARCUS_CAPTION_CATALOG_OK)
                status = editor_format(&rows[i].options, &box, &body, list, encoding, native_system, session, detail);
        }
        mm_rich_text_archive_dispose(&body, &archive);
    }
    mm_scene_archive_free_text_list(links);
    if (status != MARCUS_CAPTION_CATALOG_OK)
    {
        if (rows)
            clear_rows(rows, (int)count);
        return status;
    }
    clear_rows(list->entries, list->count);
    list->entries = rows;
    list->count = (int)count;
    return status;
}

static int load_live_catalog(MarcusCaptionList *list, const MarcusSceneArchiveSource *source, const MMPreviewSession *session,
                             const MarcusCaptionArchiveHost *host, int *detail)
{
    const char *path = marcus_scene_archive_path(source, &host->archive);
    MMPrivateArchive *file;
    int status;
    if (!path)
        return MARCUS_CAPTION_CATALOG_OPEN;
    if (!*path)
        return MARCUS_CAPTION_CATALOG_OK;
    file = mm_native_private_archive_open_utf8(path, MM_PRIVATE_ARCHIVE_READ, host->archive.drafts.profile);
    if (!file)
        return MARCUS_CAPTION_CATALOG_OPEN;
    status = load_catalog(list, file, source->mounted ? source->mounted->chunk : list->scene,
                          host->encoding, host->archive.drafts.profile->encoding,
                          session, detail);
    mm_private_archive_close(file);
    return status;
}

int marcus_caption_live_catalog(const MarcusCaptionLive *live, const MMPreviewSession *session,
                                const MarcusCaptionLiveHost *host,
                                MarcusCaptionList **out, int *detail)
{
    MarcusCaptionArchiveHost archive;
    const MarcusScene *rows = (const MarcusScene *)live->scenes->storage.buffers[0].data;
    const MMPreviewLiveStatus *frame = &session->live.status;
    MarcusCaptionList *list;
    MarcusSceneArchiveSource source;
    int status;

    *out = NULL;
    *detail = 0;
    if (live->selected < 0 || (size_t)live->selected >= live->scenes->count)
        return MARCUS_CAPTION_CATALOG_NO_SCENE;
    if (frame->last >= frame->first && (MMU32)frame->last - (MMU32)frame->first >= (MMU32)INT_MAX)
        return MARCUS_CAPTION_CATALOG_RANGE;
    if (!host->cancel_previews(host->context))
        return MARCUS_CAPTION_CATALOG_CANCELLED;
    list = marcus_caption_catalog_create(live->document, (MMU32)rows[live->selected].chunk,
                                         frame->first, frame->last, frame->frame);
    if (!list)
        return MARCUS_CAPTION_CATALOG_MEMORY;
    archive = caption_archive_host(host);
    source = marcus_scene_archive_source(live->archives, live->added, list->scene);
    status = load_live_catalog(list, &source, session, &archive, detail);
    if (status == MARCUS_CAPTION_CATALOG_OK)
        *out = list;
    else
        marcus_captions_destroy(list);
    return status;
}

typedef struct FontCandidate
{
    const char *name;
    size_t bytes, order;
} FontCandidate;

typedef struct FontCandidates
{
    FontCandidate *rows;
    size_t count;
    const MMFontSources *bundled;
    const MMTextHost *encoding;
    unsigned native_unit;
} FontCandidates;

static unsigned fold(unsigned c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int font_key(const FontCandidate *a, const FontCandidate *b)
{
    size_t i;
    for (i = 0; i < a->bytes && i < b->bytes; ++i)
    {
        unsigned x = fold((unsigned char)a->name[i]);
        unsigned y = fold((unsigned char)b->name[i]);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return a->bytes < b->bytes ? -1 : a->bytes != b->bytes;
}

static int order_fonts(const void *left, const void *right)
{
    const FontCandidate *a = left, *b = right;
    int key = font_key(a, b);
    if (key)
        return key;
    return a->order < b->order ? -1 : a->order != b->order;
}

static int collect_font(void *context, const char *name, size_t bytes, int fixed_pitch)
{
    FontCandidates *fonts = context;
    MMMovieTitle font;
    FontCandidate *row;
    (void)fixed_pitch;
    mm_movie_title_init(&font, fonts->native_unit);
    if (mm_caption_edit_font(name, bytes, fonts->encoding, &font) == MM_CAPTION_EDIT_OK)
    {
        row = &fonts->rows[fonts->count];
        row->name = name;
        row->bytes = bytes;
        row->order = fonts->count++;
    }
    return 1;
}

static int collect_bundled_font(void *context, size_t index)
{
    const FontCandidates *fonts = context;
    const MMFontSourceInfo *info = &fonts->bundled->faces[index].info;
    return collect_font(context, info->face.family, info->face.family_length, info->fixed_pitch);
}

int marcus_caption_catalog_native_fonts(MarcusCaptionList *list, const MarcusBundledFonts *bundled)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    return marcus_caption_catalog_fonts(list, mm_studio_file_font_host(), marcus_bundled_fonts_sources(bundled),
                                        mm_native_text_host(), profile.unit);
}

int marcus_caption_catalog_fonts(MarcusCaptionList *list, const MMFileFontHost *installed, const MMFontSources *bundled,
                                 const MMTextHost *encoding, unsigned native_unit)
{
    FontCandidates fonts;
    MMFontCatalogSource catalog;
    char **names = NULL;
    int selected = 0;
    size_t i, count = bundled ? bundled->count : 0;
    if (installed)
    {
        if (installed->installed.count >= (size_t)-1 - count)
            return 0;
        count += installed->installed.count + 1; /* Includes the System alias. */
    }
    if (count > INT_MAX || count > (size_t)-1 / sizeof(*fonts.rows))
        return 0;
    fonts.rows = count ? malloc(count * sizeof(*fonts.rows)) : NULL;
    if (count && !fonts.rows)
        return 0;
    fonts.count = 0;
    fonts.bundled = bundled;
    fonts.encoding = encoding;
    fonts.native_unit = native_unit;
    if (installed && !mm_file_font_host_families(installed, collect_font, &fonts))
        fonts.count = 0;
    if (bundled)
    {
        catalog = mm_font_sources_catalog(bundled);
        if (!mm_font_catalog_families(&catalog, 1, collect_bundled_font, &fonts))
            goto failed;
    }
    if (fonts.count && !(names = calloc(fonts.count, sizeof(*names))))
        goto failed;
    if (fonts.count > 1)
        qsort(fonts.rows, fonts.count, sizeof(*fonts.rows), order_fonts);
    for (i = 0; i < fonts.count; ++i)
    {
        const FontCandidate *font = &fonts.rows[i];
        if (i + 1 < fonts.count && !font_key(font, &fonts.rows[i + 1]))
            continue;
        names[selected] = malloc(font->bytes + 1);
        if (!names[selected])
            goto failed;
        memcpy(names[selected], font->name, font->bytes);
        names[selected++][font->bytes] = 0;
    }
    free(fonts.rows);
    clear_fonts(list->font_names, list->font_count);
    list->font_names = names;
    list->font_count = selected;
    return 1;
failed:
    clear_fonts(names, selected);
    free(fonts.rows);
    return 0;
}
