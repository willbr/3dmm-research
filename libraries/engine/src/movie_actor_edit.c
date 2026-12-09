#include "actor_archive_internal.h"
#include "mm/chunk_ops.h"
#include "mm/movie_scene_journal.h"
#include "mm/private_archive.h"
#include "mm/scene_data.h"
#include "mm/string_ops.h"
#include "mm/template_create.h"
#include <string.h>

#define ACTOR_TYPE 0x41435452UL
#define MATERIAL_TYPE 0x4d54524cUL

typedef struct SceneTextArchive
{
    MMPrivateArchive *source, *destination;
} SceneTextArchive;

static int copy_scene_text_asset(void *context, MMU32 type, MMU32 number, MMU32 *out)
{
    const SceneTextArchive *archives = context;
    return mm_private_archive_copy(archives->source, archives->destination, type, number, 0, out);
}

static MMU32 scene_text_name(const MMMovieArchiveEditor *editor, const MMTextAuthorName *name,
                             unsigned short buffer[MM_TEXT_NAME_BYTES])
{
    const size_t count = strlen(name->legacy);
    if (editor->text_unit == 2)
        return (MMU32)mm_text_utf16(NULL, name->legacy, count, MM_TEXT_WINDOWS, buffer, MM_TEXT_NAME_BYTES);
    memcpy(buffer, name->legacy, count);
    if (editor->system == MM_TEXT_MAC)
        mm_text_map_bytes(buffer, count, 0);
    return (MMU32)count;
}

static int retail_movie(const MMActorAuthorHost *host, MMMovieArchiveRoot *root, MMI32 *source, int *detail)
{
    const MMMovieArchiveEditor *editor = host->destination;
    *detail = mm_movie_archive_ensure_root(editor, root);
    if (*detail != MM_MOVIE_SCENE_ARCHIVE_OK)
        return MM_ACTOR_AUTHOR_ROOT;
    *detail = mm_movie_archive_register_source(editor, host->text, root->number, root->created ? 1 : 2, NULL, source);
    return *detail == MM_MOVIE_SOURCE_EDIT_OK ? MM_ACTOR_AUTHOR_OK : MM_ACTOR_AUTHOR_SOURCE;
}

static int publish_actor(const MMMovieArchiveEditor *editor, MMU32 movie, const MMActorArchivePlacement *placement,
                         const MMActorHeader *header, MMU32 flags, const void *name, MMU32 characters, int *detail)
{
    MMActorArchiveName entry;
    entry.actor.actor_id = header->actor_id;
    entry.actor.reference_count = 1;
    entry.actor.source_id = header->source_id;
    entry.actor.browser_flags = flags;
    entry.actor.template_type = header->template_type;
    entry.actor.template_number = header->template_number;
    entry.text = name;
    entry.characters = characters;
    entry.replace_existing = placement == NULL;
    *detail = mm_actor_archive_register(editor, movie, placement, &entry);
    return *detail == MM_ACTOR_REGISTER_OK ? MM_ACTOR_AUTHOR_OK : MM_ACTOR_AUTHOR_REGISTER;
}

static int create_actor(const MMMovieArchiveEditor *editor, MMU32 number, const MMActorHeader *header)
{
    MMU32 assigned;
    if (!editor->add(editor->context, ACTOR_TYPE, sizeof(*header), &assigned, NULL) ||
        !editor->put(editor->context, ACTOR_TYPE, assigned, header, sizeof(*header)))
        return MM_ACTOR_AUTHOR_WRITE_ACTOR;
    if (assigned == number)
        return MM_ACTOR_AUTHOR_OK;
    if (mm_chunk_move(&editor->edit, ACTOR_TYPE, assigned, ACTOR_TYPE, number) != MM_CHUNK_OK)
        return MM_ACTOR_AUTHOR_ACTOR_NUMBER;
    return MM_ACTOR_AUTHOR_OK;
}

