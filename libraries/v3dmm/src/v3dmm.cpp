// Licensed under the MIT License.
#include "mm/v3dmm.h"
#include "mm/native_input.h"
#include "mm/vmm_dependencies.h"
#include "mm/vmm_wire.h"
#include "mm/vxp_zip.h"
#include <exception>
#include <fstream>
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
    MMZipInput ZipReader()
    {
        return {&view, {view.length.low, static_cast<MMU32>(view.length.high)},
            [](void *context, MMZipSize offset, void *bytes, std::size_t count) {
                return mm_native_input_read_at(context, {offset.low, mm_signed_word(offset.high)}, bytes, count);
            }};
    }
};

namespace
{
void Transfer(RangeInput &input, std::ostream &output)
{
    const auto reader = input.VmmReader();
    const MMVmmTransfer transfer{&output, [](void *context, const void *bytes, std::size_t count) -> int {
        try { return bool(static_cast<std::ostream *>(context)->write(static_cast<const char *>(bytes), count)); }
        catch (...) { return 0; }
    }, nullptr};
    const auto status = mm_vmm_transfer(&reader, {}, reader.length, &transfer);
    Require(status == MM_VMM_OK, mm_vmm_error(status));
}
void Transfer(const Range &range, std::ostream &output)
{
    RangeInput input(range);
    Transfer(input, output);
}

struct BundleOutput
{
    const Range &movie;
    const std::vector<Dependency> &dependencies;
    const fs::path &destination;
    std::ofstream stream;
    std::exception_ptr error;

    template<class Action> int Attempt(Action action) noexcept
    {
        try { action(); return 1; }
        catch (...) { error = std::current_exception(); return 0; }
    }
    static int Begin(void *context)
    {
        auto &out = *static_cast<BundleOutput *>(context);
        return out.Attempt([&] {
            out.stream.open(out.destination, std::ios::binary | std::ios::trunc);
            Require(bool(out.stream), "Cannot create VMM output");
        });
    }
    static int Write(void *context, const void *bytes, std::size_t count)
    {
        auto &out = *static_cast<BundleOutput *>(context);
        return out.Attempt([&] {
            Require(bool(out.stream.write(static_cast<const char *>(bytes), std::streamsize(count))),
                    "Cannot write v3dmm data");
        });
    }
    static int CopyArchive(void *context, std::size_t entry)
    {
        auto &out = *static_cast<BundleOutput *>(context);
        return out.Attempt([&] { Transfer(out.dependencies[entry].archive, out.stream); });
    }
    static int CopyMovie(void *context)
    {
        auto &out = *static_cast<BundleOutput *>(context);
        return out.Attempt([&] { Transfer(out.movie, out.stream); });
    }
};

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
        const auto source = input.ZipReader();
        const auto status = mm_zip_open(&source, &zip);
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
    SaveAtomically(destination, [&](const fs::path &candidate) {
        std::ofstream stream(candidate, std::ios::binary | std::ios::trunc);
        Require(bool(stream), "Cannot create v3dmm output");
        Transfer(input, stream);
        stream.close();
        Require(bool(stream), "Cannot finish v3dmm output");
    });
}
std::map<std::string, std::filesystem::path> Materialize(const Range &archive, const std::filesystem::path &directory,
                                                         const Limits &limits)
{
    Zip zip(archive);
    const PackageContents contents(zip, limits);
    struct Output
    {
        MMZip *zip;
        const fs::path &directory;
        std::map<std::string, fs::path> result;
        std::exception_ptr error;
        static int Sink(void *context, MMZipSize, const void *bytes, size_t count)
        {
            try
            {
                auto &out = *static_cast<std::ofstream *>(context);
                return bool(out.write(static_cast<const char *>(bytes), std::streamsize(count)));
            }
            catch (...) { return 0; }
        }
        static int Write(void *context, const MMVxpMember *member, const char *filename)
        {
            auto &out = *static_cast<Output *>(context);
            try
            {
                auto path = out.directory / filename;
                Require(!fs::exists(path), "VXP extraction target already exists");
                std::ofstream stream(path, std::ios::binary);
                Require(bool(stream), "Cannot create VXP content file");
                Require(mm_zip_extract(out.zip, member->index, Sink, &stream) != 0,
                        "Cannot extract VXP content (data or CRC error)");
                stream.close();
                Require(bool(stream), "Cannot finish VXP content file");
                out.result.emplace(member->name, path);
                return 1;
            }
            catch (...) { out.error = std::current_exception(); return 0; }
        }
    } out{zip.zip, directory, {}, {}};
    if (!mm_vxp_materialize(&contents.value, Output::Write, &out))
        std::rethrow_exception(out.error);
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
    for (const auto &dependency : dependencies)
    {
        Require(dependency.archive.length <= UINT32_MAX, mm_vmm_error(MM_VMM_OUTPUT_ENTRY));
        if (dependency.archive.length)
            Require(fs::weakly_canonical(dependency.archive.file) != canonical, "Cannot overwrite an expansion archive");
        entries.push_back({dependency.name.data(), dependency.name.size(), static_cast<MMU32>(dependency.archive.length), {}});
    }
    BundleOutput writer{movie, dependencies, output, {}, {}};
    const MMVmmWriter output_stream = {&writer, BundleOutput::Begin, BundleOutput::Write,
        BundleOutput::CopyArchive, BundleOutput::CopyMovie};
    const auto status = mm_vmm_write(&output_stream, entries.data(), entries.size());
    if (writer.error) std::rethrow_exception(writer.error);
    Require(status == MM_VMM_OK, mm_vmm_error(status));
    writer.stream.close();
    Require(bool(writer.stream), "Cannot finish VMM output");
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
