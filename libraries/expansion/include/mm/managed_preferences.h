/* Licensed under the MIT License. */
#ifndef MM_MANAGED_PREFERENCES_H
#define MM_MANAGED_PREFERENCES_H
#include "mm/stock_content.h"
#include "mm/types.h"

#ifdef __cplusplus
extern "C"
{
#endif

    enum
    {
        MM_MANAGED_GENERATION_BYTES = 35,
        MM_MANAGED_SETTINGS_LIMIT = 16384
    };

    const char *mm_managed_pack_key(MMStockExpansion);
    MMI32 mm_managed_pack_default_source(MMStockExpansion);
    int mm_managed_generation_valid(const char *, size_t);
    void mm_managed_generation_format(const MMU32 entropy[4], char out[MM_MANAGED_GENERATION_BYTES]);

    typedef struct MMManagedPreference
    {
        char generation[MM_MANAGED_GENERATION_BYTES];
        int enabled, remove;
        MMI32 source_id;
    } MMManagedPreference;

    typedef struct MMManagedPreferenceView
    {
        const char *generation;
        size_t generation_length;
        int enabled, remove;
        MMI32 source_id;
    } MMManagedPreferenceView;

    typedef enum MMManagedPreferenceResult
    {
        MM_MANAGED_PREF_OK,
        MM_MANAGED_PREF_MEMORY,
        MM_MANAGED_PREF_LIMIT,
        MM_MANAGED_PREF_INVALID,
        MM_MANAGED_PREF_ROW,
        MM_MANAGED_PREF_MISSING_KEY,
        MM_MANAGED_PREF_EXPECTED_OBJECT,
        MM_MANAGED_PREF_EXPECTED_STRING,
        MM_MANAGED_PREF_EXPECTED_BOOLEAN,
        MM_MANAGED_PREF_EXPECTED_NUMBER,
        MM_MANAGED_PREF_INVALID_TEXT,
        MM_MANAGED_PREF_WRITE_FAILED
    } MMManagedPreferenceResult;

    /* Both arrays follow MMStockExpansion order. Failed reads leave the
     * output untouched. Field error details are static strings. */
    MMManagedPreferenceResult mm_managed_preferences_read(const char *text, size_t size,
                                                          MMManagedPreference out[MM_STOCK_EXPANSION_COUNT],
                                                          const char **detail);
    /* Format a failed preference operation. Free the message with free().
     * A null result denotes a memory failure. */
    char *mm_managed_preference_error(MMManagedPreferenceResult, const char *detail);
    typedef int (*MMManagedPreferenceSink)(void *, const char *text, size_t size);
    /* The sink receives the complete JSON once, borrowing it during the call. */
    MMManagedPreferenceResult mm_managed_preferences_write(const MMManagedPreferenceView[MM_STOCK_EXPANSION_COUNT],
                                                           MMManagedPreferenceSink, void *);

#ifdef __cplusplus
}
#endif
#endif
