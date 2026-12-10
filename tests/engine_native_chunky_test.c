#include "mm/archive_reader.h"
#include "mm/chunky_file.h"
#include "mm/file_owner.h"
#include "mm/movie_content_resolver.h"
#include "mm/native_archive_file.h"
#include "mm/native_chunky_compile.h"
#include "mm/native_chunky_import.h"
#include "mm/native_chunky_listing.h"
#include "mm/native_diagnostics.h"
#include "mm/native_file_text.h"
#include "mm/native_files.h"
#include "mm/native_named_file.h"
#include "mm/native_text.h"
#include "mm/private_archive_cache.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct SeekInput
{
    MMU32 scene;
    MMI32 frame, source;
    const char *path;
    void *file;
} SeekInput;

enum { NO_BODY, BODY_PARTS, BODY_MESHES, FRAME_BODIES };

static int number(const char *text, MMI32 *out)
{
    char *end;
    long value;
    errno = 0;
    value = strtol(text, &end, 10);
    if (end == text || *end || errno == ERANGE || value < (-2147483647L - 1) || value > 2147483647L)
        return 0;
    *out = (MMI32)value;
    return 1;
}

static int seek_input(SeekInput *input, int argc, char **argv, int auto_content)
{
    MMI32 scene;
    if ((auto_content ? argc != 6 : argc != 5 && argc != 7) ||
        !number(argv[3], &scene) || scene < 0 || !number(argv[4], &input->frame))
        return 0;
    input->scene = (MMU32)scene;
    if (auto_content)
        input->path = argv[5];
    else if (argc == 7)
    {
        if (!number(argv[5], &input->source) || input->source <= 0)
            return 0;
        input->path = argv[6];
    }
    return 1;
}

static int open_source(void *context, const MMMovieAsset *asset, MMReadStream *stream)
{
    SeekInput *input = (SeekInput *)context;
    MMNativeOpenOptions options;
    if (asset->source != input->source || !input->path)
    {
        fprintf(stderr, "Missing content source %ld for %08lx:%lu\n", (long)asset->source,
                (unsigned long)asset->type, (unsigned long)asset->number);
        return MM_MOVIE_ASSET_NOT_FOUND;
    }
    mm_native_open_options_init(&options);
    mm_native_file_close(input->file);
    input->file = mm_native_file_open(input->path, &options);
    return input->file && mm_native_file_read_stream(input->file, stream) ? MM_MOVIE_OK : MM_MOVIE_IO;
}

static void print_camera(const MMMovieCamera *camera)
{
    unsigned i, j;
    printf("BKGD %ld %lu CAM %lu %lu %ld %ld %u\n", (long)camera->background.source,
           (unsigned long)camera->background.number, (unsigned long)camera->slot, (unsigned long)camera->number,
           (long)camera->data.near_z, (long)camera->data.far_z, (unsigned)camera->data.fov);
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 3; ++j)
            printf("%ld%c", (long)camera->data.matrix.m[i][j], i == 3 && j == 2 ? '\n' : ' ');
}

static int check_camera(const MMMovieSession *movie, SeekInput *input, MMMovieSourceRead source, void *context)
{
    MMMovieCamera camera;
    int status = mm_movie_session_camera(movie, input->scene, input->frame, source, context, &camera);
    if (status != MM_MOVIE_OK)
    {
        fprintf(stderr, "Cannot seek to camera (%d)\n", status);
        return 0;
    }
    print_camera(&camera);
    return 1;
}

static int check_movie(const MMReadStream *stream, const MMChunkPolicy *policy)
{
    MMMovieSession *movie;
    const MMMovieSessionRoot *root;
    MMMovieSessionScene scene;
    MMU32 slot;
    int result = mm_movie_session_open(stream, policy, &movie);
    if (result != MM_MOVIE_OK)
    {
        fprintf(stderr, "Cannot read movie root (%d)\n", result);
        return 0;
    }
    root = mm_movie_session_root(movie);
    printf("MVIE %lu %d %d\n", (unsigned long)root->number, root->header.current_version,
           root->header.backward_version);
    for (slot = 0; (result = mm_movie_session_scene(movie, slot, &scene)) == MM_MOVIE_OK; ++slot)
        printf("SCEN %lu %lu %ld %ld %ld\n", (unsigned long)slot, (unsigned long)scene.number,
               (long)scene.first_frame, (long)scene.last_frame, (long)scene.transition);
    mm_movie_session_close(movie);
    if (result != MM_MOVIE_SCENE_NOT_FOUND)
        fprintf(stderr, "Cannot read scene slot %lu (%d)\n", (unsigned long)slot, result);
    return result == MM_MOVIE_SCENE_NOT_FOUND;
}

static void print_actor(const MMMovieEvaluatedActor *value)
{
    unsigned i, j;
    printf("ACTR %lu %ld %ld %lu %d %ld %ld %ld %ld %ld %ld\n",
           (unsigned long)value->number, (long)value->header.actor_id, (long)value->header.source_id,
           (unsigned long)value->header.template_number, value->state.onStage, (long)value->state.action,
           (long)value->state.cel, (long)value->state.nextEvent, (long)value->state.position.dxr,
           (long)value->state.position.dyr, (long)value->state.position.dzr);
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 3; ++j)
            printf("%ld ", (long)value->orientation.m[i][j]);
    printf("%ld %ld %ld\n", (long)value->translation.dxr, (long)value->translation.dyr,
           (long)value->translation.dzr);
}

static int check_actors(const MMMovieSession *movie, SeekInput *input, MMMovieSourceRead source, void *context)
{
    MMMovieEvaluatedActor value;
    MMU32 ordinal = 0;
    int status;
    while ((status = mm_movie_session_actor(movie, input->scene, input->frame, ordinal,
                                            source, context, &value)) == MM_MOVIE_OK)
    {
        print_actor(&value);
        ++ordinal;
    }
    if (status != MM_MOVIE_ACTOR_NOT_FOUND)
        fprintf(stderr, "Cannot evaluate actor %lu (%d)\n", (unsigned long)ordinal, status);
    return status == MM_MOVIE_ACTOR_NOT_FOUND;
}

static int check_frame(const MMMovieSession *movie, SeekInput *input, MMMovieContent *content)
{
    MMMovieEvaluatedFrame *frame;
    MMU32 i;
    int status = mm_movie_session_seek(movie, input->scene, input->frame, mm_movie_content_source, content, &frame);
    if (status != MM_MOVIE_OK)
    {
        fprintf(stderr, "Cannot seek to movie frame (%d)\n", status);
        return 0;
    }
    print_camera(&frame->camera);
    for (i = 0; i < frame->actor_count; ++i)
        print_actor(&frame->actors[i]);
    mm_movie_frame_dispose(frame);
    return 1;
}

static MMU32 fold(MMU32 hash, MMU32 value)
{
    return (hash ^ value) * (MMU32)16777619UL;
}

