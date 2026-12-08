// Tests for the Win32 compatibility layer (src/platform/posix/win32_*.cpp) against the behaviour the engine relies on
// from Windows: kernel objects and waits, threads, critical sections, files with Windows paths, virtual memory, string
// conversion, time, the message queue, modules and desktop queries. Original synthetic fixtures only.
#include "platform/posix/win32_compat.h"
#include "tl/tl_system.h"

#include <dlfcn.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <limits>
#include <string>
#include <thread>
#include <vector>

extern const IID IID_IUnknown;
HRESULT CLSIDFromString(const wchar_t *str, CLSID *clsid);
char *Sys_GetClipboardData();

char *Z_TryMallocGarbage(int size, const char *, int) { return static_cast<char *>(std::malloc(size)); }

static int g_checks = 0;
#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s (last error %u)\n", __FILE__, __LINE__, #cond, GetLastError()); \
            std::exit(1);                                                                            \
        }                                                                                            \
    } while (0)

static void SleepMs(unsigned ms) { Sleep(ms); }

static volatile std::sig_atomic_t g_debugSignal;

static void RecordDebugSignal(int signal) { g_debugSignal = signal; }

static void TestDebugBreak()
{
    struct sigaction trap{}, previous{};
    trap.sa_handler = RecordDebugSignal;
    CHECK(sigemptyset(&trap.sa_mask) == 0);
    CHECK(sigaction(SIGTRAP, &trap, &previous) == 0);
    DebugBreak();
    CHECK(g_debugSignal == SIGTRAP);
    CHECK(sigaction(SIGTRAP, &previous, nullptr) == 0);
}

// ---- errors -------------------------------------------------------------------------------------------------------
static DWORD OtherThreadError(LPVOID) { return GetLastError(); }

static void TestLastError()
{
    SetLastError(123);
    CHECK(GetLastError() == 123);
    HANDLE t = CreateThread(nullptr, 0, OtherThreadError, nullptr, 0, nullptr);
    CHECK(t && WaitForSingleObject(t, 5000) == WAIT_OBJECT_0);
    DWORD code = 99;
    CHECK(GetExitCodeThread(t, &code) && code == 0); // the error code is per thread
    HANDLE duplicate = nullptr;
    CHECK(DuplicateHandle(GetCurrentProcess(), t, GetCurrentProcess(), &duplicate, 0, FALSE, 0));
    CHECK(duplicate != t);
    CHECK(CloseHandle(t));
    CHECK(!CloseHandle(t) && GetLastError() == 6);
    CHECK(GetExitCodeThread(duplicate, &code) && code == 0);
    CHECK(CloseHandle(duplicate));
}

// ---- events, mutexes, semaphores ----------------------------------------------------------------------------------
static std::atomic<int> g_woken{0};
static DWORD WaitOnEvent(LPVOID h)
{
    if (WaitForSingleObject((HANDLE)h, 5000) == WAIT_OBJECT_0)
        ++g_woken;
    return 7;
}

