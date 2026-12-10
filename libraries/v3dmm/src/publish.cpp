// Licensed under the MIT License.
#include "mm/v3dmm.h"
#include "mm/native_files.h"
#include "mm/native_movie_publish.h"
#include "mm/vmm_file.h"
#include <exception>
#include <stdexcept>

namespace MM::V3dmm
{
namespace
{
namespace fs = std::filesystem;
struct SaveStage
{
    const std::function<void(const fs::path &)> &write;
    std::exception_ptr error;

    static int Write(void *state, const char *candidate, const char *) noexcept
    {
        auto &stage = *static_cast<SaveStage *>(state);
        try { stage.write(fs::u8path(candidate)); return 1; }
        catch (...) { stage.error = std::current_exception(); return 0; }
    }
};
} // namespace

void Publish(const std::filesystem::path &candidate, const std::filesystem::path &destination)
{
    if (fs::weakly_canonical(candidate.parent_path()) != fs::weakly_canonical(destination.parent_path()))
        throw std::runtime_error("V3dmm publication must stay on the same filesystem");
    if (!mm_native_path_replace_utf8(candidate.u8string().c_str(), destination.u8string().c_str()))
        throw std::runtime_error("Cannot publish v3dmm file");
}

void SaveAtomically(const std::filesystem::path &destination,
                    const std::function<void(const std::filesystem::path &)> &write)
{
    SaveStage stage{write, {}};
    const auto path = fs::absolute(destination).u8string();
    const auto result = mm_native_movie_publish_utf8(path.c_str(), &stage, SaveStage::Write);
    if (stage.error) std::rethrow_exception(stage.error);
    if (result == MM_MOVIE_PUBLISH_REPLACE_FAILED)
        throw std::runtime_error("Cannot publish v3dmm file");
    if (result != MM_MOVIE_PUBLISH_OK)
        throw std::runtime_error("Cannot reserve movie save staging");
}

void PublishBundle(const fs::path &movie, const MMVmmDependencyList &dependencies, const fs::path &destination)
{
    PublicationChecks checks;
    const auto hooks = checks.Hooks();
    MMVmmResult written;
    const auto status = mm_vmm_publish_movie(fs::absolute(movie).u8string().c_str(),
        fs::absolute(destination).u8string().c_str(), &dependencies, nullptr, &hooks, &written);
    checks.CheckPublished(status, written);
}

void PublicationChecks::CheckPublished(MMMoviePublishResult status, MMVmmResult written) const
{
    Check(written);
    if (status == MM_MOVIE_PUBLISH_REPLACE_FAILED)
        throw std::runtime_error("Cannot publish v3dmm file");
    if (status != MM_MOVIE_PUBLISH_OK)
        throw std::runtime_error("Cannot reserve movie save staging");
}
} // namespace MM::V3dmm
