#ifndef MM_NATIVE_DIAGNOSTICS_STORAGE_H
#define MM_NATIVE_DIAGNOSTICS_STORAGE_H
#include "mm/error_stack.h"

typedef struct MMNativeDiagnosticStorage
{
    int asserted;
    char assertion[256];
    MMErrorStack errors;
} MMNativeDiagnosticStorage;

/* Platform-owned, zero-initialized storage for the calling thread. */
MMNativeDiagnosticStorage *mm_native_diagnostics_storage(void);

#endif