static void TestEvents()
{
    HANDLE autoEvent = CreateEventA(nullptr, FALSE, TRUE, nullptr);
    CHECK(WaitForSingleObject(autoEvent, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(autoEvent, 0) == WAIT_TIMEOUT); // an auto-reset event clears when one wait succeeds
    CHECK(SetEvent(autoEvent) && WaitForSingleObject(autoEvent, 0) == WAIT_OBJECT_0);

    HANDLE manual = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    CHECK(WaitForSingleObject(manual, 0) == WAIT_TIMEOUT);
    CHECK(SetEvent(manual));
    CHECK(WaitForSingleObject(manual, 0) == WAIT_OBJECT_0 && WaitForSingleObject(manual, 0) == WAIT_OBJECT_0);
    CHECK(ResetEvent(manual) && WaitForSingleObject(manual, 0) == WAIT_TIMEOUT);

    // a waiting thread is released by SetEvent
    g_woken = 0;
    HANDLE waiter = CreateThread(nullptr, 0, WaitOnEvent, manual, 0, nullptr);
    SleepMs(50);
    CHECK(SetEvent(manual));
    CHECK(WaitForSingleObject(waiter, 5000) == WAIT_OBJECT_0 && g_woken == 1);
    CloseHandle(waiter);

    // PulseEvent on a manual-reset event releases every waiter and leaves the event clear
    CHECK(ResetEvent(manual));
    g_woken = 0;
    HANDLE w[3];
    for (HANDLE &h : w)
        h = CreateThread(nullptr, 0, WaitOnEvent, manual, 0, nullptr);
    SleepMs(150);
    CHECK(PulseEvent(manual));
    CHECK(WaitForMultipleObjects(3, w, TRUE, 5000) == WAIT_OBJECT_0 && g_woken == 3);
    CHECK(WaitForSingleObject(manual, 0) == WAIT_TIMEOUT);
    for (HANDLE h : w)
        CloseHandle(h);

    // ...and on an auto-reset event exactly one
    g_woken = 0;
    HANDLE pulsed = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    HANDLE a[3];
    for (HANDLE &h : a)
        h = CreateThread(nullptr, 0, WaitOnEvent, pulsed, 0, nullptr);
    SleepMs(150);
    CHECK(PulseEvent(pulsed));
    SleepMs(150);
    CHECK(g_woken == 1);
    CHECK(SetEvent(pulsed));
    SleepMs(100);
    CHECK(SetEvent(pulsed));
    CHECK(WaitForMultipleObjects(3, a, TRUE, 5000) == WAIT_OBJECT_0 && g_woken == 3);
    for (HANDLE h : a)
        CloseHandle(h);
    CloseHandle(pulsed);
    CloseHandle(manual);
    CloseHandle(autoEvent);
}

static DWORD TryMutex(LPVOID h) { return WaitForSingleObject((HANDLE)h, 0); }
static DWORD AbandonMutex(LPVOID h)
{
    WaitForSingleObject((HANDLE)h, INFINITE);
    return 0; // exits while owning the mutex
}

static void TestMutexAndSemaphore()
{
    HANDLE m = CreateMutexA(nullptr, FALSE, nullptr);
    CHECK(WaitForSingleObject(m, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(m, 0) == WAIT_OBJECT_0); // recursive for the owner
    HANDLE t = CreateThread(nullptr, 0, TryMutex, m, 0, nullptr);
    CHECK(WaitForSingleObject(t, 5000) == WAIT_OBJECT_0);
    DWORD code = 0;
    GetExitCodeThread(t, &code);
    CHECK(code == WAIT_TIMEOUT); // another thread cannot take it
    CloseHandle(t);
    CHECK(ReleaseMutex(m) && ReleaseMutex(m));
    CHECK(!ReleaseMutex(m) && GetLastError() == 288); // ERROR_NOT_OWNER

    HANDLE abandoner = CreateThread(nullptr, 0, AbandonMutex, m, 0, nullptr);
    CHECK(WaitForSingleObject(abandoner, 5000) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(m, 1000) == WAIT_ABANDONED); // the owner exited without releasing it
    CHECK(ReleaseMutex(m));
    CloseHandle(abandoner);
    CloseHandle(m);

    m = CreateMutexA(nullptr, FALSE, nullptr);
    DWORD foreignResult = WAIT_FAILED;
    std::thread foreignOwner([&] { foreignResult = WaitForSingleObject(m, 0); });
    foreignOwner.join();
    CHECK(foreignResult == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(m, 0) == WAIT_ABANDONED);
    CHECK(ReleaseMutex(m) && CloseHandle(m));

    // Ownership outlives the last handle until the owner exits.
    HANDLE closedByOwner = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        const HANDLE owned = CreateMutexA(nullptr, TRUE, nullptr);
        if (!owned || WaitForSingleObject(owned, 0) != WAIT_OBJECT_0)
            return 1;
        return CloseHandle(owned) ? 0 : 2;
    }, nullptr, 0, nullptr);
    CHECK(closedByOwner && WaitForSingleObject(closedByOwner, 5000) == WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(closedByOwner, &code) && code == 0 && CloseHandle(closedByOwner));

    HANDLE s = CreateSemaphoreA(nullptr, 1, 3, nullptr);
    CHECK(WaitForSingleObject(s, 0) == WAIT_OBJECT_0 && WaitForSingleObject(s, 0) == WAIT_TIMEOUT);
    LONG previous = -1;
    CHECK(ReleaseSemaphore(s, 2, &previous) && previous == 0);
    CHECK(!ReleaseSemaphore(s, 2, nullptr) && GetLastError() == 298); // would exceed the maximum
    CHECK(WaitForSingleObject(s, 0) == WAIT_OBJECT_0 && WaitForSingleObject(s, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(s, 0) == WAIT_TIMEOUT);
    CloseHandle(s);

    // WaitForMultipleObjects: any returns the index, all needs everything
    HANDLE e0 = CreateEventA(nullptr, TRUE, FALSE, nullptr), e1 = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE both[2] = {e0, e1};
    CHECK(WaitForMultipleObjects(2, both, FALSE, 0) == WAIT_TIMEOUT);
    SetEvent(e1);
    CHECK(WaitForMultipleObjects(2, both, FALSE, 0) == WAIT_OBJECT_0 + 1);
    CHECK(WaitForMultipleObjects(2, both, TRUE, 0) == WAIT_TIMEOUT);
    SetEvent(e0);
    CHECK(WaitForMultipleObjects(2, both, TRUE, 0) == WAIT_OBJECT_0);
    CHECK(SignalObjectAndWait(e0, e1, 0, FALSE) == WAIT_OBJECT_0);
    CloseHandle(e0);
    CloseHandle(e1);
}

// ---- threads ------------------------------------------------------------------------------------------------------
static std::atomic<int> g_ran{0};
static std::atomic<unsigned long long> g_counter{0};
static std::atomic<bool> g_stop{false};

static DWORD ReturnParam(LPVOID p)
{
    ++g_ran;
    return (DWORD)(uintptr_t)p;
}

static DWORD CountForever(LPVOID)
{
    while (!g_stop)
        ++g_counter;
    return 0;
}

static void TestThreads()
{
    const SIZE_T overflowStack = std::numeric_limits<SIZE_T>::max() / 2 + 1;
    CHECK(!CreateThread(nullptr, overflowStack, ReturnParam, nullptr, 0, nullptr) && GetLastError() == 87);
    CHECK(!CreateThread(nullptr, 0, nullptr, nullptr, 0, nullptr) && GetLastError() == 87);
    DWORD id = 0;
    HANDLE t = CreateThread(nullptr, 0, ReturnParam, (LPVOID)(uintptr_t)42, 0, &id);
    CHECK(t && id != 0 && id != GetCurrentThreadId());
    CHECK(WaitForSingleObject(t, 5000) == WAIT_OBJECT_0);
    DWORD code = 0;
    CHECK(GetExitCodeThread(t, &code) && code == 42 && GetThreadId(t) == id);
    CloseHandle(t);

    g_ran = 0;
    HANDLE suspended = CreateThread(nullptr, 0, ReturnParam, (LPVOID)(uintptr_t)5, CREATE_SUSPENDED, nullptr);
    SleepMs(100);
    CHECK(g_ran == 0);                         // it has not run
    CHECK(ResumeThread(suspended) == 1);       // previous suspend count
    CHECK(WaitForSingleObject(suspended, 5000) == WAIT_OBJECT_0 && g_ran == 1);
    CloseHandle(suspended);

    // SuspendThread stops a running thread; ResumeThread lets it go on
    g_stop = false;
    g_counter = 0;
    HANDLE worker = CreateThread(nullptr, 0, CountForever, nullptr, 0, nullptr);
    SleepMs(50);
    CHECK(SuspendThread(worker) == 0);
    const unsigned long long frozen = g_counter.load();
    SleepMs(100);
    CHECK(g_counter.load() == frozen);
    CHECK(ResumeThread(worker) == 1);
    SleepMs(100);
    CHECK(g_counter.load() > frozen);

    // handles to the same thread by other routes
    HANDLE opened = OpenThread(THREAD_ALL_ACCESS, FALSE, GetThreadId(worker));
    CHECK(opened && GetThreadId(opened) == GetThreadId(worker));
    HANDLE self = nullptr;
    CHECK(DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, 0));
    CHECK(GetThreadId(self) == GetCurrentThreadId());
    DWORD_PTR affinity = SetThreadAffinityMask(worker, ~(DWORD_PTR)0 >> 1); // returns the previous mask
    CHECK(affinity != 0);
    CHECK(SetThreadPriority(worker, THREAD_PRIORITY_BELOW_NORMAL) && GetThreadPriority(worker) == THREAD_PRIORITY_BELOW_NORMAL);
    CHECK(SetThreadDescriptionA(worker, "w32_worker"));

    // a toolhelp snapshot lists this process's threads
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    CHECK(snapshot != INVALID_HANDLE_VALUE);
    THREADENTRY32 entry;
    entry.dwSize = sizeof(entry);
    bool sawSelf = false, sawWorker = false;
    for (BOOL ok = Thread32First(snapshot, &entry); ok; ok = Thread32Next(snapshot, &entry))
    {
        sawSelf |= entry.th32ThreadID == GetCurrentThreadId();
        sawWorker |= entry.th32ThreadID == GetThreadId(worker);
        CHECK(entry.th32OwnerProcessID == GetCurrentProcessId());
    }
    CHECK(sawSelf && sawWorker && GetLastError() == 18);
    CloseHandle(snapshot);

    g_stop = true;
    CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0);
    CloseHandle(worker);
    CloseHandle(opened);
    CloseHandle(self);
}

static DWORD NameThread(LPVOID)
{
    const ULONG_PTR args[4] = {0x1000, (ULONG_PTR) "named_worker", (ULONG_PTR)-1, 0};
    RaiseException(0x406D1388, 0, 4, args); // the MSVC "name this thread" convention
    char name[32] = "";
    pthread_getname_np(pthread_self(), name, sizeof(name));
    return strcmp(name, "named_worker") == 0 ? 1 : 0;
}

static void TestThreadNaming()
{
    HANDLE t = CreateThread(nullptr, 0, NameThread, nullptr, 0, nullptr);
    CHECK(WaitForSingleObject(t, 5000) == WAIT_OBJECT_0);
    DWORD code = 0;
    GetExitCodeThread(t, &code);
    CHECK(code == 1);
    CloseHandle(t);
}

// ---- critical sections, SRW locks, condition variables, TLS -------------------------------------------------------
static CRITICAL_SECTION g_cs;
static DWORD TryCs(LPVOID)
{
    if (!TryEnterCriticalSection(&g_cs))
        return 0;
    LeaveCriticalSection(&g_cs);
    return 1;
}

static SRWLOCK g_srw = SRWLOCK_INIT;
static int g_shared = 0;
static DWORD SrwWriter(LPVOID)
{
    for (int i = 0; i < 20000; ++i)
    {
        AcquireSRWLockExclusive(&g_srw);
        ++g_shared;
        ReleaseSRWLockExclusive(&g_srw);
    }
    return 0;
}

