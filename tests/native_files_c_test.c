#if !defined(_WIN32) && !defined(__APPLE__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "mm/native_files.h"
#include "mm/native_input.h"
#include "mm/native_path.h"
#include "mm/file_font_host.h"
#include "mm/file_font_locations.h"
#include "mm/font_files.h"
#include "mm/font_sources.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <errno.h>
#include <sys/types.h>
#include <unistd.h>
#endif
static void check(int ok,int line) {if(!ok){fprintf(stderr,"Native C files: %d\n",line);exit(1);}}
#define CHECK(x) check(!!(x),__LINE__)
static size_t length(const MMNativePathChar *s) {size_t n=0;while(s[n])++n;return n;}
static void text(MMNativePathChar *out,const char *s) {while(*s)*out++=(unsigned char)*s++;*out=0;}
static void join(MMNativePathChar *out,const MMNativePathChar *base,const char *leaf)
{size_t n=length(base);memcpy(out,base,(n+1)*sizeof(*out));if(!mm_native_is_separator(out[n-1]))out[n++]=mm_native_separator();text(out+n,leaf);}
static unsigned process_id(void)
{
#ifdef _WIN32
    return (unsigned)_getpid();
#else
    return (unsigned)getpid();
#endif
}
static void check_parent(const char *path, const char *expected)
{
    char *parent = mm_native_parent_path_utf8(path);
    CHECK(parent && !strcmp(parent, expected));
    free(parent);
}

static void check_path_syntax(void)
{
#ifdef _WIN32
    char normalized[] = "\\\\?\\C:\\one\\..\\cache\\.";
    const char expected[] = "\\\\?\\C:\\cache\\";
#else
    char normalized[] = "/../absent/../cache/.";
    const char expected[] = "/cache/";
#endif
    char *joined;
    CHECK(!mm_native_path_is_absolute_utf8(NULL));
    CHECK(!mm_native_path_is_absolute_utf8(""));
    CHECK(!mm_native_path_is_absolute_utf8("relative/cache"));
    check_parent("", "");
    check_parent("disc", "");
    check_parent("disc/..//content", "disc/..");
    check_parent("disc/content/", "disc/content");
#ifdef _WIN32
    check_parent("C:\\", "C:\\");
    check_parent("C:\\disc", "C:\\");
    check_parent("\\\\server\\share\\disc", "\\\\server\\share");
    CHECK(!mm_native_path_is_absolute_utf8("C:"));
    CHECK(!mm_native_path_is_absolute_utf8("C:cache"));
    CHECK(!mm_native_path_is_absolute_utf8("1:/cache"));
    CHECK(!mm_native_path_is_absolute_utf8("/cache"));
    CHECK(!mm_native_path_is_absolute_utf8("//"));
    CHECK(!mm_native_path_is_absolute_utf8("///cache"));
    CHECK(mm_native_path_is_absolute_utf8("c:\\cache"));
    CHECK(mm_native_path_is_absolute_utf8("C:/cache"));
    CHECK(mm_native_path_is_absolute_utf8("//server/share"));
    CHECK(mm_native_path_is_absolute_utf8("\\\\?\\UNC\\server\\share"));
    CHECK(mm_native_path_is_absolute_utf8("\\?" "?\\C:\\cache"));
    joined = mm_native_child_path_utf8("C:\\donn\xc3\xa9" "es\\", "iso-cache");
    CHECK(joined && !strcmp(joined, "C:\\donn\xc3\xa9" "es\\iso-cache"));
#else
    check_parent("/", "/");
    check_parent("/disc", "/");
    CHECK(!mm_native_path_is_absolute_utf8("C:/cache"));
    CHECK(!mm_native_path_is_absolute_utf8("\\cache"));
    CHECK(mm_native_path_is_absolute_utf8("/"));
    CHECK(mm_native_path_is_absolute_utf8("//cache"));
    CHECK(mm_native_path_is_absolute_utf8("/cache/new path"));
    joined = mm_native_child_path_utf8("/donn\xc3\xa9" "es/", "iso-cache");
    CHECK(joined && !strcmp(joined, "/donn\xc3\xa9" "es/iso-cache"));
#endif
    free(joined);
    mm_native_lexical_normalize_utf8(normalized);
    CHECK(!strcmp(normalized, expected));
}

