// Edge case tests for the string, info string, byte swap, parser and orientation helpers of q_shared.cpp.
#include <universal/q_shared.h>
#include <universal/com_shared.h>
#include <universal/com_math.h>
#include <universal/com_math_anglevectors.h>
#include <qcommon/common.h>
#include <qcommon/cmd.h>
#include <qcommon/msg_mp.h>
#include <qcommon/threads.h>
#include <physics/physpreset_load_obj.h>
#include <EffectsCore/fx_load_obj.h>
#include <gfx_d3d/r_material.h>
#include <gfx_d3d/r_model.h>
#include <clientscript/cscr_stringlist.h>

#include <climits>
#include <cmath>
#include <csetjmp>
#include <csignal>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

// Size of a big info string buffer.
#define BIG_INFO_STRING_TEST 0x4000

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

// Number of assertion handler calls.
static int g_asserts;
// Number of Com_Error calls.
static int g_errors;
// Number of Com_Printf and Com_PrintError calls.
static int g_prints;
// Jump target of Com_Error while a test expects an error.
static jmp_buf *g_errorJump;
// Thread values stored by Sys_SetValue.
static void *g_threadValues[8];
// Thread kind the stub thread queries report.
static int g_threadKind;
// Whether the stub registration calls return null.
static bool g_registerFails;

const dvar_t *dedicated;
const dvar_s *useFastFile;
const dvar_s *sys_smp_allowed;
CmdArgs g_cmd_args[2];

// Value the assertion handler returns.
static bool g_assertResult = true;
// Number of debug traps raised after refused assertions.
static volatile sig_atomic_t g_traps;

// Counts the assertion and returns the configured result.
bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    ++g_asserts;
    return g_assertResult;
}

// Counts a debug trap and resumes after it.
static void CountTrap(int)
{
    ++g_traps;
}

// Counts the error and jumps back to the test when one waits for it.
void Com_Error(errorParm_t, const char *, ...)
{
    ++g_errors;
    if (g_errorJump)
        longjmp(*g_errorJump, 1);
}

// Counts the print.
void Com_Printf(int, const char *, ...)
{
    ++g_prints;
}

// Counts the print.
void Com_PrintError(int, const char *, ...)
{
    ++g_prints;
}

// Returns the stored thread value.
void *Sys_GetValue(int index)
{
    return g_threadValues[index];
}

// Stores a thread value.
void Sys_SetValue(int index, void *data)
{
    g_threadValues[index] = data;
}

// Returns whether the stub thread kind is the main thread.
bool Sys_IsMainThread()
{
    return g_threadKind == 0;
}

// Returns whether the stub thread kind is the server thread.
bool Sys_IsServerThread()
{
    return g_threadKind == 2;
}

// Returns whether the stub thread kind is the render thread.
bool Sys_IsRenderThread()
{
    return g_threadKind == 1;
}

// Returns a fake effect handle derived from name.
const FxEffectDef *FX_Register(char *name)
{
    return g_registerFails ? nullptr : reinterpret_cast<const FxEffectDef *>(0x1000 + std::strlen(name));
}

// Returns a fake material handle derived from name.
Material *Material_RegisterHandle(char *name, int)
{
    return reinterpret_cast<Material *>(0x2000 + std::strlen(name));
}

// Returns a fake model handle or null when registration fails.
XModel *R_RegisterModel(char *name)
{
    return g_registerFails ? nullptr : reinterpret_cast<XModel *>(0x3000 + std::strlen(name));
}

// Returns a fake preset handle derived from name.
PhysPreset *PhysPreset_Register(const char *name)
{
    return reinterpret_cast<PhysPreset *>(0x4000 + std::strlen(name));
}

// Returns a fake string index derived from str.
unsigned int SL_GetLowercaseString(const char *str, unsigned int, scriptInstance_t)
{
    return 0x50 + static_cast<unsigned int>(std::strlen(str));
}

// Runs body and returns whether it called Com_Error.
template <typename Body>
static bool RaisesError(Body body)
{
    jmp_buf jump;
    jmp_buf *previous = g_errorJump;
    g_errorJump = &jump;
    const int before = g_errors;
    if (!setjmp(jump))
        body();
    g_errorJump = previous;
    return g_errors != before;
}

// Checks character classes and colour indexes over every byte value.
static void TestCharacterClasses()
{
    for (int c = -300; c < 300; ++c)
    {
        const bool lower = c >= 'a' && c <= 'z';
        const bool upper = c >= 'A' && c <= 'Z';
        const bool digit = c >= '0' && c <= '9';
        CHECK(I_islower(c) == lower);
        CHECK(I_isupper(c) == upper);
        CHECK(I_isalpha(c) == (lower || upper));
        CHECK(I_isdigit(c) == digit);
        CHECK(I_isalnum(c) == (lower || upper || digit));
        CHECK(I_isforfilename(c) == (lower || upper || digit || c == '_' || c == '-'));
        CHECK(I_iscsym(c) == (lower || upper || digit || c == '_'));
    }
    for (int c = 0; c < 256; ++c)
    {
        const unsigned char expected = c >= '0' && c <= '@' ? static_cast<unsigned char>(c - '0') : 7;
        CHECK(ColorIndex(static_cast<unsigned char>(c)) == expected);
        CHECK(I_CleanChar(static_cast<unsigned char>(c)) == (c == 146 ? 39 : c));
    }
}

// Checks path splitting and extension helpers.
static void TestPaths()
{
    CHECK(!std::strcmp(Com_GetFilenameSubString(""), ""));
    CHECK(!std::strcmp(Com_GetFilenameSubString("file.txt"), "file.txt"));
    CHECK(!std::strcmp(Com_GetFilenameSubString("a/b\\c.txt"), "c.txt"));
    CHECK(!std::strcmp(Com_GetFilenameSubString("dir/"), ""));
    CHECK(!std::strcmp(Com_GetExtensionSubString(""), ""));
    CHECK(!std::strcmp(Com_GetExtensionSubString("file"), ""));
    CHECK(!std::strcmp(Com_GetExtensionSubString("file.tar.gz"), ".gz"));
    CHECK(!std::strcmp(Com_GetExtensionSubString("dir.d/file"), ""));
    CHECK(!std::strcmp(Com_GetExtensionSubString("dir.d\\file"), ""));
    CHECK(!std::strcmp(Com_GetExtensionSubString(".hidden"), ".hidden"));
    CHECK(!std::strcmp(Com_GetExtensionSubString("trailing."), "."));
    char out[64];
    Com_StripExtension(const_cast<char *>("maps/mp/test.gsc"), out);
    CHECK(!std::strcmp(out, "maps/mp/test"));
    Com_StripExtension(const_cast<char *>("noext"), out);
    CHECK(!std::strcmp(out, "noext"));
    Com_StripExtension(const_cast<char *>(""), out);
    CHECK(!std::strcmp(out, ""));
    char path[256];
    std::strcpy(path, "autoexec");
    Com_DefaultExtension(path, sizeof(path), ".cfg");
    CHECK(!std::strcmp(path, "autoexec.cfg"));
    Com_DefaultExtension(path, sizeof(path), ".cfg");
    CHECK(!std::strcmp(path, "autoexec.cfg"));
    std::strcpy(path, "dir.d/name");
    Com_DefaultExtension(path, sizeof(path), ".cfg");
    CHECK(!std::strcmp(path, "dir.d/name.cfg"));
    std::strcpy(path, "dir.d\\name");
    Com_DefaultExtension(path, sizeof(path), ".cfg");
    CHECK(!std::strcmp(path, "dir.d\\name.cfg"));
    std::strcpy(path, ".cfg");
    Com_DefaultExtension(path, sizeof(path), ".x");
    CHECK(!std::strcmp(path, ".cfg"));
    path[0] = 0;
    Com_DefaultExtension(path, sizeof(path), ".cfg");
    CHECK(!std::strcmp(path, ".cfg"));
    std::string longName(100, 'n');
    std::strcpy(path, longName.c_str());
    Com_DefaultExtension(path, sizeof(path), ".cfg");
    CHECK(path == longName + ".cfg");
    std::strcpy(path, "abcdef");
    Com_DefaultExtension(path, 9, ".cfg");
    CHECK(!std::strcmp(path, "abcdef.c"));
    std::strcpy(path, "abcdef");
    Com_DefaultExtension(path, 7, ".cfg");
    CHECK(!std::strcmp(path, "abcdef"));
    CHECK(Com_IsLegacyXModelName("xmodel/foo") && Com_IsLegacyXModelName("XMODEL\\foo"));
    CHECK(!Com_IsLegacyXModelName("xmodelfoo") && !Com_IsLegacyXModelName("xmodel") && !Com_IsLegacyXModelName(""));
}

