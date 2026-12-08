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
    Range Slice(MMWide offset, MMWide length) const
    {
        Range slice = range;
        slice.offset += Position(offset);
        slice.length = Position(length);
        return slice;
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

struct StoryboardInspection
{
    const std::vector<Dependency> &dependencies;
    std::exception_ptr error;
    static int Inspect(void *context, std::size_t slot, int *storyboard)
    {
        auto &self = *static_cast<StoryboardInspection *>(context);
        try
        {
            Zip zip(self.dependencies[slot].archive);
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
} // namespace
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
namespace
{
std::optional<Bundle> ReadBundleFile(const std::filesystem::path &path, const Limits &limits, bool required)
{
    auto whole = RangeInput::OpenFile(path);
    if (whole.file.empty() && !required)
        return std::nullopt;
    Require(!whole.file.empty(), "Cannot open VMM input");
    RangeInput input(std::move(whole));
    const auto reader = input.VmmReader();
    struct Directory
    {
        MMVmmDirectory value{};
        ~Directory() { mm_vmm_dispose(&value); }
    } directory;
    const auto status = required ? mm_vmm_read(&reader, limits.dependencies, &directory.value)
                                 : mm_vmm_read_input(&reader, limits.dependencies, &directory.value);
    if (status == MM_VMM_NOT_BUNDLE)
        return std::nullopt;
    Require(status == MM_VMM_OK, mm_vmm_error(status));
    Bundle bundle;
    bundle.dependencies.reserve(directory.value.count);
    for (std::size_t i = 0; i < directory.value.count; ++i)
    {
        const auto &entry = directory.value.entries[i];
        auto archive = input.Slice(entry.archive_offset, Wide(entry.archive_length));
        bundle.dependencies.push_back({std::string(entry.name, entry.name_length), std::move(archive)});
    }
    bundle.movie = input.Slice(directory.value.movie_offset, directory.value.movie_length);
    return bundle;
}
} // namespace
Bundle ReadBundle(const std::filesystem::path &path, const Limits &limits)
{
    return ReadBundleFile(path, limits, true).value();
}
std::optional<Bundle> ProbeBundle(const std::filesystem::path &path, const Limits &limits)
{
    return ReadBundleFile(path, limits, false);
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
    const auto canonical = fs::weakly_canonical(output);
    Require(fs::weakly_canonical(movie.file) != canonical, "Cannot overwrite working movie");
    std::vector<MMVmmEntry> entries;
    entries.reserve(dependencies.size());
    std::vector<std::optional<RangeInput>> sources(dependencies.size());
    std::vector<MMVmmReader> archives(dependencies.size());
    for (std::size_t i = 0; i < dependencies.size(); ++i)
    {
        const auto &dependency = dependencies[i];
        Require(dependency.archive.length <= UINT32_MAX, mm_vmm_error(MM_VMM_OUTPUT_ENTRY));
        if (dependency.archive.length)
        {
            Require(fs::weakly_canonical(dependency.archive.file) != canonical, "Cannot overwrite an expansion archive");
            archives[i] = sources[i].emplace(dependency.archive).VmmReader();
        }
        entries.push_back({dependency.name.data(), dependency.name.size(), static_cast<MMU32>(dependency.archive.length), {}});
    }
    RangeInput input(movie);
    const auto reader = input.VmmReader();
    const auto status = mm_vmm_write_file(output.u8string().c_str(), &reader, entries.data(), archives.data(), entries.size());
    Require(status == MM_VMM_OK, mm_vmm_error(status));
}

void WriteStoryboardBundle(const Range &movie, const std::vector<Dependency> &dependencies, const Dependency &replacement,
                           const std::filesystem::path &output)
{
    StoryboardInspection inspection{dependencies, {}};
    std::vector<MMVmmEntry> entries;
    entries.reserve(dependencies.size());
    for (const auto &dependency : dependencies)
        entries.push_back({dependency.name.c_str(), dependency.name.size(), dependency.archive.length ? 1U : 0U, {}});
    std::vector<std::size_t> slots(entries.size() + 1);
    std::size_t selected;
    const auto status = mm_vmm_save_storyboard_dependencies(entries.data(), entries.size(), StoryboardInspection::Inspect,
                                                            &inspection, slots.data(), &selected);
    if (inspection.error) std::rethrow_exception(inspection.error);
    Require(status == MM_VMM_DEPENDENCIES_OK, "Cannot plan storyboard dependencies");
    std::vector<Dependency> outputEntries;
    outputEntries.reserve(selected);
    for (std::size_t i = 0; i < selected; ++i)
        outputEntries.push_back(slots[i] == MM_VMM_SAVE_STORYBOARD ? replacement : dependencies[slots[i]]);
    WriteBundle(movie, outputEntries, output);
}
} // namespace MM::V3dmm
