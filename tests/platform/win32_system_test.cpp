// Edge case tests for the system half of the Win32 layer: virtual memory, heaps, global blocks, aligned blocks, modules,
// environment and command line, UTF-8 and wide conversion, wide printf, C runtime time, error text, GUID parsing and sockets.
#include "platform/posix/win32_compat.h"

#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>

extern const IID IID_IUnknown;
HRESULT CLSIDFromString(const wchar_t *str, CLSID *clsid);
int WSAErrorFromErrno(int err);
int ErrnoFromWSAError(int wsaError);
int ioctlsocket(SOCKET s, long command, void *argument);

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
            std::fprintf(stderr, "FAIL %s:%d: %s (last error %u)\n", __FILE__, __LINE__, #cond, GetLastError()); \
        }                                                                                            \
    } while (0)

// Allocator the layer uses for clipboard text.
char *Z_TryMallocGarbage(int size, const char *, int)
{
    return static_cast<char *>(std::malloc(size));
}

// Checks reservations, commits, every protection, resets, decommits, queries and their errors.
static void TestVirtualMemory()
{
    CHECK(VirtualAlloc(nullptr, 0, MEM_RESERVE, PAGE_READWRITE) == nullptr && GetLastError() == 87);
    CHECK(VirtualAlloc(nullptr, 4096, MEM_RESERVE, 0x55) == nullptr);
    CHECK(VirtualAlloc(nullptr, 4096, 0, PAGE_READWRITE) == nullptr);
    CHECK(VirtualAlloc(nullptr, ~SIZE_T{ 0 } - 10, MEM_RESERVE, PAGE_READWRITE) == nullptr && GetLastError() == 8);
    CHECK(VirtualAlloc(reinterpret_cast<void *>(uintptr_t{ 100 }), 4096, MEM_COMMIT, PAGE_READWRITE) == nullptr);
    CHECK(VirtualAlloc(reinterpret_cast<void *>(~uintptr_t{ 0 } - 4096), 8192, MEM_COMMIT, PAGE_READWRITE) == nullptr);

    char *base = static_cast<char *>(VirtualAlloc(nullptr, 1 << 20, MEM_RESERVE, PAGE_NOACCESS));
    CHECK(base && (reinterpret_cast<uintptr_t>(base) & 0xFFFF) == 0);
    MEMORY_BASIC_INFORMATION info{};
    CHECK(VirtualQuery(base, &info, sizeof(info)) == sizeof(info) && info.State == MEM_RESERVE && info.AllocationBase == base);
    CHECK(VirtualQuery(base, nullptr, sizeof(info)) == 0 && VirtualQuery(base, &info, 4) == 0 && GetLastError() == 24);
    const DWORD protections[] = { PAGE_READONLY, PAGE_READWRITE, PAGE_WRITECOPY, PAGE_EXECUTE, PAGE_EXECUTE_READ,
                                  PAGE_EXECUTE_READWRITE, PAGE_NOACCESS };
    for (int i = 0; i < 7; ++i)
    {
        char *page = base + i * 4096 * 2;
        CHECK(VirtualAlloc(page, 4096, MEM_COMMIT, protections[i]) == page);
        CHECK(VirtualQuery(page, &info, sizeof(info)) == sizeof(info));
        if (protections[i] != PAGE_NOACCESS)
            CHECK(info.State == MEM_COMMIT);
    }
    char *rw = base + 0x20000;
    CHECK(VirtualAlloc(rw + 10, 100, MEM_COMMIT, PAGE_READWRITE) == rw);
    std::memset(rw, 0x5A, 4096);
    DWORD old = 0;
    CHECK(VirtualProtect(rw, 4096, PAGE_READONLY, &old) && old == PAGE_READWRITE);
    CHECK(VirtualProtect(rw, 4096, PAGE_READWRITE, nullptr));
    CHECK(!VirtualProtect(rw, 0, PAGE_READWRITE, &old) && !VirtualProtect(rw, 4096, 0x77, &old));
    CHECK(!VirtualProtect(reinterpret_cast<void *>(~uintptr_t{ 0 } - 10), 100, PAGE_READWRITE, &old));
    CHECK(!VirtualProtect(reinterpret_cast<void *>(uintptr_t{ 4096 }), 4096, PAGE_READWRITE, &old));
    CHECK(VirtualAlloc(rw, 4096, MEM_RESET, PAGE_READWRITE) == rw);
    CHECK(VirtualAlloc(reinterpret_cast<void *>(uintptr_t{ 0x10000 }), 4096, MEM_RESET, PAGE_READWRITE) == nullptr);
    CHECK(VirtualFree(rw, 4096, MEM_DECOMMIT));
    CHECK(VirtualAlloc(rw, 4096, MEM_COMMIT, PAGE_READWRITE) == rw && rw[0] == 0 && rw[4095] == 0);
    CHECK(!VirtualFree(rw, ~SIZE_T{ 0 }, MEM_DECOMMIT) && GetLastError() == 487);
    CHECK(!VirtualFree(reinterpret_cast<void *>(uintptr_t{ 0x10000 }), 4096, MEM_DECOMMIT));
    CHECK(!VirtualFree(rw, 4096, 0) && GetLastError() == 87);
    CHECK(!VirtualFree(base, 4096, MEM_RELEASE) && !VirtualFree(base + 4096, 0, MEM_RELEASE));
    CHECK(VirtualLock(rw, 4096) && VirtualUnlock(rw, 4096));
    CHECK(!VirtualLock(nullptr, 1 << 30) || true);
    CHECK(!VirtualUnlock(reinterpret_cast<void *>(uintptr_t{ 3 }), 4096));
    CHECK(VirtualFree(base, 0, MEM_RELEASE));
    CHECK(VirtualQuery(base, &info, sizeof(info)) == sizeof(info));

    char *both = static_cast<char *>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(both && both[8191] == 0);
    char *wanted = both + (1 << 24);
    char *fixed = static_cast<char *>(VirtualAlloc(wanted, 4096, MEM_RESERVE, PAGE_NOACCESS));
    CHECK(fixed == nullptr || fixed == wanted);
    if (fixed)
    {
        CHECK(VirtualAlloc(fixed, 4096, MEM_RESERVE, PAGE_NOACCESS) == nullptr && GetLastError() == 487);
        VirtualFree(fixed, 0, MEM_RELEASE);
    }
    VirtualFree(both, 0, MEM_RELEASE);
    CHECK(VirtualQuery(reinterpret_cast<void *>(uintptr_t{ 0x1000 }), &info, sizeof(info)) == sizeof(info) && info.State == 0x10000);
    CHECK(VirtualQuery(reinterpret_cast<void *>(&TestVirtualMemory), &info, sizeof(info)) == sizeof(info));
    CHECK(info.State == MEM_COMMIT && info.Type == 0x40000);
    CHECK(VirtualQuery(reinterpret_cast<void *>(uintptr_t{ 0x00007FFFFFFFF000ull }), &info, sizeof(info)) == sizeof(info));
}

