#include "mm/content_vfs.hpp"
#include "mm/file_identity.hpp"
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace MM::Content
{
namespace
{
void *OpenFile(void *, const char *location)
{
    try
    {
        auto stream = std::make_unique<std::ifstream>(std::filesystem::u8path(location), std::ios::binary);
        return *stream ? stream.release() : nullptr;
    }
    catch (...)
    {
        return nullptr;
    }
}
std::size_t ReadAt(void *, void *handle, MMVfsPosition position, void *buffer, std::size_t capacity)
{
    auto &stream = *static_cast<std::ifstream *>(handle);
    const auto offset = (std::uint64_t(position.high) << 32) | position.low;
    if (offset > std::uint64_t(std::numeric_limits<std::streamoff>::max()))
        return 0;
    if (capacity > std::uint64_t(std::numeric_limits<std::streamsize>::max()))
        capacity = std::size_t(std::numeric_limits<std::streamsize>::max());
    stream.clear();
    stream.seekg(std::streamoff(offset));
    stream.read(static_cast<char *>(buffer), std::streamsize(capacity));
    return std::size_t(stream.gcount());
}
void CloseFile(void *, void *handle)
{
    delete static_cast<std::ifstream *>(handle);
}
void Mount(MMVfs *vfs, const std::string &source, const std::vector<File> &files, bool replace)
{
    std::vector<std::string> locations;
    std::vector<MMVfsMount> mounts;
    locations.reserve(files.size());
    mounts.reserve(files.size());
    for (const auto &file : files)
    {
        if (file.name.find('\0') != std::string::npos || file.physical.empty())
            throw std::runtime_error("Invalid mounted content file: " + file.name);
        locations.push_back(std::filesystem::absolute(file.physical).lexically_normal().u8string());
        mounts.push_back({file.name.c_str(), locations.back().c_str()});
    }
    const auto error = mm_vfs_mount(vfs, source.c_str(), mounts.data(), mounts.size(), replace);
    if (error != MM_VFS_OK)
        throw std::runtime_error(std::string(mm_vfs_error(error)) + " in " + source);
}

struct RetailDirectory
{
    Vfs &files;
    const std::filesystem::path &root;
    std::optional<std::filesystem::directory_iterator> cursor;
    std::string name;
    std::exception_ptr error;

    template<class Effect> static int Run(void *context, Effect effect)
    {
        auto &host = *static_cast<RetailDirectory *>(context);
        try { return effect(host); }
        catch (...) { host.error = std::current_exception(); return -1; }
    }
};
} // namespace
std::string SourceKey(const std::string &title, const std::string &folder)
{
    std::vector<char> output(title.size() + folder.size() + 32);
    return mm_vfs_source_key(title.c_str(), folder.c_str(), output.data(), output.size())
               ? std::string(output.data())
               : std::string();
}
Vfs::Vfs()
{
    const MMVfsProvider provider{nullptr, OpenFile, ReadAt, CloseFile};
    vfs = mm_vfs_create(&provider);
    if (!vfs)
        throw std::bad_alloc();
}
Vfs::~Vfs()
{
    mm_vfs_destroy(vfs);
}
Vfs::Vfs(Vfs &&other) noexcept : vfs(std::exchange(other.vfs, nullptr))
{
}
Vfs &Vfs::operator=(Vfs &&other) noexcept
{
    if (this != &other)
    {
        mm_vfs_destroy(vfs);
        vfs = std::exchange(other.vfs, nullptr);
    }
    return *this;
}
void Vfs::Mount(const std::string &source, const std::vector<File> &files)
{
    Content::Mount(vfs, source, files, false);
}
void Vfs::Replace(const std::string &source, const std::vector<File> &files)
{
    Content::Mount(vfs, source, files, true);
}
void ThrowDirectoryError(MMNativeScanOperation operation, const char *path, int error)
{
    const auto nativePath = std::filesystem::u8path(path);
    if (operation == MM_NATIVE_SCAN_STATUS || operation == MM_NATIVE_SCAN_ENTRY)
        throw FileStatusError(nativePath, error);
    throw std::filesystem::filesystem_error("directory_iterator", nativePath, NativeFileError(error));
}

int ReadDirectory(const char *directory, MMVfsVisit *visit, void *context)
{
    std::exception_ptr failure;
    const auto result = mm_vfs_read_directory_utf8(directory, visit, context,
        [](void *context, MMNativeScanOperation operation, const char *path, int error) {
            try { ThrowDirectoryError(operation, path, error); }
            catch (...) { *static_cast<std::exception_ptr *>(context) = std::current_exception(); }
        }, &failure);
    if (failure) std::rethrow_exception(failure);
    if (result == MM_VFS_MEMORY) throw std::bad_alloc();
    return result;
}
void Vfs::MountDirectory(const std::string &source, const std::filesystem::path &directory)
{
    std::exception_ptr failure;
    const auto read = [](void *p, const char *path, MMVfsVisit *visit, void *context) noexcept -> int {
        try { return ReadDirectory(path, visit, context); }
        catch (...) { *static_cast<std::exception_ptr *>(p) = std::current_exception(); return MM_VFS_IO; }
    };
    const auto path = directory.u8string();
    const auto status = mm_vfs_mount_directory(vfs, source.c_str(), path.c_str(), read, &failure);
    if (failure) std::rethrow_exception(failure);
    if (status != MM_VFS_OK) throw std::runtime_error(std::string(mm_vfs_error(status)) + " in " + source);
}
void Vfs::MountRetail(const std::filesystem::path &directory, MMStockRetailLayout layout)
{
    RetailDirectory state{*this, directory, {}, {}, {}};
    const MMStockRetailMount host{&state,
        [](void *p) {
            return RetailDirectory::Run(p, [](auto &h) {
                return !h.root.empty() && std::filesystem::is_directory(h.root);
            });
        },
        [](void *p, const char *name) {
            return RetailDirectory::Run(p, [&](auto &h) { return std::filesystem::exists(h.root / name); });
        },
        [](void *p, const char **name) {
            return RetailDirectory::Run(p, [&](auto &h) {
                if (h.cursor)
                    ++*h.cursor;
                else
                    h.cursor.emplace(h.root);
                auto &entry = *h.cursor;
                const std::filesystem::directory_iterator end;
                for (; entry != end; ++entry)
                    if (entry->is_directory())
                    {
                        h.name = entry->path().filename().u8string();
                        *name = h.name.c_str();
                        return 1;
                    }
                return 0;
            });
        },
        [](void *p, const char *child, const char *source) {
            return RetailDirectory::Run(p, [&](auto &h) {
                h.files.MountDirectory(source, child ? (*h.cursor)->path() : h.root);
                return !child || h.files.Mounted(source);
            });
        }};
    if (!mm_stock_mount_retail(layout, &host))
        std::rethrow_exception(state.error);
}
bool Vfs::Mounted(const std::string &source) const
{
    return mm_vfs_mounted(vfs, source.c_str()) != 0;
}
std::vector<File> Vfs::Entries(const std::string &source) const
{
    std::vector<File> result;
    MMVfsMount file;
    std::size_t cursor = 0;
    while (mm_vfs_next(vfs, source.c_str(), &cursor, &file))
        result.push_back({file.name, std::filesystem::u8path(file.location)});
    return result;
}
std::vector<std::filesystem::path> Vfs::Files(const std::string &source, const std::string &extension) const
{
    std::vector<std::filesystem::path> result;
    MMVfsMount file;
    std::size_t cursor = 0;
    while (mm_vfs_next_extension(vfs, source.c_str(), extension.c_str(), &cursor, &file))
        result.push_back(std::filesystem::u8path(file.location));
    return result;
}
std::filesystem::path Vfs::Resolve(const std::string &source, const std::string &name) const
{
    const auto location = mm_vfs_resolve(vfs, source.c_str(), name.c_str());
    if (!location)
        throw std::runtime_error("Content file is not mounted: " + source + "/" + name);
    return std::filesystem::u8path(location);
}
std::ifstream Vfs::Open(const std::string &source, const std::string &name) const
{
    std::ifstream stream(Resolve(source, name), std::ios::binary);
    if (!stream)
        throw std::runtime_error("Cannot open mounted content: " + source + "/" + name);
    return stream;
}
} // namespace MM::Content
