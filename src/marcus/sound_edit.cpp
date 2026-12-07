#include "sound_edit.h"
#include "archive_file.h"
#include "mm/native_text.h"
#include <new>
#include <stdexcept>

void MarcusLoadSoundCatalog(MarcusSoundCatalog &catalog, const char *directory)
{
    if (marcus_sound_catalog_matches(&catalog, directory)) return;
    const auto path = (std::filesystem::u8path(directory) / "snds.3cn").u8string();
    const auto profile = MarcusArchiveProfile();
    const auto status = marcus_sound_catalog_load(&catalog, directory, path.c_str(), &profile, mm_native_text_host());
    if (status == MARCUS_SOUND_CATALOG_MEMORY) throw std::bad_alloc();
    if (status != MARCUS_SOUND_CATALOG_OK)
        throw std::runtime_error("Cannot open the built-in sound library (snds.3cn). Check the content directory.");
}