// Checks byte order helpers at their limits.
static void TestByteOrder()
{
    CHECK(LittleLong64(0x0123456789ABCDEFull) == 0x0123456789ABCDEFull);
    CHECK(LittleLong64(0) == 0 && LittleLong64(~0ull) == ~0ull);
    CHECK(Long64NoSwap(42) == 42);
    CHECK(ShortSwap(0x1234) == 0x3412);
    CHECK(ShortSwap(static_cast<__int16>(0xFF00)) == 0x00FF);
    CHECK(ShortNoSwap(-5) == -5);
    CHECK(LongSwap(0x12345678) == 0x78563412);
    CHECK(LongSwap(static_cast<int>(0x80000001u)) == 0x01000080);
    CHECK(Long64Swap(0x0123456789ABCDEFull) == 0xEFCDAB8967452301ull);
    CHECK(Long64Swap(Long64Swap(0xFEDCBA9876543210ull)) == 0xFEDCBA9876543210ull);
    float one = 1.0f;
    int bits;
    std::memcpy(&bits, &one, 4);
    CHECK(FloatReadNoSwap(bits) == 1.0);
    CHECK(FloatReadSwap(LongSwap(bits)) == 1.0);
    FloatWriteSwap_union swapped = FloatWriteSwap(-2.5f);
    float negative = -2.5f;
    unsigned char raw[4];
    std::memcpy(raw, &negative, 4);
    CHECK(swapped.b[0] == raw[3] && swapped.b[1] == raw[2] && swapped.b[2] == raw[1] && swapped.b[3] == raw[0]);
    Swap_Init();
    Swap_InitBigEndian();
    CHECK(I_atoi64("9223372036854775807") == LLONG_MAX);
    CHECK(I_atoi64("-9223372036854775808") == LLONG_MIN);
    CHECK(I_atoi64("") == 0 && I_atoi64("12abc") == 12);
}

// Checks copying, comparing and searching strings at their boundaries.
static void TestCompare()
{
    char buffer[8];
    std::memset(buffer, 'x', sizeof(buffer));
    I_strncpyz(buffer, "abc", sizeof(buffer));
    CHECK(!std::strcmp(buffer, "abc"));
    I_strncpyz(buffer, "abcdefghijk", sizeof(buffer));
    CHECK(!std::strcmp(buffer, "abcdefg"));
    I_strncpyz(buffer, "abcdefg", sizeof(buffer));
    CHECK(!std::strcmp(buffer, "abcdefg"));
    I_strncpyz(buffer, "z", 1);
    CHECK(buffer[0] == 0);
    I_strncpyz(buffer, "", sizeof(buffer));
    CHECK(buffer[0] == 0);
    const int asserts = g_asserts;
    I_strncpyz(buffer, nullptr, sizeof(buffer));
    CHECK(buffer[0] == 0 && g_asserts == asserts + 1);
    I_strncpyz(nullptr, "abc", 4);
    CHECK(g_asserts == asserts + 2);

    CHECK(I_strnicmp("Hello", "hELLO", 5) == 0);
    CHECK(I_strnicmp("abc", "abd", 3) < 0 && I_strnicmp("abd", "abc", 3) > 0);
    CHECK(I_strnicmp("abc", "abd", 2) == 0 && I_strnicmp("abc", "xyz", 0) == 0);
    CHECK(I_strnicmp("abc", "ab", 5) > 0 && I_strnicmp("ab", "abc", 5) < 0);
    CHECK(I_strnicmp("", "", 5) == 0);
    CHECK(I_strnicmp("[", "a", 1) < 0 && I_strnicmp("A", "[", 1) > 0);
    CHECK(I_strnicmp("\xE9", "a", 1) > 0);
    CHECK(I_strnicmp(nullptr, "a", 1) == 1 && I_strnicmp("a", nullptr, 1) == -1 && I_strnicmp(nullptr, nullptr, 1) == 0);
    CHECK(I_strncmp("abc", "abc", 10) == 0 && I_strncmp("abc", "ABC", 3) > 0 && I_strncmp("ABC", "abc", 3) < 0);
    CHECK(I_strncmp("abc", "abd", 2) == 0 && I_strncmp("ab", "abc", 3) < 0 && I_strncmp("x", "y", 0) == 0);
    CHECK(I_strncmp(nullptr, "a", 1) == 1 && I_strncmp("a", nullptr, 1) == -1 && I_strncmp(nullptr, nullptr, 1) == 0);
    CHECK(I_stricmp("MiXeD", "mixed") == 0 && I_stricmp("a", "b") < 0);
    CHECK(I_strcmp("same", "same") == 0 && I_strcmp("a", "B") > 0);

    const char *hay = "The Quick Brown Fox";
    CHECK(I_stristr(hay, "quick") == hay + 4);
    CHECK(I_stristr(hay, "") == hay);
    CHECK(I_stristr(hay, "FOX") == hay + 16);
    CHECK(I_stristr(hay, "foxes") == nullptr);
    CHECK(I_stristr("", "a") == nullptr && I_stristr("", "") == nullptr);
    CHECK(I_stristr("aaab", "aab") != nullptr);
    CHECK(I_stristr("\xC9\xE9", "\xE9") != nullptr);
    CHECK(I_stristr(nullptr, "a") == nullptr && I_stristr("a", nullptr) == nullptr);

    CHECK(I_stricmpwild("*", "anything") == 0 && I_stricmpwild("*", "") == 0);
    CHECK(I_stricmpwild("*_DW", "weapon_dw") == 0 && I_stricmpwild("*_DW", "weapon") != 0);
    CHECK(I_stricmpwild("a?c", "ABC") == 0 && I_stricmpwild("a?c", "ac") != 0);
    CHECK(I_stricmpwild("a??", "a") != 0 && I_stricmpwild("?", "") != 0);
    CHECK(I_stricmpwild("a*b*c", "aXXbYYc") == 0 && I_stricmpwild("a*b*c", "aXXbYY") != 0);
    CHECK(I_stricmpwild("", "") == 0 && I_stricmpwild("", "a") < 0 && I_stricmpwild("a", "") > 0);
    CHECK(I_stricmpwild("abc", "abd") < 0 && I_stricmpwild("abd", "abc") > 0);
    CHECK(I_stricmpwild("*x", "") != 0 && I_stricmpwild("**", "q") == 0);
    CHECK(I_stricmpwild("\xE9*", "\xE9z") == 0);
}