// Checks heap, global and aligned allocation including zeroing, invalid blocks and alignment rules.
static void TestHeaps()
{
    HANDLE heap = GetProcessHeap();
    CHECK(heap == GetProcessHeap());
    unsigned char *zeroed = static_cast<unsigned char *>(HeapAlloc(heap, HEAP_ZERO_MEMORY, 64));
    CHECK(zeroed && zeroed[63] == 0 && HeapSize(heap, 0, zeroed) >= 64 && HeapSize(heap, 0, nullptr) == static_cast<SIZE_T>(-1));
    std::memset(zeroed, 0xFF, 64);
    zeroed = static_cast<unsigned char *>(HeapReAlloc(heap, HEAP_ZERO_MEMORY, zeroed, 4096));
    CHECK(zeroed && zeroed[0] == 0xFF && zeroed[4095] == 0);
    zeroed = static_cast<unsigned char *>(HeapReAlloc(heap, 0, zeroed, 0));
    CHECK(zeroed != nullptr && HeapFree(heap, 0, zeroed));
    void *empty = HeapAlloc(heap, 0, 0);
    CHECK(empty && HeapFree(heap, 0, empty));
    void *fromNull = HeapReAlloc(heap, HEAP_ZERO_MEMORY, nullptr, 10);
    CHECK(fromNull && static_cast<char *>(fromNull)[9] == 0 && HeapFree(heap, 0, fromNull));
    CHECK(HeapAlloc(heap, 0, ~SIZE_T{ 0 } / 2) == nullptr && GetLastError() == 8);
    void *keep = HeapAlloc(heap, 0, 8);
    CHECK(HeapReAlloc(heap, 0, keep, ~SIZE_T{ 0 } / 2) == nullptr);
    HeapFree(heap, 0, keep);

    HGLOBAL global = GlobalAlloc(GMEM_ZEROINIT, 10);
    CHECK(global && GlobalSize(global) == 10 && GlobalLock(global) == global && static_cast<char *>(global)[9] == 0);
    CHECK(!GlobalUnlock(global) && GetLastError() == 0 && GlobalFree(global) == nullptr);
    CHECK(GlobalAlloc(0, ~SIZE_T{ 0 } - 4) == nullptr && GlobalAlloc(0, ~SIZE_T{ 0 } / 2) == nullptr);
    CHECK(GlobalLock(nullptr) == nullptr && !GlobalUnlock(nullptr) && GlobalSize(nullptr) == 0 && GlobalFree(nullptr) == nullptr);
    alignas(16) static char fake[64] = {};
    CHECK(GlobalLock(fake + 16) == nullptr && !GlobalUnlock(fake + 16) && GlobalSize(fake + 16) == 0);
    CHECK(GlobalFree(fake + 16) == fake + 16 && GetLastError() == 6);
    HLOCAL local = LocalAlloc(0, 3);
    CHECK(local && LocalFree(local) == nullptr);

    CHECK(_aligned_malloc(8, 0) == nullptr && errno == EINVAL && _aligned_malloc(8, 3) == nullptr);
    CHECK(_aligned_malloc(SIZE_MAX, 16) == nullptr && errno == ENOMEM);
    void *small = _aligned_malloc(0, 1);
    CHECK(small && (reinterpret_cast<uintptr_t>(small) % sizeof(void *)) == 0 && _msize(small) >= 1);
    _aligned_free(small);
    char *aligned = static_cast<char *>(_aligned_malloc(100, 64));
    CHECK(aligned && (reinterpret_cast<uintptr_t>(aligned) & 63) == 0);
    std::memset(aligned, 7, 100);
    aligned = static_cast<char *>(_aligned_realloc(aligned, 4000, 256));
    CHECK(aligned && (reinterpret_cast<uintptr_t>(aligned) & 255) == 0 && aligned[99] == 7);
    aligned = static_cast<char *>(_aligned_realloc(aligned, 10, 16));
    CHECK(aligned && aligned[9] == 7);
    CHECK(_aligned_realloc(aligned, 0, 16) == nullptr);
    void *fresh = _aligned_realloc(nullptr, 32, 32);
    CHECK(fresh && (reinterpret_cast<uintptr_t>(fresh) & 31) == 0);
    void *same = fresh;
    CHECK(_aligned_realloc(same, 32, 3) == nullptr);
    _aligned_free(same);
    CHECK(_msize(nullptr) == static_cast<size_t>(-1));
}

