/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "pack_hash.h"
#include "iso_cache.h"
#include "mm/file_identity.hpp"
#include "mm/nick_expansion.h"
#include "mm/stock_iso.h"
#include <cstring>
#include <exception>
#include <fstream>
#include <optional>
#include <random>
#include <stdexcept>
namespace StudioPacks
{
namespace
{
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
Bytes Read(const fs::path &path, std::uintmax_t limit = 128 * 1024 * 1024)
{
    auto length = fs::file_size(path);
    if (length > limit)
        throw std::runtime_error("Pack input is too large");
    Bytes bytes(static_cast<std::size_t>(length));
    std::ifstream stream(path, std::ios::binary);
    if (!stream.read(reinterpret_cast<char *>(bytes.data()), bytes.size()))
        throw std::runtime_error("Cannot read pack input");
    return bytes;
}
void Write(const fs::path &path, const void *bytes, std::size_t size)
{
    std::ofstream stream(path, std::ios::binary);
    if (!stream.write(static_cast<const char *>(bytes), size))
        throw std::runtime_error("Cannot write pack staging data");
}
struct Workspace
{
    fs::path path, parent;
    explicit Workspace(const fs::path &output)
    {
        parent = fs::canonical(output);
        std::random_device random;
        path = parent / (".import-" + std::to_string(random()) + "-" + std::to_string(random()));
        if (!fs::create_directory(path))
            throw std::runtime_error("Cannot create ISO work directory");
    }
    ~Workspace()
    {
        std::error_code error;
        // The tree was created exclusively by this operation. Check its resolved
        // parent again before any recursive cleanup; never follow a replaced root.
        if (!fs::is_symlink(path, error) && fs::weakly_canonical(path, error).parent_path() == parent)
            fs::remove_all(path, error);
    }
};
struct FixupMember
{
    Bytes bytes;
    std::exception_ptr failure;

    static int Allocate(void *context, std::size_t count, void **out)
    {
        auto &buffer = *static_cast<FixupMember *>(context);
        try
        {
            buffer.bytes.resize(count);
            *out = buffer.bytes.data();
            return 1;
        }
        catch (...)
        {
            buffer.failure = std::current_exception();
            return 0;
        }
    }

    static void Check(MMNickFixupZipResult status)
    {
        switch (status)
        {
        case MM_NICK_ZIP_OK:
            return;
        case MM_NICK_ZIP_MEMORY:
        case MM_NICK_ZIP_BUFFER:
            throw std::bad_alloc();
        case MM_NICK_ZIP_INPUT_LIMIT:
            throw std::runtime_error("Pack input is too large");
        case MM_NICK_ZIP_INVALID:
            throw std::runtime_error("Cannot read image fixups ZIP");
        case MM_NICK_ZIP_ENTRY_LIMIT:
            throw std::runtime_error("Too many image fixup entries");
        case MM_NICK_ZIP_BAD_ENTRY:
            throw std::runtime_error("Invalid or duplicate image fixup member");
        case MM_NICK_ZIP_MISSING:
            throw std::runtime_error("Missing image fixup member");
        case MM_NICK_ZIP_MEMBER_LIMIT:
            throw std::runtime_error("Image fixup member is too large");
        case MM_NICK_ZIP_DAMAGED:
            throw std::runtime_error("Damaged image fixup member");
        }
    }

