#ifndef MM_ENGINE_MOVIE_FRAME_H
#define MM_ENGINE_MOVIE_FRAME_H
#include "read_stream.h"

#ifdef __cplusplus
extern "C" {
#endif

struct MMMovieSession;

typedef struct MMMovieOpeningFrameServices
{
    void *context;
    int (*prepare)(void *);
    MMI32 (*publish)(void *);
    int (*seek)(void *, MMI32 frame);
} MMMovieOpeningFrameServices;

typedef struct MMMovieOpeningFrameResult
{
    int status, seek_attempted;
} MMMovieOpeningFrameResult;

/* Prepare an open scene, publish its seekable state, and seek once. The
 * optional publisher returns the effective first frame after preparation.
 * An already published scene uses first_frame. Prepare and seek return
 * positive success, zero rejection, or a negative host error. On rejection
 * the caller can use seek_attempted to distinguish a failed seek from a
 * preparation failure, and owns any scene cleanup. */
MMMovieOpeningFrameResult mm_movie_opening_frame(MMI32 first_frame, const MMMovieOpeningFrameServices *);

typedef struct MMMoviePosition
{
    MMI32 index, frame;
} MMMoviePosition;

typedef struct MMMoviePositionServices
{
    const void *context;
    int (*select)(const void *, MMI32 index);
    int (*seek)(const void *, MMI32 frame);
    int (*publish)(const void *, MMI32 index);
} MMMoviePositionServices;

typedef enum MMMoviePositionStage
{
    MM_MOVIE_POSITION_READY,
    MM_MOVIE_POSITION_SELECT_FAILED,
    MM_MOVIE_POSITION_SEEK_FAILED,
    MM_MOVIE_POSITION_PUBLISH_FAILED
} MMMoviePositionStage;

typedef struct MMMoviePositionResult
{
    MMMoviePositionStage stage;
    int detail;
} MMMoviePositionResult;

/* Select, evaluate and publish in order. Each effect returns zero or its
 * error code. Select and publish are optional. A selection-only request
 * skips evaluation and publication. Completed effects survive a failure. */
MMMoviePositionResult mm_movie_seek_position(const MMMoviePosition *, int seek, const MMMoviePositionServices *);

enum
{
    MM_MOVIE_FRAME_UNPUBLISHED,
    MM_MOVIE_FRAME_PARTIAL,
    MM_MOVIE_FRAME_PREPARED,
    MM_MOVIE_FRAME_COMMITTED
};

typedef struct MMMovieLiveFrame
{
    MMI32 frame;
    int phase;
} MMMovieLiveFrame;

typedef struct MMMovieFrameServices
{
    void *context;
    int (*begin)(void *, MMI32 frame);
    MMU32 (*actor_count)(void *);
    int (*seek_actor)(void *, MMU32 ordinal, MMI32 frame);
    int (*finish)(void *, MMI32 frame);
    MMI32 *position;
    void (*published)(void *);
    /* Writable captions can reject preparation. Read-only presentation
     * observes the committed frame after publication. */
    int (*prepare_captions)(void *, MMI32 frame);
    void (*observe_captions)(void *, MMI32 frame);
} MMMovieFrameServices;

/* Begin once, seek actors in scene order, prepare captions, then finish.
 * Fallible effects return zero or a caller-defined error. The first error
 * stops the transaction and leaves completed effects in place. Actor count
 * is live. After success, commit the optional position, publish the frame,
 * and observe captions. The caption, finish and published callbacks are optional.
 * Callbacks run synchronously and must return through the driver. */
int mm_movie_seek_frame(MMI32 frame, const MMMovieFrameServices *);

/* A live scene owns its frame record and initializes it to zero. During finish
 * the session exposes the prepared pose for synchronous prerendering. A failed
 * effect leaves a partial pose; rejection before any change to the initialized
 * cursor keeps the previous frame. Callbacks may seek a different scene.
 * The movie and scene both outlive the call. Pass NULL for a scene without
 * a movie graph. */
int mm_movie_session_seek_live(struct MMMovieSession *, MMMovieLiveFrame *, MMI32 frame,
                                const MMMovieFrameServices *);

#ifdef __cplusplus
}
#endif
#endif
