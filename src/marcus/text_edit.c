#include "text_edit.h"
#include "archive_file.h"
#include "mm/font_resource.h"
#include "mm/movie_scene_journal.h"
#include "mm/movie_source_ids.h"
#include "mm/preview_objects.h"
#include <string.h>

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

int marcus_read_live_text(int object, MMI32 retail_source, MarcusText *text, const MarcusTextReadHost *host)
{
    const MarcusText empty = {0};
    MMMovieTextDescription value;
    MMMaterialAppearance appearance;
    size_t count;

    if (!text || host->describe(host->context, object, &value) <= 0)
        return 0;
    *text = empty;
    count = value.bytes < sizeof(text->text) ? value.bytes : sizeof(text->text) - 1;
    /* Keep the longest complete UTF-8 prefix that fits the public record. */
    while (count && count < value.bytes && ((unsigned char)value.utf8[count] & 0xc0) == 0x80)
        --count;
    memcpy(text->text, value.utf8, count);
    text->text[count] = '\0';
    text->font = value.font;
    text->font_source = value.font_source == retail_source ? -1 : value.font_source;
    text->shape = value.shape;
    if (host->appearance(host->context, object, NULL, &appearance) <= 0)
        return 0;
    public_appearance(&appearance, &text->appearance);
    return 1;
}

int marcus_read_text_preset(unsigned long chunk, const MMI32 *retail_source, MarcusTextMaterial *material,
                            const MarcusTextReadHost *host)
{
    MMMaterialAppearance appearance;
    MMTag preset = {0};

    if (!material || host->mount_retail(host->context) <= 0)
        return 0;
    preset.type = MM_MATERIAL_CHUNK;
    preset.sid = *retail_source;
    preset.number = (MMU32)chunk;
    if (host->appearance(host->context, -1, &preset, &appearance) <= 0)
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
    if (host->read.mount_retail(host->read.context) <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    status = marcus_asset_catalog_resolve(request->fonts, request->content, MARCUS_ASSET_FONT, options->font,
                                          host->catalogue, &preset);
    if (status < 0)
        return MARCUS_TEXT_EDIT_FAILED;
    return status ? MARCUS_TEXT_EDIT_OK : MARCUS_TEXT_EDIT_FONT;
}

int marcus_replace_live_text(const MarcusTextEdit *request, int object, const MarcusText *options,
                             const MarcusTextEditHost *host, int *name_status)
{
    const MMMovieActorTextEdit *previous;
    MMMovieActorTextEdit edit = {0};
    MMMovieTextDescription before, after;
    MMMaterialAppearance current, requested;
    const MMMaterialAppearance *appearance;
    const char *path;
    MMTextDescriptor descriptor = {0};
    MMTag preset = {0};
    MMMovieTextJournal *draft;
    int status, flags;

    if (!options || !memchr(options->text, 0, sizeof(options->text)) || object < 0 ||
        (MMU32)object >= request->objects->count || !marcus_actor_edit_scene(&request->scene, &edit.scene))
        return MARCUS_TEXT_EDIT_FAILED;
    edit.actor = mm_preview_object_rows_data(request->objects)[object].number;
    if (host->read.describe(host->read.context, object, &before) <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    *name_status = mm_text_author_prepare_name(options->text, &edit.name);
    if (*name_status != MM_TEXT_NAME_OK)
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
    if (host->read.appearance(host->read.context, object, NULL, &current) <= 0)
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
    if (!marcus_archive_stage_text(host->files, &edit.name, &descriptor, &path, &edit.file))
        return MARCUS_TEXT_EDIT_TEMPLATE;
    if (edit.custom_material && host->write_material(host->context, object, path, appearance,
                                                      preset.type ? &preset : NULL) <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    draft = host->begin(host->context);
    if (!draft)
        return MARCUS_TEXT_EDIT_FAILED;
    if (!mm_movie_text_journal_set(draft, &edit))
        return MARCUS_TEXT_EDIT_MEMORY;
    return host->publish(host->context, edit.actor) > 0 ? MARCUS_TEXT_EDIT_OK : MARCUS_TEXT_EDIT_FAILED;
}

int marcus_prepare_text_preview(int object, const MarcusText *options, const MMI32 *retail_source,
                                const MarcusTextPreviewHost *host, int *name_status)
{
    MMTextAuthorName name;
    MMTextDescriptor descriptor = {0};
    MMMaterialAppearance requested;
    const MMMaterialAppearance *appearance;
    const char *path;
    MMTag preset = {0};
    MMI32 retail;
    int status;

    if (!options || host->mount_retail(host->context) <= 0)
        return MARCUS_TEXT_EDIT_FAILED;
    *name_status = memchr(options->text, 0, sizeof(options->text))
        ? mm_text_author_prepare_name(options->text, &name) : MM_TEXT_NAME_LENGTH;
    if (*name_status != MM_TEXT_NAME_OK)
        return MARCUS_TEXT_EDIT_NAME;
    if (options->shape < 0 || options->shape >= MM_TEXT_SHAPE_COUNT)
        return MARCUS_TEXT_EDIT_SHAPE;
    retail = *retail_source;
    descriptor.shape = options->shape;
    descriptor.font.type = MM_FONT_TYPE;
    status = font_key(options, retail, &descriptor.font.sid, &descriptor.font.number);
    if (status != MARCUS_TEXT_EDIT_OK)
        return status;
    if (!marcus_archive_stage_text(host->files, &name, &descriptor, &path, NULL))
        return MARCUS_TEXT_EDIT_TEMPLATE;
    appearance = marcus_text_request_appearance(&options->appearance, retail, &requested, &preset);
    return host->finish(host->context, object, path, &descriptor.font, appearance, preset.type ? &preset : NULL) > 0
        ? MARCUS_TEXT_EDIT_OK : MARCUS_TEXT_EDIT_FAILED;
}
