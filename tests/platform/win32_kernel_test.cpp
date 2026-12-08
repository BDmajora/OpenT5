// Edge case tests for the kernel half of the Win32 layer: error mapping, handles, waits, processes, threads, suspension,
// locks, thread local slots, time conversion, system queries and exception dispatch.
#include "platform/posix/win32_compat.h"
#include "platform/posix/win32_internal.h"

#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

// Number of failed checks.
static std::atomic<int> g_failures;
// Number of checks run.
static std::atomic<int> g_checks;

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

namespace w32
{
// Queues an I/O completion routine for the calling thread.
void QueueCompletion(LPOVERLAPPED_COMPLETION_ROUTINE routine, DWORD error, DWORD bytes, LPOVERLAPPED overlapped);
}

// Allocator the layer uses for clipboard text.
char *Z_TryMallocGarbage(int size, const char *, int)
{
    return static_cast<char *>(std::malloc(size));
}

// Checks the errno translation table and the file time epoch conversion.
static void TestErrorsAndEpoch()
{
    const struct
    {
        // Errno value.
        int err;
        // Expected Win32 code.
        DWORD code;
    } table[] = {
        { 0, 0 }, { ENOENT, 2 }, { ENOTDIR, 3 }, { EMFILE, 4 }, { ENFILE, 4 }, { EACCES, 5 }, { EPERM, 5 }, { EISDIR, 5 },
        { EROFS, 5 }, { EBADF, 6 }, { ENOMEM, 8 }, { EXDEV, 17 }, { EBUSY, 170 }, { EEXIST, 80 }, { EINVAL, 87 },
        { ENOSPC, 112 }, { ENAMETOOLONG, 206 }, { ENOTEMPTY, 145 }, { ETIMEDOUT, 1460 }, { EPIPE, 109 }, { EAGAIN, 997 },
        { EDOM, 31 },
    };
    for (const auto &entry : table)
        CHECK(w32::ErrnoToWin32(entry.err) == entry.code);
    const FILETIME epoch = w32::UnixToFileTime(0, 0);
    const uint64_t ticks = (uint64_t(epoch.dwHighDateTime) << 32) | epoch.dwLowDateTime;
    CHECK(ticks == 116444736000000000ull);
    const FILETIME later = w32::UnixToFileTime(1, 999999999);
    CHECK(((uint64_t(later.dwHighDateTime) << 32) | later.dwLowDateTime) == ticks + 19999999);
    SetLastError(1234);
    CHECK(GetLastError() == 1234);
    w32::SetErrnoError();
}

// Checks handle validation, duplication and closing including pseudo handles.
static void TestHandles()
{
    CHECK(!SetEvent(nullptr) && GetLastError() == 6);
    CHECK(!SetEvent(INVALID_HANDLE_VALUE) && GetLastError() == 6);
    CHECK(!SetEvent(reinterpret_cast<HANDLE>(uintptr_t{ 0x7FFFFFF0 })) && GetLastError() == 6);
    HANDLE mutex = CreateMutexA(nullptr, FALSE, nullptr);
    CHECK(!SetEvent(mutex) && GetLastError() == 6);
    CHECK(CloseHandle(GetCurrentThread()) && CloseHandle(GetCurrentProcess()));
    CHECK(!CloseHandle(reinterpret_cast<HANDLE>(uintptr_t{ 0x7FFFFFF4 })) && GetLastError() == 6);
    HANDLE copy = nullptr;
    CHECK(!DuplicateHandle(GetCurrentProcess(), mutex, GetCurrentProcess(), nullptr, 0, FALSE, 0));
    CHECK(DuplicateHandle(GetCurrentProcess(), mutex, GetCurrentProcess(), &copy, 0, FALSE, 0) && copy != mutex);
    CHECK(CloseHandle(mutex) && WaitForSingleObject(copy, 0) == WAIT_OBJECT_0 && ReleaseMutex(copy));
    CHECK(CloseHandle(copy) && !CloseHandle(copy));
    CHECK(!DuplicateHandle(GetCurrentProcess(), copy, GetCurrentProcess(), &copy, 0, FALSE, 0));
    HANDLE self = nullptr;
    CHECK(DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self, 0, FALSE, 0));
    CHECK(GetThreadId(self) == GetCurrentThreadId() && CloseHandle(self));
    HANDLE process = nullptr;
    CHECK(DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &process, 0, FALSE, 0));
    CHECK(WaitForSingleObject(process, 0) == WAIT_TIMEOUT && CloseHandle(process));
    CHECK(OpenMutexA(0, FALSE, "named") == nullptr && GetLastError() == 2);
    CHECK(CreateMutexW(nullptr, FALSE, nullptr) != nullptr && CreateEventW(nullptr, TRUE, TRUE, nullptr) != nullptr);
}

