/* Licensed under the MIT License. */
#include "nick_reconstruct.h"
#include "nick_images.h"
#include "mm/archive_reader.h"
#include "mm/movie_data.h"
#include "mm/native_archive_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PALETTE 0x474c4352UL /* GLCR */
#define TEXTURE 0x544d4150UL /* TMAP */
#define MASKED_BITMAP 0x4d424d50UL /* MBMP */
#define MM_NICK_MAX_PAYLOAD (128UL * 1024 * 1024)

typedef struct NickArchiveNames
{
    const char *disc, *expansion;
    MMNickArchiveRole role;
} NickArchiveNames;

enum { MM_NICK_ARCHIVE_COUNT = 10 };
static const NickArchiveNames mm_nick_archives[MM_NICK_ARCHIVE_COUNT] = {
    {"ACTOR.NTH", "NICKACTOR.3TH", MM_NICK_UNCHANGED},
    {"BKGDS.3CN", "NICKBKGDS.3CN", MM_NICK_BACKGROUND_CONTENT},
    {"BKGDS.NTH", "NICKBKGDS.3TH", MM_NICK_BACKGROUND_BROWSER},
    {"MTRL.NTH", "NICKMTRL.3TH", MM_NICK_MATERIAL_BROWSER},
    {"MTRLS.3CN", "NICKMTRLS.3CN", MM_NICK_MATERIAL_CONTENT},
    {"PROP.NTH", "NICKPROP.3TH", MM_NICK_PROP_BROWSER},
    {"SNDS.3CN", "NICKSNDS.3CN", MM_NICK_UNCHANGED},
    {"SOUND.NTH", "NICKSOUND.3TH", MM_NICK_SOUND_BROWSER},
    {"TDFS.3CN", "NICKTDFS.3CN", MM_NICK_UNCHANGED},
    {"TMPLS.3CN", "NICKTMPLS.3CN", MM_NICK_TEMPLATE_CONTENT}
};

typedef struct NickChunk
{
    MMU32 type, number, position, flags, child_count, length;
    unsigned char *bytes;
} NickChunk;

typedef struct NickArchive
{
    MMPrivateArchive *file;
    MMArchiveReader *reader;
    MMChunkAccess access;
    NickChunk *chunks;
    MMNickBrowserRow *browser;
    MMU32 count;
} NickArchive;

static int fail(MMNickReconstructionError *error, const char *message, MMNickPathKind path, const char *name)
{
    error->message = message;
    error->path = path;
    error->name = name;
    return 0;
}

static int describe_error(MMNickReconstructionError *error, const char *message)
{
    return fail(error, message, MM_NICK_NO_PATH, NULL);
}

static void *allocate_rows(MMU32 count, size_t width)
{
    if ((size_t)count != count || (count && width > (size_t)-1 / (size_t)count))
        return NULL;
    return calloc(count, width);
}

static void close_archive(NickArchive *archive)
{
    MMU32 i;
    if (archive->chunks)
        for (i = 0; i < archive->access.count; ++i)
            free(archive->chunks[i].bytes);
    free(archive->chunks);
    free(archive->browser);
    mm_archive_reader_close(archive->reader);
    mm_private_archive_close(archive->file);
}

