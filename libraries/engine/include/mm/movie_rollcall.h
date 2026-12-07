/* Movie roll-call editing converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_ROLLCALL_H
#define MM_ENGINE_MOVIE_ROLLCALL_H
#include "movie_owner.h"
#include "tag.h"
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_MOVIE_PROP = 1,
        MM_MOVIE_TEXT = 2
    };
    enum
    {
        MM_ROLLCALL_NO_ACTOR,
        MM_ROLLCALL_BAD_REMOVE,
        MM_ROLLCALL_UNDERFLOW
    };
    typedef struct MMMovieRollCallServices
    {
        void *context;
        MMMovieState *data;
        MMI32 (*actor_id)(void *actor);
        void (*set_actor_id)(void *actor, MMI32 id), (*actor_tag)(void *actor, MMTag *);
        int (*is_prop)(void *actor), (*is_text)(void *actor);
        const MMTagServices *tags;
        void (*changed)(void *), (*diagnostic)(void *, int issue);
    } MMMovieRollCallServices;
    /* Runtime table and actor/tag services are initialized, synchronous and not
     * reentrant. New rows require a non-null counted name in the table's native
     * units. Mutation inputs do not alias the table. Query names are borrowed
     * until the next table mutation. Output tags are borrowed. Storage owns one
     * opened tag per committed row, with new local rows opened on the document cache.
     * Existing rows increment before tag refresh and notify even if already used.
     * New IDs publish before insertion, and remain assigned if insertion fails.
     * Failed append closes its newly opened tag instead of leaking that reference.
     * change_tag is a shallow replacement: its caller arranges tag ownership.
     * Removal closes before erasing and notifies only when the count reaches zero. */
    MMTag mm_movie_rollcall_tag(const MMRollCallActor *);
    MMI32 mm_movie_rollcall_find(const MMRollCallTable *, MMI32 id, MMRollCallActor *);
    int mm_movie_rollcall_get(const MMRollCallTable *, MMI32 index, MMI32 *id, const void **name,
                             MMU32 *count, MMI32 *refs, MMTag *tag);
    int mm_movie_rollcall_name(const MMRollCallTable *, MMI32 id, const void **name, MMU32 *count);
    int mm_movie_rollcall_rename(MMI32 id, const void *name, MMU32 count, const MMMovieRollCallServices *);
    int mm_movie_rollcall_has(const MMRollCallTable *, MMI32 index, MMU32 flag);
    /* Browser ordinals count only live references of the requested kind.
     * The reverse lookup preserves the row's ordinal even when it has no
     * references. A failed forward lookup leaves the optional ID unchanged. */
    MMI32 mm_movie_rollcall_browser_count(const MMRollCallTable *, int props);
    MMI32 mm_movie_rollcall_browser_row(const MMRollCallTable *, int props, MMI32 thumbnail, MMI32 *id);
    MMI32 mm_movie_rollcall_browser_thumbnail(const MMRollCallTable *, int props, MMI32 id);
    void mm_movie_rollcall_change_tag(MMI32 id, const MMTag *, const MMMovieRollCallServices *);
    int mm_movie_rollcall_add(void *actor, const void *name, MMU32 count, const MMMovieRollCallServices *);
    void mm_movie_rollcall_remove(void *actor, int delete_last, const MMMovieRollCallServices *);
    void mm_movie_rollcall_remove_id(MMI32 id, int delete_last, const MMMovieRollCallServices *);
#ifdef __cplusplus
}
#endif
#endif