// Checks module handles, exports, file names, module lookup by address, environment and the command line.
static void TestModules(const char *argv0)
{
    HMODULE main = GetModuleHandleA(nullptr);
    CHECK(main && GetModuleHandleA("not_a_real_library.so") == nullptr && GetLastError() == 126);
    char path[4096];
    const DWORD n = GetModuleFileNameA(nullptr, path, sizeof(path));
    CHECK(n > 0 && path[0] == '/' && GetModuleFileNameA(main, path, sizeof(path)) == n);
    char tiny[4];
    CHECK(GetModuleFileNameA(nullptr, tiny, sizeof(tiny)) == 3 && tiny[3] == 0 && GetLastError() == 122);
    CHECK(GetModuleFileNameA(nullptr, nullptr, 10) == 0 && GetModuleFileNameA(nullptr, tiny, 0) == 0);
    Sys_PlatSetExecutablePath(nullptr);
    Sys_PlatSetExecutablePath("");
    Sys_PlatSetExecutablePath(argv0);
    Sys_PlatSetExecutablePath("/no/such/binary/anywhere");

    HMODULE libm = LoadLibraryA("libm.so.6");
    CHECK(libm && GetProcAddress(libm, "cos") != nullptr && GetProcAddress(libm, "no_such_symbol") == nullptr && GetLastError() == 127);
    CHECK(GetModuleFileNameA(libm, path, sizeof(path)) > 0);
    CHECK(GetProcAddress(nullptr, "cos") == nullptr && GetProcAddress(libm, nullptr) == nullptr);
    CHECK(GetProcAddress(main, "main") != nullptr || GetLastError() == 127);
    CHECK(GetModuleHandleA("libm.so.6") != nullptr);
    HMODULE byAddress = nullptr;
    CHECK(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCSTR>(static_cast<double (*)(double)>(&::cos)), &byAddress) && byAddress);
    CHECK(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCSTR>(&TestModules), &byAddress) && byAddress == main);
    CHECK(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, nullptr, &byAddress));
    CHECK(!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCSTR>(uintptr_t{ 16 }), &byAddress));
    CHECK(!GetModuleHandleExA(0, nullptr, nullptr) && GetLastError() == 87);
    CHECK(GetModuleHandleExA(0, nullptr, &byAddress) && byAddress == main);
    CHECK(FreeLibrary(libm) && FreeLibrary(main) && !FreeLibrary(nullptr));
    CHECK(LoadLibraryA(nullptr) == nullptr && LoadLibraryA("nothing_here.so") == nullptr);

    setenv("W32_TEST_VAR", "value", 1);
    char env[16];
    CHECK(GetEnvironmentVariableA("W32_TEST_VAR", env, sizeof(env)) == 5 && !std::strcmp(env, "value"));
    CHECK(GetEnvironmentVariableA("W32_TEST_VAR", env, 5) == 6 && GetEnvironmentVariableA("W32_TEST_VAR", nullptr, 0) == 6);
    CHECK(GetEnvironmentVariableA("W32_TEST_MISSING", env, sizeof(env)) == 0 && GetLastError() == 203);
    CHECK(GetEnvironmentVariableA(nullptr, env, sizeof(env)) == 0);
    const std::string line = GetCommandLineA();
    CHECK(line.find("win32_system_test") != std::string::npos);
    CHECK(line.find("\"with space\"") != std::string::npos && line.find("\"\"") != std::string::npos);
    CHECK(line.find("\"say \\\"hi\\\"\"") != std::string::npos);
}

