#include "preview_actor_renderer.h"
#include "body_renderer.h"
#include "brender.h"
#include "template_binding.h"
#include "mm/text_resource.h"
#include "mm/actor_persistence.h"
#include "mm/movie_session.h"
#include "mm/movie_scene_journal.h"
#include "mm/preview_live.h"
#include "mm/scene_reframe.h"
#include "mm/private_archive_cache.h"
#include <stdlib.h>
#include <string.h>

#define TEMPLATE_TYPE 0x544d504cUL

typedef char PreviewScalarSize[BASED_FIXED && sizeof(br_scalar) == sizeof(MMI32) ? 1 : -1];

/* Converted from Studio ape.cpp. Copyright (c) Microsoft Corporation. */
void mm_brender_studio_preview_light(br_actor *actor, br_light *light)
{
    light->type = BR_LIGHT_DIRECT;
    light->colour = BR_COLOUR_RGB(0xff, 0xff, 0xff);
    light->attenuation_c = BR_SCALAR(1);
    actor->type = BR_ACTOR_LIGHT;
    actor->type_data = light;
    actor->t.type = BR_TRANSFORM_MATRIX34;
    BrMatrix34Identity(&actor->t.t.mat);
    BrMatrix34PostRotateX(&actor->t.t.mat, BR_ANGLE_DEG(-40));
    BrMatrix34PostRotateY(&actor->t.t.mat, BR_ANGLE_DEG(-40));
}

static MMI32 edit_distance(const MMActorPoint *point)
{
    return BR_LENGTH3(point->dxr, point->dyr, point->dzr);
}

static void reframe_from_euler(const MMActorEntrance *entry, MMActorMatrix *matrix)
{
    br_euler angles;
    br_matrix34 native;
    angles.a = entry->x;
    angles.b = entry->y;
    angles.c = entry->z;
    angles.order = BR_EULER_XYZ_S;
    BrEulerToMatrix34(&native, &angles);
    memcpy(matrix, &native, sizeof(native));
}

static void reframe_to_euler(const MMActorMatrix *matrix, MMActorEntrance *entry)
{
    br_euler angles;
    br_matrix34 native;
    memcpy(&native, matrix, sizeof(native));
    angles.order = BR_EULER_XYZ_S;
    BrMatrix34ToEuler(&angles, &native);
    entry->x = angles.a;
    entry->y = angles.b;
    entry->z = angles.c;
}

void mm_brender_preview_actor_edit_services(MMPreviewActorEditServices *services)
{
    static const MMSceneReframeHost reframe = {NULL, NULL, reframe_from_euler, reframe_to_euler};
    services->template_sound = mm_brender_template_sound;
    services->distance = edit_distance;
    services->reframe = &reframe;
}

static int fault(void *p)
{
    const MMBRenderPreviewActor *binding = p;
    return binding->fault ? binding->fault(binding->context) : 0;
}

static int actor_header(void *p, MMU32 number, MMActorHeader *header)
{
    const MMBRenderPreviewActor *binding = p;
    return mm_movie_actor_header(binding->graph, number, header) == MM_MOVIE_OK;
}

static int actor_route(void *p, MMU32 number, void **out)
{
    const MMBRenderPreviewActor *binding = p;
    MMActorPathFactory factory;
    MMActorPath *route = NULL;
    int status;
    factory.allocator = binding->track_allocator;
    factory.trash_unused = binding->trash_unused;
    status = mm_actor_movie_path(binding->graph, number, &factory, &route);
    *out = route;
    return status == MM_MOVIE_OK;
}

static int actor_events(void *p, MMU32 number, void **out)
{
    const MMBRenderPreviewActor *binding = p;
    MMActorEventFactory factory;
    MMActorEventTable *events = NULL;
    int status;
    factory.allocator = binding->track_allocator;
    factory.trash_unused = binding->trash_unused;
    status = mm_actor_movie_events(binding->graph, number, &factory, &events);
    *out = events;
    return status == MM_MOVIE_OK;
}

/* Only draft template/appearance reads use the private editing archive.
 * Tags from actor events continue to refer to the movie and its mounts. */
static int fetch_actor_resource(void *p, MMI32 source, MMU32 type, MMU32 number, MMResourceBlockReader reader,
                                const MMResourceObjectServices *objects, void **out)
{
    const MMBRenderPreviewActor *binding = p;
    MMTag tag;
    MMResourceAccess access;
    tag.sid = binding->text_draft ? 0 : source ? source : binding->actor->local_source;
    tag.cache = binding->text_draft;
    tag.type = type;
    tag.number = number;
    access = mm_tag_resource_access(&tag, 0, &binding->tags);
    if (!access.cache && !access.manager)
        return fault(p);
    *out = mm_resource_access_fetch_chunk(&access, type, number, reader, objects);
    return *out != NULL;
}

