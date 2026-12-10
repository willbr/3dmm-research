#include "timing_worker.h"
#include "movie_stage.h"
#include "preview_mounts.h"
#include "preview_process.h"
#include "timing_snapshot.h"
#include "mm/native_path.h"
#include <stdlib.h>

struct MarcusTimingWorker
{
    char *resources, *temporary_parent;
    int rate, modifier;
    MarcusFileLease *movie_file, *content_files;
    MarcusPreviewMountSnapshot mounts;
    MMMovieSceneOrder order;
    MarcusTimingRequest request;
    MarcusTimingJournals journals;
    MMMovieTimingRange *ranges;
    size_t count;
    MMMovieSoundSchedule *result;
    SDL_Thread *thread;
    SDL_AtomicInt cancelled, done;
    char *executable;
    const char *failure;
};

typedef struct TimingSnapshot
{
    SDL_IOStream *file;
    const MMMovieTimingRange *ranges;
    size_t remaining;
} TimingSnapshot;

static int snapshot_read(void *p, void *out, size_t bytes)
{
    TimingSnapshot *snapshot = p;
    if (bytes > snapshot->remaining || SDL_ReadIO(snapshot->file, out, bytes) != bytes)
        return 0;
    snapshot->remaining -= bytes;
    return 1;
}

static int snapshot_end(void *p)
{
    const TimingSnapshot *snapshot = p;
    unsigned char extra;
    return snapshot->remaining == 0 && SDL_ReadIO(snapshot->file, &extra, 1) == 0 &&
           SDL_GetIOStatus(snapshot->file) == SDL_IO_STATUS_EOF;
}

static int snapshot_range(void *p, size_t row, MMMovieTimingRange *out)
{
    *out = ((const TimingSnapshot *)p)->ranges[row];
    return 1;
}

static const char *read_output(MarcusTimingWorker *job, const char *path)
{
    TimingSnapshot snapshot;
    MMMovieSoundSnapshotInput input = {NULL, snapshot_read, snapshot_end, snapshot_range};
    Sint64 bytes;
    const char *failure = NULL;
    snapshot.file = SDL_IOFromFile(path, "rb");
    if (!snapshot.file)
        return "Cannot read movie timing output.";
    bytes = SDL_GetIOSize(snapshot.file);
    if (bytes < 0)
        failure = "Cannot read movie timing output.";
    else if (!bytes || bytes > MARCUS_TIMING_SNAPSHOT_LIMIT)
        failure = "Movie timing output exceeds its limit.";
    else
    {
        snapshot.ranges = job->ranges;
        snapshot.remaining = (size_t)bytes;
        input.context = &snapshot;
        if (!mm_movie_sound_schedule_read_snapshot(&input, job->count, &job->result))
            failure = "Invalid movie timing output.";
    }
    SDL_CloseIO(snapshot.file);
    return failure;
}

static const char *run_helper(MarcusTimingWorker *job, const char *request, const char *output)
{
    const char *args[10];
    char rate[32], modifier[32];
    SDL_Process *process;
    Uint64 start;
    int status = -1;
    const char *failure = NULL;
    SDL_snprintf(rate, sizeof(rate), "%d", job->rate);
    SDL_snprintf(modifier, sizeof(modifier), "%d", job->modifier);
    args[0] = job->executable;
    args[1] = job->movie_file ? marcus_file_lease_movie_paths(job->content_files)->path : "";
    args[2] = job->resources;
    args[3] = "--timing-snapshot";
    args[4] = request;
    args[5] = output;
    args[6] = rate;
    args[7] = modifier;
    args[8] = marcus_file_lease_movie_paths(job->movie_file)->font_directory;
    args[9] = NULL;
    process = marcus_preview_process_start(args, 0, 0);
    if (!process)
        return "Cannot launch marcus-preview for timing.";
    start = SDL_GetTicks();
    while (!SDL_WaitProcess(process, 0, &status))
    {
        if (SDL_GetAtomicInt(&job->cancelled) || SDL_GetTicks() - start >= 300000UL)
        {
            failure = "Movie timing cancelled or timed out.";
            break;
        }
        SDL_Delay(5);
    }
    marcus_preview_process_close(process);
    if (failure)
        return failure;
    return status ? "Movie timing analysis failed." : read_output(job, output);
}

static int SDLCALL timing_thread(void *p)
{
    MarcusTimingWorker *job = p;
    MarcusWorkingFile output;
    if (SDL_GetAtomicInt(&job->cancelled))
        job->failure = "Movie timing cancelled or timed out.";
    else if (!job->executable)
        job->failure = "Cannot locate the timing helper.";
    else if (marcus_stage_open(MARCUS_WORKING_TIMING, job->temporary_parent, NULL, NULL, &output) != MM_VMM_OK)
        job->failure = "Cannot reserve timing output.";
    else
    {
        MMVmmResult status;
        const char *request = mm_vmm_work_reserve_file(output.work, "request.bin", &status);
        if (!request)
            job->failure = "Cannot reserve timing output.";
        else if (!marcus_timing_request_write(request, &job->request))
            job->failure = "Cannot write movie timing request.";
        else if (SDL_GetAtomicInt(&job->cancelled))
            job->failure = "Movie timing cancelled or timed out.";
        else
            job->failure = run_helper(job, request, output.path);
        mm_vmm_work_close(output.work);
    }
    SDL_SetAtomicInt(&job->done, 1);
    return 0;
}

