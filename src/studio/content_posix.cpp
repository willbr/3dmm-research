/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_content.h"
#include "mm/native_content.h"
#include <cerrno>
#include <cstdlib>
static_assert(sizeof(StudioContent::Char) == 1, "POSIX content uses native byte paths");
StudioContent::Root StudioContent::ConfiguredRoot()
{
    try
    {
        const char *path = std::getenv("THREEDMM_CONTENT_ROOT");
        return ValidateRoot(path ? path : "", false);
    }
    catch (...)
    {
        return {Status::Error, {}, ENOMEM};
    }
}
StudioContent::Products StudioContent::ReadProducts(const Char *root)
{
    MMStockProductSnapshot *rows = nullptr;
    int error;
    const auto status = mm_native_read_product_manifest(root, &rows, &error);
    if (status == MM_STOCK_READY)
        return {Status::Ready, ProductRows(rows), 0};
    if (status == MM_STOCK_MISSING)
        return {};
    if (status == MM_STOCK_INVALID)
        return {Status::Invalid, {}, 0};
    return {Status::Error, {}, static_cast<std::uint32_t>(error)};
}
