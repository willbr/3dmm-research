#include "kauai_core.h"
#include "handle_services.h"
#include "mm/movie_save.h"
#include "mm/native_movie_save.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
ASSERTNAME
static std::FILE *trace;
static unsigned hash = 2166136261u;
static const char *expected;
static Filename *names;
static bool observe;
static void CheckAt(bool value, int line)
{ if (!value) { std::fprintf(stderr, "File operations check failed at line %d\n", line); std::exit(1); } }
#define Check(value) CheckAt(!!(value), __LINE__)
static void Word(unsigned value)
{
    for (unsigned i = 0; i < 4; ++i) {
        unsigned char b = static_cast<unsigned char>(value >> (i * 8));
        hash = (hash ^ b) * 16777619u;
        if (trace) Check(std::fputc(b, trace) != EOF);
    }
}
static void Text(const char *p) { while (*p) Word(static_cast<byte>(*p++)); Word(0); }
static unsigned NameId(Filename *name)
{
    for (unsigned i = 0; i < 4; ++i) if (name->FEqual(&names[i])) return i + 1;
    return 0;
}
static void Registry()
{
    unsigned count = 0;
    for (auto *p = FileObject::PfilFirst(); p; p = p->PfilNext()) {
        Filename name; p->GetFni(&name);
        Word(1); Word(NameId(&name)); Word(p->GrffilCur()); Word(p->ElError()); Word(p->CactRef()); ++count;
    }
    Word(0); Word(count);
}
void WarnProc(schar *, LegacyLong, schar *message) { Word(90); Text(message); }
bool FAssertProc(schar *file, LegacyLong line, schar *message, void *, LegacyLong)
{
    if (expected && message && !std::strcmp(expected, message)) { Word(91); Text(message); return false; }
    std::fprintf(stderr, "%s:%" LEGACY_PRId ": %s\n", file, line, message); std::exit(1);
}
class Errors : public ErrorStack
{
public:
#ifdef DEBUG
    void Push(LegacyLong code, schar *file, LegacyLong line) override
#else
    void Push(LegacyLong code) override
#endif
    {
        Word(92); Word(code); if (observe) Registry();
#ifdef DEBUG
        ErrorStack::Push(code, file, line);
#else
        ErrorStack::Push(code);
#endif
    }
};
static void Content(PFileObject file, const char *text)
{
    char bytes[5] = {}; Check(file->FReadRgb(bytes, 4, 0) && !std::memcmp(bytes, text, 4));
    Text(bytes); Word(file->FpMac());
}
static void Name(PFileObject file, unsigned id)
{
    Filename name; file->GetFni(&name); Check(NameId(&name) == id); Word(id);
}

