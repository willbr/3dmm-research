#include "movie_session_internal.h"
#include "mm/actor_persistence.h"
#include "mm/preview_actor.h"
#include "mm/scene_data.h"
#include "mm/template_create.h"
#include "mm/template_runtime.h"
#include "mm/text_generation.h"
#include "mm/wide.h"
#include <stdlib.h>
#include <string.h>

#define ACTOR_TYPE 0x41435452UL

typedef struct ActorInput
{
    const MMMovieSession *movie;
    const MMMovieSource *source;
    const MMMovieArchive *archive;
    MMActorTrack track;
    MMActorMotionServices motion;
    MMMovieTemplate tmpl;
    int text, status;
    MMI32 action, cel_count;
    MMMovieAction resources;
    MMMovieEvaluatedBody *evaluated_body;
    MMMovieCustomCostume custom;
    MMMovieAsset generic, text_material;
    MMPreviewActor actor;
    MMActorBodyPose body_pose;
} ActorInput;

static int fail(ActorInput *input, int status)
{
    input->status = status;
    return 0;
}

static int read_actor_header(void *p, MMU32 number, MMActorHeader *out)
{
    ActorInput *input = (ActorInput *)p;
    int status = mm_movie_actor_header(&input->archive->graph, number, out);
    return status == MM_MOVIE_OK ? 1 : fail(input, status);
}

/* The evaluator borrows this request as a checked view of its owned path. */
static int read_route(void *p, MMU32 number, void **out)
{
    ActorInput *input = (ActorInput *)p;
    const MMActorPathFactory factory = {NULL, 0};
    int status = mm_actor_movie_path(&input->archive->graph, number, &factory, &input->track.route);
    if (status != MM_MOVIE_OK)
        return fail(input, status);
    *out = input;
    return 1;
}

static int read_events(void *p, MMU32 number, void **out)
{
    ActorInput *input = (ActorInput *)p;
    MMActorEventFactory factory = {NULL, 0};
    int status = mm_actor_movie_events(&input->archive->graph, number, &factory, &input->track.events);
    if (status != MM_MOVIE_OK)
        return fail(input, status);
    *out = input->track.events;
    return 1;
}

typedef struct ResourceHeaderRead
{
    unsigned char *bytes;
    MMU32 size;
    int read_error;
} ResourceHeaderRead;

static int receive_resource_header(void *context, const MMReadStream *stream)
{
    const ResourceHeaderRead *read = context;
    if (stream->length < read->size)
        return MM_MOVIE_BAD_FILE;
    return mm_read_exact(stream, 0, read->bytes, read->size) ? MM_MOVIE_OK : read->read_error;
}

static int read_resource_header(const MMMovieArchive *archive, const MMChunkEntry *entry,
                                unsigned char *bytes, MMU32 size)
{
    ResourceHeaderRead read;
    read.bytes = bytes;
    read.size = size;
    read.read_error = archive->index ? MM_MOVIE_BAD_FILE : MM_MOVIE_IO;
    return mm_session_visit_payload(archive, entry, receive_resource_header, &read);
}

static int fetch_template(void *p, const MMActorHeader *header, void **token)
{
    ActorInput *input = (ActorInput *)p;
    MMMovieAsset asset;
    const MMChunkAccess *access = &input->tmpl.archive.access;
    MMChunkEntry entry;
    MMU32 position;
    unsigned char bytes[MM_TEMPLATE_HEADER_BYTES];
    int status;
    const unsigned short one = 1;
    asset.source = header->source_id;
    asset.type = header->template_type;
    asset.number = header->template_number;
    status = mm_session_archive(input->movie, input->source, &asset, &input->tmpl.archive);
    if (status != MM_MOVIE_OK)
        return fail(input, status);
    status = mm_chunk_find(access, asset.type, asset.number, &input->tmpl.position);
    if (status == MM_CHUNK_NOT_FOUND)
        return fail(input, MM_MOVIE_ASSET_NOT_FOUND);
    if (status != MM_CHUNK_OK || mm_chunk_at(access, input->tmpl.position, &entry) != MM_CHUNK_OK)
        return fail(input, MM_MOVIE_BAD_FILE);
    status = read_resource_header(&input->tmpl.archive, &entry, bytes, sizeof(bytes));
    if (status != MM_MOVIE_OK)
        return fail(input, status);
    mm_template_decode_header(bytes, *(const unsigned char *)&one == 0, &input->tmpl.state);
    status = mm_session_child(access, input->tmpl.position, 0, MM_TDT, &entry, &position);
    if (status != MM_CHUNK_OK && status != MM_CHUNK_NOT_FOUND)
        return fail(input, MM_MOVIE_BAD_FILE);
    input->text = status == MM_CHUNK_OK;
    *token = input;
    return 1;
}

