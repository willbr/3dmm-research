/* Licensed under the MIT License. */
#include "studio_settings_reader.h"
#include "mm/native_input.h"
#include "mm/native_text.h"
#include <SDL3/SDL.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32) && (defined(DEBUG) || defined(STUDIO_TEST_TOOLS))
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
static char *test_path(const char *id)
{
    const char *directory;
    const char *join;
    size_t length;
    SDL_PathInfo info;
    char *path = NULL;
#ifdef _WIN32
    wchar_t wide[MAX_PATH + 1];
    char utf8[3 * (MAX_PATH + 1)];
    DWORD units;
#endif
    if (!*id || strlen(id) > 64 || id[strspn(id, "0123456789abcdef-")])
        return NULL;
#ifdef _WIN32
    units = GetTempPathW(SDL_arraysize(wide), wide);
    if (!units || units >= SDL_arraysize(wide) ||
        !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, utf8, sizeof(utf8), NULL, NULL))
        return NULL;
    directory = utf8;
    join = "\\";
#else
    directory = getenv("TMPDIR");
    if (!directory) directory = getenv("TMP");
    if (!directory) directory = getenv("TEMP");
    if (!directory) directory = getenv("TEMPDIR");
    if (!directory) directory = "/tmp";
    join = "/";
#endif
    if (!SDL_GetPathInfo(directory, &info) || info.type != SDL_PATHTYPE_DIRECTORY)
        return NULL;
    length = strlen(directory);
    if (length && directory[length - 1] == *join)
        --length;
    if (length > INT_MAX || SDL_asprintf(&path, "%.*s%s3dmmforever-settings%s%s%ssettings.ini",
                                         (int)length, directory, join, join, id, join) < 0)
        return NULL;
    return path;
}
#endif

static char *ini_path(void)
{
    char *directory, *path = NULL;
#if defined(DEBUG) || defined(STUDIO_TEST_TOOLS)
    const char *run = getenv("KAUAI_TEST_SETTINGS_RUN");
    if (run)
        return test_path(run);
#endif
    directory = SDL_GetPrefPath("3DMMForever", "Studio");
    if (directory)
    {
        if (SDL_asprintf(&path, "%ssettings.ini", directory) < 0)
            path = NULL;
        SDL_free(directory);
    }
    return path;
}

const char *studio_settings_ini_path(void)
{
    static SDL_InitState state;
    static const char *path;
    if (SDL_ShouldInit(&state))
    {
        path = ini_path();
        SDL_SetInitialized(&state, true);
    }
    return path ? path : "";
}

#if defined(_WIN32) && !defined(UNICODE)
/* The Studio ANSI backend has always presented this text through its native
 * code page. Preserve that snapshot result, including code-page substitution. */
static int ansi_snapshot(char **text, size_t *length)
{
    const MMTextHost *host = mm_native_text_host();
    unsigned short *units = NULL, *round_trip = NULL;
    char *ansi = NULL, *utf8 = NULL;
    size_t count, bytes;
    int ok = 0;
    units = malloc((*length + 1) * sizeof(*units));
    if (!units || mm_text_read_utf8(*text, *length, units, *length, &count) != 1)
        goto done;
    units[count++] = 0;
    bytes = mm_text_ansi_from_units(host, units, count, NULL, 0, 0);
    if (!bytes)
        goto done;
    ansi = malloc(bytes);
    if (!ansi || !mm_text_ansi_from_units(host, units, count, ansi, bytes, 0))
        goto done;
    --bytes;
    count = mm_text_utf16(host, ansi, bytes, MM_TEXT_WINDOWS, NULL, 0);
    if (bytes && !count)
        goto done;
    round_trip = malloc((count + 1) * sizeof(*round_trip));
    utf8 = malloc(count * 3 + 1);
    if (!round_trip || !utf8 ||
        mm_text_utf16(host, ansi, bytes, MM_TEXT_WINDOWS, round_trip, count) != count ||
        mm_text_write_utf8(round_trip, count, utf8, count * 3, &bytes) != 1)
        goto done;
    utf8[bytes] = '\0';
    free(*text);
    *text = utf8;
    *length = bytes;
    utf8 = NULL;
    ok = 1;
done:
    free(utf8);
    free(ansi);
    free(round_trip);
    free(units);
    return ok;
}
#endif

MMIniStatus studio_settings_read_string(const char *section, const char *key, char **value, size_t *length)
{
    const char *path = studio_settings_ini_path();
    MMNativeInput input;
    MMNativeInputStatus opened;
    MMNativeInputRange range;
    MMIniDocument *document = NULL;
    MMIniText encoded, type;
    char *bytes = NULL, *text;
    size_t size;
    MMWide zero = {0, 0};
    MMIniStatus result = MM_INI_ERROR;
    if (!*path)
        return MM_INI_MISSING;
    memset(&input, 0, sizeof(input));
    opened = mm_native_input_open_status(&input, path);
    if (opened != MM_NATIVE_INPUT_FOUND)
        return opened == MM_NATIVE_INPUT_MISSING ? MM_INI_MISSING : MM_INI_ERROR;
    if (input.length.high || input.length.low > 16UL * 1024 * 1024)
        goto done;
    size = (size_t)input.length.low;
    bytes = malloc(size + 1);
    if (!bytes || !mm_native_input_range(&input, zero, input.length, &range) ||
        !mm_native_input_read_at(&range, zero, bytes, size))
        goto done;
    document = mm_ini_parse(bytes, size);
    if (!document)
        goto done;
    result = mm_ini_get_typed(document, section, key, &encoded, &type);
    if (result != MM_INI_FOUND)
        goto done;
    if (type.length != sizeof("string") - 1 || memcmp(type.data, "string", type.length) ||
        !mm_ini_decode_string(encoded, &text, &size))
    {
        result = MM_INI_ERROR;
        goto done;
    }
#if defined(_WIN32) && !defined(UNICODE)
    if (!ansi_snapshot(&text, &size))
    {
        free(text);
        result = MM_INI_ERROR;
        goto done;
    }
#endif
    *value = text;
    *length = size;
done:
    mm_ini_destroy(document);
    free(bytes);
    mm_native_input_close(&input);
    return result;
}
