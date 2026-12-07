#include "template_binding.h"
#include "body_renderer.h"
#include "brender.h"
#include "preview_actor_renderer.h"
#include "mm/movie_session.h"
#include <string.h>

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

int mm_brender_text_action_lookup(MMI32 action, const MMStringValue *name, void (*missing)(void *))
{
    return mm_text_action_name(text_action_names, action, name, missing, NULL);
}

static const MMBRenderTemplateBinding *validate_renderer(MMTemplateOwner *owner)
{
    const MMBRenderTemplateBinding *renderer = mm_template_owner_renderer(owner);
    if (renderer->validate)
        renderer->validate(owner);
    return renderer;
}

void mm_brender_template_rest_pose(MMTemplateOwner *owner, MMBodyOwner *body)
{
    const MMBRenderTemplateBinding *renderer = validate_renderer(owner);
    const MMTemplateState *template_state = mm_template_owner_state(owner);
    br_matrix34 matrix;
    MMActorBodyPose pose = {0};
    BrMatrix34RotateX(&matrix, template_state->x);
    BrMatrix34PostRotateY(&matrix, template_state->y);
    BrMatrix34PostRotateZ(&matrix, template_state->z);
    memcpy(&pose.orientation, &matrix, sizeof(pose.orientation));
    mm_body_locate(body, &pose, &renderer->text->body()->edit.runtime);
}

void mm_brender_template_preview_pose(MMTemplateOwner *owner, MMBodyOwner *body, unsigned axes,
                                    const unsigned short angles[3], const MMBodyRuntimeServices *runtime)
{
    unsigned short x, y, z;
    br_matrix34 matrix;
    mm_brender_template_rest(owner, &x, &y, &z);
    BrMatrix34Identity(&matrix);
    BrMatrix34PostRotateX(&matrix, x);
    BrMatrix34PostRotateY(&matrix, y);
    BrMatrix34PostRotateZ(&matrix, z);
    if (axes & 1)
        BrMatrix34PostRotateX(&matrix, angles[0]);
    if (axes & 2)
        BrMatrix34PostRotateY(&matrix, angles[1]);
    if (axes & 4)
        BrMatrix34PostRotateZ(&matrix, angles[2]);
    mm_brender_body_locate(body, 0, 0, 0, &matrix, runtime);
}

static MMTemplateState *state(void *context, void *object)
{
    (void)context;
    return mm_template_owner_state(object);
}

typedef struct TemplateRead
{
    MMResourceCache *cache;
    const MMBRenderTemplateReader *binding;
    MMTemplateCreateServices services;
} TemplateRead;

static void *new_template(void *context, int text)
{
    const TemplateRead *read = context;
    return mm_template_owner_create(read->binding->owner, text);
}

static void release_template(void *context, void *object)
{
    (void)context;
    mm_template_owner_release(object);
}

static int read_name(void *context, void *object, MMU32 type, MMU32 number)
{
    const TemplateRead *read = context;
    const MMStringValue name = mm_template_owner_name(object);
    return mm_resource_cache_name_value(read->cache, type, number, &name) ||
           (read->binding->allow_unnamed_regular && !mm_template_owner_is_text(object));
}

static MMI32 object_size(void *context, int text)
{
    const MMBRenderTemplateReader *binding = ((const TemplateRead *)context)->binding;
    return binding->cache_charge ? binding->cache_charge(text) : (MMI32)mm_template_owner_bytes(binding->owner, text);
}

static void *create_costume_cache(void *context)
{
    const TemplateRead *read = context;
    return mm_resource_cache_typed_sibling(read->cache, 0);
}

static void release_cache(void *context, void *cache)
{
    (void)context;
    mm_resource_cache_release(cache);
}

static void *linked_costume(void *context, void *cache, MMU32 type, MMU32 number)
{
    const TemplateRead *read = context;
    return mm_resource_cache_fetch_owned_chunk(cache, type, number, read->binding->owner->renderer->costume,
                                               mm_material_owner_services());
}

