#ifndef MARCUS_STORYBOARD_EXPORT_H
#define MARCUS_STORYBOARD_EXPORT_H

#include "storyboard_store.h"
#include "mm/native_entropy.h"
#include "mm/vmm_file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusStoryboardPackaging
{
    const char *temporary_parent;
    const char *const *portable_content;
    size_t portable_count;
} MarcusStoryboardPackaging;

struct MarcusArchiveDrafts;
typedef struct MarcusStoryboardExport
{
    const char *inner_movie, *candidate, *destination;
    const MarcusBoardStore *boards;
    const struct MarcusArchiveDrafts *drafts;
    const MMVmmDependencyList *dependencies;
    const MMVmmWriteHooks *write_checks;
    const MarcusStoryboardPackaging *package;
} MarcusStoryboardExport;

typedef struct MarcusStoryboardExportResult
{
    MMVmmResult written;
    MMNativeEntropyResult entropy;
    int entropy_error;
} MarcusStoryboardExportResult;

/* Edit only the private inner movie. The outer transaction publishes the
 * candidate and discards both paths on failure. Return a preparation
 * diagnostic, or NULL and the candidate writer's result. */
const char *marcus_storyboard_export(const MarcusStoryboardExport *, MarcusStoryboardExportResult *);

#ifdef __cplusplus
}
#endif
#endif
