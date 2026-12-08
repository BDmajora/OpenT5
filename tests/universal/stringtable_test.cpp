// Edge case tests for string table lookups, hash ordering, checksums and asset retrieval.
#include <universal/com_stringtable.h>
#include <universal/com_stringtable_obj.h>
#include <database/database.h>
#include <qcommon/common.h>

#include <climits>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Number of failed checks.
static int g_failures;
// Number of checks run.
static int g_checks;

#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            ++g_failures;                                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                            \
    } while (0)

extern StringTable *s_sortTable;

// Number of Com_PrintError calls.
static int g_printErrors;
// Value the assertion handler returns.
static bool g_assertResult = true;
// Number of debug traps raised after refused assertions.
static volatile sig_atomic_t g_traps;
// Hash mode where zero spreads values over the full range and one collides on length.
static int g_hashMode;
// Table returned by the stub asset lookups.
static StringTable *g_assetTable;
// Name of the last fast file asset requested.
static std::string g_fastFileName;

// Counts the print.
void Com_PrintError(int, const char *, ...)
{
    ++g_printErrors;
}

// Returns the configured result.
bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    return g_assertResult;
}

// Counts a debug trap and resumes after it.
static void CountTrap(int)
{
    ++g_traps;
}

// Returns a case insensitive hash that spreads over the full range or collides on length.
int Com_HashString(const char *text, int)
{
    if (!text)
        return 0;
    if (g_hashMode == 1)
        return static_cast<int>(std::strlen(text));
    unsigned int hash = 2166136261u;
    for (const char *c = text; *c; ++c)
        hash = (hash ^ static_cast<unsigned char>(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 16777619u;
    return static_cast<int>(hash);
}

// Compares two strings ignoring case.
int I_stricmp(const char *a, const char *b)
{
    return strcasecmp(a, b);
}

// Returns the stub table for any fast file name.
XAssetHeader DB_FindXAssetHeader(XAssetType, char *name, bool, int)
{
    g_fastFileName = name;
    XAssetHeader header;
    header.stringTable = g_assetTable;
    return header;
}

// Returns the stub table as the cached loose file data.
void *Hunk_FindDataForFile(int, const char *)
{
    return g_assetTable;
}

// Blocks handed out by the stub allocators.
static std::vector<void *> g_blocks;
// Text returned by the stub raw file loader or null for a missing file.
static const char *g_rawText;
// Number of raw files loaded and not yet unloaded.
static int g_openFiles;
// Number of Com_Error calls.
static int g_errors;
// Number of Com_PrintWarning calls.
static int g_warnings;
// Table stored by the stub file data cache.
static void *g_cachedData;

// Returns zeroed memory that lives until the end of the test.
unsigned char *Hunk_Alloc(unsigned int size, const char *, int)
{
    void *block = std::calloc(1, size ? size : 1);
    g_blocks.push_back(block);
    return static_cast<unsigned char *>(block);
}

// Returns a copy of the configured raw text or null.
char *Com_LoadRawTextFile(const char *)
{
    if (!g_rawText)
        return nullptr;
    ++g_openFiles;
    return strdup(g_rawText);
}

// Frees a raw text copy.
void Com_UnloadRawTextFile(char *buffer)
{
    --g_openFiles;
    std::free(buffer);
}

// Returns a copy of text that lives until the end of the test.
const char *String_Alloc(const char *text)
{
    char *copy = strdup(text);
    g_blocks.push_back(copy);
    return copy;
}

// Returns a localized text for known references and null otherwise.
const char *SE_GetString_LoadObj(const char *reference)
{
    if (!std::strcmp(reference, "MISSING"))
        return nullptr;
    static std::string text;
    text = "loc:" + std::string(reference);
    return text.c_str();
}

// Stores the table in the stub file data cache.
char *Hunk_SetDataForFile(int, const char *, void *data, void *(*)(int))
{
    g_cachedData = data;
    return nullptr;
}

// Counts the error.
void Com_Error(errorParm_t, const char *, ...)
{
    ++g_errors;
}

// Counts the warning.
void Com_PrintWarning(int, const char *, ...)
{
    ++g_warnings;
}

// Copies src into dest and terminates it.
void I_strncpyz(char *dest, const char *src, int size)
{
    std::strncpy(dest, src, size);
    dest[size - 1] = 0;
}

// Formats into a static buffer.
char *va(const char *format, ...)
{
    static char buffer[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    return buffer;
}

// Ignores the print.
void Com_Printf(int, const char *, ...)
{
}

// Reports the main thread.
bool Sys_IsMainThread()
{
    return true;
}

// Reports not the database thread.
bool Sys_IsDatabaseThread()
{
    return false;
}

// Reports not the render thread.
bool Sys_IsRenderThread()
{
    return false;
}

// Reports not the server thread.
bool Sys_IsServerThread()
{
    return false;
}

// Fast file mode dvar.
static dvar_s s_useFastFile;
const dvar_s *useFastFile = &s_useFastFile;

// Owns the strings and cells of a test table.
struct OwnedTable
{
    // Cell strings in row major order.
    std::vector<std::string> strings;
    // Cells pointing into strings.
    std::vector<StringTableCell> cells;
    // Hash sorted cell order.
    std::vector<__int16> order;
    // Table viewing the vectors.
    StringTable table;
};

// Builds a table with the given cells sorted the way the loader sorts them.
static void Build(OwnedTable &owned, const char *name, int columns, int rows, const std::vector<const char *> &values)
{
    owned.strings.clear();
    owned.cells.assign(static_cast<size_t>(columns) * rows, StringTableCell{ nullptr, 0 });
    owned.order.resize(owned.cells.size() ? owned.cells.size() : 1);
    owned.strings.reserve(values.size());
    for (size_t i = 0; i < owned.cells.size(); ++i)
    {
        if (i < values.size() && values[i])
        {
            owned.strings.emplace_back(values[i]);
            owned.cells[i].string = owned.strings.back().c_str();
        }
        owned.cells[i].hash = StringTable_HashString(owned.cells[i].string ? owned.cells[i].string : "");
        owned.order[i] = static_cast<__int16>(i);
    }
    owned.table.name = name;
    owned.table.columnCount = columns;
    owned.table.rowCount = rows;
    owned.table.values = owned.cells.data();
    owned.table.cellIndex = owned.order.data();
    s_sortTable = &owned.table;
    std::qsort(owned.order.data(), owned.cells.size(), sizeof(__int16),
               reinterpret_cast<int (*)(const void *, const void *)>(CellCompare));
}

// Checks single and multiple column lookups for hits, misses and invalid columns.
static void TestLookups()
{
    OwnedTable owned;
    Build(owned, "weapons.csv", 3, 4,
          { "id", "name", "damage", "1", "Ray Gun", "1000", "2", "M1911", "20", "3", "ray gun", nullptr });
    const StringTable *table = &owned.table;
    CHECK(StringTable_RowCount(table) == 4 && StringTable_ColumnCount(table) == 3);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "Ray Gun") == 1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "RAY GUN") == 1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "m1911") == 2);
    CHECK(StringTable_LookupRowNumForValue(table, 0, "Ray Gun") == -1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "missing") == -1);
    CHECK(StringTable_LookupRowNumForValue(table, 2, "") == -1);
    int errors = g_printErrors;
    CHECK(StringTable_LookupRowNumForValue(table, 3, "1") == -1 && g_printErrors == errors + 1);
    CHECK(StringTable_LookupRowNumForValue(table, -1, "1") == -1 && g_printErrors == errors + 2);

    CHECK(StringTable_LookupColumnNumForValue(table, 0, "DAMAGE") == 2);
    CHECK(StringTable_LookupColumnNumForValue(table, 1, "1000") == 2);
    CHECK(StringTable_LookupColumnNumForValue(table, 3, "") == -1);
    CHECK(StringTable_LookupColumnNumForValue(table, 1, "nothing") == -1);
    errors = g_printErrors;
    CHECK(StringTable_LookupColumnNumForValue(table, 4, "1") == -1 && g_printErrors == errors + 1);
    CHECK(StringTable_LookupColumnNumForValue(table, -1, "1") == -1 && g_printErrors == errors + 2);

    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 0, "3", -1, nullptr) == 3);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 0, "1", -1, nullptr) == 1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 0, "1", 2, "1000") == 1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 0, "3", 2, "1000") == -1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 2, "1000", -1, nullptr) == 1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 2, "anything", -1, nullptr) == -1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 0, "9", -1, nullptr) == -1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "nope", -7, nullptr, -9, nullptr) == -1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun", 2, nullptr, 0, "1") == 1);
    errors = g_printErrors;
    CHECK(StringTable_LookupRowNumForValue(table, 1, "x", 5, "y", 0, nullptr) == -1 && g_printErrors == errors + 1);
    CHECK(StringTable_LookupRowNumForValue(table, 1, "x", 0, "y", 6, "z") == -1 && g_printErrors == errors + 2);
    CHECK(StringTable_LookupRowNumForValue(table, 7, "x", 0, nullptr, 0, nullptr) == -1 && g_printErrors == errors + 3);
    CHECK(StringTable_LookupRowNumForValue(table, -1, "x", 0, nullptr, 0, nullptr) == -1 && g_printErrors == errors + 4);
    CHECK(StringTable_LookupRowNumForValue(table, 0, "x", -2, "y", 0, nullptr) == -1 && g_printErrors == errors + 5);

    CHECK(!std::strcmp(StringTable_Lookup(table, 1, "m1911", 2), "20"));
    CHECK(!std::strcmp(StringTable_Lookup(table, 1, "missing", 2), ""));
    CHECK(!std::strcmp(StringTable_Lookup(table, 1, "ray gun", 0, "3", 0), "3"));
    CHECK(!std::strcmp(StringTable_Lookup(table, 1, "ray gun", 0, "3", 2), ""));
    errors = g_printErrors;
    CHECK(!std::strcmp(StringTable_Lookup(nullptr, 1, "x", 2), "") && g_printErrors == errors + 1);
    CHECK(!std::strcmp(StringTable_Lookup(nullptr, 1, "x", 0, "y", 2), "") && g_printErrors == errors + 2);

    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 0, 0), "id"));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 3, 2), ""));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, -1, 0), ""));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 0, -1), ""));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 4, 0), ""));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 0, 3), ""));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, INT_MAX, INT_MAX), ""));

    int results[4] = { -1, -1, -1, -1 };
    CHECK(StringTable_Find(table, results, 4, 1, "RAY GUN", 0, nullptr) == 2 && results[0] == 1 && results[1] == 3);
    CHECK(StringTable_Find(table, results, 4, 1, "ray gun", 0, "3") == 1 && results[0] == 3);
    CHECK(StringTable_Find(table, results, 4, 1, "ray gun", 2, "1000") == 1 && results[0] == 1);
    CHECK(StringTable_Find(table, results, 4, 1, "ray gun", 2, "999") == 0);
    CHECK(StringTable_Find(table, results, 4, 1, "nothing", 0, nullptr) == 0);
    errors = g_printErrors;
    CHECK(StringTable_Find(table, results, 1, 1, "ray gun", 0, nullptr) == 1 && g_printErrors == errors + 1);
    CHECK(StringTable_Find(table, nullptr, 0, 1, "ray gun", 0, nullptr) == 0 && g_printErrors == errors + 2);
    CHECK(StringTable_Find(table, results, 4, 3, "x", 0, nullptr) == 0 && g_printErrors == errors + 3);
    CHECK(StringTable_Find(table, results, 4, 0, "x", 4, "y") == 0 && g_printErrors == errors + 4);
    CHECK(StringTable_Find(table, results, 4, -1, "x", 0, nullptr) == 0 && g_printErrors == errors + 5);
    CHECK(StringTable_Find(table, results, 4, 0, "1", -1, nullptr) == 1);

    OwnedTable empty;
    Build(empty, "empty.csv", 0, 0, {});
    CHECK(StringTable_LookupRowNumForValue(&empty.table, 0, "x") == -1);
    CHECK(StringTable_LookupColumnNumForValue(&empty.table, 0, "x") == -1);
    CHECK(StringTable_LookupRowNumForValue(&empty.table, 0, "x", 0, nullptr, 0, nullptr) == -1);
    CHECK(StringTable_Find(&empty.table, results, 4, 0, "x", 0, nullptr) == 0);
    CHECK(StringTable_FirstHashIndex(&empty.table, 5) == 0);
}