static CONDITION_VARIABLE g_cv = CONDITION_VARIABLE_INIT;
static CRITICAL_SECTION g_cvLock;
static bool g_ready = false;
static DWORD CvConsumer(LPVOID)
{
    EnterCriticalSection(&g_cvLock);
    while (!g_ready)
        SleepConditionVariableCS(&g_cv, &g_cvLock, 5000);
    const DWORD result = g_ready ? 1 : 0;
    LeaveCriticalSection(&g_cvLock);
    return result;
}

static DWORD TlsReader(LPVOID index) { return TlsGetValue((DWORD)(uintptr_t)index) == nullptr ? 1 : 0; }

static void TestLocks()
{
    InitializeCriticalSection(&g_cs);
    EnterCriticalSection(&g_cs);
    EnterCriticalSection(&g_cs); // recursive
    HANDLE t = CreateThread(nullptr, 0, TryCs, nullptr, 0, nullptr);
    WaitForSingleObject(t, 5000);
    DWORD code = 7;
    GetExitCodeThread(t, &code);
    CHECK(code == 0);
    CloseHandle(t);
    LeaveCriticalSection(&g_cs);
    LeaveCriticalSection(&g_cs);
    t = CreateThread(nullptr, 0, TryCs, nullptr, 0, nullptr);
    WaitForSingleObject(t, 5000);
    GetExitCodeThread(t, &code);
    CHECK(code == 1);
    CloseHandle(t);
    DeleteCriticalSection(&g_cs);

    // many exclusive writers keep the count exact
    HANDLE w[4];
    for (HANDLE &h : w)
        h = CreateThread(nullptr, 0, SrwWriter, nullptr, 0, nullptr);
    CHECK(WaitForMultipleObjects(4, w, TRUE, 20000) == WAIT_OBJECT_0);
    CHECK(g_shared == 4 * 20000);
    for (HANDLE h : w)
        CloseHandle(h);
    AcquireSRWLockShared(&g_srw);
    CHECK(TryAcquireSRWLockShared(&g_srw) && !TryAcquireSRWLockExclusive(&g_srw)); // readers share, writers wait
    ReleaseSRWLockShared(&g_srw);
    ReleaseSRWLockShared(&g_srw);
    CHECK(TryAcquireSRWLockExclusive(&g_srw));
    ReleaseSRWLockExclusive(&g_srw);

    InitializeCriticalSection(&g_cvLock);
    HANDLE consumer = CreateThread(nullptr, 0, CvConsumer, nullptr, 0, nullptr);
    SleepMs(100);
    EnterCriticalSection(&g_cvLock);
    g_ready = true;
    LeaveCriticalSection(&g_cvLock);
    WakeAllConditionVariable(&g_cv);
    CHECK(WaitForSingleObject(consumer, 5000) == WAIT_OBJECT_0);
    GetExitCodeThread(consumer, &code);
    CHECK(code == 1);
    CloseHandle(consumer);
    EnterCriticalSection(&g_cvLock);
    CHECK(!SleepConditionVariableCS(&g_cv, &g_cvLock, 50) && GetLastError() == 1460); // times out
    LeaveCriticalSection(&g_cvLock);

    struct sigaction handler{}, previous{};
    handler.sa_handler = RecordDebugSignal;
    sigemptyset(&handler.sa_mask);
    CHECK(sigaction(SIGUSR1, &handler, &previous) == 0);
    g_debugSignal = 0;
    const pthread_t waitingThread = pthread_self();
    std::atomic<bool> done{false};
    EnterCriticalSection(&g_cvLock);
    std::thread interrupt([&] {
        // Acquire the lock after SleepConditionVariableCS releases it.
        EnterCriticalSection(&g_cvLock);
        LeaveCriticalSection(&g_cvLock);
        while (!done.load())
        {
            Sleep(2);
            pthread_kill(waitingThread, SIGUSR1);
        }
    });
    const DWORD before = GetTickCount();
    const BOOL signaled = SleepConditionVariableCS(&g_cv, &g_cvLock, 50);
    const DWORD elapsed = GetTickCount() - before;
    const DWORD error = GetLastError();
    LeaveCriticalSection(&g_cvLock);
    done.store(true);
    interrupt.join();
    CHECK(g_debugSignal == SIGUSR1);
    CHECK(sigaction(SIGUSR1, &previous, nullptr) == 0);
    CHECK(!signaled && error == 1460 && elapsed >= 45);
    DeleteCriticalSection(&g_cvLock);

    const DWORD index = TlsAlloc();
    CHECK(index != TLS_OUT_OF_INDEXES);
    CHECK(TlsGetValue(index) == nullptr && TlsSetValue(index, (LPVOID)0x1234) && TlsGetValue(index) == (LPVOID)0x1234);
    t = CreateThread(nullptr, 0, TlsReader, (LPVOID)(uintptr_t)index, 0, nullptr);
    WaitForSingleObject(t, 5000);
    GetExitCodeThread(t, &code);
    CHECK(code == 1); // slots are per thread
    CloseHandle(t);

    struct TlsReuse
    {
        DWORD index;
        HANDLE stored, reallocated;
    } reuse{index, CreateEventA(nullptr, TRUE, FALSE, nullptr), CreateEventA(nullptr, TRUE, FALSE, nullptr)};
    CHECK(reuse.stored && reuse.reallocated);
    t = CreateThread(nullptr, 0, [](LPVOID data) -> DWORD {
        const auto &reuse = *static_cast<TlsReuse *>(data);
        if (!TlsSetValue(reuse.index, data) || !SetEvent(reuse.stored) ||
            WaitForSingleObject(reuse.reallocated, 5000) != WAIT_OBJECT_0)
            return 1;
        SetLastError(99);
        return TlsGetValue(reuse.index) == nullptr && GetLastError() == 0 ? 0 : 2;
    }, &reuse, 0, nullptr);
    CHECK(t && WaitForSingleObject(reuse.stored, 5000) == WAIT_OBJECT_0);
    CHECK(TlsFree(index) && !TlsFree(index));
    CHECK(TlsAlloc() == index && TlsGetValue(index) == nullptr);
    CHECK(SetEvent(reuse.reallocated) && WaitForSingleObject(t, 5000) == WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(t, &code) && code == 0);
    CHECK(CloseHandle(t) && CloseHandle(reuse.stored) && CloseHandle(reuse.reallocated) && TlsFree(index));
}

