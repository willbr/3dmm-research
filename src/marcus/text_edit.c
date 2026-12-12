#include "text_edit.h"
#include "archive_diagnostics.h"
#include "journal_owner.h"
#include "mm/font_resource.h"
#include "mm/movie_data.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include "mm/preview_draft.h"
#include "mm/preview_frame.h"
#include "mm/preview_objects.h"
#include <string.h>

static const MarcusTextStatus text_ready = {MM_TEXT_NAME_OK, 1, MM_PREVIEW_DRAFT_OK};

const char *marcus_text_edit_error(int status, int name_status)
{
    switch (status)
    {
    case MARCUS_TEXT_EDIT_NAME: return marcus_archive_text_name_error(name_status);
    case MARCUS_TEXT_EDIT_SHAPE: return "Choose a valid 3D text shape.";
    case MARCUS_TEXT_EDIT_FONT_SOURCE: return "Choose an original 3D font or keep this text's current font.";
    case MARCUS_TEXT_EDIT_FONT: return "The selected 3D font is unavailable.";
    case MARCUS_TEXT_EDIT_MATERIAL: return "Material lighting or texture placement is out of range.";
    case MARCUS_TEXT_EDIT_SOURCE: return "No text source IDs are available.";
    case MARCUS_TEXT_EDIT_TEMPLATE: return "Cannot create the 3D text template.";
    default: return NULL;
    }
}

static MMPreviewMaterialSource text_source(int object, const MMTag *preset)
{
    MMPreviewMaterialSource source = {0};
    source.object = object;
    if (preset)
    {
        source.preset = 1;
        source.source = preset->sid;
        source.number = preset->number;
    }
    return source;
}

static MMPreviewTextDraft text_draft(struct MMPreviewSession *session, const MMPrivateArchiveProfile *profile,
                                     const MarcusFileLease *file)
{
    MMPreviewTextDraft draft;
    draft.session = session;
    draft.path = marcus_file_lease_path(file);
    draft.profile = profile;
    draft.creator = MM_MOVIE_CREATOR;
    return draft;
}

int marcus_store_text_material(struct MMPreviewSession *session, const MMPrivateArchiveProfile *profile,
                                const MarcusFileLease *file,
                                int object, const MMMaterialAppearance *appearance, const MMTag *preset)
{
    const MMPreviewTextDraft draft = text_draft(session, profile, file);
    const MMPreviewMaterialSource source = text_source(object, preset);
    return mm_preview_store_text_material(&draft, &source, appearance);
}

static void public_appearance(const MMMaterialAppearance *values, MarcusTextMaterial *material)
{
    const MarcusTextMaterial empty = {0};
    *material = empty;
    material->enabled = 1;
    material->textured = values->textured != 0;
    material->colour = values->colour;
    material->index_base = values->index_base;
    material->index_range = values->index_range;
    material->ambient = values->ambient;
    material->diffuse = values->diffuse;
    material->specular = values->specular;
    material->shininess = values->shininess;
    memcpy(material->mapping, values->mapping, sizeof(material->mapping));
}

void marcus_publish_text_description(const MMMovieTextDescription *value, MMI32 retail_source, MarcusText *text)
{
    const MarcusText empty = {0};
    size_t count = value->bytes < sizeof(text->text) ? value->bytes : sizeof(text->text) - 1;
    *text = empty;
    while (count && count < value->bytes && ((unsigned char)value->utf8[count] & 0xc0) == 0x80)
        --count;
    memcpy(text->text, value->utf8, count);
    text->text[count] = '\0';
    text->font = value->font;
    text->font_source = value->font_source == retail_source ? -1 : value->font_source;
    text->shape = value->shape;
}

int marcus_read_live_text(struct MMPreviewSession *session, int object, MMI32 retail_source, MarcusText *text,
                          MarcusTextStatus *status)
{
    const MMPreviewMaterialSource source = text_source(object, NULL);
    char utf8[MM_STRING_UTF8_MAX];
    MMMovieTextDescription value;
    MMMaterialAppearance appearance;

    *status = text_ready;
    if (!text)
        return 0;
    status->description = mm_preview_frame_actor_text_utf8(session, object, utf8, sizeof(utf8), &value);
    if (status->description <= 0)
        return 0;
    marcus_publish_text_description(&value, retail_source, text);
    status->draft = mm_preview_read_text_material(session, &source, &appearance);
    if (status->draft != MM_PREVIEW_DRAFT_OK)
        return 0;
    public_appearance(&appearance, &text->appearance);
    return 1;
}

