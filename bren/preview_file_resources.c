#include "preview_actor_renderer.h"
#include "asset_resources.h"
#include "body_renderer.h"
#include "material_renderer.h"
#include "model_renderer.h"
#include "template_binding.h"
#include "texture_renderer.h"
#include <stdlib.h>
#include <string.h>

/* Reader identities and their owner hosts stay stable across cached resources.
 * Initialization and use are confined to the Preview renderer thread. */
static MMBRenderBody file_body;
static MMBRenderTemplateBinding file_templates;
static MMStorageAllocator file_storage;
static MMModelServices model_services;
static MMModelOwnerHost models = {&model_services, NULL, NULL};
static MMMaterialServices material_services;
static MMMaterialOwnerHost materials = {&material_services, NULL, NULL, NULL, NULL, NULL, NULL};
static MMBRenderTextureHost textures;
static const MMChunkPayloadServices file_payloads = {0};
static const MMTemplateOwnerHost templates = {NULL, 1, NULL};
static const MMActionResourceHost actions = {0};

static int allocate(MMI32 bytes, void **out)
{
    *out = calloc(1, bytes ? (size_t)bytes : 1);
    return *out != NULL;
}

static void release(void **out)
{
    free(*out);
    *out = NULL;
}

static int allocate_material(void *context, MMI32 bytes, void **out)
{
    (void)context;
    return allocate(bytes, out);
}

static int allocate_texture(void *context, MMI32 bytes, int clear, void **out)
{
    (void)clear;
    return allocate_material(context, bytes, out);
}

static void free_memory(void *context, void **out)
{
    (void)context;
    release(out);
}

static void invalidate(void *context, void *out, size_t bytes)
{
    (void)context;
    memset(out, 0, bytes);
}

static void diagnostic(void *context, int issue)
{
    (void)context;
    (void)issue;
}

static int read_action(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                       void **out, MMI32 *bytes)
{
    return mm_action_resource_read(cache, type, number, block, out, bytes, &actions);
}

static int read_model(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                      void **out, MMI32 *bytes)
{
    (void)cache;
    (void)type;
    (void)number;
    return mm_model_fetch(block, out, bytes, &models);
}

static int read_texture(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                        void **out, MMI32 *bytes)
{
    (void)cache;
    (void)type;
    (void)number;
    return mm_texture_fetch(block, out, bytes, &textures.owner);
}

static int write_texture(void *context, void *texture, const MMChunkEdit *edit, const MMBlockFileServices *files,
                         MMU32 type, MMU32 *number)
{
    MMTextureServices services = textures.services;
    MMChunkPayloadServices payloads = {0};
    (void)context;
    payloads.handles = mm_chunk_handle_services();
    payloads.files = files;
    services.payloads = &payloads;
    return mm_texture_write_chunk(mm_texture_owner_resource(texture), edit, type, number, &services);
}

static int read_material(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                         void **out, MMI32 *bytes)
{
    return mm_material_fetch(cache, type, number, block, out, bytes, &materials);
}

static int read_costume(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                        void **out, MMI32 *bytes)
{
    return mm_custom_material_fetch(cache, type, number, block, out, bytes, &materials);
}

static MMMaterialOwner *fetch_material(MMResourceCache *cache, MMU32 type, MMU32 number)
{
    return mm_resource_cache_fetch_owned_chunk(cache, type, number, read_material, mm_material_owner_services());
}

static int read_font(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                     void **out, MMI32 *bytes)
{
    static const MMFontOwnerHost fonts = {NULL, NULL, NULL, NULL, NULL, NULL, invalidate};
    (void)cache;
    (void)type;
    (void)number;
    return mm_font_owner_read(block, out, bytes, &fonts);
}

MMFontOwner *mm_brender_preview_file_font(MMResourceCache *cache, MMU32 type, MMU32 number)
{
    return mm_resource_cache_fetch_owned_chunk(cache, type, number, read_font, mm_font_owner_services());
}

static MMModelOwner *fetch_glyph(const MMFontOwner *font, MMU32 id)
{
    MMFontResourceServices services = {0};
    services.model_reader = read_model;
    services.model_objects = mm_model_owner_services();
    return mm_font_owner_model(font, id, &services);
}

static const MMBRenderBody *text_body(void) { return &file_body; }
static const MMActionResourceHost *text_action(void) { return &actions; }
static MMMaterialOwner *text_material(void) { return mm_material_new(-1, -1, &materials); }

MMMaterialOwner *mm_brender_preview_file_text_material(void)
{
    mm_brender_preview_file_resources();
    return text_material();
}

static const MMBRenderTextBinding file_text = {text_body, text_action, text_material, NULL, fetch_glyph, NULL};

typedef struct TemplateRead
{
    MMResourceCache *cache;
    MMTemplateCreateServices services;
} TemplateRead;