// Checks case conversion, concatenation and colour code handling.
static void TestTransform()
{
    char text[32];
    std::strcpy(text, "Hello World 123_\xE9");
    CHECK(I_strlwr(text) == text && !std::strcmp(text, "hello world 123_\xE9"));
    CHECK(I_strupr(text) == text && !std::strcmp(text, "HELLO WORLD 123_\xE9"));
    text[0] = 0;
    CHECK(!std::strcmp(I_strlwr(text), "") && !std::strcmp(I_strupr(text), ""));

    char dest[16] = "abc";
    I_strncat(dest, sizeof(dest), "def");
    CHECK(!std::strcmp(dest, "abcdef"));
    I_strncat(dest, sizeof(dest), "0123456789");
    CHECK(!std::strcmp(dest, "abcdef012345678"));
    I_strncat(dest, sizeof(dest), "more");
    CHECK(!std::strcmp(dest, "abcdef012345678"));
    I_strncat(dest, sizeof(dest), "");
    CHECK(std::strlen(dest) == 15);
    char overflowed[8] = "abcdefg";
    CHECK(RaisesError([&] { I_strncat(overflowed, 4, "x"); }));

    CHECK(I_DrawStrlen("") == 0);
    CHECK(I_DrawStrlen("plain") == 5);
    CHECK(I_DrawStrlen("^1red^7white") == 8);
    CHECK(I_DrawStrlen("^^1") == 1);
    CHECK(I_DrawStrlen("^") == 1 && I_DrawStrlen("^a") == 2 && I_DrawStrlen("^@x") == 1 && I_DrawStrlen("^Ax") == 3);
    std::strcpy(text, "^1A^^22\x01\x7F" "B ");
    CHECK(!std::strcmp(I_CleanStr(text), "AB "));
    std::strcpy(text, "^^11x");
    CHECK(!std::strcmp(I_CleanStr(text), "x"));
    text[0] = 0;
    CHECK(!std::strcmp(I_CleanStr(text), ""));
    std::strcpy(text, "\xE9\x1F");
    CHECK(!std::strcmp(I_CleanStr(text), ""));
}

// Checks formatting into bounded buffers.
static void TestFormatting()
{
    char buffer[8];
    CHECK(Com_sprintf(buffer, sizeof(buffer), "%d", 42) == 2 && !std::strcmp(buffer, "42"));
    CHECK(Com_sprintf(buffer, sizeof(buffer), "%s", "0123456789") == 10 && !std::strcmp(buffer, "0123456"));
    buffer[0] = 'q';
    CHECK(Com_sprintf(buffer, 0, "%s", "abc") == 0 && buffer[0] == 'q');
    CHECK(Com_sprintf(buffer, 1, "%s", "abc") == 3 && buffer[0] == 0);

    char out[10];
    int pos = 0;
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "abc") == 3 && pos == 3 && !std::strcmp(out, "abc"));
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "defg") == 4 && pos == 7 && !std::strcmp(out, "abcdefg"));
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "hijk") == 4 && pos == 9 && !std::strcmp(out, "abcdefghi"));
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "z") == -1 && pos == 9);
    pos = 0;
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "0123456789") == 10 && pos == 9 && std::strlen(out) == 9);
    pos = 2;
    out[0] = out[1] = 'a';
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "") == 0 && pos == 2);
    pos = 3;
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "1234567") == 7 && pos == 9);
    pos = -1;
    CHECK(Com_sprintfPos(out, sizeof(out), &pos, "%s", "a") == -1 && pos == -1);
    pos = 0;
    CHECK(Com_sprintfPos(out, 1, &pos, "%s", "a") == -1 && pos == 0);

    char digits[12];
    CHECK(!std::strcmp(I_itoa(0, digits, 12), "0"));
    CHECK(!std::strcmp(I_itoa(7, digits, 12), "7"));
    CHECK(!std::strcmp(I_itoa(-7, digits, 12), "-7"));
    CHECK(!std::strcmp(I_itoa(1234567890, digits, 12), "1234567890"));
    CHECK(!std::strcmp(I_itoa(INT_MAX, digits, 12), "2147483647"));
    CHECK(!std::strcmp(I_itoa(INT_MIN, digits, 12), "-2147483648"));
    const int asserts = g_asserts;
    CHECK(!std::strcmp(I_itoa(55, digits, 11), "0") && g_asserts == asserts + 1);

    char reversed[] = "abcde";
    strreverse(reversed, reversed + 4);
    CHECK(!std::strcmp(reversed, "edcba"));
    strreverse(reversed, reversed);
    strreverse(reversed + 3, reversed);
    CHECK(!std::strcmp(reversed, "edcba"));
}

// Checks the rotating va buffers and the pointer keeping test.
static void TestVa()
{
    Com_InitThreadData(0);
    CHECK(g_threadValues[4] == g_cmd_args);
    Com_InitThreadData(1);
    CHECK(g_threadValues[4] == &g_cmd_args[1]);
    Com_InitThreadData(0);
    char *first = va("%d", 1);
    char *second = va("%s", "two");
    char *third = va("x");
    char *fourth = va("y");
    char *fifth = va("z");
    CHECK(!std::strcmp(first, "z") && first == fifth && !std::strcmp(second, "two"));
    CHECK(first != second && second != third && third != fourth);
    CHECK(!CanKeepStringPointer(first) && !CanKeepStringPointer(second));
    CHECK(!CanKeepStringPointer(third) && !CanKeepStringPointer(fourth));
    CHECK(!CanKeepStringPointer(fourth + 1023));
    CHECK(CanKeepStringPointer(fourth + 1024));
    CHECK(CanKeepStringPointer(first - 1));
    char local[4];
    CHECK(CanKeepStringPointer(local));
    std::string exact(1023, 'e');
    CHECK(!RaisesError([&] { va("%s", exact.c_str()); }));
    std::string over(1024, 'o');
    CHECK(RaisesError([&] { va("%s", over.c_str()); }));
}

