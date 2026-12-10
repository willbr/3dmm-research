#ifndef MARCUS_STORYBOARD_RESOURCE_H
#define MARCUS_STORYBOARD_RESOURCE_H

#include "storyboard_edit_data.h"
#include "mm/vmm_work.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MarcusBoardStage
{
    MMVmmWork *work;
    const char *path;
    MMU32 background;
} MarcusBoardStage;

/* Return a diagnostic on failure and leave the output untouched. On success
 * the caller owns the workspace, which keeps the saved archive path valid. */
const char *marcus_board_stage(const MarcusBoardWire *, const char *resources, const char *content,
                               const char *temporary_parent, MarcusBoardStage *);

#ifdef __cplusplus
}
#endif
#endif