static MMU32 mesh_hash(const MMModelMesh *mesh)
{
    const MMModelDescription *desc = &mesh->description;
    const MMModelVertex *v;
    const MMModelFace *f;
    MMU32 hash = fold((MMU32)2166136261UL, (MMU32)desc->radius);
    MMI32 i;
    unsigned j;
    for (j = 0; j < 3; ++j)
    {
        hash = fold(hash, (MMU32)desc->bounds.min[j]);
        hash = fold(hash, (MMU32)desc->bounds.max[j]);
        hash = fold(hash, (MMU32)desc->pivot[j]);
    }
    for (i = 0; i < desc->vertices; ++i)
    {
        v = &mesh->vertices[i];
        for (j = 0; j < 3; ++j)
        {
            hash = fold(hash, (MMU32)v->position[j]);
            hash = fold(hash, (MMU32)v->normal[j]);
        }
        for (j = 0; j < 2; ++j)
            hash = fold(hash, (MMU32)v->mapping[j]);
        hash = fold(hash, v->reserved);
        hash = fold(hash, v->index);
        hash = fold(hash, v->red);
        hash = fold(hash, v->green);
        hash = fold(hash, v->blue);
    }
    for (i = 0; i < desc->faces; ++i)
    {
        f = &mesh->faces[i];
        for (j = 0; j < 3; ++j)
        {
            hash = fold(hash, f->vertices[j]);
            hash = fold(hash, f->edges[j]);
            hash = fold(hash, (MMU32)f->normal[j]);
        }
        hash = fold(hash, f->smoothing);
        hash = fold(hash, f->flags);
        hash = fold(hash, f->pad);
        hash = fold(hash, (MMU32)f->distance);
    }
    return hash;
}

static int print_meshes(const MMMovieSession *movie, const MMMovieEvaluatedBody *body, MMMovieContent *content)
{
    MMMovieBodyMeshes *geometry;
    const MMMoviePartMesh *part;
    const MMMovieBodyPart *binding;
    const MMModelMesh *mesh;
    MMU32 i, next = 0;
    unsigned j;
    int status = mm_movie_session_body_meshes(movie, body, mm_movie_content_source, content, &geometry);
    if (status != MM_MOVIE_OK)
        return status;
    for (i = 0; i < geometry->part_count; ++i)
    {
        part = &geometry->parts[i];
        binding = &body->parts[i];
        printf("APPEARANCE %08lx %lu %ld %08lx %lu %08lx %lu\n", (unsigned long)binding->active_model.type,
               (unsigned long)binding->active_model.number, (long)binding->material.source,
               (unsigned long)binding->material.type, (unsigned long)binding->material.number,
               (unsigned long)binding->material_owner.type, (unsigned long)binding->material_owner.number);
        printf("WORLD %ld", (long)part->model_index);
        for (j = 0; j < 12; ++j)
            printf(" %ld", (long)part->world.m[j / 3][j % 3]);
        putchar('\n');
        if (part->model_index == (MMI32)next)
        {
            mesh = &geometry->models[next++];
            printf("MESH %ld %08lx %lu %lu %ld %ld %08lx\n", (long)body->model_owner.source,
                   (unsigned long)body->model_owner.type, (unsigned long)body->model_owner.number,
                   (unsigned long)binding->active_model.number, (long)mesh->description.vertices,
                   (long)mesh->description.faces, (unsigned long)mesh_hash(mesh));
        }
    }
    mm_movie_body_meshes_dispose(geometry);
    return status;
}

static void print_body(const MMMovieEvaluatedBody *body)
{
    const MMMovieBodyPart *part;
    MMU32 i;
    unsigned j;
    print_actor(&body->actor);
    printf("BODY %lu\n", (unsigned long)body->part_count);
    for (i = 0; i < body->part_count; ++i)
    {
        part = &body->parts[i];
        printf("PART %ld %ld %ld %08lx %lu", (long)part->parent, (long)part->set, (long)part->model.source,
               (unsigned long)part->model.type, (unsigned long)part->model.number);
        for (j = 0; j < 12; ++j)
            printf(" %ld", (long)part->matrix.m[j / 3][j % 3]);
        putchar('\n');
    }
}

static int check_frame_bodies(const MMMovieSession *movie, SeekInput *input, MMMovieContent *content)
{
    MMMovieEvaluatedFrame *frame;
    MMU32 i;
    int status = mm_movie_session_seek_with_bodies(movie, input->scene, input->frame,
                                                  mm_movie_content_source, content, &frame);
    if (status != MM_MOVIE_OK)
    {
        fprintf(stderr, "Cannot seek to movie frame with bodies (%d)\n", status);
        return 0;
    }
    print_camera(&frame->camera);
    for (i = 0; i < frame->actor_count; ++i)
    {
        print_body(frame->bodies[i]);
        status = print_meshes(movie, frame->bodies[i], content);
        if (status != MM_MOVIE_OK)
        {
            fprintf(stderr, "Cannot load body meshes for actor %lu (%d)\n", (unsigned long)i, status);
            break;
        }
    }
    mm_movie_frame_dispose(frame);
    return status == MM_MOVIE_OK;
}

static int check_bodies(const MMMovieSession *movie, SeekInput *input, MMMovieContent *content, int bodies)
{
    MMMovieEvaluatedBody *body;
    MMU32 ordinal = 0;
    int status;
    while ((status = mm_movie_session_body(movie, input->scene, input->frame, ordinal,
                                           mm_movie_content_source, content, &body)) == MM_MOVIE_OK)
    {
        print_body(body);
        if (bodies == BODY_MESHES)
            status = print_meshes(movie, body, content);
        mm_movie_body_dispose(body);
        if (status != MM_MOVIE_OK)
        {
            fprintf(stderr, "Cannot load body meshes for actor %lu (%d)\n", (unsigned long)ordinal, status);
            return 0;
        }
        ++ordinal;
    }
    if (status != MM_MOVIE_ACTOR_NOT_FOUND)
        fprintf(stderr, "Cannot evaluate body %lu (%d)\n", (unsigned long)ordinal, status);
    return status == MM_MOVIE_ACTOR_NOT_FOUND;
}

static int open_archive(void *unused, const char *location, void **file, MMReadStream *stream)
{
    MMNativeOpenOptions options;
    void *handle;
    (void)unused;
    mm_native_open_options_init(&options);
    handle = mm_native_file_open(location, &options);
    if (!handle || !mm_native_file_read_stream(handle, stream))
    {
        mm_native_file_close(handle);
        return MM_MOVIE_IO;
    }
    *file = handle;
    return MM_MOVIE_OK;
}

static void close_archive(void *unused, void *file)
{
    (void)unused;
    mm_native_file_close(file);
}

