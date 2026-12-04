#ifndef MARCUS_PREVIEW_MOUNTS_H
#define MARCUS_PREVIEW_MOUNTS_H

#include "movie_input.h"
#include "timing_request.h"
#include "mm/movie_source_ids.h"
#include "mm/preview.h"

/* Borrow the exact archives that the owner has mounted. Generated files need
 * their own leases when the owner reopens the movie during a helper job. */
class MarcusPreviewMounts
{
    std::vector<std::shared_ptr<MarcusMovieFile>> files;
    std::vector<std::string> paths;
    std::vector<MarcusTimingMount> mounts;

  public:
    void Capture(const MM::Preview &preview, const MMMovieSourceIds &ids)
    {
        MMI32 id;
        std::string path;
        for (MMU32 i = 0; preview.ContentArchive(i, id, path); ++i)
        {
            void *lease;
            if (mm_movie_source_ids_find(&ids, id, &lease) && lease)
                files.push_back(*static_cast<const std::shared_ptr<MarcusMovieFile> *>(lease));
            paths.push_back(path);
            mounts.push_back({id, nullptr});
        }
        for (std::size_t i = 0; i < mounts.size(); ++i)
            mounts[i].path = paths[i].c_str();
    }
    const MarcusTimingMount *Data() const { return mounts.data(); }
    MMU32 Count() const { return static_cast<MMU32>(mounts.size()); }
};

#endif
