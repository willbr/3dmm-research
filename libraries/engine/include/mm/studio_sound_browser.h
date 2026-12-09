#ifndef MM_ENGINE_STUDIO_SOUND_BROWSER_H
#define MM_ENGINE_STUDIO_SOUND_BROWSER_H

#include "filename_value.h"
#include "frame_sound.h"
#include "movie_sound.h"
#include "sound_resource.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioSoundFileKind
{
    MM_STUDIO_SOUND_FILE_MOVIE, MM_STUDIO_SOUND_FILE_WAVE, MM_STUDIO_SOUND_FILE_MIDI
} MMStudioSoundFileKind;

typedef enum MMStudioSoundBrowserEffect
{
    MM_STUDIO_SOUND_BROWSER_FIND_VIEW, MM_STUDIO_SOUND_BROWSER_ENSURE_CACHE,
    MM_STUDIO_SOUND_BROWSER_READ_BUTTON, MM_STUDIO_SOUND_BROWSER_QUEUE_PLAY_ONCE, MM_STUDIO_SOUND_BROWSER_SET_TOOL_TAG,
    MM_STUDIO_SOUND_BROWSER_PLAY_PREVIEW,
    MM_STUDIO_SOUND_BROWSER_BUSY, MM_STUDIO_SOUND_BROWSER_HIGHLIGHT_COPY,
    MM_STUDIO_SOUND_BROWSER_ADD_FILE_ENTRY, MM_STUDIO_SOUND_BROWSER_OPEN_MOVIE,
    MM_STUDIO_SOUND_BROWSER_REPORT_OPEN_FAILURE, MM_STUDIO_SOUND_BROWSER_NO_MATCHING_SOUNDS, MM_STUDIO_SOUND_BROWSER_LAUNCH_IMPORT,
    MM_STUDIO_SOUND_BROWSER_LIST_COUNT, MM_STUDIO_SOUND_BROWSER_READ_ROW, MM_STUDIO_SOUND_BROWSER_REMOVE_ROW,
    MM_STUDIO_SOUND_BROWSER_SET_NAME_INDEX, MM_STUDIO_SOUND_BROWSER_ADD_ARCHIVE_ENTRY, MM_STUDIO_SOUND_BROWSER_CONFIRM_DELETE,
    MM_STUDIO_SOUND_BROWSER_INVALIDATE, MM_STUDIO_SOUND_BROWSER_CLOSE, MM_STUDIO_SOUND_BROWSER_READ_TOOL_TAG,
    MM_STUDIO_SOUND_BROWSER_FIND_TOOL_ROW, MM_STUDIO_SOUND_BROWSER_REDRAW_AFTER_DELETE
} MMStudioSoundBrowserEffect;

enum { MM_STUDIO_SOUND_LOOP_BUTTON, MM_STUDIO_SOUND_ATTACH_BUTTON, MM_STUDIO_SOUND_ONCE_BUTTON };
enum { MM_STUDIO_SOUND_BUTTON_MISSING, MM_STUDIO_SOUND_BUTTON_IDLE, MM_STUDIO_SOUND_BUTTON_SELECTED };

typedef struct MMStudioSoundBrowserRequest
{
    MMTag tag;
    MMResourceCache *resources;
    MMFrameSoundRequest preview;
    void *button;
    MMI32 style;
    int value;
    long index, name_index;
    MMU32 row_number;
    const MMStringValue *name; /* Borrowed during ADD_FILE_ENTRY and ADD_ARCHIVE_ENTRY. */
} MMStudioSoundBrowserRequest;

typedef struct MMStudioSoundBrowserServices
{
    void *context;
    const MMTagServices *tags;
    int (*effect)(void *, MMStudioSoundBrowserEffect, MMStudioSoundBrowserRequest *);
    unsigned name_unit;
    MMSoundLookup lookup;
    MMMovieSoundScope with_sound_save;
    /* Borrows the selected sound file through the browser call. */
    int (*open_sound_file)(void *, MMSoundFileImport *);
} MMStudioSoundBrowserServices;

/* OPEN_MOVIE transfers its published cache reference to the caller.
 * ENSURE_CACHE returns a borrowed working cache. A nonzero busy begin opens
 * a scope and must be balanced even when the callback reports an error. */
int mm_studio_sound_preview(MMI32 source, MMU32 number, MMResourceCache *, const MMStudioSoundBrowserServices *);
int mm_studio_sound_choose(MMI32 style, MMI32 source, MMU32 number, MMResourceCache **,
                           const MMStudioSoundBrowserServices *);
int mm_studio_sound_copy_choice(MMI32 style, MMI32 source, MMU32 number, MMResourceCache *,
                                const MMStudioSoundBrowserServices *);
int mm_studio_sound_choose_file(MMI32 style, MMStudioSoundFileKind, const MMFilenameValue *,
                               const MMFilenameValueHost *, const MMStudioSoundBrowserServices *);

/* LIST_COUNT publishes the total row count in index. READ_ROW publishes
 * row_number and name_index for that index. REMOVE_ROW removes the row and
 * its label. SET_NAME_INDEX updates a remaining row's label reference. */
int mm_studio_sound_refresh(MMI32 style, MMResourceCache *, long stock_count, const MMStudioSoundBrowserServices *);
int mm_studio_sound_delete(MMI32 style, MMResourceCache *, long stock_count, long *selected, long *first,
                           const MMStudioSoundBrowserServices *);

#ifdef __cplusplus
}
#endif
#endif