static int mount_retail(MMVfs *vfs, const char *directory)
{
    void *iterator;
    char name[1024], path[2048];
    const char *extension;
    size_t length = strlen(directory);
    MMNativePathInfo info;
    MMVfsMount file;
    int status, result = MM_VFS_OK;
    if (!length || length > sizeof(path) - sizeof(name) - 1)
        return 0;
    memcpy(path, directory, length);
    if (!mm_native_is_separator(path[length - 1]))
        path[length++] = mm_native_separator();
    path[length] = '*';
    path[length + 1] = 0;
    status = mm_native_directory_first(path, &iterator, name, &info);
    while (status == MM_NATIVE_ENTRY && result == MM_VFS_OK)
    {
        extension = strrchr(name, '.');
        if (!info.directory && extension && strlen(extension) == 4 && extension[1] == '3' &&
            (extension[2] == 'c' || extension[2] == 'C') && (extension[3] == 'n' || extension[3] == 'N'))
        {
            memcpy(path + length, name, strlen(name) + 1);
            file.name = name;
            file.location = path;
            result = mm_vfs_mount(vfs, "3dmovie", &file, 1, 0);
        }
        status = mm_native_directory_next(iterator, name, &info);
    }
    mm_native_directory_close(iterator);
    return status == MM_NATIVE_END && result == MM_VFS_OK;
}

static int check_seek(const MMReadStream *stream, const MMChunkPolicy *policy, SeekInput *input,
                      int actors, int auto_content, int bodies)
{
    const MMMovieArchiveProvider provider = {NULL, open_archive, close_archive};
    MMMovieSession *movie;
    MMVfs *vfs = NULL;
    MMMovieContent *content = NULL;
    int ok = 0, status;
    status = mm_movie_session_open(stream, policy, &movie);
    if (status != MM_MOVIE_OK)
    {
        fprintf(stderr, "Cannot read movie root (%d)\n", status);
        return 0;
    }
    if (auto_content)
    {
        vfs = mm_vfs_create(NULL);
        if (vfs && mount_retail(vfs, input->path))
            content = mm_movie_content_open(movie, vfs, &provider);
        if (content && bodies == FRAME_BODIES)
            ok = check_frame_bodies(movie, input, content);
        else if (content)
            ok = bodies != NO_BODY ? check_bodies(movie, input, content, bodies) : check_frame(movie, input, content);
        else
            fprintf(stderr, "Cannot mount retail content from %s\n", input->path);
    }
    else
        ok = actors ? check_actors(movie, input, open_source, input) : check_camera(movie, input, open_source, input);
    mm_movie_content_close(content);
    mm_vfs_destroy(vfs);
    mm_movie_session_close(movie);
    mm_native_file_close(input->file);
    return ok;
}

typedef struct NativeArchiveTest
{
    const char *path;
    MMPrivateArchive *archive;
    int live_calls, select_live, diagnose;
} NativeArchiveTest;

static int test_live_path(void *p, void (*lookup)(MMNativeArchiveLookup *), MMNativeArchiveLookup *request)
{
    NativeArchiveTest *test = p;
    MMNativePathChar expected[MM_STRING_MAX + 1];
    (void)lookup;
    ++test->live_calls;
    if (!mm_native_archive_filename(test->path, expected, NULL) ||
        !mm_native_paths_equal(mm_native_filename_path(request->name), expected))
        return MM_ARCHIVE_INVALID_PATH_ENCODING;
    if (test->diagnose)
        mm_native_diagnostics_record_assertion("Live lookup diagnostic");
    request->selected = test->select_live;
    if (test->archive)
    {
        request->reader = mm_private_archive_reader(test->archive);
        request->cache = mm_private_archive_cache_create(test->archive, 0, NULL, NULL, NULL);
        if (!request->cache)
            return MM_ARCHIVE_MEMORY;
    }
    return MM_ARCHIVE_READ_OK;
}

static int reject_reader(void *context)
{
    (void)context;
    return 0;
}

static int accept_clean_reader(void *context)
{
    (void)context;
    return mm_native_diagnostics_assertion() == NULL;
}

static int check_counted_live(const char *path)
{
    const MMU32 type = 0x54455354UL;
    const size_t bytes = strlen(path);
    const char working[] = "working.chk";
    const char unrepresentable[] = "missing-\xf0\x9f\x8e\xac.chk";
    const MMPrivateArchiveProfile profile = mm_native_archive_profile(MM_TEXT_WINDOWS, 0, 0, 0);
    MMArchiveReaderOptions options = {0};
    MMNativeArchiveOpenOptions open_options = {NULL, MM_CHUNK_NAME_WIRE_BYTES, MM_NATIVE_ARCHIVE_STORED, 0, 1};
    NativeArchiveTest source = {0};
    MMNativeArchivePathHost host = {NULL, NULL, 0, NULL, test_live_path};
    MMNativeArchiveInput input = {0};
    MMArchiveReader *previous;
    MMArchiveWriter writer;
    MMChunkTable *table;
    MMChunkEntry entry, failed = {0};
    MMU32 number;
    void *fixed;
    char *counted = malloc(bytes + 1);
    int ok = 0;
    if (!counted)
        return 0;
    memcpy(counted, path, bytes);
    counted[bytes] = '!';
    open_options.reader = &options;
    source.path = path;
    host.context = &source;
    if (mm_native_archive_input_open_path(&input, counted, bytes, &open_options, &host, NULL) != MM_ARCHIVE_READ_OK ||
        source.live_calls || input.live || !input.stored.index)
        goto done;
    previous = input.reader;
    open_options.mode = MM_NATIVE_ARCHIVE_PREVIEW;
    source.select_live = 1;
    host.ansi = 1;
    if (mm_native_archive_input_open_path(&input, "a\0b", 3, &open_options, &host, NULL) != MM_ARCHIVE_PATH_ARGUMENT ||
        mm_native_archive_input_open_path(&input, counted, (size_t)-1, &open_options, &host, NULL) !=
            MM_ARCHIVE_PATH_ARGUMENT ||
        mm_native_archive_input_open_path(&input, unrepresentable, sizeof(unrepresentable) - 1, &open_options,
                                          &host, NULL) == MM_ARCHIVE_READ_OK ||
        source.live_calls || input.reader != previous)
        goto done;
    host.ansi = 0;
    source.path = working;
    source.diagnose = 1;
    if (mm_native_archive_input_open_path(&input, working, sizeof(working) - 1, &open_options, &host, NULL) !=
            MM_ARCHIVE_INVALID_PAYLOAD ||
        source.live_calls != 1 || input.reader != previous || !mm_native_diagnostics_assertion())
        goto done;
    mm_native_diagnostics_clear_assertion();
    source.select_live = 0;
    source.path = path;
    options.accept = accept_clean_reader;
    if (mm_native_archive_input_open_path(&input, counted, bytes, &open_options, &host, NULL) != MM_ARCHIVE_READ_OK ||
        source.live_calls != 1 + (bytes <= MM_STRING_MAX && mm_native_archive_filename(path, NULL, NULL)) ||
        input.live || !input.stored.index ||
        input.mode != MM_NATIVE_ARCHIVE_PREVIEW)
        goto done;
    previous = input.reader;
    options.accept = reject_reader;
    if (mm_native_archive_input_open_path(&input, counted, bytes, &open_options, &host, NULL) != MM_ARCHIVE_READER_REJECTED ||
        input.reader != previous)
        goto done;
    options.accept = NULL;
    source.diagnose = 0;
    source.archive = mm_native_private_archive_temporary(&profile);
    if (!source.archive)
        goto done;
    writer = mm_private_archive_writer(source.archive);
    if (mm_chunk_add_bytes(&writer.edit, writer.payloads->files, type, "live", 4, &number) != MM_CHUNK_OK)
        goto done;
    table = mm_private_archive_reader(source.archive)->storage->owner->files.index;
    if (!mm_chunk_table_entry(table, 0, &entry) || !(fixed = mm_chunk_table_fixed(table, 0, NULL)))
        goto done;
    entry.child_count = 1;
    mm_chunk_record_set(fixed, 0, &entry);
    source.select_live = 1;
    source.path = working;
    open_options.mode = MM_NATIVE_ARCHIVE_LIVE;
    if (mm_native_archive_input_open_path(&input, working, sizeof(working) - 1, &open_options, &host, &failed) !=
            MM_ARCHIVE_INVALID_LIVE_CHILD || failed.type != type || failed.number != number || input.reader != previous)
        goto done;
    open_options.check_live_links = 0;
    ok = mm_native_archive_input_open_path(&input, working, sizeof(working) - 1, &open_options, &host, NULL) ==
             MM_ARCHIVE_READ_OK &&
         input.live && input.mode == MM_NATIVE_ARCHIVE_LIVE && !input.stored.index;
done:
    mm_native_diagnostics_clear_assertion();
    mm_native_archive_input_close(&input);
    mm_private_archive_close(source.archive);
    free(counted);
    return ok;
}

