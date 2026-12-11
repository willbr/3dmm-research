/* Licensed under the MIT License. */
#ifndef STUDIO_MANAGED_PACK_ERRORS_H
#define STUDIO_MANAGED_PACK_ERRORS_H
#include "mm/managed_pack.h"
#include "mm/managed_preferences.h"
#include <exception>

namespace StudioPacks
{
struct Info;

void CheckPreferences(MMManagedPreferenceResult, const char *detail = nullptr);

struct ManagedPackErrors
{
    std::exception_ptr failure;

    template <class Operation> int Attempt(Operation operation)
    {
        try
        {
            return operation();
        }
        catch (...)
        {
            failure = std::current_exception();
            return 0;
        }
    }

    void DirectoryError(MMManagedDirectoryOperation, const char *path, const char *other, int error,
                        const char *collision);
    static void OperationError(void *, MMManagedDirectoryOperation, const char *path, const char *other, int error);
    void Check(MMManagedResult, const char *detail = nullptr,
               const char *changedMessage = "A managed pack file is missing or changed") const;
    void CheckInspection(Info &, const char *path, MMManagedResult, const char *detail) const;
};
} // namespace StudioPacks

#endif
