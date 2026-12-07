/* Licensed under the MIT License. */
#include "mm/native_diagnostics.h"
#include "native_diagnostics_storage.h"
#include <string.h>

void mm_native_diagnostics_clear_assertion(void)
{
    MMNativeDiagnosticStorage *storage = mm_native_diagnostics_storage();
    if (storage)
        storage->asserted = 0;
}

void mm_native_diagnostics_record_assertion(const char *message)
{
    MMNativeDiagnosticStorage *storage = mm_native_diagnostics_storage();
    if (storage && !storage->asserted)
    {
        const char *text = message ? message : "Engine assertion";
        size_t count = 0;
        while (count < sizeof(storage->assertion) - 1 && text[count])
            ++count;
        memcpy(storage->assertion, text, count);
        storage->assertion[count] = '\0';
        storage->asserted = 1;
    }
}

const char *mm_native_diagnostics_assertion(void)
{
    MMNativeDiagnosticStorage *storage = mm_native_diagnostics_storage();
    if (!storage)
        return "Cannot allocate native diagnostics.";
    return storage->asserted ? storage->assertion : NULL;
}

void mm_native_diagnostics_push(MMI32 code)
{
    MMNativeDiagnosticStorage *storage = mm_native_diagnostics_storage();
    if (storage)
    {
        const MMErrorStackView view = mm_error_stack_view(&storage->errors);
        mm_error_stack_push(&view, NULL, code, NULL, 0);
    }
}

int mm_native_diagnostics_pop(MMI32 *code)
{
    MMNativeDiagnosticStorage *storage = mm_native_diagnostics_storage();
    if (storage)
    {
        const MMErrorStackView view = mm_error_stack_view(&storage->errors);
        return mm_error_stack_pop(&view, NULL, code);
    }
    return 0;
}
