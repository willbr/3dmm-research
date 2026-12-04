#ifndef MM_ENGINE_TEXT_H
#define MM_ENGINE_TEXT_H
#include "types.h"
#include <stddef.h>
#if USHRT_MAX != 65535
#error Legacy text requires sixteen-bit unsigned short units
#endif
#ifdef __cplusplus
extern "C"
{
#endif
    enum
    {
        MM_TEXT_MAC = 0x0202,
        MM_TEXT_WINDOWS = 0x0303,
        MM_TEXT_UTF16_BE = 0x0404,
        MM_TEXT_UTF16_LE = 0x0505
    };
    /* Optional native code-page services. Null output queries the count. Callbacks
     * must reject short buffers without writing. UTF-16 units are native endian.
     * No callback is used for fixed legacy byte-to-byte maps or UTF-16 byte order. */
    typedef struct MMTextHost
    {
        void *context;
        size_t (*decode)(void *, const void *, size_t, int, unsigned short *, size_t);
        size_t (*encode)(void *, const unsigned short *, size_t, char *, size_t);
    } MMTextHost;
    size_t mm_text_utf16(const MMTextHost *, const void *, size_t, int, unsigned short *, size_t);
    size_t mm_text_ansi(const MMTextHost *, const void *, size_t, int, char *, size_t);
    /* Strict counted UTF-8/UTF-16 conversion. Each successful write receives
     * one scalar in the destination encoding. Embedded zero is data. Invalid
     * input returns 0 and keeps the valid prefix. The sink must not throw and
     * any nonpositive sink result stops conversion and is returned unchanged. */
    int mm_text_encode_utf8(const unsigned short *, size_t, void *, int (*write)(void *, const char *, size_t));
    int mm_text_decode_utf8(const char *, size_t, void *, int (*write)(void *, const unsigned short *, size_t));
    /* Collect into a bounded buffer. A short buffer returns -1, invalid UTF-8
     * returns 0. Only success sets the count. Failure may write a prefix. */
    int mm_text_read_utf8(const char *, size_t, unsigned short *, size_t capacity, size_t *count);
    /* Collect UTF-8 into a counted buffer with the same status convention. */
    int mm_text_write_utf8(const unsigned short *, size_t, char *, size_t capacity, size_t *count);
    /* Convert native UTF-16 units. Non-exact conversion accepts null output
     * to query the byte count. Exact conversion requires a round trip through
     * the same code page and can leave rejected bytes in the buffer. */
    size_t mm_text_ansi_from_units(const MMTextHost *, const unsigned short *, size_t,
                                  char *, size_t capacity, int exact);
    /* Convert counted host text, with one-byte ANSI or native-endian 16-bit
     * units. A font name must be nonempty and contain no zero units. Other
     * text preserves empty strings and embedded zeros. The UTF-8 sink may
     * receive a prefix before validation fails and must not throw. */
    int mm_text_host_to_utf8(const MMTextHost *, const void *, size_t count, unsigned unit, int font_name,
                            void *, int (*write)(void *, const char *, size_t));
    /* Convert a nonempty, zero-free UTF-8 font name to host text. ANSI
     * requires an exact round trip through the host code page. On success
     * write receives all bytes at once, with no terminator, and must not throw. */
    int mm_text_name_from_utf8(const MMTextHost *, const char *, size_t length, unsigned unit,
                              void *, int (*write)(void *, const void *, size_t));
    /* Decode host text into the character codes expected by a font charmap.
     * A byte charmap uses the original ANSI bytes or maps UTF-16 through the
     * ANSI code page, permitting substitutions. A Unicode charmap combines
     * surrogate pairs and replaces unpaired surrogates with U+FFFD.
     * Zero is a character code. The sink must not throw. */
    int mm_text_host_characters(const MMTextHost *, const void *, size_t count, unsigned unit, int byte_charmap,
                               void *, int (*write)(void *, MMU32));
    /* Legacy lossy Mac/Windows maps; supports in-place counted conversion. */
    void mm_text_map_bytes(void *, size_t, int mac_to_windows);
    void mm_text_case_bytes(char *, size_t, int upper);
    void mm_text_case_utf16(unsigned short *, size_t, int upper);
    int mm_text_compare(const void *, size_t, const void *, size_t, int wide, int ignore_case);
    typedef struct MMTextCompareHost {
        void *context;
        /* Ranked result: 0 failure, 1 less, 2 equal, 3 greater. */
        int (*compare)(void *, const void *, size_t, const void *, size_t, int wide, int ignore_case);
    } MMTextCompareHost;
    /* Empty counts precede the native signed-32-bit count limit. Null host uses
     * portable collation. Return -1/0/+1, or 2 on native failure/count overflow. */
    int mm_text_compare_host(const MMTextCompareHost *, const void *, size_t, const void *, size_t, int wide, int ignore_case);
    typedef struct MMTextCaseMaps { char upper[256], lower[256]; } MMTextCaseMaps;
    /* Host owns initialization synchronization/publication. Map callbacks run
     * upper then lower after both identity arrays are filled. Null uses portable
     * case rules. Mapping a whole multibyte buffer remains a distinct operation. */
    void mm_text_case_maps_init(MMTextCaseMaps *, void *context, void (*map)(void *, char *, size_t, int upper));
    void mm_text_case_maps_apply(const MMTextCaseMaps *, char *, size_t, int upper);
#ifdef __cplusplus
}
#endif
#endif