// Checks reading, listing, removing and setting info string pairs.
static void TestInfo()
{
    char info[1024];
    std::strcpy(info, "\\name\\player\\rate\\25000\\empty\\");
    CHECK(!std::strcmp(Info_ValueForKey(info, "name"), "player"));
    CHECK(!std::strcmp(Info_ValueForKey(info, "NAME"), "player"));
    CHECK(!std::strcmp(Info_ValueForKey(info, "rate"), "25000"));
    CHECK(!std::strcmp(Info_ValueForKey(info, "empty"), ""));
    CHECK(!std::strcmp(Info_ValueForKey(info, "missing"), ""));
    CHECK(!std::strcmp(Info_ValueForKey(nullptr, "name"), ""));
    CHECK(!std::strcmp(Info_ValueForKey(info, static_cast<const char *>(nullptr)), ""));
    CHECK(!std::strcmp(Info_ValueForKey(const_cast<char *>("name\\x"), "name"), "x"));
    CHECK(!std::strcmp(Info_ValueForKey(const_cast<char *>("\\lonely"), "lonely"), ""));
    CHECK(!std::strcmp(Info_ValueForKey(const_cast<char *>(""), "a"), ""));
    char *a = Info_ValueForKey(info, "name");
    char *b = Info_ValueForKey(info, "rate");
    CHECK(a != b && !std::strcmp(a, "player") && !std::strcmp(b, "25000"));
    g_threadKind = 2;
    CHECK(!std::strcmp(Info_ValueForKey(info, "rate"), "25000"));
    g_threadKind = 1;
    CHECK(!std::strcmp(Info_ValueForKey(info, "rate"), "25000"));
    g_threadKind = 3;
    const int asserts = g_asserts;
    CHECK(!std::strcmp(Info_ValueForKey(info, "rate"), "25000") && g_asserts == asserts + 1);
    g_threadKind = 0;
    std::string longKey = "\\" + std::string(0x2000, 'k') + "\\v";
    CHECK(RaisesError([&] { Info_ValueForKey(const_cast<char *>(longKey.c_str()), "k"); }));
    std::string longValue = "\\k\\" + std::string(0x2000, 'v');
    CHECK(RaisesError([&] { Info_ValueForKey(const_cast<char *>(longValue.c_str()), "k"); }));

    const char *head = "\\a\\1\\b\\2";
    char key[32];
    char value[32];
    Info_NextPair(&head, key, value);
    CHECK(!std::strcmp(key, "a") && !std::strcmp(value, "1"));
    Info_NextPair(&head, key, value);
    CHECK(!std::strcmp(key, "b") && !std::strcmp(value, "2") && *head == 0);
    Info_NextPair(&head, key, value);
    CHECK(key[0] == 0 && value[0] == 0 && *head == 0);
    head = "nokey";
    Info_NextPair(&head, key, value);
    CHECK(!std::strcmp(key, "nokey") && value[0] == 0 && *head == 0);

    std::strcpy(info, "\\a\\1\\b\\2\\c\\3");
    Info_RemoveKey(info, const_cast<char *>("b"));
    CHECK(!std::strcmp(info, "\\a\\1\\c\\3"));
    Info_RemoveKey(info, const_cast<char *>("c"));
    CHECK(!std::strcmp(info, "\\a\\1"));
    Info_RemoveKey(info, const_cast<char *>("A"));
    CHECK(!std::strcmp(info, "\\a\\1"));
    Info_RemoveKey(info, const_cast<char *>("a\\"));
    CHECK(!std::strcmp(info, "\\a\\1"));
    Info_RemoveKey(info, const_cast<char *>(""));
    Info_RemoveKey(info, const_cast<char *>("zz"));
    CHECK(!std::strcmp(info, "\\a\\1"));
    Info_RemoveKey(info, const_cast<char *>("a"));
    CHECK(!std::strcmp(info, ""));
    Info_RemoveKey(info, const_cast<char *>("a"));
    CHECK(!std::strcmp(info, ""));
    std::strcpy(info, "\\ab\\1\\a\\2");
    Info_RemoveKey(info, const_cast<char *>("a"));
    CHECK(!std::strcmp(info, "\\ab\\1"));
    std::strcpy(info, "\\a\\1\\a\\2");
    Info_RemoveKey(info, const_cast<char *>("a"));
    CHECK(!std::strcmp(info, "\\a\\2"));
    std::strcpy(info, "\\dangling");
    Info_RemoveKey(info, const_cast<char *>("dangling"));
    CHECK(!std::strcmp(info, "\\dangling"));
    std::string oversize(1024, 'o');
    CHECK(RaisesError([&] { Info_RemoveKey(const_cast<char *>(oversize.c_str()), const_cast<char *>("o")); }));

    static char big[BIG_INFO_STRING_TEST + 1];
    std::string bigKey(9000, 'k');
    std::string bigInfo = "\\" + bigKey + "\\v\\x\\y";
    std::strcpy(big, bigInfo.c_str());
    Info_RemoveKey_Big(big, const_cast<char *>(bigKey.c_str()));
    CHECK(!std::strcmp(big, "\\x\\y"));
    Info_RemoveKey_Big(big, const_cast<char *>("x\\"));
    Info_RemoveKey_Big(big, const_cast<char *>("missing"));
    CHECK(!std::strcmp(big, "\\x\\y"));
    std::string bigOversize(BIG_INFO_STRING_TEST, 'o');
    CHECK(RaisesError([&] { Info_RemoveKey_Big(const_cast<char *>(bigOversize.c_str()), const_cast<char *>("o")); }));

    CHECK(Info_Validate(const_cast<char *>("\\a\\b")) && Info_Validate(const_cast<char *>("")));
    CHECK(!Info_Validate(const_cast<char *>("a\"b")) && !Info_Validate(const_cast<char *>("a;b")));

    info[0] = 0;
    Info_SetValueForKey(info, "name", "play\\er;\"x");
    CHECK(!std::strcmp(info, "\\name\\playerx"));
    Info_SetValueForKey(info, "name", "other");
    CHECK(!std::strcmp(info, "\\name\\other"));
    Info_SetValueForKey(info, "name", "\\;\"");
    CHECK(!std::strcmp(info, ""));
    const int prints = g_prints;
    Info_SetValueForKey(info, "bad\\key", "v");
    Info_SetValueForKey(info, "bad;key", "v");
    Info_SetValueForKey(info, "bad\"key", "v");
    CHECK(!std::strcmp(info, "") && g_prints == prints + 3);
    std::string filler(1018, 'f');
    Info_SetValueForKey(info, "k", filler.c_str());
    CHECK(std::strlen(info) == 1021);
    Info_SetValueForKey(info, "z", "1");
    CHECK(std::strlen(info) == 1021 && g_prints == prints + 4);
    info[0] = 0;
    std::string exact(1020, 'e');
    Info_SetValueForKey(info, "k", exact.c_str());
    CHECK(std::strlen(info) == 1023);
    info[0] = 0;
    std::string oneTooMany(1021, 'e');
    Info_SetValueForKey(info, "k", oneTooMany.c_str());
    CHECK(info[0] == 0);
    std::string tooLong(2000, 'l');
    Info_SetValueForKey(info, "k", tooLong.c_str());
    CHECK(info[0] == 0);
    std::string oversizeInfo(1024, 'x');
    char oversized[1100];
    std::strcpy(oversized, oversizeInfo.c_str());
    Info_SetValueForKey(oversized, "k", "v");
    CHECK(std::strlen(oversized) == 1024);

    big[0] = 0;
    Info_SetValueForKey_Big(big, const_cast<char *>("key"), "va\\l;u\"e");
    CHECK(!std::strcmp(big, "\\key\\value"));
    Info_SetValueForKey_Big(big, const_cast<char *>("key"), "");
    CHECK(!std::strcmp(big, ""));
    Info_SetValueForKey_Big(big, const_cast<char *>("b\\k"), "v");
    Info_SetValueForKey_Big(big, const_cast<char *>("b;k"), "v");
    Info_SetValueForKey_Big(big, const_cast<char *>("b\"k"), "v");
    CHECK(!std::strcmp(big, ""));
    std::string bigExact(BIG_INFO_STRING_TEST - 4, 'e');
    Info_SetValueForKey_Big(big, const_cast<char *>("k"), bigExact.c_str());
    CHECK(std::strlen(big) == BIG_INFO_STRING_TEST - 1);
    big[0] = 0;
    std::string bigOver(BIG_INFO_STRING_TEST - 3, 'e');
    Info_SetValueForKey_Big(big, const_cast<char *>("k"), bigOver.c_str());
    CHECK(big[0] == 0);
    std::string half(8000, 'h');
    Info_SetValueForKey_Big(big, const_cast<char *>("a"), half.c_str());
    Info_SetValueForKey_Big(big, const_cast<char *>("b"), half.c_str());
    Info_SetValueForKey_Big(big, const_cast<char *>("c"), half.c_str());
    CHECK(std::strlen(big) == 2 * 8003);
    std::strcpy(big, bigOversize.c_str());
    Info_SetValueForKey_Big(big, const_cast<char *>("k"), "v");
    CHECK(std::strlen(big) == BIG_INFO_STRING_TEST);
}