// ---- time ---------------------------------------------------------------------------------------------------------
static void TestTime()
{
    LARGE_INTEGER a, b, f;
    CHECK(QueryPerformanceFrequency(&f) && f.QuadPart > 0);
    CHECK(QueryPerformanceCounter(&a));
    Sleep(30);
    CHECK(QueryPerformanceCounter(&b) && b.QuadPart > a.QuadPart);
    CHECK((b.QuadPart - a.QuadPart) * 1000 / f.QuadPart >= 25);
    const DWORD t0 = GetTickCount();
    Sleep(60);
    CHECK(GetTickCount() - t0 >= 50 && timeGetTime() >= t0);
    CHECK(timeBeginPeriod(1) == TIMERR_NOERROR && timeEndPeriod(1) == TIMERR_NOERROR);

    // 2001-09-09 01:46:40.500 UTC is Unix time 1,000,000,000.5
    const SYSTEMTIME st = {2001, 9, 0, 9, 1, 46, 40, 500};
    FILETIME ft;
    CHECK(SystemTimeToFileTime(&st, &ft));
    const unsigned long long ticks = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    CHECK(ticks == (1000000000ull + 11644473600ull) * 10000000ull + 5000000ull);
    SYSTEMTIME back;
    CHECK(FileTimeToSystemTime(&ft, &back));
    CHECK(back.wYear == 2001 && back.wMonth == 9 && back.wDay == 9 && back.wHour == 1 && back.wMinute == 46 &&
          back.wSecond == 40 && back.wMilliseconds == 500 && back.wDayOfWeek == 0); // a Sunday
    const SYSTEMTIME bad = {2001, 13, 0, 1, 0, 0, 0, 0};
    CHECK(!SystemTimeToFileTime(&bad, &ft));
    FILETIME later = ft;
    later.dwLowDateTime += 1;
    CHECK(CompareFileTime(&ft, &later) == -1 && CompareFileTime(&later, &ft) == 1 && CompareFileTime(&ft, &ft) == 0);
    SYSTEMTIME now;
    GetSystemTime(&now);
    CHECK(now.wYear >= 2024);

    const __time64_t unixTime = 1000000000;
    struct tm *g = _gmtime64(&unixTime);
    CHECK(g && g->tm_year == 101 && g->tm_mon == 8 && g->tm_mday == 9 && g->tm_hour == 1 && g->tm_min == 46);
    struct tm out;
    CHECK(_gmtime64_s(&out, &unixTime) == 0 && out.tm_sec == 40);
    char *text = _ctime64(&unixTime);
    CHECK(text && text[strlen(text) - 1] == '\n');
    CHECK(_time64(nullptr) > 1700000000);
}

// ---- files --------------------------------------------------------------------------------------------------------
static std::string g_root;
static std::atomic<int> g_completions{0};
static DWORD g_completionBytes = 0;
static DWORD g_completionError = 99;

static void CompletionRoutine(DWORD error, DWORD bytes, LPOVERLAPPED)
{
    g_completionError = error;
    g_completionBytes = bytes;
    ++g_completions;
}

static std::string Win(const std::string &relative)
{
    std::string p = g_root + "/" + relative;
    for (char &c : p)
        if (c == '/')
            c = '\\';
    return p;
}

