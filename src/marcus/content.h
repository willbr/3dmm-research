#ifndef MARCUS_CONTENT_H
#define MARCUS_CONTENT_H
#include "mm/content_vfs.hpp"
#include "mm/v3dmm.h"
#include <memory>
#include <string_view>
struct MarcusMovieFile;
struct MarcusFileLease;

class MarcusContent
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    MM::Content::Vfs files;
    MarcusContent(const std::string &input, const std::string &baseDirectory);
    MarcusContent(std::shared_ptr<MarcusMovieFile> input, const std::string &baseDirectory);
    MarcusContent(const MarcusFileLease *input, const std::string &baseDirectory);
    ~MarcusContent();
    MarcusFileLease *Selected() const noexcept;
    const MarcusFileLease *Archive() const noexcept;
    bool IsBundled() const noexcept;
    void PrepareSource(std::string_view name);
    bool HasEmbeddedDependencies() const;
    const MMVmmDependencyList &Dependencies() const;
};
#endif
