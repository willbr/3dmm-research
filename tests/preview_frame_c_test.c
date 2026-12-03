#include "asset_resources.h"
#include "body_renderer.h"
#include "brender.h"
#include "mm/background_preview.h"
#include "mm/preview_actor.h"
#include "mm/preview_frame.h"
#include "mm/preview_pick.h"
#include "mm/preview_session.h"
#include "model_renderer.h"
#include "texture_renderer.h"
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(test) do { \
    if (!(test)) { fprintf(stderr, "line %d: %s\n", __LINE__, #test); goto done; } \
} while (0)

typedef struct PreviewHost
{
    MMPreviewSession *session;
    MMPreviewSessionServices services;
    MMBRenderTextureHost textures;
} PreviewHost;

static int candidate_new(void *context, void **out)
{
    MMPreviewSession *session = malloc(sizeof(*session));
    (void)context;
    if (!session)
        return 0;
    if (!mm_preview_session_init(session, NULL))
    {
        free(session);
        return 0;
    }
    *out = session;
    return 1;
}

static MMPreviewSession *state(void *context, void *candidate)
{
    (void)context;
    return candidate;
}

static void publish(void *context, void **candidate)
{
    PreviewHost *host = context;
    MMPreviewSession *old = host->session;
    host->session = *candidate;
    *candidate = old;
}

static void candidate_release(void *context, void *candidate)
{
    PreviewHost *host = context;
    if (candidate)
    {
        mm_preview_session_dispose(candidate, &host->services);
        free(candidate);
    }
}

static void begin(void *context) { (void)context; }
static int healthy(void *context) { (void)context; return 1; }

static int report(void *context, int code, const MMChunkEntry *entry)
{
    (void)context;
    (void)entry;
    fprintf(stderr, "Preview session error %d\n", code);
    return 1;
}

static int open_archive(void *context, const char *path, size_t size, MMNativeArchiveInput *out)
{
    MMArchiveReaderOptions options = {0};
    (void)context;
    options.max_packed_bytes = 64UL << 20;
    return strlen(path) == size && mm_native_archive_preview_open_utf8(out, path, 0, 255, &options) == MM_ARCHIVE_READ_OK;
}

static int texture_allocate(void *context, MMI32 bytes, int clear, void **out)
{
    (void)context;
    *out = clear ? calloc(1, bytes ? (size_t)bytes : 1) : malloc(bytes ? (size_t)bytes : 1);
    return *out != NULL;
}

static void texture_free(void *context, void **storage)
{
    (void)context;
    free(*storage);
    *storage = NULL;
}

static void texture_diagnostic(void *context, int code)
{
    (void)context;
    fprintf(stderr, "Texture error %d\n", code);
}

static int read_shade(void *context, const MMReadStream *stream)
{
    PreviewHost *host = context;
    return mm_brender_material_shade_take(mm_texture_read_stream(stream, &host->textures.owner));
}

static int body_allocate(MMI32 bytes, void **out) { return texture_allocate(NULL, bytes, 1, out); }
static void body_free(void **storage) { texture_free(NULL, storage); }

static void release_actor(void *context, void *record)
{
    MMPreviewActor *actor = record;
    (void)context;
    mm_body_owner_release(actor->body);
    actor->body = NULL;
}

static const MMPreviewActor *actor_view(const void *record) { return record; }

static MMModelOwner *triangle(const MMModelOwnerHost *host, br_material *material)
{
    br_vertex vertices[3] = {0};
    br_face face = {0};
    BrVector3Set(&vertices[0].p, BR_SCALAR(-2), BR_SCALAR(-2), 0);
    BrVector3Set(&vertices[1].p, BR_SCALAR(2), BR_SCALAR(-2), 0);
    BrVector3Set(&vertices[2].p, 0, BR_SCALAR(2), 0);
    face.vertices[1] = 1;
    face.vertices[2] = 2;
    face.material = material;
    return mm_model_new(3, vertices, 1, &face, host);
}

int main(int argc, char **argv)
{
    PreviewHost host = {0};
    MMPreviewSessionServices *services = &host.services;
    MMResourceServices profile = {0};
    MMTextureServices texture = {0};
    MMBRenderBody body_renderer;
    MMBRenderBodyHost body_host = {NULL, MM_STORAGE_LIMIT, body_allocate, body_free, NULL, NULL, NULL};
    MMModelServices model_renderer = {0};
    MMModelOwnerHost model_host = {0};
    MMModelOwner *model = NULL;
    br_material *material = NULL;
    static const short parent = -1, set = 0;
    MMPartIndexView parents = {(const unsigned char *)&parent, 1}, sets = {(const unsigned char *)&set, 1};
    MMPreviewActor actor = {0};
    MMPreviewSession *session;
    MMPreviewOwnedFrame frame = {0};
    MMPreviewView view = {0};
    MMTag background_tag = {1, NULL, MM_BACKGROUND, 0};
    void *initial = NULL;
    MMI32 selected;
    float distance, saved_depth;
    unsigned char saved_rgba[4];
    const unsigned char *color;
    size_t center;
    int result = 1;

    if (argc != 3)
        return 2;
    mm_preview_frame_session_services(services);
    services->context = &host;
    services->begin = begin;
    services->healthy = healthy;
    services->report = report;
    services->candidate_new = candidate_new;
    services->state = state;
    services->publish = publish;
    services->candidate_release = candidate_release;
    services->open_archive = open_archive;
    services->shade_load = read_shade;
    services->actor_release = release_actor;
    texture.allocate = texture_allocate;
    texture.free_memory = texture_free;
    texture.diagnostic = texture_diagnostic;
    mm_brender_texture_host_init(&host.textures, &texture, NULL, NULL);
    CHECK(candidate_new(&host, &initial));
    host.session = initial;
    CHECK(mm_preview_session_open(host.session, argv[1], strlen(argv[1]), 0, 0, &profile, services) == MM_PREVIEW_SESSION_OK);
    session = host.session;
    CHECK(session->running && mm_brender_material_shade()->texture);
    CHECK(mm_preview_session_add(session, 1, argv[2], strlen(argv[2]), &profile, services) == MM_PREVIEW_SESSION_OK);

    view.width = 192;
    view.height = 144;
    view.zoom = 1;
    view.vertical_fov = 45;
    view.object = -1;
    view.authored = view.output_resolution = view.depth = 1;
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 1, NULL) == MM_PREVIEW_NOT_READY);
    CHECK(!frame.image.rgba && !frame.image.depth && !frame.indices);
    session->live.status.ready = session->live.status.scene = 1;
    CHECK(mm_preview_frame_background(session, &background_tag, 0) == MM_PREVIEW_LIVE_OK);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 1, NULL) == MM_PREVIEW_OK);
    center = (view.height / 2) * view.width + view.width / 2;
    CHECK(frame.image.projection.valid && frame.image.scene_camera.valid && frame.indices && frame.image.depth);
    color = mm_background_preview_palette(session->live.assets.background) + 4 * frame.indices[center];
    CHECK(frame.image.rgba[4 * center] == color[2] && frame.image.rgba[4 * center + 1] == color[1] &&
          frame.image.rgba[4 * center + 2] == color[0] && frame.image.rgba[4 * center + 3] == 255);
    CHECK(mm_preview_frame_pick(session, &frame.image.projection, 1, 1, view.width, view.height,
                                view.width / 2, view.height / 2, &selected, &distance, NULL, NULL) == MM_PREVIEW_PICK_OK);
    CHECK(selected == -1);

    mm_brender_body_init(&body_renderer, &body_host);
    mm_brender_model_services(&model_renderer);
    model_host.renderer = &model_renderer;
    material = BrMaterialAllocate(NULL);
    CHECK(material);
    material->flags = BR_MATF_TWO_SIDED;
    material->index_base = 192;
    BrMaterialAdd(material);
    model = triangle(&model_host, material);
    CHECK(model);
    actor.body = mm_brender_body_create(&body_renderer, &parents, &sets);
    CHECK(actor.body);
    mm_body_set_model(actor.body, 0, model, &body_renderer.edit.runtime);
    actor.state.onStage = 1;
    session->live.actor_view = actor_view;
    CHECK(mm_preview_live_adopt(&session->live, &actor) == MM_PREVIEW_LIVE_OK);

    view.authored = 0;
    view.free_camera = 1;
    view.position[2] = 12;
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(frame.image.depth && frame.image.depth[center] > 0 && frame.image.depth[center] < FLT_MAX);
    saved_depth = frame.image.depth[center];
    memcpy(saved_rgba, frame.image.rgba + 4 * center, sizeof(saved_rgba));
    CHECK(mm_preview_frame_pick(session, &frame.image.projection, 0, 1, view.width, view.height,
                                view.width / 2, view.height / 2, &selected, &distance, NULL, NULL) == MM_PREVIEW_PICK_OK);
    CHECK(selected == 0 && distance > 0 && distance < FLT_MAX);
    CHECK(mm_preview_frame_pick(session, &frame.image.projection, 0, 1, view.width, view.height,
                                -1, 0, &selected, &distance, NULL, NULL) == MM_PREVIEW_PICK_OK && selected == -1);
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(frame.image.depth[center] == saved_depth && !memcmp(frame.image.rgba + center * 4, saved_rgba, 4));
    view.free_camera = 0;
    view.stable_orbit = 1;
    view.object = 0;
    CHECK(mm_preview_frame_render_owned(session, &view, &frame, 0, NULL) == MM_PREVIEW_OK);
    CHECK(session->orbit.framed && session->orbit.object == 0 && session->orbit.radius > 0);
    result = 0;
done:
    mm_preview_owned_frame_clear(&frame);
    if (host.session)
    {
        MMPreviewLiveServices live = {0};
        live.actor_release = release_actor;
        mm_preview_session_clear(host.session, 0, &live);
        release_actor(NULL, &actor);
        mm_model_owner_release(model);
        if (material)
        {
            BrMaterialRemove(material);
            BrMaterialFree(material);
        }
        candidate_release(&host, host.session);
    }
    if (!result && mm_brender_material_shade()->texture)
        return 1;
    if (!result)
        puts("C89 Preview session opened retail resources, rendered a frame and picked its live actor.");
    return result;
}
