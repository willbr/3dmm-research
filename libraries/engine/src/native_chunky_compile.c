#include "mm/native_chunky_compile.h"
#include "mm/native_archive_file.h"
#include "mm/native_chunky_import.h"
#include "mm/native_file_text.h"
#include "mm/script_opcodes.h"
#include "mm/string_wire.h"

int mm_native_chunky_compile(MMFilenameValue *source, MMFilenameValue *destination,
                             const MMNativeChunkyCompileHost *host)
{
    const MMChunkyArchiveOutput *output;
    MMPrivateArchiveProfile text;
    MMScriptHost script;
    MMFileTextConverter converter;
    MMChunkyCompileHost compile = {0};
    MMChunkyCompileWorkspace workspace;
    MMChunkyCompileDiagnostics diagnostics = {0};
    MMPieceBlockFiles files = {0};
    MMNativeChunkyImport import = {0};
    MMNativeFilename archive_name, import_name;
    MMFilenameValue scratch = mm_native_filename_view(&archive_name);
    unsigned short source_name[MM_STRING_MAX + 2];
    MMU32 errors = 0;
    int encoding;

    if (!source || !destination || !host || !host->output || !host->output->profile ||
        !host->output->paths || !host->output->profile->payloads || !host->write_line)
        return 0;
    output = host->output;
    encoding = (int)output->profile->write.system;
    text = mm_native_archive_profile(encoding, 0, output->profile->expanded, output->profile->index.trash_unused);
    if (!text.unit || source->path.unit != text.unit || destination->path.unit != text.unit)
        return 0;
    if (output->paths->value.validate)
    {
        output->paths->value.validate(output->paths->value.context, source, MM_FILENAME_FILE);
        output->paths->value.validate(output->paths->value.context, destination, MM_FILENAME_FILE);
    }
    mm_filename_owned_init(&scratch, NULL);
    diagnostics.source_name.buffer = source_name;
    diagnostics.source_name.unit = text.unit;
    mm_filename_owned_export(source, &diagnostics.source_name, NULL);
    diagnostics.error_count = &errors;
    diagnostics.context = host->context;
    diagnostics.write_line = host->write_line;

    converter = mm_native_file_text_converter(encoding);
    script = mm_native_archive_script_host(&text);
    files.files = output->profile->payloads->files;
    files.read_failed = host->read_failed;
    compile.unit_bytes = text.unit;
    compile.format.string_mode = smStz;
    compile.format.number_bytes = 4;
    compile.format.byte_order = 1;
    compile.format.os_kind = (short)encoding;
    compile.codes.mac_order = converter.native_big_endian ? 1 : 0x0100;
    compile.codes.windows_order = converter.native_big_endian ? 0x0100 : 1;
    compile.codes.mac_os_kind = text.unit == 2 ? MM_TEXT_UTF16_BE : MM_TEXT_MAC;
    compile.codes.windows_os_kind = text.unit == 2 ? MM_TEXT_UTF16_LE : MM_TEXT_WINDOWS;
    compile.setup_error = host->setup_error;
    compile.diagnostics = &diagnostics;

    if (host->resolve_import)
    {
        compile.import_filename_workspace = host->import_workspace;
        compile.resolve_import_filename = host->resolve_import;
        compile.assembly.picture_host = host->picture;
    }
    else
    {
        import.filename = mm_native_filename_view(&import_name);
        mm_filename_owned_init(&import.filename, NULL);
        import.lookup = mm_native_filename_case_host();
        import.lookup.path = *output->paths;
        import.include_search = host->include_search;
        if (!import.include_search)
            compile.import_separator = mm_native_separator();
        compile.import_filename_workspace = &import;
        compile.resolve_import_filename = mm_native_chunky_resolve_import;
        compile.assembly.registered_picture_host = host->picture;
    }

    compile.assembly.context = host->context;
    compile.assembly.payload_files = &files;
    compile.assembly.creator = MM_CHUNKY_COMPILER_CREATOR;
    compile.assembly.archive_path_scratch = &scratch;
    compile.assembly.trash_unused = text.trash_unused;
    compile.assembly.script_host = &script;
    compile.assembly.script_options.version = MM_SCRIPT_KIDSPACE_CURRENT;
    compile.assembly.script_options.compatible = MM_SCRIPT_KIDSPACE_COMPATIBLE;
    compile.assembly.bitmap_diagnostics = host->bitmap;
    compile.assembly.save_error = host->save_error;
    compile.assembly.subfile_issue = output->issue;
    return mm_chunky_compile_archive_file(&workspace, source, destination, &converter, &compile, output);
}
