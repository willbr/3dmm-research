// Licensed under the MIT License.
#ifndef MM_V3DMM_H
#define MM_V3DMM_H
#include "mm/vmm_dependencies.h"
#include "mm/vmm_work.h"
#include "mm/vxp_package.h"
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
struct MMVmmSource;
struct MMVmmWriteHooks;
struct MMZip;

namespace MM::V3dmm
{
struct Range
{
    Range() = default;
    Range(const std::filesystem::path &file, std::uint64_t offset = 0, std::uint64_t length = 0);

    std::filesystem::path file;
    std::uint64_t offset = 0, length = 0;

  private:
    // Ranges returned by WholeFile and the bundle reader retain their input.
    std::shared_ptr<MMVmmSource> input;
    friend class RangeInput;
};
struct Dependency
{
    std::string name; // Original legacy bytes, retained on save.
    Range archive;    // A zero length is an external library dependency.
};
using DependencyList = std::unique_ptr<MMVmmDependencyList, decltype(&mm_vmm_dependency_list_close)>;
DependencyList CreateDependencies();
void AppendDependency(MMVmmDependencyList &, const std::string &name, const Range &archive);
Range DependencyArchive(const MMVmmRetainedDependency &);

struct Bundle
{
    DependencyList dependencies;
    Range movie;

    std::size_t DependencyCount() const;
    Dependency DependencyAt(std::size_t slot) const;
};
struct Member
{
    std::string name;
    std::uint64_t bytes = 0;
    unsigned index = 0;
};
struct Package
{
    std::string name, author, shortName;
    std::map<std::string, std::string> metadata;
    // One record per exact filename, selected by original PhysicsFS ZIP lookup.
    // index remains the original central-directory index for extraction/storage.
    std::vector<Member> members;
};
struct Limits
{
    std::uint32_t dependencies = 10000, members = MM_VXP_DEFAULT_MEMBERS;
    std::uint64_t memberBytes = MM_VXP_DEFAULT_MEMBER_BYTES;
    std::uint64_t expandedBytes = std::uint64_t{MM_VXP_DEFAULT_EXPANDED_HIGH} << 32;
};
std::string Fold(std::string text);
std::string Extension(const std::string &name);
Range WholeFile(const std::filesystem::path &path);
Bundle ReadBundle(const std::filesystem::path &path, const Limits &limits = {});
// Empty if the input cannot be opened or lacks a supported VMM signature.
// A recognized bundle with an invalid directory raises a parse error.
std::optional<Bundle> ProbeBundle(const std::filesystem::path &path, const Limits &limits = {});
std::optional<Bundle> OpenBundle(const std::filesystem::path &path, bool required, const Limits &limits = {});
Package ReadPackage(const Range &archive, const Limits &limits = {});
void Copy(const Range &range, const std::filesystem::path &output);
using WorkingFiles = std::unique_ptr<MMVmmWork, decltype(&mm_vmm_work_close)>;
WorkingFiles CreateWorkingFiles(const std::filesystem::path &parent, const char *prefix);
std::filesystem::path StageWorkingMovie(MMVmmWork &, const Range &movie);
std::filesystem::path PrepareWorkingMovie(WorkingFiles &, const std::filesystem::path &parent, const char *prefix,
                                          const Range &movie);
// Extract only recognized chunky content members to caller-owned staging.
// Returns original ZIP member names mapped to materialized paths.
std::map<std::string, std::filesystem::path> Materialize(const Range &archive, const std::filesystem::path &directory,
                                                         const Limits &limits = {});
// Report each closed output by its flat filename before publishing it.
std::map<std::string, std::filesystem::path> Materialize(const Range &archive, const std::filesystem::path &directory,
                                                         const Limits &limits,
                                                         const std::function<void(const char *filename)> &record);
// Writes a complete candidate at an unused path. Publication is the caller's job.
void WriteBundle(const Range &movie, const std::vector<Dependency> &dependencies, const std::filesystem::path &output);
void WriteBundle(const Range &movie, const MMVmmDependencyList &dependencies, const std::filesystem::path &output);
// Preserve authored dependency order and replace generated storyboard packages.
void WriteStoryboardBundle(const Range &movie, const std::vector<Dependency> &dependencies, const Dependency &replacement,
                           const std::filesystem::path &output);
void WriteStoryboardBundle(const Range &movie, const MMVmmDependencyList &dependencies, const Dependency &replacement,
                           const std::filesystem::path &output);
class PublicationChecks
{
  public:
    MMVmmWriteHooks Hooks() noexcept;
    void Check(MMVmmResult status) const;

  private:
    static int SameFile(void *, const char *source, const char *destination) noexcept;
    static void PackageError(void *, MMVxpResult, MMZip *, MMU32) noexcept;
    std::exception_ptr error;
};
void PublishBundle(const std::filesystem::path &movie, const MMVmmDependencyList &dependencies,
                   const std::filesystem::path &destination);
void WriteStoryboardCandidate(const std::filesystem::path &movie, const MMVmmDependencyList &dependencies,
                              const Dependency &replacement, const std::filesystem::path &candidate,
                              const std::filesystem::path &destination);
// Atomically replace destination with a completed adjacent candidate.
void Publish(const std::filesystem::path &candidate, const std::filesystem::path &destination);
// The writer receives an unused path inside an exclusively reserved adjacent
// staging directory. It must close the completed candidate before returning.
void SaveAtomically(const std::filesystem::path &destination,
                    const std::function<void(const std::filesystem::path &)> &write);
} // namespace MM::V3dmm
#endif