// Checks events, pulses, mutex ownership and abandonment, semaphores and every wait shape.
static void TestWaits()
{
    HANDLE manual = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE automatic = CreateEventA(nullptr, FALSE, TRUE, nullptr);
    CHECK(WaitForSingleObject(automatic, 0) == WAIT_OBJECT_0 && WaitForSingleObject(automatic, 0) == WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(manual, 20) == WAIT_TIMEOUT);
    std::atomic<int> woken{ 0 };
    std::vector<std::thread> waiters;
    for (int i = 0; i < 3; ++i)
        waiters.emplace_back([&] {
            if (WaitForSingleObject(manual, 2000) == WAIT_OBJECT_0)
                ++woken;
        });
    Sleep(50);
    CHECK(PulseEvent(manual) && !PulseEvent(nullptr));
    for (auto &w : waiters)
        w.join();
    CHECK(woken == 3 && WaitForSingleObject(manual, 0) == WAIT_TIMEOUT);
    waiters.clear();
    woken = 0;
    for (int i = 0; i < 2; ++i)
        waiters.emplace_back([&] {
            if (WaitForSingleObject(automatic, 300) == WAIT_OBJECT_0)
                ++woken;
        });
    Sleep(50);
    PulseEvent(automatic);
    for (auto &w : waiters)
        w.join();
    CHECK(woken == 1);
    CHECK(PulseEvent(automatic) && WaitForSingleObject(automatic, 0) == WAIT_TIMEOUT);
    CHECK(!ResetEvent(nullptr));

    HANDLE owned = CreateMutexA(nullptr, TRUE, nullptr);
    CHECK(WaitForSingleObject(owned, 0) == WAIT_OBJECT_0 && ReleaseMutex(owned) && ReleaseMutex(owned));
    CHECK(!ReleaseMutex(owned) && GetLastError() == 288 && !ReleaseMutex(nullptr));
    std::thread holder([owned] { WaitForSingleObject(owned, 0); });
    holder.join();
    CHECK(WaitForSingleObject(owned, 0) == WAIT_ABANDONED && ReleaseMutex(owned));
    std::thread other([owned] { CHECK(WaitForSingleObject(owned, 0) == WAIT_OBJECT_0 && ReleaseMutex(owned)); });
    other.join();

    CHECK(CreateSemaphoreA(nullptr, 0, 0, nullptr) == nullptr && CreateSemaphoreA(nullptr, -1, 3, nullptr) == nullptr);
    CHECK(CreateSemaphoreA(nullptr, 4, 3, nullptr) == nullptr);
    HANDLE sem = CreateSemaphoreA(nullptr, 1, 3, nullptr);
    LONG previous = -1;
    CHECK(ReleaseSemaphore(sem, 2, &previous) && previous == 1);
    CHECK(!ReleaseSemaphore(sem, 1, nullptr) && !ReleaseSemaphore(sem, 0, nullptr) && !ReleaseSemaphore(nullptr, 1, nullptr));
    CHECK(WaitForSingleObject(sem, 0) == WAIT_OBJECT_0 && ReleaseSemaphore(sem, 1, nullptr));

    HANDLE pair[2] = { CreateEventA(nullptr, TRUE, FALSE, nullptr), CreateEventA(nullptr, TRUE, TRUE, nullptr) };
    CHECK(WaitForMultipleObjects(2, pair, FALSE, 0) == WAIT_OBJECT_0 + 1);
    CHECK(WaitForMultipleObjects(2, pair, TRUE, 10) == WAIT_TIMEOUT);
    SetEvent(pair[0]);
    CHECK(WaitForMultipleObjects(2, pair, TRUE, 0) == WAIT_OBJECT_0);
    HANDLE abandonedPair[2] = { CreateMutexA(nullptr, FALSE, nullptr), pair[0] };
    std::thread taker([&] { WaitForSingleObject(abandonedPair[0], 0); });
    taker.join();
    CHECK(WaitForMultipleObjects(2, abandonedPair, TRUE, 0) == WAIT_ABANDONED);
    CHECK(WaitForMultipleObjects(0, pair, FALSE, 0) == WAIT_FAILED && GetLastError() == 87);
    CHECK(WaitForMultipleObjects(65, pair, FALSE, 0) == WAIT_FAILED);
    CHECK(WaitForMultipleObjects(1, nullptr, FALSE, 0) == WAIT_FAILED);
    HANDLE mixed[2] = { pair[0], GetCurrentProcess() };
    CHECK(WaitForMultipleObjects(2, mixed, FALSE, 0) == WAIT_FAILED);
    HANDLE dangling[2] = { pair[0], reinterpret_cast<HANDLE>(uintptr_t{ 0x7FFFFFF8 }) };
    CHECK(WaitForMultipleObjectsEx(2, dangling, FALSE, 0, FALSE) == WAIT_FAILED);
    CHECK(WaitForSingleObject(GetCurrentThread(), 0) == WAIT_TIMEOUT);

    HANDLE signalMe = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    CHECK(SignalObjectAndWait(signalMe, pair[1], 0, FALSE) == WAIT_OBJECT_0 && WaitForSingleObject(signalMe, 0) == WAIT_OBJECT_0);
    CHECK(SignalObjectAndWait(nullptr, pair[1], 0, FALSE) == WAIT_FAILED);
    HANDLE sigMutex = CreateMutexA(nullptr, TRUE, nullptr);
    CHECK(SignalObjectAndWait(sigMutex, pair[1], 0, FALSE) == WAIT_OBJECT_0 && !ReleaseMutex(sigMutex));
    HANDLE sigSem = CreateSemaphoreA(nullptr, 0, 1, nullptr);
    CHECK(SignalObjectAndWait(sigSem, sigSem, 0, FALSE) == WAIT_OBJECT_0);
    CHECK(SignalObjectAndWait(pair[1], pair[1], 0, FALSE) == WAIT_OBJECT_0);

    static int s_apcs;
    s_apcs = 0;
    w32::QueueCompletion([](DWORD, DWORD, LPOVERLAPPED) { ++s_apcs; }, 0, 0, nullptr);
    CHECK(WaitForSingleObjectEx(pair[0], 0, FALSE) == WAIT_OBJECT_0 && s_apcs == 0);
    CHECK(WaitForSingleObjectEx(pair[0], 0, TRUE) == WAIT_IO_COMPLETION && s_apcs == 1);
    w32::QueueCompletion([](DWORD, DWORD, LPOVERLAPPED) { ++s_apcs; }, 0, 0, nullptr);
    CHECK(SleepEx(1000, TRUE) == WAIT_IO_COMPLETION && s_apcs == 2);
    CHECK(SleepEx(5, TRUE) == 0 && SleepEx(1, FALSE) == 0);
}

