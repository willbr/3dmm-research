/* Licensed under the MIT License. */
#include "mm/file_font_locations.h"
#include "mm/freetype_host.h"
#include "mm/native_text.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#ifdef _WIN32
MMFreeTypeFace *mm_freetype_open_gdi_selected(const MMFreeTypeGdiRequest *selected, MMFreeTypeData *sfnt)
{
    MMFreeTypeRequest request = {0};
    MMFontBytes bitmap = {0};
    MMI32 pixels = selected->cell.cell_height;
    if (selected->height < 0)
        pixels = selected->height >= -32767 ? -selected->height : 0;
    request.pixels = pixels > 0 && pixels <= 32767 ? pixels : 0;
    request.bitmap_scale = 1;
    request.bold = selected->bold;
    request.italic = selected->italic;
    request.monochrome = 1;
    request.cell_override = &selected->cell;
    if (sfnt)
        return mm_freetype_open_owned(sfnt, &request);
    if (!mm_file_font_read_system_bitmap(selected->family, selected->cell.cell_height, &bitmap))
        return NULL;
    return mm_freetype_open_bytes(&bitmap, &request);
}
#endif

static int probe_system(const MMFontSource *source)
{
    static const MMFreeTypeText text = {"Ag", 2, 1};
    MMFreeTypeFace *face = mm_freetype_open_legacy_source(source, MM_FILE_FONT_DEFAULT_PIXELS, 0, 0);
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

typedef struct FontFamilyName
{
    char *bytes;
    size_t length, capacity;
    char scratch[128];
} FontFamilyName;

static int append_name(void *context, const char *bytes, size_t count)
{
    FontFamilyName *name = context;
    size_t capacity;
    char *grown;
    if (count > (size_t)-1 - name->length)
        return 0;
    if (count > name->capacity - name->length)
    {
        capacity = name->capacity <= (size_t)-1 / 2 ? name->capacity * 2 : name->length + count;
        if (capacity < name->length + count)
            capacity = name->length + count;
        if (name->bytes == name->scratch)
        {
            grown = malloc(capacity);
            if (grown)
                memcpy(grown, name->scratch, name->length);
        }
        else
            grown = realloc(name->bytes, capacity);
        if (!grown)
            return 0;
        name->bytes = grown;
        name->capacity = capacity;
    }
    memcpy(name->bytes + name->length, bytes, count);
    name->length += count;
    return 1;
}

MMFreeTypeFace *mm_freetype_host_open(const MMFileFontHost *host, const MMTextHost *text, const MMFreeTypeText *family,
                                      MMI32 pixels, int bold, int italic)
{
    FontFamilyName name;
    const MMFontSource *source = NULL;
    if (!host || !family)
        return NULL;
    name.bytes = name.scratch;
    name.length = 0;
    name.capacity = sizeof(name.scratch);
    if (mm_text_host_to_utf8(text, family->data, family->count, family->unit, 1, &name, append_name))
        source = mm_file_font_host_find(host, name.bytes, name.length, pixels, bold, italic);
    if (name.bytes != name.scratch)
        free(name.bytes);
    return mm_freetype_open_legacy_source(source, pixels, bold, italic);
}

typedef struct StudioFontList
{
    MMStringTable *table;
    const MMTextHost *text;
    MMStringCompare compare;
    MMI32 fixed_pitch;
    int failed;
} StudioFontList;

static int insert_font_name(void *context, const void *name, size_t bytes)
{
    StudioFontList *list = context;
    const size_t count = bytes / list->table->unit_bytes;
    MMU32 index;
    if (!count || count > 255 || mm_strings_find(list->table, name, (MMU32)count, list->compare, NULL, &index))
        return 1;
    list->failed = !mm_strings_insert(list->table, index, name, (MMU32)count, &list->fixed_pitch);
    return !list->failed;
}

static int add_family(void *context, const char *name, size_t bytes, int fixed_pitch)
{
    StudioFontList *list = context;
    list->fixed_pitch = fixed_pitch != 0;
    mm_text_name_from_utf8(list->text, name, bytes, list->table->unit_bytes, list, insert_font_name);
    return !list->failed;
}

int mm_freetype_host_font_list(const MMFileFontHost *host, const MMTextHost *text, MMStringTable *table,
                                MMStringCompare compare, MMU32 *system_index)
{
    static const char system[] = "System";
    static const unsigned short system_wide[] = {'S', 'y', 's', 't', 'e', 'm'};
    StudioFontList list;
    const void *name;
    MMU32 index;
    if (!host || !table || !compare || !system_index || table->count || table->bytes || table->free_count != -1 ||
        table->stride != 2 * sizeof(MMI32) || (table->unit_bytes != 1 && table->unit_bytes != 2))
        return 0;
    list.table = table;
    list.text = text;
    list.compare = compare;
    list.failed = 0;
    if (!mm_file_font_host_families(host, add_family, &list))
        return 0;
    name = table->unit_bytes == 2 ? (const void *)system_wide : (const void *)system;
    if (!mm_strings_find(table, name, sizeof(system) - 1, compare, NULL, &index))
        return 0;
    *system_index = index;
    return 1;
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
