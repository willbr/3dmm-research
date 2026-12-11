/* Licensed under the MIT License. */
#include "mm/native_content.h"
#include "mm/string_value.h"
#include "mm/text.h"
#include <stdlib.h>
#include <string.h>
#define NOMINMAX
#include <windows.h>

MMStockStatus mm_native_configured_content_root(void *path, size_t capacity, unsigned unit, size_t *length,
                                                int *native_error)
{
    enum { RootCapacity = MM_STOCK_CONTENT_ROOT_LIMIT + 1 };
    union
    {
        char ansi[RootCapacity];
        WCHAR wide[RootCapacity];
    } root;
    const void *value;
    DWORD count, error;
    if (native_error)
        *native_error = 0;
    if (!path || !length || (unit != 1 && unit != sizeof(WCHAR)))
        return MM_STOCK_INVALID;
    SetLastError(ERROR_SUCCESS);
    if (unit == 1)
    {
        count = GetEnvironmentVariableA("THREEDMM_CONTENT_ROOT", root.ansi, RootCapacity);
        value = root.ansi;
    }
    else
    {
        count = GetEnvironmentVariableW(L"THREEDMM_CONTENT_ROOT", root.wide, RootCapacity);
        value = root.wide;
    }
    if (!count)
    {
        error = GetLastError();
        if (error == ERROR_ENVVAR_NOT_FOUND || error == ERROR_SUCCESS)
            return MM_STOCK_MISSING;
        if (native_error)
            *native_error = (int)error;
        return MM_STOCK_ERROR;
    }
    if (count >= RootCapacity || count >= capacity || !mm_stock_content_root_valid(value, count, unit, 1))
        return MM_STOCK_INVALID;
    memcpy(path, value, (count + 1) * unit);
    *length = count;
    return MM_STOCK_READY;
}

MMNativeContentRootResult mm_native_content_root_utf8(const char *path, const MMStringValue *out)
{
    unsigned short wide[MM_STOCK_CONTENT_ROOT_LIMIT];
    char *ansi = NULL;
    const void *native = wide;
    size_t length;
    int result;
    MMNativeContentRootResult status = MM_NATIVE_CONTENT_ROOT_INVALID;
    if (!out || !out->buffer || !path || !*path || (out->unit != 1 && out->unit != 2))
        return status;
    if (out->unit == 1)
    {
        ansi = mm_native_legacy_path_utf8(path, &result);
        if (!ansi)
            return MM_NATIVE_CONTENT_ROOT_ENCODING;
        native = ansi;
        length = strlen(ansi);
    }
    else
    {
        result = mm_text_read_utf8(path, strlen(path), wide, MM_STOCK_CONTENT_ROOT_LIMIT, &length);
        if (result != 1)
            return result < 0 ? MM_NATIVE_CONTENT_ROOT_INVALID : MM_NATIVE_CONTENT_ROOT_ENCODING;
    }
    if (mm_stock_content_root_valid(native, length, out->unit, 1))
    {
        mm_string_value_set(out, native, (MMI32)length);
        status = MM_NATIVE_CONTENT_ROOT_READY;
    }
    free(ansi);
    return status;
}

typedef struct ProductRegistry
{
    HKEY key;
    unsigned unit;
    LONG error;
    WCHAR name[MM_STOCK_PRODUCT_FIELD_LIMIT + 1];
    WCHAR title[MM_STOCK_PRODUCT_FIELD_LIMIT + 1];
} ProductRegistry;

static MMStockRegistryReadResult read_value(void *context, unsigned long index, MMStockRegistryValue *value)
{
    ProductRegistry *registry = context;
    DWORD name_count = MM_STOCK_PRODUCT_FIELD_LIMIT + 1;
    DWORD bytes = (MM_STOCK_PRODUCT_FIELD_LIMIT + 1) * registry->unit;
    DWORD type = 0;
    LONG status;
    if (registry->unit == 1)
        status = RegEnumValueA(registry->key, index, (char *)registry->name, &name_count, NULL, &type,
                              (BYTE *)registry->title, &bytes);
    else
        status = RegEnumValueW(registry->key, index, registry->name, &name_count, NULL, &type,
                              (BYTE *)registry->title, &bytes);
    if (status == ERROR_NO_MORE_ITEMS)
        return MM_STOCK_REGISTRY_DONE;
    if (status == ERROR_MORE_DATA)
        return MM_STOCK_REGISTRY_OVERSIZED;
    if (status != ERROR_SUCCESS)
    {
        registry->error = status;
        return MM_STOCK_REGISTRY_ERROR;
    }
    value->name = registry->name;
    value->data = registry->title;
    value->name_length = name_count;
    value->data_bytes = bytes;
    value->is_string = type == REG_SZ;
    return MM_STOCK_REGISTRY_VALUE;
}

MMStockStatus mm_native_read_product_registry(const void *key, unsigned unit, int machine,
                                              MMStockProductSnapshot **out, int *native_error)
{
    ProductRegistry registry = {0};
    HKEY root = machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    const REGSAM access = KEY_READ | KEY_WOW64_32KEY;
    LONG status;
    int success, ignored;
    if (!native_error)
        native_error = &ignored;
    *native_error = 0;
    if (!out || !key || (unit != 1 && unit != sizeof(WCHAR)) ||
        !(unit == 1 ? *(const char *)key : *(const WCHAR *)key))
        return MM_STOCK_INVALID;
    if (unit == 1)
        status = RegOpenKeyExA(root, key, 0, access, &registry.key);
    else
        status = RegOpenKeyExW(root, key, 0, access, &registry.key);
    if (status != ERROR_SUCCESS)
    {
        *native_error = (int)status;
        return MM_STOCK_ERROR;
    }
    registry.unit = unit;
    success = mm_stock_product_snapshot_read_registry(unit, read_value, &registry, out);
    RegCloseKey(registry.key);
    if (success)
        return MM_STOCK_READY;
    *native_error = (int)(registry.error ? registry.error : ERROR_NOT_ENOUGH_MEMORY);
    return MM_STOCK_ERROR;
}

#define PRODUCT_KEY "Software\\Microsoft\\Microsoft Kids\\3D Movie Maker\\Products"
MMStockStatus mm_native_read_installed_products(unsigned unit, MMStockProductSnapshot **out, int *native_error)
{
    static const char ansi[] = PRODUCT_KEY;
    static const WCHAR wide[] = L"" PRODUCT_KEY;
    return mm_native_read_product_registry(unit == 1 ? (const void *)ansi : (const void *)wide,
                                           unit, 1, out, native_error);
}
#undef PRODUCT_KEY