static int append_costumes(void *context, MMTemplateCostumeTable *table, const MMI32 *ids, MMI32 count)
{
    (void)context;
    return mm_template_costumes_append(table, ids, count);
}

static MMI32 custom_set(void *context, void *custom)
{
    (void)context;
    return mm_material_owner_custom(custom)->set;
}

static void release_material(void *context, void *material)
{
    (void)context;
    mm_material_owner_release(material);
}

static int read_text_header(void *context, MMTemplateOwner *owner, MMU32 type, MMU32 number, MMOwnedBlock *block)
{
    const TemplateRead *read = context;
    return mm_template_read_header(owner, read->cache, type, number, block, &read->services);
}

static int read_text(TemplateRead *read, MMTemplateOwner *owner, MMU32 type, MMU32 number, MMOwnedBlock *block)
{
    MMTextResourceSource source = {0};
    MMTextResourceServices services = {0};
    source.cache = read->cache;
    services.context = read;
    services.host_big_endian = read->services.host_big_endian;
    services.payloads = read->binding->payloads;
    services.bad_order = read->binding->bad_text_order;
    services.read_template = read_text_header;
    mm_brender_text_bind_generation(&services.generation, read->binding->owner->renderer->text);
    return mm_text_read(owner, &source, type, number, block, &services);
}

static int initialize_template(void *context, void *object, MMU32 type, MMU32 number, MMOwnedBlock *block)
{
    TemplateRead *read = context;
    if (mm_template_owner_is_text(object))
        return read_text(read, object, type, number, block);
    return mm_template_initialize(object, read->cache, type, number, block, &read->services);
}

static void bind_template_reader(TemplateRead *read, MMResourceCache *cache, const MMBRenderTemplateReader *binding)
{
    const unsigned short endian = 1;
    MMTemplateCreateServices *s = &read->services;
    read->cache = cache;
    read->binding = binding;
    s->context = read;
    s->host_big_endian = *(const unsigned char *)&endian == 0;
    s->debug_checks = binding->debug_checks;
    s->table_allocator = binding->tables;
    s->state = state;
    s->create = new_template;
    s->initialize = initialize_template;
    s->release = release_template;
    s->read_name = read_name;
    s->object_size = object_size;
    s->invalidate = binding->invalidate;
    s->diagnostic = binding->diagnostic;
    s->create_cache = create_costume_cache;
    s->release_cache = release_cache;
    s->fetch_custom = linked_costume;
    s->custom_set = custom_set;
    s->release_custom = release_material;
    s->append_costumes = append_costumes;
}

int mm_brender_template_read_bound(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                                  void **out, MMI32 *bytes, const MMBRenderTemplateReader *binding)
{
    TemplateRead read = {0};
    bind_template_reader(&read, cache, binding);
    return mm_template_fetch(cache, type, number, block, out, bytes, &read.services);
}

int mm_brender_text_read_bound(MMTemplateOwner *owner, MMResourceCache *cache, MMU32 type, MMU32 number,
                              MMOwnedBlock *block, const MMBRenderTemplateReader *binding)
{
    TemplateRead read = {0};
    bind_template_reader(&read, cache, binding);
    return read_text(&read, owner, type, number, block);
}

MMTemplateOwner *mm_brender_template_fetch_cached(MMResourceCache *cache, MMU32 type, MMU32 number,
                                                 MMResourceBlockReader reader, int *error)
{
    MMResourceRequest request = {0, 0, 0, NULL, MM_RESOURCE_NORMAL_PRIORITY};
    request.reader = reader;
    request.type = type;
    request.number = number;
    return mm_resource_cache_fetch_owned(cache, &request, mm_template_owner_services(), error);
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
    const MMBRenderBodyHost *host = &binding->text->body()->host;
    return bytes <= host->max_bytes && host->allocate((MMI32)bytes, out);
}

static void release_memory(void *context, void **out)
{
    const MMBRenderTemplateBinding *binding = context;
    binding->text->body()->host.free_memory(out);
}

