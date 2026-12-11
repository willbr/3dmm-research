#include "media_pack.h"
#include "media_prepare.h"
#include "iso_cache.h"
#include "studio_packs.h"
#include <SDL3/SDL.h>
#include <miniz.h>
#include <array>
#include <exception>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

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
    catch (...) { host.failure = std::current_exception(); return error; }
}

void ExtractInstaller(const fs::path &archive, const char *memberName, const fs::path &installer)
{
    constexpr std::size_t limit = 64u * 1024 * 1024;
    const auto length = fs::file_size(archive);
    Require(length && length <= limit, "The expansion ZIP is too large or empty");
    std::vector<char> raw(static_cast<std::size_t>(length));
    std::ifstream file(archive, std::ios::binary);
    Require(bool(file.read(raw.data(), raw.size())), "Cannot read the expansion ZIP");
    mz_zip_archive zip{};
    Require(mz_zip_reader_init_mem(&zip, raw.data(), raw.size(), 0) != 0,
            "Cannot open the expansion ZIP");
    const auto closeZip = [](mz_zip_archive *value) { mz_zip_reader_end(value); };
    const std::unique_ptr<mz_zip_archive, decltype(closeZip)> guard(&zip, closeZip);
    const auto index = mz_zip_reader_locate_file(&zip, memberName, nullptr, 0);
    mz_zip_archive_file_stat member{};
    Require(index >= 0 && mz_zip_reader_file_stat(&zip, index, &member) && !member.m_is_directory &&
                !member.m_is_encrypted && member.m_uncomp_size && member.m_uncomp_size <= limit,
            "The expansion ZIP is missing a valid installer payload");
    std::ofstream output(installer, std::ios::binary);
    const auto write = [](void *context, mz_uint64, const void *data, std::size_t count) -> std::size_t {
        auto &stream = *static_cast<std::ofstream *>(context);
        return stream.write(static_cast<const char *>(data), count) ? count : 0;
    };
    Require(mz_zip_reader_extract_to_callback(&zip, index, write, &output, 0) != 0,
            "Cannot read the installer payload from the expansion ZIP");
    output.close();
    Require(bool(output), "Cannot write the private installer payload");
}

void ExtractCommunity(const MMStockExpansionDefinition &pack, const fs::path &archive, const char *memberName,
                      const fs::path &staging, const fs::path &output)
{
    const auto installer = staging / "installer.exe";
    ExtractInstaller(archive, memberName, installer);
    const auto input = installer.u8string();
    const auto destination = "-o" + output.u8string();
    std::vector<std::string> names;
    for (std::size_t i = 0; i < pack.archive_count; ++i)
        names.push_back(std::string(pack.source_title) + "/" + pack.archives[i]);
    const char *programs[] = {"7z", "7zz", "C:/Program Files/7-Zip/7z.exe", "C:/Program Files (x86)/7-Zip/7z.exe"};
    for (const auto *program : programs)
    {
        std::vector<const char *> args{program, "e", "-tNsis", "-y", "-spd", "-ssc-", "-p-", destination.c_str(),
                                       "--", input.c_str()};
        for (const auto &name : names)
            args.push_back(name.c_str());
        args.push_back(nullptr);
        const auto properties = SDL_CreateProperties();
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args.data());
        SDL_SetBooleanProperty(properties, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
        auto process = SDL_CreateProcessWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (!process)
            continue;
        int status = -1;
        const auto exited = SDL_WaitProcess(process, true, &status);
        SDL_DestroyProcess(process);
        if (!exited || status != 0)
            throw std::runtime_error("7-Zip could not read the " + std::string(pack.label) + " installer");
        return;
    }
    throw std::runtime_error("Install 7-Zip to read the " + std::string(pack.label) + " ZIP");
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

void CopyPath(char *output, std::size_t capacity, const std::string &value)
{
    Require(value.size() < capacity, "A Marcus media path is too long");
    SDL_strlcpy(output, value.c_str(), capacity);
}

struct MediaOutput
{
    char *resources, *content, *description;
    std::size_t resourcesSize, contentSize, descriptionSize;
};

struct MediaHost
{
    fs::path beside, workspace;
    MediaOutput output;
    std::array<fs::path, MARCUS_MEDIA_SOURCE_COUNT> paths{};
    fs::path root{};
    std::string identityPath{}, identitySize{}, identityModified{};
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
            host.identityPath = path.u8string();
            host.identitySize = std::to_string(fs::file_size(path));
            host.identityModified = std::to_string(fs::last_write_time(path).time_since_epoch().count());
            *identity = {host.identityPath.c_str(), host.identitySize.c_str(), host.identityModified.c_str()};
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

    static int Finish(void *context)
    {
        return Attempt<MediaHost>(context, 0, [](MediaHost &host) {
            const auto product = host.root / "3D Movie Maker";
            std::ofstream marker(product / ".marcus-media", std::ios::app);
            Require(bool(marker), "Cannot mark the VFS media root");
            const auto &output = host.output;
            if (output.resources)
                CopyPath(output.resources, output.resourcesSize, (product / "3dmovie.chk").u8string());
            CopyPath(output.content, output.contentSize, product.u8string());
            auto summary = host.Path(MARCUS_MEDIA_BASE).u8string();
            for (std::size_t i = MARCUS_MEDIA_DORAEMON; i < host.paths.size(); ++i)
                if (!host.paths[i].empty())
                    summary += "\n" + host.paths[i].u8string();
            CopyPath(output.description, output.descriptionSize, summary);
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
    MediaHost host{fs::u8path(executable ? executable : ""), fs::u8path(workspace),
                   {resources, content, description, resourcesSize, contentSize, descriptionSize}};
    const MarcusMediaServices services{&host, MediaHost::Resolve, MediaHost::Identity, MediaHost::PrepareBase,
                                        MediaHost::PrepareIsoPack, MediaHost::PrepareCommunityPack, MediaHost::Finish};
    switch (marcus_prepare_media_inputs(options, &services))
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
    }
    return 0;
}
catch (const std::exception &failure)
{
    SDL_strlcpy(error, failure.what(), errorSize);
    return 0;
}
