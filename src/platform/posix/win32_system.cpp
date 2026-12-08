// win32_system.cpp - virtual and heap memory, modules, string conversion, C runtime time functions, error text,
// the command line and COM basics for the Win32 compatibility layer (win32_compat.h).
//
// Virtual memory: VirtualAlloc reserves with PROT_NONE mappings aligned to the 64 KiB allocation granularity and commits
// with mprotect; decommit replaces the pages with a fresh PROT_NONE mapping so a later commit sees zero pages, as on
// Windows. VirtualQuery reads /proc/self/maps. Wide strings are UTF-32 (wchar_t is 32 bits here); the converters
// translate to and from UTF-8, which is also what CP_ACP means on this platform.
#include "win32_internal.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <malloc.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wchar.h>
#include <cstddef>
#include <limits>
#include <map>
#include <string>

using namespace w32;

// ---- virtual memory -----------------------------------------------------------------------------------------------
namespace
{
std::mutex g_vmLock;
Immortal<std::map<uintptr_t, size_t>> g_reservationsStorage; // never destroyed: see Immortal
std::map<uintptr_t, size_t> &g_reservations = g_reservationsStorage.get(); // base -> size of every region VirtualAlloc reserved
constexpr uintptr_t kGranularity = 65536;
constexpr uintptr_t kMaxAddress = std::numeric_limits<uintptr_t>::max();
constexpr DWORD kErrorInvalidAddress = 487;
constexpr DWORD kErrorNotEnoughMemory = 8;

size_t PageSize()
{
    static const size_t size = (size_t)sysconf(_SC_PAGESIZE);
    return size;
}

int ProtFromWin32(DWORD protect)
{
    switch (protect & 0xFF)
    {
    case PAGE_NOACCESS: return PROT_NONE;
    case PAGE_READONLY: return PROT_READ;
    case PAGE_READWRITE: case PAGE_WRITECOPY: return PROT_READ | PROT_WRITE;
    case PAGE_EXECUTE: return PROT_EXEC;
    case PAGE_EXECUTE_READ: return PROT_READ | PROT_EXEC;
    case PAGE_EXECUTE_READWRITE: return PROT_READ | PROT_WRITE | PROT_EXEC;
    default: return -1;
    }
}

DWORD Win32FromPerms(const char *perms)
{
    const bool r = perms[0] == 'r', w = perms[1] == 'w', x = perms[2] == 'x';
    if (x)
        return w ? PAGE_EXECUTE_READWRITE : (r ? PAGE_EXECUTE_READ : PAGE_EXECUTE);
    if (w)
        return PAGE_READWRITE;
    return r ? PAGE_READONLY : PAGE_NOACCESS;
}

uintptr_t RoundDown(uintptr_t v, uintptr_t a) { return v & ~(a - 1); }
uintptr_t RoundUp(uintptr_t v, uintptr_t a) { return (v + a - 1) & ~(a - 1); }

// Cover the requested byte range with whole pages without wrapping either end of the range.
bool PageRange(uintptr_t address, size_t size, uintptr_t start, size_t &length)
{
    const size_t page = PageSize();
    if (size > kMaxAddress - address)
        return false;
    const uintptr_t end = address + size;
    const uintptr_t padding = (-end) & (page - 1);
    if (padding > kMaxAddress - end)
        return false;
    length = end + padding - start;
    return true;
}

// The reservation that contains [address, address + size), or reservations_.end().
std::map<uintptr_t, size_t>::iterator FindReservation(uintptr_t address, size_t size)
{
    auto it = g_reservations.upper_bound(address);
    if (it == g_reservations.begin())
        return g_reservations.end();
    --it;
    const uintptr_t offset = address - it->first;
    return (offset < it->second && size <= it->second - offset) ? it : g_reservations.end();
}

void *ReserveRegion(void *wanted, size_t size)
{
    const int flags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
    if (wanted)
    {
        void *p = mmap(wanted, size, PROT_NONE, flags | MAP_FIXED_NOREPLACE, -1, 0);
        if (p == MAP_FAILED)
            return nullptr;
        if (p != wanted)
        {
            munmap(p, size);
            return nullptr;
        }
        return p;
    }
    // Over-allocate, then trim to a 64 KiB aligned block (Windows reserves on the allocation granularity).
    if (size > kMaxAddress - kGranularity)
        return nullptr;
    const size_t padded = size + kGranularity;
    void *raw = mmap(nullptr, padded, PROT_NONE, flags, -1, 0);
    if (raw == MAP_FAILED)
        return nullptr;
    const uintptr_t start = RoundUp((uintptr_t)raw, kGranularity);
    if (start > (uintptr_t)raw)
        munmap(raw, start - (uintptr_t)raw);
    const uintptr_t end = start + size;
    const uintptr_t rawEnd = (uintptr_t)raw + padded;
    if (rawEnd > end)
        munmap((void *)end, rawEnd - end);
    return (void *)start;
}
} // namespace

