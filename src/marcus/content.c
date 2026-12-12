#include "content.h"
#include "movie_open.h"
#include "stock_mounts.h"
#include "mm/file_diagnostics.h"
#include "mm/native_content.h"
#include "mm/vxp_admission.h"
#include <stdlib.h>

struct MarcusContent
{
    MarcusMovieOpenInput input;
    MMVfs *files;
    char *catalogue;
    MMVxpLazyCatalog packages;
};

void marcus_content_close(MarcusContent *content)
{
    if (content)
    {
        marcus_movie_open_input_close(&content->input);
        mm_vxp_lazy_catalog_close(&content->packages);
        free(content->catalogue);
        mm_vfs_destroy(content->files);
        free(content);
    }
}

static int mount_stock(MarcusContent *content, const char *base, char **diagnostic)
{
    char *absolute, *adjacent;
    int error, mounted;
    if (!base || !*base)
        return marcus_mount_stock(content->files, "", "", &content->catalogue, diagnostic);
    absolute = mm_native_absolute_path_utf8_result(base, &error);
    if (!absolute)
    {
        if (!mm_file_error_is_memory(error))
            *diagnostic = mm_file_absolute_error(base, error);
        return 0;
    }
    adjacent = mm_native_parent_path_utf8(absolute);
    mounted = adjacent && marcus_mount_stock(content->files, absolute, adjacent, &content->catalogue, diagnostic);
    free(adjacent);
    free(absolute);
    return mounted;
}

MarcusContent *marcus_content_open(const MarcusFileLease *file, const char *directory, char **diagnostic)
{
    MarcusContent *content = calloc(1, sizeof(*content));
    MMVxpPrivateAdmission admission = {0};
    MarcusMovieInputServices services;
    MMVmmResult status;
    *diagnostic = NULL;
    if (!content)
        return NULL;
    content->files = mm_vfs_create_native();
    if (content->files && mount_stock(content, directory, diagnostic))
    {
        admission.files = content->files;
        admission.catalog = &content->packages;
        admission.directory = content->catalogue;
        services.context = &admission;
        services.mount_packages = mm_vxp_admit_private_packages;
        status = marcus_movie_open_input(&content->input, file, &services);
        *diagnostic = admission.diagnostic;
        if (!*diagnostic)
        {
            if (status == MM_VMM_OK)
                return content;
            if (status != MM_VMM_NO_MEMORY)
            {
                const char *message = mm_vmm_error(status);
                *diagnostic = mm_diagnostic_join(&message, 1);
            }
        }
    }
    marcus_content_close(content);
    return NULL;
}

int marcus_content_prepare_source(MarcusContent *content, const char *name, size_t bytes, char **diagnostic)
{
    MarcusMovieOpenInput *input = &content->input;
    return mm_vxp_prepare_movie_source(content->files, &content->packages, content->catalogue, input->dependencies,
                                       name, bytes, input->bundled, &input->defaults_loaded, diagnostic);
}

MarcusFileLease *marcus_content_selected(const MarcusContent *content)
{
    return content ? content->input.selected : NULL;
}

const MarcusFileLease *marcus_content_archive(const MarcusContent *content)
{
    return content ? content->input.archive : NULL;
}

int marcus_content_is_bundled(const MarcusContent *content)
{
    return content && content->input.bundled;
}

const MMVmmDependencyList *marcus_content_dependencies(const MarcusContent *content)
{
    return content ? content->input.dependencies : NULL;
}

MMVfs *marcus_content_vfs(const MarcusContent *content)
{
    return content ? content->files : NULL;
}