static void check_lexical_path_identity(void)
{
    CHECK(!mm_native_lexical_path_equal_utf8(NULL, NULL));
    CHECK(mm_native_lexical_path_equal_utf8("", ""));
    CHECK(mm_native_lexical_path_equal_utf8("/disc//movie-\xf0\x9f\x8e\xac.3mm", "/disc/movie-\xf0\x9f\x8e\xac.3mm"));
    CHECK(mm_native_lexical_path_equal_utf8("disc///", "disc/"));
    CHECK(!mm_native_lexical_path_equal_utf8("disc/", "disc"));
    CHECK(!mm_native_lexical_path_equal_utf8("disc/movie.3mm", "disc/./movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("disc/movie.3mm", "disc/edit/../movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("disc/movie.3mm", "disc/Movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("disc/movie.3mm", "/disc/movie.3mm"));
#ifdef _WIN32
    CHECK(mm_native_lexical_path_equal_utf8("C:/disc//movie.3mm", "C:\\disc\\movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("C:disc\\movie.3mm", "C:\\disc\\movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("C:/disc/movie.3mm", "c:/disc/movie.3mm"));
    CHECK(mm_native_lexical_path_equal_utf8("//server/share//movie.3mm", "//server\\share\\movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("//server/share/movie.3mm", "\\\\server\\share\\movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("disc/\xff.3mm", "disc\\\xff.3mm"));
#else
    CHECK(mm_native_lexical_path_equal_utf8("//disc//movie.3mm", "/disc/movie.3mm"));
    CHECK(!mm_native_lexical_path_equal_utf8("disc/movie.3mm", "disc\\movie.3mm"));
    CHECK(mm_native_lexical_path_equal_utf8("disc//\xff.3mm", "disc/\xff.3mm"));
#endif
}

static void check_native_path_encoding(void)
{
#ifdef _WIN32
    static const unsigned short wide[] = {'C', ':', '\\', 0xd83c, 0xdfac, 0};
    static const unsigned short malformed[] = {0xd83c, 0};
#else
    static const char bytes[] = "raw-\xff.iso";
#endif
    int error = -1;
    char *path = mm_native_path_to_utf8("disc image.iso", 1, &error);
    CHECK(path && !error && !strcmp(path, "disc image.iso"));
    free(path);
    CHECK(!mm_native_path_to_utf8(NULL, 1, &error) && error);
    CHECK(!mm_native_path_to_utf8("", 0, &error) && error);
#ifdef _WIN32
    path = mm_native_path_to_utf8(wide, 2, &error);
    CHECK(path && !error && !strcmp(path, "C:\\\xf0\x9f\x8e\xac"));
    CHECK(!mm_native_path_to_utf8(malformed, 2, &error) && error);
#else
    path = mm_native_path_to_utf8(bytes, 1, &error);
    CHECK(path && !error && !strcmp(path, bytes));
#endif
    free(path);
}

static void check_utf8_file(void)
{
    const char path[] = "archive-\xf0\x9f\x8e\xac.3mm";
    char *absolute = mm_native_absolute_path_utf8(path);
    char *temporary = mm_native_temp_directory_utf8();
    MMNativeOpenOptions options;
    void *file;
    char bytes[4];
    CHECK(absolute && strlen(absolute) > strlen(path) && temporary);
    free(temporary);
    mm_native_open_options_init(&options);
    options.write = options.deny_read = 1;
    options.creation = MM_NATIVE_CREATE_EXCLUSIVE;
    file = mm_native_file_open_utf8(absolute, &options);
    CHECK(file && mm_native_file_write(file, "CHN2", sizeof(bytes)));
    mm_native_open_options_init(&options);
    CHECK(!mm_native_file_open_utf8(path, &options));
    mm_native_file_close(file);
    file = mm_native_file_open_utf8(path, &options);
    CHECK(file && mm_native_file_read(file, bytes, sizeof(bytes)) && !memcmp(bytes, "CHN2", sizeof(bytes)));
    mm_native_file_close(file);
    CHECK(mm_native_file_match_utf8(NULL, path, absolute) == MM_NATIVE_FILE_SAME);
    free(absolute);
#ifdef _WIN32
    {
        static const wchar_t wide_path[] = L"archive-\xd83c\xdfac.3mm";
        MMFontBytes font = {0};
        unsigned char *owned;
        CHECK(mm_font_bytes_read_utf16(wide_path, &font));
        CHECK(font.size == sizeof(bytes) && !memcmp(font.data, bytes, sizeof(bytes)));
        owned = font.data;
        CHECK(!mm_file_font_read_system_bitmap(L"System ", 19, &font));
        CHECK(_wremove(wide_path) == 0);
        CHECK(!mm_font_bytes_read_utf16(wide_path, &font));
        CHECK(font.data == owned && font.size == sizeof(bytes) && !memcmp(font.data, bytes, sizeof(bytes)));
        mm_font_bytes_clear(&font);
    }
    options.write = 1;
    options.creation = MM_NATIVE_CREATE_EXCLUSIVE;
    CHECK(!mm_native_file_open_utf8("bad-\xf0\x9f", &options));
    CHECK(!mm_native_absolute_path_utf8("bad-\xf0\x9f"));
#else
    CHECK(remove(path) == 0);
#endif
}
static void check_temporary_file(void)
{
    void *first = mm_native_file_temporary();
    void *second = mm_native_file_temporary();
    MMU32 bytes;
    char data[4];
    CHECK(first && second && first != second);
    CHECK(mm_native_file_write(first, "CHN2", sizeof(data)));
    CHECK(mm_native_file_size(second, &bytes) && bytes == 0);
    mm_native_file_close(second);
    CHECK(mm_native_file_seek(first, 0) && mm_native_file_read(first, data, sizeof(data)) &&
          !memcmp(data, "CHN2", sizeof(data)));
    mm_native_file_close(first);
}
static void check_file_identity(void)
{
    const char source[] = "identity-\xf0\x9f\x8e\xac.vxp";
    const char relocated[] = "identity-relocated.vxp";
    const char alias[] = "identity-hardlink.vxp";
    MMNativeInput input = {0};
    void *file = mm_native_file_create_output(source);
    int linked;
    CHECK(file);
    mm_native_file_close(file);
    CHECK(mm_native_file_match_utf8(NULL, source, "./identity-\xf0\x9f\x8e\xac.vxp") == MM_NATIVE_FILE_SAME);
    CHECK(mm_native_file_match_utf8(NULL, source, "fresh.vxp") == MM_NATIVE_FILE_DISTINCT);
    CHECK(mm_native_file_match_utf8(NULL, "fresh.vxp", "./fresh.vxp") == MM_NATIVE_FILE_SAME);
    CHECK(mm_native_file_match_utf8(NULL, NULL, source) == MM_NATIVE_FILE_MATCH_ERROR);
#ifdef _WIN32
    linked = CreateHardLinkW(L"identity-hardlink.vxp", L"identity-\xd83c\xdfac.vxp", NULL) != 0;
    CHECK(mm_native_file_match_utf8(NULL, source, "IDENTITY-\xf0\x9f\x8e\xac.VXP") == MM_NATIVE_FILE_SAME);
    CHECK(mm_native_file_match_utf8(NULL, source, "bad-\xf0\x9f") == MM_NATIVE_FILE_MATCH_ERROR);
#else
    linked = link(source, alias) == 0;
    CHECK(linked && symlink(source, "identity-symlink.vxp") == 0);
    CHECK(mm_native_file_match_utf8(NULL, source, "identity-symlink.vxp") == MM_NATIVE_FILE_SAME);
    CHECK(mm_native_path_delete_utf8("identity-symlink.vxp"));
    CHECK(symlink(".", "identity-parent") == 0);
    CHECK(mm_native_file_match_utf8(NULL, "fresh.vxp", "identity-parent/fresh.vxp") == MM_NATIVE_FILE_SAME);
    CHECK(mm_native_path_delete_utf8("identity-parent"));
#endif
    if (linked)
        CHECK(mm_native_file_match_utf8(NULL, source, alias) == MM_NATIVE_FILE_SAME);
    CHECK(mm_native_input_open(&input, source) && mm_native_path_rename_utf8(source, relocated));
    file = mm_native_file_create_output(source);
    CHECK(file);
    mm_native_file_close(file);
    CHECK(mm_native_file_match_utf8(NULL, source, relocated) == MM_NATIVE_FILE_DISTINCT);
    CHECK(mm_native_file_match_utf8(input.file, source, relocated) == MM_NATIVE_FILE_SAME);
    if (linked)
        CHECK(mm_native_file_match_utf8(input.file, source, alias) == MM_NATIVE_FILE_SAME);
    mm_native_file_close(input.file);
    if (linked)
        CHECK(mm_native_path_delete_utf8(alias));
    CHECK(mm_native_path_delete_utf8(source) && mm_native_path_delete_utf8(relocated));
}
typedef struct FontWalk
{
    const MMNativePathChar *root;
    const char *const *expected;
    size_t count, visited;
    int reject_first;
} FontWalk;

static int check_font_path(void *context, const MMNativePathChar *path)
{
    FontWalk *walk = context;
    const char *expected;
    size_t prefix = length(walk->root);
    CHECK(!memcmp(path, walk->root, prefix * sizeof(*path)));
    path += prefix;
    if (!mm_native_is_separator(walk->root[prefix - 1]))
        CHECK(mm_native_is_separator(*path++));
    CHECK(walk->visited < walk->count);
    expected = walk->expected[walk->visited++];
    for (; *expected; ++expected, ++path)
        CHECK(*expected == '/' ? mm_native_is_separator(*path) : *expected == *path);
    CHECK(!*path);
    return !walk->reject_first || walk->visited != 1;
}

static void check_font_walk(const MMNativePathChar *parent)
{
    static const char *const expected[] = {
        ".hidden.otf", "Z.ttf", "a.DFONT", "seven.ttc", "tree.fOn", "a-child/inside.FNT",
        "a-child/deep/last.otc", "z-child/other.OTF"
    };
    static const char *const root_files[] = {"tree.fOn", "side.txt", "a.DFONT", "Z.ttf", ".hidden.otf", "seven.ttc"};
    MMNativePathChar root[2048], with_separator[2048], a[2048], deep[2048], z[2048], path[2048];
    MMNativePathChar files[9][2048];
    MMNativeOpenOptions options;
    FontWalk walk;
    size_t i;
    void *file;

    join(root, parent, "font-walk");
    join(with_separator, root, "");
    join(a, root, "a-child");
    join(deep, a, "deep");
    join(z, root, "z-child");
    CHECK(mm_native_make_directory(root) && mm_native_make_directory(z) &&
          mm_native_make_directory(a) && mm_native_make_directory(deep));
    for (i = 0; i < sizeof(root_files) / sizeof(root_files[0]); ++i)
        join(files[i], root, root_files[i]);
    join(files[6], a, "inside.FNT");
    join(files[7], deep, "last.otc");
    join(files[8], z, "other.OTF");
    mm_native_open_options_init(&options);
    options.write = 1;
    options.creation = MM_NATIVE_CREATE_EXCLUSIVE;
    for (i = 0; i < sizeof(files) / sizeof(files[0]); ++i)
    {
        file = mm_native_file_open(files[i], &options);
        CHECK(file);
        mm_native_file_close(file);
    }
#ifndef _WIN32
    join(path, root, "linked.OTF");
    CHECK(symlink(files[3], path) == 0);
    join(path, root, "linked-child");
    CHECK(symlink(a, path) == 0);
#endif
    walk.root = root;
    walk.expected = expected;
    walk.count = 5;
    walk.visited = 0;
    walk.reject_first = 0;
    CHECK(mm_font_files_visit(root, 0, check_font_path, &walk) && walk.visited == walk.count);
    walk.root = with_separator;
    walk.count = sizeof(expected) / sizeof(expected[0]);
    walk.visited = 0;
    walk.reject_first = 1;
    CHECK(!mm_font_files_visit(with_separator, 2, check_font_path, &walk) && walk.visited == walk.count);
    walk.visited = 0;
    walk.reject_first = 0;
    CHECK(mm_font_files_visit(with_separator, 2, check_font_path, &walk) && walk.visited == walk.count);
    CHECK(!mm_font_files_visit(root, 33, check_font_path, &walk));
#ifndef _WIN32
    CHECK(unlink(path) == 0);
    join(path, root, "linked.OTF");
    CHECK(unlink(path) == 0);
#endif
    for (i = 0; i < sizeof(files) / sizeof(files[0]); ++i)
        CHECK(mm_native_path_delete(files[i]));
    CHECK(mm_native_delete_directory(deep) && mm_native_delete_directory(a) && mm_native_delete_directory(z));
    CHECK(mm_native_delete_directory(root));
    join(path, root, "missing");
    CHECK(!mm_font_files_visit(path, 0, check_font_path, &walk));
}

static int inspect_sample(const unsigned char *bytes, size_t size,
                          int (*report)(void *, const MMFontSourceInfo *), void *context)
{
    char name[] = "Sample";
    MMFontSourceInfo info = {{NULL, sizeof(name) - 1, 0, 0, 0}, 0, 1};
    info.face.family = name;
    if (!size || !report(context, &info) || bytes[0] == '?')
        return 0;
    name[0] = 'B';
    info.face.bold = 1;
    info.face_index = 1;
    return report(context, &info);
}

static void check_font_sources(const MMNativePathChar *path)
{
    MMFontSources catalogue = {0};
    MMFontBytes input = {0}, reopened = {0};
    const MMFontSource *previous;
    unsigned char *owned;

    CHECK(mm_font_sources_add_file(&catalogue, path, inspect_sample) && catalogue.count == 2);
    previous = catalogue.faces;
    CHECK(mm_font_sources_add_file(&catalogue, path, inspect_sample) && catalogue.count == 2);
    CHECK(catalogue.faces == previous && catalogue.faces[0].info.face_index == 0 &&
          catalogue.faces[1].info.face_index == 1);
    CHECK(!strcmp(catalogue.faces[0].info.face.family, "Sample") &&
          !strcmp(catalogue.faces[1].info.face.family, "Bample"));
    CHECK(mm_font_source_read(&catalogue.faces[1], &reopened) && reopened.size == 3 &&
          !memcmp(reopened.data, "abc", 3));
    CHECK(mm_font_bytes_allocate(&input, 1));
    input.data[0] = '?';
    CHECK(!mm_font_sources_add_memory(&catalogue, &input, inspect_sample) &&
          !input.data && !input.size && catalogue.count == 2 && catalogue.faces == previous);
    CHECK(mm_font_bytes_allocate(&input, 2));
    memcpy(input.data, "Hi", 2);
    owned = input.data;
    CHECK(mm_font_sources_add_memory(&catalogue, &input, inspect_sample) &&
          !input.data && !input.size && catalogue.count == 4);
    CHECK(!catalogue.faces[2].path && !catalogue.faces[3].path &&
          catalogue.faces[2].asset == catalogue.faces[3].asset);
    CHECK(mm_font_source_read(&catalogue.faces[3], &reopened) && reopened.data != owned);
    mm_font_sources_clear(&catalogue);
    CHECK(!catalogue.count && !catalogue.faces && !catalogue.assets);
    CHECK(reopened.size == 2 && !memcmp(reopened.data, "Hi", 2));
    mm_font_bytes_clear(&reopened);
    mm_font_sources_clear(&catalogue);
}

static int report_host_face(int (*report)(void *, const MMFontSourceInfo *), void *context,
                            const char *family, MMI32 index, int bitmap, int pitch)
{
    MMFontSourceInfo info = {0};
    info.face.family = family;
    info.face.family_length = strlen(family);
    info.face.bitmap_pixels = bitmap;
    info.face_index = index;
    info.fixed_pitch = pitch;
    return report(context, &info);
}

static int inspect_host_font(const unsigned char *bytes, size_t size,
                             int (*report)(void *, const MMFontSourceInfo *), void *context)
{
    if (size != 1)
        return 0;
    if (*bytes == 'b')
        return report_host_face(report, context, "Z bitmap", 0, 16, 0) &&
               report_host_face(report, context, "A bitmap", 1, 16, 1);
    return report_host_face(report, context, "Reject", 0, 0, 0) &&
           report_host_face(report, context, "Next", 1, 0, *bytes == '1') &&
           report_host_face(report, context, "sYsTeM", 2, 0, 0) &&
           report_host_face(report, context, "Wide", 3, 0, 0);
}

static int host_probes;

static int probe_host_font(const MMFontSource *source)
{
    ++host_probes;
    if (host_probes == 1)
    {
        CHECK(!strcmp(source->info.face.family, "Reject"));
        return 0;
    }
    CHECK(host_probes == 2 && !strcmp(source->info.face.family, "Next") && source->info.fixed_pitch);
    return 1;
}

static int visit_host_family(void *context, const char *name, size_t size, int pitch)
{
    static const char *const expected[] = {"Next", "Reject", "Wide", "System"};
    size_t *index = context;
    CHECK(*index < sizeof(expected) / sizeof(expected[0]));
    CHECK(strlen(expected[*index]) == size && !memcmp(name, expected[*index], size));
    CHECK(!!pitch == (*index == 0 || *index == 3));
    ++*index;
    return 1;
}

static void write_host_font(const MMNativePathChar *path, char value)
{
    MMNativeOpenOptions options;
    void *file;
    mm_native_open_options_init(&options);
    options.write = 1;
    options.creation = MM_NATIVE_CREATE_EXCLUSIVE;
    file = mm_native_file_open(path, &options);
    CHECK(file && mm_native_file_write(file, &value, 1) && mm_native_file_close_checked(file));
}

static void check_file_font_host(const MMNativePathChar *parent)
{
    static const MMFileFontName fallback[] = {{"Reject", 6}, {"Missing", 7}, {"nExT", 4}, {"Wide", 4}};
    MMNativePathChar a[2048], b[2048], first[2048], second[2048], bitmap[2048], missing[2048];
    MMFileFontRoot roots[3];
    MMFileFontLocations locations = {0};
    MMFileFontHost host = {0};
    const MMFontSource *selected, *direct;
    size_t visited = 0;

    join(a, parent, "font-first");
    join(b, parent, "font-second");
    join(first, a, "faces.ttf");
    join(second, b, "faces.ttf");
    join(bitmap, parent, "system.fon");
    join(missing, parent, "missing-fonts");
    CHECK(mm_native_make_directory(a) && mm_native_make_directory(b));
    write_host_font(first, '1');
    write_host_font(second, '2');
    write_host_font(bitmap, 'b');

    roots[0].path = missing;
    roots[0].recursive = 1;
    roots[1].path = a;
    roots[1].recursive = 0;
    roots[2].path = b;
    roots[2].recursive = 0;
    locations.roots = roots;
    locations.root_count = sizeof(roots) / sizeof(roots[0]);
    locations.system_bitmap = bitmap;
    locations.system_families = fallback;
    locations.system_family_count = sizeof(fallback) / sizeof(fallback[0]);

    CHECK(mm_file_font_host_configure(&host, &locations, inspect_host_font, probe_host_font) && !host_probes);
    selected = mm_file_font_host_find(&host, "sYStEM", 6, 24, 0, 0);
    CHECK(selected && selected->info.face.bitmap_pixels == 16 && selected->info.face_index == 1);
    CHECK(!strcmp(selected->info.face.family, "A bitmap"));
    CHECK(!mm_file_font_host_find(&host, "A bitmap", 8, 24, 0, 0));
    CHECK(mm_file_font_host_families(&host, visit_host_family, &visited) && visited == 4);
    locations.system_bitmap = missing;
    CHECK(!mm_file_font_host_configure(&host, &locations, inspect_host_font, probe_host_font) && !host_probes);
    CHECK(mm_file_font_host_find(&host, "System", 6, 24, 0, 0) == selected);

    locations.system_bitmap = NULL;
    CHECK(mm_file_font_host_configure(&host, &locations, inspect_host_font, probe_host_font) && host_probes == 2);
    selected = mm_file_font_host_find(&host, "System", 6, 16, 1, 1);
    direct = mm_file_font_host_find(&host, "Next", 4, 16, 1, 1);
    CHECK(selected && selected == direct && selected->info.fixed_pitch);
    CHECK(!mm_file_font_host_find(&host, "System\0other", 12, 16, 0, 0));
    mm_file_font_host_clear(&host);
    CHECK(!mm_file_font_host_find(&host, "System", 6, 16, 0, 0));
    CHECK(mm_native_path_delete(bitmap) && mm_native_path_delete(first) && mm_native_path_delete(second));
    CHECK(mm_native_delete_directory(a) && mm_native_delete_directory(b));
}

static void check_font_root(const MMFileFontLocations *view, size_t index, const char *expected, int recursive)
{
    const MMNativePathChar *path;
    CHECK(index < view->root_count && view->roots[index].recursive == recursive);
    path = view->roots[index].path;
    for (; *expected; ++expected, ++path)
        CHECK(*path == (unsigned char)*expected);
    CHECK(!*path);
}

static void check_default_font_locations(void)
{
    MMOwnedFileFontLocations *owner, *next;
    const MMFileFontLocations *view;
#ifdef _WIN32
#ifdef UNICODE
    static const TCHAR local[] = L"C:\\local-\x4e2d";
    static const TCHAR local_fonts[] = L"C:\\local-\x4e2d\\Microsoft\\Windows\\Fonts";
#else
    static const TCHAR local[] = "C:\\local";
    static const TCHAR local_fonts[] = "C:\\local\\Microsoft\\Windows\\Fonts";
#endif
    MMNativePathChar windows[32768], expected[32768];
    DWORD count;
    CHECK(SetEnvironmentVariable(TEXT("KAUAI_FONT_PATH"), TEXT(";C:\\custom-a;;C:\\custom-b;")));
    CHECK(SetEnvironmentVariable(TEXT("LOCALAPPDATA"), local));
    owner = mm_file_font_locations_default();
    CHECK(owner);
    view = mm_file_font_locations_get(owner);
    CHECK(view->root_count == 4 && !view->system_family_count);
    check_font_root(view, 0, "C:\\custom-a", 1);
    check_font_root(view, 1, "C:\\custom-b", 1);
    CHECK(!view->roots[2].recursive && length(view->roots[2].path) == sizeof(local_fonts) / sizeof(*local_fonts) - 1 &&
          !memcmp(view->roots[2].path, local_fonts, sizeof(local_fonts)));
    count = GetWindowsDirectory((TCHAR *)windows, 32768);
    CHECK(count && count < 32760);
    memcpy(expected, windows, count * sizeof(*expected));
    text(expected + count, "\\Fonts");
    CHECK(!view->roots[3].recursive && length(view->roots[3].path) == length(expected) &&
          !memcmp(view->roots[3].path, expected, (length(expected) + 1) * sizeof(*expected)));
    text(expected + count, "\\Fonts\\vgasys.fon");
    CHECK(view->system_bitmap && length(view->system_bitmap) == length(expected) &&
          !memcmp(view->system_bitmap, expected, (length(expected) + 1) * sizeof(*expected)));
    CHECK(SetEnvironmentVariable(TEXT("KAUAI_FONT_PATH"), NULL));
    CHECK(SetEnvironmentVariable(TEXT("LOCALAPPDATA"), NULL));
    next = mm_file_font_locations_default();
    CHECK(next && mm_file_font_locations_get(next)->root_count == 1);
    check_font_root(view, 0, "C:\\custom-a", 1);
#else
#ifdef __APPLE__
    static const char *const families[] = {"Helvetica", "Helvetica Neue", "Arial", "DejaVu Sans", "Liberation Sans"};
#else
    static const char *const families[] = {"DejaVu Sans", "Liberation Sans", "Noto Sans", "Arial", "Helvetica"};
#endif
    size_t i;
    CHECK(setenv("KAUAI_FONT_PATH", ":/custom-a::/custom-b:", 1) == 0);
    CHECK(setenv("HOME", "/home/demo/", 1) == 0);
    CHECK(setenv("XDG_DATA_HOME", "/xdg", 1) == 0);
    CHECK(setenv("XDG_DATA_DIRS", ":/shared-a::/shared-b:", 1) == 0);
    owner = mm_file_font_locations_default();
    CHECK(owner);
    view = mm_file_font_locations_get(owner);
    CHECK(!view->system_bitmap && view->system_family_count == sizeof(families) / sizeof(families[0]));
    for (i = 0; i < view->system_family_count; ++i)
        CHECK(view->system_families[i].length == strlen(families[i]) &&
              !strcmp(view->system_families[i].name, families[i]));
    check_font_root(view, 0, "/custom-a", 1);
    check_font_root(view, 1, "/custom-b", 1);
#ifdef __APPLE__
    CHECK(view->root_count == 5);
    check_font_root(view, 2, "/home/demo//Library/Fonts", 1);
    check_font_root(view, 3, "/Library/Fonts", 1);
    check_font_root(view, 4, "/System/Library/Fonts", 1);
#else
    CHECK(view->root_count == 6);
    check_font_root(view, 2, "/xdg/fonts", 1);
    check_font_root(view, 3, "/home/demo//.fonts", 1);
    check_font_root(view, 4, "/shared-a/fonts", 1);
    check_font_root(view, 5, "/shared-b/fonts", 1);
#endif
    CHECK(unsetenv("KAUAI_FONT_PATH") == 0 && unsetenv("XDG_DATA_HOME") == 0 && unsetenv("XDG_DATA_DIRS") == 0);
    next = mm_file_font_locations_default();
    CHECK(next);
    check_font_root(view, 0, "/custom-a", 1);
    view = mm_file_font_locations_get(next);
#ifdef __APPLE__
    CHECK(view->root_count == 3);
    check_font_root(view, 0, "/home/demo//Library/Fonts", 1);
#else
    CHECK(view->root_count == 4);
    check_font_root(view, 0, "/home/demo//.local/share/fonts", 1);
    check_font_root(view, 1, "/home/demo//.fonts", 1);
    check_font_root(view, 2, "/usr/local/share/fonts", 1);
    check_font_root(view, 3, "/usr/share/fonts", 1);
#endif
#endif
    mm_file_font_locations_destroy(next);
    mm_file_font_locations_destroy(owner);
}

int main(void)
{
    MMNativePathChar temp[2048], root[2048], file[2048], moved[2048], nested[2048], output[2048], saved[2048], entry[1024];
    MMNativePathChar a[600], b[600], sentinel, *leaf; MMNativeOpenOptions options; MMNativePathInfo info;
    void *handle,*reader,*iterator; MMU32 size,error; size_t n,i; int status,entries=0; char suffix[100],bytes[8];
#ifndef _WIN32
    int saved_input;
    off_t large_size;
#endif
    CHECK(mm_native_temp_path(temp,2048));
    sprintf(suffix,"native-c-%lu-%u",(unsigned long)time(NULL),process_id());join(root,temp,suffix);
    CHECK(mm_native_make_directory(root));join(file,root,"file.bin");join(moved,root,"renamed.bin");join(nested,root,"child");
    mm_native_open_options_init(&options);CHECK(!options.write&&!options.deny_read&&options.deny_write&&options.creation==0);
    options.write=1;options.creation=MM_NATIVE_CREATE_EXCLUSIVE;handle=mm_native_file_open(file,&options);CHECK(handle);
    CHECK(!mm_native_file_open(file,&options));CHECK(mm_native_file_write(handle,"abcdef",6)&&mm_native_file_flush(handle));
    CHECK(mm_native_file_size(handle,&size)&&size==6);CHECK(mm_native_file_seek(handle,4));memset(bytes,'X',8);
    CHECK(!mm_native_file_read(handle,bytes,4)&&bytes[0]=='e'&&bytes[1]=='f'&&bytes[2]=='X');
    CHECK(!mm_native_file_seek(handle,0x80000000UL)&&!mm_native_file_resize(handle,0x80000000UL));
    CHECK(mm_native_file_resize(handle,3)&&mm_native_file_size(handle,&size)&&size==3);mm_native_file_close(handle);mm_native_file_close(NULL);
    mm_native_open_options_init(&options);reader=mm_native_file_open(file,&options);CHECK(reader);
    CHECK(!mm_native_file_write(reader,"bad",3)&&!mm_native_file_resize(reader,1));CHECK(mm_native_file_read(reader,bytes,2));
#ifdef _WIN32
    CHECK(bytes[0]=='b'&&bytes[1]=='c');
#else
    CHECK(bytes[0]=='a'&&bytes[1]=='b');
#endif
    CHECK(!mm_native_path_delete(file)&&!mm_native_path_rename(file,moved));mm_native_file_close(reader);
    CHECK(mm_native_path_rename(file,moved));info.directory=info.hidden=info.system=info.read_only=info.link=17;
    CHECK(mm_native_path_info(file,&info)==MM_NATIVE_MISSING&&info.directory==17&&info.link==17);
    CHECK(mm_native_path_info(moved,&info)==MM_NATIVE_FOUND&&!info.directory&&!info.read_only);
    check_font_sources(moved);
    CHECK(mm_native_make_directories(nested)&&mm_native_make_directories(nested));CHECK(!mm_native_make_directories(moved));
    text(output,"relative");CHECK(!mm_native_make_directories(output)&&!mm_native_make_directories(NULL));
    CHECK(!mm_native_change_directory(NULL,&error));
#ifdef _WIN32
    CHECK(error==87);
#else
    CHECK(error==EINVAL);
#endif
    CHECK(mm_native_current_directory(saved,2048));
    CHECK(mm_native_change_directory(root,&error)&&!error&&mm_native_current_directory(output,2048)&&mm_native_paths_equal(output,root));
    check_path_syntax();
    check_lexical_path_identity();
    check_native_path_encoding();
    check_utf8_file();
    check_file_identity();
    check_temporary_file();
    CHECK(mm_native_change_directory(saved,&error)&&!error);
    n=mm_native_executable_path(output,2048);CHECK(n);sentinel='X';CHECK(!mm_native_executable_path(&sentinel,0)&&sentinel=='X');
    CHECK(!mm_native_executable_path(output,n)&&!output[0]);CHECK(mm_native_executable_path(output,n+1)==n);
    CHECK(!mm_native_current_directory(output,1)&&!output[0]);
    leaf=NULL;CHECK(mm_native_full_path(moved,output,2048,&leaf)&&leaf);text(file,"renamed.bin");CHECK(mm_native_paths_equal(leaf,file));
    leaf=output+100;CHECK(!mm_native_full_path(moved,output,1,&leaf)&&leaf==output+100);
    n=mm_native_lookup_leaf(moved,output,2048);CHECK(n==11);CHECK(!mm_native_lookup_leaf(moved,output,n)&&!output[0]);
    CHECK(mm_native_find_path(file,root,output,2048)&&mm_native_paths_equal(output,moved));
    for(i=0;i<599;++i){a[i]='a';b[i]='A';}a[599]=b[599]=0;
#ifdef _WIN32
    CHECK(mm_native_paths_equal(a,b));
#else
    CHECK(!mm_native_paths_equal(a,b));memcpy(b,a,sizeof(a));CHECK(mm_native_paths_equal(a,b));
#endif
    b[510]='b';CHECK(!mm_native_paths_equal(a,b));
    join(output,root,"*");for(i=0;i<1024;++i)entry[i]='X';
    status=mm_native_directory_first(output,&iterator,entry,&info);
    while(status==MM_NATIVE_ENTRY){CHECK(entry[300]=='X');++entries;status=mm_native_directory_next(iterator,entry,&info);}
    CHECK(status==MM_NATIVE_END&&entries>=2);mm_native_directory_close(iterator);mm_native_directory_close(NULL);
    check_font_walk(root);
    check_file_font_host(root);
    check_default_font_locations();
    output[0]='X';CHECK(!mm_native_root_path(26,output,2048)&&output[0]=='X');
#ifdef _WIN32
    CHECK(mm_native_root_path(25,output,4)&&output[0]=='Z');text(output,"");CHECK(mm_native_volume_kinds(output)==2&&mm_native_root_mask());
#else
    CHECK(!mm_native_root_path(25,output,4)&&output[0]=='X');CHECK(mm_native_root_path(0,output,2)&&output[0]=='/');
    CHECK(mm_native_volume_kinds(output)==0&&mm_native_root_mask()==1);
#endif
    error=mm_native_suppress_media_errors();mm_native_restore_media_errors(error);
#ifndef _WIN32
    mm_native_open_options_init(&options);
    if(sizeof(off_t)>4)
    {
        large_size=2147483647L;large_size+=1;CHECK(truncate(moved,large_size)==0);
        handle=mm_native_file_open(moved,&options);CHECK(handle);
        size=99;CHECK(!mm_native_file_size(handle,&size)&&size==99);CHECK(mm_native_file_seek(handle,2147483647UL));mm_native_file_close(handle);
    }
    saved_input=dup(STDIN_FILENO);CHECK(saved_input>=0&&close(STDIN_FILENO)==0);
    handle=mm_native_file_open(moved,&options);CHECK(handle&&mm_native_file_seek(handle,0));mm_native_file_close(handle);
    CHECK(dup2(saved_input,STDIN_FILENO)==STDIN_FILENO);CHECK(close(saved_input)==0);
#endif
    CHECK(mm_native_path_delete(moved)&&mm_native_delete_directory(nested)&&mm_native_delete_directory(root));
    puts("C89 native files: handles, publication, paths and iteration passed");return 0;
}
