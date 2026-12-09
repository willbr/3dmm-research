#ifndef MM_ENGINE_MOVIE_ARCHIVE_EDIT_H
#define MM_ENGINE_MOVIE_ARCHIVE_EDIT_H
#include "chunky_file.h"
#include "chunk_edit.h"
#include "chunk_ops.h"
#include "chunk_storage.h"
#include "collection_storage.h"
#include "movie_graph.h"
#include "movie_title.h"
#include "string_table.h"
#include "tag.h"
#include "text.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Operations on a private archive. The host discards it if an edit fails.
 * The receiver borrows its decoded stream only during the call. A writer
 * borrows storage through the next add. A NULL writer reserves a chunk
 * without a payload write. */
typedef struct MMMovieArchiveEditor
{
    void *context;
    unsigned text_unit;
    int system, big_endian;
    MMStringConvert convert_text;
    /* Deliver once and return the receiver's result. An undelivered read
     * returns zero or a negative host error. */
    int (*visit)(void *, MMU32 type, MMU32 number, MMReadReceiver, void *context);
    int (*add)(void *, MMU32 type, MMU32 bytes, MMU32 *number, MMStorageWriter *);
    int (*put)(void *, MMU32 type, MMU32 number, const void *bytes, MMU32 size);
    int (*set_title)(void *, MMU32 type, MMU32 number, const MMMovieTitle *);
    /* Stage an unpacked replacement at the same key and commit after the writer succeeds. */
    int (*replace)(void *, MMU32 type, MMU32 number, MMU32 bytes, MMChunkWritePayload, void *context);
    /* Update a byte range in an existing payload without changing its length. */
    int (*patch)(void *, MMU32 type, MMU32 number, MMU32 offset, const void *bytes, MMU32 size);
    MMChunkEdit edit; /* Borrowed writable index for archive transactions. */
    const MMMovieSessionGraph *graph; /* Optional graph for synchronous decoded reads. */
    /* Borrow a physical extent and its file provider. Retain the file when
     * keeping the extent across archive edits or release. */
    const MMBlockFileServices *stored_files;
    int (*stored_extent)(void *, MMU32 type, MMU32 number, MMBlockFile *);
} MMMovieArchiveEditor;

/* Read the current index through the bound graph or the writable archive. */
MMChunkAccess mm_movie_archive_chunks(const MMMovieArchiveEditor *);

/* Read through the live graph when bound and return the receiver's status. */
int mm_movie_archive_visit_payload(const MMMovieArchiveEditor *, MMU32 type, MMU32 number, MMReadReceiver, void *);

/* Owns the graph view and a streamed new chunk's output. Keep this binding
 * at a stable address and clear it before releasing the borrowed source. */
typedef struct MMMovieArchiveFile
{
    void *file;
    MMArchiveWriter archive;
    MMChunkTitleIO titles;
    MMMovieSessionGraph graph;
    MMOwnedBlock output;
    MMBlockIO output_io;
} MMMovieArchiveFile;

typedef struct MMMovieArchiveText
{
    MMChunkTitleIO titles;
    unsigned unit;
    MMStringConvert convert;
} MMMovieArchiveText;

/* A supplied graph is copied; its services remain borrowed. A file binding
 * without a payload graph reads through its writer's payload services. */
int mm_movie_archive_file_init(MMMovieArchiveFile *, void *file, const MMArchiveWriter *, const MMChunkTitleIO *,
                               const MMMovieSessionGraph *);
int mm_movie_archive_owner_init(MMMovieArchiveFile *, struct MMChunkOwnerRead *, const MMChunkTitleIO *);
int mm_movie_archive_cache_init(MMMovieArchiveFile *, const MMResourceCache *, const MMChunkTitleIO *);
void mm_movie_archive_file_clear(MMMovieArchiveFile *);
MMMovieArchiveEditor mm_movie_archive_file_editor(MMMovieArchiveFile *, unsigned text_unit, MMStringConvert);

/* Borrow the destination index across copies. Each copy may insert rows.
 * copy_reference reports whether the destination subtree was newly created. */
typedef struct MMMovieEmbeddedArchive
{
    void *context;
    int (*copy_reference)(void *, const MMTag *, MMU32 *number, int *created);
    MMChunkEdit edit;
    /* Returns a chunk status. An absent source may use the destination bank. */
    int (*copy_sound)(void *, const MMTag *, MMU32 *number, int *created);
} MMMovieEmbeddedArchive;

typedef struct MMMovieArchiveAssets
{
    const MMChunkEndpoint *destination;
    const MMTagServices *tags;
} MMMovieArchiveAssets;

/* Borrow the destination endpoint and tag cache binder through scene and actor writes. */
MMMovieEmbeddedArchive mm_movie_archive_assets(MMMovieArchiveAssets *);