static int check_index(void *file, const char *path, MMU32 type, int movie, SeekInput *seek, int actors,
                       int auto_content, int bodies)
{
    const unsigned short native_order = 1;
    MMChunkPolicy policy = {0, 0, 516}; /* Legacy counted name plus terminator and encoding. */
    const MMArchiveReaderOptions options = {0x7fffffffUL, 0x7fffffffUL, 0x0303, NULL, NULL, NULL, NULL, NULL};
    MMReadStream stream;
    MMNativeArchiveInput input = {0};
    MMArchiveReader *reader;
    MMChunkAccess access;
    MMChunkEntry entry;
    MMReadStream payload;
    MMU32 position, count;
    unsigned char magic[4], prefix[4];
    int ok;

    policy.native_big_endian = *(const unsigned char *)&native_order == 0;
    stream.length = 123;
    if (mm_native_file_read_stream(NULL, &stream) || stream.length != 123 ||
        !mm_native_file_read_stream(file, &stream) ||
        !mm_read_exact(&stream, 0, magic, sizeof(magic)) ||
        mm_read_exact(&stream, stream.length, prefix, 1))
        return 0;
    if (movie)
        return check_movie(&stream, &policy);
    if (seek)
        return check_seek(&stream, &policy, seek, actors, auto_content, bodies);
    if (!check_counted_live(path) ||
        mm_native_archive_input_open_utf8(&input, path, 0, MM_CHUNK_NAME_WIRE_BYTES, &options) != MM_ARCHIVE_READ_OK)
    {
        mm_native_archive_input_close(&input);
        return 0;
    }
    reader = input.reader;
    access = mm_archive_reader_access(reader);
    count = access.count;
    ok = mm_archive_reader_catalog(reader, NULL, NULL, NULL, NULL) == MM_ARCHIVE_CATALOG_OK &&
         mm_chunk_type_at(&access, type, 0, &entry, &position) == MM_CHUNK_OK &&
         mm_archive_reader_read_stored(reader, &entry, prefix, sizeof(prefix)) &&
         mm_archive_reader_payload(reader, position, &payload) == MM_ARCHIVE_READ_OK &&
         mm_read_exact(&payload, 0, prefix, sizeof(prefix)) &&
         mm_read_exact(&stream, 0, prefix, sizeof(prefix)) &&
         memcmp(magic, prefix, sizeof(magic)) == 0;
    ok = ok && mm_native_archive_input_open_utf8(&input, "", 0, MM_CHUNK_NAME_WIRE_BYTES, &options) ==
                   MM_ARCHIVE_INVALID_PATH && input.reader == reader;
    if (ok)
        printf("%lu indexed chunks, first requested type at chunk 0x%08lx (%lu stored bytes)\n",
               (unsigned long)count, (unsigned long)entry.number, (unsigned long)entry.bytes);
    mm_native_archive_input_close(&input);
    return ok;
}

static int check_legacy_paths(void)
{
    char path[MM_STRING_MAX + 1], out[MM_STRING_MAX + 1];
    memset(path, 'a', sizeof(path));
    return mm_native_archive_legacy_path("", 0, 1, NULL, out) == MM_ARCHIVE_PATH_EMPTY &&
           mm_native_archive_legacy_path("a\0b", 3, 0, NULL, out) == MM_ARCHIVE_PATH_EMPTY &&
           mm_native_archive_legacy_path(path, sizeof(path), 0, NULL, out) == MM_ARCHIVE_PATH_TOO_LONG &&
           mm_native_archive_legacy_path(path, sizeof(path), 1, NULL, out) == MM_ARCHIVE_PATH_TOO_LONG &&
           mm_native_archive_legacy_path(path, MM_STRING_MAX, 1, NULL, out) == MM_ARCHIVE_PATH_OK &&
           !memcmp(out, path, MM_STRING_MAX) && !out[MM_STRING_MAX] &&
           mm_native_archive_legacy_path("caf\xc3\xa9", 5, 1, NULL, out) == MM_ARCHIVE_PATH_OK &&
           !strcmp(out, "caf\xe9") &&
           mm_native_archive_legacy_path("\xf0\x9f\x8e\xac", 4, 1, NULL, out) == MM_ARCHIVE_PATH_LOSSY &&
           mm_native_archive_legacy_path("a\xe2\x82", 3, 1, NULL, out) == MM_ARCHIVE_PATH_BAD_UTF8 &&
           mm_native_archive_legacy_path("a\xe2\x82", 3, 0, NULL, out) == MM_ARCHIVE_PATH_OK &&
           !strcmp(out, "a\xe2\x82");
}