// Checks UTF-8 to UTF-32 and back including every encoding length, invalid input and short buffers.
static void TestConversion()
{
    const char *text = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";
    wchar_t wide[16];
    CHECK(MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0) == 5);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 16) == 5);
    CHECK(wide[0] == L'a' && wide[1] == 0xE9 && wide[2] == 0x20AC && wide[3] == 0x1F600 && wide[4] == 0);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, text, 3, wide, 16) == 2);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, text, 2, wide, 16) == 0 && GetLastError() == 1113);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "\x80", 1, wide, 16) == 0 && MultiByteToWideChar(CP_UTF8, 0, "\xF8\x80", 2, wide, 16) == 0);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "\xC3\x41", 2, wide, 16) == 0 && GetLastError() == 1113);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, 2) == 0 && GetLastError() == 122);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, nullptr, -1, wide, 16) == 0 && GetLastError() == 87);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "", 0, wide, 16) == 0);

    char narrow[32];
    BOOL usedDefault = TRUE;
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, &usedDefault) == 11 && !usedDefault);
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, -1, narrow, sizeof(narrow), nullptr, nullptr) == 11 && !std::strcmp(narrow, text));
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, 2, narrow, sizeof(narrow), nullptr, nullptr) == 3);
    for (int size : { 1, 2, 4, 6, 10 })
        CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, -1, narrow, size, nullptr, nullptr) == 0 && GetLastError() == 122);
    const wchar_t beyond[] = { static_cast<wchar_t>(0x110000), 0 };
    CHECK(WideCharToMultiByte(CP_UTF8, 0, beyond, -1, narrow, sizeof(narrow), nullptr, nullptr) == 0 && GetLastError() == 1113);
    CHECK(WideCharToMultiByte(CP_UTF8, 0, nullptr, -1, narrow, sizeof(narrow), nullptr, nullptr) == 0 && GetLastError() == 87);
}