int marcus_read_text_preset(struct MMPreviewSession *session, unsigned long chunk, const MMI32 *retail_source,
                            MarcusTextMaterial *material, const MarcusTextMount *mount, MarcusTextStatus *status)
{
    MMMaterialAppearance appearance;
    MMPreviewMaterialSource source = {0};

    *status = text_ready;
    if (!material || mount->mount_retail(mount->context) <= 0)
        return 0;
    source.object = -1;
    source.preset = 1;
    source.source = *retail_source;
    source.number = (MMU32)chunk;
    status->draft = mm_preview_read_text_material(session, &source, &appearance);
    if (status->draft != MM_PREVIEW_DRAFT_OK)
        return 0;
    public_appearance(&appearance, material);
    material->preset = 1;
    material->source = -1;
    material->chunk = chunk;
    return 1;
}

const MMMaterialAppearance *marcus_text_request_appearance(const MarcusTextMaterial *material, MMI32 retail,
                                                            MMMaterialAppearance *values, MMTag *preset)
{
    if (!material->enabled)
        return NULL;
    values->colour = (MMU32)material->colour;
    values->index_base = material->index_base;
    values->index_range = material->index_range;
    values->ambient = material->ambient;
    values->diffuse = material->diffuse;
    values->specular = material->specular;
    values->shininess = material->shininess;
    values->textured = material->textured != 0;
    memcpy(values->mapping, material->mapping, sizeof(values->mapping));
    if (material->preset)
    {
        preset->type = MM_MATERIAL_CHUNK;
        preset->sid = material->source == -1 ? retail : (MMI32)material->source;
        preset->number = (MMU32)material->chunk;
    }
    return values;
}

static int font_key(const MarcusText *options, MMI32 retail, MMI32 *source_id, MMU32 *number)
{
    const long source = options->font_source == -1 ? retail : options->font_source;
    const int font_in_range = options->font <= (MMU32)-1;
    if (source < (-2147483647L - 1) || source > 2147483647L || (!font_in_range && source != retail))
        return MARCUS_TEXT_EDIT_FONT_SOURCE;
    if (!font_in_range)
        return MARCUS_TEXT_EDIT_FONT;
    *source_id = (MMI32)source;
    *number = (MMU32)options->font;
    return MARCUS_TEXT_EDIT_OK;
}