// Checks process handles for the current process, a child and an unknown pid.
static void TestProcesses()
{
    CHECK(OpenProcess(0, FALSE, 0) == nullptr && GetLastError() == 87);
    CHECK(OpenProcess(0, FALSE, 0x7FFFFFF0) == nullptr);
    HANDLE me = OpenProcess(0, FALSE, GetCurrentProcessId());
    CHECK(me && WaitForSingleObject(me, 0) == WAIT_TIMEOUT);
    ULONG64 cycles = 0;
    CHECK(QueryProcessCycleTime(me, &cycles) && QueryProcessCycleTime(GetCurrentProcess(), &cycles));
    CHECK(!QueryProcessCycleTime(nullptr, &cycles));
    FILETIME c, e, k, u;
    CHECK(GetProcessTimes(me, &c, &e, &k, &u) && GetProcessTimes(GetCurrentProcess(), nullptr, nullptr, nullptr, nullptr));
    CHECK(!GetProcessTimes(nullptr, &c, &e, &k, &u));
    DWORD handles = 0;
    CHECK(GetProcessHandleCount(GetCurrentProcess(), &handles) && handles > 0);
    CHECK(!GetProcessHandleCount(nullptr, &handles));
    PROCESS_MEMORY_COUNTERS_EX counters{};
    CHECK(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&counters), sizeof(counters)));
    CHECK(counters.WorkingSetSize > 0 && counters.PrivateUsage > 0);
    PROCESS_MEMORY_COUNTERS small{};
    CHECK(GetProcessMemoryInfo(me, &small, sizeof(small)) && small.cb == sizeof(small));
    CHECK(!GetProcessMemoryInfo(me, &small, 4) && !GetProcessMemoryInfo(nullptr, &small, sizeof(small)));
    DWORD_PTR processMask = 0;
    DWORD_PTR systemMask = 0;
    CHECK(GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask) && processMask && systemMask);
    CHECK(GetProcessAffinityMask(me, static_cast<PDWORD_PTR>(nullptr), static_cast<PDWORD_PTR>(nullptr)) && !GetProcessAffinityMask(nullptr, &processMask, &systemMask));
    CHECK(SetProcessAffinityMask(GetCurrentProcess(), processMask) && !SetProcessAffinityMask(nullptr, processMask));
    CHECK(!SetProcessAffinityMask(GetCurrentProcess(), 0));
    CHECK(GetPriorityClass(GetCurrentProcess()) == NORMAL_PRIORITY_CLASS);
    CHECK(GetPriorityClass(nullptr) == 0);
    CHECK(!SetPriorityClass(GetCurrentProcess(), 0x12345));
    CHECK(SetPriorityClass(GetCurrentProcess(), NORMAL_PRIORITY_CLASS));
    CHECK(!SetPriorityClass(nullptr, NORMAL_PRIORITY_CLASS));

    const pid_t child = fork();
    if (child == 0)
    {
        setpriority(PRIO_PROCESS, 0, 19);
        pause();
        _exit(0);
    }
    Sleep(50);
    HANDLE kid = OpenProcess(0, FALSE, static_cast<DWORD>(child));
    CHECK(kid && WaitForSingleObject(kid, 30) == WAIT_TIMEOUT);
    HANDLE semAndKid[2] = { CreateSemaphoreA(nullptr, 1, 1, nullptr), kid };
    CHECK(WaitForMultipleObjects(2, semAndKid, TRUE, 20) == WAIT_TIMEOUT);
    CHECK(GetPriorityClass(kid) == IDLE_PRIORITY_CLASS);
    for (DWORD cls : { BELOW_NORMAL_PRIORITY_CLASS, IDLE_PRIORITY_CLASS })
        SetPriorityClass(kid, cls);
    CHECK(QueryProcessCycleTime(kid, &cycles) || GetLastError() == 5);
    CHECK(TerminateProcess(kid, 3) && WaitForSingleObject(kid, 5000) == WAIT_OBJECT_0);
    waitpid(child, nullptr, 0);
    CHECK(WaitForSingleObject(kid, 0) == WAIT_OBJECT_0 && !TerminateProcess(kid, 1));
    CHECK(!TerminateProcess(nullptr, 1));
    CloseHandle(kid);
    const pid_t nice = fork();
    if (nice == 0)
    {
        pause();
        _exit(0);
    }
    HANDLE niceKid = OpenProcess(0, FALSE, static_cast<DWORD>(nice));
    for (DWORD cls : { ABOVE_NORMAL_PRIORITY_CLASS, HIGH_PRIORITY_CLASS, REALTIME_PRIORITY_CLASS })
        SetPriorityClass(niceKid, cls);
    TerminateProcess(niceKid, 0);
    waitpid(nice, nullptr, 0);
    CloseHandle(niceKid);
    CloseHandle(me);
}