static int check_file_text_profiles(void)
{
    static const unsigned char ansi[] = {'A', 0, 'Z'};
    static const unsigned char big[] = {0, 'A', 0, 0, 0, 'Z'};
    static const unsigned char little[] = {'A', 0, 0, 0, 'Z', 0};
    static const unsigned short units[] = {'A', 0, 'Z'};
    const unsigned short one = 1;
    const MMFileTextConverter narrow = mm_native_file_text_converter(MM_TEXT_WINDOWS);
    const MMFileTextConverter wide = mm_native_file_text_converter(MM_TEXT_UTF16_LE);
    const MMFileTextConverter mac = mm_native_file_text_converter(MM_TEXT_UTF16_BE);
    unsigned char bytes[3] = {1, 2, 3};
    unsigned short words[3];

    if (narrow.current_encoding != MM_TEXT_WINDOWS || narrow.default_byte_encoding != MM_TEXT_WINDOWS ||
        narrow.native_unicode_encoding != MM_TEXT_UTF16_LE || narrow.output_unit != 1 ||
        wide.current_encoding != MM_TEXT_UTF16_LE || wide.default_byte_encoding != MM_TEXT_WINDOWS ||
        wide.native_unicode_encoding != MM_TEXT_UTF16_LE || wide.output_unit != 2 ||
        mac.current_encoding != MM_TEXT_UTF16_BE || mac.default_byte_encoding != MM_TEXT_MAC ||
        mac.native_unicode_encoding != MM_TEXT_UTF16_BE || mac.output_unit != 2 ||
        narrow.native_big_endian != (((const unsigned char *)&one)[0] == 0) ||
        wide.native_big_endian != narrow.native_big_endian || mac.native_big_endian != narrow.native_big_endian)
        return 0;

    return narrow.convert(narrow.context, big, sizeof(big), MM_TEXT_UTF16_BE, NULL, 0) == 3 &&
           narrow.convert(narrow.context, little, sizeof(little), MM_TEXT_UTF16_LE, bytes, 2) == 0 &&
           bytes[0] == 1 && bytes[1] == 2 && bytes[2] == 3 &&
           narrow.convert(narrow.context, little, sizeof(little), MM_TEXT_UTF16_LE, bytes, 0) == 3 &&
           bytes[0] == 1 && bytes[1] == 2 && bytes[2] == 3 &&
           narrow.convert(narrow.context, little, sizeof(little), MM_TEXT_UTF16_LE, bytes, sizeof(bytes)) == 3 &&
           !memcmp(bytes, ansi, sizeof(ansi)) &&
           narrow.convert(narrow.context, little, sizeof(little) - 1, MM_TEXT_UTF16_LE, NULL, 0) == 0 &&
           wide.convert(wide.context, ansi, sizeof(ansi), MM_TEXT_WINDOWS, words, 3) == 3 &&
           !memcmp(words, units, sizeof(units)) &&
           mac.convert(mac.context, big, sizeof(big), MM_TEXT_UTF16_BE, words, 3) == 3 &&
           !memcmp(words, units, sizeof(units));
}

static int check_archive_profiles(void)
{
    static const int encodings[] = {MM_TEXT_MAC, MM_TEXT_WINDOWS, MM_TEXT_UTF16_BE, MM_TEXT_UTF16_LE};
    static const unsigned char utf16[] = {'A', 0, 0, 0, 'Z', 0};
    static const unsigned char ansi_title[] = {3, 3, 3, 'A', 0x92, 'Z', 0};
    static const unsigned char utf16_title[] = {4, 4, 0, 2, 0, 'A', 0, 'z', 0, 0};
    const unsigned short order = 1;
    const MMChunkPayloadServices payloads = {0};
    unsigned char wire[24];
    unsigned short converted[3];
    size_t i;
    MMU32 written, size;
    for (i = 0; i < sizeof(encodings) / sizeof(*encodings); ++i)
    {
        const int encoding = encodings[i];
        const unsigned unit = i < 2 ? 1 : 2;
        const int mac = i % 2 == 0;
        const MMPrivateArchiveProfile profile = mm_native_archive_platform_profile(mac, unit == 2, 1, 1);
        const MMScriptHost script = mm_native_archive_script_host(&profile);
        const MMChunkArchiveProfile compact = mm_native_chunk_archive_profile(&payloads, encoding, 0, 0);
        const MMChunkArchiveProfile expanded = mm_native_chunk_archive_profile(&payloads, encoding, 1, 1);
        const MMChunkTitleIO codec = mm_native_archive_title_codec(&profile);
        MMMovieTitle title;
        if (script.objects || script.storage || script.mark_memory || script.encoding != encoding ||
            script.unit_bytes != unit || script.convert != profile.convert ||
            script.convert(NULL, utf16, sizeof(utf16), MM_TEXT_UTF16_LE, converted, 3) != 3)
            return 0;
        if (compact.payloads != &payloads || compact.expanded || compact.allocator || compact.io.copy_allocator ||
            compact.index.table_allocator || compact.index.legacy_name != profile.legacy_name ||
            compact.index.trash_unused || compact.write.scan_all_references || compact.write.invalidate_number ||
            compact.write.max_references != 65535 || compact.write.system != (MMU32)encoding ||
            compact.max_name_bytes != 516 || !expanded.expanded || expanded.allocator ||
            expanded.index.table_allocator || !expanded.index.trash_unused || !expanded.write.scan_all_references ||
            !expanded.write.invalidate_number || expanded.write.max_references != MM_STORAGE_LIMIT)
            return 0;
        written = 99;
        size = 2 + 4 * unit;
        memset(wire, 0xa5, sizeof(wire));
        if (profile.encoding != encoding || profile.unit != unit || !profile.expanded || !profile.trash_unused ||
            codec.swapped_unicode_encoding != (mac ? MM_TEXT_UTF16_LE : MM_TEXT_UTF16_BE) ||
            profile.legacy_name(NULL, "Az", wire, size - 1, &written) || written != 99 || wire[0] != 0xa5 ||
            !profile.legacy_name(NULL, "Az", wire, size, &written) || written != size ||
            !mm_movie_title_init(&title, unit) || !mm_movie_title_read_wire(&title, wire, written, &codec) ||
            title.count != 2 || (unit == 1 ? memcmp(title.text, "Az", 2) : title.text[0] != 'A' || title.text[1] != 'z') ||
            profile.convert(NULL, utf16, sizeof(utf16), MM_TEXT_UTF16_LE, converted, 0) != 3 ||
            profile.convert(NULL, utf16, sizeof(utf16), MM_TEXT_UTF16_LE, converted, 3) != 3)
            return 0;
        if (unit == 1 ? memcmp(converted, "A\0Z", 3) : converted[0] != 'A' || converted[1] || converted[2] != 'Z')
            return 0;
        if (encoding == MM_TEXT_WINDOWS)
        {
            if (!mm_movie_title_read_wire(&title, ansi_title, sizeof(ansi_title), &codec) ||
                title.count != 3 || memcmp(mm_movie_title_text(&title), ansi_title + 3, 3))
                return 0;
            if (*(const unsigned char *)&order &&
                (!mm_movie_title_read_wire(&title, utf16_title, sizeof(utf16_title), &codec) ||
                 title.count != 2 || memcmp(mm_movie_title_text(&title), "Az", 2)))
                return 0;
            if (mm_movie_title_read_wire(&title, ansi_title, sizeof(ansi_title) - 1, &codec) || title.count)
                return 0;
        }
    }
    return 1;
}

