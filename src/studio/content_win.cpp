/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_content_win.h"
#include "mm/stock_content.h"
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
StudioContent::Products StudioContent::ReadRegistryProducts(const Char *key, bool machine)
{
    if (!key || !*key)
        return {Status::Invalid, {}, 0};
    struct Key
    {
        HKEY handle = nullptr;
        ~Key()
        {
            if (handle)
                RegCloseKey(handle);
        }
    } opened;
    const auto status =
        RegOpenKeyEx(machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER, reinterpret_cast<const NativeChar *>(key), 0,
                     KEY_READ | KEY_WOW64_32KEY, &opened.handle);
    if (status != ERROR_SUCCESS)
        return {Status::Error, {}, static_cast<std::uint32_t>(status)};
    Products result;
    struct Catalogue
    {
        HKEY key;
        Products &products;
        std::uint32_t error = 0;
        NativeChar name[MM_STOCK_PRODUCT_FIELD_LIMIT + 1] = {};
        NativeChar title[MM_STOCK_PRODUCT_FIELD_LIMIT + 1] = {};
    } catalogue{opened.handle, result};
    if (!mm_stock_read_registry_products(sizeof(NativeChar),
            [](void *context, unsigned long index, MMStockRegistryValue *value) noexcept -> MMStockRegistryReadResult {
                auto &host = *static_cast<Catalogue *>(context);
                DWORD nameCount = MM_STOCK_PRODUCT_FIELD_LIMIT + 1, bytes = sizeof(host.title), type = 0;
                const auto status = RegEnumValue(host.key, index, host.name, &nameCount, nullptr, &type,
                                                 reinterpret_cast<BYTE *>(host.title), &bytes);
                if (status == ERROR_NO_MORE_ITEMS)
                    return MM_STOCK_REGISTRY_DONE;
                if (status == ERROR_MORE_DATA)
                    return MM_STOCK_REGISTRY_OVERSIZED;
                if (status != ERROR_SUCCESS)
                {
                    host.error = static_cast<std::uint32_t>(status);
                    return MM_STOCK_REGISTRY_ERROR;
                }
                *value = {host.name, host.title, nameCount, bytes, type == REG_SZ};
                return MM_STOCK_REGISTRY_VALUE;
            },
            [](void *context, const MMStockProduct *row) noexcept -> int {
                auto &host = *static_cast<Catalogue *>(context);
                try
                {
                    host.products.entries.push_back({NativeText(static_cast<const NativeChar *>(row->id), row->id_length),
                                                    NativeText(static_cast<const NativeChar *>(row->title), row->title_length)});
                    return 1;
                }
                catch (...)
                {
                    host.error = ERROR_NOT_ENOUGH_MEMORY;
                    return 0;
                }
            }, &catalogue))
        return {Status::Error, {}, catalogue.error};
    return result;
}
StudioContent::Products StudioContent::ReadProducts(const Char *)
{
    return ReadRegistryProducts(
        reinterpret_cast<const Char *>(TEXT("Software\\Microsoft\\Microsoft Kids\\3D Movie Maker\\Products")), true);
}