static int read_archive(NickArchive *archive, const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                        MMNickPathKind path, const char *name, MMNickReconstructionError *error)
{
    MMArchiveReaderOptions options;
    MMU32 i, child_index;
    MMChunkEntry entry;
    MMChunkChild child;
    MMReadStream payload;
    memset(archive, 0, sizeof(*archive));
    archive->file = host->open(host->context, path, name, profile);
    if (!archive->file)
        return fail(error, "Cannot read chunky archive: ", path, name);
    memset(&options, 0, sizeof(options));
    options.max_packed_bytes = MM_NICK_MAX_PAYLOAD;
    if (mm_archive_reader_open_owner(mm_private_archive_reader(archive->file), &options, NULL, &archive->reader) !=
        MM_ARCHIVE_READ_OK)
        return fail(error, "Cannot read chunky archive index: ", path, name);
    archive->access = mm_archive_reader_access(archive->reader);
    archive->count = archive->access.count;
    archive->chunks = (NickChunk *)allocate_rows(archive->count, sizeof(*archive->chunks));
    if (archive->count && !archive->chunks)
        return describe_error(error, "Cannot allocate expansion chunks");
    for (i = 0; i < archive->count; ++i)
    {
        NickChunk *chunk = &archive->chunks[i];
        if (mm_chunk_at(&archive->access, i, &entry) != MM_CHUNK_OK ||
            mm_archive_reader_payload(archive->reader, i, &payload) != MM_ARCHIVE_READ_OK ||
            payload.length > MM_NICK_MAX_PAYLOAD)
            return fail(error, "Cannot decode chunk: ", path, name);
        chunk->type = entry.type;
        chunk->number = entry.number;
        chunk->position = i;
        chunk->flags = entry.flags;
        chunk->child_count = entry.child_count;
        chunk->length = payload.length;
        if (payload.length)
        {
            chunk->bytes = (unsigned char *)malloc(payload.length);
            if (!chunk->bytes)
                return describe_error(error, "Cannot allocate expansion payload");
            if (!mm_read_exact(&payload, 0, chunk->bytes, payload.length))
                return fail(error, "Cannot read chunk payload: ", path, name);
        }
        for (child_index = 0; child_index < entry.child_count; ++child_index)
            if (mm_chunk_child_at(&archive->access, i, child_index, &child) != MM_CHUNK_OK)
                return describe_error(error, "Cannot read chunk child");
    }
    return 1;
}

static int read_palette(const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                        MMNickPathKind path, const char *name, MMNickPalette *palette, MMNickReconstructionError *error)
{
    NickArchive archive;
    const char *message;
    MMU32 position;
    int ok;
    ok = read_archive(&archive, host, profile, path, name, error);
    if (ok)
    {
        if (mm_chunk_find(&archive.access, PALETTE, 0, &position) != MM_CHUNK_OK)
            ok = describe_error(error, "Missing base palette");
        else
        {
            const NickChunk *chunk = &archive.chunks[position];
            message = mm_nick_image_error(mm_nick_base_palette(chunk->bytes, chunk->length, palette));
            if (message)
                ok = describe_error(error, message);
        }
    }
    close_archive(&archive);
    return ok;
}

static int compare_chunks(const void *left, const void *right)
{
    const NickChunk *a = (const NickChunk *)left;
    const NickChunk *b = (const NickChunk *)right;
    if (a->type != b->type)
        return a->type < b->type ? -1 : 1;
    if (a->number != b->number)
        return a->number < b->number ? -1 : 1;
    return 0;
}

static const char *plan_browser(NickArchive *archive, MMNickArchiveRole role)
{
    MMU32 i, kept = 0;
    const char *error;
    archive->browser = (MMNickBrowserRow *)allocate_rows(archive->count, sizeof(*archive->browser));
    if (archive->count && !archive->browser)
        return "Cannot allocate browser plan";
    error = mm_nick_browser_plan(&archive->access, role, archive->browser);
    if (error)
        return error;
    for (i = 0; i < archive->count; ++i)
    {
        NickChunk *chunk = &archive->chunks[i];
        const MMNickBrowserRow *row = &archive->browser[i];
        if (row->removed)
        {
            free(chunk->bytes);
            chunk->bytes = NULL;
            continue;
        }
        chunk->number = row->number;
        if (kept != i)
        {
            archive->chunks[kept] = *chunk;
            chunk->bytes = NULL;
        }
        ++kept;
    }
    archive->count = kept;
    if (kept > 1)
        qsort(archive->chunks, kept, sizeof(*archive->chunks), compare_chunks);
    for (i = 1; i < kept; ++i)
        if (!compare_chunks(&archive->chunks[i - 1], &archive->chunks[i]))
            return "Browser renumbering collision";
    return NULL;
}

