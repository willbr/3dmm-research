/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef STUDIO_ISO_H
#define STUDIO_ISO_H
#include "studio_content.h"
#include "mm/native_iso_discovery.h"
#include "mm/string_value.h"
namespace StudioContent
{
// Native command-line path; an empty request permits adjacent-ISO discovery.
void SetISORequest(const Text &path);
bool HasISORequest();
// Return one with a prepared native root, zero if absent, or minus one on failure.
int PrepareISO(bool automaticDiscovery, const MMStringValue *root);
MMNativeIsoStatus CurrentISO();
} // namespace StudioContent
#endif