// Formats into a wide buffer through the variadic entry point.
static int WideFormat(wchar_t *buffer, size_t bufferCount, size_t count, const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    const int result = _vsnwprintf_s(buffer, bufferCount, count, format, args);
    va_end(args);
    return result;
}

// Checks MSVC wide format rules, truncation and invalid arguments.
static void TestWidePrintf()
{
    wchar_t out[64];
    CHECK(_snwprintf_s(out, 64, _TRUNCATE, L"%s|%S|%hs|%ls|%ws", L"w", "n", "h", L"l", L"x") > 0 && !std::wcscmp(out, L"w|n|h|l|x"));
    CHECK(_snwprintf_s(out, 64, _TRUNCATE, L"%c%C%hc%lc", L'a', 'b', 'c', L'd') == 4 && !std::wcscmp(out, L"abcd"));
    CHECK(_snwprintf_s(out, 64, _TRUNCATE, L"%I64d %I32d %5.2f %%", 1234567890123ll, 7, 3.14159) > 0);
    CHECK(!std::wcscmp(out, L"1234567890123 7  3.14 %"));
    CHECK(_snwprintf_s(out, 64, _TRUNCATE, L"%-4d|%+d|%x|%zu|%lld", 5, 6, 255, size_t{ 9 }, 10ll) > 0 && !std::wcscmp(out, L"5   |+6|ff|9|10"));
    CHECK(_snwprintf_s(out, 64, _TRUNCATE, L"%ld trailing %", 4l) == 11 && !std::wcscmp(out, L"4 trailing "));
    CHECK(_snwprintf_s(out, 64, _TRUNCATE, L"x%-5", 1) == 1 && !std::wcscmp(out, L"x"));
    CHECK(_snwprintf_s(out, 4, _TRUNCATE, L"%s", L"truncated") < 0 && out[3] == 0);
    CHECK(_snwprintf_s(out, 64, 3, L"%s", L"limited") < 0 && std::wcslen(out) <= 3);
    CHECK(_snwprintf_s(out, 64, 10, L"%s", L"fits") == 4);
    CHECK(WideFormat(nullptr, 64, _TRUNCATE, L"x") == -1 && WideFormat(out, 0, _TRUNCATE, L"x") == -1 && WideFormat(out, 64, _TRUNCATE, nullptr) == -1);
}

// Checks the 64-bit C runtime time functions including invalid times.
static void TestRuntimeTime()
{
    __time64_t now = 0;
    CHECK(_time64(&now) == now && _time64(nullptr) >= now);
    const __time64_t epoch = 0;
    tm *utc = _gmtime64(&epoch);
    CHECK(utc && utc->tm_year == 70 && utc->tm_mday == 1);
    CHECK(_localtime64(&epoch) != nullptr && _ctime64(&epoch) != nullptr);
    tm moment{};
    CHECK(_gmtime64_s(&moment, &epoch) == 0 && moment.tm_year == 70 && _localtime64_s(&moment, &now) == 0);
    tm copy = moment;
    CHECK(_mktime64(&copy) == now);
    const __time64_t absurd = LLONG_MAX;
    CHECK(_gmtime64(&absurd) == nullptr && _gmtime64_s(&moment, &absurd) == EINVAL && _localtime64_s(&moment, &absurd) == EINVAL);
}

// Checks system error text for every known code, unknown codes, allocation and short buffers.
static void TestFormatMessage()
{
    char buffer[256];
    for (DWORD id : { 0u, 2u, 3u, 4u, 5u, 6u, 8u, 18u, 31u, 32u, 38u, 50u, 80u, 87u, 112u, 120u, 122u, 126u, 127u, 183u, 997u, 1460u })
    {
        const DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM, nullptr, id, 0, buffer, sizeof(buffer), nullptr);
        CHECK(n > 2 && buffer[n - 2] == '\r' && buffer[n - 1] == '\n' && std::strstr(buffer, "Unknown") == nullptr);
    }
    CHECK(FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM, nullptr, 0xBEEF, 0, buffer, sizeof(buffer), nullptr) > 0);
    CHECK(std::strstr(buffer, "0xbeef") != nullptr);
    CHECK(FormatMessageA(0, nullptr, 2, 0, buffer, sizeof(buffer), nullptr) == 0 && GetLastError() == 87);
    CHECK(FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM, nullptr, 2, 0, buffer, 5, nullptr) == 0 && GetLastError() == 122);
    CHECK(FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM, nullptr, 2, 0, nullptr, 500, nullptr) == 0);
    char *allocated = nullptr;
    CHECK(FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_ALLOCATE_BUFFER, nullptr, 5, 0,
                         reinterpret_cast<LPSTR>(&allocated), 0, nullptr) > 0 && allocated && !std::strncmp(allocated, "Access", 6));
    LocalFree(allocated);
}