static const char *convert_chunks(NickArchive *archive, MMNickArchiveRole role, const MMNickPalette *palette,
                                  const MMNickImageMaps *maps, MMNickReconstructionStats *stats)
{
    int background = role == MM_NICK_BACKGROUND_BROWSER || role == MM_NICK_BACKGROUND_CONTENT;
    MMU32 i;
    const char *error;
    if (mm_nick_has_browser_plan(role))
    {
        error = plan_browser(archive, role);
        if (error)
            return error;
    }
    for (i = 0; i < archive->count; ++i)
    {
        NickChunk *chunk = &archive->chunks[i];
        error = mm_nick_rewrite_material(role, chunk->type, chunk->number, chunk->bytes, chunk->length);
        if (error)
            return error;
    }
    for (i = 0; i < archive->count; ++i)
    {
        NickChunk *chunk = &archive->chunks[i];
        MMNickImageResult result;
        switch (chunk->type)
        {
        case PALETTE: result = mm_nick_background_palette(chunk->bytes, chunk->length, palette); break;
        case TEXTURE: result = mm_nick_texture(chunk->bytes, chunk->length, maps); break;
        case MASKED_BITMAP: result = mm_nick_bitmap(chunk->bytes, chunk->length, maps, background); break;
        default: continue;
        }
        error = mm_nick_image_error(result);
        if (error)
            return error;
        if (chunk->type == PALETTE)
            ++stats->palettes;
        else
            ++stats->images;
    }
    return NULL;
}

static int write_payload(void *context, const MMStorageWriter *writer)
{
    const NickChunk *chunk = (const NickChunk *)context;
    return !writer->length || writer->write_at(writer->context, 0, chunk->bytes, chunk->length);
}

static void read_title(const NickArchive *archive, const NickChunk *chunk, const MMChunkTitleIO *codec,
                       unsigned unit, MMMovieTitle *label)
{
    mm_movie_title_init(label, unit);
    mm_archive_reader_title(archive->reader, chunk->position, label, codec);
}

static const char *write_archive(NickArchive *archive, MMPrivateArchive *file, const MMPrivateArchiveProfile *profile,
                                 MMNickArchiveRole role)
{
    const MMArchiveWriter writer = mm_private_archive_writer(file);
    const MMChunkTitleIO titles = mm_native_archive_title_codec(profile);
    MMU32 i, child_index;
    for (i = 0; i < archive->count; ++i)
    {
        NickChunk *chunk = &archive->chunks[i];
        MMMovieTitle label;
        char numeric_name[16];
        unsigned char wire[MM_CHUNK_NAME_WIRE_BYTES];
        const char *name;
        MMChunkNameValue value;
        if (mm_chunk_put_payload(&writer, chunk->type, chunk->number, chunk->length, write_payload, chunk) != MM_CHUNK_OK)
            return "Cannot write output chunk";
        read_title(archive, chunk, &titles, profile->unit, &label);
        name = mm_nick_rewrite_name(role, chunk->type, chunk->number, (char *)label.text, label.count, numeric_name);
        value.wire = wire;
        value.bytes = 0;
        value.characters = name == (const char *)label.text ? label.count : (MMU32)strlen(name);
        if (value.characters && !profile->legacy_name(NULL, name, wire, sizeof(wire), &value.bytes))
            return "Cannot encode output chunk name";
        if (mm_chunk_name_set_key(&writer.edit, &writer.names, chunk->type, chunk->number, &value) != MM_CHUNK_OK)
            return "Cannot write output chunk name";
    }
    for (i = 0; i < archive->count; ++i)
    {
        const NickChunk *chunk = &archive->chunks[i];
        for (child_index = 0; child_index < chunk->child_count; ++child_index)
        {
            MMChunkChild child;
            MMU32 position;
            if (mm_chunk_child_at(&archive->access, chunk->position, child_index, &child) != MM_CHUNK_OK)
                return "Cannot read chunk child";
            if (archive->browser && mm_chunk_find(&archive->access, child.type, child.number, &position) == MM_CHUNK_OK)
                child.number = archive->browser[position].number;
            mm_nick_rewrite_link(role, chunk->type, chunk->number, &child);
            if (mm_chunk_adopt(&writer.edit, chunk->type, chunk->number, &child, 0) != MM_CHUNK_OK)
                return "Invalid output chunk link";
        }
    }
    /* Restore flags after every incoming link has been adopted. Clearing a
     * loner flag on an unreferenced row may remove it from the archive. */
    for (i = 0; i < archive->count; ++i)
    {
        const NickChunk *chunk = &archive->chunks[i];
        if (mm_chunk_set_flag(&writer.edit, chunk->type, chunk->number, MM_CHUNK_FOREST,
                              (chunk->flags & MM_CHUNK_FOREST) != 0) != MM_CHUNK_OK ||
            mm_chunk_set_flag(&writer.edit, chunk->type, chunk->number, MM_CHUNK_LONER,
                              (chunk->flags & MM_CHUNK_LONER) != 0) != MM_CHUNK_OK)
            return "Cannot write output chunk flags";
    }
    if (!mm_private_archive_save(file, MM_MOVIE_CREATOR))
        return "Cannot save output archive";
    return NULL;
}