static int insert_actor(const MMActorAuthorHost *host, const MMActorInsert *insert, const MMTemplateState *tmpl,
                        int require_current_bounds, int *detail)
{
    const MMMovieArchiveEditor *editor = host->destination;
    MMSceneState scene;
    MMMovieArchiveRoot root;
    MMActorHeader header = {0};
    MMActorArchivePlacement placement;
    MMChunkChild text = {MM_TMPL, 0, 0};
    unsigned short angles[3];
    MMU32 number, flags, i;
    MMI32 retail;
    int status;
    number = insert->template_number;
    if (((tmpl->flags & MM_TEMPLATE_TEXT) != 0) != (insert->embedded_text != 0))
        return MM_ACTOR_AUTHOR_TEMPLATE;
    if (!mm_scene_archive_read_header(editor, insert->scene, &scene) ||
        (require_current_bounds && (insert->first < scene.firstFrame || insert->first > scene.lastFrame)))
        return MM_ACTOR_AUTHOR_FRAME;
    for (i = 0; i < 3; ++i)
    {
        float value = insert->point[i];
        if (!(value >= -32768.0f && value < 32768.0f))
            return MM_ACTOR_AUTHOR_POSITION;
        header.translation[i] = (MMU32)(MMI32)(value * 65536.0f);
    }
    status = retail_movie(host, &root, &retail, detail);
    if (status != MM_ACTOR_AUTHOR_OK)
        return status;
    if (insert->embedded_text)
    {
        if (!host->copy(host->context, MM_TMPL, insert->template_number, &number))
            return MM_ACTOR_AUTHOR_COPY_TEMPLATE;
        if (!mm_actor_archive_set_font_source(editor, number, retail))
            return MM_ACTOR_AUTHOR_FONT;
    }
    header.order = 1;
    header.system = (unsigned short)editor->system;
    header.actor_id = insert->actor_id;
    header.first_frame = insert->first;
    header.last_frame = insert->last;
    header.source_id = insert->embedded_text ? 0 : retail;
    header.template_type = MM_TMPL;
    header.template_number = number;
    status = create_actor(editor, insert->number, &header);
    if (status != MM_ACTOR_AUTHOR_OK)
        return status;
    text.number = number;
    if (insert->embedded_text && mm_chunk_adopt(&editor->edit, ACTOR_TYPE, insert->number, &text, 1) != MM_CHUNK_OK)
        return MM_ACTOR_AUTHOR_LINK_TEMPLATE;
    angles[0] = tmpl->x;
    angles[1] = tmpl->y;
    angles[2] = tmpl->z;
    if (!mm_actor_archive_write_stationary(editor, insert->number, insert->first, angles))
        return MM_ACTOR_AUTHOR_TRACK;
    placement.scene = insert->scene;
    placement.actor = insert->number;
    placement.first_frame = scene.firstFrame;
    placement.invalidate_thumbnail = insert->first == scene.firstFrame;
    flags = insert->embedded_text ? 2 : (tmpl->flags & MM_TEMPLATE_PROP) != 0;
    return publish_actor(editor, root.number, &placement, &header, flags, insert->name, insert->characters, detail);
}

static int read_template_header(void *out, const MMReadStream *stream)
{
    return mm_read_exact(stream, 0, out, MM_TEMPLATE_HEADER_BYTES);
}

int mm_actor_archive_insert(const MMActorAuthorHost *host, const MMActorInsert *insert, int *detail)
{
    const MMMovieArchiveEditor *source = host->source;
    MMTemplateState tmpl;
    unsigned char bytes[MM_TEMPLATE_HEADER_BYTES];
    if (mm_movie_archive_visit_payload(source, MM_TMPL, insert->template_number, read_template_header, bytes) <= 0)
        return MM_ACTOR_AUTHOR_READ_TEMPLATE;
    if (!mm_template_decode_header(bytes, source->big_endian, &tmpl))
        return MM_ACTOR_AUTHOR_TEMPLATE;
    return insert_actor(host, insert, &tmpl, 1, detail);
}