static int reject_listing_write(void *context, void *file, MMU32 offset, const void *bytes, size_t count)
{
    (void)context;
    (void)file;
    (void)offset;
    (void)bytes;
    (void)count;
    return 0;
}

static int check_wide_chunky_listing(MMChunkOwnerRead *reader)
{
    static const unsigned short expected[] = {0xfeff, 'B', 'Y', 'T', 'E', '\r', '\n', '\r', '\n'};
    const MMPrivateArchiveProfile profile = mm_native_archive_platform_profile(0, 1, 0, 0);
    const MMBlockFileServices *blocks = mm_native_archive_file_blocks();
    MMBlockFileServices failing = *blocks;
    void *file = blocks->create_temp(blocks->context);
    unsigned short copy[sizeof(expected) / sizeof(*expected)];
    MMFileSink sink;
    MMNativeListingOutput output = {0};
    int ok;
    if (!file)
        return 0;
    mm_file_sink_init(&sink, blocks, expected, sizeof(*expected));
    mm_file_sink_set_file(&sink, file);
    output.file = &sink;
    ok = mm_native_chunky_list(reader, &profile, &output) && sink.position == sizeof(expected) &&
         blocks->read(blocks->context, file, 0, copy, sizeof(copy)) && !memcmp(copy, expected, sizeof(copy));
    failing.write = reject_listing_write;
    sink.files = &failing;
    ok = ok && !mm_native_chunky_list(reader, &profile, &output) && sink.failed && sink.position == sizeof(expected);
    mm_file_sink_set_file(&sink, NULL);
    blocks->release(blocks->context, file);
    return ok;
}

static int check_temporary_archive(void)
{
    const MMU32 type = 0x54455354UL;
    const char payload[] = "snapshot chunk";
    MMPrivateArchiveProfile profile = mm_native_archive_profile(MM_TEXT_WINDOWS, MM_TEXT_UTF16_LE, 0, 0);
    MMPrivateArchive *archive = mm_native_private_archive_temporary(&profile);
    MMChunkOwnerRead *reader;
    MMArchiveWriter writer;
    MMChunkAccess chunks;
    MMChunkLocation cached;
    MMOwnedBlock block;
    MMBlockIO io;
    MMU32 number, position, flags;
    char copy[sizeof(payload)];
    int ok;
    if (!archive)
        return 0;
    reader = mm_private_archive_reader(archive);
    writer = mm_private_archive_writer(archive);
    if (mm_owned_block_init(&block, reader->payloads.handles, reader->payloads.files) != MM_DATA_OK)
    {
        mm_private_archive_close(archive);
        return 0;
    }
    ok = check_wide_chunky_listing(reader) &&
         mm_block_file_get_flags(reader->payloads.files, reader->storage->owner->files.main_file, &flags) &&
         (flags & (MM_FILE_WRITE | MM_FILE_TEMP)) == (MM_FILE_WRITE | MM_FILE_TEMP) &&
         mm_private_archive_reopen(archive) == MM_CHUNK_BAD_FILE &&
         mm_chunk_add_bytes(&writer.edit, writer.payloads->files, type, payload, sizeof(payload), &number) ==
             MM_CHUNK_OK;
    chunks = mm_chunk_owner_access(reader->storage);
    ok = ok && mm_chunk_find(&chunks, type, number, &position) == MM_CHUNK_OK &&
         mm_chunk_owner_cache(reader->storage, position, &cached) == MM_CHUNK_OK &&
         cached.file != reader->storage->owner->files.main_file &&
         mm_chunk_payload_bind_block(&reader->payloads, reader, type, number, &block) == MM_CHUNK_PAYLOAD_OK &&
         block.file == cached.file;
    mm_private_archive_close(archive);
    ok = ok && mm_owned_block_io(&block, &io) == MM_DATA_OK &&
         mm_block_read(&io, 0, copy, sizeof(copy), 0) == MM_DATA_OK && !memcmp(payload, copy, sizeof(copy));
    mm_owned_block_clear(&block);
    return ok;
}

static MMU32 named_file_tick(void *context) { (void)context; return 42; }
static MMI32 named_file_temporary_type(void *context) { (void)context; return 0x00544d50L; }

static void *reject_source_cache(void *context, void *old, MMU32 old_bytes, MMU32 bytes, int priority)
{
    (void)old;
    (void)old_bytes;
    (void)bytes;
    (void)priority;
    ++*(int *)context;
    return NULL;
}

static void release_source_cache(void *context, void *memory, MMU32 bytes)
{
    (void)context;
    (void)memory;
    (void)bytes;
}

static int check_registered_counted_input(const MMSharedArchiveCacheServices *live, const MMFilenameValue *name,
                                          MMChunkOwnerRead *expected, MMArchiveReader **reader)
{
    char utf8[MM_STRING_UTF8_MAX];
    size_t count = mm_string_value_count(&name->path);
    MMArchiveReaderOptions reader_options = {0};
    MMNativeArchiveOpenOptions options = {NULL, MM_CHUNK_NAME_WIRE_BYTES, MM_NATIVE_ARCHIVE_PREVIEW, 0, 1};
    MMNativeArchivePathHost host = {0};
    MMNativeArchiveInput input = {0};
    int ok;
#ifdef _WIN32
    if (mm_string_text_utf8(mm_native_text_host(), mm_native_filename_path(name), count,
                            name->path.unit, utf8, sizeof(utf8), &count) != 1)
        return 0;
    host.ansi = 1;
#else
    memcpy(utf8, mm_native_filename_path(name), count);
#endif
    options.reader = &reader_options;
    host.live = live;
    ok = mm_native_archive_input_open_path(&input, utf8, count, &options, &host, NULL) == MM_ARCHIVE_READ_OK &&
         input.live_reader == expected && (expected ? input.live != NULL : input.stored.index != NULL);
    if (ok)
        *reader = mm_archive_reader_retain(input.reader);
    mm_native_archive_input_close(&input);
    return ok && *reader != NULL;
}

static int archive_kept_payload(MMArchiveReader *reader, MMU32 type, MMU32 number,
                                char *copy, size_t size, const char *expected)
{
    MMReadStream stream;
    MMU32 position;
    const MMChunkAccess chunks = mm_archive_reader_access(reader);
    return mm_chunk_find(&chunks, type, number, &position) == MM_CHUNK_OK &&
           mm_archive_reader_payload(reader, position, &stream) == MM_ARCHIVE_READ_OK &&
           stream.length == size && mm_read_exact(&stream, 0, copy, size) && !memcmp(copy, expected, size);
}

