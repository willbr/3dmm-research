#ifndef MM_PREVIEW_DRAFT_H
#define MM_PREVIEW_DRAFT_H
#include "mm/actor_persistence.h"
#include "mm/material_resource.h"
#include "mm/native_archive_file.h"
#include "mm/preview_live.h"

#ifdef __cplusplus
extern "C" {
#endif

int mm_preview_store_actor_tracks(const char *, const MMPrivateArchiveProfile *, MMU32 creator,
                                  const MMActorTrack *, int with_route);
struct MMPreviewSession;
struct MMPreviewActorSoundDraft;
struct MMMovieSoundArchiveEdit;
struct MMMovieTimingCue;
int mm_preview_store_actor_sound_draft(const char *, const MMPrivateArchiveProfile *, MMU32 creator,
    struct MMPreviewSession *, MMU32 scene, const struct MMMovieSoundArchiveEdit *, const struct MMMovieTimingCue *,
    size_t occurrence, struct MMPreviewActorSoundDraft *);

typedef struct MMPreviewMaterialSource
{
    MMI32 object, source;
    MMU32 number;
    int preset;
} MMPreviewMaterialSource;

typedef struct MMPreviewTextDraft
{
    struct MMPreviewSession *session;
    const char *path;
    const MMPrivateArchiveProfile *profile;
    MMU32 creator;
} MMPreviewTextDraft;

enum
{
    MM_PREVIEW_DRAFT_OK, MM_PREVIEW_DRAFT_MATERIAL_READ, MM_PREVIEW_DRAFT_MATERIAL_INVALID,
    MM_PREVIEW_DRAFT_MATERIAL_FETCH, MM_PREVIEW_DRAFT_MATERIAL_PATH, MM_PREVIEW_DRAFT_MATERIAL_WRITE,
    MM_PREVIEW_DRAFT_MATERIAL_SAVE, MM_PREVIEW_DRAFT_FONT_SOURCE, MM_PREVIEW_DRAFT_FONT_WRITE,
    MM_PREVIEW_DRAFT_FONT_MISSING, MM_PREVIEW_DRAFT_FONT_SAVE
};

int mm_preview_read_text_material(struct MMPreviewSession *, const MMPreviewMaterialSource *, MMMaterialAppearance *);
int mm_preview_store_text_material(const MMPreviewTextDraft *, const MMPreviewMaterialSource *, const MMMaterialAppearance *);
int mm_preview_bind_text_font(const MMPreviewTextDraft *, MMI32 source, MMU32 font);
/* Complete a staged text preview. A null appearance copies the live or
 * default appearance. Publish the private file only if both saves succeed. */
int mm_preview_store_text_preview(const MMPreviewTextDraft *, const MMPreviewMaterialSource *, const MMMaterialAppearance *,
                                  MMI32 font_source, MMU32 font);

#ifdef __cplusplus
}
#endif
#endif