    static Bytes Read(MMNickFixupZip *zip, const char *name, MMU32 limit)
    {
        FixupMember buffer;
        const auto result = mm_nick_fixup_zip_read(zip, name, limit, Allocate, &buffer);
        if (buffer.failure)
            std::rethrow_exception(buffer.failure);
        Check(result);
        return std::move(buffer.bytes);
    }
};
void Require(bool result, const std::string &error)
{
    if (!result)
        throw std::runtime_error(error);
}
template <class Host, class Callback> int WithHost(void *context, Callback callback)
{
    auto &host = *static_cast<Host *>(context);
    try
    {
        return callback(host);
    }
    catch (...)
    {
        host.failure = std::current_exception();
        return -1;
    }
}

void CheckManifest(MMNickFixupResult result, const MMNickFixupFieldError &error)
{
    switch (result)
    {
    case MM_NICK_FIXUP_OK:
        return;
    case MM_NICK_FIXUP_MEMORY:
        throw std::bad_alloc();
    case MM_NICK_FIXUP_JSON_ERROR:
        throw std::runtime_error("Invalid image fixup manifest JSON");
    case MM_NICK_FIXUP_FIELD_ERROR:
        if (error.missing_key)
            throw std::runtime_error(std::string("[json.exception.out_of_range.403] key '") + error.missing_key +
                                     "' not found");
        if (error.object_type)
            throw std::runtime_error(std::string("[json.exception.type_error.304] cannot use at() with ") +
                                     error.object_type);
        throw std::runtime_error(std::string("[json.exception.type_error.302] type must be string, but is ") +
                                 error.name_type);
    case MM_NICK_FIXUP_HEADER_ERROR:
        throw std::runtime_error("Unsupported image fixup package");
    case MM_NICK_FIXUP_SOURCES_ERROR:
        throw std::runtime_error("The selected discs do not match these image fixups");
    case MM_NICK_FIXUP_IMAGE_ERROR:
        throw std::runtime_error("Invalid image chunk identity, size or digest");
    case MM_NICK_FIXUP_RESIDUAL_ERROR:
        throw std::runtime_error("Invalid image residual");
    case MM_NICK_FIXUP_MEMBERS_ERROR:
        throw std::runtime_error("Unexpected or oversized image fixup members");
    }
}

struct NickImportFiles
{
    const fs::path &output;
    std::exception_ptr &failure;
    std::optional<Workspace> workspace;
    MMNickFixupZip *zip = nullptr;
    Bytes predictor, residual;

    fs::path Path(MMNickImportArea area) const
    {
        static constexpr const char *directories[] = {"source", "baseline", "corrections", "final", "images", "saved"};
        return workspace->path / directories[area];
    }

    fs::path BasePath() const
    {
        return workspace->path / "base.chk";
    }

    static int MakeDirectory(void *context, MMNickImportArea area)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            fs::create_directory(files.Path(area));
            return true;
        });
    }

    static int StageSource(void *context, std::size_t index, const MMNickSourceBytes *source)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            const auto path = index == MM_NICK_BASE_INPUT ? files.BasePath() :
                                                          files.Path(MM_NICK_IMPORT_SOURCE) / mm_nick_input(index).leaf;
            Write(path, source->data, source->size);
            return true;
        });
    }

    static int Convert(void *context)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            MM::NickConversionStats stats;
            std::string error;
            Require(MM::ConvertNickExpansion(files.Path(MM_NICK_IMPORT_SOURCE).string(), files.BasePath().string(),
                                             files.Path(MM_NICK_IMPORT_BASELINE).string(), stats, error), error);
            return true;
        });
    }

    static int StreamState(void *context, MMNickImportArea pack, MMNickStateSink write, void *sink)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            std::string error;
            Require(MM::StreamNickNonImageState(files.Path(pack).string(), write, sink, error), error);
            return true;
        });
    }

    static int ExportImages(void *context, MMNickImportArea pack, MMNickImportArea images,
                            MMNickImageVisitor visit, void *visitor)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            const auto destination = files.Path(images);
            std::string error;
            Require(MM::ExportNickImages(files.Path(pack).string(), destination.string(), error), error);
            for (const auto &entry : fs::directory_iterator(destination))
                if (!visit(visitor, entry.path().filename().string().c_str()))
                    return false;
            return true;
        });
    }

    static int ReadImage(void *context, const char *name, MMNickFixupBuffer *out)
    {
        return WithHost<NickImportFiles>(context, [&](NickImportFiles &files) {
            files.predictor = Bytes{};
            files.residual = Bytes{};
            files.predictor = Read(files.Path(MM_NICK_IMPORT_PREDICTORS) / name);
            *out = {files.predictor.data(), files.predictor.size()};
            return true;
        });
    }

    static int ReadResidual(void *context, const char *member, MMU32 size, MMNickFixupBuffer *out)
    {
        return WithHost<NickImportFiles>(context, [&](NickImportFiles &files) {
            files.residual = FixupMember::Read(files.zip, member, size);
            *out = {files.residual.data(), files.residual.size()};
            return true;
        });
    }

    static int WriteImage(void *context, const char *name, const MMNickFixupBuffer *image)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            Write(files.Path(MM_NICK_IMPORT_CORRECTIONS) / name, image->data, image->size);
            return true;
        });
    }

    static int ReplaceImages(void *context)
    {
        return WithHost<NickImportFiles>(context, [&](NickImportFiles &files) {
            files.predictor = Bytes{};
            files.residual = Bytes{};
            std::string error;
            Require(MM::ReplaceNickImages(files.Path(MM_NICK_IMPORT_BASELINE).string(),
                                          files.Path(MM_NICK_IMPORT_CORRECTIONS).string(),
                                          files.Path(MM_NICK_IMPORT_FINAL).string(), error), error);
            return true;
        });
    }

    static int SavedDigest(void *context, const char *name, char *out)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            const auto digest = HashFile(files.Path(MM_NICK_IMPORT_SAVED) / name);
            std::memcpy(out, digest.c_str(), MM_SHA256_TEXT_BYTES);
            return true;
        });
    }

    static int PublishArchive(void *context, const char *name)
    {
        return WithHost<NickImportFiles>(context, [&](const NickImportFiles &files) {
            const auto final = files.Path(MM_NICK_IMPORT_FINAL);
            const int error = mm_stock_iso_publish_archive_utf8(final.u8string().c_str(), files.output.u8string().c_str(),
                                                                 name);
            if (error < 0)
                throw std::bad_alloc();
            if (error)
            {
#if defined(__GLIBCXX__) && !defined(_WIN32)
                constexpr auto operation = "cannot rename";
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
                constexpr auto operation = "in rename";
#else
                constexpr auto operation = "rename";
#endif
                throw fs::filesystem_error(operation, final / name, files.output / name, MM::NativeFileError(error));
            }
            return true;
        });
    }

    MMNickImportServices Services()
    {
        return {this, MakeDirectory, StageSource, Convert, StreamState, ExportImages,
                {this, ReadImage, ReadResidual, WriteImage}, ReplaceImages, SavedDigest, PublishArchive};
    }
};