LPVOID VirtualAlloc(LPVOID address, SIZE_T size, DWORD type, DWORD protect)
{
    const int prot = ProtFromWin32(protect);
    if (size == 0 || prot < 0 || !(type & (MEM_RESERVE | MEM_COMMIT | MEM_RESET)))
    {
        SetError(kErrorInvalidParameter);
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_vmLock);
    const uintptr_t requested = reinterpret_cast<uintptr_t>(address);
    const bool reserve = !(type & MEM_RESET) && ((type & MEM_RESERVE) || !address);
    const uintptr_t start = RoundDown(requested, reserve ? kGranularity : PageSize());
    size_t length;
    if ((address && !start) || !PageRange(requested, size, start, length))
    {
        SetError(address ? kErrorInvalidAddress : kErrorNotEnoughMemory);
        return nullptr;
    }
    if (type & MEM_RESET)
    {
        if (FindReservation(start, length) == g_reservations.end())
        {
            SetError(kErrorInvalidAddress);
            return nullptr;
        }
        if (madvise(reinterpret_cast<void *>(start), length, MADV_FREE) != 0)
        {
            SetErrnoError();
            return nullptr;
        }
        return address;
    }
    if (reserve)
    {
        void *region = ReserveRegion(reinterpret_cast<void *>(start), length);
        if (!region)
        {
            SetError(address ? kErrorInvalidAddress : kErrorNotEnoughMemory);
            return nullptr;
        }
        if ((type & MEM_COMMIT) && mprotect(region, length, prot) != 0)
        {
            SetErrnoError();
            munmap(region, length);
            return nullptr;
        }
        try
        {
            g_reservations.emplace(reinterpret_cast<uintptr_t>(region), length);
        }
        catch (const std::bad_alloc &)
        {
            munmap(region, length);
            SetError(kErrorNotEnoughMemory);
            return nullptr;
        }
        return region;
    }
    // Commit inside a region reserved earlier.
    if (FindReservation(start, length) == g_reservations.end())
    {
        SetError(kErrorInvalidAddress);
        return nullptr;
    }
    if (mprotect((void *)start, length, prot) != 0)
    {
        SetErrnoError();
        return nullptr;
    }
    return reinterpret_cast<void *>(start);
}

BOOL VirtualFree(LPVOID address, SIZE_T size, DWORD type)
{
    std::lock_guard<std::mutex> lock(g_vmLock);
    if (type & MEM_RELEASE)
    {
        auto it = g_reservations.find((uintptr_t)address);
        if (size != 0 || it == g_reservations.end())
        {
            SetError(kErrorInvalidParameter);
            return FALSE;
        }
        if (munmap(reinterpret_cast<void *>(it->first), it->second) != 0)
        {
            SetErrnoError();
            return FALSE;
        }
        g_reservations.erase(it);
        return TRUE;
    }
    if (type & MEM_DECOMMIT)
    {
        const uintptr_t requested = reinterpret_cast<uintptr_t>(address);
        const uintptr_t start = RoundDown(requested, PageSize());
        size_t length;
        if (!PageRange(requested, size, start, length) || FindReservation(start, length) == g_reservations.end())
        {
            SetError(kErrorInvalidAddress);
            return FALSE;
        }
        // Replace the pages so their contents are dropped and a later commit reads zeros.
        if (mmap((void *)start, length, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) == MAP_FAILED)
        {
            SetErrnoError();
            return FALSE;
        }
        return TRUE;
    }
    SetError(kErrorInvalidParameter);
    return FALSE;
}