static void RegisteredFileIO()
{
    auto *source = FileObject::PfilCreateTemp();
    auto *destination = FileObject::PfilCreateTemp();
    Check(source && destination);
    const auto *files = KauaiBlockFileServices();
    Filename sourceName, newName;
    source->GetFni(&sourceName);
    Check(mm_block_file_find(files, &sourceName) == source);
    Check(source->FTemp());
    void *retained = mm_block_file_acquire(files, &sourceName);
    Check(retained == source && source->FTemp());
    files->release(files->context, retained);
    void *alias = mm_block_file_open(files, &sourceName, MM_FILE_DENY_WRITE, 0);
    Check(alias == source);
    Check(mm_block_file_set_flags(files, alias, MM_FILE_TEMP, MM_FILE_TEMP));
    files->release(files->context, alias);
    Check(mm_block_file_find(files, &sourceName) == source);
    Check(mm_block_file_temp_name(files, &sourceName, &newName));
    Check(newName.FSameDir(&sourceName) && newName.TExists() == tNo && !mm_block_file_find(files, &newName));
    void *created = mm_block_file_open(files, &newName, MM_FILE_DENY_WRITE | MM_FILE_TEMP, 1);
    Check(created && mm_block_file_find(files, &newName) == created);
    files->release(files->context, created);
    Check(!mm_block_file_find(files, &newName) && newName.TExists() == tNo);
    MMBlockFileView sourceWrite = {files, {source, 1, 6}};
    MMStorageWriter output;
    MMU32 length;
    MMU32 flags;
    char bytes[4];
    Check(mm_block_file_writer(&sourceWrite, &output) == MM_DATA_OK);
    Check(output.length == 6 && output.write_at(output.context, 0, "ABCDEF", 6));
    const auto input = source->ReadStream();
    Check(mm_block_file_size(files, destination, &length) && length == 0);
    Check(mm_block_file_get_flags(files, destination, &flags) &&
          (flags & (MM_FILE_WRITE | MM_FILE_TEMP)) == (MM_FILE_WRITE | MM_FILE_TEMP));
    Check(mm_block_file_set_flags(files, destination, 0, MM_FILE_TEMP));
    Check(mm_block_file_get_flags(files, destination, &flags) && (flags & MM_FILE_WRITE) && !(flags & MM_FILE_TEMP));
    Check(mm_block_file_set_flags(files, destination, MM_FILE_TEMP, MM_FILE_TEMP));
    Check(input.length == 7 && mm_block_file_resize(files, destination, 10));
    MMBlockFileView slice = {files, {source, 1, sizeof(bytes)}};
    MMReadStream sliceReader;
    Check(mm_block_file_reader(&slice, &sliceReader) == MM_DATA_OK);
    Check(sliceReader.length == sizeof(bytes) && mm_read_exact(&sliceReader, 0, bytes, sizeof(bytes)) &&
          !std::memcmp(bytes, "ABCD", 4));
    Check(!sliceReader.read_at(sliceReader.context, 1, bytes, sizeof(bytes)) &&
          !sliceReader.read_at(sliceReader.context, 0, nullptr, 1));
    MMBlockFileView from = {files, {source, 2, sizeof(bytes)}};
    MMBlockFileView to = {files, {destination, 4, sizeof(bytes)}};
    Check(mm_block_file_copy(&from, &to, KauaiCopyAllocator()) == MM_DATA_OK);
    const auto copied = destination->ReadStream();
    Check(copied.length == 10 && mm_read_exact(&copied, 4, bytes, sizeof(bytes)) && !std::memcmp(bytes, "BCDE", 4));
    to.extent.length = 3;
    Check(mm_block_file_copy(&from, &to, KauaiCopyAllocator()) == MM_DATA_WRONG_SIZE);
    to.extent.offset = 0x7ffffffeUL;
    Check(mm_block_file_copy(&from, &to, KauaiCopyAllocator()) == MM_DATA_ARGUMENT);
    Check(!output.write_at(output.context, 3, bytes, sizeof(bytes)));
    Check(!mm_block_file_resize(files, destination, 0x80000000UL));
    Check(mm_block_file_size(files, destination, &length) && length == 10 && destination->ElError() == 0);
    auto fixed = *files;
    fixed.size = nullptr;
    fixed.resize = nullptr;
    fixed.get_flags = nullptr;
    fixed.set_flags = nullptr;
    Check(!mm_block_file_size(&fixed, destination, &length) && length == 10);
    Check(!mm_block_file_resize(&fixed, destination, 5));
    const auto before = flags;
    Check(!mm_block_file_get_flags(&fixed, destination, &flags) && flags == before);
    Check(!mm_block_file_set_flags(&fixed, destination, 0, MM_FILE_TEMP));
    Check(mm_block_file_resize(files, source, 5) && input.length == 7);
    from.extent.offset = 1;
    to.extent = {source, 0, sizeof(bytes)};
    Check(mm_block_file_copy(&from, &to, KauaiCopyAllocator()) == MM_DATA_OK);
    Check(mm_block_file_size(files, source, &length) && length == 5 &&
          mm_read_exact(&input, 0, bytes, sizeof(bytes)) && !std::memcmp(bytes, "ABCD", 4));
    destination->SetEl(MM_FILE_ERROR_READ);
    Check(mm_block_file_error(files, destination) == MM_FILE_ERROR_READ);
    mm_block_file_lower_error(files, destination, MM_FILE_ERROR_SEEK);
    Check(destination->ElError() == MM_FILE_ERROR_READ);
    mm_block_file_lower_error(files, destination, MM_FILE_ERROR_WRITE);
    Check(destination->ElError() == MM_FILE_ERROR_WRITE);
    mm_block_file_lower_error(files, destination, MM_FILE_ERROR_NONE);
    Check(destination->ElError() == MM_FILE_ERROR_NONE);
    destination->Release();
    source->Release();
}

