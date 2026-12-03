#include "template_binding.h"
#include "body_renderer.h"
#include "mm/action_definition.h"
#include "mm/model_resource.h"

static MMTemplateState *state(void *context, void *object)
{
    (void)context;
    return mm_template_owner_state(object);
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

void mm_brender_template_bind_runtime(MMTemplateRuntimeServices *s, MMTemplateOwner *owner,
                                     const MMBRenderTemplateBinding *binding)
{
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

static void release_material(void *context, void *custom)
{
    (void)context;
    mm_material_owner_release(custom);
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