static MMActorInsert membership_insert(const MMMovieActorMembership *member)
{
    MMActorInsert insert = {0};
    insert.scene = member->actor.scene;
    insert.number = member->actor.number;
    insert.template_number = member->actor.template_number;
    insert.actor_id = member->actor.actor_id;
    insert.first = member->actor.first;
    insert.last = member->actor.last;
    insert.point = member->actor.point;
    return insert;
}

static int store_captured_actor(MMPrivateArchive *archive, const MMMovieArchiveEditor *editor, const MMTextHost *text,
                                const MMMovieActorMembership *member, const MMMovieActorTextEdit *words,
                                int *detail)
{
    SceneTextArchive archives;
    MMActorAuthorHost host = {0};
    MMActorInsert insert = membership_insert(member);
    MMTemplateState tmpl = {0};
    char ansi[MM_MOVIE_ACTOR_NAME_UNITS];
    unsigned short name[MM_TEXT_NAME_BYTES];
    host.destination = editor;
    host.text = text;
    tmpl.flags = member->draft.captured.flags;
    tmpl.x = member->draft.captured.angles[0];
    tmpl.y = member->draft.captured.angles[1];
    tmpl.z = member->draft.captured.angles[2];
    insert.name = member->draft.captured.name;
    insert.characters = member->draft.captured.name_units;
    if (words)
    {
        archives.source = words->file;
        archives.destination = archive;
        host.context = &archives;
        host.copy = copy_scene_text_asset;
        insert.embedded_text = 1;
        insert.name = name;
        insert.characters = scene_text_name(editor, &words->name, name);
        if (!insert.characters)
            return MM_ACTOR_AUTHOR_TEMPLATE;
    }
    else if (editor->text_unit == 1)
    {
        size_t count = mm_text_ansi_from_units(text, member->draft.captured.name, member->draft.captured.name_units,
                                               ansi, sizeof(ansi), 1);
        if (!count)
            return MM_ACTOR_AUTHOR_TEMPLATE;
        if (editor->system == MM_TEXT_MAC)
            mm_text_map_bytes(ansi, count, 0);
        insert.name = ansi;
        insert.characters = (MMU32)count;
    }
    /* The draft validated the entrance frame before later range edits. */
    return insert_actor(&host, &insert, &tmpl, 0, detail);
}

int mm_movie_actor_store_source(MMPrivateArchive *archive, MMPrivateArchive *library,
                               const MMTextHost *text, const MMMovieActorMembership *member, int *status, int *detail)
{
    const MMMovieArchiveEditor source = mm_private_archive_editor(library);
    const MMMovieArchiveEditor destination = mm_private_archive_editor(archive);
    const MMMovieArchiveEditor *editor = &destination;
    SceneTextArchive archives;
    MMActorAuthorHost host;
    MMActorInsert insert = membership_insert(member);
    MMTextAuthorName text_name;
    MMStringValue name = {0};
    unsigned short units[MM_STRING_MAX + 2];
    const char *ansi = member->draft.source.name;
    if (member->draft.source.file)
    {
        *status = mm_text_author_prepare_name(ansi, &text_name);
        if (*status != MM_TEXT_NAME_OK)
            return MM_MOVIE_ACTORS_NAME;
        ansi = text_name.legacy;
        insert.embedded_text = 1;
    }
    name.buffer = units;
    name.unit = editor->text_unit;
    mm_string_from_ansi(&name, text, ansi, strlen(ansi));
    insert.name = (const unsigned char *)units + name.unit;
    insert.characters = name.unit == 1 ? *(const unsigned char *)units : units[0];
    archives.source = library;
    archives.destination = archive;
    host.source = &source;
    host.destination = editor;
    host.text = text;
    host.context = &archives;
    host.copy = copy_scene_text_asset;
    *status = mm_actor_archive_insert(&host, &insert, detail);
    return *status == MM_ACTOR_AUTHOR_OK ? MM_MOVIE_ACTORS_STORED : MM_MOVIE_ACTORS_INSERT;
}