// Counter the spinning test threads advance.
static std::atomic<int> g_spin{ 0 };
// Flag that stops the spinning test threads.
static std::atomic<bool> g_stopSpin{ false };

// Spins until told to stop and returns a code.
static DWORD WINAPI SpinThread(LPVOID)
{
    while (!g_stopSpin)
    {
        ++g_spin;
        Sleep(1);
    }
    return 42;
}

// Waits for a request to finish.
static DWORD WINAPI WaitingThread(LPVOID event)
{
    WaitForSingleObject(static_cast<HANDLE>(event), INFINITE);
    return 7;
}

// Returns at once.
static DWORD WINAPI QuickThread(LPVOID)
{
    return 0;
}

// Checks thread creation, priorities, affinity, timings, suspension and the suspend table under id collisions.
static void TestThreads()
{
    CHECK(CreateThread(nullptr, 0, nullptr, nullptr, 0, nullptr) == nullptr && GetLastError() == 87);
    CHECK(CreateThread(nullptr, ~SIZE_T{ 0 }, QuickThread, nullptr, 0, nullptr) == nullptr);
    HANDLE big = CreateThread(nullptr, 1 << 16, QuickThread, nullptr, 0, nullptr);
    CHECK(big && WaitForSingleObject(big, 5000) == WAIT_OBJECT_0 && CloseHandle(big));

    HANDLE stop = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    DWORD id = 0;
    HANDLE worker = CreateThread(nullptr, 0, WaitingThread, stop, CREATE_SUSPENDED, &id);
    DWORD code = 0;
    CHECK(worker && id && GetExitCodeThread(worker, &code) && code == STILL_ACTIVE && GetExitCodeThread(worker, nullptr));
    CHECK(GetThreadId(worker) == id && GetThreadId(nullptr) == 0);
    CHECK(SetThreadPriority(worker, THREAD_PRIORITY_BELOW_NORMAL) && GetThreadPriority(worker) == THREAD_PRIORITY_BELOW_NORMAL);
    for (int priority : { -7, THREAD_PRIORITY_LOWEST, THREAD_PRIORITY_IDLE })
        CHECK(SetThreadPriority(worker, priority));
    for (int priority : { THREAD_PRIORITY_NORMAL, THREAD_PRIORITY_ABOVE_NORMAL, THREAD_PRIORITY_HIGHEST, THREAD_PRIORITY_TIME_CRITICAL, 7 })
        CHECK(SetThreadPriority(worker, priority) || GetLastError() == 5);
    CHECK(GetThreadPriority(worker) == THREAD_PRIORITY_IDLE || GetThreadPriority(worker) == 7);
    CHECK(!SetThreadPriority(nullptr, 0) && GetThreadPriority(nullptr) == 0x7FFFFFFF);
    DWORD_PTR processMask = 0;
    DWORD_PTR systemMask = 0;
    GetProcessAffinityMask(GetCurrentProcess(), &processMask, &systemMask);
    CHECK(SetThreadAffinityMask(worker, processMask) != 0 && SetThreadAffinityMask(worker, 0) == 0);
    CHECK(SetThreadAffinityMask(nullptr, 1) == 0);
    CHECK(SetThreadIdealProcessor(worker, 3) == 0 && SetThreadIdealProcessor(worker, 1) == 3);
    CHECK(SetThreadIdealProcessor(nullptr, 1) == static_cast<DWORD>(-1));
    CHECK(SetThreadDescriptionA(worker, "worker name that is long") && SetThreadDescriptionA(worker, nullptr));
    CHECK(!SetThreadDescriptionA(nullptr, "x"));
    Sys_PlatSetCurrentThreadName(nullptr);
    Sys_PlatSetCurrentThreadName("kernel_test");
    CHECK(ResumeThread(worker) == 1 && ResumeThread(worker) == 0 && ResumeThread(nullptr) == static_cast<DWORD>(-1));
    ULONG64 cycles = 0;
    CHECK(QueryThreadCycleTime(worker, &cycles) && QueryThreadCycleTime(GetCurrentThread(), &cycles));
    CHECK(!QueryThreadCycleTime(nullptr, &cycles));
    FILETIME c, e, k, u;
    CHECK(GetThreadTimes(worker, &c, &e, &k, &u) && GetThreadTimes(GetCurrentThread(), nullptr, nullptr, nullptr, nullptr));
    CHECK(!GetThreadTimes(nullptr, &c, &e, &k, &u));
    CONTEXT context{};
    CHECK(!GetThreadContext(worker, &context));
    HANDLE opened = OpenThread(0, FALSE, id);
    CHECK(opened && GetThreadId(opened) == id && CloseHandle(opened));
    CHECK(OpenThread(0, FALSE, 0x7FFFFFF0) == nullptr);
    std::atomic<DWORD> foreign{ 0 };
    std::atomic<bool> leave{ false };
    std::atomic<bool> opened2{ false };
    std::atomic<DWORD> seenSelf{ 0 };
    std::thread outsider([&] {
        foreign = GetCurrentThreadId();
        while (!opened2)
            Sleep(1);
        seenSelf = GetThreadId(GetCurrentThread());
        while (!leave)
            Sleep(1);
    });
    while (!foreign)
        Sleep(1);
    HANDLE outside = OpenThread(0, FALSE, foreign);
    CHECK(outside && GetThreadId(outside) == foreign && QueryThreadCycleTime(outside, &cycles));
    opened2 = true;
    while (!seenSelf)
        Sleep(1);
    CHECK(seenSelf == foreign && !TerminateThread(outside, 1) && GetLastError() == 5);
    CHECK(SuspendThread(outside) == 0 && ResumeThread(outside) == 1);
    leave = true;
    outsider.join();
    CHECK(!QueryThreadCycleTime(outside, &cycles));
    CHECK(!GetThreadTimes(outside, &c, &e, &k, &u));
    CloseHandle(outside);
    SetEvent(stop);
    CHECK(WaitForSingleObject(worker, 5000) == WAIT_OBJECT_0 && GetExitCodeThread(worker, &code) && code == 7);
    CHECK(SuspendThread(worker) == static_cast<DWORD>(-1) && GetLastError() == 5);
    CHECK(!TerminateThread(worker, 1) && !TerminateThread(nullptr, 1) && SuspendThread(nullptr) == static_cast<DWORD>(-1));
    CloseHandle(worker);

    g_stopSpin = false;
    HANDLE spinner = CreateThread(nullptr, 0, SpinThread, nullptr, 0, nullptr);
    Sleep(20);
    CHECK(SuspendThread(spinner) == 0 && SuspendThread(spinner) == 1);
    const int frozen = g_spin;
    Sleep(40);
    CHECK(g_spin - frozen <= 1);
    CHECK(ResumeThread(spinner) == 2 && ResumeThread(spinner) == 1);
    Sleep(40);
    CHECK(g_spin > frozen + 2);
    g_stopSpin = true;
    WaitForSingleObject(spinner, 5000);
    CloseHandle(spinner);

    HANDLE victim = CreateThread(nullptr, 0, WaitingThread, stop, 0, nullptr);
    ResetEvent(stop);
    HANDLE never = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    HANDLE hostage = CreateThread(nullptr, 0, WaitingThread, never, 0, nullptr);
    CHECK(TerminateThread(hostage, 9) && WaitForSingleObject(hostage, 1000) == WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(hostage, &code) && code == 9);
    SetEvent(stop);
    WaitForSingleObject(victim, 5000);

    std::atomic<DWORD> selfId{ 0 };
    std::atomic<int> resumed{ 0 };
    HANDLE selfSuspender = CreateThread(nullptr, 0, [](LPVOID arg) -> DWORD {
        auto *count = static_cast<std::atomic<int> *>(arg);
        SuspendThread(GetCurrentThread());
        ++*count;
        return 0;
    }, &resumed, 0, nullptr);
    Sleep(50);
    CHECK(resumed == 0 && ResumeThread(selfSuspender) == 1);
    WaitForSingleObject(selfSuspender, 5000);
    CHECK(resumed == 1);
    (void)selfId;

    g_stopSpin = false;
    ResetEvent(stop);
    DWORD anchorId = 0;
    HANDLE anchor = CreateThread(nullptr, 0, SpinThread, nullptr, 0, &anchorId);
    HANDLE collider = nullptr;
    HANDLE colliderGate = nullptr;
    DWORD colliderId = 0;
    for (int i = 0; i < 4000 && !collider; ++i)
    {
        DWORD candidate = 0;
        HANDLE gate = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        HANDLE next = CreateThread(nullptr, 0, WaitingThread, gate, 0, &candidate);
        if (candidate % 1024 == anchorId % 1024 && candidate != anchorId)
        {
            collider = next;
            colliderGate = gate;
            colliderId = candidate;
        }
        else
        {
            SetEvent(gate);
            WaitForSingleObject(next, 5000);
            CloseHandle(next);
            CloseHandle(gate);
        }
    }
    if (collider)
    {
        g_stopSpin = true;
        WaitForSingleObject(anchor, 5000);
        HANDLE colliderSpin = OpenThread(0, FALSE, colliderId);
        CHECK(SuspendThread(colliderSpin) == 0);
        CHECK(ResumeThread(colliderSpin) == 1);
        SetEvent(colliderGate);
        CHECK(WaitForSingleObject(collider, 5000) == WAIT_OBJECT_0);
        CloseHandle(colliderSpin);
        g_stopSpin = true;
    }
    else
    {
        std::fprintf(stderr, "note: no thread id collision reached\n");
        g_stopSpin = true;
        WaitForSingleObject(anchor, 5000);
    }
    CloseHandle(anchor);
    SetEvent(stop);
    CHECK(SwitchToThread());
}