SIZE_T VirtualQuery(LPCVOID address, PMEMORY_BASIC_INFORMATION info, SIZE_T length)
{
    if (!info || length < sizeof(*info))
    {
        SetError(24); // ERROR_BAD_LENGTH
        return 0;
    }
    const uintptr_t target = RoundDown((uintptr_t)address, PageSize());
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f)
    {
        SetErrnoError();
        return 0;
    }
    uintptr_t lo = 0, hi = 0, prevEnd = 0;
    char perms[8] = "";
    char path[512] = "";
    bool found = false;
    uintptr_t nextStart = (uintptr_t)0x00007FFFFFFF0000ull;
    char line[1024];
    char regionPerms[8] = "";
    uintptr_t regionLo = 0, regionHi = 0;
    bool filemap = false;
    while (fgets(line, sizeof(line), f))
    {
        path[0] = 0;
        unsigned long long a, b;
        if (sscanf(line, "%llx-%llx %7s %*s %*s %*s %511[^\n]", &a, &b, perms, path) < 3)
            continue;
        lo = (uintptr_t)a;
        hi = (uintptr_t)b;
        if (found)
        {
            // extend over following mappings that are contiguous and have the same protection
            if (lo == regionHi && strncmp(perms, regionPerms, 3) == 0)
                regionHi = hi;
            else
                break;
        }
        else if (target >= lo && target < hi)
        {
            found = true;
            regionLo = lo;
            regionHi = hi;
            memcpy(regionPerms, perms, sizeof(regionPerms));
            filemap = path[0] == '/';
        }
        else if (lo > target)
        {
            nextStart = lo;
            break;
        }
        prevEnd = hi;
    }
    fclose(f);
    (void)prevEnd;
    memset(info, 0, sizeof(*info));
    if (!found)
    {
        info->BaseAddress = (PVOID)target;
        info->AllocationBase = nullptr;
        info->AllocationProtect = 0;
        info->RegionSize = nextStart > target ? nextStart - target : PageSize();
        info->State = 0x10000; // MEM_FREE
        info->Protect = PAGE_NOACCESS;
        info->Type = 0;
        return sizeof(*info);
    }
    std::lock_guard<std::mutex> lock(g_vmLock);
    auto res = FindReservation(target, 1);
    // Linux may merge adjacent mappings with identical permissions across allocation boundaries.
    if (res != g_reservations.end())
        regionHi = std::min(regionHi, res->first + res->second);
    const bool reservedOnly = regionPerms[0] == '-' && regionPerms[1] == '-' && regionPerms[2] == '-' && res != g_reservations.end();
    info->BaseAddress = (PVOID)target;
    info->AllocationBase = (PVOID)(res != g_reservations.end() ? res->first : regionLo);
    info->AllocationProtect = Win32FromPerms(regionPerms);
    info->RegionSize = regionHi - target;
    info->State = reservedOnly ? MEM_RESERVE : MEM_COMMIT;
    info->Protect = reservedOnly ? 0 : Win32FromPerms(regionPerms);
    info->Type = filemap ? 0x40000 /*MEM_MAPPED*/ : 0x20000 /*MEM_PRIVATE*/;
    return sizeof(*info);
}

