#ifndef KAUAI_MOVIE_ARCHIVE_HOST_H
#define KAUAI_MOVIE_ARCHIVE_HOST_H
#include "kauai_core.h"
#include "mm/movie_archive_edit.h"

inline size_t KauaiArchiveConvertText(void *, const void *input, size_t bytes, int encoding,
                                     void *output, size_t capacity)
{
    return CchTranslateRgb(const_cast<void *>(input), bytes, encoding, static_cast<achar *>(output), capacity);
}

inline MMMovieArchiveText KauaiMovieArchiveText()
{
    return {KauaiChunkOwnerTitleIO(), sizeof(achar), KauaiArchiveConvertText};
}

struct MovieArchiveHost
{
    explicit MovieArchiveHost(PChunkyFile file) : _binding{}
    {
        const auto titles = KauaiChunkOwnerTitleIO();
        mm_movie_archive_owner_init(&_binding, file->ReadOwner(), &titles);
    }

    explicit MovieArchiveHost(const MMResourceCache *cache) : _binding{}
    {
        const auto titles = KauaiChunkOwnerTitleIO();
        mm_movie_archive_cache_init(&_binding, cache, &titles);
    }
    ~MovieArchiveHost() { mm_movie_archive_file_clear(&_binding); }
    MovieArchiveHost(const MovieArchiveHost &) = delete;
    MovieArchiveHost &operator=(const MovieArchiveHost &) = delete;

    const MMArchiveWriter &Writer() const { return _binding.archive; }

    MMMovieArchiveEditor Editor()
    {
        return mm_movie_archive_file_editor(&_binding, sizeof(achar), KauaiArchiveConvertText);
    }

  private:
    MMMovieArchiveFile _binding;
};

#endif