static int fetch_template(void *p, const MMActorHeader *header, void **out)
{
    const MMBRenderPreviewActor *binding = p;
    const MMU32 number = binding->text_draft ? 0 : header->template_number;
    return fetch_actor_resource(p, header->source_id, header->template_type, number,
                                 binding->resources->read_template, mm_template_owner_services(), out);
}

static int bind_template(void *p, void *tmpl)
{
    const MMBRenderPreviewActor *binding = p;
    if (binding->actor->local_source && !binding->actor->header.source_id && !binding->text_draft &&
        mm_template_owner_is_text(tmpl))
    {
        MMTag *font = &mm_template_owner_descriptor(tmpl)->font;
        if (!font->sid)
            font->sid = binding->actor->local_source;
    }
    mm_template_owner_bind_font(tmpl, binding->fonts, 1);
    return 1;
}

static int body_create(void *p, void *tmpl, void **out)
{
    (void)p;
    *out = mm_brender_template_body(tmpl);
    return *out != NULL;
}

static int duplicate_body(void *p, void *body, void **out)
{
    const MMBRenderPreviewActor *binding = p;
    *out = mm_body_duplicate(body, &binding->resources->body->edit);
    return *out != NULL;
}

static int adjust_text_body(void *p, void *tmpl, void *body)
{
    (void)p;
    return mm_brender_text_adjust_body(tmpl, body);
}

static int is_prop(void *p, void *tmpl)
{
    (void)p;
    return mm_template_owner_has_flag(tmpl, MM_TEMPLATE_PROP);
}

static int is_text(void *p, void *tmpl)
{
    (void)p;
    return mm_template_owner_has_flag(tmpl, MM_TEMPLATE_TEXT);
}

static void release_body(void *p, void *body)
{
    (void)p;
    mm_body_owner_release(body);
}

static void release_template(void *p, void *tmpl)
{
    (void)p;
    mm_template_owner_release(tmpl);
}

static void rest(void *p, void *tmpl, unsigned short *angles)
{
    const MMBRenderPreviewActor *binding = p;
    binding->resources->renderer.rest(tmpl, angles, angles + 1, angles + 2);
}

static MMI32 scalar(float value) { return BrFloatToScalar(value); }
static float scalar_float(MMI32 value) { return BrScalarToFloat(value); }

static void locate(void *p, void *body, const MMActorBodyPose *pose)
{
    const MMBRenderPreviewActor *binding = p;
    mm_body_locate(body, pose, binding->resources->renderer.body);
}

static int pose(void *p, void *tmpl, void *body, MMI32 action, MMI32 cel)
{
    const MMBRenderPreviewActor *binding = p;
    return binding->resources->renderer.pose(tmpl, body, action, cel, NULL);
}

static MMMaterialOwner *fetch_event_material(void *p, const MMTag *tag)
{
    const MMBRenderPreviewActor *binding = p;
    MMTag local = *tag;
    if (!local.sid && binding->actor->local_source)
        local.sid = binding->actor->local_source;
    return mm_tag_fetch_owned(&local, binding->resources->read_material, mm_material_owner_services(), 0, &binding->tags);
}

static int fetch_material(void *p, MMI32 source, MMU32 number, void **out)
{
    const MMBRenderPreviewActor *binding = p;
    return fetch_actor_resource(p, source, MM_MATERIAL_CHUNK, number, binding->resources->read_material,
                                 mm_material_owner_services(), out);
}

static void release_material(void *p, void *material)
{
    (void)p;
    mm_material_owner_release(material);
}

static int apply_material(void *p, void *body, void *material)
{
    const MMBRenderPreviewActor *binding = p;
    mm_body_set_generic(body, 0, material, binding->resources->renderer.body);
    return 1;
}

static int default_costume(void *p, void *tmpl, void *body)
{
    const MMBRenderPreviewActor *binding = p;
    return binding->resources->renderer.default_costume(tmpl, body);
}

static void timeline_diagnostic(void *p, int issue)
{
    const MMBRenderPreviewActor *binding = p;
    if (binding->diagnostic)
        binding->diagnostic(binding->context, issue);
}

static MMActorTimelineServices timeline(MMBRenderPreviewActor *binding)
{
    MMActorTimelineServices services = mm_actor_template_timeline_services(&binding->actor->tmpl,
                                                                           mm_brender_template_distance);
    services.context = binding;
    services.diagnostic = timeline_diagnostic;
    return services;
}

