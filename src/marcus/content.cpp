#include "content.h"
#include "movie_input.h"
#include "movie_open.h"
#include "stock_mounts.h"
#include "mm/vmm_dependencies.h"
#include "mm/vxp_admission.h"
#include <cstdlib>
#include <memory>
#include <stdexcept>

namespace fs = std::filesystem;

namespace
{
[[noreturn]] void ThrowDiagnostic(char *text)
{
    const std::unique_ptr<char, decltype(&std::free)> message(text, std::free);
    if (!message)
        throw std::bad_alloc();
    throw std::runtime_error(message.get());
}
}

struct MarcusContent::Impl
{
    MarcusMovieOpenInput input{};
    char *catalogDirectory = nullptr;
    MMVxpLazyCatalog packages{};
    ~Impl()
    {
        marcus_movie_open_input_close(&input);
        mm_vxp_lazy_catalog_close(&packages);
        std::free(catalogDirectory);
    }
};
MarcusContent::MarcusContent(const std::string &input, const std::string &baseDirectory)
    : MarcusContent(MarcusFileFromPath(fs::u8path(input)).get(), baseDirectory)
{
}

MarcusContent::MarcusContent(const MarcusFileLease *input, const std::string &baseDirectory) : impl(new Impl)
{
    const auto base = baseDirectory.empty() ? fs::path{} : fs::absolute(fs::u8path(baseDirectory));
    const auto directory = base.u8string(), adjacent = base.parent_path().u8string();
    char *diagnostic = nullptr;
    if (!marcus_mount_stock(files.Handle(), directory.c_str(), adjacent.c_str(), &impl->catalogDirectory, &diagnostic))
        ThrowDiagnostic(diagnostic);
    MMVxpPrivateAdmission admission{files.Handle(), &impl->packages, impl->catalogDirectory, nullptr};
    const MarcusMovieInputServices services{&admission, mm_vxp_admit_private_packages};
    const auto result = marcus_movie_open_input(&impl->input, input, &services);
    if (admission.diagnostic) ThrowDiagnostic(admission.diagnostic);
    if (result == MM_VMM_NO_MEMORY) throw std::bad_alloc();
    if (result != MM_VMM_OK) throw std::runtime_error(mm_vmm_error(result));
}
MarcusContent::~MarcusContent() = default;

MarcusFileLease *MarcusContent::Selected() const noexcept { return impl->input.selected; }
const MarcusFileLease *MarcusContent::Archive() const noexcept { return impl->input.archive; }
bool MarcusContent::IsBundled() const noexcept { return impl->input.bundled != 0; }

void MarcusContent::PrepareSource(std::string_view name)
{
    auto &input = impl->input;
    char *diagnostic = nullptr;
    if (!mm_vxp_prepare_movie_source(files.Handle(), &impl->packages, impl->catalogDirectory, input.dependencies,
                                    name.data(), name.size(), input.bundled, &input.defaults_loaded, &diagnostic))
        ThrowDiagnostic(diagnostic);
}

bool MarcusContent::HasEmbeddedDependencies() const
{
    return mm_vmm_dependency_list_has_embedded(impl->input.dependencies) != 0;
}

const MMVmmDependencyList &MarcusContent::Dependencies() const
{
    return *impl->input.dependencies;
}