int mm_movie_membership_journal_store(const MMMovieActorMembershipJournal *journal, const MMMovieSceneOrder *order,
                                      const MMMovieTextJournal *texts, MMPrivateArchive *archive, const MMTextHost *text,
                                      const MMMovieActorMembershipSource *sources, int *status, int *detail)
{
    const MMMovieActorMembership *items = mm_movie_membership_journal_data(journal);
    const MMMovieArchiveEditor editor = mm_private_archive_editor(archive);
    MMPrivateArchive *retail = NULL;
    int result = MM_MOVIE_ACTORS_STORED;
    MMU32 i;
    for (i = 0; i < journal->count && result == MM_MOVIE_ACTORS_STORED; ++i)
    {
        const MMMovieActorMembership *item = items + i;
        const MMActorMembershipChange change = mm_actor_membership_change(NULL, &item->membership);
        if (!mm_movie_scene_order_has(order, item->actor.scene))
            continue;
        if (change == MM_ACTOR_MEMBERSHIP_ERASE)
        {
            if (!mm_actor_archive_remove(&editor, item->actor.scene, item->actor.number))
                result = MM_MOVIE_ACTORS_REMOVE;
        }
        else if (change == MM_ACTOR_MEMBERSHIP_INSERT)
        {
            *detail = 0;
            if (item->kind == MM_MOVIE_ACTOR_CAPTURED)
            {
                const MMMovieActorTextEdit *words = texts ? mm_movie_text_journal_find(texts, item->actor.scene,
                                                                                       item->actor.number) : NULL;
                *status = store_captured_actor(archive, &editor, text, item, words, detail);
                if (*status != MM_ACTOR_AUTHOR_OK)
                    result = MM_MOVIE_ACTORS_INSERT;
            }
            else if (item->kind == MM_MOVIE_ACTOR_PASTED)
            {
                if (!sources || !sources->paste || !sources->paste(sources->context, archive, item))
                    result = MM_MOVIE_ACTORS_PASTE;
            }
            else
            {
                const void *file = item->draft.source.file;
                MMPrivateArchive *library = sources && (file || !retail) ? sources->open(sources->context, file) : retail;
                if (!file)
                    retail = library;
                result = library ? mm_movie_actor_store_source(archive, library, text, item, status, detail) :
                                   file ? MM_MOVIE_ACTORS_DRAFT : MM_MOVIE_ACTORS_LIBRARY;
                if (file)
                    mm_private_archive_close(library);
            }
        }
    }
    mm_private_archive_close(retail);
    return result;
}

int mm_movie_scene_members_store(const MMMovieSceneJournal *journal, MMPrivateArchive *archive,
                                 const MMTextHost *text)
{
    int status, detail;
    return mm_movie_membership_journal_store(&journal->members, &journal->order, &journal->texts, archive, text,
                                             NULL, &status, &detail) == MM_MOVIE_ACTORS_STORED;
}

static int replace_child(const MMMovieArchiveEditor *editor, MMU32 actor, MMU32 type, MMU32 number)
{
    MMChunkAccess chunks;
    MMChunkChild previous = {0}, replacement = {0};
    previous.type = replacement.type = type;
    replacement.number = number;
    chunks = mm_chunk_edit_access(&editor->edit);
    if (mm_chunk_link_number(&chunks, ACTOR_TYPE, actor, 0, type, &previous.number) == MM_CHUNK_OK)
        /* A copied asset is a loner until adoption, even if the copy reused this key. */
        mm_chunk_unlink(&editor->edit, ACTOR_TYPE, actor, &previous);
    return mm_chunk_adopt(&editor->edit, ACTOR_TYPE, actor, &replacement, 1) == MM_CHUNK_OK;
}

