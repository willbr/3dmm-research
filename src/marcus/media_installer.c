#include "media_installer.h"
#include <stdlib.h>

typedef struct InstallerOutput
{
    const MarcusInstallerServices *host;
    int failure;
} InstallerOutput;

static int append_output(void *context, const void *bytes, size_t count)
{
    InstallerOutput *output = context;
    const int written = output->host->append_output(output->host->context, bytes, count);
    if (written <= 0)
        output->failure = written;
    return written > 0;
}

static MarcusInstallerResult extract(MMZip *zip, const char *name, const MarcusInstallerServices *host)
{
    InstallerOutput destination = {NULL, 0};
    MMZipOutput output;
    MMZipMember member;
    MMU32 slot;
    int status, extracted;
    void *context = host->context;
    if (!mm_zip_locate(zip, name, &slot) || !mm_zip_member(zip, slot, &member) || member.directory ||
        member.encrypted || member.bytes.high || !member.bytes.low || member.bytes.low > MARCUS_INSTALLER_LIMIT)
        return MARCUS_INSTALLER_MEMBER;
    status = host->open_output(context);
    if (status <= 0)
        return status < 0 ? MARCUS_INSTALLER_HOST_ERROR : MARCUS_INSTALLER_EXTRACT;

    destination.host = host;
    mm_zip_output_init(&output, member.bytes.low, append_output, &destination);
    extracted = mm_zip_extract(zip, slot, mm_zip_output_write, &output) && mm_zip_output_complete(&output, member.crc);
    status = host->close_output(context);
    if (!extracted)
        return destination.failure < 0 ? MARCUS_INSTALLER_HOST_ERROR : MARCUS_INSTALLER_EXTRACT;
    if (status <= 0)
        return status < 0 ? MARCUS_INSTALLER_HOST_ERROR : MARCUS_INSTALLER_FINISH;
    return MARCUS_INSTALLER_OK;
}

MarcusInstallerResult marcus_extract_installer(const char *member, const MarcusInstallerServices *host)
{
    MMZipSize length;
    MMZip *zip;
    void *bytes;
    int status;
    MarcusInstallerResult result;
    if (host->archive_size(host->context, &length) <= 0)
        return MARCUS_INSTALLER_HOST_ERROR;
    if (length.high || !length.low || length.low > MARCUS_INSTALLER_LIMIT)
        return MARCUS_INSTALLER_SIZE;
    bytes = malloc(length.low);
    if (!bytes)
        return MARCUS_INSTALLER_MEMORY;
    status = host->read_archive(host->context, bytes, length.low);
    if (status <= 0)
        result = status < 0 ? MARCUS_INSTALLER_HOST_ERROR : MARCUS_INSTALLER_READ;
    else if (mm_zip_open_memory(bytes, length.low, &zip) != MM_ZIP_OK)
        result = MARCUS_INSTALLER_ZIP;
    else
    {
        result = extract(zip, member, host);
        mm_zip_close(zip);
    }
    free(bytes);
    return result;
}
