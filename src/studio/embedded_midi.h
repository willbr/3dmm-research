/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef STUDIO_EMBEDDED_MIDI_H
#define STUDIO_EMBEDDED_MIDI_H
#include "mm/iso_cache_plan.h"
#ifdef __cplusplus
extern "C"
{
#endif

enum { STUDIO_ISO_ASSET_CAPACITY = 5 };
/* Fill the caller's array in cache manifest order, borrowing the embedded
 * assets for the process lifetime. A missing enabled bank returns zero
 * and leaves the array untouched. */
size_t studio_bundled_iso_assets(MMIsoCacheSupplement *files);

#ifdef __cplusplus
}
#endif
#endif
