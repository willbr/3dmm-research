/* Actor clipboard policy converted from engine actredit.cpp.
 * Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_ACTOR_CLIPBOARD_H
#define MM_ENGINE_ACTOR_CLIPBOARD_H
#include "actor_copy.h"
#include "string_value.h"
#include "string_wire.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct MMActorClipboard
{
    MMActorRevision payload;
    int route_only;
    unsigned unit;
    unsigned short name[MM_STRING_MAX + 2];
} MMActorClipboard;
typedef struct MMActorClipboardServices
{
    void *context;
    void *(*create)(void *, MMActorClipboard **storage);
    void (*release_clipboard)(void *,void *clipboard);
    void (*source_name)(void *, void *source, const MMStringValue *name);
    void (*copy_prefix)(void *, void *source, const MMStringValue *prefix);
    void (*name_too_long)(void *);
} MMActorClipboardServices;
/* The document factory returns initialized storage with a native code unit of
 * one or two bytes. The name callbacks fill borrowed scratch strings.
 * Prefix length stops at its first zero; comparison is raw and case-sensitive.
 * String assignment/append preserve counted embedded zeros and native partial
 * truncation. Name operations and state assignment cannot reenter this call.
 *
 * Creation requires !route_only || !entire. Clipboard destruction releases
 * the copied path, events and template, including when naming fails.
 */
void mm_actor_clipboard_init(MMActorClipboard *, unsigned unit);
void *mm_actor_clipboard_create(void *source, int route_only, int entire, int postponed_tweaks,
                                const MMActorCopyServices *, const MMActorClipboardServices *);
void mm_actor_clipboard_dispose(MMActorClipboard *, const MMActorOwnerServices *);
/* Borrow the stored native code units and their count, including embedded zeros. */
const void *mm_actor_clipboard_name(const MMActorClipboard *, MMI32 *count);
#ifdef __cplusplus
}
#endif
#endif
