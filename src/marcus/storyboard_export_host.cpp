#include "storyboard.h"
#include "storyboard_export.h"
#include "archive_file.h"
#include <exception>
#include <random>
#include <stdexcept>

namespace
{
namespace fs = std::filesystem;

struct BoardExportHost
{
    const std::string &resources, &content;
    std::shared_ptr<MarcusMovieFile> rendered{};
    std::random_device random{};
    std::exception_ptr error{};

    static MMPrivateArchive *OpenBoard(void *context, const MarcusBoardWire *board, MMU32 *background) noexcept
    {
        auto &host = *static_cast<BoardExportHost *>(context);
        try
        {
            auto rendered = MarcusBoardContent(*board, host.resources, host.content);
            auto archive = MarcusOpenArchive(rendered.file->path, MM_PRIVATE_ARCHIVE_READ);
            if (!archive)
                throw std::runtime_error("Cannot open storyboard export staging file.");
            host.rendered = std::move(rendered.file);
            *background = rendered.background;
            return archive.release();
        }
        catch (...)
        {
            host.error = std::current_exception();
            return nullptr;
        }
    }

    static int RandomWords(void *context, MMU32 *first, MMU32 *second) noexcept
    {
        auto &host = *static_cast<BoardExportHost *>(context);
        try
        {
            *first = host.random();
            *second = host.random();
            return 1;
        }
        catch (...)
        {
            host.error = std::current_exception();
            return 0;
        }
    }
};
}

void MarcusWriteStoryboardBundle(const fs::path &innerPath, const MarcusBoardStore &boards,
    const std::string &resources, const std::string &content, const MMVmmDependencyList &dependencies,
    const std::vector<fs::path> &portableContent, const fs::path &candidate, const fs::path &destination)
{
    const auto inner = innerPath.u8string(), output = candidate.u8string(), target = destination.u8string();
    const auto temporary = fs::temp_directory_path().u8string();
    std::vector<std::string> names;
    names.reserve(portableContent.size());
    for (const auto &path : portableContent)
        names.push_back(path.u8string());
    std::vector<const char *> paths;
    paths.reserve(names.size());
    for (const auto &name : names)
        paths.push_back(name.c_str());

    BoardExportHost host{resources, content};
    MM::V3dmm::PublicationChecks publication;
    const auto hooks = publication.Hooks();
    const MarcusStoryboardExport request{inner.c_str(), output.c_str(), target.c_str(), temporary.c_str(),
        &boards, &dependencies, paths.data(), paths.size(), &hooks, &host,
        BoardExportHost::OpenBoard, BoardExportHost::RandomWords};
    MMVmmResult written;
    const auto error = marcus_storyboard_export(&request, &written);
    if (host.error)
        std::rethrow_exception(host.error);
    if (error)
        throw std::runtime_error(error);
    publication.Check(written);
}
