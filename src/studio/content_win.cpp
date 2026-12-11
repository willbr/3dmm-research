/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_content.h"
#include "mm/native_content.h"
#define NOMINMAX
#include <windows.h>
namespace
{
#ifdef UNICODE
using NativeChar = wchar_t;
#else
using NativeChar = char;
#endif
static_assert(sizeof(NativeChar) == sizeof(StudioContent::Char), "content character width mismatch");
StudioContent::Text NativeText(const NativeChar *value, std::size_t count)
{
    return StudioContent::Text(reinterpret_cast<const StudioContent::Char *>(value), count);
}
} // namespace
StudioContent::Root StudioContent::ConfiguredRoot()
{
    constexpr DWORD capacity = MM_STOCK_CONTENT_ROOT_LIMIT + 1;
    NativeChar path[capacity] = {};
    SetLastError(ERROR_SUCCESS);
    const DWORD length = GetEnvironmentVariable(TEXT("THREEDMM_CONTENT_ROOT"), path, capacity);
    if (!length)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_ENVVAR_NOT_FOUND || error == ERROR_SUCCESS)
            return {};
        return {Status::Error, {}, error};
    }
    if (length >= capacity)
        return {Status::Invalid, {}, 0};
    try
    {
        return ValidateRoot(NativeText(path, length), true);
    }
    catch (...)
    {
        return {Status::Error, {}, ERROR_NOT_ENOUGH_MEMORY};
    }
}
StudioContent::Products StudioContent::ReadProducts(const Char *)
{
    MMStockProductSnapshot *rows = nullptr;
    int error;
    const auto status = mm_native_read_installed_products(sizeof(Char), &rows, &error);
    if (status == MM_STOCK_READY)
        return {Status::Ready, ProductRows(rows), 0};
    if (status == MM_STOCK_INVALID)
        return {Status::Invalid, {}, 0};
    return {Status::Error, {}, static_cast<std::uint32_t>(error)};
}