// Test structure filled by the config string parser.
struct ParsedFields
{
    // Field written by the custom string copy.
    char custom[16];
    // Field of field type 1.
    char text1024[1024];
    // Field of field type 2.
    char text64[64];
    // Field of field type 3.
    char text256[256];
    // Integer field.
    int integer;
    // Byte boolean field.
    unsigned char byteBool;
    // Integer boolean field.
    int intBool;
    // Float field.
    float number;
    // Milliseconds field.
    int milliseconds;
    // Effect field.
    const void *fx;
    // Model field.
    const void *model;
    // Material field.
    const void *material;
    // Second material field.
    const void *material2;
    // Physics preset field.
    const void *preset;
    // Script string field.
    unsigned short scriptString;
    // Field handled by the special parser.
    int special;
};

// Copies value into the custom field.
static void ParseCustom(unsigned char *field, const char *value)
{
    std::snprintf(reinterpret_cast<char *>(field), 16, "<%s>", value);
}

// Stores the field type in the special field and fails for type 17.
static int ParseSpecial(unsigned char *base, const char *value, const int type, const int offset)
{
    *reinterpret_cast<int *>(base + offset) = type * 1000 + std::atoi(value);
    return type != 17;
}

// Takes the right value of a merge conflict when its key is mergeable.
static int MergeSpecial(const char *name, char **values, char *, int)
{
    if (std::strcmp(name, "integer"))
        return 0;
    values[0] = values[2];
    return 1;
}

// Builds the field table of ParsedFields.
static void FieldTable(cspField_t *fields)
{
    const cspField_t table[] = {
        { "custom", offsetof(ParsedFields, custom), 0 },
        { "text1024", offsetof(ParsedFields, text1024), 1 },
        { "text64", offsetof(ParsedFields, text64), 2 },
        { "text256", offsetof(ParsedFields, text256), 3 },
        { "integer", offsetof(ParsedFields, integer), 4 },
        { "byteBool", offsetof(ParsedFields, byteBool), 5 },
        { "intBool", offsetof(ParsedFields, intBool), 6 },
        { "number", offsetof(ParsedFields, number), 7 },
        { "milliseconds", offsetof(ParsedFields, milliseconds), 8 },
        { "fx", offsetof(ParsedFields, fx), 9 },
        { "model", offsetof(ParsedFields, model), 10 },
        { "material", offsetof(ParsedFields, material), 11 },
        { "material2", offsetof(ParsedFields, material2), 12 },
        { "preset", offsetof(ParsedFields, preset), 13 },
        { "scriptString", offsetof(ParsedFields, scriptString), 14 },
        { "special", offsetof(ParsedFields, special), 16 },
    };
    std::memcpy(fields, table, sizeof(table));
}