static void RegisteredBlockIO()
{
    const auto *files = KauaiBlockFileServices();
    MMOwnedBlock block;
    MMBlockIO io;
    char bytes[4];
    Check(mm_owned_block_init(&block, KauaiHandleServices(), files) == MM_DATA_OK);
    Check(mm_owned_block_set_temp(&block, 6, 1) == MM_DATA_OK);
    auto *file = static_cast<PFileObject>(block.file);
    Filename name;
    file->GetFni(&name);
    Check(file->CactRef() == 1 && file->FTemp() && name.TExists() == tYes);
    Check(mm_owned_block_io(&block, &io) == MM_DATA_OK);
    Check(mm_block_write(&io, 0, "ABCDEF", 6, 0) == MM_DATA_OK);

    const MMBlockFile slice = {file, 1, sizeof(bytes)};
    Check(mm_owned_block_set_file(&block, &slice, 0) == MM_DATA_OK);
    Check(file->CactRef() == 1 && FileObject::PfilFromFni(&name) == file);
    Check(mm_owned_block_io(&block, &io) == MM_DATA_OK);
    Check(mm_block_read(&io, 0, bytes, sizeof(bytes), 0) == MM_DATA_OK && !std::memcmp(bytes, "BCDE", 4));
    Check(mm_block_write(&io, 1, "xy", 2, 0) == MM_DATA_OK);

    MMBlockFile lease;
    Check(mm_owned_block_materialize(&block, 0, &lease) == MM_DATA_OK);
    Check(lease.file == file && lease.offset == 1 && lease.length == sizeof(bytes) && file->CactRef() == 2);
    Check(mm_owned_block_clear(&block) == MM_DATA_OK && file->CactRef() == 1);
    Check(files->read(files->context, lease.file, lease.offset, bytes, sizeof(bytes)) &&
          !std::memcmp(bytes, "BxyE", 4));
    files->release(files->context, lease.file);
    Check(name.TExists() == tNo && !FileObject::PfilFromFni(&name));
}

static void StageCleanup()
{
    const auto *files = KauaiBlockFileServices();
    MMMovieSaveServices save{};
    MMNativeMovieSavePaths paths;
    MMNativeFilename container{};
    mm_native_movie_save_bind_paths(&paths, &container, vftgTemp, &save);
    MMMovieSavePath stage{}, parallel{}, retry{};
    Check(save.stage_path(save.stage_context, files, nullptr, &stage));
    const auto *filename = static_cast<const MMFilenameValue *>(stage.name);
    MMNativePathChar path[kcchMaxStn + 1];
    const auto length = mm_string_value_count(&filename->path);
    Check(length > 2 && length <= kcchMaxStn && filename->state->type == vftgTemp);
    const auto bytes = (length + 1) * sizeof(*path);
    std::memcpy(path, mm_native_filename_path(filename), bytes);
    Check(save.stage_path(save.stage_context, files, nullptr, &parallel));
    Check(save.stage_path(save.stage_context, files, stage.name, &retry));
    const auto *retryName = static_cast<const MMFilenameValue *>(retry.name);
    Check(parallel.name != stage.name && retry.name != stage.name);
    Check(!std::memcmp(path, mm_native_filename_path(filename), bytes));
    auto parent = length;
    while (parent > 0 && !mm_native_is_separator(path[parent - 1]))
        --parent;
    Check(parent > 1);
    const auto prefixBytes = parent * sizeof(*path);
    Check(retryName->state->type == filename->state->type &&
          !std::memcmp(path, mm_native_filename_path(retryName), prefixBytes));
    retry.release(retry.owner);
    parallel.release(parallel.owner);
    String text;
    text.SetSz(path);
    Filename first, second;
    Check(first.FBuildFromPath(&text, vftgTemp));
    auto *opened = mm_block_file_open(files, &first, MM_FILE_DENY_WRITE | MM_FILE_TEMP, 1);
    Check(opened);
    second = first;
    Check(second.FGetUnique(vftgTemp));
    auto *other = mm_block_file_open(files, &second, MM_FILE_DENY_WRITE | MM_FILE_TEMP, 1);
    auto *held = mm_block_file_acquire(files, &second);
    Check(other && other == held);

    path[parent - 1] = 0;
    MMNativePathInfo info;
    stage.release(stage.owner);
    Check(mm_native_path_info(path, &info) == MM_NATIVE_FOUND && info.directory);
    files->release(files->context, opened);
    Check(first.TExists() == tNo && second.TExists() == tYes);
    Check(mm_native_path_info(path, &info) == MM_NATIVE_FOUND && info.directory);
    files->release(files->context, other);
    Check(mm_native_path_info(path, &info) == MM_NATIVE_FOUND && info.directory);
    files->release(files->context, held);
    Check(mm_native_path_info(path, &info) == MM_NATIVE_MISSING && !FileObject::PfilFirst());
}