void mm_brender_preview_actor_services(MMBRenderPreviewActor *binding, MMPreviewActorServices *services)
{
    memset(services, 0, sizeof(*services));
    services->context = binding;
    services->timeline = timeline(binding);
    services->fault = fault;
    services->header = actor_header;
    services->route = actor_route;
    services->events = actor_events;
    services->fetch = fetch_template;
    services->bind = bind_template;
    services->body_create = body_create;
    services->prop = is_prop;
    services->text = is_text;
    services->release_body = release_body;
    services->release_template = release_template;
    services->tags = mm_tag_local_cache_services();
    services->track_allocator = binding->track_allocator;
    services->trash_unused = binding->trash_unused;
    services->rest = rest;
    services->scalar = scalar;
    services->scalar_float = scalar_float;
    services->locate = locate;
    services->pose = pose;
    services->renderer = binding->resources->renderer;
    services->fetch_event_material = fetch_event_material;
    services->default_costume = default_costume;
    services->duplicate_body = duplicate_body;
    services->adjust_text_body = adjust_text_body;
    services->fetch_material = fetch_material;
    services->release_material = release_material;
    services->apply_material = apply_material;
}

MMPreviewActor *mm_brender_preview_actor_new(void)
{
    MMPreviewActor *actor = (MMPreviewActor *)malloc(sizeof(*actor));
    if (actor)
        mm_preview_actor_init(actor);
    return actor;
}

void mm_brender_preview_actor_release(void *context, void *handle)
{
    MMPreviewActor *actor = (MMPreviewActor *)handle;
    MMPreviewActorServices services = {0};
    (void)context;
    services.tags = mm_tag_local_cache_services();
    services.release_body = release_body;
    services.release_template = release_template;
    services.release_material = release_material;
    mm_preview_actor_dispose(actor, &services);
    free(actor);
}

static int open_bound_actor(MMPreviewActor **out, MMU32 number, MMI32 local_source, MMWide *draw_clock,
                            const MMBRenderPreviewActor *binding)
{
    MMPreviewActorServices services;
    MMChunkAccess chunks;
    MMBRenderPreviewActor attached = *binding;
    MMPreviewActor *actor = mm_brender_preview_actor_new();
    int result;
    if (!actor)
        return -1;
    actor->draw_clock = draw_clock;
    actor->local_source = local_source;
    attached.actor = actor;
    mm_brender_preview_actor_services(&attached, &services);
    attached.graph->access(attached.graph->context, &chunks);
    result = mm_preview_actor_load(actor, number, &chunks, 0, &services);
    if (result < 0)
        mm_brender_preview_actor_release(NULL, actor);
    else
        *out = actor;
    return result;
}

int mm_brender_preview_actor_open(MMPreviewActor **out, MMU32 number, MMWide *draw_clock,
                                  const MMBRenderPreviewActor *binding)
{
    return open_bound_actor(out, number, 0, draw_clock, binding);
}

int mm_brender_preview_prop_create(MMPreviewActor *actor, const MMPreviewLiveProp *prop, int order, int system,
                                  MMWide *draw_clock, const MMBRenderPreviewActor *binding)
{
    MMPreviewActorServices services;
    MMPreviewActorDefinition definition = {0};
    MMBRenderPreviewActor attached = *binding;
    actor->draw_clock = draw_clock;
    definition.number = prop->number;
    definition.header.order = order;
    definition.header.system = system;
    definition.header.actor_id = prop->actor_id;
    definition.header.first_frame = prop->first;
    definition.header.last_frame = prop->last;
    definition.header.source_id = prop->source;
    definition.header.template_type = TEMPLATE_TYPE;
    definition.header.template_number = prop->template_number;
    memcpy(definition.point, prop->point, sizeof(definition.point));
    attached.actor = actor;
    mm_brender_preview_actor_services(&attached, &services);
    return mm_preview_actor_create(actor, &definition, &services);
}

int mm_brender_preview_actor_pose_edit(MMPreviewActor *actor, const MMMovieActorPoseEdit *pose,
                                       struct MMPreviewOrbit *orbit, MMI32 object, const MMBRenderPreviewActor *binding)
{
    static const float zero[3] = {0, 0, 0};
    static const MMPreviewActorShape identity = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 1, 1}};
    MMBRenderPreviewActor attached = *binding;
    MMPreviewActorServices services;
    MMBodyGeometryServices geometry;
    int result;
    attached.actor = actor;
    mm_brender_preview_actor_services(&attached, &services);
    mm_brender_body_geometry_services(&geometry);
    result = mm_preview_actor_apply_pose(actor, pose ? pose->offset : zero, pose ? &pose->shape : &identity,
                                         orbit, object, &geometry, &services);
    return result < 0 ? result : result == MM_PREVIEW_SHAPE_OK;
}