BOOL VirtualProtect(LPVOID address, SIZE_T size, DWORD newProtect, PDWORD oldProtect)
{
    const int prot = ProtFromWin32(newProtect);
    if (prot < 0 || size == 0)
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    const uintptr_t requested = reinterpret_cast<uintptr_t>(address);
    const uintptr_t start = RoundDown(requested, PageSize());
    size_t length;
    if (!PageRange(requested, size, start, length))
    {
        SetError(kErrorInvalidAddress);
        return FALSE;
    }
    MEMORY_BASIC_INFORMATION before{};
    if (oldProtect)
        VirtualQuery(address, &before, sizeof(before));
    if (mprotect(reinterpret_cast<void *>(start), length, prot) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    if (oldProtect)
        *oldProtect = before.Protect;
    return TRUE;
}

BOOL VirtualLock(LPVOID address, SIZE_T size)
{
    if (mlock(address, size) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

BOOL VirtualUnlock(LPVOID address, SIZE_T size)
{
    if (munlock(address, size) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

// ---- heaps and global memory --------------------------------------------------------------------------------------
HANDLE GetProcessHeap()
{
    static char heap;
    return &heap;
}

LPVOID HeapAlloc(HANDLE, DWORD flags, SIZE_T bytes)
{
    void *p = (flags & HEAP_ZERO_MEMORY) ? calloc(1, bytes ? bytes : 1) : malloc(bytes ? bytes : 1);
    if (!p)
        SetError(8);
    return p;
}

LPVOID HeapReAlloc(HANDLE, DWORD flags, LPVOID mem, SIZE_T bytes)
{
    const size_t old = mem ? malloc_usable_size(mem) : 0;
    void *p = realloc(mem, bytes ? bytes : 1);
    if (!p)
    {
        SetError(8);
        return nullptr;
    }
    if ((flags & HEAP_ZERO_MEMORY) && bytes > old)
        memset((char *)p + old, 0, bytes - old);
    return p;
}

BOOL HeapFree(HANDLE, DWORD, LPVOID mem)
{
    free(mem);
    return TRUE;
}

SIZE_T HeapSize(HANDLE, DWORD, LPCVOID mem) { return mem ? malloc_usable_size(const_cast<void *>(mem)) : (SIZE_T)-1; }

// Global/Local memory: the handle is the address of the block, which GlobalLock returns as is (GMEM_MOVEABLE blocks never
// move here). A 16-byte header records the requested size, which malloc_usable_size would round up.
namespace
{
struct GlobalHeader
{
    uint64_t magic;
    uint64_t size;
};
constexpr uint64_t kGlobalMagic = 0x474C4F42414C4D45ull; // "GLOBALME"
constexpr size_t kGlobalHeader = 16;
static_assert(sizeof(GlobalHeader) == kGlobalHeader, "");

GlobalHeader *HeaderOf(void *mem) { return reinterpret_cast<GlobalHeader *>(static_cast<char *>(mem) - kGlobalHeader); }
} // namespace

HGLOBAL GlobalAlloc(UINT flags, SIZE_T bytes)
{
    if (bytes > std::numeric_limits<size_t>::max() - kGlobalHeader)
    {
        SetError(kErrorNotEnoughMemory);
        return nullptr;
    }
    const size_t total = bytes + kGlobalHeader;
    char *block = static_cast<char *>((flags & GMEM_ZEROINIT) ? calloc(1, total) : malloc(total));
    if (!block)
    {
        SetError(kErrorNotEnoughMemory);
        return nullptr;
    }
    auto *header = reinterpret_cast<GlobalHeader *>(block);
    header->magic = kGlobalMagic;
    header->size = bytes;
    return block + kGlobalHeader;
}

LPVOID GlobalLock(HGLOBAL mem)
{
    if (!mem || HeaderOf(mem)->magic != kGlobalMagic)
    {
        SetError(6);
        return nullptr;
    }
    return mem;
}

BOOL GlobalUnlock(HGLOBAL mem)
{
    if (!mem || HeaderOf(mem)->magic != kGlobalMagic)
    {
        SetError(6);
        return FALSE;
    }
    SetError(0);
    return FALSE; // lock counts are not kept: the block is always "unlocked", which Windows reports as FALSE + NO_ERROR
}

HGLOBAL GlobalFree(HGLOBAL mem)
{
    if (!mem)
        return nullptr;
    if (HeaderOf(mem)->magic != kGlobalMagic)
    {
        SetError(6);
        return mem;
    }
    HeaderOf(mem)->magic = 0;
    free(HeaderOf(mem));
    return nullptr;
}

SIZE_T GlobalSize(HGLOBAL mem)
{
    if (!mem || HeaderOf(mem)->magic != kGlobalMagic)
    {
        SetError(6);
        return 0;
    }
    return (SIZE_T)HeaderOf(mem)->size;
}

HLOCAL LocalAlloc(UINT flags, SIZE_T bytes) { return GlobalAlloc(flags, bytes); }
HLOCAL LocalFree(HLOCAL mem) { return GlobalFree(mem); }

// ---- aligned allocation -------------------------------------------------------------------------------------------
void *_aligned_malloc(size_t size, size_t alignment)
{
    if (alignment == 0 || (alignment & (alignment - 1)) != 0)
    {
        errno = EINVAL;
        return nullptr;
    }
    if (alignment < sizeof(void *))
        alignment = sizeof(void *);
    if (size > static_cast<size_t>(std::numeric_limits<std::ptrdiff_t>::max()))
    {
        errno = ENOMEM;
        return nullptr;
    }
    void *p = nullptr;
    const int error = posix_memalign(&p, alignment, size ? size : 1);
    if (error)
        errno = error;
    return p;
}

void _aligned_free(void *mem) { free(mem); }

void *_aligned_realloc(void *mem, size_t size, size_t alignment)
{
    if (!mem)
        return _aligned_malloc(size, alignment);
    if (size == 0)
    {
        free(mem);
        return nullptr;
    }
    void *fresh = _aligned_malloc(size, alignment);
    if (!fresh)
        return nullptr;
    const size_t old = malloc_usable_size(mem);
    memcpy(fresh, mem, old < size ? old : size);
    free(mem);
    return fresh;
}

size_t _msize(void *mem) { return mem ? malloc_usable_size(mem) : (size_t)-1; }

// ---- modules ------------------------------------------------------------------------------------------------------
namespace
{
std::string g_executablePath;
char g_mainModule; // the HMODULE of the executable: GetModuleHandle(NULL)

std::string ExecutablePath()
{
    char buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0)
        return std::string(buf, (size_t)n);
    return g_executablePath;
}

// Load address of the executable: the first object dl_iterate_phdr reports, whose name is empty.
void *MainImageBase()
{
    static void *base = [] {
        void *result = nullptr;
        dl_iterate_phdr(
            [](dl_phdr_info *info, size_t, void *out) {
                *static_cast<void **>(out) = reinterpret_cast<void *>(info->dlpi_addr);
                return 1; // the main program is always first
            },
            &result);
        return result;
    }();
    return base;
}

void *DlHandle(HMODULE mod) { return mod == (HMODULE)&g_mainModule ? RTLD_DEFAULT : (void *)mod; }
} // namespace

void Sys_PlatSetExecutablePath(const char *argv0)
{
    if (!argv0 || !*argv0)
        return;
    char resolved[4096];
    g_executablePath = realpath(argv0, resolved) ? resolved : argv0;
}

HMODULE GetModuleHandleA(LPCSTR name)
{
    if (!name)
        return (HMODULE)&g_mainModule;
    // Windows system libraries are not part of this process; asking for one is how code probes for optional exports.
    void *handle = dlopen(name, RTLD_NOW | RTLD_NOLOAD);
    if (!handle)
        SetError(kErrorModNotFound);
    return (HMODULE)handle;
}

HMODULE LoadLibraryA(LPCSTR name)
{
    void *handle = name ? dlopen(name, RTLD_NOW | RTLD_LOCAL) : nullptr;
    if (!handle)
        SetError(kErrorModNotFound);
    return (HMODULE)handle;
}

BOOL FreeLibrary(HMODULE mod)
{
    if (mod == (HMODULE)&g_mainModule)
        return TRUE;
    return mod && dlclose((void *)mod) == 0;
}

FARPROC GetProcAddress(HMODULE mod, LPCSTR name)
{
    void *p = (mod && name) ? dlsym(DlHandle(mod), name) : nullptr;
    if (!p)
        SetError(kErrorProcNotFound);
    return reinterpret_cast<FARPROC>(p);
}

DWORD GetModuleFileNameA(HMODULE mod, LPSTR buf, DWORD size)
{
    std::string path;
    if (!mod || mod == (HMODULE)&g_mainModule)
        path = ExecutablePath();
    else
    {
        link_map *map = nullptr;
        if (dlinfo((void *)mod, RTLD_DI_LINKMAP, &map) == 0 && map && map->l_name)
            path = map->l_name;
    }
    if (path.empty())
    {
        SetError(kErrorModNotFound);
        return 0;
    }
    if (!buf || size == 0)
        return 0;
    const size_t n = path.size() < size - 1 ? path.size() : size - 1;
    memcpy(buf, path.c_str(), n);
    buf[n] = 0;
    if (n < path.size())
        SetError(122); // ERROR_INSUFFICIENT_BUFFER
    return (DWORD)n;
}

BOOL GetModuleHandleExA(DWORD flags, LPCSTR name, HMODULE *mod)
{
    if (!mod)
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    if (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS)
    {
        Dl_info info;
        if (!name || !dladdr(name, &info) || !info.dli_fname)
        {
            SetError(kErrorModNotFound);
            return FALSE;
        }
        if (info.dli_fbase == MainImageBase())
            *mod = (HMODULE)&g_mainModule;
        else
            *mod = (HMODULE)dlopen(info.dli_fname, RTLD_NOW | RTLD_NOLOAD);
        return *mod != nullptr;
    }
    *mod = GetModuleHandleA(name);
    return *mod != nullptr;
}

DWORD GetEnvironmentVariableA(LPCSTR name, LPSTR buf, DWORD size)
{
    const char *value = name ? getenv(name) : nullptr;
    if (!value)
    {
        SetError(203); // ERROR_ENVVAR_NOT_FOUND
        return 0;
    }
    const DWORD n = (DWORD)strlen(value);
    if (!buf || size <= n)
        return n + 1;
    memcpy(buf, value, n + 1);
    return n;
}

LPSTR GetCommandLineA()
{
    static std::string commandLine = [] {
        std::string line;
        if (FILE *f = fopen("/proc/self/cmdline", "r"))
        {
            std::string raw;
            char chunk[4096];
            size_t n;
            while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0)
                raw.append(chunk, n);
            fclose(f);
            size_t pos = 0;
            while (pos < raw.size())
            {
                const std::string arg = raw.c_str() + pos;
                pos += arg.size() + 1;
                if (!line.empty())
                    line += ' ';
                if (arg.find_first_of(" \t\"") != std::string::npos || arg.empty())
                {
                    line += '"';
                    for (char c : arg)
                    {
                        if (c == '"')
                            line += '\\';
                        line += c;
                    }
                    line += '"';
                }
                else
                    line += arg;
            }
        }
        return line;
    }();
    return const_cast<char *>(commandLine.c_str());
}

// ---- strings ------------------------------------------------------------------------------------------------------
int MultiByteToWideChar(UINT, DWORD, LPCSTR src, int srcLen, LPWSTR dst, int dstLen)
{
    if (!src)
    {
        SetError(kErrorInvalidParameter);
        return 0;
    }
    const size_t length = srcLen < 0 ? strlen(src) + 1 : (size_t)srcLen;
    int count = 0;
    for (size_t i = 0; i < length;)
    {
        const unsigned char c = (unsigned char)src[i];
        uint32_t cp;
        size_t n;
        if (c < 0x80) { cp = c; n = 1; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 4; }
        else { SetError(1113); return 0; } // ERROR_NO_UNICODE_TRANSLATION
        if (i + n > length)
        {
            SetError(1113);
            return 0;
        }
        for (size_t k = 1; k < n; ++k)
        {
            const unsigned char cc = (unsigned char)src[i + k];
            if ((cc & 0xC0) != 0x80)
            {
                SetError(1113);
                return 0;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (dstLen > 0)
        {
            if (count >= dstLen)
            {
                SetError(122);
                return 0;
            }
            dst[count] = (WCHAR)cp;
        }
        ++count;
        i += n;
    }
    return count;
}

int WideCharToMultiByte(UINT, DWORD, LPCWSTR src, int srcLen, LPSTR dst, int dstLen, LPCSTR, LPBOOL usedDefault)
{
    if (!src)
    {
        SetError(kErrorInvalidParameter);
        return 0;
    }
    if (usedDefault)
        *usedDefault = FALSE;
    size_t length = 0;
    if (srcLen < 0)
        while (src[length++])
            ;
    else
        length = (size_t)srcLen;
    int count = 0;
    auto put = [&](unsigned char byte) -> bool {
        if (dstLen > 0)
        {
            if (count >= dstLen)
                return false;
            dst[count] = (char)byte;
        }
        ++count;
        return true;
    };
    for (size_t i = 0; i < length; ++i)
    {
        const uint32_t cp = (uint32_t)src[i];
        bool ok;
        if (cp < 0x80)
            ok = put((unsigned char)cp);
        else if (cp < 0x800)
            ok = put((unsigned char)(0xC0 | (cp >> 6))) && put((unsigned char)(0x80 | (cp & 0x3F)));
        else if (cp < 0x10000)
            ok = put((unsigned char)(0xE0 | (cp >> 12))) && put((unsigned char)(0x80 | ((cp >> 6) & 0x3F))) &&
                 put((unsigned char)(0x80 | (cp & 0x3F)));
        else if (cp <= 0x10FFFF)
            ok = put((unsigned char)(0xF0 | (cp >> 18))) && put((unsigned char)(0x80 | ((cp >> 12) & 0x3F))) &&
                 put((unsigned char)(0x80 | ((cp >> 6) & 0x3F))) && put((unsigned char)(0x80 | (cp & 0x3F)));
        else
        {
            SetError(1113);
            return 0;
        }
        if (!ok)
        {
            SetError(122); // ERROR_INSUFFICIENT_BUFFER
            return 0;
        }
    }
    return count;
}

// ---- wide printf with MSVC format semantics -----------------------------------------------------------------------
namespace
{
// Microsoft: in wide functions %s/%c are wide, %S/%C narrow, %hs/%hc narrow, %ls/%lc/%ws wide; I64 means long long.
std::wstring ToGlibcWideFormat(const wchar_t *format)
{
    std::wstring out;
    for (const wchar_t *p = format; *p; ++p)
    {
        if (*p != L'%')
        {
            out += *p;
            continue;
        }
        if (p[1] == L'%')
        {
            out += L"%%";
            ++p;
            continue;
        }
        const size_t conversionStart = out.size();
        out += L'%';
        ++p;
        while (*p && wcschr(L"-+ #0123456789.*", *p))
            out += *p++;
        std::wstring modifiers;
        while (*p && wcschr(L"hlLwIjzt", *p))
        {
            if (p[0] == L'I' && p[1] == L'6' && p[2] == L'4')
            {
                modifiers += L"ll";
                p += 3;
            }
            else if (p[0] == L'I' && p[1] == L'3' && p[2] == L'2')
                p += 3;
            else
                modifiers += *p++;
        }
        const wchar_t conversion = *p;
        if (!conversion)
        {
            out.resize(conversionStart); // an incomplete conversion at the end of the format prints nothing
            break;
        }
        const bool wideModifier = modifiers.find_first_of(L"lw") != std::wstring::npos;
        const bool narrowModifier = modifiers.find(L'h') != std::wstring::npos;
        if (conversion == L's' || conversion == L'S' || conversion == L'c' || conversion == L'C')
        {
            const bool stringType = conversion == L's' || conversion == L'S';
            const bool defaultWide = conversion == L's' || conversion == L'c';
            const bool wide = wideModifier || (!narrowModifier && defaultWide);
            out += wide ? (stringType ? L"ls" : L"lc") : (stringType ? L"s" : L"c");
        }
        else
        {
            for (wchar_t m : modifiers)
                out += m == L'w' ? L'l' : m;
            out += conversion;
        }
    }
    return out;
}
} // namespace

int _vsnwprintf_s(wchar_t *buffer, size_t bufferCount, size_t count, const wchar_t *format, va_list args)
{
    if (!buffer || !format || bufferCount == 0)
        return -1;
    size_t limit = bufferCount;
    if (count != _TRUNCATE && count + 1 < limit)
        limit = count + 1;
    const std::wstring translated = ToGlibcWideFormat(format);
    const int written = vswprintf(buffer, limit, translated.c_str(), args);
    if (written < 0)
        buffer[limit - 1] = 0; // truncated: glibc leaves the end unspecified, MSVC always terminates
    return written;
}

int _snwprintf_s(wchar_t *buffer, size_t bufferCount, size_t count, const wchar_t *format, ...)
{
    va_list args;
    va_start(args, format);
    const int result = _vsnwprintf_s(buffer, bufferCount, count, format, args);
    va_end(args);
    return result;
}

// ---- C runtime time functions (64-bit time_t names) --------------------------------------------------------------
__time64_t _time64(__time64_t *t)
{
    const time_t now = time(nullptr);
    if (t)
        *t = now;
    return now;
}

struct tm *_gmtime64(const __time64_t *t)
{
    static thread_local tm result;
    const time_t tt = (time_t)*t;
    return gmtime_r(&tt, &result);
}

struct tm *_localtime64(const __time64_t *t)
{
    static thread_local tm result;
    const time_t tt = (time_t)*t;
    return localtime_r(&tt, &result);
}

char *_ctime64(const __time64_t *t)
{
    static thread_local char buffer[32];
    const time_t tt = (time_t)*t;
    return ctime_r(&tt, buffer);
}

__time64_t _mktime64(struct tm *t) { return (__time64_t)mktime(t); }

int _gmtime64_s(struct tm *out, const __time64_t *t)
{
    const time_t tt = (time_t)*t;
    return gmtime_r(&tt, out) ? 0 : EINVAL;
}

int _localtime64_s(struct tm *out, const __time64_t *t)
{
    const time_t tt = (time_t)*t;
    return localtime_r(&tt, out) ? 0 : EINVAL;
}

// ---- error text ---------------------------------------------------------------------------------------------------
DWORD FormatMessageA(DWORD flags, LPCVOID, DWORD msgId, DWORD, LPSTR buffer, DWORD size, va_list *)
{
    if (!(flags & FORMAT_MESSAGE_FROM_SYSTEM))
    {
        SetError(kErrorInvalidParameter);
        return 0;
    }
    const char *text;
    switch (msgId)
    {
    case 0: text = "The operation completed successfully."; break;
    case 2: text = "The system cannot find the file specified."; break;
    case 3: text = "The system cannot find the path specified."; break;
    case 4: text = "The system cannot open the file."; break;
    case 5: text = "Access is denied."; break;
    case 6: text = "The handle is invalid."; break;
    case 8: text = "Not enough memory resources are available to process this command."; break;
    case 18: text = "There are no more files."; break;
    case 31: text = "A device attached to the system is not functioning."; break;
    case 32: text = "The process cannot access the file because it is being used by another process."; break;
    case 38: text = "Reached the end of the file."; break;
    case 50: text = "The request is not supported."; break;
    case 80: text = "The file exists."; break;
    case 87: text = "The parameter is incorrect."; break;
    case 112: text = "There is not enough space on the disk."; break;
    case 120: text = "This function is not supported on this system."; break;
    case 122: text = "The data area passed to a system call is too small."; break;
    case 126: text = "The specified module could not be found."; break;
    case 127: text = "The specified procedure could not be found."; break;
    case 183: text = "Cannot create a file when that file already exists."; break;
    case 997: text = "Overlapped I/O operation is in progress."; break;
    case 1460: text = "This operation returned because the timeout period expired."; break;
    default: text = nullptr; break;
    }
    char generated[128];
    if (!text)
    {
        snprintf(generated, sizeof(generated), "Unknown error (0x%x).", msgId);
        text = generated;
    }
    std::string message = std::string(text) + "\r\n";
    if (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER)
    {
        char *out = static_cast<char *>(LocalAlloc(0, message.size() + 1));
        if (!out)
            return 0;
        memcpy(out, message.c_str(), message.size() + 1);
        *reinterpret_cast<LPSTR *>(buffer) = out;
        return (DWORD)message.size();
    }
    if (!buffer || size <= message.size())
    {
        SetError(122);
        return 0;
    }
    memcpy(buffer, message.c_str(), message.size() + 1);
    return (DWORD)message.size();
}

// ---- COM basics (the XAudio2-shaped sound driver names these) -----------------------------------------------------
extern const IID IID_IUnknown = {0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

HRESULT CLSIDFromString(const wchar_t *str, CLSID *clsid)
{
    // "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}"
    constexpr HRESULT kBadClassString = (HRESULT)0x800401F3;
    if (!str || !clsid)
        return E_INVALIDARG;
    char text[64];
    size_t n = 0;
    while (str[n] && n < sizeof(text) - 1)
    {
        if (str[n] > 0x7F)
            return kBadClassString;
        text[n] = (char)str[n];
        ++n;
    }
    text[n] = 0;
    unsigned d1, d2, d3, b[8];
    int consumed = 0;
    if (sscanf(text, "{%8x-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}%n", &d1, &d2, &d3, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6],
               &b[7], &consumed) != 11 || text[consumed] != 0 || n != 38)
        return kBadClassString;
    clsid->Data1 = d1;
    clsid->Data2 = (uint16_t)d2;
    clsid->Data3 = (uint16_t)d3;
    for (int i = 0; i < 8; ++i)
        clsid->Data4[i] = (uint8_t)b[i];
    return S_OK;
}

// ---- Winsock error numbers and ioctls -----------------------------------------------------------------------------
namespace
{
struct WsaMapping
{
    int err;
    int wsa;
};
// errno value -> Winsock error number (WSABASEERR is 10000; the numbers follow the Berkeley errno list of the BSD stack
// that Winsock was derived from, which is why they line up with BSD's names, not with Linux's errno values).
const WsaMapping kWsaMap[] = {
    {EINTR, 10004},          {EBADF, 10009},          {EACCES, 10013},         {EFAULT, 10014},
    {EINVAL, 10022},         {EMFILE, 10024},         {EWOULDBLOCK, 10035},    {EAGAIN, 10035},
    {EINPROGRESS, 10036},    {EALREADY, 10037},       {ENOTSOCK, 10038},       {EDESTADDRREQ, 10039},
    {EMSGSIZE, 10040},       {EPROTOTYPE, 10041},     {ENOPROTOOPT, 10042},    {EPROTONOSUPPORT, 10043},
    {ESOCKTNOSUPPORT, 10044}, {EOPNOTSUPP, 10045},    {EPFNOSUPPORT, 10046},   {EAFNOSUPPORT, 10047},
    {EADDRINUSE, 10048},     {EADDRNOTAVAIL, 10049},  {ENETDOWN, 10050},       {ENETUNREACH, 10051},
    {ENETRESET, 10052},      {ECONNABORTED, 10053},   {ECONNRESET, 10054},     {ENOBUFS, 10055},
    {EISCONN, 10056},        {ENOTCONN, 10057},       {ESHUTDOWN, 10058},      {ETOOMANYREFS, 10059},
    {ETIMEDOUT, 10060},      {ECONNREFUSED, 10061},   {ELOOP, 10062},          {ENAMETOOLONG, 10063},
    {EHOSTDOWN, 10064},      {EHOSTUNREACH, 10065},
};
} // namespace

int WSAErrorFromErrno(int err)
{
    if (err >= 10000)
        return err; // already a Winsock number (WSASetLastError stores them untranslated when it has no errno for them)
    for (const WsaMapping &m : kWsaMap)
        if (m.err == err)
            return m.wsa;
    return err; // 0 stays 0; an errno without a Winsock counterpart is reported as itself
}

int ErrnoFromWSAError(int wsaError)
{
    for (const WsaMapping &m : kWsaMap)
        if (m.wsa == wsaError)
            return m.err;
    return wsaError;
}

// Winsock's ioctlsocket: a 32-bit u_long argument (u_long is 64 bits here, so the argument is read and written as
// 32 bits explicitly). Only the two commands the engine uses are supported; engine code names them symbolically.
int ioctlsocket(SOCKET s, long command, void *argument)
{
    if (!argument)
    {
        errno = EFAULT;
        return -1;
    }
    if (command == FIONBIO)
    {
        DWORD enable;
        memcpy(&enable, argument, sizeof(enable));
        const int flags = fcntl(s, F_GETFL, 0);
        if (flags < 0)
            return -1;
        return fcntl(s, F_SETFL, enable ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
    }
    if (command == FIONREAD)
    {
        int pending = 0;
        if (ioctl(s, FIONREAD, &pending) < 0)
            return -1;
        const DWORD out = (DWORD)pending;
        memcpy(argument, &out, sizeof(out));
        return 0;
    }
    errno = EINVAL;
    return -1;
}