// Checks every field type of the config string parser and the merge rules.
static void TestParser()
{
    cspField_t fields[16];
    FieldTable(fields);
    static ParsedFields parsed;
    std::memset(&parsed, 0, sizeof(parsed));
    std::string text64(100, 's');
    std::string buffer = "\\custom\\abc\\text1024\\long\\text64\\" + text64 + "\\text256\\mid\\integer\\-12\\byteBool\\3"
        "\\intBool\\0\\number\\2.5\\milliseconds\\1.25\\fx\\fxname\\model\\m\\material\\mat\\material2\\mt"
        "\\preset\\pre\\scriptString\\ss\\special\\7";
    CHECK(ParseConfigStringToStruct(reinterpret_cast<unsigned char *>(&parsed), fields, 16,
                                    const_cast<char *>(buffer.c_str()), 18, ParseSpecial, ParseCustom));
    CHECK(!std::strcmp(parsed.custom, "<abc>") && !std::strcmp(parsed.text1024, "long"));
    CHECK(std::strlen(parsed.text64) == 63 && !std::strcmp(parsed.text256, "mid"));
    CHECK(parsed.integer == -12 && parsed.byteBool == 1 && parsed.intBool == 0);
    CHECK(parsed.number == 2.5f && parsed.milliseconds == 1250);
    CHECK(parsed.fx == reinterpret_cast<const void *>(0x1000 + 6));
    CHECK(parsed.model == reinterpret_cast<const void *>(0x3000 + 1));
    CHECK(parsed.material == reinterpret_cast<const void *>(0x2000 + 3));
    CHECK(parsed.material2 == reinterpret_cast<const void *>(0x2000 + 2));
    CHECK(parsed.preset == reinterpret_cast<const void *>(0x4000 + 3));
    CHECK(parsed.scriptString == 0x52 && parsed.special == 16007);

    g_registerFails = true;
    CHECK(!ParseConfigStringToStruct(reinterpret_cast<unsigned char *>(&parsed), fields, 16,
                                     const_cast<char *>("\\model\\broken"), 18, ParseSpecial, ParseCustom));
    g_registerFails = false;
    CHECK(ParseConfigStringToStruct(reinterpret_cast<unsigned char *>(&parsed), fields, 0,
                                    const_cast<char *>("\\integer\\5"), 18, ParseSpecial, ParseCustom));
    CHECK(parsed.integer == -12);

    cspField_t odd[3] = { { "special", offsetof(ParsedFields, special), 17 }, { "neg", 0, -3 }, { "gap", 0, 15 } };
    CHECK(!KeyValueToField(reinterpret_cast<unsigned char *>(&parsed), &odd[0], const_cast<char *>("1"), 18,
                           ParseSpecial, ParseCustom));
    int asserts = g_asserts;
    CHECK(KeyValueToField(reinterpret_cast<unsigned char *>(&parsed), &odd[1], const_cast<char *>("1"), 18,
                          ParseSpecial, ParseCustom) && g_asserts == asserts + 1);
    CHECK(RaisesError([&] {
        KeyValueToField(reinterpret_cast<unsigned char *>(&parsed), &odd[2], const_cast<char *>("1"), 0, ParseSpecial,
                        ParseCustom);
    }));
    CHECK(RaisesError([&] {
        KeyValueToField(reinterpret_cast<unsigned char *>(&parsed), &odd[0], const_cast<char *>("1"), 17, ParseSpecial,
                        ParseCustom);
    }));
    asserts = g_asserts;
    CHECK(!KeyValueToField(reinterpret_cast<unsigned char *>(&parsed), &odd[0], const_cast<char *>("1"), 18, nullptr,
                           ParseCustom));
    CHECK(g_asserts >= asserts + 1);

    ParsedFields merged;
    std::memset(&merged, 0, sizeof(merged));
    static char mergedInfo[BIG_INFO_STRING_TEST];
    mergedInfo[0] = 0;
    const char *sources[3] = { "base", "left", "right" };
    const char *buffers[3] = {
        "\\text64\\same\\integer\\1\\number\\1\\custom\\b\\text256\\x",
        "\\text64\\same\\integer\\2\\number\\1\\custom\\l\\text256\\y",
        "\\text64\\same\\integer\\3\\number\\4\\custom\\b\\text256\\z",
    };
    cspField_t mergeFields[5] = {
        fields[2],
        fields[4],
        fields[7],
        fields[0],
        fields[3],
    };
    const int prints = g_prints;
    CHECK(!ParseConfigStringToStructMerged(reinterpret_cast<unsigned char *>(&merged), mergeFields, 5, "asset", buffers,
                                           sources, mergedInfo, 18, ParseSpecial, ParseCustom, MergeSpecial));
    CHECK(!std::strcmp(merged.text64, "same") && merged.integer == 3 && merged.number == 4.0f);
    CHECK(!std::strcmp(merged.custom, "<l>") && !std::strcmp(merged.text256, "x") && g_prints == prints + 1);
    CHECK(!std::strcmp(Info_ValueForKey(mergedInfo, "integer"), "3") && !std::strcmp(Info_ValueForKey(mergedInfo, "custom"), "l"));
    mergedInfo[0] = 0;
    CHECK(ParseConfigStringToStructMerged(reinterpret_cast<unsigned char *>(&merged), mergeFields, 4, "asset", buffers,
                                          sources, mergedInfo, 18, ParseSpecial, ParseCustom, MergeSpecial));
    CHECK(!ParseConfigStringToStructMerged(reinterpret_cast<unsigned char *>(&merged), mergeFields, 2, "asset", buffers,
                                           sources, mergedInfo, 18, ParseSpecial, ParseCustom, nullptr));
    const char *emptyBuffers[3] = { "", "", "" };
    CHECK(ParseConfigStringToStructMerged(reinterpret_cast<unsigned char *>(&merged), mergeFields, 5, "asset",
                                          emptyBuffers, sources, mergedInfo, 18, ParseSpecial, ParseCustom, MergeSpecial));
    const char *brokenModel[3] = { "", "\\model\\m", "" };
    cspField_t modelField = fields[10];
    g_registerFails = true;
    CHECK(!ParseConfigStringToStructMerged(reinterpret_cast<unsigned char *>(&merged), &modelField, 1, "asset",
                                           brokenModel, sources, mergedInfo, 18, ParseSpecial, ParseCustom, MergeSpecial));
    g_registerFails = false;
}

// Returns whether a and b differ by at most epsilon.
static bool Near(float a, float b, float epsilon = 1e-5f)
{
    return std::fabs(a - b) <= epsilon;
}

// Checks lean math and orientation transforms.
static void TestOrientation()
{
    CHECK(GetLeanFraction(0.0f) == 0.0 && GetLeanFraction(1.0f) == 1.0 && GetLeanFraction(-1.0f) == -1.0);
    CHECK(Near(static_cast<float>(GetLeanFraction(0.5f)), 0.75f) && Near(static_cast<float>(GetLeanFraction(-0.5f)), -0.75f));
    CHECK(UnGetLeanFraction(0.0f) == 0.0 && UnGetLeanFraction(1.0f) == 1.0);
    CHECK(Near(static_cast<float>(UnGetLeanFraction(static_cast<float>(GetLeanFraction(0.3f)))), 0.3f));
    int asserts = g_asserts;
    UnGetLeanFraction(-0.5f);
    UnGetLeanFraction(1.5f);
    CHECK(g_asserts == asserts + 2);

    float position[3] = { 1.0f, 2.0f, 3.0f };
    AddLeanToPosition(position, 0.0f, 0.0f, 10.0f, 16.0f);
    CHECK(position[0] == 1.0f && position[1] == 2.0f && position[2] == 3.0f);
    AddLeanToPosition(position, 0.0f, 1.0f, 0.0f, 16.0f);
    CHECK(Near(position[0], 1.0f) && Near(position[1], 2.0f - 16.0f) && Near(position[2], 3.0f));
    float other[3] = { 0.0f, 0.0f, 0.0f };
    AddLeanToPosition(other, 90.0f, -1.0f, 0.0f, 10.0f);
    CHECK(Near(other[0], -10.0f, 1e-4f) && Near(other[1], 0.0f, 1e-4f));

    orientation_t turn = {};
    turn.origin[0] = 10.0f;
    turn.origin[1] = 20.0f;
    turn.origin[2] = 30.0f;
    turn.axis[0][1] = 1.0f;
    turn.axis[1][0] = -1.0f;
    turn.axis[2][2] = 1.0f;
    const float point[3] = { 1.0f, 2.0f, 3.0f };
    float world[3];
    OrientationPosToWorldPos(&turn, point, world);
    CHECK(world[0] == 8.0f && world[1] == 21.0f && world[2] == 33.0f);
    OrientationDirToWorldDir(&turn, point, world);
    CHECK(world[0] == -2.0f && world[1] == 1.0f && world[2] == 3.0f);
    asserts = g_asserts;
    float alias[3] = { 1.0f, 2.0f, 3.0f };
    OrientationPosToWorldPos(&turn, alias, alias);
    CHECK(alias[0] == 8.0f && alias[1] == 21.0f && alias[2] == 33.0f);
    float alias2[3] = { 1.0f, 2.0f, 3.0f };
    OrientationDirToWorldDir(&turn, alias2, alias2);
    CHECK(alias2[0] == -2.0f && alias2[1] == 1.0f && alias2[2] == 3.0f);
    CHECK(g_asserts == asserts + 2);

    orientation_t inverse;
    OrientationInvert(&turn, &inverse);
    orientation_t identity;
    OrientationConcatenate(&turn, &inverse, &identity);
    for (int r = 0; r < 3; ++r)
    {
        CHECK(Near(identity.origin[r], 0.0f));
        for (int c = 0; c < 3; ++c)
            CHECK(Near(identity.axis[r][c], r == c ? 1.0f : 0.0f));
    }
    OrientationPosToWorldPos(&turn, point, world);
    float back[3];
    OrientationPosToWorldPos(&inverse, world, back);
    CHECK(Near(back[0], 1.0f) && Near(back[1], 2.0f) && Near(back[2], 3.0f));
    asserts = g_asserts;
    orientation_t expected;
    OrientationConcatenate(&turn, &turn, &expected);
    orientation_t same = turn;
    OrientationConcatenate(&same, &turn, &same);
    orientation_t same2 = turn;
    OrientationConcatenate(&turn, &same2, &same2);
    CHECK(g_asserts == asserts + 2);
    CHECK(!std::memcmp(&same, &expected, sizeof(expected)) && !std::memcmp(&same2, &expected, sizeof(expected)));
    orientation_t selfInverse = turn;
    OrientationInvert(&selfInverse, &selfInverse);
    CHECK(!std::memcmp(&selfInverse, &inverse, sizeof(inverse)));
}