// Checks lookups when distinct strings share a hash and when hashes span the full range.
static void TestHashOrder()
{
    g_hashMode = 1;
    OwnedTable owned;
    Build(owned, "collide.csv", 2, 3, { "aa", "bb", "cc", "dd", "ee", "ff" });
    CHECK(StringTable_LookupRowNumForValue(&owned.table, 0, "ee") == 2);
    CHECK(StringTable_LookupRowNumForValue(&owned.table, 1, "dd") == 1);
    CHECK(StringTable_LookupRowNumForValue(&owned.table, 0, "zz") == -1);
    CHECK(StringTable_LookupRowNumForValue(&owned.table, 0, "ee", 1, "ff", -1, nullptr) == 2);
    CHECK(StringTable_LookupRowNumForValue(&owned.table, 1, "zz", 0, nullptr, -1, nullptr) == -1);
    CHECK(StringTable_LookupColumnNumForValue(&owned.table, 1, "dd") == 1);
    CHECK(StringTable_LookupColumnNumForValue(&owned.table, 1, "zz") == -1);
    int results[3];
    CHECK(StringTable_Find(&owned.table, results, 3, 0, "zz", 0, nullptr) == 0);
    CHECK(StringTable_Find(&owned.table, results, 3, 0, "ee", 1, "zz") == 0);
    g_hashMode = 0;

    std::vector<std::string> names;
    std::vector<const char *> cells;
    for (int i = 0; i < 2000; ++i)
        names.push_back("entry_" + std::to_string(i));
    for (const std::string &name : names)
        cells.push_back(name.c_str());
    OwnedTable spread;
    Build(spread, "spread.csv", 1, 2000, cells);
    bool sorted = true;
    for (int i = 1; i < 2000; ++i)
        sorted = sorted && spread.cells[static_cast<unsigned short>(spread.order[i - 1])].hash <=
                               spread.cells[static_cast<unsigned short>(spread.order[i])].hash;
    CHECK(sorted);
    bool found = true;
    for (int i = 0; i < 2000; ++i)
        found = found && StringTable_LookupRowNumForValue(&spread.table, 0, names[i].c_str()) == i;
    CHECK(found);
}

