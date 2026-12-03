#include "template_binding.h"
#include "body_renderer.h"
#include "preview_actor_renderer.h"
#include "mm/movie_session.h"

static MMTemplateState *state(void *context, void *object)
{
    (void)context;
    return mm_template_owner_state(object);
}

static MMTextGenerated *text_state(void *context, void *object)
{
    (void)context;
    return mm_template_owner_generated(object);
}

static MMI32 name_byte(const MMStringValue *name, MMI32 index)
{
    if (name->unit == 2)
        return (unsigned char)((const unsigned short *)name->buffer)[index];
    return ((const unsigned char *)name->buffer)[index];
}

static MMI32 text_length(void *context, void *object)
{
    const MMStringValue name = mm_template_owner_name(object);
    (void)context;
    return name_byte(&name, 0);
}

static MMI32 text_character(void *context, void *object, MMI32 index)
{
    const MMStringValue name = mm_template_owner_name(object);
    (void)context;
    return name_byte(&name, index + 1);
}

static MMI32 text_shape(void *context, void *object)
{
    (void)context;
    return mm_template_owner_descriptor(object)->shape;
}

static void *new_text_material(void *context)
{
    const MMBRenderTextBinding *binding = context;
    return binding->material();
}

static void retain_material(void *context, void *material)
{
    (void)context;
    mm_material_owner_retain(material);
}

static void *fetch_font(void *context, void *object)
{
    const MMBRenderTextBinding *binding = context;
    const MMTemplateFontProvider *provider = mm_template_owner_font(object);
    const MMTag *tag = &mm_template_owner_descriptor(object)->font;
    if (provider->fetch)
        return provider->fetch(provider->context, tag);
    return binding->local_font ? binding->local_font(tag) : NULL;
}

static void release_font(void *context, void *font)
{
    (void)context;
    mm_font_owner_release(font);
}

static int character_in_font(const MMBRenderTextBinding *binding, const MMFontResource *metrics, MMI32 character)
{
    if (binding->check_character)
        binding->check_character(character, metrics->count);
    return character >= 0 && character < metrics->count;
}

static MMI32 font_width(void *context, void *font, MMI32 character)
{
    const MMFontResource *metrics = mm_font_owner_metrics(font);
    return character_in_font(context, metrics, character) ? mm_font_width(metrics, character) : 0;
}

static MMI32 font_height(void *context, void *font, MMI32 character)
{
    const MMFontResource *metrics = mm_font_owner_metrics(font);
    return character_in_font(context, metrics, character) ? mm_font_height(metrics, character) : 0;
}

static MMI32 font_maximum(void *context, void *font)
{
    (void)context;
    return mm_font_owner_metrics(font)->maximum_height;
}

static void *fetch_glyph(void *context, void *font, MMI32 character)
{
    const MMBRenderTextBinding *binding = context;
    return binding->glyph(font, (MMU32)character);
}

static int text_body_shape(void *context, void *body, const MMPartIndexView *parents, const MMPartIndexView *sets)
{
    const MMBRenderTextBinding *binding = context;
    return mm_body_change_shape(body, parents, sets, &binding->body()->edit);
}

static void text_body_material(void *context, void *body, MMI32 set, void *material)
{
    const MMBRenderTextBinding *binding = context;
    mm_body_set_generic(body, set, material, &binding->body()->edit.runtime);
}

static void release_material(void *context, void *material)
{
    (void)context;
    mm_material_owner_release(material);
}

void mm_brender_text_bind_generation(MMTextGenerationServices *s, const MMBRenderTextBinding *binding)
{
    MMCollectionStorage storage;
    s->context = (void *)binding;
    s->state = text_state;
    s->length = text_length;
    s->character = text_character;
    s->shape = text_shape;
    s->template_state = state;
    s->action_host = binding->action();
    mm_storage_init(&storage, s->action_host->tables);
    s->table_allocator = storage.allocator;
    s->material_new = new_text_material;
    s->retain_material = retain_material;
    s->release_material = release_material;
    s->font = fetch_font;
    s->release_font = release_font;
    s->font_width = font_width;
    s->font_height = font_height;
    s->font_maximum = font_maximum;
    s->glyph = fetch_glyph;
    s->body_shape = text_body_shape;
    s->body_material = text_body_material;
}

static int allocate(void *context, size_t bytes, void **out)
{
    const MMBRenderTemplateBinding *binding = context;
    const MMBRenderBodyHost *host = &binding->body->host;
    return bytes <= host->max_bytes && host->allocate((MMI32)bytes, out);
}

static void release_memory(void *context, void **out)
{
    const MMBRenderTemplateBinding *binding = context;
    binding->body->host.free_memory(out);
}

static void set_model(void *context, void *body, MMI32 part, void *model)
{
    const MMBRenderTemplateBinding *binding = context;
    mm_body_set_model(body, part, model, &binding->body->edit.runtime);
}

static void set_matrix(void *context, void *body, MMI32 part, const MMActorMatrix *matrix)
{
    const MMBRenderTemplateBinding *binding = context;
    mm_body_set_matrix(body, part, matrix, &binding->body->edit.runtime);
}

static int action_name(void *context, void *cache, MMU32 type, MMU32 number, void *out)
{
    (void)context;
    return mm_resource_cache_name_value(cache, type, number, out);
}

static int action_sound(void *context, void *action, MMI32 cel, void *out)
{
    MMTag *tag = out;
    MMTag value;
    (void)context;
    tag->type = 0;
    if (mm_action_cel_sound(mm_action_resource_definition(action), cel, &value))
    {
        tag->sid = value.sid;
        tag->cache = value.cache;
        tag->type = value.type;
        tag->number = value.number;
    }
    return tag->type != 0;
}