static int replace_text_material(const MMActorAuthorHost *host, MMU32 actor, int *detail)
{
    MMU32 material;
    if (!host->copy(host->context, MATERIAL_TYPE, 0, &material))
        return MM_ACTOR_AUTHOR_COPY_MATERIAL;
    if (!replace_child(host->destination, actor, MATERIAL_TYPE, material))
        return MM_ACTOR_AUTHOR_LINK_MATERIAL;
    *detail = mm_actor_archive_set_material(host->destination, actor, material);
    return *detail == MM_ACTOR_EDIT_ARCHIVE_OK ? MM_ACTOR_AUTHOR_OK : MM_ACTOR_AUTHOR_MATERIAL_EVENTS;
}

int mm_actor_archive_replace_text(const MMActorAuthorHost *host, const MMActorTextReplacement *request, int *detail)
{
    const MMMovieArchiveEditor *editor = host->destination;
    MMMovieArchiveRoot root;
    MMActorHeader header;
    MMU32 number;
    MMI32 retail;
    int status;
    if (!host->copy(host->context, MM_TMPL, 0, &number))
        return MM_ACTOR_AUTHOR_COPY_TEMPLATE;
    status = retail_movie(host, &root, &retail, detail);
    if (status != MM_ACTOR_AUTHOR_OK)
        return status;
    if (request->retail_font && !mm_actor_archive_set_font_source(editor, number, retail))
        return MM_ACTOR_AUTHOR_FONT;
    if (!mm_actor_archive_read_actor(editor, request->actor, &header))
        return MM_ACTOR_AUTHOR_READ_ACTOR;
    if (request->retain_actor_font)
    {
        const MMChunkAccess chunks = mm_movie_archive_chunks(editor);
        MMU32 previous;
        if (mm_actor_template_link(&chunks, request->actor, 0, 0, &previous) != MM_CHUNK_OK ||
            !mm_actor_archive_keep_text_font(editor, previous, number))
            return MM_ACTOR_AUTHOR_FONT;
    }
    header.source_id = 0;
    header.wire_pointer_pad = 0;
    header.template_type = MM_TMPL;
    header.template_number = number;
    if (!mm_actor_archive_update_header(editor, request->actor, &header))
        return MM_ACTOR_AUTHOR_WRITE_ACTOR;
    if (!replace_child(editor, request->actor, MM_TMPL, number))
        return MM_ACTOR_AUTHOR_LINK_TEMPLATE;
    if (request->custom_material)
    {
        status = replace_text_material(host, request->actor, detail);
        if (status != MM_ACTOR_AUTHOR_OK)
            return status;
    }
    return publish_actor(editor, root.number, NULL, &header, 2, request->name, request->characters, detail);
}

int mm_movie_scene_text_store(MMPrivateArchive *archive, const MMTextHost *text, const MMMovieActorTextEdit *edit,
                               MMU32 actor, int inserted)
{
    const MMMovieArchiveEditor editor = mm_private_archive_editor(archive);
    SceneTextArchive archives;
    MMActorAuthorHost host = {0};
    MMActorTextReplacement request = {0};
    unsigned short name[MM_TEXT_NAME_BYTES];
    int detail;
    archives.source = edit->file;
    archives.destination = archive;
    host.context = &archives;
    host.destination = &editor;
    host.text = text;
    host.copy = copy_scene_text_asset;
    if (inserted)
        return !edit->custom_material || replace_text_material(&host, actor, &detail) == MM_ACTOR_AUTHOR_OK;
    request.actor = actor;
    request.name = name;
    request.characters = scene_text_name(&editor, &edit->name, name);
    request.retail_font = edit->retail_font;
    request.custom_material = edit->custom_material;
    return request.characters &&
           mm_actor_archive_replace_text(&host, &request, &detail) == MM_ACTOR_AUTHOR_OK;
}