// Checks critical sections, slim locks, condition variables and thread local slots.
static void TestLocksAndTls()
{
    CRITICAL_SECTION cs;
    CHECK(InitializeCriticalSectionAndSpinCount(&cs, 100));
    EnterCriticalSection(&cs);
    std::thread tryer([&] { CHECK(!TryEnterCriticalSection(&cs)); });
    tryer.join();
    LeaveCriticalSection(&cs);
    DeleteCriticalSection(&cs);
    CHECK(InitializeCriticalSectionEx(&cs, 0, 0));
    CONDITION_VARIABLE cv;
    InitializeConditionVariable(&cv);
    EnterCriticalSection(&cs);
    CHECK(!SleepConditionVariableCS(&cv, &cs, 10) && GetLastError() == 1460);
    std::atomic<bool> ready{ false };
    std::thread signaller([&] {
        Sleep(20);
        EnterCriticalSection(&cs);
        ready = true;
        LeaveCriticalSection(&cs);
        WakeConditionVariable(&cv);
    });
    while (!ready)
        SleepConditionVariableCS(&cv, &cs, 1000);
    LeaveCriticalSection(&cs);
    signaller.join();
    DeleteCriticalSection(&cs);

    SRWLOCK lock;
    InitializeSRWLock(&lock);
    AcquireSRWLockShared(&lock);
    CHECK(TryAcquireSRWLockShared(&lock) && !TryAcquireSRWLockExclusive(&lock));
    ReleaseSRWLockShared(&lock);
    ReleaseSRWLockShared(&lock);
    CHECK(TryAcquireSRWLockExclusive(&lock) && !TryAcquireSRWLockShared(&lock));
    std::atomic<int> sharedHolders{ 0 };
    std::thread reader([&] {
        AcquireSRWLockShared(&lock);
        ++sharedHolders;
        ReleaseSRWLockShared(&lock);
    });
    Sleep(20);
    CHECK(sharedHolders == 0);
    ReleaseSRWLockExclusive(&lock);
    reader.join();
    CHECK(sharedHolders == 1);
    AcquireSRWLockShared(&lock);
    std::atomic<bool> writer{ false };
    std::thread exclusive([&] {
        AcquireSRWLockExclusive(&lock);
        writer = true;
        ReleaseSRWLockExclusive(&lock);
    });
    Sleep(20);
    CHECK(!writer);
    ReleaseSRWLockShared(&lock);
    exclusive.join();
    CHECK(writer);

    CONDITION_VARIABLE srwCv;
    InitializeConditionVariable(&srwCv);
    AcquireSRWLockExclusive(&lock);
    CHECK(!SleepConditionVariableSRW(&srwCv, &lock, 5, 0));
    ReleaseSRWLockExclusive(&lock);
    AcquireSRWLockShared(&lock);
    CHECK(!SleepConditionVariableSRW(&srwCv, &lock, 5, 1));
    ReleaseSRWLockShared(&lock);
    std::atomic<int> wakes{ 0 };
    std::vector<std::thread> sleepers;
    for (int i = 0; i < 3; ++i)
        sleepers.emplace_back([&] {
            AcquireSRWLockExclusive(&lock);
            if (SleepConditionVariableSRW(&srwCv, &lock, 3000, 0))
                ++wakes;
            ReleaseSRWLockExclusive(&lock);
        });
    Sleep(50);
    WakeAllConditionVariable(&srwCv);
    for (auto &s : sleepers)
        s.join();
    CHECK(wakes == 3);

    const DWORD slot = TlsAlloc();
    CHECK(slot != TLS_OUT_OF_INDEXES && TlsGetValue(slot) == nullptr);
    int marker = 0;
    CHECK(TlsSetValue(slot, &marker) && TlsGetValue(slot) == &marker);
    std::thread tlsOther([&] { CHECK(TlsGetValue(slot) == nullptr); });
    tlsOther.join();
    CHECK(TlsFree(slot) && !TlsFree(slot));
    const DWORD reused = TlsAlloc();
    CHECK(TlsGetValue(reused) == nullptr);
    CHECK(!TlsSetValue(100000, nullptr) && TlsGetValue(100000) == nullptr && !TlsFree(100000));
    std::vector<DWORD> slots;
    for (;;)
    {
        const DWORD next = TlsAlloc();
        if (next == TLS_OUT_OF_INDEXES)
            break;
        slots.push_back(next);
    }
    CHECK(slots.size() > 1000);
    for (DWORD s : slots)
        TlsFree(s);
    TlsFree(reused);
}

