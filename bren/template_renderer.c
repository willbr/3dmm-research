#include "template_renderer.h"
#include "asset_resources.h"
#include "body_renderer.h"
#include "brender.h"
#include "preview_actor_renderer.h"
#include "template_binding.h"
#include "mm/actor_effect.h"
#include "mm/movie_session.h"
#include "mm/template_runtime.h"
#include <string.h>

typedef char TemplateMatrixSize[sizeof(br_matrix34) == sizeof(MMActorMatrix) ? 1 : -1];

static MMTextNames *text_action_names;

typedef struct MMTextNamesRead
{
    int encoding;
    MMStringConvert convert;
    void *context;
} MMTextNamesRead;

int mm_brender_text_action_names_read(const MMReadStream *stream, int encoding, MMStringConvert convert,
                                     void *context)
{
    return mm_text_names_read(&text_action_names, stream, encoding, convert, context);
}

static int read_action_names(void *context, const MMReadStream *stream)
{
    MMTextNamesRead *request = context;
    return mm_brender_text_action_names_read(stream, request->encoding, request->convert, request->context);
}

int mm_brender_text_action_names_load(MMResourceCache *cache, MMU32 number, int encoding, MMStringConvert convert,
                                     void *context)
{
    MMTextNamesRead request;
    int read;
    request.encoding = encoding;
    request.convert = convert;
    request.context = context;
    return mm_resource_cache_visit_payload(cache, 0x47535420UL, number, NULL, NULL, read_action_names, &request,
                                           &read) == MM_CHUNK_OK && read;
}

void mm_brender_text_action_names_clear(void)
{
    mm_text_names_clear(&text_action_names);
}

int mm_brender_text_action_name(MMI32 action, const MMStringValue *name)
{
    return mm_text_action_name(text_action_names, action, name, mm_kauai_text_action_name_missing, NULL);
}

MMTemplateOwner *mm_brender_template_fetch(MMResourceCache *cache, MMU32 type, MMU32 number, int *error)
{
    return mm_brender_template_fetch_cached(cache, type, number, mm_brender_template_read, error);
}

int mm_brender_action_read(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                          void **out, MMI32 *bytes)
{
    return mm_action_resource_read(cache, type, number, block, out, bytes, mm_kauai_action_host());
}

static MMMaterialOwner *new_text_material(void)
{
    return mm_brender_material_new(-1, -1);
}

static MMFontOwner *fetch_local_font(const MMTag *tag)
{
    return mm_tag_fetch_owned(tag, mm_brender_font_read, mm_font_owner_services(), 0, mm_tag_local_cache_services());
}

static const MMBRenderTextBinding kauai_text = {
    mm_kauai_body_renderer, mm_kauai_action_host, new_text_material, fetch_local_font,
    mm_brender_font_glyph, mm_kauai_font_check_index
};

const MMBRenderTemplateBinding *mm_brender_studio_template_renderer(void)
{
    static const MMBRenderTemplateBinding binding = {
        mm_brender_action_read, mm_brender_model_read, mm_brender_costume_read, &kauai_text,
        mm_kauai_template_diagnostic, mm_kauai_template_validate, mm_brender_text_action_name, 0, 0
    };
    return &binding;
}

static MMBRenderTemplateReader kauai_reader(void)
{
    MMBRenderTemplateReader reader = {0};
    mm_kauai_template_reader(&reader);
    return reader;
}

int mm_brender_template_read(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                            void **out, MMI32 *bytes)
{
    const MMBRenderTemplateReader reader = kauai_reader();
    return mm_brender_template_read_bound(cache, type, number, block, out, bytes, &reader);
}

int mm_brender_text_initialize(MMTemplateOwner *owner, MMResourceCache *cache, MMU32 type, MMU32 number,
                               MMOwnedBlock *block)
{
    const MMBRenderTemplateReader reader = kauai_reader();
    return mm_brender_text_read_bound(owner, cache, type, number, block, &reader);
}

void mm_brender_text_generation_services(MMTextGenerationServices *s)
{
    mm_brender_text_bind_generation(s, &kauai_text);
}

