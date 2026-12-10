// Licensed under the MIT License.
#include "mm/v3dmm.h"
#include "mm/vmm_dependencies.h"
#include "mm/vmm_file.h"
#include "mm/vxp_zip.h"
#include <exception>
#include <stdexcept>
namespace MM::V3dmm
{
namespace
{
namespace fs = std::filesystem;
using SourceOwner = std::unique_ptr<MMVmmSource, decltype(&mm_vmm_source_close)>;

void Require(bool value, const std::string &message)
{
    if (!value)
        throw std::runtime_error(message);
}
std::uint64_t Position(MMWide offset)
{
    return (std::uint64_t(offset.high) << 32) | offset.low;
}
MMWide Wide(std::uint64_t value)
{
    return {static_cast<MMU32>(value), mm_signed_word(static_cast<MMU32>(value >> 32))};
}
} // namespace

Range::Range(const fs::path &path, std::uint64_t start, std::uint64_t bytes)
    : file(path), offset(start), length(bytes)
{
}

class RangeInput
{
    MMVmmSourceRange range{};

  public:
    static std::optional<Bundle> OpenBundle(const fs::path &, const Limits &, bool required);
    static Range FromDependency(const MMVmmRetainedDependency &row)
    {
        Range range;
        if (auto *source = static_cast<MMVmmSource *>(row.archive))
        {
            range.file = fs::u8path(mm_vmm_source_path(source));
            auto *retained = mm_vmm_source_retain(source);
            if (!retained)
                throw std::bad_alloc();
            range.input.reset(retained, mm_vmm_source_close);
        }
        range.offset = Position(row.archive_offset);
        range.length = Position(row.archive_length);
        return range;
    }
    static SourceOwner RetainArchive(const Range &range)
    {
        if (range.file.empty() && !range.length)
            return SourceOwner(nullptr, mm_vmm_source_close);
        auto *source = range.input ? mm_vmm_source_retain(range.input.get())
                                   : mm_vmm_source_named(range.file.u8string().c_str());
        if (!source)
            throw std::bad_alloc();
        return SourceOwner(source, mm_vmm_source_close);
    }
    static Range OpenFile(const fs::path &path)
    {
        Range whole(fs::absolute(path));
        MMVmmSource *source = nullptr;
        const auto status = mm_vmm_source_open(whole.file.u8string().c_str(), &source);
        if (status == MM_VMM_NO_MEMORY)
            throw std::bad_alloc();
        if (status != MM_VMM_OK)
            return {};
        whole.input.reset(source, mm_vmm_source_close);
        whole.length = Position(mm_vmm_source_length(source));
        return whole;
    }
    explicit RangeInput(const Range &source)
    {
        auto input = source.input ? source.input : OpenFile(source.file).input;
        const auto status = input ? mm_vmm_source_open_range(input.get(), Wide(source.offset), Wide(source.length), &range)
                                  : MM_VMM_INVALID_RANGE;
        if (status == MM_VMM_NO_MEMORY)
            throw std::bad_alloc();
        Require(status == MM_VMM_OK, "Invalid v3dmm file range");
    }
    ~RangeInput() { mm_vmm_source_range_close(&range); }
    RangeInput(const RangeInput &) = delete;
    RangeInput &operator=(const RangeInput &) = delete;
    MMVmmReader VmmReader()
    {
        return mm_vmm_source_range_reader(&range);
    }
    MMZipResult OpenZip(MMZip **zip)
    {
        return mm_zip_open_range(&range.bytes, zip);
    }
};

namespace
{
MMVxpSize PackageSize(std::uint64_t bytes)
{
    return {static_cast<MMU32>(bytes), static_cast<MMU32>(bytes >> 32)};
}
std::uint64_t PackageSize(MMVxpSize bytes)
{
    return (std::uint64_t(bytes.high) << 32) | bytes.low;
}

struct Zip
{
    RangeInput input;
    MMZip *zip = nullptr;
    explicit Zip(const Range &range) : input(range)
    {
        const auto status = input.OpenZip(&zip);
        Require(status == MM_ZIP_OK, mm_vxp_error(status == MM_ZIP_MEMORY ? MM_VXP_MEMORY : MM_VXP_ZIP_OPEN));
    }
    ~Zip()
    {
        mm_zip_close(zip);
    }
    Zip(const Zip &) = delete;
    Zip &operator=(const Zip &) = delete;

};

std::string PackageDiagnostic(MMVxpResult status, MMZip *zip, MMU32 failed)
{
    std::string message = mm_vxp_error(status);
    const auto length = zip ? mm_zip_name(zip, failed, nullptr, 0) : 0;
    if (length > 1)
    {
        std::string name(length, '\0');
        if (mm_zip_name(zip, failed, name.data(), length) == length)
            message.append(": ").append(name.data(), length - 1);
    }
    return message;
}

struct PackageContents
{
    MMVxpPackage value{};
    PackageContents(Zip &zip, const Limits &limits)
    {
        const MMVxpLimits budget = {limits.members, PackageSize(limits.memberBytes), PackageSize(limits.expandedBytes)};
        MMU32 failed = static_cast<MMU32>(-1);
        const auto status = mm_vxp_zip_package(zip.zip, &budget, &value, &failed);
        if (status == MM_VXP_OK) return;
        throw std::runtime_error(PackageDiagnostic(status, zip.zip, failed));
    }
    ~PackageContents() { mm_vxp_dispose(&value); }
    PackageContents(const PackageContents &) = delete;
    PackageContents &operator=(const PackageContents &) = delete;
};

MMVmmRetainedDependency RetainedRow(const std::string &name, const Range &range, MMVmmSource *archive)
{
    return {name.data(), name.size(), Wide(range.offset), Wide(range.length), archive};
}

DependencyList RetainDependencies(const std::vector<Dependency> &source)
{
    auto list = CreateDependencies();
    for (const auto &row : source)
        AppendDependency(*list, row.name, row.archive);
    return list;
}

void WriteRetained(const Range &movie, const MMVmmDependencyList &dependencies, const MMVmmRetainedDependency *storyboard,
                   const fs::path &output)
{
    PublicationChecks checks;
    const auto hooks = checks.Hooks();
    const auto outputPath = output.u8string();
    if (hooks.same_file(hooks.context, movie.file.u8string().c_str(), outputPath.c_str()))
        checks.Check(MM_VMM_MOVIE_DESTINATION);
    RangeInput input(movie);
    const auto reader = input.VmmReader();
    checks.Check(mm_vmm_write_retained_file(outputPath.c_str(), &reader, &dependencies, storyboard, &hooks));
}
} // namespace

MMVmmWriteHooks PublicationChecks::Hooks() noexcept
{
    return {this, SameFile, PackageError};
}

void PublicationChecks::Check(MMVmmResult status) const
{
    if (error)
        std::rethrow_exception(error);
    Require(status == MM_VMM_OK, mm_vmm_error(status));
}

int PublicationChecks::SameFile(void *context, const char *source, const char *destination) noexcept
{
    auto &checks = *static_cast<PublicationChecks *>(context);
    try
    {
        const auto from = fs::weakly_canonical(fs::u8path(source));
        const auto to = fs::weakly_canonical(fs::u8path(destination));
        std::error_code ignored;
        return from == to || fs::equivalent(from, to, ignored);
    }
    catch (...)
    {
        checks.error = std::current_exception();
        return 1;
    }
}

void PublicationChecks::PackageError(void *context, MMVxpResult status, MMZip *zip, MMU32 failed) noexcept
{
    auto &checks = *static_cast<PublicationChecks *>(context);
    try
    {
        throw std::runtime_error(PackageDiagnostic(status, zip, failed));
    }
    catch (...)
    {
        checks.error = std::current_exception();
    }
}

DependencyList CreateDependencies()
{
    DependencyList list(mm_vmm_dependency_list_create(mm_vmm_source_close), mm_vmm_dependency_list_close);
    if (!list)
        throw std::bad_alloc();
    return list;
}

void AppendDependency(MMVmmDependencyList &list, const std::string &name, const Range &archive)
{
    auto source = RangeInput::RetainArchive(archive);
    const auto row = RetainedRow(name, archive, source.get());
    if (!mm_vmm_dependency_list_append(&list, &row))
        throw std::bad_alloc();
    source.release();
}

Range DependencyArchive(const MMVmmRetainedDependency &row)
{
    return RangeInput::FromDependency(row);
}

std::size_t Bundle::DependencyCount() const
{
    return mm_vmm_dependency_list_count(dependencies.get());
}

Dependency Bundle::DependencyAt(std::size_t slot) const
{
    const auto *row = mm_vmm_dependency_list_at(dependencies.get(), slot);
    if (!row)
        throw std::out_of_range("VMM dependency slot");
    auto archive = row->archive ? DependencyArchive(*row) : movie;
    if (!row->archive)
        archive.offset = archive.length = 0;
    return {std::string(row->name, row->name_length), std::move(archive)};
}

std::string Fold(std::string text)
{
    mm_vxp_fold_ascii(text.data(), text.size());
    return text;
}
std::string Extension(const std::string &name)
{
    auto dot = name.rfind('.');
    return dot == std::string::npos ? std::string{} : Fold(name.substr(dot));
}
Range WholeFile(const std::filesystem::path &path)
{
    auto range = RangeInput::OpenFile(path);
    Require(!range.file.empty(), "Cannot open v3dmm input");
    return range;
}
std::optional<Bundle> RangeInput::OpenBundle(const fs::path &path, const Limits &limits, bool required)
{
    Range whole(fs::absolute(path));
    MMVmmFileBundle bundle{};
    const auto status = mm_vmm_open_retained_file(whole.file.u8string().c_str(), limits.dependencies, required, &bundle);
    if (status == MM_VMM_NOT_BUNDLE)
        return std::nullopt;
    if (status != MM_VMM_OK)
        throw std::runtime_error(mm_vmm_error(status));
    DependencyList dependencies(bundle.ranges.dependencies, mm_vmm_dependency_list_close);
    whole.input.reset(bundle.source, mm_vmm_source_close);
    whole.offset = Position(bundle.ranges.movie_offset);
    whole.length = Position(bundle.ranges.movie_length);
    return Bundle{std::move(dependencies), std::move(whole)};
}
Bundle ReadBundle(const std::filesystem::path &path, const Limits &limits)
{
    return OpenBundle(path, true, limits).value();
}
std::optional<Bundle> ProbeBundle(const std::filesystem::path &path, const Limits &limits)
{
    return OpenBundle(path, false, limits);
}
std::optional<Bundle> OpenBundle(const std::filesystem::path &path, bool required, const Limits &limits)
{
    return RangeInput::OpenBundle(path, limits, required);
}
Package ReadPackage(const Range &archive, const Limits &limits)
{
    Zip zip(archive);
    const PackageContents contents(zip, limits);
    const auto &native = contents.value;
    Package package;
    package.name = native.name;
    package.author = native.author;
    package.shortName = native.short_name;
    for (std::size_t i = 0; i < native.field_count; ++i)
        package.metadata.emplace(native.fields[i].key, native.fields[i].value);
    package.members.reserve(native.member_count);
    for (std::size_t i = 0; i < native.member_count; ++i)
    {
        const auto &member = native.members[i];
        package.members.push_back({member.name, PackageSize(member.bytes), member.index});
    }
    return package;
}
void Copy(const Range &range, const std::filesystem::path &output)
{
    const auto destination = fs::weakly_canonical(output);
    std::error_code ec;
    Require(fs::weakly_canonical(range.file) != destination && !fs::equivalent(range.file, destination, ec),
            "Cannot overwrite v3dmm source data");
    RangeInput input(range);
    const auto reader = input.VmmReader();
    SaveAtomically(destination, [&](const fs::path &candidate) {
        const auto status = mm_vmm_copy_file(candidate.u8string().c_str(), &reader);
        Require(status == MM_VMM_OK, mm_vmm_error(status));
    });
}

WorkingFiles CreateWorkingFiles(const std::filesystem::path &parent, const char *prefix)
{
    MMVmmResult status;
    WorkingFiles work(mm_vmm_work_create(parent.u8string().c_str(), prefix, &status), mm_vmm_work_close);
    if (status == MM_VMM_NO_MEMORY)
        throw std::bad_alloc();
    Require(bool(work), "Cannot create a private movie content directory");
    return work;
}

std::filesystem::path StageWorkingMovie(MMVmmWork &work, const Range &movie)
{
    RangeInput input(movie);
    const auto reader = input.VmmReader();
    const char *path = nullptr;
    const auto status = mm_vmm_work_stage_movie(&work, &reader, &path);
    if (status == MM_VMM_NO_MEMORY)
        throw std::bad_alloc();
    Require(status == MM_VMM_OK, mm_vmm_error(status));
    return std::filesystem::u8path(path);
}

std::filesystem::path PrepareWorkingMovie(WorkingFiles &work, const std::filesystem::path &parent, const char *prefix,
                                          const Range &movie)
{
    RangeInput input(movie);
    const auto reader = input.VmmReader();
    auto *owner = work.get();
    const char *path = nullptr;
    const auto status = mm_vmm_work_prepare_movie(&owner, parent.u8string().c_str(), prefix, &reader, &path);
    if (status == MM_VMM_NO_MEMORY)
        throw std::bad_alloc();
    Require(status == MM_VMM_OK, mm_vmm_error(status));
    if (!work)
        work.reset(owner);
    return std::filesystem::u8path(path);
}

std::map<std::string, std::filesystem::path> Materialize(const Range &archive, const std::filesystem::path &directory,
                                                         const Limits &limits)
{
    return Materialize(archive, directory, limits, {});
}
std::map<std::string, std::filesystem::path> Materialize(const Range &archive, const std::filesystem::path &directory,
                                                         const Limits &limits,
                                                         const std::function<void(const char *)> &record)
{
    Zip zip(archive);
    const PackageContents contents(zip, limits);
    struct Output
    {
        const fs::path &directory;
        const std::function<void(const char *)> &record;
        std::map<std::string, fs::path> result;
        std::exception_ptr error;
        static int Report(void *context, const MMVxpMember *member, const char *filename)
        {
            auto &out = *static_cast<Output *>(context);
            try
            {
                out.result.emplace(member->name, out.directory / filename);
                if (out.record)
                    out.record(filename);
                return 1;
            }
            catch (...) { out.error = std::current_exception(); return 0; }
        }
    } out{directory, record, {}, {}};
    const auto path = fs::absolute(directory.empty() ? fs::path(".") : directory).u8string();
    const auto status = mm_vxp_zip_materialize(zip.zip, &contents.value, path.c_str(), Output::Report, &out);
    if (out.error)
        std::rethrow_exception(out.error);
    Require(status == MM_VXP_OK, mm_vxp_error(status));
    return std::move(out.result);
}

void WriteBundle(const Range &movie, const std::vector<Dependency> &dependencies, const std::filesystem::path &output)
{
    Require(!dependencies.empty() && dependencies.size() <= MM_VMM_OUTPUT_ENTRY_LIMIT,
            mm_vmm_error(MM_VMM_OUTPUT_COUNT));
    WriteBundle(movie, *RetainDependencies(dependencies), output);
}

void WriteBundle(const Range &movie, const MMVmmDependencyList &dependencies, const std::filesystem::path &output)
{
    WriteRetained(movie, dependencies, nullptr, output);
}

void WriteStoryboardBundle(const Range &movie, const std::vector<Dependency> &dependencies, const Dependency &replacement,
                           const std::filesystem::path &output)
{
    WriteStoryboardBundle(movie, *RetainDependencies(dependencies), replacement, output);
}

void WriteStoryboardBundle(const Range &movie, const MMVmmDependencyList &dependencies, const Dependency &replacement,
                           const std::filesystem::path &output)
{
    const auto &archive = replacement.archive;
    const auto source = RangeInput::RetainArchive(archive);
    const auto storyboard = RetainedRow(replacement.name, archive, source.get());
    WriteRetained(movie, dependencies, &storyboard, output);
}

void WriteStoryboardCandidate(const fs::path &movie, const MMVmmDependencyList &dependencies,
                              const Dependency &replacement, const fs::path &candidate,
                              const fs::path &destination)
{
    const auto source = RangeInput::RetainArchive(replacement.archive);
    const auto storyboard = RetainedRow(replacement.name, replacement.archive, source.get());
    PublicationChecks checks;
    const auto hooks = checks.Hooks();
    checks.Check(mm_vmm_write_movie_candidate(movie.u8string().c_str(), candidate.u8string().c_str(),
                 destination.u8string().c_str(), &dependencies, &storyboard, &hooks));
}
} // namespace MM::V3dmm