static int resolve_cached_chunk(void *p, MMI32 source, MMU32 type, MMU32 number, MMResourceCache **out)
{
    const MMBRenderPreviewActor *binding = p;
    MMTag tag = {0};
    MMResourceAccess access;
    tag.sid = source;
    tag.type = type;
    tag.number = number;
    access = mm_tag_resource_access(&tag, 0, &binding->tags);
    if (!access.cache)
        return fault(p);
    *out = access.cache;
    return 1;
}

int mm_brender_preview_scene_actor_open(MMPreviewActor **out, MMU32 scene, MMU32 number,
                                        const MMMovieSceneJournal *journal, int system, MMWide *draw_clock,
                                        const MMBRenderPreviewActor *binding)
{
    const MMMovieActorPoseEdit *pose = mm_movie_pose_journal_find(&journal->poses, scene, number);
    const MMMovieActorMembership *member = mm_movie_scene_member(journal, scene, number);
    const MMMovieActorTextEdit *text = mm_movie_text_journal_find(&journal->texts, scene, number);
    const MMMovieActorTrackEdit *track_edit = mm_movie_track_journal_find(&journal->actor_tracks, scene, number);
    MMI32 last = 0;
    const MMActorTrack *track = mm_movie_scene_actor_track(journal, scene, number, &last);
    MMBRenderPreviewActor attached = *binding;
    MMMovieSessionGraph actor_graph;
    MMResourceCache *private_text = NULL;
    MMI32 local_source = 0;
    int result;

    if (member && member->kind == MM_MOVIE_ACTOR_PASTED)
    {
        MMResourceCache *cache = NULL;
        local_source = member->actor.source;
        result = resolve_cached_chunk(&attached, local_source, MM_ACTOR_CHUNK, number, &cache);
        if (result <= 0)
            return result;
        actor_graph = mm_movie_cache_graph(cache);
        attached.graph = &actor_graph;
    }
    if (text && text->source)
    {
        result = resolve_cached_chunk(&attached, text->source, MM_TMPL, 0, &attached.text_draft);
        if (result <= 0)
            return result;
    }
    else if (text)
    {
        private_text = mm_private_archive_cache_create(text->file, 0, NULL, NULL, NULL);
        if (!private_text)
            return -1;
        attached.text_draft = private_text;
    }

    if (member && (member->membership & MM_ACTOR_MEMBERSHIP_ADDED) && !local_source)
    {
        *out = mm_brender_preview_actor_new();
        result = *out ? mm_brender_preview_prop_create(*out, &member->actor, 1, system, draw_clock, &attached) : -1;
    }
    else
        result = open_bound_actor(out, number, local_source, draw_clock, &attached);

    if (result > 0 && (track || text))
    {
        MMPreviewActorServices services;
        MMPreviewActor *actor = *out;
        attached.actor = actor;
        mm_brender_preview_actor_services(&attached, &services);
        if (track)
            result = mm_preview_actor_load_edited_track(actor, track, track_edit->source, last, &services);
        if (result > 0 && text && text->source)
        {
            actor->header.source_id = text->source;
            actor->header.template_number = 0;
        }
        if (result > 0 && text && text->custom_material)
            result = mm_preview_actor_set_material(actor, 0, 0, &services);
    }
    if (private_text)
        mm_resource_cache_release(private_text);
    if (result > 0 && pose)
        result = mm_brender_preview_actor_pose_edit(*out, pose, NULL, 0, binding);
    return result;
}

int mm_brender_preview_actor_seek(MMPreviewActor *actor, MMI32 frame, const MMBRenderPreviewActor *binding)
{
    MMPreviewActorServices services;
    MMBRenderPreviewActor attached = *binding;
    attached.actor = actor;
    mm_brender_preview_actor_services(&attached, &services);
    return mm_preview_actor_seek(actor, frame, &services);
}

void mm_brender_preview_timeline_services(MMBRenderPreviewActor *binding, MMActorEffectRenderer *renderer,
                                          MMPreviewTimelineServices *services)
{
    services->timeline = timeline(binding);
    services->timeline.put_event = NULL;
    services->tags = mm_tag_local_cache_services();
    *renderer = binding->resources->renderer;
    services->renderer = renderer;
}

int mm_brender_preview_actor_replace_events(MMPreviewActor *actor, MMI32 source, MMBlockTransform decode,
                                            const MMPreviewActorServices *playback)
{
    MMPreviewEventReplacement edit = {NULL, resolve_cached_chunk, NULL, NULL};
    edit.context = playback->context;
    edit.decode = decode;
    return mm_preview_actor_replace_track(actor, source, &edit, playback);
}
