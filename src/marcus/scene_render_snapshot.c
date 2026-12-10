#include "scene_render_snapshot.h"
#include "movie_stage.h"
#include "preview_mounts.h"
#include <SDL3/SDL_atomic.h>
#include <stdlib.h>

struct MarcusSceneRenderSnapshot
{
    SDL_AtomicInt references;
    MarcusFileLease *movie, *content, *request_file;
    MarcusPreviewMountSnapshot mounts;
};

MarcusSceneRenderSnapshot *marcus_scene_render_snapshot_create(const MarcusSceneRenderFiles *files,
    const MarcusWorkerScene *scene, const struct MMPreviewSession *session, const MMMovieSourceIds *ids,
    int geometry_only, int *status)
{
    MarcusSceneRenderSnapshot *snapshot = calloc(1, sizeof(*snapshot));
    MarcusWorkingFile request;
    MMVmmResult staged;
    *status = MARCUS_RENDER_SNAPSHOT_MEMORY;
    if (!snapshot)
        return NULL;
    SDL_SetAtomicInt(&snapshot->references, 1);
    staged = marcus_stage_open(MARCUS_WORKING_PREVIEW, files->temporary_parent, NULL, NULL, &request);
    if (staged != MM_VMM_OK)
    {
        if (staged != MM_VMM_NO_MEMORY)
            *status = MARCUS_RENDER_SNAPSHOT_WRITE;
        marcus_scene_render_snapshot_release(snapshot);
        return NULL;
    }
    snapshot->request_file = marcus_file_lease_take_work(request.work, request.path);
    snapshot->movie = marcus_file_lease_pin(files->movie);
    snapshot->content = marcus_file_lease_pin(files->content);
    if (snapshot->request_file &&
        marcus_preview_mounts_capture(&snapshot->mounts, session, ids, marcus_file_lease_pin, marcus_file_lease_release))
    {
        if (marcus_preview_scene_request_write(marcus_scene_render_request(snapshot), scene, &snapshot->mounts, geometry_only))
        {
            *status = MARCUS_RENDER_SNAPSHOT_OK;
            return snapshot;
        }
        *status = MARCUS_RENDER_SNAPSHOT_WRITE;
    }
    marcus_scene_render_snapshot_release(snapshot);
    return NULL;
}

MarcusSceneRenderSnapshot *marcus_scene_render_snapshot_pin(MarcusSceneRenderSnapshot *snapshot)
{
    if (snapshot)
        SDL_AtomicIncRef(&snapshot->references);
    return snapshot;
}

void marcus_scene_render_snapshot_release(MarcusSceneRenderSnapshot *snapshot)
{
    if (snapshot && SDL_AtomicDecRef(&snapshot->references))
    {
        marcus_file_lease_release(snapshot->request_file);
        marcus_preview_mounts_dispose(&snapshot->mounts);
        marcus_file_lease_release(snapshot->content);
        marcus_file_lease_release(snapshot->movie);
        free(snapshot);
    }
}

const char *marcus_scene_render_base(const MarcusSceneRenderSnapshot *snapshot)
{
    return snapshot->movie ? marcus_file_lease_movie_paths(snapshot->content)->path : "";
}

const char *marcus_scene_render_fonts(const MarcusSceneRenderSnapshot *snapshot)
{
    return marcus_file_lease_movie_paths(snapshot->movie)->font_directory;
}

const char *marcus_scene_render_request(const MarcusSceneRenderSnapshot *snapshot)
{
    return marcus_file_lease_path(snapshot->request_file);
}