static int save_output(NickArchive *archive, const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                       const NickArchiveNames *names, MMNickArchiveRole role, MMNickReconstructionError *error)
{
    MMPrivateArchive *output = host->open(host->context, MM_NICK_OUTPUT_PATH, names->expansion, profile);
    const char *message;
    if (!output)
        return fail(error, "Cannot create output archive: ", MM_NICK_OUTPUT_PATH, names->expansion);
    message = write_archive(archive, output, profile, role);
    mm_private_archive_close(output);
    return message ? describe_error(error, message) : 1;
}

static int convert_archive(const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                           const NickArchiveNames *names, const MMNickPalette *palette, const MMNickImageMaps *maps,
                           MMNickReconstructionStats *stats, MMNickReconstructionError *error)
{
    NickArchive archive;
    const char *message;
    int ok;
    ok = read_archive(&archive, host, profile, MM_NICK_DISC_PATH, names->disc, error);
    if (ok && (message = convert_chunks(&archive, names->role, palette, maps, stats)) != NULL)
        ok = describe_error(error, message);
    if (ok)
        ok = save_output(&archive, host, profile, names, names->role, error);
    if (ok)
    {
        stats->chunks += archive.count;
        ++stats->archives;
    }
    close_archive(&archive);
    return ok;
}

int mm_nick_reconstruct(const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                        MMNickReconstructionStats *stats, MMNickReconstructionError *error)
{
    MMNickPalette source, target;
    MMNickImageMaps maps;
    unsigned i;
    memset(stats, 0, sizeof(*stats));
    memset(error, 0, sizeof(*error));
    if (profile->unit != 1 || !profile->legacy_name)
        return describe_error(error, "Invalid expansion archive profile");
    if (!read_palette(host, profile, MM_NICK_DISC_PATH, "NICK3D.CHK", &source, error) ||
        !read_palette(host, profile, MM_NICK_BASE_PATH, NULL, &target, error))
        return 0;
    mm_nick_image_maps(&source, &target, &maps);
    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
        if (!host->has_disc_file(host->context, mm_nick_archives[i].disc))
            return fail(error, "Missing disc file: ", MM_NICK_DISC_LEAF, mm_nick_archives[i].disc);
    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
        if (!convert_archive(host, profile, &mm_nick_archives[i], &target, &maps, stats, error))
            return 0;
    return 1;
}

static int image_type(MMU32 type)
{
    return type == PALETTE || type == TEXTURE || type == MASKED_BITMAP;
}

/* One decimal archive digit, two eight-digit hex keys, separators and .bin. */
enum { IMAGE_NAME_BYTES = 24 };

static void image_name(char name[IMAGE_NAME_BYTES], unsigned archive, const NickChunk *chunk)
{
    sprintf(name, "%u-%08lx-%08lx.bin", archive, (unsigned long)chunk->type, (unsigned long)chunk->number);
}

static int read_pack_archive(NickArchive *archive, const MMNickReconstructionHost *host,
                             const MMPrivateArchiveProfile *profile, unsigned index, MMNickReconstructionError *error)
{
    return read_archive(archive, host, profile, MM_NICK_PACK_PATH, mm_nick_archives[index].expansion, error);
}

static int export_images(const NickArchive *archive, unsigned index, MMNickWriteImage write, void *context,
                         MMNickReconstructionError *error)
{
    MMU32 i;
    char name[IMAGE_NAME_BYTES];
    for (i = 0; i < archive->count; ++i)
    {
        const NickChunk *chunk = &archive->chunks[i];
        if (!image_type(chunk->type))
            continue;
        image_name(name, index, chunk);
        if (!write(context, name, chunk->bytes, chunk->length))
            return describe_error(error, "Cannot export decoded image chunk");
    }
    return 1;
}

