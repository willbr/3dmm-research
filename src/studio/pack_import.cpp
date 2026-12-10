/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_packs.h"
#include "pack_hash.h"
#include "iso_cache.h"
#include "mm/nick_expansion.h"
#include "mm/nick_fixup_apply.h"
#include "mm/nick_sources.h"
#include <array>
#include <cstring>
#include <exception>
#include <nlohmann/json.hpp>
#include <miniz.h>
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
struct Zip
{
    Bytes bytes;
    mz_zip_archive archive{};
    std::map<std::string, mz_uint, std::less<>> entries;
    explicit Zip(const fs::path &path) : bytes(Read(path))
    {
        if (!mz_zip_reader_init_mem(&archive, bytes.data(), bytes.size(), 0))
            throw std::runtime_error("Cannot read image fixups ZIP");
        try
        {
            auto count = mz_zip_reader_get_num_files(&archive);
            if (count > MM_NICK_FIXUP_MAX_IMAGES + 1)
                throw std::runtime_error("Too many image fixup entries");
            for (mz_uint i = 0; i < count; ++i)
            {
                mz_zip_archive_file_stat stat{};
                if (!mz_zip_reader_file_stat(&archive, i, &stat) || stat.m_is_directory || stat.m_is_encrypted ||
                    !entries.emplace(stat.m_filename, i).second)
                    throw std::runtime_error("Invalid or duplicate image fixup member");
            }
        }
        catch (...)
        {
            mz_zip_reader_end(&archive);
            throw;
        }
    }
    ~Zip()
    {
        mz_zip_reader_end(&archive);
    }
    static int Contains(void *context, const char *name)
    {
        const auto &entries = static_cast<const Zip *>(context)->entries;
        return entries.find(name) != entries.end();
    }
    Bytes Get(const std::string &name, std::uint64_t limit)
    {
        auto found = entries.find(name);
        if (found == entries.end())
            throw std::runtime_error("Missing image fixup member");
        mz_zip_archive_file_stat stat{};
        if (!mz_zip_reader_file_stat(&archive, found->second, &stat) || stat.m_uncomp_size > limit)
            throw std::runtime_error("Image fixup member is too large");
        Bytes result(std::size_t(stat.m_uncomp_size));
        if (!mz_zip_reader_extract_to_mem(&archive, found->second, result.data(), result.size(), 0))
            throw std::runtime_error("Damaged image fixup member");
        return result;
    }
};
void Require(bool result, const std::string &error)
{
    if (!result)
        throw std::runtime_error(error);
}
bool ExportMatches(const fs::path &source, const fs::path &destination, const MMNickFixupPlan *plan)
{
    fs::create_directory(destination);
    std::string error;
    Require(MM::ExportNickImages(source.string(), destination.string(), error), error);
    std::size_t count = 0;
    for (const auto &entry : fs::directory_iterator(destination))
    {
        if (!mm_nick_fixup_has_image(plan, entry.path().filename().string().c_str()))
            return false;
        ++count;
    }
    return count == mm_nick_fixup_image_count(plan);
}
std::string State(const fs::path &source, const fs::path &destination)
{
    std::string error;
    Require(MM::WriteNickNonImageState(source.string(), destination.string(), error), error);
    auto hash = HashFile(destination);
    fs::remove(destination);
    return hash;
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

struct FixupFiles
{
    const fs::path &root;
    Zip &zip;
    Bytes predictor, residual;
    std::exception_ptr failure;

    static int ReadImage(void *context, const char *name, MMNickFixupBuffer *out)
    {
        return WithHost<FixupFiles>(context, [&](FixupFiles &files) {
            files.predictor = Bytes{};
            files.residual = Bytes{};
            files.predictor = Read(files.root / "images" / name);
            *out = {files.predictor.data(), files.predictor.size()};
            return true;
        });
    }

    static int ReadResidual(void *context, const char *member, MMU32 size, MMNickFixupBuffer *out)
    {
        return WithHost<FixupFiles>(context, [&](FixupFiles &files) {
            files.residual = files.zip.Get(member, size);
            *out = {files.residual.data(), files.residual.size()};
            return true;
        });
    }

    static int WriteImage(void *context, const char *name, const MMNickFixupBuffer *image)
    {
        return WithHost<FixupFiles>(context, [&](const FixupFiles &files) {
            Write(files.root / "corrections" / name, image->data, image->size);
            return true;
        });
    }

    static int SavedDigest(void *context, const char *name, char *out)
    {
        return WithHost<FixupFiles>(context, [&](const FixupFiles &files) {
            const auto digest = HashFile(files.root / "saved" / name);
            std::memcpy(out, digest.c_str(), MM_SHA256_TEXT_BYTES);
            return true;
        });
    }

    void Check(MMNickFixupApplyResult result) const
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
};

bool MatchesInputs(const Json &inputs, const std::map<std::string, Bytes> &disc, const Bytes &base)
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
    std::array<MMNickSourceBytes, MM_NICK_INPUT_COUNT> sources;
    for (std::size_t index = 0; index < MM_NICK_BASE_INPUT; ++index)
    {
        const auto &file = disc.at(mm_nick_input(index).leaf);
        sources[index] = {file.data(), file.size()};
    }
    sources[MM_NICK_BASE_INPUT] = {base.data(), base.size()};
    return mm_nick_verify_sources(sources.data(), manifest.data(), count) != 0;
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
    Zip zip(fixups);
    auto rawManifest = zip.Get("manifest.json", 8 * 1024 * 1024);
    auto manifest = Json::parse(rawManifest.begin(), rawManifest.end());
    ManifestReader reader{manifest, {}};
    const MMNickFixupFields fields{&reader, ManifestReader::Text, ManifestReader::Count, ManifestReader::Size};
    MMNickFixupPlan *decoded = nullptr;
    reader.Check(mm_nick_fixup_plan_open(&fields, &decoded));
    const std::unique_ptr<MMNickFixupPlan, decltype(&mm_nick_fixup_plan_destroy)> plan(decoded, mm_nick_fixup_plan_destroy);
    if (!MatchesInputs(manifest.at("inputs"), source, base))
        throw std::runtime_error("The selected discs do not match these image fixups");
    reader.Check(mm_nick_fixup_plan_read(plan.get(), &fields, zip.entries.size(), Zip::Contains, &zip));
    Workspace workspace(output);
    auto root = workspace.path;
    fs::create_directory(root / "source");
    fs::create_directory(root / "baseline");
    fs::create_directory(root / "corrections");
    fs::create_directory(root / "final");
    for (const auto &file : source)
        Write(root / "source" / file.first, file.second);
    Write(root / "base.chk", base);
    std::string error;
    MM::NickConversionStats stats;
    Require(MM::ConvertNickExpansion((root / "source").string(), (root / "base.chk").string(),
                                          (root / "baseline").string(), stats, error),
            error);
    const auto stateDigest = mm_nick_fixup_state_digest(plan.get());
    if (State(root / "baseline", root / "baseline.state") != stateDigest)
        throw std::runtime_error("Chunk conversion changed non-image data or metadata");
    if (!ExportMatches(root / "baseline", root / "images", plan.get()))
        throw std::runtime_error("Image identities differ from the fixup package");
    {
        FixupFiles files{root, zip, {}, {}, {}};
        const MMNickFixupIO io{&files, FixupFiles::ReadImage, FixupFiles::ReadResidual, FixupFiles::WriteImage};
        files.Check(mm_nick_fixup_apply(plan.get(), &io));
    }
    Require(MM::ReplaceNickImages((root / "baseline").string(), (root / "corrections").string(),
                                       (root / "final").string(), error),
            error);
    if (State(root / "final", root / "final.state") != stateDigest || !ExportMatches(root / "final", root / "saved", plan.get()))
        throw std::runtime_error("Saving changed pack data or identities");
    FixupFiles saved{root, zip, {}, {}, {}};
    saved.Check(mm_nick_fixup_verify_saved(plan.get(), FixupFiles::SavedDigest, &saved));
    for (const auto &name : Definitions()[0].files)
        fs::rename(root / "final" / name, output / name);
}
} // namespace StudioPacks
