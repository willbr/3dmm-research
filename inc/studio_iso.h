/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef STUDIO_ISO_H
#define STUDIO_ISO_H
#include "mm/native_iso_discovery.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* An empty command-line request permits environment selection and adjacent-ISO discovery. */
int studio_iso_set_request(const void *path, size_t length, unsigned unit);
MMNativeIsoStatus studio_iso_status(void);
extern const MMSourceRootMedia studio_iso_root_media;

#ifdef __cplusplus
}
#endif
#endif
