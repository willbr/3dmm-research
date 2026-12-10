/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "pack_hash.h"
#include "iso_cache.h"
#include "mm/nick_expansion.h"
#include "mm/nick_fixup_zip.h"
#include "mm/nick_import.h"
#include <array>
#include <cstring>
#include <exception>
#include <nlohmann/json.hpp>
#include <fstream>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
namespace StudioPacks
{
namespace
{
namespace fs = std::filesystem;
using Bytes = std::vector<unsigned char>;
using Json = nlohmann::json;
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
void Write(const fs::path &path, const Bytes &bytes)
{
    Write(path, bytes.data(), bytes.size());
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
struct FixupZip
{
    Bytes bytes;
    std::unique_ptr<MMNickFixupZip, decltype(&mm_nick_fixup_zip_close)> archive{nullptr, mm_nick_fixup_zip_close};

    explicit FixupZip(const fs::path &path) : bytes(Read(path, MM_NICK_FIXUP_MAX_ARCHIVE_BYTES))
    {
        MMNickFixupZip *reader = nullptr;
        Check(mm_nick_fixup_zip_open(bytes.data(), bytes.size(), &reader));
        archive.reset(reader);
    }

    struct Buffer
    {
        Bytes bytes;
        std::exception_ptr failure;

        static int Allocate(void *context, std::size_t count, void **out)
        {
            auto &buffer = *static_cast<Buffer *>(context);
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
    };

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

    Bytes Get(const char *name, MMU32 limit)
    {
        Buffer buffer;
        const auto result = mm_nick_fixup_zip_read(archive.get(), name, limit, Buffer::Allocate, &buffer);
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

struct ManifestReader
{
    const Json &manifest;
    std::exception_ptr failure;

    static int Text(void *context, std::size_t index, MMNickFixupField field, MMNickFixupText *out)
    {
        return WithHost<ManifestReader>(context, [&](const ManifestReader &reader) {
            static constexpr const char *keys[] = {"schema", "rules", "non_image_state_sha256", "name", "sha256",
                                                   "mode", "source_sha256", "delta_sha256"};
            const auto &manifest = reader.manifest;
            const auto &parent = field <= MM_NICK_FIXUP_STATE_DIGEST ? manifest : manifest.at("images").at(index);
            if (field == MM_NICK_FIXUP_MODE && !parent.contains(keys[field]))
                return 0;
            const auto &value = parent.at(keys[field]);
            if (!value.is_string())
            {
                if (field == MM_NICK_FIXUP_NAME)
                    (void)value.get<std::string>(); // Retain the required JSON string diagnostic.
                *out = {};
                return field == MM_NICK_FIXUP_MODE ? 1 : 0;
            }
            const auto &text = value.get_ref<const std::string &>();
            *out = {text.data(), text.size()};
            return 1;
        });
    }

    static int Count(void *context, std::size_t *out)
    {
        return WithHost<ManifestReader>(context, [&](const ManifestReader &reader) {
            const auto &images = reader.manifest.at("images");
            if (!images.is_array())
                return false;
            *out = images.size();
            return true;
        });
    }

    static int Size(void *context, std::size_t index, MMU32 *out)
    {
        return WithHost<ManifestReader>(context, [&](const ManifestReader &reader) {
            const auto &size = reader.manifest.at("images").at(index).at("size");
            if (!size.is_number_unsigned())
                return false;
            const auto bytes = size.get<std::uint64_t>();
            *out = bytes > UINT32_MAX ? UINT32_MAX : static_cast<MMU32>(bytes);
            return true;
        });
    }

    void Check(MMNickFixupResult result) const
    {
        switch (result)
        {
        case MM_NICK_FIXUP_OK:
            return;
        case MM_NICK_FIXUP_HOST_ERROR:
            std::rethrow_exception(failure);
        case MM_NICK_FIXUP_MEMORY:
            throw std::bad_alloc();
        case MM_NICK_FIXUP_HEADER_ERROR:
            throw std::runtime_error("Unsupported image fixup package");
        case MM_NICK_FIXUP_IMAGE_ERROR:
            throw std::runtime_error("Invalid image chunk identity, size or digest");
        case MM_NICK_FIXUP_RESIDUAL_ERROR:
            throw std::runtime_error("Invalid image residual");
        case MM_NICK_FIXUP_MEMBERS_ERROR:
            throw std::runtime_error("Unexpected or oversized image fixup members");
        }
    }
};

struct NickImportFiles
{
    const fs::path &root, &output;
    FixupZip &zip;
    Bytes predictor, residual;
    std::exception_ptr failure;

    fs::path Path(MMNickImportArea area) const
    {
        static constexpr const char *directories[] = {"source", "baseline", "corrections", "final", "images", "saved"};
        return root / directories[area];
    }

    fs::path BasePath() const
    {
        return root / "base.chk";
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
            files.residual = files.zip.Get(member, size);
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
            fs::rename(files.Path(MM_NICK_IMPORT_FINAL) / name, files.output / name);
            return true;
        });
    }

    void CheckFixup(MMNickFixupApplyResult result) const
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

    void Import(const MMNickFixupPlan *plan, const MMNickSourceBytes *sources)
    {
        const MMNickImportServices host{this, MakeDirectory, StageSource, Convert, StreamState, ExportImages,
                                       {this, ReadImage, ReadResidual, WriteImage}, ReplaceImages, SavedDigest,
                                       PublishArchive};
        MMNickFixupApplyResult fixup = MM_NICK_APPLY_OK;
        switch (mm_nick_import(plan, sources, &host, &fixup))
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
            CheckFixup(fixup);
            return;
        }
    }
};

bool MatchesInputs(const Json &inputs, const MMNickSourceBytes *sources)
{
    std::array<MMNickSourceDigest, MM_NICK_INPUT_COUNT> manifest;
    if (!inputs.is_object() || inputs.size() > manifest.size())
        return false;
    std::size_t count = 0;
    for (auto item = inputs.begin(); item != inputs.end(); ++item)
    {
        if (!item.value().is_string())
            return false;
        const auto &key = item.key();
        const auto &digest = item.value().get_ref<const std::string &>();
        manifest[count++] = {key.data(), digest.data(), key.size(), digest.size()};
    }
    return mm_nick_verify_sources(sources, manifest.data(), count) != 0;
}
} // namespace
void ImportISO(Id id, const fs::path &iso, const fs::path &baseISO, const fs::path &fixups, const fs::path &output)
{
    if (!fs::is_directory(output) || !fs::is_empty(output))
        throw std::runtime_error("ISO output must be empty staging");
    if (id == Id::Frankie)
        throw std::runtime_error("Install Frankie's Expansion from its extracted content folder");
    if (id == Id::Doraemon)
    {
        auto files = StudioISO::ReadFiles(iso, "CONTENTS", Definitions()[1].files);
        for (const auto &file : files)
            Write(output / file.first, file.second);
        return;
    }
    if (baseISO.empty() || fixups.empty())
        throw std::runtime_error("Nickelodeon ISO installation needs the base-game ISO and image fixups");
    std::vector<std::string> discNames;
    discNames.reserve(MM_NICK_BASE_INPUT);
    for (std::size_t index = 0; index < MM_NICK_BASE_INPUT; ++index)
        discNames.emplace_back(mm_nick_input(index).leaf);
    auto source = StudioISO::ReadFiles(iso, mm_nick_input(0).directory, discNames);
    const auto baseInput = mm_nick_input(MM_NICK_BASE_INPUT);
    auto base = StudioISO::ReadFiles(baseISO, baseInput.directory, {baseInput.leaf}).at(baseInput.leaf);
    FixupZip zip(fixups);
    auto rawManifest = zip.Get("manifest.json", 8 * 1024 * 1024);
    auto manifest = Json::parse(rawManifest.begin(), rawManifest.end());
    ManifestReader reader{manifest, {}};
    const MMNickFixupFields fields{&reader, ManifestReader::Text, ManifestReader::Count, ManifestReader::Size};
    MMNickFixupPlan *decoded = nullptr;
    reader.Check(mm_nick_fixup_plan_open(&fields, &decoded));
    const std::unique_ptr<MMNickFixupPlan, decltype(&mm_nick_fixup_plan_destroy)> plan(decoded, mm_nick_fixup_plan_destroy);
    std::array<MMNickSourceBytes, MM_NICK_INPUT_COUNT> inputs;
    for (std::size_t index = 0; index < MM_NICK_BASE_INPUT; ++index)
    {
        const auto &file = source.at(mm_nick_input(index).leaf);
        inputs[index] = {file.data(), file.size()};
    }
    inputs[MM_NICK_BASE_INPUT] = {base.data(), base.size()};
    if (!MatchesInputs(manifest.at("inputs"), inputs.data()))
        throw std::runtime_error("The selected discs do not match these image fixups");
    reader.Check(mm_nick_fixup_plan_read(plan.get(), &fields, mm_nick_fixup_zip_count(zip.archive.get()),
                                       mm_nick_fixup_zip_contains, zip.archive.get()));
    Workspace workspace(output);
    NickImportFiles files{workspace.path, output, zip, {}, {}, {}};
    files.Import(plan.get(), inputs.data());
}
} // namespace StudioPacks
