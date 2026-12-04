/* Licensed under the MIT License. */
#include "mm/file_font_host.h"
#include <string.h>

static const char system_name[] = "System";

static int is_system(const char *name, size_t length)
{
    static const char folded[] = "system";
    size_t i;
    char ch;
    if (length != sizeof(folded) - 1)
        return 0;
    for (i = 0; i < length; ++i)
    {
        ch = name[i];
        if (ch >= 'A' && ch <= 'Z')
            ch = (char)(ch + ('a' - 'A'));
        if (ch != folded[i])
            return 0;
    }
    return 1;
}

static const MMFontSource *find_source(const MMFontSources *sources, const char *name, size_t length,
                                       MMI32 pixels, int bold, int italic)
{
    MMFontCatalogSource catalogue = mm_font_sources_catalog(sources);
    size_t selected;
    if (!mm_font_catalog_select(&catalogue, name, length, pixels, bold, italic, &selected))
        return NULL;
    return &sources->faces[selected];
}

const MMFontSource *mm_file_font_host_find(const MMFileFontHost *host, const char *name, size_t length,
                                           MMI32 pixels, int bold, int italic)
{
    if (is_system(name, length))
    {
        if (!host->system_family.name)
            return NULL;
        return find_source(host->explicit_bitmap ? &host->bitmap : &host->installed,
                           host->system_family.name, host->system_family.length, pixels, bold, italic);
    }
    return find_source(&host->installed, name, length, pixels, bold, italic);
}

void mm_file_font_host_clear(MMFileFontHost *host)
{
    mm_font_sources_clear(&host->installed);
    mm_font_sources_clear(&host->bitmap);
    memset(host, 0, sizeof(*host));
}

static int first_bitmap_family(void *context, size_t index)
{
    MMFileFontHost *host = context;
    const MMFontCatalogFace *face = &host->bitmap.faces[index].info.face;
    host->system_family.name = face->family;
    host->system_family.length = face->family_length;
    return 0;
}

static void select_system(MMFileFontHost *host, const MMFileFontLocations *locations, MMFontInspect inspect,
                          int (*probe)(const MMFontSource *))
{
    MMFontCatalogSource catalogue;
    const MMFontSource *source;
    const MMFileFontName *family;
    size_t i;
    if (locations->system_bitmap && *locations->system_bitmap)
    {
        host->explicit_bitmap = 1;
        if (mm_font_sources_add_file(&host->bitmap, locations->system_bitmap, inspect))
        {
            catalogue = mm_font_sources_catalog(&host->bitmap);
            mm_font_catalog_families(&catalogue, 1, first_bitmap_family, host);
        }
        return;
    }
    for (i = 0; i < locations->system_family_count; ++i)
    {
        family = &locations->system_families[i];
        source = find_source(&host->installed, family->name, family->length, MM_FILE_FONT_DEFAULT_PIXELS, 0, 0);
        if (source && probe(source))
        {
            host->system_family.name = source->info.face.family;
            host->system_family.length = source->info.face.family_length;
            return;
        }
    }
}

int mm_file_font_host_configure(MMFileFontHost *host, const MMFileFontLocations *locations, MMFontInspect inspect,
                                int (*probe)(const MMFontSource *))
{
    MMFileFontHost replacement = {0};
    const MMFileFontRoot *root;
    size_t i;
    for (i = 0; i < locations->root_count; ++i)
    {
        root = &locations->roots[i];
        mm_font_sources_add_tree(&replacement.installed, root->path, root->recursive ? 8 : 0, inspect);
    }
    select_system(&replacement, locations, inspect, probe);
    if (!replacement.system_family.name)
    {
        mm_file_font_host_clear(&replacement);
        return 0;
    }
    mm_file_font_host_clear(host);
    *host = replacement;
    return 1;
}

typedef struct FamilyVisitor
{
    const MMFontSources *sources;
    int (*visit)(void *, const char *, size_t, int);
    void *context;
} FamilyVisitor;

static int visit_outline(void *context, size_t index)
{
    const FamilyVisitor *visitor = context;
    const MMFontSourceInfo *info = &visitor->sources->faces[index].info;
    return is_system(info->face.family, info->face.family_length) ||
           visitor->visit(visitor->context, info->face.family, info->face.family_length, info->fixed_pitch);
}

int mm_file_font_host_families(const MMFileFontHost *host, int (*visit)(void *, const char *, size_t, int),
                               void *context)
{
    const MMFontSource *system = mm_file_font_host_find(host, system_name, sizeof(system_name) - 1,
                                                       MM_FILE_FONT_DEFAULT_PIXELS, 0, 0);
    MMFontCatalogSource catalogue = mm_font_sources_catalog(&host->installed);
    FamilyVisitor visitor;
    if (!system)
        return 0;
    visitor.sources = &host->installed;
    visitor.visit = visit;
    visitor.context = context;
    return mm_font_catalog_families(&catalogue, 0, visit_outline, &visitor) &&
           visit(context, system_name, sizeof(system_name) - 1, system->info.fixed_pitch);
}
