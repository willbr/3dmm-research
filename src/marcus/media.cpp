#include "media_installer.h"
#include "media_pack.h"
#include "media_prepare.h"
#include "iso_cache.h"
#include "studio_packs.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include <SDL3/SDL.h>
#include <array>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>

namespace
{
namespace fs = std::filesystem;

void Require(bool ok, const char *message)
{
    if (!ok)
        throw std::runtime_error(message);
}

std::error_code NativeError(int code)
{
#ifdef _WIN32
    return {code, std::system_category()};
#else
    return {code, std::generic_category()};
#endif
}

#ifdef _WIN32
constexpr auto fileClock = MARCUS_MEDIA_WINDOWS_FILETIME;
#elif defined(__GLIBCXX__)
constexpr auto fileClock = MARCUS_MEDIA_GNU_NANOSECONDS;
#else
constexpr auto fileClock = MARCUS_MEDIA_UNIX_NANOSECONDS;
#endif

fs::filesystem_error MetadataError(const fs::path &path, bool size, int error)
{
#if defined(__GLIBCXX__) && !defined(_WIN32)
    const auto operation = size ? "cannot get file size" : "cannot get file time";
#else
    const auto operation = size ? "file_size" : "last_write_time";
#endif
    return fs::filesystem_error(operation, path, NativeError(error));
}

template<class Host, class Operation> int Attempt(void *context, int error, Operation operation)
{
    auto &host = *static_cast<Host *>(context);
    try { return operation(host); }
    catch (...)
    {
        if (!host.failure)
            host.failure = std::current_exception();
        return error;
    }
}

void ExtractInstaller(const fs::path &archive, const char *memberName, const fs::path &installer)
{
    MMWide bytes;
    const auto error = mm_native_path_file_size_utf8(archive.u8string().c_str(), &bytes);
    if (error)
        throw MetadataError(archive, true, error);
    const MMZipSize size{bytes.low, static_cast<MMU32>(bytes.high)};
    switch (marcus_extract_installer_file(archive.c_str(), size, memberName, installer.c_str()))
    {
    case MARCUS_INSTALLER_OK:
        return;
    case MARCUS_INSTALLER_SIZE:
        throw std::runtime_error("The expansion ZIP is too large or empty");
    case MARCUS_INSTALLER_MEMORY:
        throw std::bad_alloc();
    case MARCUS_INSTALLER_READ:
        throw std::runtime_error("Cannot read the expansion ZIP");
    case MARCUS_INSTALLER_ZIP:
        throw std::runtime_error("Cannot open the expansion ZIP");
    case MARCUS_INSTALLER_MEMBER:
        throw std::runtime_error("The expansion ZIP is missing a valid installer payload");
    case MARCUS_INSTALLER_EXTRACT:
        throw std::runtime_error("Cannot read the installer payload from the expansion ZIP");
    case MARCUS_INSTALLER_FINISH:
        throw std::runtime_error("Cannot write the private installer payload");
    }
}

void ExtractCommunity(const MMStockExpansionDefinition &pack, const fs::path &archive, const char *memberName,
                      const fs::path &staging, const fs::path &output)
{
    const auto installer = staging / "installer.exe";
    ExtractInstaller(archive, memberName, installer);
    const auto input = installer.u8string(), destination = output.u8string();
    switch (marcus_launch_community_installer(&pack, input.c_str(), destination.c_str()))
    {
    case MARCUS_INSTALLER_COMMAND_OK:
        return;
    case MARCUS_INSTALLER_COMMAND_MEMORY:
        throw std::bad_alloc();
    case MARCUS_INSTALLER_COMMAND_UNAVAILABLE:
        throw std::runtime_error("Install 7-Zip to read the " + std::string(pack.label) + " ZIP");
    case MARCUS_INSTALLER_COMMAND_FAILED:
        throw std::runtime_error("7-Zip could not read the " + std::string(pack.label) + " installer");
    }
}

template<class Prepare> struct PackHost
{
    const Prepare &prepare;
    std::exception_ptr failure{};

    static void ScanError(void *context, const char *directory, MMNativeScanOperation operation, const char *leaf,
                          int code)
    {
        static const char *const operations[] = {
            "symlink_status", "directory_iterator::directory_iterator", "directory_iterator::operator++",
            "symlink_status", "encode filename"
        };
        Attempt<PackHost>(context, 0, [&](PackHost &) -> int {
            auto path = fs::u8path(directory);
            if (leaf)
                path /= fs::u8path(leaf);
            throw fs::filesystem_error(operations[operation], path, NativeError(code));
        });
    }

    static int Populate(void *context, const char *stage, const char *output)
    {
        return Attempt<PackHost>(context, 0, [&](PackHost &host) {
            host.prepare(fs::u8path(stage), fs::u8path(output));
            return 1;
        });
    }

    static void PathError(void *context, MarcusMediaPackPathOperation operation, const char *path, int code)
    {
#ifdef _WIN32
        static const char *const operations[] = {"canonical", "create_directory", "exists"};
#else
        static const char *const operations[] = {"canonical", "create_directory", "status"};
#endif
        Attempt<PackHost>(context, 0, [&](PackHost &) -> int {
            throw fs::filesystem_error(operations[operation], fs::u8path(path), NativeError(code));
        });
    }

};

template<class Prepare> void PreparePack(const MMStockExpansionDefinition &pack, const fs::path &root, const Prepare &prepare)
{
    using Native = PackHost<Prepare>;
    Native host{prepare};
    const auto cacheParent = root.u8string();
    const auto target = (root / pack.source_title).u8string();
    const MarcusMediaPackFiles services{&host, Native::ScanError, [](const char *a, const char *b) {
                                           return int(SDL_strcasecmp(a, b) == 0);
                                       }, Native::Populate, SDL_Delay, Native::PathError};
    int publishError = 0;
    switch (marcus_prepare_media_pack_files(&pack, cacheParent.c_str(), target.c_str(), &services, &publishError))
    {
    case MARCUS_MEDIA_PACK_OK:
        return;
    case MARCUS_MEDIA_PACK_MEMORY:
        throw std::bad_alloc();
    case MARCUS_MEDIA_PACK_HOST_ERROR:
        std::rethrow_exception(host.failure);
    case MARCUS_MEDIA_PACK_NO_STAGE:
        throw std::runtime_error("Cannot create a private expansion staging directory");
    case MARCUS_MEDIA_PACK_INCOMPLETE:
        throw std::runtime_error("The selected " + std::string(pack.label) + " media is missing expansion archives");
    case MARCUS_MEDIA_PACK_PUBLISH_ERROR:
        throw std::runtime_error("Cannot publish " + std::string(pack.label) + " media: " + NativeError(publishError).message());
    }
}

struct MediaHost
{
    fs::path beside, workspace;
    std::array<fs::path, MARCUS_MEDIA_SOURCE_COUNT> paths{};
    std::array<std::string, MARCUS_MEDIA_SOURCE_COUNT> encodedPaths{};
    fs::path root{}, product{};
    std::unique_ptr<void, decltype(&mm_native_file_close)> marker{nullptr, mm_native_file_close};
    MarcusMediaMetadata metadata{};
    std::string productPath{};
    std::exception_ptr failure{};