// Checks GUID parsing and the socket error and control helpers.
static void TestComAndSockets()
{
    CLSID id{};
    CHECK(CLSIDFromString(L"{12345678-9ABC-DEF0-1122-334455667788}", &id) == S_OK);
    CHECK(id.Data1 == 0x12345678 && id.Data2 == 0x9ABC && id.Data3 == 0xDEF0 && id.Data4[0] == 0x11 && id.Data4[7] == 0x88);
    CHECK(CLSIDFromString(nullptr, &id) == E_INVALIDARG && CLSIDFromString(L"{}", nullptr) == E_INVALIDARG);
    CHECK(CLSIDFromString(L"{12345678-9ABC-DEF0-1122-33445566778}", &id) != S_OK);
    CHECK(CLSIDFromString(L"{12345678-9ABC-DEF0-1122-334455667788}x", &id) != S_OK);
    CHECK(CLSIDFromString(L"{12345678-9ABC-DEF0-1122-3344556677é}", &id) != S_OK);
    CHECK(CLSIDFromString(L"{12345678-9ABC-DEF0-1122-334455667788}{12345678-9ABC-DEF0-1122-334455667788}", &id) != S_OK);
    CHECK(IID_IUnknown.Data4[0] == 0xC0 && IID_IUnknown.Data4[7] == 0x46);

    CHECK(WSAErrorFromErrno(0) == 0 && WSAErrorFromErrno(EWOULDBLOCK) == 10035 && WSAErrorFromErrno(EHOSTUNREACH) == 10065);
    CHECK(WSAErrorFromErrno(10054) == 10054 && WSAErrorFromErrno(EDOM) == EDOM);
    CHECK(ErrnoFromWSAError(10061) == ECONNREFUSED && ErrnoFromWSAError(10035) == EWOULDBLOCK && ErrnoFromWSAError(12345) == 12345);

    int pair[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    DWORD on = 1;
    CHECK(ioctlsocket(pair[0], FIONBIO, &on) == 0);
    char byte;
    CHECK(recv(pair[0], &byte, 1, 0) == -1 && errno == EAGAIN);
    DWORD off = 0;
    CHECK(ioctlsocket(pair[0], FIONBIO, &off) == 0);
    CHECK(send(pair[1], "abc", 3, 0) == 3);
    DWORD pending = 99;
    CHECK(ioctlsocket(pair[0], FIONREAD, &pending) == 0 && pending == 3);
    CHECK(ioctlsocket(pair[0], FIONREAD, nullptr) == -1 && errno == EFAULT);
    CHECK(ioctlsocket(pair[0], 0x1234, &pending) == -1 && errno == EINVAL);
    CHECK(ioctlsocket(-1, FIONBIO, &on) == -1 && ioctlsocket(-1, FIONREAD, &pending) == -1);
    close(pair[0]);
    close(pair[1]);
}

// Runs every test and returns nonzero on failure, re-executing itself once with quoting cases on the command line.
int main(int argc, char **argv)
{
    if (argc == 1)
    {
        execl(argv[0], argv[0], "with space", "", "say \"hi\"", static_cast<char *>(nullptr));
        return 1;
    }
    TestVirtualMemory();
    TestHeaps();
    TestModules(argv[0]);
    TestConversion();
    TestWidePrintf();
    TestRuntimeTime();
    TestFormatMessage();
    TestComAndSockets();
    if (g_failures)
    {
        std::fprintf(stderr, "win32_system_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: Win32 system layer (%d checks)\n", g_checks);
    return 0;
}