MMTemplateOwner *mm_brender_text_create(const MMStringValue *name, MMI32 shape, const MMTag *font,
                                        const MMTemplateFontProvider *provider)
{
    MMTextGenerationServices services = {0};
    mm_brender_text_generation_services(&services);
    return mm_text_create(mm_kauai_template_host(), name, shape, font, provider, &services);
}

int mm_brender_text_edit_preview(MMTemplateOwner **owner, MMBodyOwner *body, const MMStringValue *name,
                                 MMI32 shape, const MMTag *font, MMI32 action, MMI32 cel)
{
    const MMBodyEditServices *services = &mm_kauai_body_renderer()->edit;
    MMTemplateOwner *replacement;
    MMBodyOwner *copy = NULL;
    if (!mm_template_owner_is_text(*owner))
        return 0;
    replacement = mm_brender_text_duplicate(*owner);
    if (!replacement)
        return 0;
    copy = mm_body_duplicate(body, services);
    if (!copy || !mm_brender_text_change(replacement, name, shape, font) ||
        !mm_brender_text_adjust_body(replacement, copy) ||
        !mm_brender_template_set_cel(replacement, copy, action, cel, NULL))
    {
        mm_template_owner_release(replacement);
        mm_body_owner_release(copy);
        return 0;
    }
    mm_template_owner_release(*owner);
    *owner = replacement;
    mm_body_restore(body, copy, services);
    mm_body_owner_release(copy);
    return 1;
}

MMI32 mm_brender_template_costume_count(MMTemplateOwner *owner, MMI32 set)
{
    mm_kauai_template_validate(owner);
    return mm_template_costumes_count(mm_template_owner_state(owner)->costumes, set);
}

MMI32 mm_brender_template_costume_id(MMTemplateOwner *owner, MMI32 set, MMI32 index)
{
    MMI32 id = -1;
    mm_kauai_template_validate(owner);
    mm_template_costumes_id(mm_template_owner_state(owner)->costumes, set, index, &id);
    return id;
}

void mm_brender_actor_effect_renderer(MMActorEffectRenderer *s)
{
    mm_brender_template_effects(mm_kauai_body_renderer(), s);
}

int mm_brender_template_cycle_costume(MMTemplateOwner *owner, MMBodyOwner *body, MMI32 set, int known_id,
                                     MMI32 current_id, int next_accessory, MMI32 *selected_id)
{
    const MMBRenderBody *renderer = mm_kauai_body_renderer();
    const MMI32 count = mm_brender_template_costume_count(owner, set);
    MMMaterialOwner *applied = NULL, *candidate;
    MMI32 index, id, next, examined;
    int custom, matches;
    if (count <= 0)
        return 0;
    if (!known_id)
    {
        applied = mm_brender_body_material(renderer, body, set, &custom);
        if (!custom)
            applied = NULL;
    }
    next = mm_brender_template_costume_id(owner, set, 0);
    for (index = 0; index < count && (known_id || applied); ++index)
    {
        id = mm_brender_template_costume_id(owner, set, index);
        if (known_id)
            matches = id == current_id;
        else
        {
            candidate = mm_brender_template_costume(owner, id);
            if (!candidate)
                return 0;
            matches = candidate == applied;
            mm_material_owner_release(candidate);
        }
        if (matches)
            break;
    }
    if (index < count && (known_id || applied))
    {
        id = mm_brender_template_costume_id(owner, set, index);
        next = id;
        for (examined = 1; examined < count; ++examined)
        {
            MMI32 choice;
            if (++index == count)
                index = 0;
            choice = mm_brender_template_costume_id(owner, set, index);
            if ((mm_brender_template_same_accessory(owner, id, choice) != 0) != (next_accessory != 0))
            {
                next = choice;
                break;
            }
        }
    }
    candidate = mm_brender_template_costume(owner, next);
    if (!candidate)
        return 0;
    mm_body_set_custom(body, candidate, &renderer->edit.runtime);
    mm_material_owner_release(candidate);
    *selected_id = next;
    return 1;
}
