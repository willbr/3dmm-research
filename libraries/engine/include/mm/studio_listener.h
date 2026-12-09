#ifndef MM_ENGINE_STUDIO_LISTENER_H
#define MM_ENGINE_STUDIO_LISTENER_H

#include "frame_sound.h"
#include "movie_edit.h"
#include "movie_sound.h"
#include "sound_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioListenerSlot
{
    MM_STUDIO_LISTENER_SPEECH, MM_STUDIO_LISTENER_EFFECT,
    MM_STUDIO_LISTENER_MOTION_SPEECH, MM_STUDIO_LISTENER_MOTION_EFFECT,
    MM_STUDIO_LISTENER_MUSIC, MM_STUDIO_LISTENER_SLOTS
} MMStudioListenerSlot;

typedef enum MMStudioListenerIcon
{
    MM_STUDIO_LISTENER_SINGLE, MM_STUDIO_LISTENER_LOOP, MM_STUDIO_LISTENER_CHAIN,
    MM_STUDIO_LISTENER_MATCH
} MMStudioListenerIcon;

typedef struct MMStudioListenerRow
{
    MMSoundQuery cues;
    MMI32 volume;
} MMStudioListenerRow;

typedef struct MMStudioListener
{
    MMStudioListenerRow rows[MM_STUDIO_LISTENER_SLOTS];
    MMMovieSoundTarget target;
    MMI32 object;
} MMStudioListener;

typedef struct MMStudioListenerServices
{
    void *context;
    MMMovieEditScope with_edit;
    /* The sound name is borrowed until set_name returns. */
    int (*set_name)(void *, MMStudioListenerSlot, const MMStringValue *);
    int (*show_controls)(void *, MMStudioListenerSlot, MMI32 volume, MMStudioListenerIcon);
    int (*stop)(void *);
    int (*play)(void *, const MMFrameSoundRequest *);
    const MMStorageAllocator *allocator;
    const MMTagServices *tags;
    MMSoundLookup lookup;
} MMStudioListenerServices;

/* Start with zeroed state. The scene and optional actor are borrowed
 * for the easel's lifetime. Queries populate a Listener-owned tag list.
 * Callbacks return positive on success, zero for absence or refusal, and
 * negative for fatal errors. Failed initialization releases every list it acquired. */
int mm_studio_listener_init(MMStudioListener *, const MMMovieSoundTarget *, MMI32 object,
                            const MMStudioListenerServices *);
void mm_studio_listener_dispose(MMStudioListener *);
int mm_studio_listener_volume(MMStudioListener *, MMI32 slot, MMI32 volume);
int mm_studio_listener_preview(const MMStudioListener *, MMI32 slot, int play, const MMStudioListenerServices *);
int mm_studio_listener_accept(const MMStudioListener *, const MMStudioListenerServices *);

#ifdef __cplusplus
}
#endif
#endif