static void set_model(void *context, void *body, MMI32 part, void *model)
{
    const MMBRenderTemplateBinding *binding = context;
    mm_body_set_model(body, part, model, &binding->text->body()->edit.runtime);
}

static void set_matrix(void *context, void *body, MMI32 part, const MMActorMatrix *matrix)
{
    const MMBRenderTemplateBinding *binding = context;
    mm_body_set_matrix(body, part, matrix, &binding->text->body()->edit.runtime);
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

static void bind_runtime(MMTemplateRuntimeServices *s, MMTemplateOwner *owner)
{
    const MMBRenderTemplateBinding *binding = validate_renderer(owner);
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

int mm_brender_template_action_name(MMTemplateOwner *owner, MMI32 action, const MMStringValue *name)
{
    const MMBRenderTemplateBinding *binding = mm_template_owner_renderer(owner);
    MMTemplateRuntimeServices s = {0};
    if (mm_template_owner_is_text(owner) && binding->text_action_name)
        return binding->text_action_name(action, name);
    bind_runtime(&s, owner);
    return mm_template_action_name(action, (void *)name, &s);
}

int mm_brender_template_set_cel(MMTemplateOwner *owner, MMBodyOwner *body, MMI32 action, MMI32 cel, void *distance)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_set_cel(owner, body, action, cel, distance, &s);
}

int mm_brender_template_distance(MMTemplateOwner *owner, MMI32 action, MMI32 cel, MMI32 *out)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_distance(owner, action, cel, out, &s);
}

int mm_brender_template_cel_count(MMTemplateOwner *owner, MMI32 action, void *out)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_cel_count(owner, action, out, &s);
}

int mm_brender_template_action_flags(MMTemplateOwner *owner, MMI32 action, void *out)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_action_flags(owner, action, out, &s);
}

int mm_brender_template_sound(MMTemplateOwner *owner, MMI32 action, MMI32 cel, int *exists, MMTag *tag)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_sound(owner, action, cel, exists, tag, &s);
}

int mm_brender_template_is_accessory(MMTemplateOwner *owner, MMI32 set)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_is_accessory(owner, set, &s);
}

int mm_brender_template_accessory_set(MMTemplateOwner *owner, MMI32 set, void *out)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_accessory_set(owner, set, out, &s);
}

int mm_brender_template_same_accessory(MMTemplateOwner *owner, MMI32 first, MMI32 second)
{
    MMTemplateRuntimeServices s = {0};
    bind_runtime(&s, owner);
    return mm_template_same_accessory(first, second, &s);
}

static void *create_body(void *context, const MMPartIndexView *parents, const MMPartIndexView *sets)
{
    const MMBRenderTemplateBinding *binding = context;
    return mm_brender_body_create(binding->text->body(), parents, sets);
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

MMPreviewCostumeCatalog mm_brender_preview_actor_costumes(const MMBRenderPreviewActorResources *resources)
{
    MMPreviewCostumeCatalog catalog;
    catalog.body = resources->renderer.body;
    catalog.count = costume_count;
    catalog.id = catalog_costume_id;
    catalog.fetch = resources->renderer.fetch_custom;
    catalog.accessory = mm_brender_template_is_accessory;
    return catalog;
}

static MMMaterialOwner *fetch_costume(MMTemplateOwner *owner, MMI32 id, MMResourceBlockReader reader)
{
    if (id < 0)
        return NULL;
    return mm_template_fetch_child(mm_template_owner_binding(owner), (MMU32)id, MM_TEMPLATE_CUSTOM,
                                   reader, mm_material_owner_services(), NULL);
}

MMMaterialOwner *mm_brender_template_costume(MMTemplateOwner *owner, MMI32 id)
{
    const MMBRenderTemplateBinding *binding = validate_renderer(owner);
    if (!binding->allow_text_costumes && mm_template_owner_is_text(owner))
        return NULL;
    return fetch_costume(owner, id, binding->costume);
}

static void *costume(void *context, void *object, MMI32 id)
{
    const MMBRenderTemplateBinding *binding = context;
    return fetch_costume(object, id, binding->costume);
}

static int allocate_costumes(void *context, MMI32 count, void **out)
{
    const MMBRenderTemplateBinding *binding = context;
    if (count < 0 || (MMU32)count > binding->text->body()->host.max_bytes / sizeof(MMMaterialOwner *))
        return 0;
    return allocate(context, (size_t)count * sizeof(MMMaterialOwner *), out);
}

static void apply_custom(void *context, void *body, void *material)
{
    const MMBRenderTemplateBinding *binding = context;
    mm_body_set_custom(body, material, &binding->text->body()->edit.runtime);
}

static void bind_body(MMTemplateCreateServices *s, const MMBRenderTemplateBinding *binding)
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
    s->diagnostic = binding->diagnostic;
}

