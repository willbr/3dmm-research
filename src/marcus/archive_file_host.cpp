#include "archive_file.h"
#include "asset_catalog.h"
#include "movie_open.h"
#include "platform_text.h"
#include "private_archive_host.h"

MMPrivateArchiveProfile MarcusArchiveProfile()
{
    return KauaiPrivateArchiveProfile();
}

MarcusArchive MarcusOpenArchive(const std::filesystem::path &path, int mode)
{
    const auto profile = KauaiPrivateArchiveProfile();
    return MarcusArchive(mm_native_private_archive_open_utf8(path.u8string().c_str(), mode, &profile),
                         mm_private_archive_close);
}

int MarcusLoadAssetCatalog(MarcusAssetCatalog &catalog, MarcusAssetKind kind, const char *directory)
{
    const auto profile = KauaiPrivateArchiveProfile();
    const auto path = (std::filesystem::u8path(directory) / marcus_asset_catalog_file(kind)).u8string();
    return marcus_asset_catalog_load(&catalog, kind, directory, path.c_str(), &profile, KauaiText::Services());
}

const char *MarcusPrepareMovieOpen(MarcusMovieOpen &movie, MMArchiveReader *reader, MarcusMovieOpenMode mode,
                                   const MarcusMovieDocumentView &staged, const MarcusMoviePreparation &host)
{
    const auto profile = KauaiPrivateArchiveProfile();
    return marcus_movie_open_prepare(&movie, reader, mode, &staged, &host, &profile, KauaiText::Services());
}

MMChunkNameValue MarcusArchiveName(String &name, void *wire)
{
    const auto count = name.Cch();
    if (count)
        name.GetData(wire);
    return {wire, count ? static_cast<MMU32>(name.CbData()) : 0U, static_cast<MMU32>(count)};
}
