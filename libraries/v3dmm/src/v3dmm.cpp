// Licensed under the MIT License.
#include "mm/v3dmm.h"
#include "mm/native_input.h"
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

struct Range::InputFile
{
    MMNativeInput value{};
    ~InputFile() { mm_native_input_close(&value); }
};

class RangeInput
{
    Range range;
    MMNativeInputRange view{};

  public:
    static std::optional<Bundle> OpenBundle(const fs::path &, const Limits &, bool required);
    static Range OpenFile(const fs::path &path)
    {
        Range whole(fs::absolute(path));
        auto input = std::make_shared<Range::InputFile>();
        if (!mm_native_input_open(&input->value, whole.file.u8string().c_str()))
            return {};
        whole.length = Position(input->value.length);
        whole.input = std::move(input);
        return whole;
    }
    explicit RangeInput(Range source) : range(std::move(source))
    {
        if (!range.input)
            range.input = OpenFile(range.file).input;
        Require(range.input && mm_native_input_range(&range.input->value, Wide(range.offset), Wide(range.length), &view),
                "Invalid v3dmm file range");
    }
    MMVmmReader VmmReader()
    {
        return {&view, view.length, mm_native_input_read_at};
    }
    MMZipResult OpenZip(MMZip **zip)
    {
        return mm_zip_open_range(&view, zip);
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

    std::string MemberName(MMU32 index) const
    {
        const auto length = mm_zip_name(zip, index, nullptr, 0);
        std::string name(length, '\0');
        if (length && mm_zip_name(zip, index, name.data(), length) == length) name.pop_back();
        return name;
    }
};

struct PackageContents
{
    MMVxpPackage value{};
    PackageContents(Zip &zip, const Limits &limits)
    {
        const MMVxpLimits budget = {limits.members, PackageSize(limits.memberBytes), PackageSize(limits.expandedBytes)};
        MMU32 failed;
        const auto status = mm_vxp_zip_package(zip.zip, &budget, &value, &failed);
        if (status == MM_VXP_OK) return;
        std::string message = mm_vxp_error(status);
        const auto name = zip.MemberName(failed);
        if (!name.empty()) message += ": " + name;
        throw std::runtime_error(message);
    }
    ~PackageContents() { mm_vxp_dispose(&value); }
    PackageContents(const PackageContents &) = delete;
    PackageContents &operator=(const PackageContents &) = delete;
};

struct RetainedInputs
{
    const fs::path &destination;
    std::exception_ptr error;

    static MMVmmResult Open(void *context, const MMVmmRetainedDependency *row, void **handle, MMVmmReader *reader) noexcept
    {
        auto &self = *static_cast<RetainedInputs *>(context);
        try
        {
            auto archive = DependencyArchive(*row);
            Require(fs::weakly_canonical(archive.file) != self.destination, "Cannot overwrite an expansion archive");
            auto source = std::make_unique<RangeInput>(std::move(archive));
            *reader = source->VmmReader();
            *handle = source.release();
            return MM_VMM_OK;
        }
        catch (...)
        {
            self.error = std::current_exception();
            return MM_VMM_READ_FAILED;
        }
    }

    static int Inspect(void *context, const MMVmmRetainedDependency *row, int *storyboard) noexcept
    {
        auto &self = *static_cast<RetainedInputs *>(context);
        try
        {
            Zip zip(DependencyArchive(*row));
            const PackageContents contents(zip, Limits{});
            *storyboard = mm_vxp_is_storyboard_package(&contents.value);
            return 1;
        }
        catch (...)
        {
            self.error = std::current_exception();
            return 0;
        }
    }
};

MMVmmRetainedDependency RetainedRow(const std::string &name, const Range &range, void *archive)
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

void ReleaseArchive(void *archive)
{
    delete static_cast<Range *>(archive);
}

void WriteRetained(const Range &movie, const MMVmmDependencyList &dependencies, const MMVmmRetainedDependency *storyboard,
                   const fs::path &output)
{
    const auto canonical = fs::weakly_canonical(output);
    Require(fs::weakly_canonical(movie.file) != canonical, "Cannot overwrite working movie");
    RetainedInputs host{canonical, {}};
    const MMVmmRetainedInputs sources{&host, RetainedInputs::Open,
        [](void *, void *handle) { delete static_cast<RangeInput *>(handle); }, RetainedInputs::Inspect};
    RangeInput input(movie);
    const auto reader = input.VmmReader();
    const auto status = mm_vmm_write_retained_file(output.u8string().c_str(), &reader, &dependencies, storyboard, &sources);
    if (host.error)
        std::rethrow_exception(host.error);
    Require(status == MM_VMM_OK, mm_vmm_error(status));
}
} // namespace

DependencyList CreateDependencies()
{
    DependencyList list(mm_vmm_dependency_list_create(ReleaseArchive), mm_vmm_dependency_list_close);
    if (!list)
        throw std::bad_alloc();
    return list;
}

void AppendDependency(MMVmmDependencyList &list, const std::string &name, const Range &archive)
{
    auto source = archive.file.empty() && !archive.length ? nullptr : std::make_unique<Range>(archive);
    const auto row = RetainedRow(name, archive, source.get());
    if (!mm_vmm_dependency_list_append(&list, &row))
        throw std::bad_alloc();
    source.release();
}

Range DependencyArchive(const MMVmmRetainedDependency &row)
{
    auto archive = row.archive ? *static_cast<const Range *>(row.archive) : Range{};
    archive.offset = Position(row.archive_offset);
    archive.length = Position(row.archive_length);
    return archive;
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
    whole.input = std::make_shared<Range::InputFile>();
    const MMVmmInputArchives archives{&whole,
        [](void *context, MMWide offset, MMWide length, void **archive) noexcept -> MMVmmResult {
            try
            {
                auto range = std::make_unique<Range>(*static_cast<const Range *>(context));
                range->offset = Position(offset);
                range->length = Position(length);
                *archive = range.release();
                return MM_VMM_OK;
            }
            catch (...) { return MM_VMM_NO_MEMORY; }
        }, ReleaseArchive};
    MMVmmRetainedBundle bundle{};
    const auto status = mm_vmm_open_retained_file(whole.file.u8string().c_str(), &whole.input->value,
                                                 limits.dependencies, required, &archives, &bundle);
    if (status == MM_VMM_NOT_BUNDLE)
        return std::nullopt;
    if (status != MM_VMM_OK)
        throw std::runtime_error(mm_vmm_error(status));
    DependencyList dependencies(bundle.dependencies, mm_vmm_dependency_list_close);
    whole.offset = Position(bundle.movie_offset);
    whole.length = Position(bundle.movie_length);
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
    auto archive = replacement.archive;
    const auto storyboard = RetainedRow(replacement.name, archive, &archive);
    WriteRetained(movie, dependencies, &storyboard, output);
}
} // namespace MM::V3dmm
