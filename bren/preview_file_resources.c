#include "preview_actor_renderer.h"
#include "asset_resources.h"
#include "body_renderer.h"
#include "material_renderer.h"
#include "model_renderer.h"
#include "template_binding.h"
#include "texture_renderer.h"
#include "mm/chunk_copy.h"
#include <stdlib.h>
#include <string.h>

/* Reader identities and their owner hosts stay stable across cached resources.
 * Initialization and use are confined to the Preview renderer thread. */
static MMBRenderBody file_body;
static MMStorageAllocator file_storage;
static MMModelServices model_services;
static MMModelOwnerHost models = {&model_services, NULL, NULL};
static MMMaterialServices material_services;
static MMMaterialOwnerHost materials = {&material_services, NULL, NULL, NULL, NULL, NULL, NULL};
static MMBRenderTextureHost textures;
static const MMChunkPayloadServices file_payloads = {0};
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

MMModelOwner *mm_brender_preview_file_model(MMResourceCache *cache, MMU32 type, MMU32 number)
{
    mm_brender_preview_file_resources();
    return mm_resource_cache_fetch_owned_chunk(cache, type, number, read_model, mm_model_owner_services());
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

static int read_font(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                     void **out, MMI32 *bytes)
{
    static const MMFontOwnerHost fonts = {NULL, NULL, NULL, NULL, NULL, NULL, invalidate};
    (void)cache;
    (void)type;
    (void)number;
    return mm_font_owner_read(block, out, bytes, &fonts);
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
static const MMBRenderTemplateBinding file_templates = {
    read_action, read_model, read_costume, &file_text, NULL, NULL, NULL, 1, 1
};

static int read_template(MMResourceCache *cache, MMU32 type, MMU32 number, MMOwnedBlock *block,
                         void **out, MMI32 *bytes)
{
    static const MMTemplateOwnerHost templates = {NULL, 1, NULL, &file_templates};
    static const MMTemplateOwnerHost wide_templates = {NULL, 2, NULL, &file_templates};
    MMBRenderTemplateReader reader = {0};
    const MMResourceCopyServices *names = cache->services.copy;
    reader.owner = names && names->text_unit == 2 ? &wide_templates : &templates;
    reader.tables = file_storage;
    reader.payloads = &file_payloads;
    reader.allow_unnamed_regular = 1;
    reader.invalidate = invalidate;
    return mm_brender_template_read_bound(cache, type, number, block, out, bytes, &reader);
}

const MMBRenderPreviewActorResources *mm_brender_preview_file_resources(void)
{
    static MMBRenderPreviewActorResources resources = {
        &file_body, read_template, read_material, read_font, {0}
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
        mm_brender_template_effects(&file_body, &resources.renderer);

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

int mm_brender_preview_shade_stage(void *context, const MMReadStream *stream, void **previous)
{
    MMTextureOwner *texture;
    (void)context;
    mm_brender_preview_file_resources();
    texture = mm_texture_read_stream(stream, &textures.owner);
    if (!texture)
        return 0;
    if (!previous)
        return mm_brender_material_shade_take(texture);
    *previous = mm_brender_material_shade_exchange(texture);
    return 1;
}

void mm_brender_preview_shade_finish(void *context, void *previous, int published)
{
    MMTextureOwner *discarded = previous;
    (void)context;
    if (!published)
        discarded = mm_brender_material_shade_exchange(discarded);
    mm_texture_owner_release(discarded);
}
