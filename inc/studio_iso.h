/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef STUDIO_ISO_H
#define STUDIO_ISO_H
#include "mm/native_iso_discovery.h"
#include "mm/string_value.h"
#include <cstddef>
namespace StudioContent
{
// Native command-line path; an empty request permits adjacent-ISO discovery.
void SetISORequest(const void *path, std::size_t length, unsigned unit);
bool HasISORequest();
// Return one with a prepared native root, zero if absent, or minus one on failure.
int PrepareISO(bool automaticDiscovery, const MMStringValue *root);
MMNativeIsoStatus CurrentISO();
} // namespace StudioContent
#endif