MarcusTimingWorker *marcus_timing_worker_start(const MarcusTimingInput *input, const MMMovieSceneOrder *base_order,
                                               const MarcusTimingJournals *journals,
                                               const struct MMPreviewSession *session, const MMMovieSourceIds *ids,
                                               const char **failure)
{
    MarcusTimingWorker *job;
    const MarcusSceneJournal *scenes = marcus_scene_owner_read(journals->scenes);
    MarcusWorkerScene view = {0};
    size_t count;
    MMU32 i;
    *failure = NULL;
    view.base_order = base_order;
    view.edited_order = &scenes->order;
    view.ranges = marcus_range_owner_read(journals->ranges);
    view.added = &scenes->definitions;
    view.members = marcus_membership_owner_read(journals->members);
    view.tracks = marcus_track_owner_read(journals->tracks);
    view.sounds = marcus_scene_archive_owner_read(journals->sounds);
    view.captions = marcus_scene_archive_owner_read(journals->captions);
    count = mm_movie_scene_order_view(view.edited_order, base_order)->count;
    if (!count || count > (size_t)-1 / sizeof(*job->ranges))
        return NULL;
    job = calloc(1, sizeof(*job));
    if (!job)
        return NULL;
    if (!mm_movie_scene_order_init(&job->order, NULL))
    {
        free(job);
        return NULL;
    }
    job->resources = mm_native_absolute_path_utf8(input->resources);
    if (!job->resources)
    {
        *failure = "Cannot resolve the movie timing resources path.";
        goto failed;
    }
    job->temporary_parent = input->temporary_parent ? mm_native_absolute_path_utf8(input->temporary_parent) :
                                                     mm_native_temp_directory_utf8();
    if (!job->temporary_parent)
    {
        *failure = "Cannot resolve the temporary movie directory.";
        goto failed;
    }
    if (!marcus_preview_mounts_capture(&job->mounts, session, ids, marcus_file_lease_pin, marcus_file_lease_release))
        goto failed;
    marcus_timing_request_init(&job->request, &view, &job->mounts);
    if (!mm_movie_scene_order_copy(&job->order, job->request.order))
        goto failed;
    job->journals = *journals;
    marcus_scene_owner_retain(journals->scenes);
    marcus_membership_owner_retain(journals->members);
    marcus_track_owner_retain(journals->tracks);
    marcus_range_owner_retain(journals->ranges);
    marcus_scene_archive_owner_retain(journals->sounds);
    marcus_scene_archive_owner_retain(journals->captions);
    job->request.order = &job->order;
    job->rate = input->rate;
    job->modifier = input->modifier;
    job->movie_file = marcus_file_lease_pin(input->movie_file);
    job->content_files = marcus_file_lease_pin(input->content_files);
    job->count = count;
    job->ranges = malloc(count * sizeof(*job->ranges));
    if (!job->ranges)
        goto failed;
    for (i = 0; i < count; ++i)
    {
        MMMovieSessionScene scene;
        if (!mm_movie_scene_order_at(job->request.order, job->request.ranges, i, &scene))
        {
            *failure = "Invalid scene order for movie timing.";
            goto failed;
        }
        job->ranges[i].chunk = scene.number;
        job->ranges[i].first = scene.first_frame;
        job->ranges[i].last = scene.last_frame;
    }
    job->executable = marcus_preview_executable();
    job->thread = SDL_CreateThread(timing_thread, "marcus-timing", job);
    if (!job->thread)
    {
        *failure = "Cannot start the movie timing worker.";
        goto failed;
    }
    return job;
failed:
    marcus_timing_worker_close(job);
    return NULL;
}

int marcus_timing_worker_take(MarcusTimingWorker *job, MMMovieSoundSchedule **out, const char **failure)
{
    if (!SDL_GetAtomicInt(&job->done))
        return 0;
    *out = job->result;
    job->result = NULL;
    *failure = job->failure;
    return 1;
}

void marcus_timing_worker_close(MarcusTimingWorker *job)
{
    if (!job)
        return;
    if (job->thread)
    {
        SDL_SetAtomicInt(&job->cancelled, 1);
        SDL_WaitThread(job->thread, NULL);
    }
    mm_movie_sound_schedule_destroy(job->result);
    SDL_free(job->executable);
    free(job->temporary_parent);
    free(job->resources);
    marcus_preview_mounts_dispose(&job->mounts);
    free(job->ranges);
    mm_movie_scene_order_dispose(&job->order);
    marcus_scene_owner_release(job->journals.scenes);
    marcus_membership_owner_release(job->journals.members);
    marcus_track_owner_release(job->journals.tracks);
    marcus_range_owner_release(job->journals.ranges);
    marcus_scene_archive_owner_release(job->journals.sounds);
    marcus_scene_archive_owner_release(job->journals.captions);
    marcus_file_lease_release(job->content_files);
    marcus_file_lease_release(job->movie_file);
    free(job);
}
