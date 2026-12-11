#include "media_installer.h"
#include <stdlib.h>
#include <string.h>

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

static char *join_argument(const char *prefix, const char *separator, const char *suffix)
{
    const size_t first = strlen(prefix), second = strlen(separator), last = strlen(suffix) + 1;
    char *argument;
    if (first > (size_t)-1 - second || first + second > (size_t)-1 - last)
        return NULL;
    argument = malloc(first + second + last);
    if (argument)
    {
        memcpy(argument, prefix, first);
        memcpy(argument + first, separator, second);
        memcpy(argument + first + second, suffix, last);
    }
    return argument;
}

static MarcusInstallerCommandResult run_installer(const char **arguments, MarcusInstallerRun run, void *context)
{
    static const char *const programs[] = {"7z", "7zz", "C:/Program Files/7-Zip/7z.exe",
                                          "C:/Program Files (x86)/7-Zip/7z.exe"};
    size_t i;
    for (i = 0; i < sizeof(programs) / sizeof(*programs); ++i)
    {
        MarcusInstallerProcessResult result;
        arguments[0] = programs[i];
        result = run(context, arguments);
        if (result != MARCUS_INSTALLER_NOT_LAUNCHED)
            return result == MARCUS_INSTALLER_EXIT_OK ? MARCUS_INSTALLER_COMMAND_OK : MARCUS_INSTALLER_COMMAND_FAILED;
    }
    return MARCUS_INSTALLER_COMMAND_UNAVAILABLE;
}

MarcusInstallerCommandResult marcus_run_community_installer(const MMStockExpansionDefinition *pack, const char *input,
                                                            const char *output, MarcusInstallerRun run, void *context)
{
    static const char *const switches[] = {"e", "-tNsis", "-y", "-spd", "-ssc-", "-p-"};
    const size_t destination = 1 + sizeof(switches) / sizeof(*switches);
    const size_t first_archive = destination + 3;
    const char **arguments;
    char *output_option;
    size_t i;
    MarcusInstallerCommandResult result = MARCUS_INSTALLER_COMMAND_MEMORY;
    if (pack->archive_count > (size_t)-1 / sizeof(*arguments) - first_archive - 1)
        return result;
    arguments = malloc((first_archive + pack->archive_count + 1) * sizeof(*arguments));
    if (!arguments)
        return result;
    output_option = join_argument("-o", "", output);
    if (output_option)
    {
        memcpy(arguments + 1, switches, sizeof(switches));
        arguments[destination] = output_option;
        arguments[destination + 1] = "--";
        arguments[destination + 2] = input;
        for (i = 0; i < pack->archive_count; ++i)
        {
            arguments[first_archive + i] = join_argument(pack->source_title, "/", pack->archives[i]);
            if (!arguments[first_archive + i])
                break;
        }
        if (i == pack->archive_count)
        {
            arguments[first_archive + i] = NULL;
            result = run_installer(arguments, run, context);
        }
        while (i)
            free((void *)arguments[first_archive + --i]);
    }
    free(output_option);
    free(arguments);
    return result;
}