static void sound_exists(void *context, void *out, int present)
{
    (void)context;
    *(int *)out = present;
}

static void *generated_action(void *context, void *object, MMI32 id)
{
    const MMBRenderTemplateBinding *binding = context;
    const MMTemplateProvider *provider = mm_template_owner_provider(object);
    if (mm_template_owner_is_text(object))
    {
        MMTextGenerationServices services = {0};
        mm_brender_text_bind_generation(&services, binding->text);
        return mm_text_fetch_action(object, id, &services);
    }
    return provider->action(provider->context, id);
}

static void *generated_model(void *context, void *object, MMU32 id, MMMovieAsset *asset)
{
    const MMBRenderTemplateBinding *binding = context;
    const MMTemplateProvider *provider = mm_template_owner_provider(object);
    MMModelOwner *model;
    if (mm_template_owner_is_text(object))
    {
        MMTextGenerationServices services = {0};
        mm_brender_text_bind_generation(&services, binding->text);
        model = mm_text_fetch_model(object, id, &services);
    }
    else
        model = provider->model(provider->context, id);
    if (model)
    {
        asset->source = 0;
        asset->type = MM_TEMPLATE_BMDL;
        asset->number = mm_model_owner_binding(model)->number;
    }
    return model;
}

void mm_brender_template_bind_runtime(MMTemplateRuntimeServices *s, MMTemplateOwner *owner,
                                     const MMBRenderTemplateBinding *binding)
{
    const MMTemplateProvider *provider = mm_template_owner_provider(owner);
    const int text = mm_template_owner_is_text(owner);
    s->storage.context = (void *)binding;
    s->storage.state = state;
    s->storage.free_memory = release_memory;
    s->resource = mm_template_owner_binding(owner);
    s->model_reader = binding->model;
    s->model_objects = mm_model_owner_services();
    s->name = action_name;
    mm_template_use_action_resource(s, binding->action);
    s->allocate_cel = allocate;
    s->set_model = set_model;
    s->set_matrix = set_matrix;
    s->sound = action_sound;
    s->sound_exists = sound_exists;
    if (text || provider->action)
        s->generated_action = generated_action;
    if (text || provider->model)
        s->generated_model = generated_model;
}

static void *create_body(void *context, const MMPartIndexView *parents, const MMPartIndexView *sets)
{
    const MMBRenderTemplateBinding *binding = context;
    return mm_brender_body_create(binding->body, parents, sets);
}

static void release_body(void *context, void *body)
{
    (void)context;
    mm_body_owner_release(body);
}

static MMI32 costume_id(void *context, void *object, MMI32 set, MMI32 index)
{
    MMI32 id = -1;
    (void)context;
    mm_template_costumes_id(mm_template_owner_state(object)->costumes, set, index, &id);
    return id;
}

static MMI32 costume_count(MMTemplateOwner *owner, MMI32 set)
{
    return mm_template_costumes_count(mm_template_owner_state(owner)->costumes, set);
}

static MMI32 catalog_costume_id(MMTemplateOwner *owner, MMI32 set, MMI32 index)
{
    return costume_id(NULL, owner, set, index);
}

static int costume_accessory(MMTemplateOwner *owner, MMI32 set)
{
    MMTemplateRuntimeServices services = {0};
    services.storage.state = state;
    services.resource = mm_template_owner_binding(owner);
    return mm_template_is_accessory(owner, set, &services);
}

MMPreviewCostumeCatalog mm_brender_preview_actor_costumes(const MMBRenderPreviewActorResources *resources)
{
    MMPreviewCostumeCatalog catalog;
    catalog.body = resources->renderer.body;
    catalog.count = costume_count;
    catalog.id = catalog_costume_id;
    catalog.fetch = resources->renderer.fetch_custom;
    catalog.accessory = costume_accessory;
    return catalog;
}

static void *costume(void *context, void *object, MMI32 id)
{
    const MMBRenderTemplateBinding *binding = context;
    if (id < 0 || mm_template_owner_is_text(object))
        return NULL;
    return mm_template_fetch_child(mm_template_owner_binding(object), (MMU32)id, MM_TEMPLATE_CUSTOM,
                                   binding->costume, mm_material_owner_services(), NULL);
}

static MMI32 custom_set(void *context, void *custom)
{
    (void)context;
    return mm_material_owner_custom(custom)->set;
}

static int allocate_costumes(void *context, MMI32 count, void **out)
{
    const MMBRenderTemplateBinding *binding = context;
    if (count < 0 || (MMU32)count > binding->body->host.max_bytes / sizeof(MMMaterialOwner *))
        return 0;
    return allocate(context, (size_t)count * sizeof(MMMaterialOwner *), out);
}

static void apply_custom(void *context, void *body, void *material)
{
    const MMBRenderTemplateBinding *binding = context;
    mm_body_set_custom(body, material, &binding->body->edit.runtime);
}

void mm_brender_template_bind_body(MMTemplateCreateServices *s, const MMBRenderTemplateBinding *binding)
{
    s->context = (void *)binding;
    s->state = state;
    s->create_body = create_body;
    s->release_body = release_body;
    s->costume_id = costume_id;
    s->custom = costume;
    s->custom_set = custom_set;
    s->allocate_refs = allocate_costumes;
    s->release_custom = release_material;
    s->apply_custom = apply_custom;
    s->free_memory = release_memory;
}