static int action_header(void *p, unsigned char *bytes)
{
    const MMMovieAction *action = p;
    return read_resource_header(action->archive, &action->entry, bytes, MM_ACTION_HEADER_BYTES);
}

typedef struct ActionTableRead
{
    MMActionTable *table;
    int kind;
} ActionTableRead;

static int receive_action_table(void *context, const MMReadStream *stream)
{
    const ActionTableRead *read = context;
    return mm_action_table_read(read->table, stream, read->kind);
}

static int action_table(void *p, int kind, MMActionTable **out)
{
    MMMovieAction *action = (MMMovieAction *)p;
    ActionTableRead read;
    MMChunkEntry entry;
    MMU32 position;
    int status = mm_session_child(&action->archive->access, action->position, 0, mm_action_table_type(kind),
                                  &entry, &position);
    if (status != MM_CHUNK_OK)
        return status == MM_CHUNK_NOT_FOUND || kind == MM_ACTION_CELS ? MM_MOVIE_ASSET_NOT_FOUND : MM_MOVIE_BAD_FILE;
    read.table = kind == MM_ACTION_CELS ? &action->cels : &action->matrices;
    read.kind = kind;
    if (!mm_action_table_init(read.table, NULL))
        return MM_MOVIE_MEMORY;
    status = mm_session_visit_payload(action->archive, &entry, receive_action_table, &read);
    if (status == MM_MOVIE_OK)
        *out = read.table;
    else
        mm_action_table_dispose(read.table);
    return status;
}

static MMActionRead action_reader(MMMovieAction *action)
{
    const unsigned short one = 1;
    MMActionRead read = {NULL, 0, action_header, action_table, NULL};
    read.context = action;
    read.host_big_endian = *(const unsigned char *)&one == 0;
    return read;
}

int mm_session_action_matrices(MMMovieAction *action)
{
    MMActionRead read;
    if (action->definition.matrices)
        return MM_MOVIE_OK;
    read = action_reader(action);
    return mm_action_read_matrices(&action->definition, &read);
}

static void clear_action(MMMovieAction *action)
{
    mm_action_dispose(&action->definition);
    memset(action, 0, sizeof(*action));
}

static int load_action(ActorInput *input, MMI32 id)
{
    MMMovieAction *action = &input->resources;
    MMActionRead read;
    int status;
    if (id < 0)
        return fail(input, MM_MOVIE_BAD_FILE);
    if (input->action == id)
        return 1;
    input->action = -1;
    clear_action(action);
    if (input->text)
    {
        input->cel_count = mm_text_cel_count(id);
        action->definition.flags = mm_text_action_flags();
    }
    else
    {
        action->archive = &input->tmpl.archive;
        if (mm_session_child(&action->archive->access, input->tmpl.position, (MMU32)id, MM_ACTN,
                             &action->entry, &action->position) != MM_CHUNK_OK)
            return fail(input, MM_MOVIE_ASSET_NOT_FOUND);
        read = action_reader(action);
        status = mm_action_read_cels(&action->definition, &read);
        if (status != MM_MOVIE_OK)
            return fail(input, status);
        input->cel_count = mm_action_cel_count(&action->definition);
    }
    if (input->cel_count <= 0)
        return fail(input, MM_MOVIE_BAD_FILE);
    input->action = id;
    return 1;
}

