#ifndef MARCUS_STORYBOARD_EXPORT_H
#define MARCUS_STORYBOARD_EXPORT_H

#include "storyboard_store.h"
#include "mm/vmm_file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusStoryboardExport
{
    const char *inner_movie, *candidate, *destination, *temporary_parent;
    const MarcusBoardStore *boards;
    const MMVmmDependencyList *dependencies;
    const char *const *portable_content;
    size_t portable_count;
    const MMVmmWriteHooks *write_checks;
    void *context;
    /* Transfer a rendered board archive. The backing file must remain
     * available until the export closes the archive before the next call. */
    MMPrivateArchive *(*open_board)(void *, const MarcusBoardWire *, MMU32 *background);
    int (*random_words)(void *, MMU32 *, MMU32 *);
} MarcusStoryboardExport;

/* Edit only the private inner movie. The outer transaction publishes the
 * candidate and discards both paths on failure. Return a preparation
 * diagnostic, or NULL and the candidate writer's result. */
const char *marcus_storyboard_export(const MarcusStoryboardExport *, MMVmmResult *written);

#ifdef __cplusplus
}
#endif
#endif
