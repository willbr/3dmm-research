#include "media_installer.h"
#include "mm/native_files.h"
#include "mm/native_path.h"
#include <stdlib.h>
#include <string.h>

static MarcusInstallerResult extract(MMZip *zip, const char *name, const MarcusInstallerServices *host)
{
    MMZipOutput output;
    MMZipMember member;
    MMU32 slot;
    int extracted, closed;
    void *context = host->context;
    if (!mm_zip_locate(zip, name, &slot) || !mm_zip_member(zip, slot, &member) || member.directory ||
        member.encrypted || member.bytes.high || !member.bytes.low || member.bytes.low > MARCUS_INSTALLER_LIMIT)
        return MARCUS_INSTALLER_MEMBER;
    if (!host->open_output(context))
        return MARCUS_INSTALLER_EXTRACT;

    mm_zip_output_init(&output, member.bytes.low, host->append_output, context);
    extracted = mm_zip_extract(zip, slot, mm_zip_output_write, &output) && mm_zip_output_complete(&output, member.crc);
    closed = host->close_output(context);
    if (!extracted)
        return MARCUS_INSTALLER_EXTRACT;
    return closed ? MARCUS_INSTALLER_OK : MARCUS_INSTALLER_FINISH;
}

MarcusInstallerResult marcus_extract_installer(const char *member, MMZipSize length, const MarcusInstallerServices *host)
{
    MMZip *zip;
    void *bytes;
    MarcusInstallerResult result;
    if (length.high || !length.low || length.low > MARCUS_INSTALLER_LIMIT)
        return MARCUS_INSTALLER_SIZE;
    bytes = malloc(length.low);
    if (!bytes)
        return MARCUS_INSTALLER_MEMORY;
    if (!host->read_archive(host->context, bytes, length.low))
        result = MARCUS_INSTALLER_READ;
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

typedef struct InstallerFiles
{
    const char *archive, *output_path;
    void *output;
} InstallerFiles;

static void *open_file(const char *path, int write)
{
    MMNativeOpenOptions options;
    mm_native_open_options_init(&options);
    options.deny_write = 0;
    if (write)
    {
        options.write = 1;
        options.creation = MM_NATIVE_CREATE_ALWAYS;
    }
    return mm_native_file_open_utf8(path, &options);
}

static int read_archive(void *context, void *bytes, size_t count)
{
    const InstallerFiles *files = context;
    void *archive = open_file(files->archive, 0);
    int read;
    if (!archive)
        return 0;
    read = mm_native_file_read(archive, bytes, (MMU32)count);
    mm_native_file_close(archive);
    return read;
}

static int open_output(void *context)
{
    InstallerFiles *files = context;
    files->output = open_file(files->output_path, 1);
    return files->output != NULL;
}

static int append_output(void *context, const void *bytes, size_t count)
{
    const InstallerFiles *files = context;
    return mm_native_file_write_exact(files->output, bytes, count);
}

static int close_output(void *context)
{
    InstallerFiles *files = context;
    return mm_native_file_close_checked(files->output);
}

MarcusInstallerResult marcus_extract_installer_file(const char *archive, const char *member, const char *output,
                                                    int *size_error)
{
    InstallerFiles files = {NULL, NULL, NULL};
    MarcusInstallerServices services = {NULL, read_archive, open_output, append_output, close_output};
    MMWide bytes;
    MMZipSize length;
    const int error = mm_native_path_file_size_utf8(archive, &bytes);
    if (size_error)
        *size_error = error;
    if (error)
        return MARCUS_INSTALLER_FILE_SIZE;
    length.low = bytes.low;
    length.high = (MMU32)bytes.high;
    files.archive = archive;
    files.output_path = output;
    services.context = &files;
    return marcus_extract_installer(member, length, &services);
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

MarcusInstallerResult marcus_install_community_pack(const MMStockExpansionDefinition *pack, const char *archive,
                                                   const char *member, const char *stage, const char *output,
                                                   MarcusInstallerRun run, void *context, int *size_error)
{
    const size_t length = strlen(stage);
    char separator[2] = {0, 0};
    char *installer;
    MarcusInstallerResult result;
    if (size_error)
        *size_error = 0;
    if (length && !mm_native_is_separator(stage[length - 1]))
        separator[0] = (char)mm_native_separator();
    installer = join_argument(stage, separator, "installer.exe");
    if (!installer)
        return MARCUS_INSTALLER_MEMORY;
    result = marcus_extract_installer_file(archive, member, installer, size_error);
    if (result == MARCUS_INSTALLER_OK)
    {
        switch (marcus_run_community_installer(pack, installer, output, run, context))
        {
        case MARCUS_INSTALLER_COMMAND_OK:
            break;
        case MARCUS_INSTALLER_COMMAND_MEMORY:
            result = MARCUS_INSTALLER_MEMORY;
            break;
        case MARCUS_INSTALLER_COMMAND_UNAVAILABLE:
            result = MARCUS_INSTALLER_PROCESS_UNAVAILABLE;
            break;
        case MARCUS_INSTALLER_COMMAND_FAILED:
            result = MARCUS_INSTALLER_PROCESS_FAILED;
            break;
        }
    }
    free(installer);
    return result;
}
