/* Licensed under the MIT License. */
#ifndef MM_NATIVE_DIAGNOSTICS_H
#define MM_NATIVE_DIAGNOSTICS_H
#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Default diagnostics for native hosts. Storage belongs to the calling
 * thread (the current fiber on Windows) and is released at exit. The first
 * assertion wins until cleared. The query borrows its message until the
 * next assertion or clear, or returns NULL if no assertion is recorded.
 * If the native store is unavailable the query reports a diagnostic error.
 * Clearing the assertion preserves the separate numeric error stack. */
void mm_native_diagnostics_clear_assertion(void);
void mm_native_diagnostics_record_assertion(const char *message);
const char *mm_native_diagnostics_assertion(void);
void mm_native_diagnostics_push(MMI32 code);
/* Returns zero and leaves the output untouched if the stack is empty or
 * unavailable. A NULL output discards the top entry. */
int mm_native_diagnostics_pop(MMI32 *code);

#ifdef __cplusplus
}
#endif
#endif