int mm_nick_export_images(const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                          MMNickWriteImage write, void *context, MMNickReconstructionError *error)
{
    unsigned i;
    memset(error, 0, sizeof(*error));
    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
    {
        NickArchive archive;
        int ok = read_pack_archive(&archive, host, profile, i, error) && export_images(&archive, i, write, context, error);
        close_archive(&archive);
        if (!ok)
            return 0;
    }
    return 1;
}

static int replace_images(NickArchive *archive, unsigned index, const MMNickFixupHost *fixups,
                          MMNickReconstructionError *error)
{
    MMU32 i, length;
    char name[IMAGE_NAME_BYTES];
    for (i = 0; i < archive->count; ++i)
    {
        NickChunk *chunk = &archive->chunks[i];
        unsigned char *bytes = NULL;
        unsigned char empty;
        int found;
        if (!image_type(chunk->type))
            continue;
        image_name(name, index, chunk);
        found = fixups->size(fixups->context, name, &length);
        if (!found)
            continue;
        if (found < 0)
            return describe_error(error, "Cannot read image fixup");
        if (length > MM_NICK_MAX_PAYLOAD)
            return describe_error(error, "Image fixup is too large");
        if (length)
        {
            bytes = (unsigned char *)malloc(length);
            if (!bytes)
                return describe_error(error, "Cannot allocate image fixup");
        }
        if (!fixups->read(fixups->context, name, bytes ? bytes : &empty, length))
        {
            free(bytes);
            return describe_error(error, "Cannot read image fixup");
        }
        free(chunk->bytes);
        chunk->bytes = bytes;
        chunk->length = length;
    }
    return 1;
}

int mm_nick_replace_images(const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                           const MMNickFixupHost *fixups, MMNickReconstructionError *error)
{
    unsigned i;
    memset(error, 0, sizeof(*error));
    if (profile->unit != 1 || !profile->legacy_name)
        return describe_error(error, "Invalid expansion archive profile");
    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
    {
        NickArchive archive;
        int ok = read_pack_archive(&archive, host, profile, i, error) && replace_images(&archive, i, fixups, error) &&
                 save_output(&archive, host, profile, &mm_nick_archives[i], MM_NICK_UNCHANGED, error);
        close_archive(&archive);
        if (!ok)
            return 0;
    }
    if (fixups->has_pending(fixups->context))
        return describe_error(error, "Fixup does not identify an existing image chunk");
    return 1;
}

static int same_links(const NickArchive *a, const NickChunk *x, const NickArchive *b, const NickChunk *y)
{
    MMU32 i;
    MMChunkChild left, right;
    if (x->child_count != y->child_count)
        return 0;
    for (i = 0; i < x->child_count; ++i)
        if (mm_chunk_child_at(&a->access, x->position, i, &left) != MM_CHUNK_OK ||
            mm_chunk_child_at(&b->access, y->position, i, &right) != MM_CHUNK_OK ||
            mm_chunk_child_compare(&left, &right) != 0)
            return 0;
    return 1;
}

static void compare_pack(const NickArchive *a, const NickArchive *b, const MMPrivateArchiveProfile *profile,
                         const char *name, MMNickComparison *result)
{
    const MMU32 flags = MM_CHUNK_LONER | MM_CHUNK_FOREST;
    const MMChunkTitleIO codec = mm_native_archive_title_codec(profile);
    MMU32 i = 0, j = 0;
    while (i < a->count || j < b->count)
    {
        const NickChunk *left = i < a->count ? &a->chunks[i] : NULL;
        const NickChunk *right = j < b->count ? &b->chunks[j] : NULL;
        int order = !left ? 1 : (!right ? -1 : compare_chunks(left, right));
        int other = order != 0, image = 0;
        const NickChunk *key = order <= 0 ? left : right;
        if (!order)
        {
            MMMovieTitle left_title, right_title;
            read_title(a, left, &codec, profile->unit, &left_title);
            read_title(b, right, &codec, profile->unit, &right_title);
            other = (left->flags & flags) != (right->flags & flags) || left_title.count != right_title.count ||
                    memcmp(left_title.text, right_title.text, left_title.count) != 0 || !same_links(a, left, b, right);
            if (left->length != right->length ||
                (left->length && memcmp(left->bytes, right->bytes, left->length) != 0))
            {
                image = image_type(left->type);
                other |= !image;
            }
        }
        if ((other || image) && !result->first_archive)
        {
            result->first_archive = name;
            result->first_type = key->type;
            result->first_number = key->number;
        }
        result->other += other;
        result->images += image;
        ++result->chunks;
        i += order <= 0;
        j += order >= 0;
    }
}