void CheckFixup(MMNickFixupApplyResult result, const std::exception_ptr &failure)
{
    switch (result)
    {
    case MM_NICK_APPLY_OK:
        return;
    case MM_NICK_APPLY_IO:
        std::rethrow_exception(failure);
    case MM_NICK_APPLY_PREDICTOR_ERROR:
        throw std::runtime_error("Image predictor does not match the fixups");
    case MM_NICK_APPLY_RESIDUAL_ERROR:
        throw std::runtime_error("Damaged image residual");
    case MM_NICK_APPLY_IMAGE_ERROR:
        throw std::runtime_error("Historical image verification failed");
    case MM_NICK_APPLY_SAVED_ERROR:
        throw std::runtime_error("Saved image verification failed");
    }
}

void CheckReconstruction(const MMStockIsoImportError &error, const std::exception_ptr &failure)
{
    switch (error.reconstruction)
    {
    case MM_NICK_IMPORT_OK:
        return;
    case MM_NICK_IMPORT_IO:
        std::rethrow_exception(failure);
    case MM_NICK_IMPORT_BASELINE_STATE:
        throw std::runtime_error("Chunk conversion changed non-image data or metadata");
    case MM_NICK_IMPORT_BASELINE_IMAGES:
        throw std::runtime_error("Image identities differ from the fixup package");
    case MM_NICK_IMPORT_FINAL_STATE_OR_IMAGES:
        throw std::runtime_error("Saving changed pack data or identities");
    case MM_NICK_IMPORT_FIXUP_ERROR:
        CheckFixup(error.fixup, failure);
        return;
    }
}

struct IsoImport
{
    const fs::path &image, &baseImage, &fixups;
    std::map<std::string, Bytes> expansion, base;
    Bytes fixupBytes;
    std::exception_ptr failure;
    NickImportFiles nick;

    IsoImport(const fs::path &iso, const fs::path &baseISO, const fs::path &fixupPath, const fs::path &output)
        : image(iso), baseImage(baseISO), fixups(fixupPath), nick{output, failure, {}, nullptr, {}, {}}
    {}

