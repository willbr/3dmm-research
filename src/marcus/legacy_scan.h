#ifndef MARCUS_LEGACY_SCAN_H
#define MARCUS_LEGACY_SCAN_H

#include "mm/types.h"
#include "zb_capture.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* Integer constants consumed by the BRender GPU shaders. */
typedef struct MarcusLegacyScan
{
    MMI32 y[4]; /* Top, middle, bottom, flags (negative for floating point). */
    MMI32 edges[4]; /* Long X/gradient, middle X/top gradient. */
    MMI32 bottom[4]; /* Bottom gradient. */
    MMU32 parameter[4][4]; /* Z, I, U, V: current, dX, dY without carry. */
} MarcusLegacyScan;

void marcus_prepare_scan(const BrRasterTriangle *triangle, MarcusLegacyScan *scan);

#ifdef __cplusplus
}
#endif
#endif