// Checks clocks, file time and system time conversions at their limits.
static void TestTime()
{
    LARGE_INTEGER freq{};
    LARGE_INTEGER a{};
    LARGE_INTEGER b{};
    CHECK(QueryPerformanceFrequency(&freq) && freq.QuadPart == 1000000000ll);
    QueryPerformanceCounter(&a);
    Sleep(2);
    QueryPerformanceCounter(&b);
    CHECK(b.QuadPart - a.QuadPart >= 1000000);
    CHECK(GetTickCount64() >= GetTickCount() && timeGetTime() > 0);
    CHECK(timeBeginPeriod(1) == TIMERR_NOERROR && timeEndPeriod(1) == TIMERR_NOERROR);
    SYSTEMTIME st{};
    GetSystemTime(&st);
    CHECK(st.wYear >= 2024 && st.wMonth >= 1 && st.wMonth <= 12);
    GetLocalTime(&st);
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    SYSTEMTIME back{};
    CHECK(FileTimeToSystemTime(&now, &back) && back.wYear >= 2024);
    FILETIME round{};
    CHECK(SystemTimeToFileTime(&back, &round) && CompareFileTime(&round, &now) <= 0);
    SYSTEMTIME leap{ 2000, 2, 0, 29, 23, 59, 59, 999 };
    FILETIME leapTime{};
    CHECK(SystemTimeToFileTime(&leap, &leapTime) && FileTimeToSystemTime(&leapTime, &back));
    CHECK(back.wYear == 2000 && back.wMonth == 2 && back.wDay == 29 && back.wDayOfWeek == 2 && back.wMilliseconds == 999);
    for (SYSTEMTIME bad : { SYSTEMTIME{ 2000, 0, 0, 1, 0, 0, 0, 0 }, SYSTEMTIME{ 2000, 13, 0, 1, 0, 0, 0, 0 },
                            SYSTEMTIME{ 2000, 1, 0, 0, 0, 0, 0, 0 }, SYSTEMTIME{ 2000, 1, 0, 32, 0, 0, 0, 0 },
                            SYSTEMTIME{ 2000, 1, 0, 1, 24, 0, 0, 0 }, SYSTEMTIME{ 2000, 1, 0, 1, 0, 60, 0, 0 },
                            SYSTEMTIME{ 2000, 1, 0, 1, 0, 0, 60, 0 }, SYSTEMTIME{ 2000, 1, 0, 1, 0, 0, 0, 1000 },
                            SYSTEMTIME{ 1600, 1, 0, 1, 0, 0, 0, 0 }, SYSTEMTIME{ 30828, 1, 0, 1, 0, 0, 0, 0 } })
        CHECK(!SystemTimeToFileTime(&bad, &round) && GetLastError() == 87);
    SYSTEMTIME first{ 1601, 1, 0, 1, 0, 0, 0, 0 };
    CHECK(SystemTimeToFileTime(&first, &round) && round.dwLowDateTime == 0 && round.dwHighDateTime == 0);
    FILETIME huge{ 0xFFFFFFFFu, 0xFFFFFFFFu };
    FileTimeToSystemTime(&huge, &back);
    FILETIME local{};
    CHECK(FileTimeToLocalFileTime(&now, &local));
    FILETIME smaller{ 1, 0 };
    FILETIME larger{ 0, 1 };
    CHECK(CompareFileTime(&smaller, &larger) == -1 && CompareFileTime(&larger, &smaller) == 1 && CompareFileTime(&larger, &larger) == 0);
}