enum MMMovieSceneArchiveResult
{
    MM_MOVIE_SCENE_ARCHIVE_OK,
    MM_MOVIE_SCENE_ARCHIVE_ROOT_WRITE,
    MM_MOVIE_SCENE_ARCHIVE_ROOT_LINK,
    MM_MOVIE_SCENE_ARCHIVE_SLOT,
    MM_MOVIE_SCENE_ARCHIVE_CREATE,
    MM_MOVIE_SCENE_ARCHIVE_LINK
};

typedef struct MMMovieArchiveRoot
{
    MMU32 number;
    int created;
} MMMovieArchiveRoot;

/* Select the first MVIE. If absent, create it and attach existing SCEN
 * chunks in their original order of chunk numbers. Publish only on success. */
int mm_movie_archive_ensure_root(const MMMovieArchiveEditor *, MMMovieArchiveRoot *);

/* Append a named one-frame cut scene with the requested background.
 * Preserve the native allocation order for the initial and final event groups. */
int mm_movie_archive_append_scene(const MMMovieArchiveEditor *, MMU32 root, MMU32 scene,
                                  MMI32 source, MMU32 background);

/* Move the supplied scene links to consecutive slots in their requested
 * order. Other children keep their slots. Validate and allocate before
 * publishing any change. Return an MMChunkResult. */
int mm_movie_archive_order_scenes(const MMChunkEdit *, MMU32 movie, const MMChunkChild *scenes, MMU32 count);

typedef struct MMMovieArchiveSceneSplice
{
    MMCollectionStorage storage;
    MMChunkChild scene;
    MMU32 movie, before, after;
    int inserting;
} MMMovieArchiveSceneSplice;

/* Stage insertion of a written SCEN or removal at a dense Studio scene slot.
 * A NULL number selects removal. Dispose storage after every attempt. Apply
 * on the same archive before any other change to its movie links. If opening
 * the inserted scene fails, restore the original links without reallocation. */
int mm_movie_archive_scene_splice_prepare(MMMovieArchiveSceneSplice *, const MMChunkEdit *, MMU32 movie,
                                          MMU32 count, MMU32 slot, const MMU32 *number);
int mm_movie_archive_scene_splice_apply(const MMMovieArchiveSceneSplice *, const MMChunkEdit *);
int mm_movie_archive_scene_splice_rollback(const MMMovieArchiveSceneSplice *, const MMChunkEdit *);

enum MMSceneArchiveEditResult
{
    MM_SCENE_ARCHIVE_EDIT_OK,
    MM_SCENE_ARCHIVE_EDIT_READ_SCENE,
    MM_SCENE_ARCHIVE_EDIT_RANGE,
    MM_SCENE_ARCHIVE_EDIT_READ_FRAMES,
    MM_SCENE_ARCHIVE_EDIT_INVALID_FRAMES,
    MM_SCENE_ARCHIVE_EDIT_INSERT_CAMERA,
    MM_SCENE_ARCHIVE_EDIT_WRITE_FRAMES,
    MM_SCENE_ARCHIVE_EDIT_LINK_FRAMES,
    MM_SCENE_ARCHIVE_EDIT_WRITE_SCENE
};

/* Edit a private archive. Keep the frame group's byte order and unrelated
 * payloads. Opening edits drop the scene thumbnail. A range may only grow. */
int mm_scene_archive_set_camera(const MMMovieArchiveEditor *, MMU32 scene, MMI32 key, MMU32 camera);
int mm_scene_archive_set_range(const MMMovieArchiveEditor *, MMU32 scene, long first, long last);

typedef struct MMSceneArchiveText
{
    MMU32 slot, number;
} MMSceneArchiveText;

enum MMSceneArchiveTextResult
{
    MM_SCENE_ARCHIVE_TEXT_OK,
    MM_SCENE_ARCHIVE_TEXT_READ_START,
    MM_SCENE_ARCHIVE_TEXT_INVALID_START,
    MM_SCENE_ARCHIVE_TEXT_MEMORY,
    MM_SCENE_ARCHIVE_TEXT_LINK,
    MM_SCENE_ARCHIVE_TEXT_CHANGED,
    MM_SCENE_ARCHIVE_TEXT_WRITE_BOX,
    MM_SCENE_ARCHIVE_TEXT_WRITE_START
};

/* Resolve the first reference to each text slot in authored start-event order.
 * On success the caller owns the list, which may be empty. */
int mm_scene_archive_list_text(const MMMovieArchiveEditor *, MMU32 scene, MMSceneArchiveText **, MMU32 *count);
void mm_scene_archive_free_text_list(MMSceneArchiveText *);

typedef struct MMSceneArchiveTextEdit
{
    MMU32 scene;
    MMI32 opening_frame;
    const MMSceneArchiveText *original; /* NULL inserts at the first free text slot. */
    void *context;
    int (*write_box)(void *, const MMSceneArchiveText *original, MMU32 *number); /* NULL deletes. */
} MMSceneArchiveTextEdit;

/* Retain the existing slot on replacement. Insertion appends a start event;
 * deletion removes every start event referring to the selected slot.
 * Discard the private candidate archive on failure. */