// Checks a table with more cells than a signed sixteen bit index can address.
static void TestLargeTable()
{
    const int rows = 20000;
    std::vector<std::string> names;
    names.reserve(rows * 2);
    std::vector<const char *> cells;
    for (int i = 0; i < rows; ++i)
    {
        names.push_back("key" + std::to_string(i));
        names.push_back("value" + std::to_string(i));
    }
    for (const std::string &name : names)
        cells.push_back(name.c_str());
    OwnedTable owned;
    Build(owned, "large.csv", 2, rows, cells);
    bool found = true;
    for (int i = 0; i < rows; i += 997)
        found = found && StringTable_LookupRowNumForValue(&owned.table, 0, names[i * 2].c_str()) == i;
    CHECK(found);
    CHECK(StringTable_LookupRowNumForValue(&owned.table, 0, "key19999") == 19999);
    CHECK(!std::strcmp(StringTable_Lookup(&owned.table, 0, "key17000", 1), "value17000"));
    CHECK(StringTable_LookupRowNumForValue(&owned.table, 1, "value19999", 0, "key19999", -1, nullptr) == 19999);
}

// Checks checksums over names, cells and missing strings.
static void TestChecksum()
{
    OwnedTable a;
    Build(a, "a.csv", 2, 2, { "1", "2", "3", "4" });
    OwnedTable b;
    Build(b, "a.csv", 2, 2, { "1", "2", "3", "5" });
    OwnedTable c;
    Build(c, "b.csv", 2, 2, { "1", "2", "3", "4" });
    const int base = StringTable_Checksum(&a.table, 0);
    CHECK(base == StringTable_Checksum(&a.table, 0) && base != StringTable_Checksum(&b.table, 0));
    CHECK(base != StringTable_Checksum(&c.table, 0) && base != StringTable_Checksum(&a.table, 7));
    OwnedTable holes;
    Build(holes, "holes.csv", 2, 2, { "1", nullptr, nullptr, "4" });
    OwnedTable shifted;
    Build(shifted, "holes.csv", 2, 2, { "1", "4" });
    CHECK(StringTable_Checksum(&holes.table, 0) == StringTable_Checksum(&shifted.table, 0));
    holes.table.name = nullptr;
    StringTable_Checksum(&holes.table, 3);
    OwnedTable none;
    Build(none, nullptr, 0, 0, {});
    CHECK(StringTable_Checksum(&none.table, 99) == 99);
}

