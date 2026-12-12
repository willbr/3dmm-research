#ifndef MARCUS_ARCHIVE_DIAGNOSTICS_H
#define MARCUS_ARCHIVE_DIAGNOSTICS_H

#include "archive_file.h"

#ifdef __cplusplus
extern "C" {
#endif

const char *marcus_scene_archive_error(int status);
const char *marcus_movie_source_error(int status);
const char *marcus_scene_frame_error(int status);
const char *marcus_actor_author_error(int status, int detail);
const char *marcus_actor_appearance_error(const MarcusArchiveActorResult *);
const char *marcus_archive_clipboard_error(const MarcusClipboardError *);
const char *marcus_archive_actor_copy_error(const MarcusArchiveCopyResult *);
const char *marcus_archive_caption_error(int status);
const char *marcus_caption_catalog_error(int status, int detail);
const char *marcus_reframe_error(int status);
const char *marcus_archive_text_name_error(int status);

#ifdef __cplusplus
}
#endif
#endif
