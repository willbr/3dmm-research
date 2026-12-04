/* Licensed under the MIT License. */
#include "mm/vxp_zip.h"
#include "mm/native_files.h"
#include <miniz.h>
#include <stdlib.h>
#include <string.h>

static MMVxpResult member_info(void *context, MMU32 slot, char *name, size_t capacity, MMVxpMemberInfo *info)
{
    MMZip *zip = (MMZip *)context;
    MMZipMember member;
    size_t length;
    if (!mm_zip_member(zip, slot, &member))
        return MM_VXP_MEMBER_RECORD;
    length = mm_zip_name(zip, slot, NULL, 0);
    if (length <= 1 || length > capacity)
        return MM_VXP_NAME_LENGTH;
    if (mm_zip_name(zip, slot, name, length) != length)
        return MM_VXP_NAME_READ;
    info->bytes.low = member.bytes.low;
    info->bytes.high = member.bytes.high;
    info->name_length = length - 1;
    info->supported = !member.directory && !member.encrypted && member.supported;
    return MM_VXP_OK;
}

static int configuration(void *context, MMU32 slot, void *bytes, size_t count)
{
    return mm_zip_extract_memory((MMZip *)context, slot, bytes, count);
}

MMVxpResult mm_vxp_zip_package(MMZip *zip, const MMVxpLimits *limits, MMVxpPackage *output, MMU32 *failed)
{
    MMVxpReader reader;
    reader.context = zip;
    reader.count = mm_zip_count(zip);
    reader.member = member_info;
    reader.configuration = configuration;
    return mm_vxp_read_package(&reader, limits, output, failed);
}

typedef struct MaterializeOutput
{
    MMZip *zip;
    char *path, *leaf;
    MMVxpMaterializeMember report;
    void *context;
    size_t created;
    MMVxpResult result;
} MaterializeOutput;

static int write_content(void *file, MMZipSize offset, const void *bytes, size_t count)
{
    (void)offset;
    return mm_native_file_write_exact(file, bytes, count);
}

static int materialize_member(void *context, const MMVxpMember *member, const char *filename)
{
    MaterializeOutput *output = context;
    void *file;
    int extracted;
    memcpy(output->leaf, filename, strlen(filename) + 1);
    file = mm_native_file_create_output(output->path);
    if (!file)
    {
        output->result = MM_VXP_OUTPUT_CREATE;
        return 0;
    }
    ++output->created;
    extracted = mm_zip_extract(output->zip, member->index, write_content, file);
    if (!mm_native_file_close_checked(file) && extracted)
        output->result = MM_VXP_OUTPUT_CLOSE;
    else if (!extracted)
        output->result = MM_VXP_OUTPUT_EXTRACT;
    else if (output->report && !output->report(output->context, member, filename))
        output->result = MM_VXP_OUTPUT_RECORD;
    return output->result == MM_VXP_OK;
}

static int discard_member(void *context, const MMVxpMember *member, const char *filename)
{
    MaterializeOutput *output = context;
    (void)member;
    if (!output->created)
        return 0;
    memcpy(output->leaf, filename, strlen(filename) + 1);
    mm_native_path_delete_utf8(output->path);
    --output->created;
    return 1;
}

MMVxpResult mm_vxp_zip_materialize(MMZip *zip, const MMVxpPackage *package, const char *directory,
                                   MMVxpMaterializeMember report, void *context)
{
    MaterializeOutput output = {0};
    size_t length = strlen(directory);
    output.zip = zip;
    output.report = report;
    output.context = context;
    output.result = MM_VXP_OK;
    if (length > (size_t)-1 - (MM_VXP_CONTENT_FILENAME_CAPACITY + 1))
        return MM_VXP_MEMORY;
    output.path = malloc(length + MM_VXP_CONTENT_FILENAME_CAPACITY + 1);
    if (!output.path)
        return MM_VXP_MEMORY;
    memcpy(output.path, directory, length);
    if (length && !mm_native_is_separator(directory[length - 1]))
        output.path[length++] = mm_native_separator();
    output.leaf = output.path + length;
    if (!mm_vxp_materialize(package, materialize_member, &output))
        mm_vxp_materialize(package, discard_member, &output);
    free(output.path);
    return output.result;
}

typedef struct ZipOutput
{
    mz_zip_archive archive;
    const char *output, *content, *thumbnails;
} ZipOutput;

static int begin(void *context)
{
    ZipOutput *zip = (ZipOutput *)context;
    return mz_zip_writer_init_file(&zip->archive, zip->output, 0);
}

static int write_cfg(void *context, const char *member, const void *bytes, size_t count)
{
    return mz_zip_writer_add_mem(&((ZipOutput *)context)->archive, member, bytes, count, MZ_BEST_COMPRESSION);
}

static int write_chunky(void *context, const char *member, MMVxpMemberKind kind)
{
    ZipOutput *zip = (ZipOutput *)context;
    const char *path = kind == MM_VXP_CONTENT ? zip->content : zip->thumbnails;
    return mz_zip_writer_add_file(&zip->archive, member, path, NULL, 0, MZ_BEST_COMPRESSION);
}

static int finish(void *context)
{
    return mz_zip_writer_finalize_archive(&((ZipOutput *)context)->archive);
}

static int close_zip(void *context)
{
    return mz_zip_writer_end(&((ZipOutput *)context)->archive);
}

MMVxpResult mm_vxp_zip_write_storyboard(const char *output, const char *content, const char *thumbnails,
                                       MMU32 nonce, MMU32 sequence, char name[MM_VXP_STORYBOARD_NAME_CAPACITY])
{
    ZipOutput zip = {{0}, NULL, NULL, NULL};
    MMVxpStoryboardWriter writer;
    zip.output = output;
    zip.content = content;
    zip.thumbnails = thumbnails;
    writer.context = &zip;
    writer.begin = begin;
    writer.configuration = write_cfg;
    writer.chunky = write_chunky;
    writer.finish = finish;
    writer.close = close_zip;
    return mm_vxp_write_storyboard(&writer, nonce, sequence, name);
}
