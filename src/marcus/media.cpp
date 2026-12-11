#include "media_installer.h"
#include "media_pack.h"
#include "media_prepare.h"
#include "iso_cache.h"
#include "studio_packs.h"
#include <SDL3/SDL.h>
#include <array>
#include <exception>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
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

struct InstallerFiles
{
    const fs::path &archive, &installer;
    std::ofstream output{};
    std::exception_ptr failure{};

    static int ArchiveSize(void *context, MMZipSize *out)
    {
        return Attempt<InstallerFiles>(context, -1, [&](const InstallerFiles &host) {
            const auto size = fs::file_size(host.archive);
            *out = {static_cast<MMU32>(size), static_cast<MMU32>(size >> 32)};
            return 1;
        });
    }

    static int ReadArchive(void *context, void *bytes, std::size_t size)
    {
        return Attempt<InstallerFiles>(context, -1, [&](const InstallerFiles &host) {
            std::ifstream input(host.archive, std::ios::binary);
            return bool(input.read(static_cast<char *>(bytes), size));
        });
    }

    static int OpenOutput(void *context)
    {
        return Attempt<InstallerFiles>(context, -1, [](InstallerFiles &host) {
            host.output.open(host.installer, std::ios::binary);
            return bool(host.output);
        });
    }

    static int AppendOutput(void *context, const void *bytes, std::size_t size)
    {
        return Attempt<InstallerFiles>(context, -1, [&](InstallerFiles &host) {
            return bool(host.output.write(static_cast<const char *>(bytes), size));
        });
    }

    static int CloseOutput(void *context)
    {
        return Attempt<InstallerFiles>(context, -1, [](InstallerFiles &host) {
            host.output.close();
            return bool(host.output);
        });
    }
};

void ExtractInstaller(const fs::path &archive, const char *memberName, const fs::path &installer)
{
    InstallerFiles host{archive, installer};
    const MarcusInstallerServices services{&host, InstallerFiles::ArchiveSize, InstallerFiles::ReadArchive,
                                           InstallerFiles::OpenOutput, InstallerFiles::AppendOutput,
                                           InstallerFiles::CloseOutput};
    switch (marcus_extract_installer(memberName, &services))
    {
    case MARCUS_INSTALLER_OK:
        return;
    case MARCUS_INSTALLER_HOST_ERROR:
        std::rethrow_exception(host.failure);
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

MarcusInstallerProcessResult RunInstallerProcess(void *, const char *const *arguments)
{
    const auto properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, const_cast<const char **>(arguments));
    SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
    auto process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    if (!process)
        return MARCUS_INSTALLER_NOT_LAUNCHED;
    int status = -1;
    const auto exited = SDL_WaitProcess(process, true, &status);
    SDL_DestroyProcess(process);
    return exited && status == 0 ? MARCUS_INSTALLER_EXIT_OK : MARCUS_INSTALLER_EXIT_FAILED;
}

void ExtractCommunity(const MMStockExpansionDefinition &pack, const fs::path &archive, const char *memberName,
                      const fs::path &staging, const fs::path &output)
{
    const auto installer = staging / "installer.exe";
    ExtractInstaller(archive, memberName, installer);
    const auto input = installer.u8string(), destination = output.u8string();
    switch (marcus_run_community_installer(&pack, input.c_str(), destination.c_str(), RunInstallerProcess, nullptr))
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
    const MMStockExpansionDefinition &pack;
    const fs::path &root;
    fs::path target;
    const Prepare &prepare;
    fs::path parent{}, stage{}, output{};
    std::optional<std::random_device> random{};
    std::exception_ptr failure{};
    std::error_code publishError{};

    static int Scan(void *context, MarcusMediaPackDirectory selected, MarcusMediaPackVisit visit, void *receiver)
    {
        return Attempt<PackHost>(context, -1, [&](const PackHost &host) {
            const auto &directory = selected == MARCUS_MEDIA_PACK_TARGET ? host.target : host.output;
            if (!fs::is_directory(fs::symlink_status(directory)))
                return 0;
            for (const auto &entry : fs::directory_iterator(directory))
                if (fs::is_regular_file(entry.symlink_status()) && entry.file_size())
                    visit(receiver, entry.path().filename().u8string().c_str());
            return 1;
        });
    }

    static int NamesEqual(const char *actual, const char *required)
    {
        return SDL_strcasecmp(actual, required) == 0;
    }

    static int Reserve(void *context)
    {
        return Attempt<PackHost>(context, -1, [](PackHost &host) {
            if (!host.random)
            {
                host.parent = fs::canonical(host.root);
                host.random.emplace();
            }
            auto &random = *host.random;
            host.stage = host.parent / (".media-" + std::to_string(random()) + "-" + std::to_string(random()));
            return fs::create_directory(host.stage) ? 1 : 0;
        });
    }

    static int Populate(void *context)
    {
        return Attempt<PackHost>(context, 0, [](PackHost &host) {
            host.output = host.stage / host.pack.source_title;
            fs::create_directory(host.output);
            host.prepare(host.stage, host.output);
            return 1;
        });
    }

    static int Publish(void *context)
    {
        return Attempt<PackHost>(context, -1, [](PackHost &host) {
            fs::rename(host.output, host.target, host.publishError);
            return !host.publishError;
        });
    }

    static int TargetExists(void *context)
    {
        return Attempt<PackHost>(context, -1, [](const PackHost &host) { return fs::exists(host.target); });
    }

    static void Wait(void *, unsigned milliseconds)
    {
        SDL_Delay(milliseconds);
    }

    static void Cleanup(void *context)
    {
        const auto &host = *static_cast<PackHost *>(context);
        try
        {
            std::error_code error;
            if (!fs::is_symlink(host.stage, error) && fs::weakly_canonical(host.stage, error).parent_path() == host.parent && !error)
                fs::remove_all(host.stage, error);
        }
        catch (...)
        {
            // Preserve the media result if preparing a cleanup path fails.
        }
    }
};

template<class Prepare> void PreparePack(const MMStockExpansionDefinition &pack, const fs::path &root, const Prepare &prepare)
{
    using Native = PackHost<Prepare>;
    Native host{pack, root, root / pack.source_title, prepare};
    const MarcusMediaPackServices services{&host, Native::Scan, Native::NamesEqual, Native::Reserve, Native::Populate,
                                           Native::Publish, Native::TargetExists, Native::Wait, Native::Cleanup};
    switch (marcus_prepare_media_pack(&pack, &services))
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
        throw std::runtime_error("Cannot publish " + std::string(pack.label) + " media: " + host.publishError.message());
    }
}