static int step(void *p, MMI32 action, MMI32 cel, MMI32 *out)
{
    ActorInput *input = (ActorInput *)p;
    MMI32 fields[2];
    if (!load_action(input, action))
        return 0;
    if (input->text)
        *out = mm_text_cel_distance(action);
    else
    {
        cel = mm_template_wrap_cel(cel, input->cel_count);
        if (!mm_action_get_cel(&input->resources.definition, cel, fields))
            return fail(input, MM_MOVIE_BAD_FILE);
        *out = fields[1];
    }
    return 1;
}

static MMU32 route_width(void *p) { (void)p; return MM_ACTOR_ROUTE_BYTES; }

static MMI32 route_count(void *p)
{
    return mm_actor_path_count(((ActorInput *)p)->track.route);
}

static void route_point(void *p, MMI32 row, MMActorRoutePoint *out)
{
    ActorInput *input = (ActorInput *)p;
    if (!mm_actor_path_get(input->track.route, row, out))
    {
        fail(input, MM_MOVIE_BAD_FILE);
        memset(out, 0, sizeof(*out));
    }
}

static void put_event(void *events, MMI32 row, const MMActorEvent *value)
{
    mm_actor_events_set_fixed((MMActorEventTable *)events, row, value);
}

static MMMovieBodyInput body_input(ActorInput *input)
{
    MMMovieBodyInput args;
    args.movie = input->movie;
    args.source = input->source;
    args.tmpl = &input->tmpl;
    args.text = input->text;
    args.action = &input->resources;
    args.cel = 0;
    return args;
}

static int reset_costume(void *p, void *token, void *body)
{
    ActorInput *input = (ActorInput *)p;
    MMMovieBodyInput args;
    int status;
    (void)token;
    if (!body)
        return 1;
    if (input->text)
    {
        memset(&input->text_material, 0, sizeof(input->text_material));
        return 1;
    }
    args = body_input(input);
    status = mm_session_costume_defaults(&args, input->evaluated_body);
    if (status != MM_MOVIE_OK)
        return fail(input, status);
    return 1;
}

static void apply_material(ActorInput *input, MMI32 set, const MMMovieAsset *material)
{
    if (input->text && set == 0)
        input->text_material = *material;
    else
        mm_session_apply_material(input->evaluated_body, set, material);
}

static int effect_cel_count(void *p, MMI32 action, MMI32 *count)
{
    ActorInput *input = (ActorInput *)p;
    if (!load_action(input, action))
        return 0;
    *count = input->cel_count;
    return 1;
}

static int effect_flags(void *p, MMI32 action, MMU32 *flags)
{
    ActorInput *input = (ActorInput *)p;
    if (!load_action(input, action))
        return 0;
    *flags = input->resources.definition.flags;
    return 1;
}

static int effect_select_cel(void *p, MMI32 action, MMI32 cel)
{
    ActorInput *input = (ActorInput *)p;
    MMMovieBodyInput args;
    int status;
    if (!load_action(input, action))
        return 0;
    if (input->text)
        return 1;
    args = body_input(input);
    args.cel = mm_template_wrap_cel(cel, input->cel_count);
    status = mm_session_body_cel(&args, input->evaluated_body);
    return status == MM_MOVIE_OK || fail(input, status);
}

static int effect_default_costume(void *p)
{
    ActorInput *input = (ActorInput *)p;
    return reset_costume(input, NULL, input->evaluated_body);
}

static void *effect_fetch_custom(void *p, MMI32 costume)
{
    ActorInput *input = (ActorInput *)p;
    const MMMovieBodyInput args = body_input(input);
    const int status = mm_session_costume_find(&args, costume, &input->custom);
    if (status == MM_MOVIE_OK)
        return &input->custom;
    fail(input, status);
    return NULL;
}