static int check_working_archive(const MMBlockFileServices *blocks)
{
    static const MMU32 type = 0x54455354UL;
    static const char payload[] = "registered archive";
    const MMPrivateArchiveProfile format = mm_native_archive_platform_profile(0, sizeof(MMNativePathChar) == 2, 0, 0);
    MMWorkingArchiveProvider provider;
    MMNativeFilename path;
    MMFilenameValue name = mm_native_filename_view(&path);
    const MMNamedArchiveCacheServices *services = mm_working_archive_init(&provider, blocks, &format, NULL, NULL, NULL);
    MMNamedArchiveCacheServices rejecting = *services;
    static const MMResourceServices stored = {0};
    MMSharedArchiveCacheServices live = {0};
    MMNativeArchiveCacheProfile sources = {0};
    MMStorageAllocator reject = {NULL, reject_source_cache, release_source_cache};
    MMResourceCache *cache, *alias;
    MMPrivateArchive *archive;
    MMChunkOwnerRead *reader;
    MMArchiveReader *held = NULL;
    MMArchiveWriter writer;
    MMOwnedBlock block;
    MMBlockIO io;
    MMU32 number;
    char copy[sizeof(payload)];
    int ok, saved, rejected = 0;
    live.working = services;
    sources.live = &live;
    sources.stored = &stored;
    sources.expanded = format.expanded;
    sources.max_name_bytes = MM_CHUNK_NAME_WIRE_BYTES;
    mm_filename_owned_init(&name, NULL);
    if (!mm_block_file_temp_name(blocks, NULL, &name))
        return 0;
    cache = mm_private_archive_open_named_cache(services, &name, 1, 128);
    if (!cache)
        return 0;
    archive = cache->file;
    reader = mm_resource_cache_reader(cache);
    writer = mm_private_archive_writer(archive);
    ok = reader->payloads.files == blocks &&
         mm_chunk_add_bytes(&writer.edit, writer.payloads->files, type, payload, sizeof(payload), &number) == MM_CHUNK_OK;
    alias = mm_native_archive_open_cache(&sources, &name, 0, 256);
    ok = ok && alias && alias != cache && cache->budget == 128 && alias->budget == 256 &&
         mm_resource_cache_reader(alias) == reader && mm_resource_cache_contains(alias, type, number, 0);
    saved = ok && mm_private_archive_save(archive, type) &&
            mm_block_file_set_flags(blocks, reader->storage->owner->files.main_file, 0, MM_FILE_TEMP);
    if (alias)
        mm_resource_cache_release(alias);
    mm_resource_cache_release(cache);
    if (!saved)
        return 0;

    ok = !mm_chunk_context_first(services->archives->registry) && !mm_block_file_find(blocks, &name);
    cache = mm_native_archive_open_cache(&sources, &name, 0, 128);
    if (cache && mm_owned_block_init(&block, cache->services.handles, cache->services.block_files) == MM_DATA_OK)
    {
        ok = ok && cache->wire_index && !mm_resource_cache_reader(cache) &&
             mm_resource_cache_read_block(cache, type, number, &block) == MM_CHUNK_OK &&
             mm_owned_block_io(&block, &io) == MM_DATA_OK &&
             mm_block_read(&io, 0, copy, sizeof(copy), 0) == MM_DATA_OK && !memcmp(payload, copy, sizeof(copy));
        mm_owned_block_clear(&block);
    }
    else
        ok = 0;
    if (cache)
        mm_resource_cache_release(cache);

    cache = mm_native_archive_open_cache(&sources, &name, 1, 128);
    reader = cache ? mm_resource_cache_reader(cache) : NULL;
    ok = ok && reader && reader->storage->owner->add_to_extra &&
         mm_resource_cache_contains(cache, type, number, 0) && check_registered_counted_input(&live, &name, reader, &held);
    if (cache)
        mm_resource_cache_release(cache);
    ok = ok && mm_block_file_find(blocks, &name) && archive_kept_payload(held, type, number, copy, sizeof(copy), payload);
    mm_archive_reader_close(held);
    held = NULL;
    ok = ok && !mm_block_file_find(blocks, &name) && check_registered_counted_input(&live, &name, NULL, &held) &&
         archive_kept_payload(held, type, number, copy, sizeof(copy), payload);
    mm_archive_reader_close(held);

    reject.context = &rejected;
    rejecting.owner_allocator = &reject;
    live.working = &rejecting;
    cache = mm_native_archive_open_cache(&sources, &name, 1, 128);
    ok = ok && !cache && rejected == 1 && !mm_block_file_find(blocks, &name);
    if (cache)
        mm_resource_cache_release(cache);
    return mm_native_path_delete(mm_native_filename_path(&name)) && ok;
}

static void count_compile_line(void *context, const void *line)
{
    (void)line;
    ++*(int *)context;
}

static int check_standalone_compile(const MMBlockFileServices *blocks)
{
    static const char text[] = "CHUNK('DATA', 1) BYTE 42 ENDCHUNK\r\n";
    const MMFilenamePathHost paths = mm_native_filename_path_host();
    MMNativeFilename input, result;
    MMFilenameValue source = mm_native_filename_view(&input);
    MMFilenameValue destination = mm_native_filename_view(&result);
    MMChunkPayloadServices payloads = {0};
    MMChunkArchiveProfile profile;
    MMChunkyArchiveOutput output = {0};
    MMNativeChunkyCompileHost compile = {0};
    MMChunkArchive *archive;
    MMBlockFile extent;
    void *file;
    unsigned char byte = 0;
    int diagnostics = 0, packed, ok;

    mm_filename_owned_init(&source, NULL);
    mm_filename_owned_init(&destination, NULL);
    if (!mm_block_file_temp_name(blocks, NULL, &source) ||
        !mm_block_file_temp_name(blocks, NULL, &destination))
        return 0;
    file = mm_block_file_open(blocks, &source, MM_FILE_WRITE, 1);
    if (!file)
        return 0;
    ok = blocks->write(blocks->context, file, 0, text, sizeof(text) - 1);
    blocks->release(blocks->context, file);

    payloads.handles = mm_chunk_handle_services();
    payloads.files = blocks;
    profile = mm_native_chunk_archive_profile(&payloads, source.path.unit == 2 ? MM_TEXT_UTF16_LE : MM_TEXT_WINDOWS,
                                              0, 0);
    output.profile = &profile;
    output.paths = &paths;
    compile.output = &output;
    compile.context = &diagnostics;
    compile.write_line = count_compile_line;
    ok = ok && mm_native_chunky_compile(&source, &destination, &compile) && !diagnostics;
    archive = ok ? mm_chunk_archive_open_named(&profile, &destination, 0, NULL, NULL) : NULL;
    if (archive)
    {
        ok = mm_chunk_owner_locate(mm_chunk_archive_reader(archive)->storage, 0x44415441UL, 1, &extent, &packed) &&
             !packed && extent.length == 1 && blocks->read(blocks->context, extent.file, extent.offset, &byte, 1) &&
             byte == 42;
        ok = mm_chunk_archive_close(archive) == MM_CHUNK_OK && ok;
    }
    else
        ok = 0;
    if (mm_filename_exists(&destination, &paths) == MM_FILENAME_YES)
        ok = mm_filename_delete(&destination, &paths) && ok;
    return mm_filename_delete(&source, &paths) && ok;
}

