/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#ifndef MM_ENGINE_PORTFOLIO_H
#define MM_ENGINE_PORTFOLIO_H

#include "masked_bitmap.h"
#include "resource_cache.h"
#include "string_value.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { MM_PORTFOLIO_PREVIEW_MOVIE = 1, MM_PORTFOLIO_PREVIEW_SOUND = 2, MM_PORTFOLIO_PREVIEW_BITMAP = 4 };

typedef enum MMPortfolioOpenKind
{
    MM_PORTFOLIO_OPEN_MOVIE = 1, MM_PORTFOLIO_OPEN_SOUND, MM_PORTFOLIO_OPEN_TEXTURE
} MMPortfolioOpenKind;

typedef struct MMPortfolioDialog
{
    MMI32 title, filter_label, filter_pattern;
    MMU32 previews, sound;
    int open, users_directory;
} MMPortfolioDialog;

typedef struct MMPortfolioOpenDialogs
{
    MMPortfolioDialog movie, midi, wave, texture;
} MMPortfolioOpenDialogs;

typedef enum MMPortfolioDialogEffect
{
    MM_PORTFOLIO_PREPARE, MM_PORTFOLIO_STOP_MOVIE_SOUNDS, MM_PORTFOLIO_ENSURE_INTERACTIVE,
    MM_PORTFOLIO_SET_ACTIVE, MM_PORTFOLIO_CHOOSE, MM_PORTFOLIO_STOP_DIALOG_SOUNDS,
    MM_PORTFOLIO_CLOSED, MM_PORTFOLIO_RESULT, MM_PORTFOLIO_REMEMBER
} MMPortfolioDialogEffect;

typedef struct MMPortfolioDialogServices
{
    void *context;
    int (*effect)(void *, MMPortfolioDialogEffect, const MMPortfolioDialog *, int value);
} MMPortfolioDialogServices;

/* Prepare resolves localized strings and any initial directory. A failed
 * prepare leaves the modal and script queues untouched. Choose reports an
 * acceptance (positive), cancellation (zero), or fatal host error (negative).
 * Closed and Result receive the same acceptance flag, in that order. */
int mm_portfolio_choose_dialog(const MMPortfolioDialog *, const MMPortfolioDialogServices *);

/* A recognized Open command is handled even when the dialog is canceled or
 * cannot be prepared. Only an accepted command replaces the stored selection.
 * Unknown commands return zero. Both entry points propagate fatal errors. */
int mm_portfolio_open_command(MMI32 kind, int midi, int users_directory, const MMPortfolioOpenDialogs *,
                              const MMPortfolioDialogServices *);

typedef struct MMPortfolioPreviewServices
{
    MMResourceCache *(*open_movie)(void *selection);
    MMResourceBlockReader thumbnail_reader;
    MMMaskedOwner *(*import_bitmap)(void *selection);
} MMPortfolioPreviewServices;

/* The selection and services are borrowed. A successful open supplies one
 * owned cache reference. Prefer the first scene's thumbnail, then the bitmap
 * import if requested. The caller owns the returned bitmap. */
MMMaskedOwner *mm_portfolio_preview(void *selection, MMU32 previews, const MMPortfolioPreviewServices *);

/* The extension contains count native character units, without a leading
 * dot or terminator. Failure leaves the path intact. */
int mm_portfolio_append_extension(const MMStringValue *path, const void *extension, MMI32 count);
void mm_portfolio_remove_extension(const MMStringValue *leaf);

#ifdef __cplusplus
}
#endif
#endif
