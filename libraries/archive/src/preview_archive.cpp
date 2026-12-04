#include "mm/preview.h"

namespace MM
{
bool Preview::Open(Archive &&archive, const std::string &resourcesPath, Error &error, bool preserveFraming)
{
    return OpenCore({nullptr, &archive}, resourcesPath, error, preserveFraming);
}
} // namespace MM