static void TestFiles()
{
    CHECK(tlGetFreeMemory() > 0);
    char templ[] = "/tmp/w32test.XXXXXX";
    CHECK(mkdtemp(templ));
    g_root = templ;

    CHECK(CreateDirectoryA(Win("Data").c_str(), nullptr));
    CHECK(!CreateDirectoryA(Win("Data").c_str(), nullptr) && GetLastError() == 183);
    CHECK(CreateDirectoryA(Win("Data\\Sub").c_str(), nullptr));

    // create with backslashes and mixed case, find it again under a different case and separator
    HANDLE f = CreateFileA(Win("Data\\Sub\\File.TXT").c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(f != INVALID_HANDLE_VALUE);
    const char payload[] = "0123456789abcdef";
    DWORD n = 0;
    CHECK(WriteFile(f, payload, 16, &n, nullptr) && n == 16);
    CHECK(GetFileSize(f, nullptr) == 16);
    CHECK(SetFilePointer(f, 4, nullptr, FILE_BEGIN) == 4);
    char buf[32] = {};
    CHECK(ReadFile(f, buf, 4, &n, nullptr) && n == 4 && memcmp(buf, "4567", 4) == 0);
    CHECK(SetFilePointer(f, -2, nullptr, FILE_END) == 14);
    CHECK(SetFilePointer(f, 8, nullptr, FILE_BEGIN) == 8 && SetEndOfFile(f) && GetFileSize(f, nullptr) == 8);
    CHECK(ReadFile(f, buf, 4, &n, nullptr) && n == 0); // at the end of the file: success with zero bytes
    FILETIME created, accessed, written;
    CHECK(GetFileTime(f, &created, &accessed, &written));
    CloseHandle(f);

    const std::string lower = g_root + "\\data/sub\\file.txt";
    CHECK(GetFileAttributesA(lower.c_str()) != INVALID_FILE_ATTRIBUTES);
    CHECK((GetFileAttributesA(Win("Data").c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0);
    CHECK(GetFileAttributesA(Win("nothing").c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == 2);
    CHECK(CreateFileA(Win("Data\\Sub\\file.txt").c_str(), GENERIC_READ, 0, nullptr, CREATE_NEW, 0, nullptr) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == 80); // ERROR_FILE_EXISTS
    CHECK(CreateFileA(Win("Data\\Nope\\x.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == 2 || GetLastError() == 3);
    f = CreateFileA(lower.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
    CHECK(f != INVALID_HANDLE_VALUE && GetLastError() == 183); // opened an existing file: success with ERROR_ALREADY_EXISTS
    WIN32_FILE_ATTRIBUTE_DATA info;
    CHECK(GetFileAttributesExA(lower.c_str(), GetFileExInfoStandard, &info) && info.nFileSizeLow == 8);

    // overlapped read at an offset, and its completion routine through an alertable wait
    HANDLE ov = CreateFileA(lower.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    OVERLAPPED o = {};
    o.Offset = 2;
    CHECK(ReadFile(ov, buf, 4, &n, &o) && n == 4 && memcmp(buf, "2345", 4) == 0);
    DWORD transferred = 0;
    CHECK(GetOverlappedResult(ov, &o, &transferred, FALSE) && transferred == 4);
    OVERLAPPED async = {};
    async.Offset = 1;
    g_completions = 0;
    CHECK(ReadFileEx(ov, buf, 3, &async, CompletionRoutine));
    CHECK(g_completions == 0);                         // delivered only from an alertable wait
    CHECK(SleepEx(10, TRUE) == WAIT_IO_COMPLETION);
    CHECK(g_completions == 1 && g_completionBytes == 3 && g_completionError == 0 && memcmp(buf, "123", 3) == 0);
    OVERLAPPED past = {};
    past.Offset = 100;
    CHECK(!ReadFile(ov, buf, 4, &n, &past) && GetLastError() == 38 && n == 0); // ERROR_HANDLE_EOF
    CHECK(ReadFileEx(ov, buf, 4, &past, CompletionRoutine));
    CHECK(SleepEx(10, TRUE) == WAIT_IO_COMPLETION);
    CHECK(g_completions == 2 && g_completionBytes == 0 && g_completionError == 38);
    OVERLAPPED offLimit{};
    offLimit.Offset = 0xfffffffeu;
    offLimit.OffsetHigh = 0x7fffffffu;
    CHECK(!ReadFile(ov, buf, 4, &n, &offLimit) && GetLastError() == 87 && n == 0);
    CHECK(!GetOverlappedResult(ov, &offLimit, &transferred, FALSE) && GetLastError() == 87 && transferred == 0);
    CHECK(!ReadFileEx(ov, buf, 4, &offLimit, CompletionRoutine) && GetLastError() == 87);
    CHECK(SleepEx(0, TRUE) == 0 && g_completions == 2);
    CHECK(!ReadFileEx(f, buf, 4, &async, CompletionRoutine) && GetLastError() == 87);
    CHECK(SleepEx(0, TRUE) == 0 && g_completions == 2);
    CloseHandle(ov);
    CloseHandle(f);

    const std::string prefix = g_root + "/Data/";
    tlSetFileServerRootPC(prefix.c_str());
    tlFileBuf toolkitFile{};
    CHECK(tlReadFile("sub/file.txt", &toolkitFile, 16, 0) && toolkitFile.Size == 8);
    CHECK(memcmp(toolkitFile.Buf, payload, toolkitFile.Size) == 0);
    tlReleaseFile(&toolkitFile);
    CHECK(!toolkitFile.Buf && !toolkitFile.Size);
    CHECK(tlReadFile((prefix + "Sub/File.TXT").c_str(), &toolkitFile, 0, 0) && toolkitFile.Size == 8);
    tlReleaseFile(&toolkitFile);
    CHECK(!tlReadFile(std::string(512, 'a').c_str(), &toolkitFile, 16, 2) && !toolkitFile.Buf);
    tlSetFileServerRootPC("");

    // Use a sparse file to exercise both offset words without allocating 4 GiB.
    const std::string sparsePath = Win("sparse.dat");
    f = CreateFileA(sparsePath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    CHECK(f != INVALID_HANDLE_VALUE);
    OVERLAPPED invalidWrite{};
    invalidWrite.OffsetHigh = 0x80000000u;
    CHECK(!WriteFile(f, payload, 1, &n, &invalidWrite) && GetLastError() == 87 && n == 0);
    CHECK(!GetOverlappedResult(f, &invalidWrite, &transferred, FALSE) && GetLastError() == 87 && transferred == 0);
    LONG offsetHigh = 1;
    CHECK(SetFilePointer(f, 6, &offsetHigh, FILE_BEGIN) == 6 && offsetHigh == 1);
    CHECK(WriteFile(f, payload, 1, &n, nullptr) && n == 1);
    DWORD sizeHigh = 0;
    CHECK(GetFileSize(f, &sizeHigh) == 7 && sizeHigh == 1);
    tlFileBuf oversized{};
    CHECK(!tlReadFile(sparsePath.c_str(), &oversized, 16, 2) && !oversized.Buf && !oversized.Size);
    offsetHigh = -1;
    CHECK(SetFilePointer(f, -1, &offsetHigh, FILE_END) == 6 && offsetHigh == 1);
    CHECK(ReadFile(f, buf, 1, &n, nullptr) && n == 1 && buf[0] == payload[0]);
    offsetHigh = -1;
    CHECK(SetFilePointer(f, -1, &offsetHigh, FILE_BEGIN) == INVALID_SET_FILE_POINTER && GetLastError() == 131);
    CHECK(SetFilePointer(f, 0, nullptr, FILE_CURRENT) == INVALID_SET_FILE_POINTER && GetLastError() == 87);
    CHECK(SetFilePointer(f, 0, nullptr, FILE_BEGIN) == 0);
    CHECK(SetFilePointer(f, 0, nullptr, FILE_END) == INVALID_SET_FILE_POINTER && GetLastError() == 87);
    LARGE_INTEGER unchanged{};
    CHECK(SetFilePointerEx(f, {}, &unchanged, FILE_CURRENT) && unchanged.QuadPart == 0);
    offsetHigh = 0;
    CHECK(SetFilePointer(f, -1, &offsetHigh, FILE_BEGIN) == INVALID_SET_FILE_POINTER && GetLastError() == 0);
    CHECK(CloseHandle(f) && DeleteFileA(sparsePath.c_str()));

    // enumeration: Windows wildcard rules, name order, "." and ".." first
    for (const char *name : {"a.txt", "B.TXT", "c.dat"})
    {
        HANDLE h = CreateFileA(Win(std::string("Data\\") + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        CloseHandle(h);
    }
    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA(Win("Data\\*.txt").c_str(), &fd);
    CHECK(find != INVALID_HANDLE_VALUE && strcmp(fd.cFileName, "a.txt") == 0);
    CHECK(FindNextFileA(find, &fd) && strcmp(fd.cFileName, "B.TXT") == 0);
    CHECK(!FindNextFileA(find, &fd) && GetLastError() == 18);
    CHECK(FindClose(find));
    find = FindFirstFileA(Win("Data\\*.*").c_str(), &fd);
    CHECK(find != INVALID_HANDLE_VALUE && strcmp(fd.cFileName, ".") == 0 && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
    int entries = 1;
    while (FindNextFileA(find, &fd))
        ++entries;
    CHECK(entries == 6); // ".", "..", "a.txt", "B.TXT", "c.dat", "Sub"
    FindClose(find);
    CHECK(FindFirstFileA(Win("Data\\*.zzz").c_str(), &fd) == INVALID_HANDLE_VALUE && GetLastError() == 2);
    CHECK(FindFirstFileA(Win("Missing\\*").c_str(), &fd) == INVALID_HANDLE_VALUE && GetLastError() == 3);
    struct _finddata_t cd;
    const intptr_t cf = _findfirst((g_root + "/Data/*.dat").c_str(), &cd);
    CHECK(cf != -1 && strcmp(cd.name, "c.dat") == 0 && _findnext(cf, &cd) == -1 && _findclose(cf) == 0);

    // copy, move, delete, attributes
    CHECK(!CopyFileA(lower.c_str(), Win("data\\sub\\FILE.txt").c_str(), FALSE));
    const std::string fileAlias = g_root + "/Data/Sub/alias.txt";
    CHECK(link((g_root + "/Data/Sub/File.TXT").c_str(), fileAlias.c_str()) == 0);
    CHECK(!CopyFileA(lower.c_str(), fileAlias.c_str(), FALSE));
    f = CreateFileA(lower.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(f != INVALID_HANDLE_VALUE && ReadFile(f, buf, sizeof(buf), &n, nullptr) && n == 8 &&
          memcmp(buf, payload, n) == 0 && CloseHandle(f));
    CHECK(DeleteFileA(fileAlias.c_str()));
    CHECK(CopyFileA(Win("Data\\a.txt").c_str(), Win("Data\\copy.txt").c_str(), TRUE));
    CHECK(!CopyFileA(Win("Data\\a.txt").c_str(), Win("Data\\copy.txt").c_str(), TRUE) && GetLastError() == 80);
    CHECK(!MoveFileA(Win("Data\\copy.txt").c_str(), Win("Data\\a.txt").c_str()) && GetLastError() == 183);
    CHECK(MoveFileExA(Win("Data\\copy.txt").c_str(), Win("Data\\a.txt").c_str(), MOVEFILE_REPLACE_EXISTING));
    CHECK(SetFileAttributesA(Win("Data\\a.txt").c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK((GetFileAttributesA(Win("Data\\a.txt").c_str()) & FILE_ATTRIBUTE_READONLY) != 0);
    CHECK(SetFileAttributesA(Win("Data\\a.txt").c_str(), FILE_ATTRIBUTE_NORMAL));
    CHECK((GetFileAttributesA(Win("Data\\a.txt").c_str()) & FILE_ATTRIBUTE_READONLY) == 0);
    CHECK(_mkdir(Win("Data\\Made").c_str()) == 0 && RemoveDirectoryA(Win("Data\\Made").c_str()));
    CHECK(!RemoveDirectoryA(Win("Data").c_str()) && GetLastError() == 145); // not empty

    // path names
    char full[512];
    char *part = nullptr;
    CHECK(GetFullPathNameA("a\\..\\b\\.\\c.txt", sizeof(full), full, &part) > 0);
    CHECK(part && strcmp(part, "c.txt") == 0 && strstr(full, "/b/c.txt") && !strstr(full, ".."));
    char cwd[512];
    CHECK(GetCurrentDirectoryA(sizeof(cwd), cwd) > 0 && cwd[0] == '/');
    // Relative directory spellings can refer to different directories with the same mtime.
    const std::string alternate = g_root + "/Alternate";
    CHECK(mkdir(alternate.c_str(), 0700) == 0);
    const std::string secondName = alternate + "/dAtA";
    CHECK(mkdir(secondName.c_str(), 0700) == 0);
    const timespec matchingTimes[] = {{1000000000, 0}, {1000000000, 0}};
    CHECK(utimensat(AT_FDCWD, g_root.c_str(), matchingTimes, 0) == 0);
    CHECK(utimensat(AT_FDCWD, alternate.c_str(), matchingTimes, 0) == 0);
    CHECK(SetCurrentDirectoryA(g_root.c_str()) && GetFileAttributesA("data") != INVALID_FILE_ATTRIBUTES);
    const auto firstTemporary = g_root + "/temporary.dat";
    const auto secondTemporary = alternate + "/temporary.dat";
    HANDLE temporary = CreateFileA("temporary.dat", GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                   FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    CHECK(temporary != INVALID_HANDLE_VALUE && access(firstTemporary.c_str(), F_OK) == 0);
    CHECK(SetCurrentDirectoryA(alternate.c_str()) && GetFileAttributesA("data") != INVALID_FILE_ATTRIBUTES);
    HANDLE unrelated = CreateFileA("temporary.dat", GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    CHECK(unrelated != INVALID_HANDLE_VALUE && CloseHandle(unrelated));
    CHECK(CloseHandle(temporary) && access(firstTemporary.c_str(), F_OK) != 0 && access(secondTemporary.c_str(), F_OK) == 0);
    CHECK(SetCurrentDirectoryA(cwd));

    temporary = CreateFileA(firstTemporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                            FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    CHECK(temporary != INVALID_HANDLE_VALUE && unlink(firstTemporary.c_str()) == 0);
    unrelated = CreateFileA(firstTemporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    CHECK(unrelated != INVALID_HANDLE_VALUE && CloseHandle(unrelated));
    CHECK(CloseHandle(temporary) && access(firstTemporary.c_str(), F_OK) == 0);
    char tmp[256];
    CHECK(GetTempPathA(sizeof(tmp), tmp) > 0 && tmp[strlen(tmp) - 1] == '/');

    // Asset paths can mix UTF-8 filenames with case-insensitive ASCII directory names.
    const std::string utf8Path = Win("data\\Sub\\caf\xc3\xa9_\xe9\x9b\xaa.dat");
    f = CreateFileA(utf8Path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    CHECK(f != INVALID_HANDLE_VALUE && WriteFile(f, payload, 4, &n, nullptr) && n == 4 && CloseHandle(f));
    wchar_t widePath[512];
    CHECK(MultiByteToWideChar(CP_UTF8, 0, utf8Path.c_str(), -1, widePath, sizeof(widePath) / sizeof(widePath[0])) > 0);
    f = CreateFileW(widePath, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(f != INVALID_HANDLE_VALUE && ReadFile(f, buf, 4, &n, nullptr) && n == 4 &&
          memcmp(buf, payload, n) == 0 && CloseHandle(f));
    find = FindFirstFileA(Win("Data\\sub\\*.dat").c_str(), &fd);
    CHECK(find != INVALID_HANDLE_VALUE && strcmp(fd.cFileName, "caf\xc3\xa9_\xe9\x9b\xaa.dat") == 0 && FindClose(find));
    CHECK(DeleteFileA(utf8Path.c_str()));

    // known folders follow the XDG directories
    setenv("XDG_DATA_HOME", (g_root + "/xdg-data").c_str(), 1);
    setenv("XDG_DOCUMENTS_DIR", (g_root + "/xdg-docs").c_str(), 1);
    char folder[MAX_PATH];
    CHECK(SHGetFolderPathA(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, folder) == S_OK);
    CHECK(g_root + "/xdg-data" == folder && access(folder, F_OK) == 0);
    CHECK(SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, 0, folder) == S_OK && g_root + "/xdg-docs" == folder);
    setenv("XDG_DOCUMENTS_DIR", secondTemporary.c_str(), 1);
    CHECK(SHGetFolderPathA(nullptr, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, nullptr, 0, folder) != S_OK);

    // clean up the fixture tree
    std::string cmd = "rm -rf '" + g_root + "'";
    CHECK(system(cmd.c_str()) == 0);
}

// ---- memory -------------------------------------------------------------------------------------------------------
static void TestMemory()
{
    char *base = (char *)VirtualAlloc(nullptr, 1 << 20, MEM_RESERVE, PAGE_NOACCESS);
    CHECK(base && ((uintptr_t)base & 0xFFFF) == 0); // reserved on the 64 KiB allocation granularity
    MEMORY_BASIC_INFORMATION mbi;
    CHECK(VirtualQuery(base, &mbi, sizeof(mbi)) == sizeof(mbi) && mbi.State == MEM_RESERVE && mbi.AllocationBase == base);
    CHECK(VirtualAlloc(base, 65536, MEM_COMMIT, PAGE_READWRITE) == base);
    memset(base, 0xAB, 65536);
    CHECK(VirtualQuery(base, &mbi, sizeof(mbi)) && mbi.State == MEM_COMMIT && mbi.Protect == PAGE_READWRITE && mbi.RegionSize >= 65536);
    DWORD old = 0;
    CHECK(VirtualProtect(base, 4096, PAGE_READONLY, &old) && old == PAGE_READWRITE);
    CHECK(VirtualQuery(base, &mbi, sizeof(mbi)) && mbi.Protect == PAGE_READONLY);
    CHECK(VirtualProtect(base, 4096, PAGE_READWRITE, &old) && old == PAGE_READONLY);

    constexpr SIZE_T maxSize = std::numeric_limits<SIZE_T>::max();
    CHECK(VirtualAlloc(base + 1, maxSize, MEM_COMMIT, PAGE_NOACCESS) == nullptr);
    CHECK(VirtualAlloc(base + 1, maxSize, MEM_RESET, PAGE_NOACCESS) == nullptr);
    CHECK(!VirtualProtect(base + 1, maxSize, PAGE_NOACCESS, &old));
    CHECK(!VirtualFree(base + 1, maxSize, MEM_DECOMMIT));
    CHECK(base[0] == static_cast<char>(0xAB) && base[65535] == static_cast<char>(0xAB));
    CHECK(VirtualQuery(base, &mbi, sizeof(mbi)) && mbi.Protect == PAGE_READWRITE);
    CHECK(VirtualAlloc(nullptr, maxSize, MEM_RESERVE, PAGE_NOACCESS) == nullptr);
    CHECK(VirtualAlloc(nullptr, maxSize & ~(SIZE_T(65536) - 1), MEM_RESERVE, PAGE_NOACCESS) == nullptr);

    CHECK(VirtualFree(base, 65536, MEM_DECOMMIT));
    CHECK(VirtualAlloc(base, 65536, MEM_COMMIT, PAGE_READWRITE) == base);
    bool zero = true;
    for (int i = 0; i < 65536; ++i)
        zero &= base[i] == 0;
    CHECK(zero); // a recommitted page is zero-filled
    CHECK(VirtualAlloc(base + (2 << 20), 4096, MEM_COMMIT, PAGE_READWRITE) == nullptr); // outside every reservation
    CHECK(!VirtualFree(base + 4096, 0, MEM_RELEASE)); // only the base releases a reservation
    const auto unalignedAddress = reinterpret_cast<uintptr_t>(base) + 1;
    CHECK(VirtualFree(base, 0, MEM_RELEASE));
    CHECK(!VirtualFree(base, 0, MEM_RELEASE));
    CHECK(VirtualQuery((void *)0x1000, &mbi, sizeof(mbi)) && mbi.State == 0x10000 /*MEM_FREE*/);
    CHECK(VirtualAlloc(reinterpret_cast<void *>(0x1000), 1, MEM_RESERVE, PAGE_READWRITE) == nullptr);
    // Use a recently released address to check that a fixed allocation returns its releasable base.
    void *fixed = VirtualAlloc(reinterpret_cast<void *>(unalignedAddress), 1, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(fixed == base && VirtualFree(fixed, 0, MEM_RELEASE));

    // Two adjacent reservations can be one Linux mapping but still have distinct allocation bases.
    char *first = static_cast<char *>(VirtualAlloc(base, 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    char *second = static_cast<char *>(VirtualAlloc(base + 65536, 65536, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    CHECK(first == base && second == base + 65536);
    CHECK(VirtualQuery(first, &mbi, sizeof(mbi)) && mbi.AllocationBase == first && mbi.RegionSize == 65536);
    CHECK(VirtualQuery(second, &mbi, sizeof(mbi)) && mbi.AllocationBase == second && mbi.RegionSize == 65536);
    CHECK(VirtualFree(second, 0, MEM_RELEASE) && VirtualFree(first, 0, MEM_RELEASE));

    void *direct = VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    CHECK(direct);
    memset(direct, 1, 8192);
    CHECK(VirtualFree(direct, 0, MEM_RELEASE));

    char *heap = (char *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 100);
    CHECK(heap && heap[0] == 0 && heap[99] == 0 && HeapSize(GetProcessHeap(), 0, heap) >= 100);
    heap = (char *)HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, heap, 400);
    CHECK(heap && heap[399] == 0 && HeapFree(GetProcessHeap(), 0, heap));

    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 40);
    char *locked = (char *)GlobalLock(g);
    CHECK(locked && GlobalSize(g) == 40 && locked[39] == 0);
    strcpy(locked, "clip");
    GlobalUnlock(g);
    CHECK(GlobalFree(g) == nullptr);
    CHECK(GlobalAlloc(GMEM_ZEROINIT, maxSize) == nullptr && GetLastError() == 8);

    void *aligned = _aligned_malloc(100, 64);
    CHECK(aligned && ((uintptr_t)aligned & 63) == 0);
    memcpy(aligned, "keep", 5);
    aligned = _aligned_realloc(aligned, 4000, 64);
    CHECK(aligned && ((uintptr_t)aligned & 63) == 0 && memcmp(aligned, "keep", 5) == 0 && _msize(aligned) >= 4000);
    CHECK(_aligned_realloc(aligned, maxSize, 64) == nullptr && errno == ENOMEM && memcmp(aligned, "keep", 5) == 0);
    _aligned_free(aligned);
    CHECK(_aligned_malloc(8, 3) == nullptr); // alignment must be a power of two

    MEMORYSTATUSEX ms = {};
    ms.dwLength = sizeof(ms);
    CHECK(GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys > (1ull << 28) && ms.ullAvailPhys <= ms.ullTotalPhys && ms.dwMemoryLoad <= 100);
    PROCESS_MEMORY_COUNTERS pmc = {};
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc)) && pmc.WorkingSetSize > 0 && pmc.PeakWorkingSetSize >= pmc.WorkingSetSize);
}

// ---- strings ------------------------------------------------------------------------------------------------------
static void TestStrings()
{
    const char *utf8 = "h\xC3\xA9llo \xE2\x9C\x93 \xF0\x9F\x98\x80";
    wchar_t wide[32];
    const int wideLength = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide, 32);
    CHECK(wideLength == 10 && wide[1] == 0xE9 && wide[6] == 0x2713 && wide[8] == 0x1F600 && wide[9] == 0);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0) == 10); // length query
    char back[32];
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, -1, back, 32, nullptr, nullptr) == (int)strlen(utf8) + 1 && strcmp(back, utf8) == 0);
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, -1, back, 4, nullptr, nullptr) == 0 && GetLastError() == 122);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "\xC3", 1, wide, 8) == 0 && GetLastError() == 1113); // truncated sequence

    char *message = nullptr;
    CHECK(FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, 2, 0,
                         (LPSTR)&message, 0, nullptr) > 0);
    CHECK(message && strncmp(message, "The system cannot find the file", 31) == 0);
    LocalFree(message);

    // MSVC wide printf: %s is a wide string, %S a narrow one, %hs narrow, %ls wide, I64 a 64-bit integer
    wchar_t formatted[64];
    CHECK(_snwprintf_s(formatted, 64, _TRUNCATE, L"%s=%d %S %hs %ls %I64d|%5.2f", L"wide", 5, "narrow", "half", L"lwide", 1234567890123ll, 2.5) > 0);
    CHECK(wcscmp(formatted, L"wide=5 narrow half lwide 1234567890123| 2.50") == 0);
    CHECK(_snwprintf_s(formatted, 64, 4, L"%s", L"truncated") == -1 || wcslen(formatted) <= 4); // count caps the output
    wchar_t tiny[4];
    CHECK(_snwprintf_s(tiny, 4, _TRUNCATE, L"%s", L"overflow") == -1);

    CLSID id;
    CHECK(CLSIDFromString(L"{00000000-0000-0000-C000-000000000046}", &id) == S_OK && memcmp(&id, &IID_IUnknown, sizeof(id)) == 0);
    CHECK(CLSIDFromString(L"{not a guid}", &id) != S_OK);
}

// ---- message queue ------------------------------------------------------------------------------------------------
static DWORD PostLater(LPVOID)
{
    Sleep(100);
    PostMessageA(nullptr, WM_USER + 9, 5, 6);
    return 0;
}

static void TestMessages()
{
    MSG msg;
    CHECK(!PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE));
    PostMessageA(nullptr, WM_USER + 1, 1, 11);
    PostMessageA(nullptr, WM_USER + 2, 2, 22);
    PostMessageA(nullptr, WM_USER + 3, 3, 33);
    CHECK(PeekMessageA(&msg, nullptr, WM_USER + 2, WM_USER + 2, PM_NOREMOVE) && msg.wParam == 2); // filter, leave queued
    CHECK(PeekMessageA(&msg, nullptr, WM_USER + 2, WM_USER + 2, PM_REMOVE) && msg.lParam == 22);
    CHECK(!PeekMessageA(&msg, nullptr, WM_USER + 2, WM_USER + 2, PM_REMOVE));
    CHECK(GetMessageA(&msg, nullptr, 0, 0) && msg.message == WM_USER + 1); // first in, first out
    CHECK(GetMessageA(&msg, nullptr, 0, 0) && msg.message == WM_USER + 3);
    HANDLE t = CreateThread(nullptr, 0, PostLater, nullptr, 0, nullptr);
    CHECK(GetMessageA(&msg, nullptr, 0, 0) && msg.message == WM_USER + 9 && msg.lParam == 6); // blocks until posted
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
    PostQuitMessage(3);
    CHECK(!GetMessageA(&msg, nullptr, 0, 0) && msg.message == WM_QUIT && msg.wParam == 3); // FALSE once WM_QUIT arrives
    CHECK(!TranslateMessage(&msg) && DispatchMessageA(&msg) == 0);
}

// ---- modules and process ------------------------------------------------------------------------------------------
static void TestModulesAndProcess()
{
    CHECK(GetModuleHandleA(nullptr) != nullptr);
    char path[512];
    CHECK(GetModuleFileNameA(nullptr, path, sizeof(path)) > 0 && strstr(path, "win32_compat_test"));
    CHECK(GetModuleHandleA("user32.dll") == nullptr && GetLastError() == 126); // not part of this process
    CHECK(GetProcAddress(GetModuleHandleA(nullptr), "malloc") != nullptr);
    CHECK(GetProcAddress(GetModuleHandleA(nullptr), "no_such_function") == nullptr && GetLastError() == 127);
    HMODULE libm = LoadLibraryA("libm.so.6");
    CHECK(libm);
    auto cosine = (double (*)(double))GetProcAddress(libm, "cos");
    CHECK(cosine && cosine(0.0) == 1.0);
    CHECK(FreeLibrary(libm));
    CHECK(LoadLibraryA("d3d9.dll") == nullptr && GetLastError() == 126);
    HMODULE self = nullptr;
    CHECK(GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             (LPCSTR)&TestModulesAndProcess, &self) && self == GetModuleHandleA(nullptr));
    CHECK(GetCommandLineA() && strstr(GetCommandLineA(), "win32_compat_test"));
    CHECK(GetEnvironmentVariableA("PATH", nullptr, 0) > 0 && GetEnvironmentVariableA("W32_NO_SUCH_VARIABLE", nullptr, 0) == 0);

    SYSTEM_INFO si;
    GetSystemInfo(&si);
    CHECK(si.dwNumberOfProcessors >= 1 && si.dwPageSize == (DWORD)sysconf(_SC_PAGESIZE) && si.dwAllocationGranularity == 65536);
    DWORD_PTR pm = 0, sm = 0;
    CHECK(GetProcessAffinityMask(GetCurrentProcess(), &pm, &sm) && pm != 0 && (pm & ~sm) == 0);
    FILETIME c, e, k, u;
    CHECK(GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u));
    ULONG64 cycles = 0;
    CHECK(QueryProcessCycleTime(GetCurrentProcess(), &cycles) && cycles > 0);
    ULONG64 threadCycles = 0;
    CHECK(QueryThreadCycleTime(GetCurrentThread(), &threadCycles) && threadCycles > 0);
    CHECK(GetThreadTimes(GetCurrentThread(), &c, &e, &k, &u));
    DWORD handles = 0;
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &handles) && handles >= 3);
    FILETIME idle, kernel, user;
    CHECK(GetSystemTimes(&idle, &kernel, &user));
    OSVERSIONINFOA os = {};
    os.dwOSVersionInfoSize = sizeof(os);
    CHECK(GetVersionExA(&os) && os.dwMajorVersion >= 6);
    CHECK(GetCurrentProcessId() == (DWORD)getpid() && SwitchToThread());

    // a process handle is signaled once the process has exited, including while its parent has not collected it yet
    const pid_t child = fork();
    if (child == 0)
    {
        usleep(150000);
        _exit(3);
    }
    HANDLE proc = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, (DWORD)child);
    CHECK(proc);
    CHECK(WaitForSingleObject(proc, 0) == WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(proc, 5000) == WAIT_OBJECT_0);
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 3);
    CloseHandle(proc);
    CHECK(OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, 0x7FFFFFF0) == nullptr);

    OutputDebugStringA("w32 test\n"); // goes nowhere without a debugger, and must not crash
    (void)IsDebuggerPresent();
}

// ---- desktop ------------------------------------------------------------------------------------------------------
static void TestDesktop()
{
    CHECK(GetSystemMetrics(SM_CXSCREEN) > 0 && GetSystemMetrics(SM_CYSCREEN) > 0 && GetSystemMetrics(SM_CMONITORS) >= 1);
    DEVMODEA dm;
    CHECK(EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &dm) && dm.dmPelsWidth > 0 && dm.dmBitsPerPel >= 16);
    CHECK(ChangeDisplaySettingsA(nullptr, 0) == DISP_CHANGE_SUCCESSFUL);
    HMONITOR monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    CHECK(monitor && GetMonitorInfoA(monitor, &mi) && mi.rcMonitor.right > mi.rcMonitor.left);
    RECT desktop;
    CHECK(GetWindowRect(GetDesktopWindow(), &desktop) && desktop.right > desktop.left);
    CHECK(CreateWindowExA(0, "x", "x", 0, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr) == nullptr && GetLastError() == 120);
    CHECK(SystemParametersInfoA(0x2001u, 0, nullptr, 3) && !SystemParametersInfoA(0x1234u, 0, nullptr, 0));
    CHECK(!SetDeviceGammaRamp(GetDC(GetDesktopWindow()), nullptr) && GetLastError() == 120);

    CHECK(ShowCursor(FALSE) == -1 && ShowCursor(TRUE) == 0 && ShowCursor(TRUE) == 1 && ShowCursor(FALSE) == 0);

    const char text[] = "clipboard text";
    CHECK(!CloseClipboard() && GetLastError() == 1418);
    CHECK(OpenClipboard(nullptr) && EmptyClipboard());
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(text));
    memcpy(GlobalLock(mem), text, sizeof(text));
    GlobalUnlock(mem);
    CHECK(SetClipboardData(CF_TEXT, mem) != nullptr);
    CHECK(CloseClipboard());
    CHECK(OpenClipboard(nullptr));
    HANDLE got = GetClipboardData(CF_TEXT);
    CHECK(got && strcmp((const char *)GlobalLock(got), text) == 0);
    GlobalUnlock(got);
    CHECK(CloseClipboard());

    const std::string largeText(8192, 'x');
    for (const char *content : {"one\x16" "two\nsecond line", largeText.c_str(), "\r\n"})
    {
        CHECK(OpenClipboard(nullptr));
        const size_t bytes = strlen(content) + 1;
        mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
        CHECK(mem);
        memcpy(GlobalLock(mem), content, bytes);
        GlobalUnlock(mem);
        CHECK(SetClipboardData(CF_TEXT, mem) && CloseClipboard());
        char *paste = Sys_GetClipboardData();
        const std::string expected = content == largeText.c_str() ? largeText.substr(0, 255) : (*content == '\r' ? "" : "onetwo");
        CHECK(paste && expected == paste);
        std::free(paste);
    }
}

static void TestSocketCompatibility()
{
    SOCKET pair[2];
    CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    DWORD options[] = {1, 0x12345678};
    CHECK(ioctlsocket(pair[0], FIONBIO, options) == 0 && options[1] == 0x12345678);
    char byte;
    CHECK(recv(pair[0], &byte, 1, 0) == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK);
    CHECK(ioctlsocket(pair[0], FIONREAD, options) == 0 && options[0] == 0 && options[1] == 0x12345678);
    CHECK(ioctlsocket(pair[0], FIONBIO, nullptr) == SOCKET_ERROR && errno == EFAULT);
    WSASetLastError(WSAEADDRINUSE);
    CHECK(errno == EADDRINUSE && WSAGetLastError() == WSAEADDRINUSE);
    CHECK(closesocket(pair[0]) == 0 && closesocket(pair[1]) == 0);
}

int main()
{
    TestDebugBreak();
    TestLastError();
    TestEvents();
    TestMutexAndSemaphore();
    TestThreads();
    TestThreadNaming();
    TestLocks();
    TestTime();
    TestFiles();
    TestMemory();
    TestStrings();
    TestMessages();
    TestModulesAndProcess();
    TestDesktop();
    TestSocketCompatibility();
    std::printf("PASS: Win32 compatibility layer (%d checks)\n", g_checks);
    return 0;
}