static int apply_defaults(void *context, void *owner, void *body)
{
    const MMBRenderTemplateBinding *binding = context;
    MMTemplateCreateServices services = {0};
    if (mm_template_owner_is_text(owner))
    {
        MMTextGenerationServices generation = {0};
        mm_brender_text_bind_generation(&generation, binding->text);
        return mm_text_default_costume(owner, body, &generation);
    }
    bind_body(&services, binding);
    return mm_template_default_costume(owner, body, &services);
}

MMBodyOwner *mm_brender_template_body(MMTemplateOwner *owner)
{
    const MMBRenderTemplateBinding *binding = validate_renderer(owner);
    MMTemplateCreateServices services = {0};
    if (binding->require_text_font && mm_template_owner_is_text(owner))
    {
        const MMTemplateFontProvider *provider = mm_template_owner_font(owner);
        MMFontOwner *font = provider->fetch ?
            provider->fetch(provider->context, &mm_template_owner_descriptor(owner)->font) : NULL;
        if (!font)
            return NULL;
        mm_font_owner_release(font);
    }
    bind_body(&services, binding);
    services.default_costume = apply_defaults;
    return mm_template_create_body(owner, &services);
}

int mm_brender_template_default_costume(MMTemplateOwner *owner, MMBodyOwner *body)
{
    return apply_defaults((void *)validate_renderer(owner), owner, body);
}

static void bind_text_owner(MMTextGenerationServices *s, MMTemplateOwner *owner)
{
    mm_brender_text_bind_generation(s, validate_renderer(owner)->text);
}

MMTemplateOwner *mm_brender_text_duplicate(MMTemplateOwner *owner)
{
    MMTextGenerationServices s = {0};
    bind_text_owner(&s, owner);
    return mm_text_duplicate(owner, &s);
}

int mm_brender_text_change(MMTemplateOwner *owner, const MMStringValue *name, MMI32 shape, const MMTag *font)
{
    MMTextGenerationServices s = {0};
    bind_text_owner(&s, owner);
    return mm_text_change(owner, name, shape, font, &s);
}

int mm_brender_text_adjust_body(MMTemplateOwner *owner, MMBodyOwner *body)
{
    MMTextGenerationServices s = {0};
    bind_text_owner(&s, owner);
    return mm_text_adjust_body(owner, body, &s);
}

void mm_brender_template_rest(MMTemplateOwner *owner, unsigned short *x, unsigned short *y, unsigned short *z)
{
    const MMTemplateState *state = mm_template_owner_state(owner);
    validate_renderer(owner);
    *x = state->x;
    *y = state->y;
    *z = state->z;
}

void mm_brender_template_effects(const MMBRenderBody *body, MMActorEffectRenderer *s)
{
    s->body = &body->edit.runtime;
    s->pose = mm_brender_template_set_cel;
    s->cel_count = mm_brender_template_cel_count;
    s->action_flags = mm_brender_template_action_flags;
    s->default_costume = mm_brender_template_default_costume;
    s->fetch_custom = mm_brender_template_costume;
    s->rest = mm_brender_template_rest;
}