static int resolve_font(const MarcusTextEdit *request, const MarcusText *options, const MMMovieTextDescription *before,
                        MMMovieTextDescription *after, const MarcusTextEditHost *host)
{
    const MMI32 retail = *request->retail_source;
    const MarcusProp *preset;
    int status = font_key(options, retail, &after->font_source, &after->font);

    if (status != MARCUS_TEXT_EDIT_OK)
        return status;
    status = mm_movie_text_font_change(before, after, retail);
    if (status == MM_MOVIE_TEXT_UNAVAILABLE_FONT)
        return MARCUS_TEXT_EDIT_FONT_SOURCE;
    if (status == MM_MOVIE_TEXT_KEEP_FONT)
        return MARCUS_TEXT_EDIT_OK;
    if (host->mount.mount_retail(host->mount.context) <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    status = marcus_asset_catalog_resolve(request->fonts, request->content, MARCUS_ASSET_FONT, options->font,
                                          host->catalogue, &preset);
    if (status < 0)
        return MARCUS_TEXT_EDIT_FAILED;
    return status ? MARCUS_TEXT_EDIT_OK : MARCUS_TEXT_EDIT_FONT;
}

int marcus_replace_live_text(const MarcusTextEdit *request, int object, const MarcusText *options,
                             const MarcusTextEditHost *host, MarcusTextStatus *detail)
{
    const MMPrivateArchiveProfile *profile = &host->catalogue->profile;
    const MMMovieActorTextEdit *previous;
    const MMPreviewMaterialSource source = text_source(object, NULL);
    char utf8[MM_STRING_UTF8_MAX];
    MMMovieActorTextEdit edit = {0};
    MMMovieTextDescription before, after;
    MMMaterialAppearance current, requested;
    const MMMaterialAppearance *appearance;
    MMTextDescriptor descriptor = {0};
    MMTag preset = {0};
    MarcusFileLease *file;
    MarcusTextJournalOwner *draft = NULL;
    int status, flags;

    *detail = text_ready;
    if (!options || !memchr(options->text, 0, sizeof(options->text)) || object < 0 ||
        (MMU32)object >= request->objects->count || !marcus_actor_edit_scene(&request->scene, &edit.scene))
        return MARCUS_TEXT_EDIT_FAILED;
    edit.actor = mm_preview_object_rows_data(request->objects)[object].number;
    detail->description = mm_preview_frame_actor_text_utf8(request->session, object, utf8, sizeof(utf8), &before);
    if (detail->description <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    detail->name = mm_text_author_prepare_name(options->text, &edit.name);
    if (detail->name != MM_TEXT_NAME_OK)
        return MARCUS_TEXT_EDIT_NAME;
    if (options->shape < 0 || options->shape >= MM_TEXT_SHAPE_COUNT)
        return MARCUS_TEXT_EDIT_SHAPE;
    after.utf8 = edit.name.utf8;
    after.bytes = strlen(edit.name.utf8);
    after.shape = options->shape;
    status = resolve_font(request, options, &before, &after, host);
    if (status != MARCUS_TEXT_EDIT_OK)
        return status;

    appearance = marcus_text_request_appearance(&options->appearance, *request->retail_source, &requested, &preset);
    if (appearance && !mm_material_appearance_valid(appearance))
        return MARCUS_TEXT_EDIT_MATERIAL;
    detail->draft = mm_preview_read_text_material(request->session, &source, &current);
    if (detail->draft != MM_PREVIEW_DRAFT_OK)
        return MARCUS_TEXT_EDIT_FAILED;
    previous = mm_movie_text_journal_find(request->texts, edit.scene, edit.actor);
    flags = mm_movie_text_change(&before, &after, &current, appearance, preset.type != 0, previous);
    if (!(flags & MM_MOVIE_TEXT_CHANGED))
        return MARCUS_TEXT_EDIT_OK;

    if (host->cancel_previews(host->context) <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    if (!mm_movie_source_ids_take(request->sources, *request->retail_source, &edit.source))
        return MARCUS_TEXT_EDIT_SOURCE;
    edit.retail_font = after.font_source == *request->retail_source;
    edit.custom_material = (flags & MM_MOVIE_TEXT_WRITE_MATERIAL) != 0;
    if (edit.custom_material && !appearance)
    {
        if (!mm_material_appearance_valid(&current))
            return MARCUS_TEXT_EDIT_MATERIAL;
        appearance = &current;
    }
    descriptor.shape = after.shape;
    descriptor.font.type = MM_FONT_TYPE;
    descriptor.font.sid = after.font_source;
    descriptor.font.number = after.font;
    file = marcus_archive_stage_text(NULL, profile, &edit.name, &descriptor);
    if (!file)
        return MARCUS_TEXT_EDIT_TEMPLATE;
    edit.file = file;
    status = MARCUS_TEXT_EDIT_FAILED;
    if (edit.custom_material)
    {
        detail->draft = marcus_store_text_material(request->session, profile, file, object, appearance,
                                                   preset.type ? &preset : NULL);
        if (detail->draft != MM_PREVIEW_DRAFT_OK)
            goto done;
    }
    draft = marcus_text_owner_create(request->texts);
    if (!draft || !mm_movie_text_journal_set(marcus_text_owner_draft(draft), &edit))
        status = MARCUS_TEXT_EDIT_MEMORY;
    else if (host->publish(host->context, edit.actor, draft) > 0)
        status = MARCUS_TEXT_EDIT_OK;
done:
    marcus_text_owner_release(draft);
    marcus_file_lease_release(file);
    return status;
}

int marcus_prepare_text_preview(struct MMPreviewSession *session, int object, const MarcusText *options,
                                const MMI32 *retail_source, const MarcusTextMount *mount,
                                MarcusFileLease **result, MarcusTextStatus *detail)
{
    const MMPrivateArchiveProfile profile = marcus_archive_profile();
    MMTextAuthorName name;
    MMTextDescriptor descriptor = {0};
    MMMaterialAppearance requested;
    const MMMaterialAppearance *appearance;
    MarcusFileLease *file;
    MMTag preset = {0};
    MMPreviewMaterialSource source;
    MMPreviewTextDraft draft;
    MMI32 retail;
    int status;

    *detail = text_ready;
    if (!options || mount->mount_retail(mount->context) <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    detail->name = memchr(options->text, 0, sizeof(options->text))
        ? mm_text_author_prepare_name(options->text, &name) : MM_TEXT_NAME_LENGTH;
    if (detail->name != MM_TEXT_NAME_OK)
        return MARCUS_TEXT_EDIT_NAME;
    if (options->shape < 0 || options->shape >= MM_TEXT_SHAPE_COUNT)
        return MARCUS_TEXT_EDIT_SHAPE;
    retail = *retail_source;
    descriptor.shape = options->shape;
    descriptor.font.type = MM_FONT_TYPE;
    status = font_key(options, retail, &descriptor.font.sid, &descriptor.font.number);
    if (status != MARCUS_TEXT_EDIT_OK)
        return status;
    file = marcus_archive_stage_text(NULL, &profile, &name, &descriptor);
    if (!file)
        return MARCUS_TEXT_EDIT_TEMPLATE;
    appearance = marcus_text_request_appearance(&options->appearance, retail, &requested, &preset);
    source = text_source(object, preset.type ? &preset : NULL);
    draft = text_draft(session, &profile, file);
    detail->draft = mm_preview_store_text_preview(&draft, &source, appearance, descriptor.font.sid, descriptor.font.number);
    if (detail->draft != MM_PREVIEW_DRAFT_OK)
    {
        marcus_file_lease_release(file);
        return MARCUS_TEXT_EDIT_FAILED;
    }
    *result = file;
    return MARCUS_TEXT_EDIT_OK;
}