int main()
{
    const auto snapshot = std::getenv("MM_FILE_OPS_SNAPSHOT");
    trace = snapshot ? std::fopen(snapshot, "wb") : nullptr; Check(!snapshot || trace);
    Errors errors; auto *previous = vpers; vpers = &errors;
    Filename n[4]; names = n; Check(!FileObject::PfilFirst());
    Check(n[0].FGetTemp());
    for (int i = 1; i < 4; ++i) {
        n[i] = n[0]; bool distinct = false;
        // FGetUnique checks disk, but earlier fixture names are not reserved.
        // Collision retries and advancing ticks can revisit one of those names.
        for (unsigned attempt = 0; attempt < 20 && !distinct; ++attempt) {
            Check(n[i].FGetUnique(n[0].Ftg())); distinct = true;
            for (int j = 0; j < i; ++j) if (n[i].FEqual(&n[j])) { distinct = false; break; }
        }
        Check(distinct);
    }
    observe = true;
    Check(!FileObject::PfilOpen(&n[3])); Registry();
    auto *a = FileObject::PfilCreate(&n[0]), *b = FileObject::PfilCreate(&n[1]); Check(a && b);
    Check(a->FWriteRgb((void *)"AAAA", 4, 0) && b->FWriteRgb((void *)"BBBB", 4, 0)); Registry();
    auto *again = FileObject::PfilOpen(&n[0]); Check(again == a && a->CactRef() == 2); Registry(); again->Release();
    expected = "trying to create an open file"; Check(!FileObject::PfilCreate(&n[0])); expected = nullptr;
    expected = "Why are you calling FSwapNames on the same file?"; Check(a->FSwapNames(a)); expected = nullptr;
    Check(!a->FRename(&n[1])); Name(a, 1); Content(a, "AAAA"); Registry();
    Check(a->FSwapNames(b)); Name(a, 2); Name(b, 1); Content(a, "AAAA"); Content(b, "BBBB"); Registry();
    Check(a->FSetFni(&n[1])); Check(a->FSetFni(&n[0]));
    Name(a, 1); Name(b, 2); Check(b->FTemp()); Content(a, "AAAA"); Content(b, "BBBB"); Registry();
    Check(a->FRename(&n[2])); Name(a, 3);
    auto *closed = FileObject::PfilCreate(&n[0]); Check(closed && closed->FWriteRgb((void *)"CCCC", 4, 0)); closed->Release();
    Check(a->FSetFni(&n[0])); Name(a, 1); Content(a, "AAAA"); Registry();
    b->Release(); Check(n[1].TExists() == tNo); a->SetTemp(); a->Release(); Check(n[0].TExists() == tNo); Registry();
    for (auto *basis : {&n[0], static_cast<Filename *>(nullptr)}) {
        auto *temp = FileObject::PfilCreateTemp(basis); Check(temp && temp->FTemp());
        Filename name; temp->GetFni(&name); Check(name.TExists() == tYes);
        Check(!basis || (name.FSameDir(basis) && name.Ftg() == basis->Ftg()));
        Check(FileObject::PfilFromFni(&name) == temp); Registry(); temp->Release(); Check(name.TExists() == tNo);
    }
    a = FileObject::PfilCreate(&n[0]); Check(a && a->FWriteRgb((void *)"DDDD", 4, 0));
    FileObject::ClearMarks(); FileObject::CloseUnmarked(); Registry();
    FileObject::ShutDown(); Check(n[0].TExists() == tYes && FileObject::PfilFromFni(&n[0]) == a);
    Content(a, "DDDD"); a->Release(); Check(n[0].FDelete()); Registry();
#ifdef DEBUG
    for (int create = 0; create < 2; ++create) {
        vdmglob.dmaglBase.cactDo = 0; vdmglob.dmaglBase.cactFail = 1;
        Check(!(create ? FileObject::PfilCreate(&n[3]) : FileObject::PfilOpen(&n[3])));
        Check(!vdmglob.dmaglBase.cactFail); Registry();
    }
#endif
    RegisteredFileIO();
    RegisteredBlockIO();
    StageCleanup();
    observe = false; Word(errors.Cerc()); for (LegacyLong i = 0; i < errors.Cerc(); ++i) Word(errors.ErcGet(i));
    vpers = previous; if (trace) Check(!std::fclose(trace));
    std::printf("File operations runtime fingerprint: %08X\n", hash);
}
