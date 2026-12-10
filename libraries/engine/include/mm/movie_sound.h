/* Movie sound integration converted from engine movie.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_MOVIE_SOUND_H
#define MM_ENGINE_MOVIE_SOUND_H
#include "tag.h"
#include "chunk_edit.h"
#include "chunk_storage.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { MM_SOUND_MOVIE=0x4d564945, MM_SOUND_SCENE=0x5343454e,
       MM_SOUND_CHUNK=0x4d534e44, MM_SOUND_CREATOR=0x534f4320, MM_SOUND_PAYLOAD_SLOT=0 };
#define MM_SOUND_NO_SCENE ((MMU32)0xffffffffUL)
enum { MM_SOUND_BAD_CHILD_ENUM, MM_SOUND_NO_CURRENT_SCENE,
       MM_SOUND_CANNOT_COPY, MM_SOUND_BAD_CHUNK_ENUM, MM_SOUND_MISSING_CHUNK, MM_SOUND_DELETE_FAILED };
typedef struct MMSoundLevelEdit
{
    MMI32 style, volume;
    int motion_match, remove;
} MMSoundLevelEdit;
/* Insertion order and duplicates are significant. An initialized list owns
 * one cache reference for each embedded tag. Dispose before reinitializing. */
typedef struct MMSoundTags
{
    MMCollectionStorage storage;
    const MMTagServices *services;
    MMU32 count;
} MMSoundTags;
typedef struct MMSoundQuery
{
    MMSoundTags tags;
    MMI32 volume;
    int loop;
} MMSoundQuery;
int mm_sound_tags_init(MMSoundTags *, const MMStorageAllocator *, const MMTagServices *);
void mm_sound_tags_dispose(MMSoundTags *);
int mm_sound_tags_reserve(MMSoundTags *, MMU32 additional);
const MMTag *mm_sound_tags_at(const MMSoundTags *, MMU32 index);
/* Retain the tag and return the owned entry for resolution. The pointer is
 * borrowed until the next addition or disposal. */
MMTag *mm_sound_tags_add(MMSoundTags *, const MMTag *);

typedef struct MMMovieSoundState
{
    void *cache;
    MMU32 movie,scene;
} MMMovieSoundState;
struct MMSoundFileImport;
typedef struct MMMovieSoundServices
{
    void *context;
    const struct MMMovieState *data;
    const struct MMMovieScenes *scenes;
    const struct MMMovieSaveServices *working_save;
    void (*read)(void *,MMMovieSoundState *);
    const MMTagServices *tags;
    MMChunkEdit (*edit)(void *cache);
    int (*ensure_autosave)(void *);
    int (*use_temp)(void *);
    void (*invalidate_number)(MMU32 *); /* Optional native failed-copy output poisoning. */
    int (*save_cache)(void *cache,MMU32 creator);
    MMArchiveWriter (*import_writer)(void *cache);
    int (*has_bad_sound_error)(void *);
    void (*mark_gc)(void *);
    void (*diagnostic)(void *,int);
    void (*bad_import)(void *);
} MMMovieSoundServices;
/* Binds a synchronous operation to a live movie and its save-path scratch.
 * The operation may borrow the services until it returns. */
typedef int (*MMMovieSoundOperation)(void *, const MMMovieSoundServices *);
typedef int (*MMMovieSoundScope)(void *, MMMovieSoundOperation, void *);
typedef struct MMMovieSoundImportRequest
{
    const struct MMSoundFileImport *file;
    MMI32 style;
    MMU32 *output;
    /* Authoring can request an autosave and the resulting working cache.
     * Browser and Recorder callers already have a working movie. */
    MMResourceCache **working_cache;
} MMMovieSoundImportRequest;
int mm_movie_sound_import_scoped(void *request, const MMMovieSoundServices *);
/* Locate the first unused sound slot. Other chunk types can use the same
 * slot. Returns a chunk status and publishes the slot only on success. */
int mm_movie_sound_free_slot(const MMChunkAccess *, MMU32 parent_type, MMU32 parent, MMU32 *slot);
/* Resolve an embedded slot in its originating scene. Preview may also search
 * movie roots in index order after a missing scene link. Returns a chunk
 * status and publishes the number only on success. */
int mm_movie_sound_link_number(const MMChunkAccess *, MMU32 scene, MMU32 slot, int search_movie_roots,
                               MMU32 *number);
/* All operations borrow live movie/cache/file state. Live state uses data and
 * scenes, and a null edit callback uses the cache's archive writer. Hosts with
 * alternate state use read; copy/import use the working save or the alternate
 * preparation and save callbacks. Preparation may replace the movie's working
 * state. Other callbacks cannot reenter or change it independently.
 * File graph operations and tag operations may edit
 * their documented data. Counts include every child type; free slots search only
 * sound links. Missing current scene makes next_scene return zero (legacy false).
 * Child enumeration failure in is_child returns false. In adopt it diagnoses
 * and stops with success.
 */
MMU32 mm_movie_sound_next_scene(const MMMovieSoundServices *);
MMU32 mm_movie_sound_next_movie(const MMMovieSoundServices *);
int mm_movie_sound_is_child(const MMChunkEdit *,MMU32 type,MMU32 number,const MMMovieSoundServices *);
int mm_movie_sound_adopt(const MMChunkEdit *,MMU32 scene,const MMMovieSoundServices *);
/* Adopt the scene's sounds into the movie in the same writable index. */
int mm_movie_sound_adopt_scene(const MMChunkEdit *, MMU32 movie, MMU32 scene,
                               void *context, void (*diagnostic)(void *, int));
/* A non-document SID returns unchanged. Equal chunk numbers never
 * reopen/rebind the tag, even with another cache.
 * Changed numbers open a local tag before closing/replacing the original; failed
 * open leaves the original unchanged. Scene/cache overrides preserve native use.
 */
int mm_movie_sound_resolve(MMTag *,MMU32 child,MMU32 scene,void *cache,const MMMovieSoundServices *);
int mm_movie_sound_save(MMTag *,const MMMovieSoundServices *);
/* Adoption publishes its candidate child ID before attempting the graph edit.
 * It repeats current-scene lookup when choosing a new slot, as in native code. */
int mm_movie_sound_child(MMU32 number,MMU32 *child,const MMMovieSoundServices *);
/* Copy/import publish factory outputs without rollback. Failed root adoption
 * deletes the copied root but leaves the output number; failed save retains the
 * adoption. Missing scene diagnoses and continues (its result was unused).
 * File import binds the stream, filename and title after the working cache is
 * temporary. A null import_writer uses the cache's archive writer. Negative
 * codec results call bad_import. Only a successful file import marks
 * close-time sound GC. */
int mm_movie_sound_copy(void *source_cache,MMU32 number,MMU32 *output,const MMMovieSoundServices *);
int mm_movie_sound_import(const struct MMSoundFileImport *, MMI32 style, MMU32 *output,
                          const MMMovieSoundServices *);
/* Scan every sound, including roots not linked to the movie. Fewer than two
 * parent links means unused; with valid output requested, continue until an
 * unused chunk has any child at slot zero. An unreadable index entry returns
 * a chunk error and preserves the results found up to that entry. */
int mm_movie_sound_scan_unused(const MMChunkAccess *, int *unused, int *valid);
/* Use the movie's working index and report an unreadable entry to the host. */
int mm_movie_sound_unused(int *valid,const MMMovieSoundServices *);
#ifdef __cplusplus
}
#endif
#endif