static int check_named_stream(const MMNativePathChar *path, void *reference)
{
    MMFileRegistry registry;
    MMRegisteredFile *record, *alias, *temporary;
    const MMBlockFileServices *blocks;
    MMNativeFileService service;
    MMFileOpsHost ops = {0};
    MMNativeFileNames names = {0};
    MMFilenameNamingState sequence = {0};
    MMNativeFilename input, path_copy, cached_directory;
    MMFilenameValue name = mm_native_filename_view(&input), query = mm_native_filename_view(&path_copy);
    const MMFilenameValue directory = mm_native_filename_view(&cached_directory);
    MMNativeChunkyImport import = {0};
    MMLexText spelling;
    MMChunkyImportPath resolved;
    MMReadStream expected, stream;
    char header[MM_CHUNK_PREFIX_BYTES], copy[MM_CHUNK_PREFIX_BYTES];
    int ok, count = 0;
    while (count <= MM_STRING_MAX && path[count])
        ++count;
    if (!count || count > MM_STRING_MAX)
        return 0;
    names.naming.path = mm_native_filename_path_host();
    names.naming.clock = named_file_tick;
    names.state = &sequence;
    names.temp_directory = &directory;
    names.temp_type = named_file_temporary_type;
    mm_filename_owned_init(&directory, NULL);
    mm_filename_owned_init(&name, NULL);
    spelling.length = (unsigned)count;
    memcpy(&spelling.units, path, (size_t)count * sizeof(*path));
    import.filename = name;
    import.lookup = mm_native_filename_case_host();
    resolved = mm_native_chunky_resolve_import(&import, &spelling);
    if (resolved.file != &import.filename || resolved.native || resolved.display_path != &import.filename.path)
        return 0;
    mm_filename_owned_copy(&query, &name, 0, NULL);
    if (!mm_native_file_registry_init(&registry, NULL))
        return 0;
    ops.registry = &registry;
    mm_native_file_bind_names(&ops, &names);
    blocks = mm_native_file_service_init(&service, &ops, NULL, NULL);
    record = mm_block_file_open(blocks, resolved.file, MM_FILE_DENY_WRITE, 0);
    if (!record)
    {
        mm_native_file_registry_dispose(&registry);
        return 0;
    }
    mm_filename_owned_init(&name, NULL);
    stream = mm_native_named_file_stream(record);
    alias = mm_block_file_acquire(blocks, &query);
    ok = record->object == record && mm_block_file_find(blocks, &query) == record &&
         alias == record && record->references->count == 2 &&
         mm_native_file_read_stream(reference, &expected) && stream.length == expected.length &&
         mm_read_exact(&expected, 0, header, sizeof(header));
    mm_file_ops_shutdown(&service.operations);
    ok = ok && !record->owner->open && mm_read_exact(&stream, 0, copy, sizeof(copy)) &&
         record->owner->open && !memcmp(header, copy, sizeof(copy));
    if (alias)
        blocks->release(blocks->context, alias);
    blocks->release(blocks->context, record);
    temporary = blocks->create_temp(blocks->context);
    ok = ok && temporary != NULL;
    if (temporary)
    {
        MMNativePathInfo info;
        mm_block_file_copy_name(blocks, temporary, &name);
        ok = ok && sequence.sequence && mm_block_file_find(blocks, &name) == temporary &&
             mm_native_path_info(mm_native_filename_path(&name), &info) == MM_NATIVE_FOUND;
        blocks->release(blocks->context, temporary);
        ok = ok && mm_native_path_info(mm_native_filename_path(&name), &info) == MM_NATIVE_MISSING;
    }
    ok = ok && !mm_block_file_find(blocks, &query) && check_working_archive(blocks) && check_standalone_compile(blocks);
    mm_native_file_registry_dispose(&registry);
    return ok;
}

int main(int argc, char **argv)
{
    MMNativeOpenOptions options;
    SeekInput input = {0};
    MMU32 type = 0;
    void *file;
    int i, movie, seek, actors, auto_content, bodies, ok;

    if (!check_legacy_paths())
    {
        fputs("Legacy archive path conversion failed\n", stderr);
        return 1;
    }
    if (!check_archive_profiles())
    {
        fputs("Native archive text profile failed\n", stderr);
        return 1;
    }
    if (!check_file_text_profiles())
    {
        fputs("Native file text conversion failed\n", stderr);
        return 1;
    }
    if (!check_temporary_archive())
    {
        fputs("Native temporary archive ownership failed\n", stderr);
        return 1;
    }

    movie = argc == 3 && strcmp(argv[2], "--movie") == 0;
    actors = argc >= 3 && strcmp(argv[2], "--actors") == 0;
    bodies = NO_BODY;
    if (argc >= 3 && strcmp(argv[2], "--body") == 0)
        bodies = BODY_PARTS;
    if (argc >= 3 && strcmp(argv[2], "--mesh") == 0)
        bodies = BODY_MESHES;
    if (argc >= 3 && strcmp(argv[2], "--frame-bodies") == 0)
        bodies = FRAME_BODIES;
    auto_content = bodies != NO_BODY || (argc >= 3 && strcmp(argv[2], "--seek") == 0);
    seek = actors || auto_content || (argc >= 3 && strcmp(argv[2], "--camera") == 0);
    if (seek ? !seek_input(&input, argc, argv, auto_content) : argc != 3 || (!movie && strlen(argv[2]) != 4))
    {
        fputs("Usage: engine-native-chunky-test FILE TYPE|--movie|(--camera|--actors) SCENE FRAME [SID CONTENT]\n",
              stderr);
        fputs("       engine-native-chunky-test FILE (--seek|--body|--mesh|--frame-bodies) SCENE FRAME RETAIL_CONTENT_DIRECTORY\n",
              stderr);
        return 1;
    }
    if (!movie && !seek)
        for (i = 0; i < 4; ++i)
            type = (type << 8) | (unsigned char)argv[2][i];
    mm_native_open_options_init(&options);
    file = mm_native_file_open(argv[1], &options);
    if (!file)
    {
        fprintf(stderr, "Cannot open %s\n", argv[1]);
        return 1;
    }
    if (!check_named_stream(argv[1], file))
    {
        fputs("Native named file stream failed\n", stderr);
        mm_native_file_close(file);
        return 1;
    }
    ok = check_index(file, argv[1], type, movie, seek ? &input : NULL, actors, auto_content, bodies);
    mm_native_file_close(file);
    if (!ok)
        fprintf(stderr, "Cannot read %s from %s\n", movie ? "movie metadata" : argv[2], argv[1]);
    return ok ? 0 : 1;
}
