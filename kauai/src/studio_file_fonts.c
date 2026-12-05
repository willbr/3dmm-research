/* Licensed under the MIT License. */
#include "mm/file_font_locations.h"
#include "mm/freetype_face.h"
#include "mm/freetype_host.h"
#include "mm/native_text.h"
#include <stdlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

static int probe_system(const MMFontSource *source)
{
    static const MMFreeTypeRequest request = {MM_FILE_FONT_DEFAULT_PIXELS, 0, 1, 0, 0, 1, 1, NULL};
    static const MMFreeTypeText text = {"Ag", 2, 1};
    MMFreeTypeFace *face = mm_freetype_open_source(source, &request);
    MMFreeTypeMetrics metrics;
    int usable = face && mm_freetype_measure(face, mm_native_text_host(), &text, &metrics) &&
                 metrics.cell.cell_height > 0;
    mm_freetype_close(face);
    return usable;
}

int mm_freetype_host_configure(MMFileFontHost *host, const MMFileFontLocations *locations)
{
    return mm_file_font_host_configure(host, locations, mm_freetype_inspect, probe_system);
}

static MMFileFontHost default_host;

static void clear_default(void)
{
    mm_file_font_host_clear(&default_host);
}

static int initialize_default(void)
{
    MMOwnedFileFontLocations *locations = mm_file_font_locations_default();
    if (!locations)
        return 0;
    if (atexit(clear_default))
    {
        mm_file_font_locations_destroy(locations);
        return 0;
    }
    mm_freetype_host_configure(&default_host, mm_file_font_locations_get(locations));
    mm_file_font_locations_destroy(locations);
    return 1;
}

#ifdef _WIN32
static INIT_ONCE default_once = INIT_ONCE_STATIC_INIT;

static BOOL CALLBACK initialize_once(PINIT_ONCE once, PVOID parameter, PVOID *context)
{
    (void)once;
    (void)parameter;
    (void)context;
    return initialize_default();
}

const MMFileFontHost *mm_studio_file_font_host(void)
{
    return InitOnceExecuteOnce(&default_once, initialize_once, NULL, NULL) ? &default_host : NULL;
}
#else
static pthread_mutex_t default_lock = PTHREAD_MUTEX_INITIALIZER;
static int default_ready;

const MMFileFontHost *mm_studio_file_font_host(void)
{
    const MMFileFontHost *host;
    if (pthread_mutex_lock(&default_lock))
        return NULL;
    if (!default_ready)
        default_ready = initialize_default();
    host = default_ready ? &default_host : NULL;
    pthread_mutex_unlock(&default_lock);
    return host;
}
#endif
