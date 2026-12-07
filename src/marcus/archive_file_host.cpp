#include "archive_file.h"

MarcusArchive MarcusOpenArchive(const std::filesystem::path &path, int mode)
{
    const auto profile = marcus_archive_profile();
    return MarcusArchive(mm_native_private_archive_open_utf8(path.u8string().c_str(), mode, &profile),
                         mm_private_archive_close);
}
