#include "media_installer.h"
#include "media_pack.h"
#include "media_prepare.h"
#include "iso_cache_host.hpp"
#include "studio_packs.h"
#include "mm/native_files.h"
#include "mm/file_identity.hpp"
#include <SDL3/SDL.h>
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
    const auto bytes = MM::ReadFileSize(archive);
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
            throw fs::filesystem_error(operations[operation], path, MM::NativeFileError(code));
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
            throw fs::filesystem_error(operations[operation], fs::u8path(path), MM::NativeFileError(code));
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
        throw std::runtime_error("Cannot publish " + std::string(pack.label) + " media: " + MM::NativeFileError(publishError).message());
    }
}

struct MediaHost
{
    StudioISO::CacheParent cacheParent{};
    std::exception_ptr failure{};

    static void FileError(void *context, MarcusMediaFileError operation, const char *candidate, int error)
    {
        Attempt<MediaHost>(context, 0, [&](MediaHost &) -> int {
            const auto path = fs::u8path(candidate);
            switch (operation)
            {
            case MARCUS_MEDIA_FILE_STATUS:
                throw MM::FileStatusError(path, error);
            case MARCUS_MEDIA_FILE_CANONICAL:
                throw MM::CanonicalFileError(path, error);
            case MARCUS_MEDIA_FILE_SIZE:
            case MARCUS_MEDIA_FILE_TIME:
                throw MM::FileMetadataError(path, operation == MARCUS_MEDIA_FILE_SIZE, error);
            }
            throw std::runtime_error("Cannot read Marcus media");
        });
    }

    static int BaseRequest(void *context, const char *directory, const char *key, MMNativeIsoCacheRequest *request)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            const std::unique_ptr<char, decltype(&SDL_free)> preferences(SDL_GetPrefPath("3DMMForever", "Marcus"), SDL_free);
            Require(bool(preferences), "Cannot find the private Marcus media cache");
            host.cacheParent.directory = fs::u8path(preferences.get()) / directory / key;
            request->resolve_parent = StudioISO::CacheParent::Resolve;
            request->parent_context = &host.cacheParent;
            return 1;
        });
    }

    static void BaseError(void *context, const char *image, MMNativeIsoCachePrepareResult result,
                          const MMNativeIsoCachePrepareFailure *failure)
    {
        Attempt<MediaHost>(context, 0, [&](MediaHost &host) -> int {
            StudioISO::FailPrepare(result, *failure, fs::u8path(image), host.cacheParent.error);
        });
    }

    static int PrepareIsoPack(void *context, const char *root, MMStockExpansion pack, const char *image,
                              const char *base, const char *fixups)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &) {
            const auto &definition = *mm_stock_expansion_definition(pack);
            PreparePack(definition, fs::u8path(root), [&](const fs::path &, const fs::path &destination) {
                StudioPacks::ImportISO(static_cast<StudioPacks::Id>(pack), fs::u8path(image),
                                       fs::u8path(base ? base : ""), fs::u8path(fixups ? fixups : ""), destination);
            });
            return 1;
        });
    }

    static int PrepareCommunityPack(void *context, const char *root, MMStockExpansion pack,
                                    const char *archive, const char *member)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &) {
            const auto &definition = *mm_stock_expansion_definition(pack);
            PreparePack(definition, fs::u8path(root), [&](const fs::path &staging, const fs::path &destination) {
                ExtractCommunity(definition, fs::u8path(archive), member, staging, destination);
            });
            return 1;
        });
    }
};
}

extern "C" int marcus_prepare_media(const MarcusMediaOptions *options, const char *workspace,
                                    char *resources, std::size_t resourcesSize, char *content, std::size_t contentSize,
                                    char *description, std::size_t descriptionSize, char *error, std::size_t errorSize)
try
{
    const auto executable = SDL_GetBasePath();
    MediaHost host;
    const MarcusMediaOutput output{resources, content, description, resourcesSize, contentSize, descriptionSize};
    const MarcusMediaServices services{&host, executable ? executable : "", workspace, MM::CacheFileClock,
                                        MM::ISOFileClock, nullptr, nullptr, MediaHost::FileError, MediaHost::BaseRequest,
                                        mm_native_iso_cache_prepare, MediaHost::BaseError, MediaHost::PrepareIsoPack,
                                        MediaHost::PrepareCommunityPack, nullptr};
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
    case MARCUS_MEDIA_MEMORY:
        throw std::bad_alloc();
    case MARCUS_MEDIA_MARK_ERROR:
        throw std::runtime_error("Cannot mark the VFS media root");
    }
    return 0;
}
catch (const std::exception &failure)
{
    SDL_strlcpy(error, failure.what(), errorSize);
    return 0;
}
