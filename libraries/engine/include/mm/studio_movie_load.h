#ifndef MM_ENGINE_STUDIO_MOVIE_LOAD_H
#define MM_ENGINE_STUDIO_MOVIE_LOAD_H
#include "types.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef enum MMStudioMovieLoadResult
{
    MM_STUDIO_MOVIE_LOAD_FAILED, MM_STUDIO_MOVIE_LOADED, MM_STUDIO_MOVIE_LOAD_CANCELED
} MMStudioMovieLoadResult;

typedef enum MMStudioMovieLoadEffect
{
    MM_STUDIO_MOVIE_HAS_CURRENT, MM_STUDIO_MOVIE_QUERY_CLOSE, MM_STUDIO_MOVIE_FLUSH,
    MM_STUDIO_MOVIE_KEEP_LIGHTS, MM_STUDIO_MOVIE_CREATE, MM_STUDIO_MOVIE_BUSY,
    MM_STUDIO_MOVIE_BIND, MM_STUDIO_MOVIE_NEW_VIEW, MM_STUDIO_MOVIE_SET_TITLE,
    MM_STUDIO_MOVIE_SET_THUMB_PALETTE, MM_STUDIO_MOVIE_HAS_SCENES,
    MM_STUDIO_MOVIE_SELECT_SCENE, MM_STUDIO_MOVIE_ENABLE_CONTENT_TOOLS,
    MM_STUDIO_MOVIE_BIND_SCROLLBARS, MM_STUDIO_MOVIE_RESET_TOOL, MM_STUDIO_MOVIE_UPDATE_ROLL_CALL,
    MM_STUDIO_MOVIE_OPEN_SETTINGS, MM_STUDIO_MOVIE_REFRESH_TOOLS, MM_STUDIO_MOVIE_COMMIT_CONTAINER,
    MM_STUDIO_MOVIE_DROP_BROWSERS, MM_STUDIO_MOVIE_SHOW_SCENE_TOOLS, MM_STUDIO_MOVIE_ROLL_BACK,
    MM_STUDIO_MOVIE_RETIRE_PREVIOUS, MM_STUDIO_MOVIE_DROP_CANDIDATE, MM_STUDIO_MOVIE_PURGE_FILES,
    MM_STUDIO_MOVIE_DISARM_CAST, MM_STUDIO_MOVIE_FIND_CAST, MM_STUDIO_MOVIE_PICK_FILE,
    MM_STUDIO_MOVIE_PLAY_CAST, MM_STUDIO_MOVIE_FIND_PROJECT, MM_STUDIO_MOVIE_PROJECT_ERROR,
    MM_STUDIO_MOVIE_PROJECT_AUTOSAVE, MM_STUDIO_MOVIE_PROJECT_SAVE_AS, MM_STUDIO_MOVIE_PROJECT_RESULT
} MMStudioMovieLoadEffect;

typedef struct MMStudioMovieLoadServices
{
    void *context;
    int clear_files_before_open;
    int (*effect)(void *, MMStudioMovieLoadEffect, int value);
} MMStudioMovieLoadServices;

/* A negative callback result is a fatal host error. CREATE receives a flag
 * for opening the selected file, or zero for a blank movie. BIND transfers
 * the candidate into Studio and holds the previous movie until commit.
 * ROLL_BACK reverses a partial bind and may also be called after a failed
 * BIND. DROP_CANDIDATE releases only the unbound candidate.
 *
 * A canceled close has its own result so callers can distinguish it from
 * an installed movie. For the legacy cache policy a file open first
 * installs a blank movie and purges the file cache. A failure in the file
 * phase leaves that blank movie available. Adopt uses a supplied candidate. */
int mm_studio_movie_load(int selected_file, const MMStudioMovieLoadServices *);
int mm_studio_movie_adopt(const MMStudioMovieLoadServices *);
int mm_studio_movie_new_command(int show_cast, const MMStudioMovieLoadServices *);
int mm_studio_movie_open_command(const MMStudioMovieLoadServices *);
int mm_studio_movie_project_command(const MMStudioMovieLoadServices *);

#ifdef __cplusplus
}
#endif
#endif