    const fs::path &Path(MarcusMediaSource source) const
    {
        static const fs::path empty;
        return source == MARCUS_MEDIA_NO_SOURCE ? empty : paths[source];
    }

    static int Resolve(void *context, MarcusMediaSource source, MarcusMediaLocation location, const char *name)
    {
        return Attempt<MediaHost>(context, -1, [&](MediaHost &host) {
            const auto &base = location == MARCUS_MEDIA_BESIDE_EXECUTABLE ? host.beside : host.workspace;
            const auto candidate = location == MARCUS_MEDIA_EXPLICIT ? fs::u8path(name) : base / name;
            const auto input = candidate.u8string();
            char *path = nullptr;
            int error = 0;
            const auto result = marcus_resolve_media_candidate(input.c_str(), location, &path, &error);
            switch (result)
            {
            case MARCUS_MEDIA_PATH_MISSING:
                return 0;
            case MARCUS_MEDIA_PATH_STATUS_ERROR:
#if defined(_LIBCPP_VERSION) && !defined(_WIN32)
                throw fs::filesystem_error("posix_stat: failed to determine attributes for the specified path",
                                           candidate, NativeError(error));
#else
                throw fs::filesystem_error("status", candidate, NativeError(error));
#endif
            case MARCUS_MEDIA_PATH_CANONICAL_ERROR:
#if defined(_LIBCPP_VERSION) && !defined(_WIN32)
                throw fs::filesystem_error("canonical", candidate,
                                           candidate.is_absolute() ? fs::path{} : fs::current_path(), NativeError(error));
#else
                throw fs::filesystem_error("canonical", candidate, NativeError(error));
#endif
            case MARCUS_MEDIA_PATH_MEMORY:
                throw std::bad_alloc();
            case MARCUS_MEDIA_PATH_FOUND:
                break;
            }
            const std::unique_ptr<char, decltype(&std::free)> canonical(path, std::free);
            host.paths[source] = fs::u8path(path);
            host.encodedPaths[source] = path;
            return 1;
        });
    }