    static int ReadDisc(void *context, MMStockIsoDisc disc, const MMStockIsoBatch *batch, MMNickSourceBytes *views)
    {
        return WithHost<IsoImport>(context, [&](IsoImport &host) {
            const auto &image = disc == MM_STOCK_ISO_BASE_DISC ? host.baseImage : host.image;
            auto &files = disc == MM_STOCK_ISO_BASE_DISC ? host.base : host.expansion;
            files = StudioISO::ReadFiles(image, batch->directory,
                                         std::vector<std::string>(batch->names, batch->names + batch->count));
            for (std::size_t index = 0; index < batch->count; ++index)
            {
                const auto &file = files.at(batch->names[index]);
                views[index] = {file.data(), file.size()};
            }
            return true;
        });
    }

    static int ReadFixups(void *context, std::size_t limit, MMNickSourceBytes *out)
    {
        return WithHost<IsoImport>(context, [&](IsoImport &host) {
            host.fixupBytes = Read(host.fixups, limit);
            *out = {host.fixupBytes.data(), host.fixupBytes.size()};
            return true;
        });
    }

    static int OpenWorkspace(void *context, MMNickFixupZip *zip, MMNickImportServices *out)
    {
        return WithHost<IsoImport>(context, [&](IsoImport &host) {
            host.nick.workspace.emplace(host.nick.output);
            host.nick.zip = zip;
            *out = host.nick.Services();
            return true;
        });
    }

    static void CloseWorkspace(void *context)
    {
        auto &files = static_cast<IsoImport *>(context)->nick;
        files.zip = nullptr;
        files.predictor = Bytes{};
        files.residual = Bytes{};
        files.workspace.reset();
    }
};

} // namespace
void ImportISO(Id id, const fs::path &iso, const fs::path &baseISO, const fs::path &fixups, const fs::path &output)
{
    IsoImport files(iso, baseISO, fixups, output);
    const MMStockIsoImportServices host{&files, IsoImport::ReadDisc, IsoImport::ReadFixups,
                                        IsoImport::OpenWorkspace, IsoImport::CloseWorkspace};
    MMStockIsoImportError error{};
    switch (mm_stock_import_iso(static_cast<MMStockExpansion>(id), !baseISO.empty(), !fixups.empty(),
                                output.u8string().c_str(), &host, &error))
    {
    case MM_STOCK_ISO_OK:
        return;
    case MM_STOCK_ISO_LOOSE_ONLY:
        throw std::runtime_error("Install Frankie's Expansion from its extracted content folder");
    case MM_STOCK_ISO_NEEDS_SUPPORT:
        throw std::runtime_error("Nickelodeon ISO installation needs the base-game ISO and image fixups");
    case MM_STOCK_ISO_IO:
        std::rethrow_exception(files.failure);
    case MM_STOCK_ISO_ZIP_ERROR:
        FixupMember::Check(error.zip);
        return;
    case MM_STOCK_ISO_MANIFEST_ERROR:
        CheckManifest(error.manifest, error.field);
        return;
    case MM_STOCK_ISO_RECONSTRUCTION_ERROR:
        CheckReconstruction(error, files.failure);
        return;
    case MM_STOCK_ISO_STAGE_OCCUPIED:
        throw std::runtime_error("ISO output must be empty staging");
    case MM_STOCK_ISO_STAGE_ERROR:
        if (!error.stage_scanning)
            throw MM::FileStatusError(output, error.native_error);
#if defined(__GLIBCXX__) && !defined(_WIN32)
        throw fs::filesystem_error("cannot check if file is empty", output, MM::NativeFileError(error.native_error));
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error("in directory_iterator::directory_iterator(...)", output,
                                   MM::NativeFileError(error.native_error));
#else
        throw fs::filesystem_error("is_empty", output, MM::NativeFileError(error.native_error));
#endif
    case MM_STOCK_ISO_WRITE_ERROR:
        throw std::runtime_error("Cannot write pack staging data");
    case MM_STOCK_ISO_MEMORY:
        throw std::bad_alloc();
    }
}
} // namespace StudioPacks
