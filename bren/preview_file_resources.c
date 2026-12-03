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
static const MMChunkPayloadServices texture_payloads = {0};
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

typedef struct TemplateRead
{
    MMResourceCache *cache;
    MMTemplateCreateServices services;
} TemplateRead;

static void *create_template(void *context, int text)
{
    (void)context;
    return text ? NULL : mm_template_owner_create(&templates, 0);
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
    mm_resource_cache_name_value(read->cache, type, number, &name);
    return 1;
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

static int initialize_template(void *context, void *object, MMU32 type, MMU32 number, MMOwnedBlock *block)
{
    const TemplateRead *read = context;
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
    mm_brender_template_bind_body(&services, &file_templates);
    services.default_costume = body_defaults;
    return mm_template_create_body(owner, &services);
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

const MMBRenderPreviewActorResources *mm_brender_preview_file_resources(void)
{
    static const MMBRenderPreviewActorResources resources = {
        &file_body, fetch_template, fetch_material, create_body, NULL, distance,
        {&file_body.edit.runtime, pose, cel_count, action_flags, defaults, fetch_costume, rest}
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

        mm_brender_model_services(&model_services);
        model_services.host_big_endian = *(const unsigned char *)&endian == 0;
        model_services.allocator = &file_storage;
        model_services.invalidate = invalidate;
        mm_brender_material_resource_services(&material_services, 0);
        material_services.allocate = allocate_material;
        material_services.free_memory = free_memory;
        material_services.invalidate = invalidate;
        material_services.diagnostic = diagnostic;
        material_services.model_reader = read_model;
        material_services.material_reader = read_material;
        material_services.texture_reader = read_texture;

        texture.payloads = &texture_payloads;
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