static void effect_apply_custom(void *p, void *costume)
{
    ActorInput *input = (ActorInput *)p;
    const MMMovieBodyInput args = body_input(input);
    const int status = mm_session_costume_apply(&args, input->evaluated_body, (const MMMovieCustomCostume *)costume);
    if (status != MM_MOVIE_OK)
        fail(input, status);
}

static void *effect_fetch_material(void *p, const MMTag *tag)
{
    ActorInput *input = (ActorInput *)p;
    int status;
    input->generic.source = tag->sid;
    input->generic.type = tag->type;
    input->generic.number = tag->number;
    status = mm_session_costume_material(input->movie, input->source, &input->generic);
    if (status == MM_MOVIE_OK)
        return &input->generic;
    fail(input, status);
    return NULL;
}

static void effect_apply_material(void *p, MMI32 set, void *material)
{
    apply_material((ActorInput *)p, set, (const MMMovieAsset *)material);
}

static int apply(void *p, MMI32 index)
{
    ActorInput *input = (ActorInput *)p;
    MMActorEffectServices effects = {0};
    MMActorPoint origin;
    effects.context = p;
    effects.write_event = put_event;
    effects.select_cel = effect_select_cel;
    effects.cel_count = effect_cel_count;
    effects.action_flags = effect_flags;
    effects.default_costume = effect_default_costume;
    effects.fetch_custom = effect_fetch_custom;
    effects.fetch_material = effect_fetch_material;
    effects.apply_custom = effect_apply_custom;
    effects.apply_material = effect_apply_material;
    origin.dxr = mm_signed_word(input->actor.header.translation[0]);
    origin.dyr = mm_signed_word(input->actor.header.translation[1]);
    origin.dzr = mm_signed_word(input->actor.header.translation[2]);
    return mm_actor_effect_apply(&input->actor.state, p, input->track.events, index, &origin,
                                 input->evaluated_body != NULL, input->evaluated_body == NULL,
                                 &input->motion, &effects) && input->status == MM_MOVIE_OK;
}
static int fault(void *p) { return ((ActorInput *)p)->status == MM_MOVIE_OK ? 0 : -1; }
static int bind(void *p, void *token) { (void)p; (void)token; return 1; }
static int create_body(void *p, void *token, void **out)
{
    ActorInput *input = (ActorInput *)p;
    MMMovieBodyInput args;
    int status;
    if (input->evaluated_body && !input->text)
    {
        args = body_input(input);
        status = mm_session_body_shape(&args, input->evaluated_body, &input->actor.header);
        if (status != MM_MOVIE_OK)
            return fail(input, status);
        if (!reset_costume(p, token, input->evaluated_body))
            return 0;
    }
    *out = input->evaluated_body;
    return 1;
}
static int text(void *p, void *token) { (void)token; return ((ActorInput *)p)->text; }
static void rest(void *p, void *token, unsigned short out[3])
{
    const MMTemplateState *state = &((const ActorInput *)p)->tmpl.state;
    (void)token;
    out[0] = state->x;
    out[1] = state->y;
    out[2] = state->z;
}
static void locate(void *p, void *token, const MMActorBodyPose *pose)
{
    ActorInput *input = (ActorInput *)p;
    (void)token;
    input->body_pose = *pose;
}
static int pose(void *p, void *t, void *b, MMI32 action, MMI32 cel)
{
    (void)t;
    (void)b;
    (void)cel;
    return load_action((ActorInput *)p, action);
}
static void release_borrowed(void *p, void *token) { (void)p; (void)token; }
static int cues(void *p) { (void)p; return 1; }