struct MediaHost
{
    fs::path beside, workspace;
    std::array<fs::path, MARCUS_MEDIA_SOURCE_COUNT> paths{};
    std::array<std::string, MARCUS_MEDIA_SOURCE_COUNT> encodedPaths{};
    fs::path root{}, product{};
    std::ofstream marker{};
    std::string identitySize{}, identityModified{}, productPath{};
    std::exception_ptr failure{};

    const fs::path &Path(MarcusMediaSource source) const
    {
        static const fs::path empty;
        return source == MARCUS_MEDIA_NO_SOURCE ? empty : paths[source];
    }

    static int Resolve(void *context, MarcusMediaSource source, MarcusMediaLocation location, const char *name)
    {
        return Attempt<MediaHost>(context, -1, [&](MediaHost &host) {
            if (location == MARCUS_MEDIA_EXPLICIT)
                host.paths[source] = fs::canonical(fs::u8path(name));
            else
            {
                const auto &base = location == MARCUS_MEDIA_BESIDE_EXECUTABLE ? host.beside : host.workspace;
                const auto candidate = base / name;
                if (!fs::is_regular_file(candidate))
                    return 0;
                host.paths[source] = fs::canonical(candidate);
            }
            return 1;
        });
    }

    static int Identity(void *context, MarcusMediaSource source, MarcusMediaIdentity *identity)
    {
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            const auto &path = host.Path(source);
            auto &encoded = host.encodedPaths[source];
            encoded = path.u8string();
            host.identitySize = std::to_string(fs::file_size(path));
            host.identityModified = std::to_string(fs::last_write_time(path).time_since_epoch().count());
            *identity = {encoded.c_str(), host.identitySize.c_str(), host.identityModified.c_str()};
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
            host.marker.open(host.product / marker, std::ios::app);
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
        return Attempt<MediaHost>(context, 0, [&](MediaHost &host) {
            auto &encoded = host.encodedPaths[source];
            encoded = host.Path(source).u8string();
            *path = encoded.c_str();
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