    static int Identity(void *context, MarcusMediaSource source, MarcusMediaIdentity *identity)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            const char *path = host.encodedPaths[source].c_str();
            int error;
            const auto result = marcus_read_media_metadata(path, fileClock, &host.metadata, &error);
            if (result != MARCUS_MEDIA_METADATA_READY)
                throw MetadataError(host.Path(source), result == MARCUS_MEDIA_METADATA_SIZE_ERROR, error);
            *identity = {path, host.metadata.size, host.metadata.modified};
            return 1;
        });
    }

    static int PrepareBase(void *context, const char *directory, const char *key)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            const std::unique_ptr<char, decltype(&SDL_free)> preferences(SDL_GetPrefPath("3DMMForever", "Marcus"), SDL_free);
            Require(bool(preferences), "Cannot find the private Marcus media cache");
            const auto cache = fs::u8path(preferences.get()) / directory / key;
            host.root = StudioISO::Prepare(host.Path(MARCUS_MEDIA_BASE), cache, {}, StudioISO::ProductNames::Lowercase).root;
            return 1;
        });
    }

    static int PrepareIsoPack(void *context, MMStockExpansion pack, MarcusMediaSource image, MarcusMediaSource base,
                              MarcusMediaSource fixups)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            const auto &definition = *mm_stock_expansion_definition(pack);
            PreparePack(definition, host.root, [&](const fs::path &, const fs::path &destination) {
                StudioPacks::ImportISO(static_cast<StudioPacks::Id>(pack), host.Path(image), host.Path(base),
                                       host.Path(fixups), destination);
            });
            return 1;
        });
    }

    static int PrepareCommunityPack(void *context, MMStockExpansion pack, MarcusMediaSource archive, const char *member)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            const auto &definition = *mm_stock_expansion_definition(pack);
            PreparePack(definition, host.root, [&](const fs::path &staging, const fs::path &destination) {
                ExtractCommunity(definition, host.Path(archive), member, staging, destination);
            });
            return 1;
        });
    }

    static int MarkMedia(void *context, const char *product, const char *marker)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            host.product = host.root / product;
            const auto path = host.product / marker;
#ifdef _WIN32
            host.marker.reset(mm_native_file_open_append_utf16(path.c_str()));
#else
            host.marker.reset(mm_native_file_open_append(path.c_str()));
#endif
            Require(bool(host.marker), "Cannot mark the VFS media root");
            return 1;
        });
    }

    static int ProductPath(void *context, const char *leaf, const char **path)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            host.productPath = leaf ? (host.product / leaf).u8string() : host.product.u8string();
            *path = host.productPath.c_str();
            return 1;
        });
    }

    static int SourcePath(void *context, MarcusMediaSource source, const char **path)
    {
        *path = static_cast<MediaHost *>(context)->encodedPaths[source].c_str();
        return 1;
    }
};
}

extern "C" int marcus_prepare_media(const MarcusMediaOptions *options, const char *workspace,
                                    char *resources, std::size_t resourcesSize, char *content, std::size_t contentSize,
                                    char *description, std::size_t descriptionSize, char *error, std::size_t errorSize)
try
{
    const auto executable = SDL_GetBasePath();
    MediaHost host{fs::u8path(executable ? executable : ""), fs::u8path(workspace)};
    const MarcusMediaOutput output{resources, content, description, resourcesSize, contentSize, descriptionSize};
    const MarcusMediaServices services{&host, MediaHost::Resolve, MediaHost::Identity, MediaHost::PrepareBase,
                                        MediaHost::PrepareIsoPack, MediaHost::PrepareCommunityPack, MediaHost::MarkMedia,
                                        MediaHost::ProductPath, MediaHost::SourcePath};
    switch (marcus_prepare_media_inputs(options, &output, &services))
    {
    case MARCUS_MEDIA_READY:
    case MARCUS_MEDIA_SKIPPED:
        return 1;
    case MARCUS_MEDIA_OPTION_CONFLICT:
        throw std::runtime_error("Select either --expansion-zip or both --nick-iso and --nick-fixups");
    case MARCUS_MEDIA_NEEDS_BASE:
        throw std::runtime_error("Select a base game with --iso");
    case MARCUS_MEDIA_HOST_ERROR:
        std::rethrow_exception(host.failure);
    case MARCUS_MEDIA_PATH_LIMIT:
        throw std::runtime_error("A Marcus media path is too long");
    }
    return 0;
}
catch (const std::exception &failure)
{
    SDL_strlcpy(error, failure.what(), errorSize);
    return 0;
}