static int seek(ActorInput *input, MMU32 number, MMI32 frame, MMMovieEvaluatedActor *out)
{
    MMPreviewActorServices services;
    int ok;
    memset(&services, 0, sizeof(services));
    services.context = input;
    services.timeline.context = input;
    input->motion = mm_actor_track_motion_services();
    input->motion.route_width = route_width;
    input->motion.route_count = route_count;
    input->motion.route_point = route_point;
    services.timeline.motion = input->motion;
    services.timeline.resolve = step;
    services.timeline.put_event = put_event;
    services.fault = fault;
    services.header = read_actor_header;
    services.route = read_route;
    services.events = read_events;
    services.fetch = fetch_template;
    services.bind = bind;
    services.body_create = create_body;
    services.release_body = services.release_template = release_borrowed;
    services.text = text;
    services.rest = rest;
    services.locate = locate;
    services.pose = pose;
    services.apply = apply;
    services.default_costume = reset_costume;
    services.motion_cues = cues;
    mm_preview_actor_init(&input->actor);
    ok = mm_preview_actor_load(&input->actor, number, &input->archive->access, 1, &services) > 0 &&
         mm_preview_actor_seek(&input->actor, frame, &services) > 0 && input->status == MM_MOVIE_OK;
    if (ok)
    {
        out->number = number;
        out->header = input->actor.header;
        out->state = input->actor.state;
        out->translation = input->body_pose.translation;
        out->orientation = input->body_pose.orientation;
    }
    mm_preview_actor_dispose(&input->actor, &services);
    return ok ? MM_MOVIE_OK : input->status ? input->status : MM_MOVIE_BAD_FILE;
}

static int evaluate_body(ActorInput *input, const MMMovieEvaluatedActor *actor)
{
    MMMovieBodyInput arguments;
    MMMovieEvaluatedBody *body = input->evaluated_body;
    int status;
    body->actor = *actor;
    if (!actor->state.onStage)
    {
        free(body->parts);
        body->parts = NULL;
        body->part_count = 0;
        return MM_MOVIE_OK;
    }
    if (!load_action(input, actor->state.action))
        return input->status;
    arguments = body_input(input);
    arguments.cel = mm_template_wrap_cel(actor->state.cel, input->cel_count);
    status = mm_session_body_parts(&arguments, body);
    if (status == MM_MOVIE_OK && input->text)
        mm_session_apply_material(body, 0, &input->text_material);
    return status;
}

static int evaluate_slot(const MMMovieSession *movie, const MMMovieArchive *archive, MMU32 scene_position,
                         MMU32 slot, MMI32 frame, const MMMovieSource *source,
                         MMMovieEvaluatedActor *out, MMMovieEvaluatedBody **body)
{
    MMChunkEntry entry;
    ActorInput input;
    MMU32 actor_position;
    int status;
    memset(&input, 0, sizeof(input));
    input.movie = movie;
    input.archive = archive;
    input.source = source;
    input.action = -1;
    if (mm_session_child(&archive->access, scene_position, slot, ACTOR_TYPE, &entry, &actor_position) != MM_CHUNK_OK)
        return MM_MOVIE_BAD_FILE;
    if (body)
    {
        input.evaluated_body = (MMMovieEvaluatedBody *)calloc(1, sizeof(*input.evaluated_body));
        if (!input.evaluated_body)
            return MM_MOVIE_MEMORY;
    }
    status = seek(&input, entry.number, frame, out);
    if (status == MM_MOVIE_OK && body)
        status = evaluate_body(&input, out);
    if (status == MM_MOVIE_OK && body)
        *body = input.evaluated_body;
    else
        mm_movie_body_dispose(input.evaluated_body);
    clear_action(&input.resources);
    mm_session_template_dispose(&input.tmpl);
    mm_actor_track_dispose(&input.track, NULL);
    return status;
}

static int next_actor_start(const MMMovieGroup *starts, MMU32 *cursor, MMU32 *slot)
{
    MMMovieSceneEvent event;
    while (*cursor < starts->header.count)
    {
        mm_session_scene_event(starts, *cursor, &event);
        ++*cursor;
        if (event.kind == MM_SCENE_ADD_ACTOR)
        {
            *slot = mm_movie_scene_event_word(&event, 0);
            return 1;
        }
    }
    return 0;
}