// Checks asset retrieval from fast files and loose files.
static void TestAssets()
{
    OwnedTable owned;
    Build(owned, "asset.csv", 1, 1, { "x" });
    g_assetTable = &owned.table;
    XAssetHeader header{};
    s_useFastFile.current.enabled = true;
    StringTable_GetAsset("mp/table.csv", &header);
    CHECK(header.stringTable == &owned.table && g_fastFileName == "mp/table.csv");
    header.stringTable = nullptr;
    s_useFastFile.current.enabled = false;
    StringTable_GetAsset("mp/table.csv", &header);
    CHECK(header.stringTable == &owned.table);
    g_assetTable = nullptr;
    header.stringTable = &owned.table;
    s_useFastFile.current.enabled = true;
    StringTable_GetAsset_FastFile("missing.csv", &header);
    CHECK(header.stringTable == nullptr);
}

// Loads csv text into a new table through the loose file path.
static StringTable *LoadCsv(const char *text, const char *name = "test.csv")
{
    g_rawText = text;
    g_assetTable = nullptr;
    StringTable *table = nullptr;
    StringTable_GetAsset_LoadObj(name, &table);
    return table;
}

// Checks the csv loader on comments, ragged rows, escapes, localization and limits.
static void TestCsvLoader()
{
    const int warnings = g_warnings;
    StringTable *table = LoadCsv("# comment line\nid,name,cost\n1,Ray Gun,950\n2,\\@escaped\n3,@WEAPON_NAME,\n,skipped,row\n4\n");
    CHECK(table && g_cachedData == table && !std::strcmp(table->name, "test.csv"));
    CHECK(table->columnCount == 3 && table->rowCount == 6 && g_openFiles == 0);
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 2, 1), "@escaped"));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 2, 2), ""));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 3, 1), "loc:WEAPON_NAME"));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 4, 0), "skipped") && !std::strcmp(StringTable_GetColumnValueForRow(table, 4, 1), "row"));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 5, 0), "4") && !std::strcmp(StringTable_GetColumnValueForRow(table, 5, 2), ""));
    CHECK(StringTable_LookupRowNumForValue(table, 1, "ray gun") == 1 && !std::strcmp(StringTable_Lookup(table, 0, "3", 1), "loc:WEAPON_NAME"));
    CHECK(StringTable_LookupRowNumForValue(table, 0, "skipped") == 4 && g_warnings == warnings);
    CHECK(StringTable_LookupRowNumForValue(table, 0, "id") == 0);

    const int errors = g_errors;
    table = LoadCsv("a,@MISSING\n");
    CHECK(table->rowCount == 1 && g_errors == errors + 1 && !std::strcmp(StringTable_GetColumnValueForRow(table, 0, 1), "@MISSING"));
    table = LoadCsv(nullptr);
    CHECK(table->rowCount == 0 && table->columnCount == 0 && g_warnings == warnings + 1);
    CHECK(StringTable_LookupRowNumForValue(table, 0, "x") == -1);
    table = LoadCsv("");
    CHECK(table->rowCount == 0);
    table = LoadCsv("# only comments\n#\n");
    CHECK(table->rowCount == 0);
    table = LoadCsv("single\nvalue\n");
    CHECK(table->columnCount == 1 && table->rowCount == 2 && StringTable_LookupRowNumForValue(table, 0, "VALUE") == 1);
    table = LoadCsv("a,b\nc,d,e,f\n");
    CHECK(table->columnCount == 4 && !std::strcmp(StringTable_GetColumnValueForRow(table, 1, 3), "f"));
    CHECK(!std::strcmp(StringTable_GetColumnValueForRow(table, 0, 3), ""));

    g_rawText = "x";
    StringTable empty{};
    StringTable_ParseFileIntoTable("", &empty);
    CHECK(empty.rowCount == 0 && empty.values == nullptr);

    std::string big;
    for (int i = 0; i < 18000; ++i)
        big += "k" + std::to_string(i) + "\n";
    table = LoadCsv(big.c_str());
    CHECK(table->rowCount == 18000 && g_warnings == warnings + 2);
    CHECK(StringTable_LookupRowNumForValue(table, 0, "k17999") == 17999);
    std::string huge;
    for (int i = 0; i < 70000; ++i)
        huge += "h" + std::to_string(i) + "\n";
    table = LoadCsv(huge.c_str());
    CHECK(table->rowCount == 65536 && g_warnings == warnings + 4);
    CHECK(StringTable_LookupRowNumForValue(table, 0, "h65535") == 65535 && StringTable_LookupRowNumForValue(table, 0, "h65536") == -1);

    OwnedTable cached;
    Build(cached, "cached.csv", 1, 1, { "c" });
    g_assetTable = &cached.table;
    StringTable *found = nullptr;
    StringTable_GetAsset_LoadObj("cached.csv", &found);
    CHECK(found == &cached.table);
    g_assetTable = nullptr;
}