// Checks analog button decoding for single and three bit buttons.
static void TestAnalogButtons()
{
    usercmd_s cmd;
    std::memset(&cmd, 0, sizeof(cmd));
    CHECK(CMD_GetAnalogButtonValue(&cmd, 0) == 0.0);
    cmd.button_bits.setBit(0);
    CHECK(CMD_GetAnalogButtonValue(&cmd, 0) == 1.0);
    CHECK(CMD_GetAnalogButtonValue(&cmd, 19) == 0.0);
    cmd.button_bits.setBit(19);
    CHECK(Near(static_cast<float>(CMD_GetAnalogButtonValue(&cmd, 19)), 1.0f / 7.0f));
    cmd.button_bits.setBit(21);
    CHECK(Near(static_cast<float>(CMD_GetAnalogButtonValue(&cmd, 19)), 5.0f / 7.0f));
    cmd.button_bits.setBit(20);
    CHECK(CMD_GetAnalogButtonValue(&cmd, 19) == 1.0);
}

// Checks that every refused assertion raises a debug trap and that the code then fails safely.
static void TestRefusedAsserts()
{
    std::signal(SIGTRAP, CountTrap);
    g_assertResult = false;
    int traps = g_traps;
    CHECK(!std::strcmp(Com_GetExtensionSubString(nullptr), "") && g_traps == traps + 1);
    char buffer[4] = "abc";
    traps = g_traps;
    I_strncpyz(buffer, nullptr, 0);
    CHECK(g_traps == traps + 2);
    I_strncpyz(nullptr, "x", 4);
    CHECK(g_traps == traps + 3);
    traps = g_traps;
    CHECK(I_strnicmp(nullptr, nullptr, 1) == 0 && I_strncmp(nullptr, nullptr, 1) == 0 && g_traps == traps + 4);
    traps = g_traps;
    CHECK(I_stristr(nullptr, nullptr) == nullptr && g_traps == traps + 2);
    traps = g_traps;
    CHECK(I_stricmp(nullptr, nullptr) == 0 && g_traps == traps + 4);
    traps = g_traps;
    CHECK(I_strcmp(nullptr, nullptr) == 0 && g_traps == traps + 4);
    traps = g_traps;
    CHECK(I_stricmpwild(nullptr, "a") == 1 && I_stricmpwild("a", nullptr) == -1 && g_traps == traps + 2);
    CHECK(I_stricmpwild(nullptr, nullptr) == 0);
    char eight[8] = "ab";
    traps = g_traps;
    I_strncat(eight, 4, "c");
    CHECK(!std::strcmp(eight, "abc") && g_traps == traps + 1);
    char digits[12];
    traps = g_traps;
    CHECK(!std::strcmp(I_itoa(9, digits, 2), "0") && g_traps == traps + 1);
    g_threadKind = 3;
    traps = g_traps;
    CHECK(!std::strcmp(Info_ValueForKey(const_cast<char *>("\\a\\1"), "a"), "1") && g_traps == traps + 1);
    g_threadKind = 0;
    char info[1100] = "";
    traps = g_traps;
    Info_SetValueForKey(info, "k", nullptr);
    CHECK(info[0] == 0 && g_traps == traps + 1);
    Info_SetValueForKey(info, "a\\b", "v");
    Info_SetValueForKey(info, "a;b", "v");
    Info_SetValueForKey(info, "a\"b", "v");
    CHECK(info[0] == 0 && g_traps == traps + 4);
    std::string fill(1018, 'f');
    Info_SetValueForKey(info, "k", fill.c_str());
    Info_SetValueForKey(info, "z", "1");
    CHECK(g_traps == traps + 5);
    std::string tooLong(2000, 'l');
    info[0] = 0;
    Info_SetValueForKey(info, "k", tooLong.c_str());
    CHECK(info[0] == 0 && g_traps == traps + 6);
    std::string oversize(1024, 'o');
    std::strcpy(info, oversize.c_str());
    Info_SetValueForKey(info, "k", "v");
    CHECK(g_traps == traps + 7);
    static char big[0x4001];
    big[0] = 0;
    Info_SetValueForKey_Big(big, const_cast<char *>("k"), nullptr);
    CHECK(big[0] == 0);
    cspField_t negative = { "n", 0, -1 };
    cspField_t special = { "s", 0, 16 };
    unsigned char storage[8] = {};
    traps = g_traps;
    CHECK(KeyValueToField(storage, &negative, const_cast<char *>("1"), 18, nullptr, nullptr) && g_traps == traps + 1);
    CHECK(!KeyValueToField(storage, &special, const_cast<char *>("1"), 18, nullptr, nullptr) && g_traps == traps + 2);
    CHECK(RaisesError([&] { KeyValueToField(storage, &special, const_cast<char *>("1"), 0, nullptr, nullptr); }));
    CHECK(g_traps == traps + 3);
    traps = g_traps;
    UnGetLeanFraction(-1.0f);
    UnGetLeanFraction(2.0f);
    CHECK(g_traps == traps + 2);
    orientation_t orient = {};
    float vec[3] = {};
    traps = g_traps;
    OrientationPosToWorldPos(&orient, vec, vec);
    OrientationDirToWorldDir(&orient, vec, vec);
    OrientationConcatenate(&orient, &orient, &orient);
    CHECK(g_traps == traps + 4);
    g_assertResult = true;

    const int errors = g_errors;
    std::string bigOversize(0x4000, 'o');
    Info_RemoveKey(const_cast<char *>(oversize.c_str()), const_cast<char *>("o"));
    Info_RemoveKey_Big(const_cast<char *>(bigOversize.c_str()), const_cast<char *>("o"));
    CHECK(!KeyValueToField(storage, &special, const_cast<char *>("1"), 0, nullptr, nullptr));
    CHECK(g_errors == errors + 3);
    std::signal(SIGTRAP, SIG_DFL);
}

// Returns the result of Com_Filter on writable copies of filter and name.
static bool Filter(const char *filter, const char *name, bool caseSensitive)
{
    std::string copy(name);
    return Com_Filter(filter, copy.data(), caseSensitive) != 0;
}

