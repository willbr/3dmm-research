#include "movie_browser_host.h"
#include <SDL3/SDL.h>
#include <string.h>

enum { BROWSER_LISTING, BROWSER_MEDIA, BROWSER_JOBS };

typedef struct BrowserJob
{
    int kind;
    SDL_AtomicInt cancelled;
    union
    {
        MarcusBrowserListingRequest listing;
        MarcusBrowserMediaRequest media;
    } request;
} BrowserJob;

typedef struct BrowserJobSlot
{
    BrowserJob *pending;
    void *ready;
    int failed;
} BrowserJobSlot;

struct MarcusBrowserWorker
{
    SDL_Mutex *mutex;
    SDL_Condition *wake;
    SDL_Thread *thread;
    int closing;
    BrowserJobSlot jobs[BROWSER_JOBS];
    BrowserJob *active;
};

int marcus_browser_compare_ascii(const char *a, const char *b)
{
    int difference;
    do
    {
        difference = SDL_tolower((unsigned char)*a) - SDL_tolower((unsigned char)*b);
        if (difference || !*a) return difference;
        ++a;
        ++b;
    } while (1);
}

int marcus_browser_format(const char *path)
{
    const char *base, *separator, *extension;
    separator = strrchr(path, '/');
    base = separator ? separator + 1 : path;
#ifdef _WIN32
    separator = strrchr(base, '\\');
    if (separator) base = separator + 1;
    if (base == path && base[0] && base[1] == ':') base += 2;
#endif
    extension = strrchr(base, '.');
    if (!extension || extension == base) return MARCUS_BROWSER_OTHER;
    if (!marcus_browser_compare_ascii(extension, ".3mm")) return MARCUS_BROWSER_3MM;
    if (!marcus_browser_compare_ascii(extension, ".vmm")) return MARCUS_BROWSER_VMM;
    if (!marcus_browser_compare_ascii(extension, ".zip")) return MARCUS_BROWSER_ZIP;
    return MARCUS_BROWSER_OTHER;
}

static void destroy_job(BrowserJob *job)
{
    if (!job)
        return;
    if (job->kind == BROWSER_LISTING)
    {
        MarcusBrowserListingRequest *listing = &job->request.listing;
        int i;
        for (i = 0; i < listing->count; ++i)
        {
            SDL_free(listing->recents[i].path);
            SDL_free(listing->recents[i].member);
        }
        SDL_free(listing->recents);
        SDL_free(listing->path);
    }
    else
    {
        MarcusBrowserMediaRequest *media = &job->request.media;
        SDL_free(media->path);
        SDL_free(media->member);
        SDL_free(media->resources);
        SDL_free(media->content);
    }
    SDL_free(job);
}

static void destroy_result(int kind, void *result)
{
    if (!result)
        return;
    if (kind == BROWSER_LISTING) marcus_browser_listing_destroy(result);
    else marcus_browser_result_destroy(result);
}

static int copy_recents(MarcusBrowserListingRequest *listing, const MarcusBrowserRecent *recents, int count)
{
    int i;
    if (!count)
        return 1;
    if ((size_t)count > (size_t)-1 / sizeof(*recents))
        return 0;
    listing->recents = SDL_calloc((size_t)count, sizeof(*recents));
    if (!listing->recents)
        return 0;
    listing->count = count;
    for (i = 0; i < count; ++i)
    {
        listing->recents[i].path = SDL_strdup(recents[i].path);
        listing->recents[i].member = SDL_strdup(recents[i].member);
        if (!listing->recents[i].path || !listing->recents[i].member)
            return 0;
    }
    return 1;
}

static int cancelled(void *p)
{
    BrowserJob *job = p;
    return SDL_GetAtomicInt(&job->cancelled);
}

/* Hold the mutex while changing a slot and marking any active job stale. */
static void cancel_slot(MarcusBrowserWorker *worker, int kind)
{
    BrowserJobSlot *slot = &worker->jobs[kind];
    if (worker->active && worker->active->kind == kind)
        SDL_SetAtomicInt(&worker->active->cancelled, 1);
    destroy_job(slot->pending);
    destroy_result(kind, slot->ready);
    memset(slot, 0, sizeof(*slot));
}

static void submit(MarcusBrowserWorker *worker, BrowserJob *job)
{
    SDL_LockMutex(worker->mutex);
    if (job->kind == BROWSER_LISTING)
        cancel_slot(worker, BROWSER_LISTING);
    cancel_slot(worker, BROWSER_MEDIA);
    worker->jobs[job->kind].pending = job;
    SDL_SignalCondition(worker->wake);
    SDL_UnlockMutex(worker->mutex);
}