// Checks refused assertions on null tables and invalid sort indexes.
static void TestRefusedAsserts()
{
    std::signal(SIGTRAP, CountTrap);
    g_assertResult = false;
    int traps = g_traps;
    CHECK(StringTable_RowCount(nullptr) == 0 && StringTable_ColumnCount(nullptr) == 0 && g_traps == traps + 2);
    OwnedTable owned;
    Build(owned, "bad.csv", 1, 2, { "a", "b" });
    __int16 tooBig = 1;
    __int16 fine = 0;
    traps = g_traps;
    s_sortTable = nullptr;
    StringTable dummy = owned.table;
    s_sortTable = &dummy;
    dummy.rowCount = 1;
    CellCompare(&tooBig, &fine);
    CellCompare(&fine, &tooBig);
    CHECK(g_traps == traps + 2);
    s_sortTable = nullptr;
    traps = g_traps;
    g_rawText = "a\nb\n";
    s_sortTable = &dummy;
    StringTable target{};
    StringTable_ParseFileIntoTable("assert.csv", &target);
    CHECK(g_traps > traps && target.rowCount == 2);
    s_sortTable = nullptr;
    traps = g_traps;
    CHECK(CellCompare(&fine, &fine) == 0 && g_traps == traps + 1);
    g_rawText = "c\n";
    traps = g_traps;
    StringTable_ParseFileIntoTable("again.csv", &target);
    CHECK(g_traps == traps + 1 && target.rowCount == 1);
    s_sortTable = nullptr;
    g_assertResult = true;
    std::signal(SIGTRAP, SIG_DFL);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestLookups();
    TestHashOrder();
    TestLargeTable();
    TestChecksum();
    TestAssets();
    TestCsvLoader();
    TestRefusedAsserts();
    for (void *block : g_blocks)
        std::free(block);
    if (g_failures)
    {
        std::fprintf(stderr, "stringtable_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: string tables (%d checks)\n", g_checks);
    return 0;
}