static int read_actor_scene(const MMMovieSession *movie, const MMMovieArchive *archive, MMU32 scene_slot, MMI32 frame,
                              MMU32 *position, MMMovieSessionScene *scene, MMMovieGroup *starts)
{
    int status = mm_session_scene(movie, &archive->access, scene_slot, position, scene);
    if (status != MM_MOVIE_OK)
        return status;
    if (frame < scene->first_frame || frame > scene->last_frame || frame == 2147483647L)
        return MM_MOVIE_FRAME_OUT_OF_RANGE;
    return mm_session_scene_group(archive, *position, 1, starts);
}

static int evaluate(const MMMovieSession *movie, MMU32 scene_slot, MMI32 frame, MMU32 ordinal,
                    MMMovieSourceRead source, void *context, MMMovieEvaluatedActor *out,
                    MMMovieEvaluatedBody **body)
{
    MMMovieArchive archive;
    MMMovieSource input;
    MMMovieSessionScene scene;
    MMMovieGroup starts;
    MMU32 position, slot, cursor = 0;
    int status;
    if (!movie || !out)
        return MM_MOVIE_BAD_FILE;
    status = mm_session_archive(movie, NULL, NULL, &archive);
    if (status != MM_MOVIE_OK)
        return status;
    status = read_actor_scene(movie, &archive, scene_slot, frame, &position, &scene, &starts);
    if (status != MM_MOVIE_OK)
        return status;
    while (next_actor_start(&starts, &cursor, &slot))
        if (ordinal-- == 0)
        {
            free(starts.records);
            input.stream = source;
            input.graph = NULL;
            input.context = context;
            return evaluate_slot(movie, &archive, position, slot, frame, &input, out, body);
        }
    free(starts.records);
    return MM_MOVIE_ACTOR_NOT_FOUND;
}

int mm_movie_session_actor(const MMMovieSession *movie, MMU32 scene_slot, MMI32 frame, MMU32 ordinal,
                           MMMovieSourceRead source, void *context, MMMovieEvaluatedActor *out)
{
    return evaluate(movie, scene_slot, frame, ordinal, source, context, out, NULL);
}

int mm_movie_session_body(const MMMovieSession *movie, MMU32 scene_slot, MMI32 frame, MMU32 ordinal,
                          MMMovieSourceRead source, void *context, MMMovieEvaluatedBody **out)
{
    MMMovieEvaluatedActor actor;
    if (!out)
        return MM_MOVIE_BAD_FILE;
    return evaluate(movie, scene_slot, frame, ordinal, source, context, &actor, out);
}

typedef struct FrameInput
{
    const MMMovieSession *movie;
    MMMovieArchive archive;
    MMMovieGroup starts;
    MMU32 scene_slot, scene_position, cursor;
    const MMMovieSource *source;
    MMMovieEvaluatedFrame *result;
    int with_bodies;
} FrameInput;

static int begin_frame(void *context, MMI32 frame)
{
    FrameInput *input = (FrameInput *)context;
    MMMovieEvaluatedFrame *result = input->result;
    MMMovieGroup starts;
    MMU32 slot, cursor = 0;
    size_t bytes;
    int status = read_actor_scene(input->movie, &input->archive, input->scene_slot, frame,
                                  &input->scene_position, &result->scene, &starts);
    if (status != MM_MOVIE_OK)
        return status;
    input->starts = starts;
    status = mm_session_camera_at(input->movie, &input->archive, input->scene_position, &input->starts,
                                   frame, input->source, &result->camera);
    if (status != MM_MOVIE_OK)
        return status;
    while (next_actor_start(&input->starts, &cursor, &slot))
        ++result->actor_count;
    if (result->actor_count)
    {
        bytes = (size_t)result->actor_count * sizeof(*result->actors);
        if (bytes / sizeof(*result->actors) != result->actor_count)
            return MM_MOVIE_MEMORY;
        result->actors = (MMMovieEvaluatedActor *)malloc(bytes);
        if (!result->actors)
            return MM_MOVIE_MEMORY;
        if (input->with_bodies)
        {
            bytes = (size_t)result->actor_count * sizeof(*result->bodies);
            if (bytes / sizeof(*result->bodies) != result->actor_count)
                return MM_MOVIE_MEMORY;
            result->bodies = (MMMovieEvaluatedBody **)calloc(1, bytes);
            if (!result->bodies)
                return MM_MOVIE_MEMORY;
        }
    }
    return MM_MOVIE_OK;
}

