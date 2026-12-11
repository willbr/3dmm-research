/* Copyright (c) Microsoft Corporation. Licensed under the MIT License. */
#include "studio_content.h"
#include "studio_missing_content.h"
#include "mm/native_content.h"
#include "mm/string_value.h"
#ifdef _WINDOWS_
#error Studio content API must not include the Windows SDK
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>
#endif
using namespace StudioContent;
#define Check(condition)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(condition))                                                                                              \
        {                                                                                                              \
            std::fprintf(stderr, "Content check failed at line %d\n", __LINE__);                                       \
            return false;                                                                                              \
        }                                                                                                              \
    } while (false)
static Text T(const char *text)
{
    Text value;
    while (*text)
        value += Char(static_cast<unsigned char>(*text++));
    return value;
}
static std::size_t Count(const Products &products)
{
    return mm_stock_product_snapshot_count(products.rows.get());
}
static Text Id(const MMStockProduct *row)
{
    return Text(static_cast<const Char *>(row->id), row->id_length);
}
static Text Title(const MMStockProduct *row)
{
    return Text(static_cast<const Char *>(row->title), row->title_length);
}
static bool ValidRoot(const Text &path, bool windows)
{
    return mm_stock_content_root_valid(path.data(), path.size(), sizeof(Char), windows) != 0;
}
static bool ConfiguredRootIs(int expected, const Text &path = {})
{
    Char buffer[MM_STOCK_CONTENT_ROOT_LIMIT + 2];
    const MMStringValue out{buffer, sizeof(Char), nullptr, nullptr};
    const auto previous = T("previous");
    mm_string_value_set(&out, previous.data(), static_cast<MMI32>(previous.size()));
    const int status = mm_native_read_configured_root(&out);
    const auto &text = expected > 0 ? path : previous;
    return status == expected && mm_string_value_equal(&out, text.data(), static_cast<MMI32>(text.size()));
}
static bool ISOContentRoot()
{
    Char buffer[MM_STOCK_CONTENT_ROOT_LIMIT + 2];
    const MMStringValue out{buffer, sizeof(Char), nullptr, nullptr};
#ifdef _WIN32
    const auto path = T("C:\\Test root");
    const auto narrow = "C:\\Test root";
#else
    const auto path = T("/Test root-\xe9");
    const auto narrow = "/Test root-\xe9";
#endif
    Check(mm_native_content_root_utf8(narrow, &out) == MM_NATIVE_CONTENT_ROOT_READY &&
          mm_string_value_equal(&out, path.data(), static_cast<MMI32>(path.size())));
    const auto oversized = std::string(narrow) + std::string(MM_STOCK_CONTENT_ROOT_LIMIT, 'x');
    Check(mm_native_content_root_utf8(oversized.c_str(), &out) == MM_NATIVE_CONTENT_ROOT_INVALID &&
          mm_string_value_equal(&out, path.data(), static_cast<MMI32>(path.size())));
    Check(mm_native_content_root_utf8("relative", &out) == MM_NATIVE_CONTENT_ROOT_INVALID &&
          mm_string_value_equal(&out, path.data(), static_cast<MMI32>(path.size())));
#ifdef _WIN32
    unsigned short wide[MM_STOCK_CONTENT_ROOT_LIMIT + 2];
    const MMStringValue wideOut{wide, 2, nullptr, nullptr};
    const unsigned short expected[] = {'C', ':', '\\', 0x6f22};
    Check(mm_native_content_root_utf8("C:\\\xe6\xbc\xa2", &wideOut) == MM_NATIVE_CONTENT_ROOT_READY &&
          mm_string_value_equal(&wideOut, expected, 4));
    Check(mm_native_content_root_utf8("C:\\\xff", &wideOut) == MM_NATIVE_CONTENT_ROOT_ENCODING &&
          mm_string_value_equal(&wideOut, expected, 4));
#endif
    return true;
}
static bool Policy()
{
    auto products = ParseProducts("# installed source IDs must match the movies\r\n\r\n1\t3D Movie "
                                  "Maker/3DMovie\r\n002\tExpansion/EXP\n0x3\tThird/3\n");
    Check(products.status == Status::Ready && Count(products) == 3);
    const auto *base = mm_stock_product_snapshot_at(products.rows.get(), 0);
    Check(base && base->unit == sizeof(Char) && Id(base) == T("1") && Title(base) == T("3D Movie Maker/3DMovie"));
    Check(Id(mm_stock_product_snapshot_at(products.rows.get(), 1)) == T("002") &&
          Id(mm_stock_product_snapshot_at(products.rows.get(), 2)) == T("0x3"));
    Check(ParseProducts("").status == Status::Ready && Count(ParseProducts("# empty")) == 0);
    Check(ParseProducts("1\t" + std::string(255, 'A')).status == Status::Ready);
    Check(ParseProducts(std::string(255, '1') + "\tA").status == Status::Ready);
    const std::string invalid[] = {"1 Title",
                                   "\tTitle",
                                   "1\t",
                                   "1\tA\tB",
                                   "1\tA\rB",
                                   "1\t" + std::string(256, 'A'),
                                   std::string(256, '1') + "\tA",
                                   std::string("1\tA\0B", 5),
                                   std::string(1024 * 1024 + 1, '#')};
    for (const auto &text : invalid)
    {
        products = ParseProducts("1\tValid first row\n" + text);
        Check(products.status == Status::Invalid && Count(products) == 0);
    }
    // Titles and source IDs remain opaque; the application retains the original
    // String::FGetLw conversion (including legacy base/sign rules).
    products = ParseProducts("+1\tCaf\xe9/CAFE");
    Check(products.status == Status::Ready && Count(products) == 1 &&
          Title(mm_stock_product_snapshot_at(products.rows.get(), 0)) == T("Caf\xe9/CAFE"));
    Check(ValidRoot({}, false));
    Check(ValidRoot(T("/content with spaces"), false));
    Check(!ValidRoot(T("relative"), false));
    Check(!ValidRoot(T("C:\\Kids"), false));
    Check(ValidRoot(T("C:\\Kids"), true));
    Check(ValidRoot(T("C:/Kids"), true));
    Check(ValidRoot(T("\\\\server\\share"), true));
    Check(!ValidRoot(T("C:Kids"), true));
    Check(!ValidRoot(T("\\Kids"), true));
    Check(!ValidRoot(T("/Kids"), true));
    Check(ValidRoot(T(("/" + std::string(254, 'a')).c_str()), false));
    Check(!ValidRoot(T(("/" + std::string(255, 'a')).c_str()), false));
    Check(!ValidRoot(Text{Char('/'), Char(0), Char('x')}, false));
    return true;
}
#ifdef _WIN32
#ifdef UNICODE
using NativeChar = wchar_t;
#else
using NativeChar = char;
#endif
static const NativeChar *N(const Text &text)
{
    return reinterpret_cast<const NativeChar *>(text.c_str());
}
static bool Platform()
{
    const auto keyBytes = "Software\\3DMMForever\\Tests\\Content-" + std::to_string(GetCurrentProcessId()) + "-" +
                          std::to_string(GetTickCount64());
    const auto key = T(keyBytes.c_str());
    struct Fixture
    {
        Text path;
        HKEY handle = nullptr;
        bool owned = false;
        ~Fixture()
        {
            if (handle)
                RegCloseKey(handle);
            if (owned)
                RegDeleteKeyEx(HKEY_CURRENT_USER, N(path), KEY_WOW64_32KEY, 0);
        }
    } fixture{key};
    DWORD disposition = 0;
    Check(RegCreateKeyEx(HKEY_CURRENT_USER, N(key), 0, nullptr, 0, KEY_ALL_ACCESS | KEY_WOW64_32KEY, nullptr,
                         &fixture.handle, &disposition) == ERROR_SUCCESS);
    fixture.owned = disposition == REG_CREATED_NEW_KEY;
    Check(fixture.owned);
    MMStockProductSnapshot *rows = nullptr;
    int error = -1;
    Check(mm_native_read_product_registry(key.c_str(), sizeof(Char), 0, &rows, &error) == MM_STOCK_READY &&
          rows && !error && mm_stock_product_snapshot_count(rows) == 0);
    ProductRows snapshot(rows);
    const auto put = [&](const Text &name, const Text &title, DWORD type, bool nul) {
        return RegSetValueEx(fixture.handle, N(name), 0, type, reinterpret_cast<const BYTE *>(title.c_str()),
                             static_cast<DWORD>((title.length() + (nul ? 1 : 0)) * sizeof(Char))) == ERROR_SUCCESS;
    };
    Check(put(T("1"), T("Base/B"), REG_SZ, true));
    Check(put(T("not a source ID"), T("Invalid ID kept for Studio to filter"), REG_SZ, true));
    Check(put(T("000002"), T("Longer title after short or invalid ID/SECOND"), REG_SZ, true));
    Check(put(T("3"), T("Unterminated/U"), REG_SZ, false));
    Check(put(T("4"), Text(255, Char('X')), REG_SZ, true));
    Check(put(T("5"), Text(256, Char('X')), REG_SZ, true));
    Check(put(Text(256, Char('6')), T("Oversized name"), REG_SZ, true));
    Check(put(T("7"), T("Not a string"), REG_BINARY, true));
    Check(put(T("8"), T("Still returned after bad values"), REG_SZ, true));
    Check(mm_native_read_product_registry(key.c_str(), sizeof(Char), 0, &rows, &error) == MM_STOCK_READY &&
          !error && mm_stock_product_snapshot_count(rows) == 6);
    snapshot.reset(rows);
    bool base = false, second = false, unterminated = false, maximum = false, last = false;
    for (std::size_t i = 0; i < mm_stock_product_snapshot_count(rows); ++i)
    {
        const auto *row = mm_stock_product_snapshot_at(rows, i);
        const auto id = Id(row);
        if (id == T("1"))
            base = Title(row) == T("Base/B");
        if (id == T("000002"))
            second = Title(row) == T("Longer title after short or invalid ID/SECOND");
        if (id == T("3"))
            unterminated = Title(row) == T("Unterminated/U") &&
                           static_cast<const Char *>(row->title)[row->title_length] == 0;
        if (id == T("4"))
            maximum = Title(row) == Text(255, Char('X'));
        if (id == T("8"))
            last = Title(row) == T("Still returned after bad values");
    }
    Check(base && second && unterminated && maximum && last);
    Check(mm_native_read_product_registry((key + T("\\missing")).c_str(), sizeof(Char), 0, &rows, &error) ==
          MM_STOCK_ERROR && error == ERROR_FILE_NOT_FOUND && rows == snapshot.get());
    Check(mm_native_read_product_registry(nullptr, sizeof(Char), 0, &rows, &error) == MM_STOCK_INVALID &&
          !error && rows == snapshot.get());
    Check(mm_native_read_product_registry(key.c_str(), 3, 0, &rows, &error) == MM_STOCK_INVALID &&
          !error && rows == snapshot.get());

    const wchar_t wideTitle[] = L"\u6f22/Custom";
    Check(RegSetValueExW(fixture.handle, L"9", 0, REG_SZ, reinterpret_cast<const BYTE *>(wideTitle),
                        sizeof(wideTitle)) == ERROR_SUCCESS);
    const std::wstring wideKey(keyBytes.begin(), keyBytes.end());
    Check(mm_native_read_product_registry(wideKey.c_str(), sizeof(wchar_t), 0, &rows, nullptr) == MM_STOCK_READY &&
          mm_stock_product_snapshot_count(rows) == 7);
    snapshot.reset(rows);
    bool wideRetained = false;
    for (std::size_t i = 0; i < mm_stock_product_snapshot_count(rows); ++i)
    {
        const auto *row = mm_stock_product_snapshot_at(rows, i);
        if (row->unit == sizeof(wchar_t) && row->id_length == 1 && *static_cast<const wchar_t *>(row->id) == L'9')
            wideRetained = row->title_length == sizeof(wideTitle) / sizeof(*wideTitle) - 1 &&
                           !std::memcmp(row->title, wideTitle, sizeof(wideTitle));
    }
    Check(wideRetained);
    Check(mm_native_read_product_registry(keyBytes.c_str(), sizeof(char), 0, &rows, &error) == MM_STOCK_READY &&
          !error && mm_stock_product_snapshot_count(rows) == 7 && mm_stock_product_snapshot_at(rows, 0)->unit == 1);
    snapshot.reset(rows);
    return true;
}
static bool Environment()
{
    const auto name = L"THREEDMM_CONTENT_ROOT";
    SetLastError(ERROR_SUCCESS);
    const DWORD savedLength = GetEnvironmentVariableW(name, nullptr, 0);
    const bool present = savedLength || GetLastError() != ERROR_ENVVAR_NOT_FOUND;
    std::wstring saved(savedLength, L'\0');
    if (savedLength)
        GetEnvironmentVariableW(name, &saved[0], savedLength);
    struct Restore
    {
        const wchar_t *name, *value;
        ~Restore()
        {
            SetEnvironmentVariableW(name, value);
        }
    } restore{name, present ? saved.c_str() : nullptr};
    Check(SetEnvironmentVariableW(name, nullptr));
    Check(ConfiguredRootIs(0));
    Check(SetEnvironmentVariableW(name, L""));
    Check(ConfiguredRootIs(0));
    Check(SetEnvironmentVariableW(name, L"C:\\Content with spaces"));
    Check(ConfiguredRootIs(1, T("C:\\Content with spaces")));
    const auto bounded = std::wstring(L"C:\\") + std::wstring(MM_STOCK_CONTENT_ROOT_LIMIT - 3, L'a');
    Check(SetEnvironmentVariableW(name, bounded.c_str()));
    Check(ConfiguredRootIs(1, T("C:\\") + Text(MM_STOCK_CONTENT_ROOT_LIMIT - 3, Char('a'))));
    Check(SetEnvironmentVariableW(name, (bounded + L'a').c_str()));
    Check(ConfiguredRootIs(-1));

    const wchar_t wideRoot[] = L"C:\\\u6f22";
    wchar_t path[MM_STOCK_CONTENT_ROOT_LIMIT + 1]{};
    std::size_t length = 0;
    int error = -1;
    Check(SetEnvironmentVariableW(name, wideRoot));
    Check(mm_native_configured_content_root(path, sizeof(path) / sizeof(*path), sizeof(wchar_t), &length, &error) ==
          MM_STOCK_READY && !error && length == 4 && !std::memcmp(path, wideRoot, sizeof(wideRoot)));
    Check(mm_native_configured_content_root(path, length, sizeof(wchar_t), &length, &error) == MM_STOCK_INVALID &&
          !error && length == 4 && !std::memcmp(path, wideRoot, sizeof(wideRoot)));
    Check(SetEnvironmentVariableW(name, L"relative"));
    Check(ConfiguredRootIs(-1));
    Check(mm_native_configured_content_root(path, sizeof(path) / sizeof(*path), sizeof(wchar_t), &length, &error) ==
          MM_STOCK_INVALID && !error && length == 4 && !std::memcmp(path, wideRoot, sizeof(wideRoot)));
    return true;
}
#else
static bool Platform()
{
    char directory[] = "/tmp/3dmm-content-XXXXXX";
    Check(mkdtemp(directory) != nullptr);
    const std::string root(directory), path = root + "/products.tsv", linked = root + "/linked.tsv";
    struct Cleanup
    {
        const std::string &root, &path, &linked;
        ~Cleanup()
        {
            unlink(path.c_str());
            unlink(linked.c_str());
            rmdir(path.c_str());
            rmdir(root.c_str());
        }
    } cleanup{root, path, linked};
    auto products = ReadProducts(root.c_str());
    Check(products.status == Status::Ready && Count(products) == 0);
    const auto write = [&](const std::string &text) {
        FILE *file = std::fopen(path.c_str(), "wb");
        if (!file)
            return false;
        const bool ok = std::fwrite(text.data(), 1, text.length(), file) == text.length();
        return std::fclose(file) == 0 && ok;
    };
    Check(write("1\t3D Movie Maker/3DMovie\n2\tExpansion/EXP\n"));
    products = ReadProducts(root.c_str());
    Check(products.status == Status::Ready && Count(products) == 2);
    const auto *expansion = mm_stock_product_snapshot_at(products.rows.get(), 1);
    Check(Id(expansion) == "2" && Title(expansion) == "Expansion/EXP");
    Check(ReadProducts(path.c_str()).status == Status::Invalid);
    const auto nested = ReadProducts((path + "/child").c_str());
    Check(nested.status == Status::Error && nested.error == ENOTDIR);
    Check(std::rename(path.c_str(), linked.c_str()) == 0 && symlink("linked.tsv", path.c_str()) == 0);
    products = ReadProducts((root + "/").c_str());
    Check(products.status == Status::Ready && Count(products) == 2);
    Check(unlink(path.c_str()) == 0 && unlink(linked.c_str()) == 0);
    Check(write("1\tValid\n2 malformed"));
    products = ReadProducts(root.c_str());
    Check(products.status == Status::Invalid && Count(products) == 0);
    const std::string last = "\n11\tFinal/F";
    const auto bounded = std::string(MM_STOCK_PRODUCTS_TSV_LIMIT - last.size(), '#') + last;
    Check(write(bounded));
    products = ReadProducts(root.c_str());
    Check(products.status == Status::Ready && Count(products) == 1 &&
          Title(mm_stock_product_snapshot_at(products.rows.get(), 0)) == "Final/F");
    Check(write(bounded + '\n'));
    Check(ReadProducts(root.c_str()).status == Status::Invalid);
    Check(unlink(path.c_str()) == 0 && mkdir(path.c_str(), 0700) == 0);
    Check(ReadProducts(root.c_str()).status == Status::Invalid);
    Check(rmdir(path.c_str()) == 0 && mkfifo(path.c_str(), 0600) == 0);
    Check(ReadProducts(root.c_str()).status == Status::Invalid); // Must not block waiting for a writer.
    Check(unlink(path.c_str()) == 0);
    Check(symlink("products.tsv", path.c_str()) == 0);
    const auto loop = ReadProducts(root.c_str());
    Check(loop.status == Status::Error && loop.error == ELOOP);
    Check(unlink(path.c_str()) == 0);
    const auto absent = ReadProducts((root + "/absent").c_str());
    Check(absent.status == Status::Error && absent.error == ENOENT);
    Check(ReadProducts(nullptr).status == Status::Invalid);
    Check(ReadProducts("relative").status == Status::Invalid);
    return true;
}
static bool Environment()
{
    const char *previous = std::getenv("THREEDMM_CONTENT_ROOT");
    const std::string saved = previous ? previous : "";
    struct Restore
    {
        bool set;
        const std::string &saved;
        ~Restore()
        {
            if (set)
                setenv("THREEDMM_CONTENT_ROOT", saved.c_str(), 1);
            else
                unsetenv("THREEDMM_CONTENT_ROOT");
        }
    } restore{previous != nullptr, saved};
    Check(unsetenv("THREEDMM_CONTENT_ROOT") == 0);
    Check(ConfiguredRootIs(0));
    Check(setenv("THREEDMM_CONTENT_ROOT", "", 1) == 0);
    Check(ConfiguredRootIs(0));
    Check(setenv("THREEDMM_CONTENT_ROOT", "/content with spaces", 1) == 0);
    Check(ConfiguredRootIs(1, "/content with spaces"));
    Check(setenv("THREEDMM_CONTENT_ROOT", "relative", 1) == 0);
    Check(ConfiguredRootIs(-1));
    const std::string bounded = "/" + std::string(MM_STOCK_CONTENT_ROOT_LIMIT - 1, 'a');
    Check(setenv("THREEDMM_CONTENT_ROOT", bounded.c_str(), 1) == 0);
    Check(ConfiguredRootIs(1, bounded));
    Check(setenv("THREEDMM_CONTENT_ROOT", (bounded + 'a').c_str(), 1) == 0);
    Check(ConfiguredRootIs(-1));

    const char nativeRoot[] = "/content-\xe9";
    char path[MM_STOCK_CONTENT_ROOT_LIMIT + 1]{};
    std::size_t length = 0;
    int error = -1;
    Check(setenv("THREEDMM_CONTENT_ROOT", nativeRoot, 1) == 0);
    Check(mm_native_configured_content_root(path, sizeof(path), 1, &length, &error) == MM_STOCK_READY &&
          !error && length == sizeof(nativeRoot) - 1 && !std::memcmp(path, nativeRoot, sizeof(nativeRoot)));
    Check(mm_native_configured_content_root(path, length, 1, &length, &error) == MM_STOCK_INVALID &&
          !error && length == sizeof(nativeRoot) - 1 && !std::memcmp(path, nativeRoot, sizeof(nativeRoot)));
    return true;
}
#endif
static bool MissingContentMessages()
{
    MissingContent content{"Expansions", "EXPANSIONS", "C:/content/Microsoft Kids", 5, true, 0x424b4744, 0x40003};
    const auto message = MissingContentText(content);
    Check(PackName(content) == "Frankie's 3dmm Expansion Pack 1");
    Check(message.find("C:/content/Microsoft Kids/EXPANSIONS") != std::string::npos);
    Check(message.find("BKGD:00040003") != std::string::npos && message.find("ID 5") != std::string::npos);
    content.sourceId = 918; // Pack names must not depend on installation-specific IDs.
    Check(PackName(content) == "Frankie's 3dmm Expansion Pack 1");
    content.folder = "DORAEMON";
    Check(PackName(content) == "Doraemon Expansion");
    content.folder = "N3DMMExp";
    Check(PackName(content) == "Nickelodeon Expansion");
    content.folder = "3DMovie";
    Check(PackName(content) == "3D Movie Maker");
    content.folder = "EXPANSIONS";
    content.assetNumber = 0xdeadbeef;
    Check(PackName(content) == "Expansions (legacy add-ons)");
    content.source = "My custom pack";
    content.folder = "CUSTOM";
    content.hasAsset = false;
    Check(PackName(content) == "My custom pack");
    Check(MissingContentText(content).find("Asset:") == std::string::npos);
    return true;
}
int main()
{
    if (!Policy() || !Platform() || !Environment() || !ISOContentRoot() || !MissingContentMessages())
        return 1;
    std::puts("Studio content checks passed");
    return 0;
}