// Checks system information, memory status, snapshots and version queries.
static void TestSystem()
{
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    CHECK(info.dwNumberOfProcessors >= 1 && info.dwPageSize >= 4096 && info.dwAllocationGranularity == 65536);
    CHECK(GetCurrentProcessorNumber() < 1024);
    MEMORYSTATUSEX ex{};
    CHECK(!GlobalMemoryStatusEx(&ex) && !GlobalMemoryStatusEx(nullptr));
    ex.dwLength = sizeof(ex);
    CHECK(GlobalMemoryStatusEx(&ex) && ex.ullTotalPhys > 0 && ex.dwMemoryLoad <= 100);
    MEMORYSTATUS status{};
    GlobalMemoryStatus(&status);
    CHECK(status.dwLength == sizeof(status) && status.dwTotalPhys == ex.ullTotalPhys);
    OSVERSIONINFOA version{};
    CHECK(!GetVersionExA(&version) && !GetVersionExA(nullptr));
    version.dwOSVersionInfoSize = sizeof(version);
    CHECK(GetVersionExA(&version) && version.dwMajorVersion == 10);
    FILETIME idle, kernel, user;
    CHECK(GetSystemTimes(&idle, &kernel, &user) && GetSystemTimes(nullptr, nullptr, nullptr));

    CHECK(CreateToolhelp32Snapshot(0, 0) == INVALID_HANDLE_VALUE);
    CHECK(CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0x7FFFFFF0) == INVALID_HANDLE_VALUE);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{};
    CHECK(!Thread32First(snap, &entry) && GetLastError() == 24);
    CHECK(!Thread32First(snap, nullptr) && !Thread32First(nullptr, &entry));
    entry.dwSize = sizeof(entry);
    int count = 0;
    bool foundSelf = false;
    for (BOOL ok = Thread32First(snap, &entry); ok; ok = Thread32Next(snap, &entry))
    {
        ++count;
        foundSelf |= entry.th32ThreadID == GetCurrentThreadId();
    }
    CHECK(count >= 1 && foundSelf && GetLastError() == 18);
    CHECK(!Thread32Next(snap, nullptr) && !Thread32Next(nullptr, &entry));
    CloseHandle(snap);
    HANDLE other = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, GetCurrentProcessId());
    CHECK(other != INVALID_HANDLE_VALUE && WaitForSingleObject(other, 0) == WAIT_OBJECT_0);
    CHECK(SignalObjectAndWait(other, other, 0, FALSE) == WAIT_FAILED && GetLastError() == 6);
    CHECK(CloseHandle(other));
    SetErrorMode(0);
}

