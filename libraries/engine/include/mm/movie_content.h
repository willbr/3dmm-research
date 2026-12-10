/* Movie content transactions converted from engine/movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_CONTENT_H
#define MM_ENGINE_MOVIE_CONTENT_H
#include "material_resource.h"
#include "movie_edit.h"
#include "text_resource.h"
#include "text_box_edit.h"
#ifdef __cplusplus
extern "C"
{
#endif
    typedef struct MMMovieContentServices
    {
        MMMovieEditServices edit;
        const struct MMMovieSaveServices *working_save;
        int (*ensure)(void *, MMResourceCache **resources);
        int (*make_valid)(void *), (*use_temp)(void *);
        const MMTemplateOwnerHost *text_host;
        MMTextGenerationServices text_generation;
        const MMTagServices *tags;
        int (*change_template)(void *actor, const MMTag *);
        void *(*clone_text_body)(void *body);
        void (*install_text_body)(void *body, void *candidate);
        void *(*new_text_body)(void *template_object);
        void (*publish_text_body)(void *scene, void *previous, void *body);
        void (*text_replayed)(void *scene, void *actor);
    } MMMovieContentServices;
    /* Initialized synchronous services and stable Movie/Scene owners are required.
     * Counted names and font tags are borrowed.
     * Authored local tags retain the active document cache. Material output is
     * defined once writing succeeds. Before that it is untouched and written=0
     * (native hosts may poison output).
     * Material and text use the working save or the alternate preparation
     * callbacks. Both capture the working cache before making it temporary.
     * Failed writes/edits keep their authored chunk prefixes, but
     * release staged templates, tags, bodies and events on every exit.
     * Text change requires actor to be selected. Only ASCII spaces count as blank;
     * blank deletion does not inspect the font input.
     * Failed new roll-call insertion restores the actor but keeps the Movie ID
     * limit increment, so the consumed ID is not reused.
     * An easel supplies its costume batch to commit preview materials and
     * register one undo entry with the template change. */
    int mm_movie_insert_material(MMMaterialOwner *material, MMTag *output, int *written,
                                       const MMMovieContentServices *);
    int mm_movie_insert_text(const MMStringValue *name, MMI32 shape, const MMTag *font,
                                   const MMMovieContentServices *);
    int mm_movie_change_text(void *actor, const MMStringValue *name, MMI32 shape, const MMTag *font,
                              const MMActorCostumeBatch *, const MMMovieContentServices *);
    /* Exchange a 3D Text revision in place. On failure the live actor and
     * revision retain their original ownership and Roll Call counts. */
    int mm_movie_exchange_text(void *actor, MMActorTextRevision *, MMMovieTitle *, MMI32 frame,
                                const MMMovieContentServices *);
    typedef enum MMMovieCaptionOperation
    {
        MM_MOVIE_CAPTION_INSERT, MM_MOVIE_CAPTION_REMOVE, MM_MOVIE_CAPTION_HIDE, MM_MOVIE_CAPTION_SELECT
    } MMMovieCaptionOperation;
    typedef struct MMMovieCaptionRequest
    {
        MMMovieCaptionOperation operation;
        const MMTextBoxBounds *bounds;
        int story;
        MMI32 index;
    } MMMovieCaptionRequest;
    typedef struct MMMovieCaptionServices
    {
        void *context;
        MMMovieSceneScope with_scenes;
        void *(*create)(void *scene, const MMTextBoxBounds *, int story);
        MMI32 (*default_height)(void *);
        void (*set_height)(void *caption, MMI32);
        void (*release)(void *caption);
        void (*missing)(void *);
        MMTextBoxEditScope with_edit;
    } MMMovieCaptionServices;
    /* New captions return one owned reference. Scene add retains its own.
     * A negative placement status releases the temporary reference and keeps
     * the inserted caption and its undo. Selection counts visible captions in
     * roster order and leaves the selection unchanged on a missing index. */
    int mm_movie_edit_caption(const MMMovieCaptionRequest *, const MMMovieCaptionServices *);
#ifdef __cplusplus
}
#endif
#endif
