/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "iso_cache.h"
#include "mm/file_identity.hpp"
#include "mm/nick_expansion.h"
#include "mm/stock_iso.h"
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
namespace StudioPacks
{
namespace
{
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
void CheckInput(MMNickReadResult result, const char *path, int nativeError)
{
    switch (result)
    {
    case MM_NICK_READ_OK:
        return;
    case MM_NICK_READ_SIZE_ERROR:
#if defined(_LIBCPP_VERSION) && !defined(_WIN32)
        throw fs::filesystem_error("in file_size", fs::u8path(path), MM::NativeFileError(nativeError));
#else
        throw MM::FileMetadataError(fs::u8path(path), true, nativeError);
#endif
    case MM_NICK_READ_LIMIT:
        throw std::runtime_error("Pack input is too large");
    case MM_NICK_READ_MEMORY:
        throw std::bad_alloc();
    case MM_NICK_READ_ERROR:
        throw std::runtime_error("Cannot read pack input");
    }
}
void CheckZip(MMNickFixupZipResult status)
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
void Require(bool result, const std::string &error)
{
    if (!result)
        throw std::runtime_error(error);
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

struct IsoImport
{
    const fs::path &image, &baseImage;
    std::map<std::string, Bytes> expansion, base;
    std::exception_ptr failure;

    template <class Callback> static int WithHost(void *context, Callback callback)
    {
        auto &host = *static_cast<IsoImport *>(context);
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

    static int ReadDisc(void *context, MMStockIsoDisc disc, const MMStockIsoBatch *batch, MMNickSourceBytes *views)
    {
        return WithHost(context, [&](IsoImport &host) {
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

    static int Convert(void *context, const char *source, const char *base, const char *baseline)
    {
        return WithHost(context, [&](const IsoImport &) {
            MM::NickConversionStats stats;
            std::string error;
            Require(MM::ConvertNickExpansion(fs::u8path(source).string(), fs::u8path(base).string(),
                                             fs::u8path(baseline).string(), stats, error), error);
            return true;
        });
    }

    static int StreamState(void *context, const char *pack, MMNickStateSink write, void *sink)
    {
        return WithHost(context, [&](const IsoImport &) {
            std::string error;
            Require(MM::StreamNickNonImageState(fs::u8path(pack).string(), write, sink, error), error);
            return true;
        });
    }

    static int ExportImages(void *context, const char *pack, const char *images,
                            MMNickImageVisitor visit, void *visitor)
    {
        return WithHost(context, [&](const IsoImport &) {
            const auto destination = fs::u8path(images);
            std::string error;
            Require(MM::ExportNickImages(fs::u8path(pack).string(), destination.string(), error), error);
            for (const auto &entry : fs::directory_iterator(destination))
                if (!visit(visitor, entry.path().filename().string().c_str()))
                    return false;
            return true;
        });
    }

    static int ReplaceImages(void *context, const char *baseline, const char *corrections, const char *finalPack)
    {
        return WithHost(context, [&](const IsoImport &) {
            std::string error;
            Require(MM::ReplaceNickImages(fs::u8path(baseline).string(), fs::u8path(corrections).string(),
                                          fs::u8path(finalPack).string(), error), error);
            return true;
        });
    }
};

void CheckFixup(MMNickFixupApplyResult result)
{
    switch (result)
    {
    case MM_NICK_APPLY_OK:
        return;
    case MM_NICK_APPLY_IO:
        throw std::runtime_error("Cannot read pack input");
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

[[noreturn]] void ThrowCreateDirectory(char *path, int nativeError)
{
    const std::unique_ptr<char, decltype(&std::free)> failedPath(path, std::free);
    if (!failedPath)
        throw std::runtime_error("Cannot create ISO work directory");
#if defined(__GLIBCXX__) && !defined(_WIN32)
    constexpr auto operation = "cannot create directory";
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
    constexpr auto operation = "in create_directory";
#else
    constexpr auto operation = "create_directory";
#endif
    throw fs::filesystem_error(operation, fs::u8path(failedPath.get()), MM::NativeFileError(nativeError));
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
        CheckFixup(error.nick.fixup);
        return;
    case MM_NICK_IMPORT_MEMORY:
        throw std::bad_alloc();
    case MM_NICK_IMPORT_DIRECTORY_ERROR:
        ThrowCreateDirectory(error.nick.path, error.nick.native_error);
    case MM_NICK_IMPORT_WRITE_ERROR:
        throw std::runtime_error("Cannot write pack staging data");
    case MM_NICK_IMPORT_INPUT_ERROR:
    {
        const std::unique_ptr<char, decltype(&std::free)> path(error.nick.path, std::free);
        CheckInput(error.nick.input, path.get(), error.nick.native_error);
        return;
    }
    case MM_NICK_IMPORT_ZIP_ERROR:
        CheckZip(error.nick.zip);
        return;
    case MM_NICK_IMPORT_HASH_OPEN_ERROR:
    {
        const std::unique_ptr<char, decltype(&std::free)> path(error.nick.path, std::free);
        throw std::runtime_error(std::string("Cannot hash file: ") + path.get());
    }
    case MM_NICK_IMPORT_HASH_READ_ERROR:
        throw std::runtime_error("Cannot finish hashing file");
    case MM_NICK_IMPORT_RENAME_ERROR:
    {
        const std::unique_ptr<char, decltype(&std::free)> source(error.nick.path, std::free);
        const std::unique_ptr<char, decltype(&std::free)> destination(error.nick.destination, std::free);
#if defined(__GLIBCXX__) && !defined(_WIN32)
        constexpr auto operation = "cannot rename";
#elif defined(_LIBCPP_VERSION) && !defined(_WIN32)
        constexpr auto operation = "in rename";
#else
        constexpr auto operation = "rename";
#endif
        throw fs::filesystem_error(operation, fs::u8path(source.get()), fs::u8path(destination.get()),
                                   MM::NativeFileError(error.nick.native_error));
    }
    }
}

} // namespace
void ImportISO(Id id, const fs::path &iso, const fs::path &baseISO, const fs::path &fixups, const fs::path &output)
{
    IsoImport files{iso, baseISO, {}, {}, {}};
    const MMStockIsoImportServices host{&files, IsoImport::ReadDisc,
        {&files, IsoImport::Convert, IsoImport::StreamState, IsoImport::ExportImages, IsoImport::ReplaceImages}};
    const auto fixupPath = fixups.u8string();
    MMStockIsoImportError error{};
    switch (mm_stock_import_iso(static_cast<MMStockExpansion>(id), !baseISO.empty(), fixupPath.c_str(),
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
        CheckZip(error.zip);
        return;
    case MM_STOCK_ISO_FIXUP_READ_ERROR:
        CheckInput(error.fixup_input, fixupPath.c_str(), error.native_error);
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
    case MM_STOCK_ISO_WORKSPACE_PARENT_ERROR:
        throw MM::CanonicalFileError(output, error.native_error);
    case MM_STOCK_ISO_WORKSPACE_CREATE_ERROR:
        ThrowCreateDirectory(error.workspace_path, error.native_error);
    case MM_STOCK_ISO_MEMORY:
        throw std::bad_alloc();
    }
}
} // namespace StudioPacks