// Verdict the test exception filter returns.
static LONG g_verdict = EXCEPTION_CONTINUE_EXECUTION;
// Exception code the test filter saw last.
static DWORD g_seenCode;
// Number of parameters the test filter saw last.
static DWORD g_seenParams;

// Records the exception and returns the configured verdict.
static LONG WINAPI TestFilter(EXCEPTION_POINTERS *pointers)
{
    g_seenCode = pointers->ExceptionRecord->ExceptionCode;
    g_seenParams = pointers->ExceptionRecord->NumberParameters;
    return g_verdict;
}

// Checks debugger queries, thread naming exceptions and the unhandled exception filter.
static void TestDebugging()
{
    const BOOL attached = IsDebuggerPresent();
    CHECK(IsDebuggerPresent() == attached);
    OutputDebugStringA(nullptr);
    OutputDebugStringA("debug text\n");
    struct
    {
        // Name exception marker.
        ULONG_PTR type;
        // Thread name.
        ULONG_PTR name;
        // Thread id.
        ULONG_PTR id;
        // Flags.
        ULONG_PTR flags;
    } naming{ 0x1000, reinterpret_cast<ULONG_PTR>("named"), static_cast<ULONG_PTR>(-1), 0 };
    RaiseException(0x406D1388u, 0, 4, &naming.type);
    naming.name = 0;
    RaiseException(0x406D1388u, 0, 4, &naming.type);
    CHECK(SetUnhandledExceptionFilter(TestFilter) == nullptr);
    ULONG_PTR args[20] = {};
    RaiseException(0xE0000001u, 0, 20, args);
    CHECK(g_seenCode == 0xE0000001u && g_seenParams == 15);
    RaiseException(0xE0000002u, 0, 3, nullptr);
    CHECK(g_seenCode == 0xE0000002u && g_seenParams == 0);
    RaiseException(0x406D1388u, 0, 1, args);
    CHECK(g_seenCode == 0x406D1388u);
    g_verdict = EXCEPTION_CONTINUE_EXECUTION;
    std::raise(SIGFPE);
    CHECK(g_seenCode == EXCEPTION_INT_DIVIDE_BY_ZERO);
    std::raise(SIGILL);
    CHECK(g_seenCode == EXCEPTION_ILLEGAL_INSTRUCTION);
    std::raise(SIGBUS);
    CHECK(g_seenCode == EXCEPTION_ACCESS_VIOLATION);
    CHECK(SetUnhandledExceptionFilter(nullptr) == TestFilter);

    const pid_t child = fork();
    if (child == 0)
    {
        SetUnhandledExceptionFilter(nullptr);
        std::raise(SIGSEGV);
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    const pid_t raiser = fork();
    if (raiser == 0)
    {
        g_verdict = EXCEPTION_EXECUTE_HANDLER;
        SetUnhandledExceptionFilter(TestFilter);
        RaiseException(0xE0000003u, 1, 0, nullptr);
        _exit(0);
    }
    waitpid(raiser, &status, 0);
    CHECK(!(WIFEXITED(status) && WEXITSTATUS(status) == 0) || WIFSIGNALED(status));
    const pid_t exiter = fork();
    if (exiter == 0)
        TerminateProcess(GetCurrentProcess(), 5);
    waitpid(exiter, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 5);
    const pid_t selfKill = fork();
    if (selfKill == 0)
    {
        HANDLE mine = OpenProcess(0, FALSE, GetCurrentProcessId());
        TerminateProcess(mine, 6);
        _exit(0);
    }
    waitpid(selfKill, &status, 0);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 6);
    const pid_t breaker = fork();
    if (breaker == 0)
    {
        std::signal(SIGTRAP, SIG_DFL);
        DebugBreak();
        _exit(0);
    }
    waitpid(breaker, &status, 0);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTRAP);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestErrorsAndEpoch();
    TestHandles();
    TestWaits();
    TestProcesses();
    TestThreads();
    TestLocksAndTls();
    TestTime();
    TestSystem();
    TestDebugging();
    if (g_failures)
    {
        std::fprintf(stderr, "win32_kernel_test: %d of %d checks failed\n", g_failures.load(), g_checks.load());
        return 1;
    }
    std::printf("PASS: Win32 kernel layer (%d checks)\n", g_checks.load());
    return 0;
}
