#include "timing_job.h"
#include "timing_worker.h"
#include "live_edits.h"
#include "content.h"
#include "mm/movie_source_ids.h"
#include <exception>
#include <stdexcept>
#include <utility>

struct MarcusTimingJob::Impl
{
    struct SceneOrder : MMMovieSceneOrder
    {
        SceneOrder() { mm_movie_scene_order_init(this, nullptr); }
        ~SceneOrder() { mm_movie_scene_order_dispose(this); }
    } order;
    std::shared_ptr<const MarcusMovieFile> movie;
    std::shared_ptr<const MarcusContent> content;
    std::shared_ptr<const MarcusLiveEdits> edits;
    std::shared_ptr<const MarcusEditedRanges> ranges;
    std::vector<std::shared_ptr<MarcusMovieFile>> sources;
    std::vector<std::string> paths;
    std::vector<MarcusTimingMount> mounts;
    MarcusTimingRequest request{};
    std::string resources, input, fonts;
    std::filesystem::path root, staging, candidate, requestFile;
    std::string output, requestPath;
    std::exception_ptr stageFailure;
    // Join before destroying the paths and movie lease borrowed by the worker.
    std::unique_ptr<MarcusTimingWorker, decltype(&marcus_timing_worker_close)> worker{nullptr, marcus_timing_worker_close};

    Impl(std::shared_ptr<const MarcusMovieFile> file, std::shared_ptr<const MarcusContent> content, std::string resources,
         const MM::Preview &preview, const MMMovieSourceIds &ids, const MMMovieSceneOrder &scenes,
         std::shared_ptr<const MarcusLiveEdits> edits, std::shared_ptr<const MarcusEditedRanges> ranges,
         int rate, int modifier)
        : movie(std::move(file)), content(std::move(content)), edits(std::move(edits)), ranges(std::move(ranges)),
          resources(std::move(resources)), input(movie ? this->content->movie.u8string() : std::string{}),
          fonts(movie ? movie->fontDirectory.u8string() : std::string{})
    {
        if (!mm_movie_scene_order_copy(&order, &scenes))
            throw std::bad_alloc();
        MMI32 id;
        std::string path;
        for (MMU32 i = 0; preview.ContentArchive(i, id, path); ++i)
        {
            void *lease;
            if (mm_movie_source_ids_find(&ids, id, &lease) && lease)
                sources.push_back(*static_cast<const std::shared_ptr<MarcusMovieFile> *>(lease));
            paths.push_back(path);
            mounts.push_back({id, nullptr});
        }
        for (std::size_t i = 0; i < mounts.size(); ++i)
            mounts[i].path = paths[i].c_str();
        request = {&order, this->ranges.get(), this->edits->scenes.get(), this->edits->members.get(),
                   this->edits->tracks.get(), this->edits->sounds.get(), this->edits->captions.get(),
                   mounts.data(), static_cast<MMU32>(mounts.size())};
        const MarcusTimingInput job{input.c_str(), this->resources.c_str(), fonts.c_str(), &request, rate, modifier};
        const MarcusTimingFiles files{this, Reserve, Discard};
        const char *failure;
        worker.reset(marcus_timing_worker_start(&job, &files, &failure));
        if (!worker)
        {
            if (failure) throw std::runtime_error(failure);
            throw std::bad_alloc();
        }
    }

    static MMMovieStageResult Reserve(void *p, const char *directory, const char *leaf, const char **output,
                                      const char **request)
    {
        auto &host = *static_cast<Impl *>(p);
        try
        {
            if (host.root.empty()) host.root = std::filesystem::temp_directory_path();
            auto staging = host.root / directory;
            auto candidate = staging / leaf;
            auto requestFile = staging / "request.bin";
            auto outputPath = candidate.u8string();
            auto requestPath = requestFile.u8string();
            if (!std::filesystem::create_directory(staging))
                return MM_MOVIE_STAGE_COLLISION;
            host.staging = std::move(staging);
            host.candidate = std::move(candidate);
            host.requestFile = std::move(requestFile);
            host.output = std::move(outputPath);
            host.requestPath = std::move(requestPath);
            *output = host.output.c_str();
            *request = host.requestPath.c_str();
            return MM_MOVIE_STAGE_OK;
        }
        catch (...)
        {
            host.stageFailure = std::current_exception();
            return MM_MOVIE_STAGE_ERROR;
        }
    }

    static void Discard(void *p)
    {
        const auto &host = *static_cast<const Impl *>(p);
        std::error_code ignored;
        std::filesystem::remove(host.requestFile, ignored);
        std::filesystem::remove(host.candidate, ignored);
        std::filesystem::remove(host.staging, ignored);
    }
};

MarcusTimingJob::MarcusTimingJob(std::shared_ptr<const MarcusMovieFile> movie, std::shared_ptr<const MarcusContent> content,
                                 std::string resources, const MM::Preview &preview, const MMMovieSourceIds &ids,
                                 const MMMovieSceneOrder &order, std::shared_ptr<const MarcusLiveEdits> edits,
                                 std::shared_ptr<const MarcusEditedRanges> ranges, int rate, int modifier)
    : impl(std::make_unique<Impl>(std::move(movie), std::move(content), std::move(resources), preview, ids, order,
                                  std::move(edits), std::move(ranges), rate, modifier))
{
}

MarcusTimingJob::~MarcusTimingJob() = default;

bool MarcusTimingJob::Take(std::unique_ptr<MarcusSoundTimeline> &timeline, std::string &error)
{
    MMMovieSoundSchedule *schedule;
    const char *failure;
    if (!marcus_timing_worker_take(impl->worker.get(), &schedule, &failure))
        return false;
    MarcusSoundTimeline::Schedule owner(schedule, mm_movie_sound_schedule_destroy);
    if (owner)
        timeline.reset(new MarcusSoundTimeline(std::move(owner)));
    else
        timeline.reset();
    error = failure ? failure : "";
    if (impl->stageFailure)
    {
        try { std::rethrow_exception(impl->stageFailure); }
        catch (const std::exception &exception) { error = exception.what(); }
        catch (...) { }
    }
    return true;
}