int mm_nick_compare(const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                    MMNickComparison *result, MMNickReconstructionError *error)
{
    unsigned i;
    memset(result, 0, sizeof(*result));
    memset(error, 0, sizeof(*error));
    if (profile->unit != 1)
        return describe_error(error, "Invalid expansion archive profile");
    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
    {
        NickArchive left, right;
        const char *name = mm_nick_archives[i].expansion;
        int ok = read_pack_archive(&left, host, profile, i, error);
        if (ok)
        {
            ok = read_archive(&right, host, profile, MM_NICK_REFERENCE_PATH, name, error);
            if (ok)
                compare_pack(&left, &right, profile, name, result);
            close_archive(&right);
        }
        close_archive(&left);
        if (!ok)
            return 0;
        ++result->archives;
    }
    return 1;
}

static int write_word(MMNickWriteState write, void *context, MMU32 value)
{
    unsigned char bytes[4];
    unsigned i;
    for (i = 0; i < 4; ++i)
        bytes[i] = (unsigned char)(value >> (8 * i));
    return write(context, bytes, sizeof(bytes));
}

static int write_pack_state(const NickArchive *archive, const MMPrivateArchiveProfile *profile,
                            MMNickWriteState write, void *context)
{
    const MMChunkTitleIO codec = mm_native_archive_title_codec(profile);
    MMU32 i, j;
    if (!write_word(write, context, archive->count))
        return 0;
    for (i = 0; i < archive->count; ++i)
    {
        const NickChunk *chunk = &archive->chunks[i];
        MMMovieTitle label;
        MMU32 flags = (chunk->flags & MM_CHUNK_LONER ? 1U : 0U) | (chunk->flags & MM_CHUNK_FOREST ? 2U : 0U);
        MMU32 length = image_type(chunk->type) ? 0 : chunk->length;
        read_title(archive, chunk, &codec, profile->unit, &label);
        if (!write_word(write, context, chunk->type) || !write_word(write, context, chunk->number) ||
            !write_word(write, context, flags) || !write_word(write, context, label.count) ||
            (label.count && !write(context, label.text, label.count)) || !write_word(write, context, chunk->child_count))
            return 0;
        for (j = 0; j < chunk->child_count; ++j)
        {
            MMChunkChild child;
            if (mm_chunk_child_at(&archive->access, chunk->position, j, &child) != MM_CHUNK_OK ||
                !write_word(write, context, child.slot) || !write_word(write, context, child.type) ||
                !write_word(write, context, child.number))
                return 0;
        }
        if (!write_word(write, context, length) || (length && !write(context, chunk->bytes, length)))
            return 0;
    }
    return 1;
}

int mm_nick_write_state(const MMNickReconstructionHost *host, const MMPrivateArchiveProfile *profile,
                        MMNickWriteState write, void *context, MMNickReconstructionError *error)
{
    unsigned i;
    memset(error, 0, sizeof(*error));
    if (profile->unit != 1)
        return describe_error(error, "Invalid expansion archive profile");
    if (!write(context, "NICKSTATE1", 10))
        return describe_error(error, "Cannot write canonical non-image state");
    for (i = 0; i < MM_NICK_ARCHIVE_COUNT; ++i)
    {
        NickArchive archive;
        int ok = read_pack_archive(&archive, host, profile, i, error);
        if (ok && !write_pack_state(&archive, profile, write, context))
            ok = describe_error(error, "Cannot write canonical non-image state");
        close_archive(&archive);
        if (!ok)
            return 0;
    }
    return 1;
}