static int SDLCALL browser_thread(void *p)
{
    MarcusBrowserWorker *worker = p;
    for (;;)
    {
        BrowserJobSlot *slot;
        BrowserJob *job;
        void *result;
        int kind;
        SDL_LockMutex(worker->mutex);
        while (!worker->closing && !worker->jobs[BROWSER_LISTING].pending && !worker->jobs[BROWSER_MEDIA].pending)
            SDL_WaitCondition(worker->wake, worker->mutex);
        if (worker->closing)
        {
            SDL_UnlockMutex(worker->mutex);
            break;
        }
        kind = worker->jobs[BROWSER_LISTING].pending ? BROWSER_LISTING : BROWSER_MEDIA;
        slot = &worker->jobs[kind];
        worker->active = job = slot->pending;
        slot->pending = NULL;
        SDL_UnlockMutex(worker->mutex);

        if (cancelled(job))
            result = NULL;
        else if (kind == BROWSER_LISTING)
            result = marcus_browser_read_listing(&job->request.listing, job, cancelled);
        else
            result = marcus_browser_prepare_media(&job->request.media, job, cancelled);

        SDL_LockMutex(worker->mutex);
        if (!cancelled(job))
        {
            slot->ready = result;
            slot->failed = result == NULL;
            result = NULL;
        }
        worker->active = NULL;
        SDL_UnlockMutex(worker->mutex);
        destroy_result(kind, result);
        destroy_job(job);
    }
    return 0;
}

MarcusBrowserWorker *marcus_browser_worker_create(void)
{
    MarcusBrowserWorker *worker = SDL_calloc(1, sizeof(*worker));
    if (worker)
    {
        worker->mutex = SDL_CreateMutex();
        worker->wake = SDL_CreateCondition();
        if (worker->mutex && worker->wake)
            worker->thread = SDL_CreateThread(browser_thread, "marcus-movie-browser", worker);
        if (worker->thread)
            return worker;
        marcus_browser_worker_destroy(worker);
    }
    SDL_SetError("Cannot start the movie browser worker.");
    return NULL;
}

void marcus_browser_worker_destroy(MarcusBrowserWorker *worker)
{
    if (!worker)
        return;
    if (worker->thread)
    {
        SDL_LockMutex(worker->mutex);
        worker->closing = 1;
        cancel_slot(worker, BROWSER_LISTING);
        cancel_slot(worker, BROWSER_MEDIA);
        SDL_SignalCondition(worker->wake);
        SDL_UnlockMutex(worker->mutex);
        SDL_WaitThread(worker->thread, NULL);
    }
    if (worker->wake) SDL_DestroyCondition(worker->wake);
    if (worker->mutex) SDL_DestroyMutex(worker->mutex);
    SDL_free(worker);
}

int marcus_browser_worker_list(MarcusBrowserWorker *worker, const char *path, const MarcusBrowserRecent *recents, int count)
{
    BrowserJob *job;
    if (!worker || !path || (!*path && (count < 0 || (count > 0 && !recents))))
        return SDL_SetError("Cannot request the movie listing.");
    job = SDL_calloc(1, sizeof(*job));
    if (job)
    {
        MarcusBrowserListingRequest *listing = &job->request.listing;
        job->kind = BROWSER_LISTING;
        listing->path = SDL_strdup(path);
        if (listing->path && (*path || copy_recents(listing, recents, count)))
        {
            submit(worker, job);
            return 1;
        }
        destroy_job(job);
    }
    return SDL_SetError("Cannot request the movie listing.");
}

int marcus_browser_worker_prepare(MarcusBrowserWorker *worker, const MarcusBrowserFile *file, int row, int operation,
                                  const char *resources, const char *content)
{
    BrowserJob *job;
    if (!worker || !file || !file->path || !file->member || !resources || !content)
        return SDL_SetError("Cannot queue movie preparation.");
    job = SDL_calloc(1, sizeof(*job));
    if (job)
    {
        MarcusBrowserMediaRequest *media = &job->request.media;
        job->kind = BROWSER_MEDIA;
        media->path = SDL_strdup(file->path);
        media->member = SDL_strdup(file->member);
        media->resources = SDL_strdup(resources);
        media->content = SDL_strdup(content);
        media->row = row;
        media->operation = operation;
        media->entry = file->entry;
        if (media->path && media->member && media->resources && media->content)
        {
            submit(worker, job);
            return 1;
        }
        destroy_job(job);
    }
    return SDL_SetError("Cannot queue movie preparation.");
}

void marcus_browser_worker_cancel(MarcusBrowserWorker *worker, int listing)
{
    SDL_LockMutex(worker->mutex);
    if (listing) cancel_slot(worker, BROWSER_LISTING);
    cancel_slot(worker, BROWSER_MEDIA);
    SDL_UnlockMutex(worker->mutex);
}

static int take_result(MarcusBrowserWorker *worker, int kind, void **result)
{
    BrowserJobSlot *slot = &worker->jobs[kind];
    int failed;
    SDL_LockMutex(worker->mutex);
    *result = slot->ready;
    failed = slot->failed;
    slot->ready = NULL;
    slot->failed = 0;
    SDL_UnlockMutex(worker->mutex);
    if (failed)
    {
        SDL_SetError(kind == BROWSER_LISTING ? "Cannot read the movie listing." : "Cannot prepare the movie.");
        return -1;
    }
    return *result != NULL;
}

int marcus_browser_worker_take_listing(MarcusBrowserWorker *worker, MarcusBrowserListing **listing)
{
    void *result;
    const int status = take_result(worker, BROWSER_LISTING, &result);
    *listing = result;
    return status;
}

int marcus_browser_worker_take_result(MarcusBrowserWorker *worker, MarcusBrowserResult **media)
{
    void *result;
    const int status = take_result(worker, BROWSER_MEDIA, &result);
    *media = result;
    return status;
}
