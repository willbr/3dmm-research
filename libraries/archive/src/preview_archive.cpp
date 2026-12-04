#include "mm/preview.h"

namespace MM
{
bool Preview::Open(Archive &&archive, const std::string &resourcesPath, Error &error, bool preserveFraming)
{
    return OpenCore(archive.PreviewInput(), &archive, resourcesPath, error, preserveFraming, true);
}
} // namespace MM