static MMU32 frame_actor_count(void *context)
{
    return ((const FrameInput *)context)->result->actor_count;
}

static int seek_frame_actor(void *context, MMU32 ordinal, MMI32 frame)
{
    FrameInput *input = (FrameInput *)context;
    MMU32 slot;
    if (!next_actor_start(&input->starts, &input->cursor, &slot))
        return MM_MOVIE_BAD_FILE;
    return evaluate_slot(input->movie, &input->archive, input->scene_position, slot, frame, input->source,
                          &input->result->actors[ordinal],
                          input->result->bodies ? &input->result->bodies[ordinal] : NULL);
}

static int seek_frame(const MMMovieSession *movie, MMU32 scene_slot, MMI32 frame, int with_bodies,
                       const MMMovieSource *source, MMMovieEvaluatedFrame **out)
{
    FrameInput input;
    MMMovieFrameServices services;
    int status;
    if (!movie || !out)
        return MM_MOVIE_BAD_FILE;
    memset(&input, 0, sizeof(input));
    input.movie = movie;
    status = mm_session_archive(movie, NULL, NULL, &input.archive);
    if (status != MM_MOVIE_OK)
        return status;
    input.scene_slot = scene_slot;
    input.source = source;
    input.with_bodies = with_bodies;
    input.result = (MMMovieEvaluatedFrame *)calloc(1, sizeof(*input.result));
    if (!input.result)
        return MM_MOVIE_MEMORY;
    services.context = &input;
    services.begin = begin_frame;
    services.actor_count = frame_actor_count;
    services.seek_actor = seek_frame_actor;
    services.finish = NULL;
    services.position = &input.result->frame;
    services.published = NULL;
    status = mm_movie_seek_frame(frame, &services);
    free(input.starts.records);
    if (status == MM_MOVIE_OK)
        *out = input.result;
    else
        mm_movie_frame_dispose(input.result);
    return status;
}

int mm_movie_session_seek(const MMMovieSession *movie, MMU32 scene_slot, MMI32 frame,
                          MMMovieSourceRead source, void *context, MMMovieEvaluatedFrame **out)
{
    MMMovieSource input;
    input.stream = source;
    input.graph = NULL;
    input.context = context;
    return seek_frame(movie, scene_slot, frame, 0, &input, out);
}

int mm_movie_session_seek_with_bodies(const MMMovieSession *movie, MMU32 scene_slot, MMI32 frame,
                                      MMMovieSourceRead source, void *context, MMMovieEvaluatedFrame **out)
{
    MMMovieSource input;
    input.stream = source;
    input.graph = NULL;
    input.context = context;
    return seek_frame(movie, scene_slot, frame, 1, &input, out);
}

int mm_movie_session_seek_graph(const MMMovieSession *movie, MMU32 scene_slot, MMI32 frame,
                                MMMovieSourceGraph source, void *context, MMMovieEvaluatedFrame **out)
{
    MMMovieSource input;
    input.stream = NULL;
    input.graph = source;
    input.context = context;
    return seek_frame(movie, scene_slot, frame, 1, &input, out);
}

void mm_movie_frame_dispose(MMMovieEvaluatedFrame *frame)
{
    MMU32 i;
    if (frame)
    {
        if (frame->bodies)
            for (i = 0; i < frame->actor_count; ++i)
                mm_movie_body_dispose(frame->bodies[i]);
        free(frame->bodies);
        free(frame->actors);
        free(frame);
    }
}