static void *create_template(void *context, int text)
{
    (void)context;
    return mm_template_owner_create(&templates, text);
}

static MMI32 template_bytes(void *context, int text)
{
    (void)context;
    return (MMI32)mm_template_owner_bytes(&templates, text);
}

static int read_template_name(void *context, void *object, MMU32 type, MMU32 number)
{
    const TemplateRead *read = context;
    const MMStringValue name = mm_template_owner_name(object);
    return mm_resource_cache_name_value(read->cache, type, number, &name) || !mm_template_owner_is_text(object);
}

static void release_template(void *context, void *object)
{
    (void)context;
    mm_template_owner_release(object);
}

static MMTemplateState *template_state(void *context, void *object)
{
    (void)context;
    return mm_template_owner_state(object);
}

static int read_text_header(void *context, MMTemplateOwner *owner, MMU32 type, MMU32 number, MMOwnedBlock *block)
{
    const TemplateRead *read = context;
    return mm_template_read_header(owner, read->cache, type, number, block, &read->services);
}

static int initialize_template(void *context, void *object, MMU32 type, MMU32 number, MMOwnedBlock *block)
{
    const TemplateRead *read = context;
    if (mm_template_owner_is_text(object))
    {
        MMTextResourceSource source = {0};
        MMTextResourceServices services = {0};
        source.cache = read->cache;
        services.context = context;
        services.host_big_endian = read->services.host_big_endian;
        services.payloads = &file_payloads;
        services.read_template = read_text_header;
        mm_brender_text_bind_generation(&services.generation, &file_text);
        return mm_text_read(object, &source, type, number, block, &services);
    }
    return mm_template_initialize(object, read->cache, type, number, block, &read->services);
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

static void *fetch_linked_costume(void *context, void *cache, MMU32 type, MMU32 number)
{
    (void)context;
    return mm_resource_cache_fetch_owned_chunk(cache, type, number, read_costume, mm_material_owner_services());
}

static MMI32 costume_set(void *context, void *costume)
{
    (void)context;
    return mm_material_owner_custom(costume)->set;
}

static void release_costume(void *context, void *costume)
{
    (void)context;
    mm_material_owner_release(costume);
}

static int append_costumes(void *context, MMTemplateCostumeTable *table, const MMI32 *ids, MMI32 count)
{
    (void)context;
    return mm_template_costumes_append(table, ids, count);
}

static int read_template(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                         void **out, MMI32 *bytes)
{
    TemplateRead read = {0};
    MMTemplateCreateServices *s = &read.services;
    read.cache = cache;
    s->context = &read;
    s->host_big_endian = model_services.host_big_endian;
    s->table_allocator = file_storage;
    s->state = template_state;
    s->create = create_template;
    s->initialize = initialize_template;
    s->release = release_template;
    s->read_name = read_template_name;
    s->object_size = template_bytes;
    s->invalidate = invalidate;
    s->create_cache = create_costume_cache;
    s->release_cache = release_cache;
    s->fetch_custom = fetch_linked_costume;
    s->custom_set = costume_set;
    s->release_custom = release_costume;
    s->append_costumes = append_costumes;
    return mm_template_fetch(cache, type, number, block, out, bytes, s);
}

static MMTemplateOwner *fetch_template(MMResourceCache *cache, MMU32 type, MMU32 number, int *error)
{
    MMResourceRequest request = {0, 0, 0, read_template, MM_RESOURCE_NORMAL_PRIORITY};
    request.type = type;
    request.number = number;
    return mm_resource_cache_fetch_owned(cache, &request, mm_template_owner_services(), error);
}

static MMMaterialOwner *fetch_costume(MMTemplateOwner *owner, MMI32 id)
{
    if (id < 0)
        return NULL;
    return mm_template_fetch_child(mm_template_owner_binding(owner), (MMU32)id, MM_TEMPLATE_CUSTOM,
                                   read_costume, mm_material_owner_services(), NULL);
}

static int defaults(MMTemplateOwner *owner, MMBodyOwner *body)
{
    MMTemplateCreateServices services = {0};
    if (mm_template_owner_is_text(owner))
    {
        MMTextGenerationServices generation = {0};
        mm_brender_text_bind_generation(&generation, &file_text);
        return mm_text_default_costume(owner, body, &generation);
    }
    mm_brender_template_bind_body(&services, &file_templates);
    return mm_template_default_costume(owner, body, &services);
}

static int body_defaults(void *context, void *owner, void *body)
{
    (void)context;
    return defaults(owner, body);
}

static MMBodyOwner *create_body(MMTemplateOwner *owner)
{
    MMTemplateCreateServices services = {0};
    if (mm_template_owner_is_text(owner))
    {
        /* Resolve the font before publishing an actor that needs it to seek. */
        const MMTemplateFontProvider *provider = mm_template_owner_font(owner);
        MMFontOwner *font = provider->fetch ?
            provider->fetch(provider->context, &mm_template_owner_descriptor(owner)->font) : NULL;
        if (!font)
            return NULL;
        mm_font_owner_release(font);
    }
    mm_brender_template_bind_body(&services, &file_templates);
    services.default_costume = body_defaults;
    return mm_template_create_body(owner, &services);
}

static int adjust_text_body(MMTemplateOwner *owner, MMBodyOwner *body)
{
    MMTextGenerationServices generation = {0};
    mm_brender_text_bind_generation(&generation, &file_text);
    return mm_text_adjust_body(owner, body, &generation);
}

static void rest(MMTemplateOwner *owner, unsigned short *x, unsigned short *y, unsigned short *z)
{
    const MMTemplateState *state = mm_template_owner_state(owner);
    *x = state->x;
    *y = state->y;
    *z = state->z;
}

static int pose(MMTemplateOwner *owner, MMBodyOwner *body, MMI32 action, MMI32 cel, void *distance)
{
    MMTemplateRuntimeServices s = {0};
    mm_brender_template_bind_runtime(&s, owner, &file_templates);
    return mm_template_set_cel(owner, body, action, cel, distance, &s);
}

static int distance(MMTemplateOwner *owner, MMI32 action, MMI32 cel, MMI32 *out)
{
    MMTemplateRuntimeServices s = {0};
    mm_brender_template_bind_runtime(&s, owner, &file_templates);
    return mm_template_distance(owner, action, cel, out, &s);
}

static int cel_count(MMTemplateOwner *owner, MMI32 action, void *out)
{
    MMTemplateRuntimeServices s = {0};
    mm_brender_template_bind_runtime(&s, owner, &file_templates);
    return mm_template_cel_count(owner, action, out, &s);
}

static int action_flags(MMTemplateOwner *owner, MMI32 action, void *out)
{
    MMTemplateRuntimeServices s = {0};
    mm_brender_template_bind_runtime(&s, owner, &file_templates);
    return mm_template_action_flags(owner, action, out, &s);
}

static int template_sound(MMTemplateOwner *owner, MMI32 action, MMI32 cel, int *exists, MMTag *tag)
{
    MMTemplateRuntimeServices s = {0};
    mm_brender_template_bind_runtime(&s, owner, &file_templates);
    return mm_template_sound(owner, action, cel, exists, tag, &s);
}

const MMBRenderPreviewActorResources *mm_brender_preview_file_resources(void)
{
    static const MMBRenderPreviewActorResources resources = {
        &file_body, fetch_template, fetch_material, create_body, adjust_text_body, distance,
        {&file_body.edit.runtime, pose, cel_count, action_flags, defaults, fetch_costume, rest}, template_sound
    };
    static const MMBRenderBodyHost body = {NULL, MM_STORAGE_LIMIT, allocate, release, NULL, NULL, NULL};
    const unsigned short endian = 1;
    if (!materials.shade)
    {
        MMCollectionStorage storage;
        MMTextureServices texture = {0};
        mm_storage_init(&storage, NULL);
        file_storage = storage.allocator;
        mm_brender_body_init(&file_body, &body);
        file_templates.body = &file_body;
        file_templates.action = read_action;
        file_templates.model = read_model;
        file_templates.costume = read_costume;
        file_templates.text = &file_text;

        mm_brender_model_services(&model_services);
        model_services.host_big_endian = *(const unsigned char *)&endian == 0;
        model_services.allocator = &file_storage;
        model_services.invalidate = invalidate;
        mm_brender_material_resource_services(&material_services, 0);
        material_services.system = MM_TEXT_WINDOWS;
        material_services.allocate = allocate_material;
        material_services.free_memory = free_memory;
        material_services.invalidate = invalidate;
        material_services.diagnostic = diagnostic;
        material_services.model_reader = read_model;
        material_services.material_reader = read_material;
        material_services.texture_reader = read_texture;
        material_services.write_texture = write_texture;

        texture.payloads = &file_payloads;
        texture.system = MM_TEXT_WINDOWS;
        texture.allocate = allocate_texture;
        texture.free_memory = free_memory;
        texture.invalidate = invalidate;
        texture.diagnostic = diagnostic;
        mm_brender_texture_host_init(&textures, &texture, NULL, NULL);
        materials.shade = mm_brender_material_shade();
    }
    return &resources;
}

int mm_brender_preview_file_shade(void *context, const MMReadStream *stream)
{
    (void)context;
    mm_brender_preview_file_resources();
    return mm_brender_material_shade_take(mm_texture_read_stream(stream, &textures.owner));
}