// Checks wildcard, set, range and escape matching of the name filters.
static void TestFilters()
{
    CHECK(Filter("", "", true) && Filter("", "anything", true));
    CHECK(Filter("abc", "abc", true) && Filter("abc", "abcdef", true) && !Filter("abc", "ab", true));
    CHECK(!Filter("abc", "ABC", true) && Filter("abc", "ABC", false) && !Filter("abc", "ABD", false));
    CHECK(Filter("*", "", true) && Filter("*", "xyz", true) && Filter("**", "xyz", true));
    CHECK(Filter("*.cfg", "default.cfg", true) && !Filter("*.cfg", "default.txt", true));
    CHECK(Filter("*CFG", "default.cfg", false) && !Filter("*CFG", "default.cfg", true));
    CHECK(Filter("a*c*e", "abcde", true) && !Filter("a*c*e", "abde", true));
    CHECK(Filter("?", "x", true) && !Filter("?", "", true) && Filter("a?c", "abc", true) && !Filter("a?c", "ac", true));
    CHECK(Filter("*?", "x", true) && Filter("*?x", "yx", true));
    CHECK(Filter("[abc]", "b", true) && !Filter("[abc]", "d", true) && !Filter("[abc]", "", true));
    CHECK(Filter("[a-c]x", "bx", true) && !Filter("[a-c]x", "dx", true) && !Filter("[a-c]", "B", true));
    CHECK(Filter("[a-c]", "B", false) && Filter("[ABC]", "b", false) && !Filter("[ABC]", "b", true));
    CHECK(Filter("[a-]", "-", true) && Filter("[a-]", "a", true));
    CHECK(Filter("[]]]", "]", true));
    CHECK(Filter("[!-]]]", "]", true) && Filter("[!-]]]", "A", true) && !Filter("[!-]]]", "b", true));
    CHECK(!Filter("[a-]]]", "]", true) && !Filter("[a-]]]", "b", true));
    CHECK(!Filter("[abc", "a", true) && !Filter("[a-c", "b", true));
    CHECK(Filter("[[", "[", true) && Filter("[[x", "[x", true) && !Filter("[[", "x", true) && !Filter("[[", "", true));
    CHECK(Filter("x[[[ab]", "x[b", true));
    std::string longToken = "*" + std::string(1024, 't');
    CHECK(!Filter(longToken.c_str(), std::string(1024, 't').c_str(), true));
    std::string fitToken = "*" + std::string(1023, 't');
    CHECK(Filter(fitToken.c_str(), std::string(1023, 't').c_str(), true));

    CHECK(Com_FilterPath("maps\\mp\\*", "maps/mp/test", true));
    CHECK(Com_FilterPath("c:*", "c\\dir", true));
    CHECK(Com_FilterPath("a/b", "A:B", false) && !Com_FilterPath("a/b", "A:B", true));
    std::string tooLong(256, 'f');
    CHECK(!Com_FilterPath(tooLong.c_str(), "f", true) && !Com_FilterPath("f", tooLong.c_str(), true));
    std::string fits(255, 'f');
    CHECK(Com_FilterPath(fits.c_str(), fits.c_str(), true));
}

// Checks the string hash against hand computed values and its limits.
static void TestHashKey()
{
    CHECK(Com_HashKey(nullptr, 10) == 0 && Com_HashKey("", 10) == 0 && Com_HashKey("abc", 0) == 0);
    const int raw = 119 * 'a' + 120 * 'b';
    CHECK(Com_HashKey("ab", 10) == ((raw >> 20) ^ raw ^ (raw >> 10)));
    CHECK(Com_HashKey("abc", 2) == Com_HashKey("ab", 10));
    CHECK(Com_HashKey("abc", -1) == 0);
    const int high = 119 * -23;
    CHECK(Com_HashKey("\xE9", 1) == ((high >> 20) ^ high ^ (high >> 10)));
    std::string longText(100000, 'z');
    Com_HashKey(longText.c_str(), INT_MAX);
}

// Checks calendar conversion in universal time and the real time clock.
static void TestTime()
{
    qtime_s qtime;
    std::memset(&qtime, 0x7F, sizeof(qtime));
    Com_GetQTime(0, &qtime, false);
    CHECK(qtime.tm_year == 70 && qtime.tm_mon == 0 && qtime.tm_mday == 1 && qtime.tm_hour == 0);
    CHECK(qtime.tm_min == 0 && qtime.tm_sec == 0 && qtime.tm_wday == 4 && qtime.tm_yday == 0 && qtime.tm_isdst == 0);
    Com_GetQTime(951782400, &qtime, false);
    CHECK(qtime.tm_year == 100 && qtime.tm_mon == 1 && qtime.tm_mday == 29 && qtime.tm_yday == 59);
    Com_GetQTime(4102444799LL, &qtime, false);
    CHECK(qtime.tm_year == 199 && qtime.tm_mon == 11 && qtime.tm_mday == 31 && qtime.tm_hour == 23 && qtime.tm_sec == 59);
    Com_GetQTime(-1, &qtime, false);
    CHECK(qtime.tm_year == 69 && qtime.tm_mon == 11 && qtime.tm_mday == 31 && qtime.tm_sec == 59);
    Com_GetQTime(0, nullptr, false);
    std::memset(&qtime, 0x11, sizeof(qtime));
    Com_GetQTime(LLONG_MAX, &qtime, false);
    CHECK(qtime.tm_sec == 0x11111111);
    Com_GetQTime(86400, &qtime, true);
    CHECK(qtime.tm_year == 70 && qtime.tm_mday >= 1 && qtime.tm_mday <= 2);
    const int now = Com_RealTime(&qtime, false);
    CHECK(now > 1600000000 && qtime.tm_year >= 120);
    CHECK(Com_RealTime(nullptr, true) >= now);
}

// Checks the copy and fill helpers including empty ranges and null pointers.
static void TestMemoryHelpers()
{
    char source[40];
    char dest[40];
    for (int i = 0; i < 40; ++i)
        source[i] = static_cast<char>(i + 1);
    for (size_t count = 0; count <= 40; ++count)
    {
        std::memset(dest, 0, sizeof(dest));
        Com_Memcpy(dest, source, count);
        CHECK(!std::memcmp(dest, source, count) && (count == 40 || dest[count] == 0));
    }
    Com_Memcpy(nullptr, nullptr, 0);
    Com_Memcpy(dest + 1, source, 0);
    Com_Memset(dest, 0xAB, 17);
    CHECK(static_cast<unsigned char>(dest[16]) == 0xAB && dest[17] == 18);
    Com_Memset(nullptr, 0, 0);
    Com_Memset(dest, 0x1FF, 1);
    CHECK(static_cast<unsigned char>(dest[0]) == 0xFF);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestFilters();
    TestHashKey();
    TestTime();
    TestMemoryHelpers();
    TestCharacterClasses();
    TestPaths();
    TestByteOrder();
    TestCompare();
    TestTransform();
    TestFormatting();
    TestVa();
    TestInfo();
    TestParser();
    TestOrientation();
    TestAnalogButtons();
    TestRefusedAsserts();
    if (g_failures)
    {
        std::fprintf(stderr, "q_shared_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: q_shared (%d checks)\n", g_checks);
    return 0;
}
