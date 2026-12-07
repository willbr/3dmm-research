#ifndef MM_ENGINE_STUDIO_MOVIE_LOAD_H
#define MM_ENGINE_STUDIO_MOVIE_LOAD_H
#include "string_value.h"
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

typedef enum MMStudioStartupEffect
{
    MM_STUDIO_STARTUP_CREATE_CLIENT, MM_STUDIO_STARTUP_TAKE_HANDOFF,
    MM_STUDIO_STARTUP_BUSY, MM_STUDIO_STARTUP_READ_STRINGS, MM_STUDIO_STARTUP_NEW_INTERPRETER,
    MM_STUDIO_STARTUP_PALETTE_COUNT, MM_STUDIO_STARTUP_TRY_PALETTE, MM_STUDIO_STARTUP_FETCH_SCRIPT,
    MM_STUDIO_STARTUP_RUN_SCRIPT, MM_STUDIO_STARTUP_NEW_SCROLLBARS, MM_STUDIO_STARTUP_REGISTER_HANDLER,
    MM_STUDIO_STARTUP_RELEASE_SETUP, MM_STUDIO_STARTUP_ADOPT_HANDOFF, MM_STUDIO_STARTUP_RESET_TITLE,
    MM_STUDIO_STARTUP_LOAD_MOVIE, MM_STUDIO_STARTUP_RELEASE_HANDOFF
} MMStudioStartupEffect;

typedef struct MMStudioStartupServices
{
    void *context;
    int (*effect)(void *, MMStudioStartupEffect, int value);
} MMStudioStartupServices;

/* TAKE_HANDOFF returns whether the host acquired a movie reference. That
 * reference is released after setup and adoption, including on failure.
 * RUN_SCRIPT receives the no-fade flag, TRY_PALETTE receives a cache index,
 * and LOAD_MOVIE receives a flag for the requested file or zero for a blank.
 * A permissive startup retries an ordinary load failure with a blank movie.
 * Zero is an ordinary failure or absence, and negative values are host errors. */
int mm_studio_movie_startup(int has_requested_file, int strict_open, const MMStudioStartupServices *);

typedef enum MMStudioTitleEffect
{
    MM_STUDIO_TITLE_CREATE_CONTROL, MM_STUDIO_TITLE_READ_SIZE, MM_STUDIO_TITLE_APPLY_SIZE,
    MM_STUDIO_TITLE_REPORT_BAD_SIZE, MM_STUDIO_TITLE_PUBLISH
} MMStudioTitleEffect;

typedef struct MMStudioTitleRequest
{
    MMStringValue size_string;
    MMI32 size;
} MMStudioTitleRequest;

typedef struct MMStudioTitleServices
{
    void *context;
    int (*effect)(void *, MMStudioTitleEffect, MMStudioTitleRequest *);
} MMStudioTitleServices;

/* Create the display on the first notification. An unavailable control
 * can be retried, and a missing or invalid size leaves the control's font
 * at its default. Negative effect results stop publication. */
int mm_studio_title_display(int has_control, const MMStudioTitleServices *);

#ifdef __cplusplus
}
#endif
#endif