int mm_scene_archive_edit_text(const MMMovieArchiveEditor *, const MMSceneArchiveTextEdit *);

/* Write the required empty roll call for a rooted archive that has no ACTR
 * chunks and no existing roll-call link. Other archives need no write. */
int mm_movie_archive_ensure_empty_rollcall(const MMMovieArchiveEditor *);

/* Follow the highest child slot of the requested type, or use zero when
 * there is no matching child. */
int mm_movie_archive_next_child(const MMChunkAccess *, MMU32 parent_type, MMU32 parent,
                                 MMU32 type, MMU32 *slot);
/* Copy or reuse the source subtree, adopt it once and publish the new number. */
int mm_movie_archive_embed_tag(const MMMovieEmbeddedArchive *, MMU32 parent_type, MMU32 parent, MMTag *);
/* Bind an embedded sound at its authored scene slot and publish the actual
 * destination number. External sound tags and unresolved legacy cues are
 * carried through unchanged. Only the caller's temporary tag is updated. */
int mm_movie_archive_embed_sound(const MMMovieEmbeddedArchive *, MMU32 scene, MMU32 slot, MMTag *);

/* Before detaching a scene, keep background and material subtrees that would
 * lose their last parent. Raw tags and undo can still refer to these by number.
 * Both views borrow the same live index. The editor publishes loner flags only
 * after the full preview succeeds and keeps all rows and links in place. */
int mm_movie_archive_preserve_scene_assets(const MMChunkEdit *, MMU32 scene);

/* Write and adopt the replacement before unlinking the old child. */
int mm_movie_archive_replace_child(const MMMovieArchiveEditor *, MMU32 parent_type, MMU32 parent,
                                   const MMChunkChild *, int had_child, const unsigned char *, MMU32 bytes);
int mm_movie_archive_retarget_background(const MMMovieArchiveEditor *, MMU32 scene, MMI32 source, MMU32 background);
int mm_movie_archive_rebind_backgrounds(const MMMovieArchiveEditor *, const MMMovieEmbeddedArchive *, MMU32 scene);
/* A missing sound slot leaves a legacy unresolved cue unchanged. */
int mm_movie_archive_sound_number(const MMChunkEdit *, MMU32 scene, MMU32 slot, MMU32 *number);
int mm_movie_archive_rebind_scene_sounds(const MMMovieArchiveEditor *, MMU32 scene);
enum { MM_STORYBOARD_CHUNK = 0x53544244UL };
/* The background graph has already been copied into this private archive. */
int mm_movie_archive_embed_storyboard(const MMMovieArchiveEditor *, MMU32 scene, MMU32 background,
                                       const unsigned char *metadata, MMU32 bytes);

enum MMMovieSourceEditResult
{
    MM_MOVIE_SOURCE_EDIT_OK,
    MM_MOVIE_SOURCE_EDIT_READ,
    MM_MOVIE_SOURCE_EDIT_INVALID,
    MM_MOVIE_SOURCE_EDIT_IDS,
    MM_MOVIE_SOURCE_EDIT_MEMORY,
    MM_MOVIE_SOURCE_EDIT_WRITE,
    MM_MOVIE_SOURCE_EDIT_LINK,
    MM_MOVIE_SOURCE_EDIT_UNKNOWN
};

/* Register an ANSI source name (NULL selects retail). An absent source table
 * starts with a retail row at fallback_retail, the movie's implicit ID (1 or 2).
 * The last positive ID matching the VFS key wins. A new ID follows the largest
 * existing ID and starts at 3. Rewrite the candidate's GST in the editor's
 * encoding and byte order, even on a match. Publish the ID after adoption. */
int mm_movie_archive_register_source(const MMMovieArchiveEditor *, const MMTextHost *, MMU32 movie,
                                     MMI32 fallback_retail, const char *name, MMI32 *source_id);

typedef struct MMMovieArchiveSource
{
    MMI32 id;
    const char *name;
    MMI32 mapped;
    size_t ordinal;
} MMMovieArchiveSource;

typedef struct MMMovieArchiveSourceMap
{
    const MMMovieArchiveEditor *destination;
    const MMTextHost *text;
    MMMovieArchiveSource *sources;
    size_t count;
    MMU32 movie;
    MMI32 fallback_retail;
    int result;
} MMMovieArchiveSourceMap;

/* Borrow source names and sort the caller-owned rows by ID. For duplicate IDs
 * the earliest input row wins. Register a source only on its first use. */
void mm_movie_archive_prepare_source_map(MMMovieArchiveSourceMap *);
int mm_movie_archive_map_source(void *map, MMI32 source, MMI32 *mapped);
typedef int MMMovieArchiveAssignSource(void *, const char *name, MMI32 *mapped);
/* Register the source with an ID reserved by the live host. */
int mm_movie_archive_map_live_source(MMMovieArchiveSourceMap *, MMI32 source, MMI32 *mapped,
                                     void *, MMMovieArchiveAssignSource *);

#ifdef __cplusplus
}
#endif
#endif
