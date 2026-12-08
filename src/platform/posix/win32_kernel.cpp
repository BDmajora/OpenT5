// win32_kernel.cpp - kernel objects, synchronization, threads, timing, process and system information for the Win32
// compatibility layer (win32_compat.h), implemented on POSIX. See win32_internal.h for the object model.
//
// Behaviour notes (where POSIX cannot match Windows exactly):
//   * WaitFor*Object(s) block on one shared condition variable, so wait-all is atomic and PulseEvent is exact.
//   * A mutex whose owner thread (one created through CreateThread) exits is reported as abandoned, as on Windows.
//   * SuspendThread/ResumeThread stop a thread with a real-time signal; only threads this layer knows (created by
//     CreateThread, or opened with OpenThread / DuplicateHandle on the calling thread) can be suspended.
//   * QueryThreadCycleTime/QueryProcessCycleTime return CPU cycles estimated from CPU time and the calibrated TSC.
#include "win32_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/sysinfo.h>
#include <sys/syscall.h>
#include <linux/futex.h>
#include <unistd.h>
#include <time.h>
#include <algorithm>
#include <deque>
#include <limits>
#include <map>
#include <unordered_map>

#if defined(__x86_64__) || defined(__i386__)
#include <x86intrin.h>
#endif

namespace w32
{
// ---- errors -------------------------------------------------------------------------------------------------------
static thread_local DWORD t_lastError = 0;

void SetError(DWORD error) { t_lastError = error; }

DWORD ErrnoToWin32(int err)
{
    switch (err)
    {
    case 0: return 0;
    case ENOENT: return 2;
    case ENOTDIR: return 3;
    case EMFILE: case ENFILE: return 4;
    case EACCES: case EPERM: case EISDIR: case EROFS: return 5;
    case EBADF: return 6;
    case ENOMEM: return 8;
    case EXDEV: return 17;
    case EBUSY: return 170;
    case EEXIST: return 80;
    case EINVAL: return kErrorInvalidParameter;
    case ENOSPC: return 112;
    case ENAMETOOLONG: return 206;
    case ENOTEMPTY: return 145;
    case ETIMEDOUT: return 1460;
    case EPIPE: return 109;
    case EAGAIN: return 997; // ERROR_IO_PENDING
    default: return kErrorGenFailure;
    }
}

DWORD CurrentThreadId()
{
    static thread_local DWORD id = (DWORD)syscall(SYS_gettid);
    return id;
}

// ---- time ---------------------------------------------------------------------------------------------------------
uint64_t MonotonicNs()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

// Cycles per nanosecond of the time-stamp counter, measured once against the monotonic clock (1.0 where there is no TSC).
static double CyclesPerNs()
{
    static const double rate = []() -> double {
#if defined(__x86_64__) || defined(__i386__)
        const uint64_t t0 = MonotonicNs();
        const uint64_t c0 = __rdtsc();
        while (MonotonicNs() - t0 < 2000000ull) // 2 ms
            ;
        const uint64_t t1 = MonotonicNs();
        const uint64_t c1 = __rdtsc();
        return double(c1 - c0) / double(t1 - t0);
#else
        return 1.0;
#endif
    }();
    return rate;
}

uint64_t CpuCyclesFromNs(uint64_t ns) { return (uint64_t)(double(ns) * CyclesPerNs()); }

FILETIME UnixToFileTime(int64_t seconds, long nanoseconds)
{
    const uint64_t ticks = (uint64_t)(seconds + 11644473600ll) * 10000000ull + (uint64_t)nanoseconds / 100u;
    FILETIME ft;
    ft.dwLowDateTime = (DWORD)(ticks & 0xFFFFFFFFu);
    ft.dwHighDateTime = (DWORD)(ticks >> 32);
    return ft;
}

// ---- object registry ----------------------------------------------------------------------------------------------
std::mutex g_syncLock;
static Immortal<std::condition_variable> g_syncCvStorage;
std::condition_variable &g_syncCv = g_syncCvStorage.get();

static std::mutex g_objectsLock;
static std::unordered_map<HANDLE, Object *> &Handles()
{
    static auto *handles = new std::unordered_map<HANDLE, Object *>();
    return *handles;
}

HANDLE Publish(Object *object)
{
    std::lock_guard<std::mutex> lock(g_objectsLock);
    static uintptr_t nextHandle = 4;
    HANDLE handle = reinterpret_cast<HANDLE>(nextHandle);
    nextHandle += 4;
    Handles().emplace(handle, object);
    return handle;
}

Object *Acquire(HANDLE h)
{
    if (!h || h == INVALID_HANDLE_VALUE)
    {
        SetError(6); // ERROR_INVALID_HANDLE
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_objectsLock);
    auto it = Handles().find(h);
    if (it == Handles().end())
    {
        SetError(6);
        return nullptr;
    }
    it->second->refs.fetch_add(1);
    return it->second;
}

Object *AcquireKind(HANDLE h, Kind kind)
{
    Object *o = Acquire(h);
    if (o && o->kind != kind)
    {
        Release(o);
        SetError(6);
        return nullptr;
    }
    return o;
}

Object *AddRef(Object *o)
{
    std::lock_guard<std::mutex> lock(g_objectsLock);
    o->refs.fetch_add(1);
    return o;
}

// A handle owns a reference until CloseHandle removes its registry entry.
// Pending operations keep their own references after the handle is closed.
void Release(Object *object)
{
    if (object->refs.fetch_sub(1) == 1)
        delete object;
}

bool IsPseudoProcess(HANDLE h) { return h == (HANDLE)(intptr_t)-1; }
bool IsPseudoThread(HANDLE h) { return h == (HANDLE)(intptr_t)-2; }

// ---- synchronization objects --------------------------------------------------------------------------------------
struct Event : Object
{
    Event(bool manualReset, bool initial) : Object(Kind::Event), manual(manualReset), signaled(initial) {}
    const bool manual;
    bool signaled;
    int waiters = 0;      // threads currently blocked on this event
    int pulseTokens = 0;  // waiters a PulseEvent released but that have not run yet
};

struct Mutex : Object
{
    Mutex() : Object(Kind::Mutex) {}
    DWORD owner = 0;
    LONG count = 0;
    bool abandoned = false;
};

struct Semaphore : Object
{
    Semaphore(LONG initial, LONG maximum) : Object(Kind::Semaphore), count(initial), max(maximum) {}
    LONG count;
    const LONG max;
};

struct Process : Object
{
    explicit Process(pid_t p) : Object(Kind::Process), pid(p) {}
    pid_t pid;
    int pidfd = -1;
    ~Process() override { if (pidfd >= 0) close(pidfd); }
};

struct Snapshot : Object
{
    Snapshot() : Object(Kind::Snapshot) {}
    std::vector<DWORD> threads;
    pid_t pid = 0;
    size_t next = 0;
};

struct HeldMutexes
{
    std::vector<Mutex *> list;

    void Remember(Mutex *mutex)
    {
        list.push_back(mutex);
        AddRef(mutex);
    }

    void Forget(Mutex *mutex)
    {
        list.erase(std::find(list.begin(), list.end(), mutex));
        Release(mutex);
    }

    // The caller holds g_syncLock. Ownership keeps the object alive even after its last handle closes.
    void Abandon()
    {
        for (Mutex *mutex : list)
        {
            mutex->owner = 0;
            mutex->count = 0;
            mutex->abandoned = true;
            Release(mutex);
        }
        list.clear();
    }

    ~HeldMutexes()
    {
        if (list.empty())
            return;
        {
            std::lock_guard<std::mutex> lock(g_syncLock);
            Abandon();
        }
        g_syncCv.notify_all();
    }
};

static thread_local HeldMutexes t_heldMutexes;

// Threads --------------------------------------------------------------------------------------------------------------
struct Apc
{
    LPOVERLAPPED_COMPLETION_ROUTINE routine;
    DWORD error;
    DWORD bytes;
    LPOVERLAPPED overlapped;
};
static thread_local std::deque<Apc> t_apcs;

struct Thread : Object
{
    Thread() : Object(Kind::Thread) { sem_init(&resumeSem, 0, 0); sem_init(&ackSem, 0, 0); }
    ~Thread() override
    {
        if (hasGate)
            sem_destroy(&startGate);
        sem_destroy(&resumeSem);
        sem_destroy(&ackSem);
    }
    std::atomic<DWORD> id{0};    // written by the thread itself once it runs, read by whoever created or opened it
    pthread_t handle{};
    bool hasHandle = false;      // false for threads this process did not create through CreateThread
    bool created = false;        // created by CreateThread (so the exit path owns a reference)
    std::atomic<bool> finished{false}; // set (after exitCode) under g_syncLock; read lock-free
    DWORD exitCode = STILL_ACTIVE;
    std::atomic<int> suspendCount{0};
    sem_t resumeSem;
    sem_t ackSem;
    sem_t startGate;             // CREATE_SUSPENDED threads wait here before running their routine
    bool hasGate = false;        // startGate was initialised (CREATE_SUSPENDED)
    std::atomic<bool> gatePending{false};
    LPTHREAD_START_ROUTINE routine = nullptr;
    LPVOID parameter = nullptr;
    int priority = THREAD_PRIORITY_NORMAL;
    DWORD idealProcessor = 0;
};

static std::mutex g_threadsLock;
static std::unordered_map<DWORD, Thread *> &ThreadsById()
{
    static auto *map = new std::unordered_map<DWORD, Thread *>();
    return *map;
}

// The suspend signal handler finds its thread state without locks: a small open-addressed table keyed by kernel tid.
constexpr int kSuspendSlots = 1024;
static std::atomic<Thread *> g_suspendTable[kSuspendSlots];
static std::atomic<DWORD> g_suspendTids[kSuspendSlots];

// Slot id left by a removed entry so probes for later colliding entries keep going.
constexpr DWORD kSuspendTombstone = 0xFFFFFFFFu;

static void SuspendTableAdd(DWORD tid, Thread *t)
{
    for (DWORD reuse : { DWORD{0}, kSuspendTombstone })
    {
        for (int i = 0; i < kSuspendSlots; ++i)
        {
            const int slot = (int)((tid + i) % kSuspendSlots);
            DWORD expected = reuse;
            if (g_suspendTids[slot].compare_exchange_strong(expected, tid))
            {
                g_suspendTable[slot].store(t);
                return;
            }
        }
    }
}

static void SuspendTableRemove(DWORD tid)
{
    for (int i = 0; i < kSuspendSlots; ++i)
    {
        const int slot = (int)((tid + i) % kSuspendSlots);
        const DWORD current = g_suspendTids[slot].load();
        if (current == tid)
        {
            g_suspendTable[slot].store(nullptr);
            g_suspendTids[slot].store(kSuspendTombstone);
            return;
        }
        if (current == 0)
            return;
    }
}

static Thread *SuspendTableFind(DWORD tid)
{
    for (int i = 0; i < kSuspendSlots; ++i)
    {
        const int slot = (int)((tid + i) % kSuspendSlots);
        const DWORD current = g_suspendTids[slot].load();
        if (current == tid)
            return g_suspendTable[slot].load();
        if (current == 0)
            return nullptr;
    }
    return nullptr;
}

static const int kSuspendSignal = SIGRTMIN + 2;

static void SuspendHandler(int)
{
    const int savedErrno = errno;
    Thread *t = SuspendTableFind((DWORD)syscall(SYS_gettid));
    if (t)
    {
        for (;;)
        {
            if (t->suspendCount.load() > 0)
            {
                sem_post(&t->ackSem);
                while (sem_wait(&t->resumeSem) != 0 && errno == EINTR)
                    ;
            }
            else
                break;
        }
    }
    errno = savedErrno;
}

static void InstallSuspendHandler()
{
    static std::once_flag once;
    std::call_once(once, [] {
        struct sigaction sa = {};
        sa.sa_handler = SuspendHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        sigaction(kSuspendSignal, &sa, nullptr);
    });
}

// Registers the calling thread (the main thread, or a thread created elsewhere) so the Thread API can address it.
static Thread *RegisterForeign(DWORD tid, bool isSelf)
{
    std::lock_guard<std::mutex> lock(g_threadsLock);
    auto &map = ThreadsById();
    auto it = map.find(tid);
    if (it != map.end())
        return it->second;
    Thread *t = new Thread();
    t->id = tid;
    if (isSelf)
    {
        t->handle = pthread_self();
        t->hasHandle = true;
    }
    map[tid] = t; // the registry owns the creator reference
    InstallSuspendHandler();
    SuspendTableAdd(tid, t);
    return t;
}

static thread_local Thread *t_self = nullptr;

Thread *CurrentThreadState()
{
    if (!t_self)
        t_self = RegisterForeign(CurrentThreadId(), true);
    return t_self;
}

// Tries to take the object for `me`; true on success. `abandoned` reports a mutex whose owner exited.
static bool TryAcquire(Object *o, DWORD me, bool &abandoned)
{
    abandoned = false;
    switch (o->kind)
    {
    case Kind::Event:
    {
        auto *e = static_cast<Event *>(o);
        if (e->pulseTokens > 0)
        {
            --e->pulseTokens;
            return true;
        }
        if (!e->signaled)
            return false;
        if (!e->manual)
            e->signaled = false;
        return true;
    }
    case Kind::Mutex:
    {
        auto *m = static_cast<Mutex *>(o);
        if (m->count != 0 && m->owner != me)
            return false;
        if (m->count == 0)
            t_heldMutexes.Remember(m);
        abandoned = m->abandoned;
        m->abandoned = false;
        m->owner = me;
        ++m->count;
        return true;
    }
    case Kind::Semaphore:
    {
        auto *s = static_cast<Semaphore *>(o);
        if (s->count <= 0)
            return false;
        --s->count;
        return true;
    }
    case Kind::Thread:
        return static_cast<Thread *>(o)->finished;
    case Kind::Process:
    {
        auto *p = static_cast<Process *>(o);
        if (p->pid == getpid())
            return false;
        // A process is signaled once it has exited: gone, or a zombie waiting for its parent to collect it.
        char path[64];
        snprintf(path, sizeof(path), "/proc/%d/stat", (int)p->pid);
        FILE *f = fopen(path, "r");
        if (!f)
            return true;
        char buf[512];
        const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = 0;
        const char *close = strrchr(buf, ')');
        return close && (close[2] == 'Z' || close[2] == 'X');
    }
    default: // files and other handles are always "signaled": I/O here completes before the call returns
        return true;
    }
}

static bool CanAcquire(Object *o, DWORD me)
{
    switch (o->kind)
    {
    case Kind::Event:
    {
        auto *e = static_cast<Event *>(o);
        return e->pulseTokens > 0 || e->signaled;
    }
    case Kind::Mutex:
    {
        auto *m = static_cast<Mutex *>(o);
        return m->count == 0 || m->owner == me;
    }
    case Kind::Semaphore:
        return static_cast<Semaphore *>(o)->count > 0;
    case Kind::Thread:
        return static_cast<Thread *>(o)->finished;
    case Kind::Process:
    {
        bool a;
        return TryAcquire(o, me, a);
    }
    default:
        return true;
    }
}

// Runs the calling thread's queued I/O completion routines. Returns how many ran.
static int RunApcs()
{
    int n = 0;
    while (!t_apcs.empty())
    {
        Apc a = t_apcs.front();
        t_apcs.pop_front();
        a.routine(a.error, a.bytes, a.overlapped);
        ++n;
    }
    return n;
}

void QueueCompletion(LPOVERLAPPED_COMPLETION_ROUTINE routine, DWORD error, DWORD bytes, LPOVERLAPPED overlapped)
{
    t_apcs.push_back(Apc{routine, error, bytes, overlapped});
}

static DWORD WaitInternal(DWORD count, const HANDLE *handles, bool waitAll, DWORD ms, bool alertable)
{
    if (count == 0 || count > MAXIMUM_WAIT_OBJECTS || !handles)
    {
        SetError(kErrorInvalidParameter);
        return WAIT_FAILED;
    }
    std::vector<Object *> objects(count, nullptr);
    struct Releaser
    {
        std::vector<Object *> &list;
        ~Releaser() { for (Object *o : list) if (o) Release(o); }
    } releaser{objects};
    bool polled = false; // a foreign process has no change notification: poll while waiting on one
    for (DWORD i = 0; i < count; ++i)
    {
        if (IsPseudoThread(handles[i]))
            objects[i] = AddRef(CurrentThreadState());
        else if (IsPseudoProcess(handles[i]))
        {
            SetError(kErrorInvalidParameter); // the current process never becomes signaled while it can wait
            return WAIT_FAILED;
        }
        else
            objects[i] = Acquire(handles[i]);
        if (!objects[i])
            return WAIT_FAILED;
        polled |= objects[i]->kind == Kind::Process;
    }

    const DWORD me = CurrentThreadId();
    const bool forever = ms == INFINITE;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(forever ? 0 : ms);
    std::unique_lock<std::mutex> lock(g_syncLock);
    for (Object *o : objects)
        if (o->kind == Kind::Event)
            ++static_cast<Event *>(o)->waiters;

    // Takes whatever the wait is for. Called with the lock held; true when satisfied (result says how).
    auto satisfied = [&](DWORD &result) {
        bool abandoned = false;
        if (waitAll)
        {
            for (DWORD i = 0; i < count; ++i)
                if (!CanAcquire(objects[i], me))
                    return false;
            for (DWORD i = 0; i < count; ++i)
            {
                bool a;
                TryAcquire(objects[i], me, a);
                abandoned |= a;
            }
            result = abandoned ? WAIT_ABANDONED : WAIT_OBJECT_0;
            return true;
        }
        for (DWORD i = 0; i < count; ++i)
        {
            bool a;
            if (TryAcquire(objects[i], me, a))
            {
                result = (a ? WAIT_ABANDONED : WAIT_OBJECT_0) + i;
                return true;
            }
        }
        return false;
    };

    DWORD result = WAIT_TIMEOUT;
    bool runApcs = false;
    for (;;)
    {
        if (alertable && !t_apcs.empty())
        {
            result = WAIT_IO_COMPLETION;
            runApcs = true;
            break;
        }
        if (satisfied(result))
            break;
        if (ms == 0 || (!forever && std::chrono::steady_clock::now() >= deadline))
        {
            result = WAIT_TIMEOUT;
            break;
        }
        if (polled)
        {
            auto wake = std::chrono::steady_clock::now() + std::chrono::milliseconds(10);
            if (!forever && deadline < wake)
                wake = deadline;
            g_syncCv.wait_until(lock, wake);
        }
        else if (forever)
            g_syncCv.wait(lock);
        else
            g_syncCv.wait_until(lock, deadline);
    }
    for (Object *o : objects)
        if (o->kind == Kind::Event)
            --static_cast<Event *>(o)->waiters;
    lock.unlock();
    if (runApcs)
        RunApcs();
    return result;
}
} // namespace w32

using namespace w32;

// ---- errors / process ---------------------------------------------------------------------------------------------
DWORD GetLastError() { return t_lastError; }
void SetLastError(DWORD err) { t_lastError = err; }
DWORD GetCurrentThreadId() { return CurrentThreadId(); }
DWORD GetCurrentProcessId() { return (DWORD)getpid(); }
HANDLE GetCurrentThread() { return (HANDLE)(intptr_t)-2; }
HANDLE GetCurrentProcess() { return (HANDLE)(intptr_t)-1; }

[[noreturn]] void ExitProcess(UINT code)
{
    fflush(nullptr);
    _exit((int)code); // ExitProcess ends the other threads without unwinding them; atexit handlers would race with them
}

BOOL TerminateProcess(HANDLE process, UINT code)
{
    if (IsPseudoProcess(process))
        ExitProcess(code);
    Ref ref(process, Kind::Process);
    if (!ref.object)
        return FALSE;
    const pid_t pid = static_cast<Process *>(ref.object)->pid;
    if (pid == getpid())
        ExitProcess(code);
    if (kill(pid, SIGKILL) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

HANDLE OpenProcess(DWORD, BOOL, DWORD pid)
{
    if (pid == 0 || (kill((pid_t)pid, 0) != 0 && errno != EPERM))
    {
        SetError(pid == 0 ? kErrorInvalidParameter : 87);
        return nullptr;
    }
    return Publish(new Process((pid_t)pid));
}

static pid_t PidOf(HANDLE process)
{
    if (IsPseudoProcess(process))
        return getpid();
    Ref ref(process, Kind::Process);
    return ref.object ? static_cast<Process *>(ref.object)->pid : -1;
}

// ---- handles ------------------------------------------------------------------------------------------------------
BOOL CloseHandle(HANDLE h)
{
    if (IsPseudoProcess(h) || IsPseudoThread(h))
        return TRUE;
    Object *object;
    {
        std::lock_guard<std::mutex> lock(g_objectsLock);
        auto it = Handles().find(h);
        if (it == Handles().end())
        {
            SetError(6);
            return FALSE;
        }
        object = it->second;
        Handles().erase(it);
    }
    Release(object);
    return TRUE;
}

BOOL DuplicateHandle(HANDLE, HANDLE src, HANDLE, LPHANDLE dst, DWORD, BOOL, DWORD)
{
    if (!dst)
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    if (IsPseudoThread(src))
    {
        *dst = Publish(AddRef(CurrentThreadState()));
        return TRUE;
    }
    if (IsPseudoProcess(src))
    {
        *dst = Publish(new Process(getpid()));
        return TRUE;
    }
    Object *o = Acquire(src); // takes the new reference
    if (!o)
        return FALSE;
    *dst = Publish(o);
    return TRUE;
}

// ---- events -------------------------------------------------------------------------------------------------------
HANDLE CreateEventA(LPSECURITY_ATTRIBUTES, BOOL manualReset, BOOL initialState, LPCSTR)
{
    return Publish(new Event(manualReset != 0, initialState != 0));
}

HANDLE CreateEventW(LPSECURITY_ATTRIBUTES sa, BOOL manualReset, BOOL initialState, LPCWSTR)
{
    return CreateEventA(sa, manualReset, initialState, nullptr);
}

BOOL SetEvent(HANDLE h)
{
    Ref ref(h, Kind::Event);
    if (!ref.object)
        return FALSE;
    {
        std::lock_guard<std::mutex> lock(g_syncLock);
        static_cast<Event *>(ref.object)->signaled = true;
    }
    g_syncCv.notify_all();
    return TRUE;
}

BOOL ResetEvent(HANDLE h)
{
    Ref ref(h, Kind::Event);
    if (!ref.object)
        return FALSE;
    std::lock_guard<std::mutex> lock(g_syncLock);
    static_cast<Event *>(ref.object)->signaled = false;
    return TRUE;
}

BOOL PulseEvent(HANDLE h)
{
    Ref ref(h, Kind::Event);
    if (!ref.object)
        return FALSE;
    auto *e = static_cast<Event *>(ref.object);
    {
        std::lock_guard<std::mutex> lock(g_syncLock);
        e->pulseTokens = e->manual ? e->waiters : (e->waiters > 0 ? 1 : 0);
        e->signaled = false;
    }
    g_syncCv.notify_all();
    return TRUE;
}

// ---- mutexes and semaphores ---------------------------------------------------------------------------------------
HANDLE CreateMutexA(LPSECURITY_ATTRIBUTES, BOOL initialOwner, LPCSTR)
{
    auto *m = new Mutex();
    if (initialOwner)
    {
        m->owner = CurrentThreadId();
        m->count = 1;
        t_heldMutexes.Remember(m);
    }
    return Publish(m);
}

HANDLE CreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL initialOwner, LPCWSTR) { return CreateMutexA(sa, initialOwner, nullptr); }

HANDLE OpenMutexA(DWORD, BOOL, LPCSTR)
{
    SetError(2); // named kernel objects are per process here: there is nothing to open by name
    return nullptr;
}

BOOL ReleaseMutex(HANDLE h)
{
    Ref ref(h, Kind::Mutex);
    if (!ref.object)
        return FALSE;
    auto *m = static_cast<Mutex *>(ref.object);
    {
        std::lock_guard<std::mutex> lock(g_syncLock);
        if (m->count == 0 || m->owner != CurrentThreadId())
        {
            SetError(288); // ERROR_NOT_OWNER
            return FALSE;
        }
        if (--m->count == 0)
        {
            m->owner = 0;
            t_heldMutexes.Forget(m);
        }
    }
    g_syncCv.notify_all();
    return TRUE;
}

HANDLE CreateSemaphoreA(LPSECURITY_ATTRIBUTES, LONG initialCount, LONG maximumCount, LPCSTR)
{
    if (maximumCount <= 0 || initialCount < 0 || initialCount > maximumCount)
    {
        SetError(kErrorInvalidParameter);
        return nullptr;
    }
    return Publish(new Semaphore(initialCount, maximumCount));
}

BOOL ReleaseSemaphore(HANDLE h, LONG releaseCount, LPLONG previousCount)
{
    Ref ref(h, Kind::Semaphore);
    if (!ref.object)
        return FALSE;
    auto *s = static_cast<Semaphore *>(ref.object);
    {
        std::lock_guard<std::mutex> lock(g_syncLock);
        if (releaseCount <= 0 || s->count > s->max - releaseCount)
        {
            SetError(298); // ERROR_TOO_MANY_POSTS
            return FALSE;
        }
        if (previousCount)
            *previousCount = s->count;
        s->count += releaseCount;
    }
    g_syncCv.notify_all();
    return TRUE;
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms) { return WaitInternal(1, &h, false, ms, false); }
DWORD WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL alertable) { return WaitInternal(1, &h, false, ms, alertable != 0); }
DWORD WaitForMultipleObjects(DWORD count, const HANDLE *handles, BOOL waitAll, DWORD ms)
{
    return WaitInternal(count, handles, waitAll != 0, ms, false);
}
DWORD WaitForMultipleObjectsEx(DWORD count, const HANDLE *handles, BOOL waitAll, DWORD ms, BOOL alertable)
{
    return WaitInternal(count, handles, waitAll != 0, ms, alertable != 0);
}

DWORD SignalObjectAndWait(HANDLE toSignal, HANDLE toWaitOn, DWORD ms, BOOL alertable)
{
    Object *o = Acquire(toSignal);
    if (!o)
        return WAIT_FAILED;
    bool ok = true;
    switch (o->kind)
    {
    case Kind::Event: ok = SetEvent(toSignal); break;
    case Kind::Mutex: ok = ReleaseMutex(toSignal); break;
    case Kind::Semaphore: ok = ReleaseSemaphore(toSignal, 1, nullptr); break;
    default: SetError(6); ok = false; break;
    }
    Release(o);
    return ok ? WaitInternal(1, &toWaitOn, false, ms, alertable != 0) : WAIT_FAILED;
}

// ---- critical sections ---------------------------------------------------------------------------------------------
static_assert(sizeof(pthread_mutex_t) <= sizeof(CRITICAL_SECTION), "CRITICAL_SECTION must hold a pthread mutex");
static pthread_mutex_t *Mtx(LPCRITICAL_SECTION cs) { return reinterpret_cast<pthread_mutex_t *>(cs); }

void InitializeCriticalSection(LPCRITICAL_SECTION cs)
{
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(Mtx(cs), &attr);
    pthread_mutexattr_destroy(&attr);
}
BOOL InitializeCriticalSectionAndSpinCount(LPCRITICAL_SECTION cs, DWORD) { InitializeCriticalSection(cs); return TRUE; }
BOOL InitializeCriticalSectionEx(LPCRITICAL_SECTION cs, DWORD, DWORD) { InitializeCriticalSection(cs); return TRUE; }
void DeleteCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_destroy(Mtx(cs)); }
void EnterCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_lock(Mtx(cs)); }
BOOL TryEnterCriticalSection(LPCRITICAL_SECTION cs) { return pthread_mutex_trylock(Mtx(cs)) == 0; }
void LeaveCriticalSection(LPCRITICAL_SECTION cs) { pthread_mutex_unlock(Mtx(cs)); }

// ---- SRW locks and condition variables (futex words stored in the pointer-sized object) ---------------------------
namespace
{
static_assert(sizeof(SRWLOCK) == sizeof(void *) && sizeof(CONDITION_VARIABLE) == sizeof(void *));
static_assert(alignof(SRWLOCK) >= std::atomic_ref<uint32_t>::required_alignment &&
              alignof(CONDITION_VARIABLE) >= std::atomic_ref<uint32_t>::required_alignment);
static_assert(std::atomic_ref<uint32_t>::is_always_lock_free);

long FutexWait(uint32_t &word, uint32_t expected, const timespec *deadline)
{
    long result;
    do
    {
        result = syscall(SYS_futex, &word, FUTEX_WAIT_BITSET_PRIVATE, expected, deadline, nullptr, FUTEX_BITSET_MATCH_ANY);
    } while (result == -1 && errno == EINTR);
    return result;
}
void FutexWake(uint32_t &word, int count) { syscall(SYS_futex, &word, FUTEX_WAKE_PRIVATE, count, nullptr, nullptr, 0); }
constexpr uint32_t kExclusive = 0x80000000u;
} // namespace

void InitializeSRWLock(PSRWLOCK l) { l->state = 0; }

void AcquireSRWLockExclusive(PSRWLOCK l)
{
    std::atomic_ref<uint32_t> w(l->state);
    for (;;)
    {
        uint32_t v = w.load();
        if (v == 0 && w.compare_exchange_weak(v, kExclusive))
            return;
        if (v != 0)
            FutexWait(l->state, v, nullptr);
    }
}

void ReleaseSRWLockExclusive(PSRWLOCK l)
{
    std::atomic_ref<uint32_t> w(l->state);
    w.store(0);
    FutexWake(l->state, INT32_MAX);
}

void AcquireSRWLockShared(PSRWLOCK l)
{
    std::atomic_ref<uint32_t> w(l->state);
    for (;;)
    {
        uint32_t v = w.load();
        if (!(v & kExclusive) && w.compare_exchange_weak(v, v + 1))
            return;
        if (v & kExclusive)
            FutexWait(l->state, v, nullptr);
    }
}

void ReleaseSRWLockShared(PSRWLOCK l)
{
    std::atomic_ref<uint32_t> w(l->state);
    if (w.fetch_sub(1) == 1)
        FutexWake(l->state, INT32_MAX);
}

BOOLEAN TryAcquireSRWLockExclusive(PSRWLOCK l)
{
    uint32_t zero = 0;
    return std::atomic_ref<uint32_t>(l->state).compare_exchange_strong(zero, kExclusive);
}

BOOLEAN TryAcquireSRWLockShared(PSRWLOCK l)
{
    std::atomic_ref<uint32_t> w(l->state);
    uint32_t v = w.load();
    while (!(v & kExclusive))
        if (w.compare_exchange_weak(v, v + 1))
            return TRUE;
    return FALSE;
}

void InitializeConditionVariable(PCONDITION_VARIABLE cv) { cv->state = 0; }

static BOOL SleepCv(PCONDITION_VARIABLE cv, DWORD ms, void (*unlock)(void *), void (*lock)(void *), void *arg)
{
    const uint32_t observed = std::atomic_ref<uint32_t>(cv->state).load();
    unlock(arg);
    timespec deadline{};
    if (ms != INFINITE)
    {
        constexpr uint64_t nsPerSecond = 1000000000;
        const uint64_t ns = MonotonicNs() + uint64_t(ms) * 1000000;
        deadline = {static_cast<time_t>(ns / nsPerSecond), static_cast<long>(ns % nsPerSecond)};
    }
    const long result = FutexWait(cv->state, observed, ms == INFINITE ? nullptr : &deadline);
    const int error = result == -1 ? errno : 0;
    lock(arg);
    if (error == 0 || error == EAGAIN) // the word changed before the kernel started waiting
        return TRUE;
    SetError(ErrnoToWin32(error));
    return FALSE;
}

BOOL SleepConditionVariableCS(PCONDITION_VARIABLE cv, PCRITICAL_SECTION cs, DWORD ms)
{
    return SleepCv(cv, ms, [](void *p) { LeaveCriticalSection((LPCRITICAL_SECTION)p); },
                   [](void *p) { EnterCriticalSection((LPCRITICAL_SECTION)p); }, cs);
}

BOOL SleepConditionVariableSRW(PCONDITION_VARIABLE cv, PSRWLOCK l, DWORD ms, ULONG flags)
{
    struct Arg { PSRWLOCK l; bool shared; } arg{l, (flags & 1u) != 0}; // CONDITION_VARIABLE_LOCKMODE_SHARED
    return SleepCv(cv, ms,
                   [](void *p) { auto *a = (Arg *)p; a->shared ? ReleaseSRWLockShared(a->l) : ReleaseSRWLockExclusive(a->l); },
                   [](void *p) { auto *a = (Arg *)p; a->shared ? AcquireSRWLockShared(a->l) : AcquireSRWLockExclusive(a->l); }, &arg);
}

void WakeConditionVariable(PCONDITION_VARIABLE cv)
{
    std::atomic_ref<uint32_t>(cv->state).fetch_add(1);
    FutexWake(cv->state, 1);
}

void WakeAllConditionVariable(PCONDITION_VARIABLE cv)
{
    std::atomic_ref<uint32_t>(cv->state).fetch_add(1);
    FutexWake(cv->state, INT32_MAX);
}

// ---- thread local storage -----------------------------------------------------------------------------------------
namespace
{
constexpr DWORD kTlsSlots = 1088;
std::mutex g_tlsLock;
// Odd generations are allocated. Reuse invalidates every thread's previous value for the index.
std::atomic<uint64_t> g_tlsGeneration[kTlsSlots];
struct TlsValue
{
    uint64_t generation;
    void *value;
};
thread_local TlsValue t_tls[kTlsSlots];
} // namespace

DWORD TlsAlloc()
{
    std::lock_guard<std::mutex> lock(g_tlsLock);
    for (DWORD i = 0; i < kTlsSlots; ++i)
    {
        const uint64_t generation = g_tlsGeneration[i].load(std::memory_order_relaxed);
        if ((generation & 1) == 0)
        {
            g_tlsGeneration[i].store(generation + 1, std::memory_order_relaxed);
            return i;
        }
    }
    SetError(8);
    return TLS_OUT_OF_INDEXES;
}

BOOL TlsFree(DWORD index)
{
    std::lock_guard<std::mutex> lock(g_tlsLock);
    if (index >= kTlsSlots || (g_tlsGeneration[index].load(std::memory_order_relaxed) & 1) == 0)
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    g_tlsGeneration[index].fetch_add(1, std::memory_order_relaxed);
    return TRUE;
}

LPVOID TlsGetValue(DWORD index)
{
    if (index >= kTlsSlots)
    {
        SetError(kErrorInvalidParameter);
        return nullptr;
    }
    SetError(0);
    const TlsValue &slot = t_tls[index];
    return slot.generation == g_tlsGeneration[index].load(std::memory_order_relaxed) ? slot.value : nullptr;
}

BOOL TlsSetValue(DWORD index, LPVOID value)
{
    if (index >= kTlsSlots)
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    t_tls[index] = {g_tlsGeneration[index].load(std::memory_order_relaxed), value};
    return TRUE;
}

// ---- threads ------------------------------------------------------------------------------------------------------
static void *ThreadMain(void *arg)
{
    auto *t = static_cast<Thread *>(arg);
    const DWORD id = CurrentThreadId();
    t_self = t;
    t->handle = pthread_self();
    t->hasHandle = true;
    {
        std::lock_guard<std::mutex> lock(g_threadsLock);
        ThreadsById()[id] = t;
    }
    SuspendTableAdd(id, t);
    t->id.store(id);
    t->id.notify_all();
    if (t->hasGate)
        while (sem_wait(&t->startGate) != 0 && errno == EINTR)
            ;
    const DWORD code = t->routine(t->parameter);
    {
        std::lock_guard<std::mutex> lock(g_syncLock);
        t_heldMutexes.Abandon();
        t->exitCode = code;
        t->finished = true;
    }
    g_syncCv.notify_all();
    SuspendTableRemove(t->id);
    {
        std::lock_guard<std::mutex> lock(g_threadsLock);
        auto it = ThreadsById().find(t->id);
        if (it != ThreadsById().end() && it->second == t)
            ThreadsById().erase(it);
    }
    t_self = nullptr;
    Release(t); // the thread's own reference; the handle keeps the record alive while a caller still holds it
    return nullptr;
}

HANDLE CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T stackSize, LPTHREAD_START_ROUTINE start, LPVOID param, DWORD flags,
                    LPDWORD threadId)
{
    if (!start || stackSize > std::numeric_limits<SIZE_T>::max() / 2)
    {
        SetError(kErrorInvalidParameter);
        return nullptr;
    }

    pthread_attr_t attr;
    int result = pthread_attr_init(&attr);
    if (result != 0)
    {
        SetError(ErrnoToWin32(result));
        return nullptr;
    }
    result = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    // Win32 stack sizes were chosen for 32-bit frames. The native frames need more space.
    if (result == 0 && stackSize != 0)
        result = pthread_attr_setstacksize(&attr, std::max<SIZE_T>(2u << 20, stackSize * 2));
    if (result != 0)
    {
        pthread_attr_destroy(&attr);
        SetError(ErrnoToWin32(result));
        return nullptr;
    }

    InstallSuspendHandler();
    auto *t = new Thread();
    t->routine = start;
    t->parameter = param;
    t->created = true;
    if (flags & CREATE_SUSPENDED)
    {
        if (sem_init(&t->startGate, 0, 0) != 0)
        {
            const DWORD error = ErrnoToWin32(errno);
            pthread_attr_destroy(&attr);
            delete t;
            SetError(error);
            return nullptr;
        }
        t->suspendCount.store(1);
        t->hasGate = true;
        t->gatePending.store(true);
    }
    t->refs.store(2); // the handle's and the running thread's
    HANDLE handle = Publish(t);
    pthread_t thread;
    result = pthread_create(&thread, &attr, ThreadMain, t);
    pthread_attr_destroy(&attr);
    if (result != 0)
    {
        CloseHandle(handle);
        Release(t);
        SetError(ErrnoToWin32(result));
        return nullptr;
    }
    t->id.wait(0);
    if (threadId)
        *threadId = t->id;
    return handle;
}

// A thread handle (or the GetCurrentThread() pseudo handle) resolved to its record for the length of a call.
struct ThreadRef
{
    explicit ThreadRef(HANDLE h)
    {
        owned = !IsPseudoThread(h);
        t = owned ? static_cast<Thread *>(AcquireKind(h, Kind::Thread)) : CurrentThreadState();
    }
    ~ThreadRef() { if (t && owned) Release(t); }
    ThreadRef(const ThreadRef &) = delete;
    ThreadRef &operator=(const ThreadRef &) = delete;
    Thread *t;
    bool owned;
};

DWORD ResumeThread(HANDLE h)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return (DWORD)-1;
    int previous = t->suspendCount.load();
    while (previous > 0 && !t->suspendCount.compare_exchange_weak(previous, previous - 1))
        ;
    if (previous == 1)
    {
        if (t->gatePending.exchange(false))
            sem_post(&t->startGate); // a thread created suspended that has not started its routine yet
        sem_post(&t->resumeSem);     // a thread stopped by SuspendThread (a stale post only costs the handler one re-check)
    }
    return (DWORD)previous;
}

DWORD SuspendThread(HANDLE h)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return (DWORD)-1;
    DWORD result = (DWORD)-1;
    if (t->finished)
        SetError(5);
    else
    {
        const int previous = t->suspendCount.fetch_add(1);
        result = (DWORD)previous;
        if (previous == 0)
        {
            if (t->id == CurrentThreadId())
            {
                // Suspending oneself: stop here until another thread resumes this one.
                while (t->suspendCount.load() > 0)
                    while (sem_wait(&t->resumeSem) != 0 && errno == EINTR)
                        ;
            }
            else if (syscall(SYS_tgkill, getpid(), (pid_t)t->id, kSuspendSignal) == 0)
            {
                // A thread that finishes after the signal is sent no longer finds its record in the handler and never
                // acknowledges: stop waiting once it is marked finished.
                for (;;)
                {
                    timespec deadline;
                    clock_gettime(CLOCK_REALTIME, &deadline);
                    deadline.tv_nsec += 10000000;
                    if (deadline.tv_nsec >= 1000000000)
                    {
                        deadline.tv_sec += 1;
                        deadline.tv_nsec -= 1000000000;
                    }
                    if (sem_timedwait(&t->ackSem, &deadline) == 0)
                        break;
                    if (errno != EINTR && t->finished)
                    {
                        t->suspendCount.fetch_sub(1);
                        SetError(5);
                        result = (DWORD)-1;
                        break;
                    }
                }
            }
            else
            {
                t->suspendCount.fetch_sub(1);
                SetErrnoError();
                result = (DWORD)-1;
            }
        }
    }
    return result;
}

BOOL TerminateThread(HANDLE h, DWORD code)
{
    Ref ref(h, Kind::Thread);
    if (!ref.object)
        return FALSE;
    auto *t = static_cast<Thread *>(ref.object);
    if (!t->created || !t->hasHandle || t->finished)
    {
        SetError(5);
        return FALSE;
    }
    pthread_cancel(t->handle);
    {
        std::lock_guard<std::mutex> lock(g_syncLock);
        t->exitCode = code;
        t->finished = true;
    }
    g_syncCv.notify_all();
    return TRUE;
}

BOOL GetExitCodeThread(HANDLE h, LPDWORD code)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return FALSE;
    if (code)
        *code = t->finished ? t->exitCode : (DWORD)STILL_ACTIVE;
    return TRUE;
}

static int PriorityToNice(int priority)
{
    switch (priority)
    {
    case THREAD_PRIORITY_IDLE: return 19;
    case THREAD_PRIORITY_LOWEST: return 10;
    case THREAD_PRIORITY_BELOW_NORMAL: return 5;
    case THREAD_PRIORITY_NORMAL: return 0;
    case THREAD_PRIORITY_ABOVE_NORMAL: return -5;
    case THREAD_PRIORITY_HIGHEST: return -10;
    case THREAD_PRIORITY_TIME_CRITICAL: return -15;
    default: return priority < 0 ? 10 : -10;
    }
}

BOOL SetThreadPriority(HANDLE h, int priority)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return FALSE;
    BOOL ok = TRUE;
    // Linux thread priority is the per-thread nice value; raising it needs CAP_SYS_NICE and fails for ordinary users.
    if (setpriority(PRIO_PROCESS, (id_t)t->id, PriorityToNice(priority)) != 0)
    {
        SetErrnoError();
        ok = FALSE;
    }
    else
        t->priority = priority;
    return ok;
}

int GetThreadPriority(HANDLE h)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return 0x7FFFFFFF; // THREAD_PRIORITY_ERROR_RETURN
    const int priority = t->priority;
    return priority;
}

DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return 0;
    DWORD_PTR previous = 0;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (sched_getaffinity((pid_t)t->id, sizeof(set), &set) == 0)
        for (int i = 0; i < 64 && i < CPU_SETSIZE; ++i)
            if (CPU_ISSET(i, &set))
                previous |= (DWORD_PTR)1 << i;
    cpu_set_t wanted;
    CPU_ZERO(&wanted);
    for (int i = 0; i < 64 && i < CPU_SETSIZE; ++i)
        if (mask & ((DWORD_PTR)1 << i))
            CPU_SET(i, &wanted);
    if (sched_setaffinity((pid_t)t->id, sizeof(wanted), &wanted) != 0)
    {
        SetErrnoError();
        previous = 0;
    }
    return previous;
}

// Linux has no per-thread "ideal processor": the value is remembered and reported, and the scheduler is left free.
// (The Windows documentation allows the scheduler to ignore it.)
DWORD SetThreadIdealProcessor(HANDLE h, DWORD processor)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return (DWORD)-1;
    const DWORD previous = t->idealProcessor;
    t->idealProcessor = processor;
    return previous;
}

static bool ThreadCpuNs(DWORD tid, uint64_t &userNs, uint64_t &kernelNs, uint64_t *startTicks)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%u/stat", tid);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char buf[1024];
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    const char *p = strrchr(buf, ')');
    if (!p)
        return false;
    unsigned long long utime = 0, stime = 0, start = 0;
    // fields after the command: state ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime ...
    if (sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu %*d %*d %*d %*d %*d %*d %llu", &utime, &stime, &start) < 2)
        return false;
    const uint64_t tickNs = 1000000000ull / (uint64_t)sysconf(_SC_CLK_TCK);
    userNs = utime * tickNs;
    kernelNs = stime * tickNs;
    if (startTicks)
        *startTicks = start;
    return true;
}

BOOL QueryThreadCycleTime(HANDLE h, PULONG64 cycles)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return FALSE;
    BOOL ok = FALSE;
    if (t->id == CurrentThreadId())
    {
        timespec ts;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
        *cycles = CpuCyclesFromNs((uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
        ok = TRUE;
    }
    else
    {
        uint64_t u, k;
        if (ThreadCpuNs(t->id, u, k, nullptr))
        {
            *cycles = CpuCyclesFromNs(u + k);
            ok = TRUE;
        }
        else
            SetError(kErrorInvalidParameter);
    }
    return ok;
}

BOOL QueryProcessCycleTime(HANDLE process, PULONG64 cycles)
{
    const pid_t pid = PidOf(process);
    if (pid < 0)
        return FALSE;
    if (pid == getpid())
    {
        timespec ts;
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
        *cycles = CpuCyclesFromNs((uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
        return TRUE;
    }
    clockid_t clock;
    if (clock_getcpuclockid(pid, &clock) != 0)
    {
        SetError(5);
        return FALSE;
    }
    timespec ts;
    clock_gettime(clock, &ts);
    *cycles = CpuCyclesFromNs((uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec);
    return TRUE;
}

DWORD GetThreadId(HANDLE h)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return 0;
    const DWORD id = t->id;
    return id;
}

HANDLE OpenThread(DWORD, BOOL, DWORD threadId)
{
    {
        std::lock_guard<std::mutex> lock(g_threadsLock);
        auto it = ThreadsById().find(threadId);
        if (it != ThreadsById().end())
            return Publish(AddRef(it->second));
    }
    char path[64];
    snprintf(path, sizeof(path), "/proc/self/task/%u", threadId);
    if (access(path, F_OK) != 0)
    {
        SetError(kErrorInvalidParameter);
        return nullptr;
    }
    return Publish(AddRef(RegisterForeign(threadId, threadId == CurrentThreadId())));
}

BOOL GetThreadContext(HANDLE, PCONTEXT)
{
    SetError(w32::kErrorCallNotImplemented); // register state of another thread is not exposed (needs ptrace)
    return FALSE;
}

BOOL GetThreadTimes(HANDLE h, LPFILETIME creation, LPFILETIME exitTime, LPFILETIME kernel, LPFILETIME user)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return FALSE;
    uint64_t u = 0, k = 0, start = 0;
    const bool ok = ThreadCpuNs(t->id, u, k, &start);
    if (!ok)
        SetError(kErrorInvalidParameter);
    else
    {
        // start time is in clock ticks since boot: convert through the boot time in /proc/stat
        FILE *f = fopen("/proc/stat", "r");
        long btime = 0;
        char line[256];
        while (f && fgets(line, sizeof(line), f))
            if (sscanf(line, "btime %ld", &btime) == 1)
                break;
        if (f)
            fclose(f);
        const int64_t startNs = (int64_t)(start * (1000000000ull / (uint64_t)sysconf(_SC_CLK_TCK)));
        if (creation)
            *creation = UnixToFileTime(btime + startNs / 1000000000ll, (long)(startNs % 1000000000ll));
        if (exitTime)
            *exitTime = FILETIME{0, 0};
        if (kernel)
        {
            const uint64_t ticks = k / 100;
            *kernel = FILETIME{(DWORD)(ticks & 0xFFFFFFFFu), (DWORD)(ticks >> 32)};
        }
        if (user)
        {
            const uint64_t ticks = u / 100;
            *user = FILETIME{(DWORD)(ticks & 0xFFFFFFFFu), (DWORD)(ticks >> 32)};
        }
    }
    return ok;
}

void Sleep(DWORD ms)
{
    timespec ts{(time_t)(ms / 1000), (long)(ms % 1000) * 1000000l};
    while (nanosleep(&ts, &ts) == -1 && errno == EINTR)
        ;
}

DWORD SleepEx(DWORD ms, BOOL alertable)
{
    if (!alertable)
    {
        Sleep(ms);
        return 0;
    }
    // An alertable sleep ends early when an I/O completion routine is queued for this thread.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    for (;;)
    {
        if (!t_apcs.empty())
        {
            RunApcs();
            return WAIT_IO_COMPLETION;
        }
        if (ms != INFINITE && std::chrono::steady_clock::now() >= deadline)
            return 0;
        timespec ts{0, 1000000l};
        nanosleep(&ts, nullptr);
    }
}

BOOL SwitchToThread()
{
    sched_yield();
    return TRUE;
}

BOOL SetThreadDescriptionA(HANDLE h, const char *name)
{
    ThreadRef ref(h);
    Thread *t = ref.t;
    if (!t)
        return FALSE;
    BOOL ok = FALSE;
    if (t->hasHandle)
    {
        char shortName[16];
        snprintf(shortName, sizeof(shortName), "%s", name ? name : "");
        ok = pthread_setname_np(t->handle, shortName) == 0;
    }
    return ok;
}

void Sys_PlatSetCurrentThreadName(const char *name)
{
    char shortName[16]; // the kernel keeps 15 characters
    snprintf(shortName, sizeof(shortName), "%s", name ? name : "");
    pthread_setname_np(pthread_self(), shortName);
}

// ---- time ---------------------------------------------------------------------------------------------------------
BOOL QueryPerformanceCounter(LARGE_INTEGER *count)
{
    count->QuadPart = (LONGLONG)MonotonicNs();
    return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER *freq)
{
    freq->QuadPart = 1000000000ll;
    return TRUE;
}

ULONGLONG GetTickCount64() { return MonotonicNs() / 1000000ull; }
DWORD GetTickCount() { return (DWORD)GetTickCount64(); }
DWORD timeGetTime() { return (DWORD)GetTickCount64(); }
// Linux timers are not tied to a system-wide tick rate that a process can raise; nanosleep is already fine-grained.
MMRESULT timeBeginPeriod(UINT) { return TIMERR_NOERROR; }
MMRESULT timeEndPeriod(UINT) { return TIMERR_NOERROR; }

static void FillSystemTime(const tm &t, long nanoseconds, LPSYSTEMTIME st)
{
    st->wYear = (WORD)(t.tm_year + 1900);
    st->wMonth = (WORD)(t.tm_mon + 1);
    st->wDayOfWeek = (WORD)t.tm_wday;
    st->wDay = (WORD)t.tm_mday;
    st->wHour = (WORD)t.tm_hour;
    st->wMinute = (WORD)t.tm_min;
    st->wSecond = (WORD)(t.tm_sec > 59 ? 59 : t.tm_sec);
    st->wMilliseconds = (WORD)(nanoseconds / 1000000);
}

void GetSystemTime(LPSYSTEMTIME st)
{
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    tm t;
    gmtime_r(&ts.tv_sec, &t);
    FillSystemTime(t, ts.tv_nsec, st);
}

void GetLocalTime(LPSYSTEMTIME st)
{
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    tm t;
    localtime_r(&ts.tv_sec, &t);
    FillSystemTime(t, ts.tv_nsec, st);
}

void GetSystemTimeAsFileTime(LPFILETIME ft)
{
    timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    *ft = UnixToFileTime(ts.tv_sec, ts.tv_nsec);
}

BOOL FileTimeToSystemTime(const FILETIME *ft, LPSYSTEMTIME st)
{
    const uint64_t ticks = ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    const int64_t seconds = (int64_t)(ticks / 10000000ull) - 11644473600ll;
    const time_t tt = (time_t)seconds;
    tm t;
    if (!gmtime_r(&tt, &t))
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    FillSystemTime(t, (long)(ticks % 10000000ull) * 100l, st);
    return TRUE;
}

BOOL SystemTimeToFileTime(const SYSTEMTIME *st, LPFILETIME ft)
{
    if (st->wYear < 1601 || st->wYear > 30827 || st->wMonth < 1 || st->wMonth > 12 || st->wDay < 1 || st->wDay > 31 || st->wHour > 23 || st->wMinute > 59 ||
        st->wSecond > 59 || st->wMilliseconds > 999)
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    tm t = {};
    t.tm_year = st->wYear - 1900;
    t.tm_mon = st->wMonth - 1;
    t.tm_mday = st->wDay;
    t.tm_hour = st->wHour;
    t.tm_min = st->wMinute;
    t.tm_sec = st->wSecond;
    const time_t seconds = timegm(&t);
    *ft = UnixToFileTime((int64_t)seconds, (long)st->wMilliseconds * 1000000l);
    return TRUE;
}

BOOL FileTimeToLocalFileTime(const FILETIME *ft, LPFILETIME local)
{
    const uint64_t ticks = ((uint64_t)ft->dwHighDateTime << 32) | ft->dwLowDateTime;
    const time_t seconds = (time_t)(ticks / 10000000ull) - 11644473600ll;
    tm t;
    localtime_r(&seconds, &t);
    const uint64_t shifted = ticks + (uint64_t)((int64_t)t.tm_gmtoff * 10000000ll);
    local->dwLowDateTime = (DWORD)(shifted & 0xFFFFFFFFu);
    local->dwHighDateTime = (DWORD)(shifted >> 32);
    return TRUE;
}

LONG CompareFileTime(const FILETIME *a, const FILETIME *b)
{
    const uint64_t x = ((uint64_t)a->dwHighDateTime << 32) | a->dwLowDateTime;
    const uint64_t y = ((uint64_t)b->dwHighDateTime << 32) | b->dwLowDateTime;
    return x < y ? -1 : (x > y ? 1 : 0);
}

// ---- process and system information -------------------------------------------------------------------------------
static bool ReadProcStat(pid_t pid, unsigned long long &utime, unsigned long long &stime, unsigned long long &start,
                         unsigned long long &minflt, unsigned long long &majflt)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    char buf[2048];
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    const char *p = strrchr(buf, ')');
    if (!p)
        return false;
    // after the command: state ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime cutime cstime
    //                    priority nice threads itrealvalue starttime
    return sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %llu %*u %llu %*u %llu %llu %*d %*d %*d %*d %*d %*d %llu", &minflt,
                  &majflt, &utime, &stime, &start) == 5;
}

static void TicksToFileTime(unsigned long long ticks, LPFILETIME out)
{
    const uint64_t v = ticks * (10000000ull / (uint64_t)sysconf(_SC_CLK_TCK));
    out->dwLowDateTime = (DWORD)(v & 0xFFFFFFFFu);
    out->dwHighDateTime = (DWORD)(v >> 32);
}

BOOL GetProcessTimes(HANDLE process, LPFILETIME creation, LPFILETIME exitTime, LPFILETIME kernel, LPFILETIME user)
{
    const pid_t pid = PidOf(process);
    unsigned long long utime, stime, start, minflt, majflt;
    if (pid < 0 || !ReadProcStat(pid, utime, stime, start, minflt, majflt))
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    if (creation)
    {
        long btime = 0;
        FILE *f = fopen("/proc/stat", "r");
        char line[256];
        while (f && fgets(line, sizeof(line), f))
            if (sscanf(line, "btime %ld", &btime) == 1)
                break;
        if (f)
            fclose(f);
        const unsigned long long hz = (unsigned long long)sysconf(_SC_CLK_TCK);
        *creation = UnixToFileTime((int64_t)btime + (int64_t)(start / hz), (long)((start % hz) * (1000000000ull / hz)));
    }
    if (exitTime)
        *exitTime = FILETIME{0, 0};
    if (kernel)
        TicksToFileTime(stime, kernel);
    if (user)
        TicksToFileTime(utime, user);
    return TRUE;
}

BOOL GetSystemTimes(LPFILETIME idle, LPFILETIME kernel, LPFILETIME user)
{
    FILE *f = fopen("/proc/stat", "r");
    if (!f)
    {
        SetErrnoError();
        return FALSE;
    }
    unsigned long long u = 0, n = 0, s = 0, i = 0, io = 0, irq = 0, sirq = 0;
    const int got = fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu", &u, &n, &s, &i, &io, &irq, &sirq);
    fclose(f);
    if (got < 4)
    {
        SetError(kErrorGenFailure);
        return FALSE;
    }
    if (idle)
        TicksToFileTime(i + io, idle);
    if (kernel)
        TicksToFileTime(s + irq + sirq + i + io, kernel); // Windows counts idle time inside kernel time
    if (user)
        TicksToFileTime(u + n, user);
    return TRUE;
}

BOOL GetProcessHandleCount(HANDLE process, PDWORD count)
{
    const pid_t pid = PidOf(process);
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/fd", (int)pid);
    DIR *d = pid < 0 ? nullptr : opendir(path);
    if (!d)
    {
        SetErrnoError();
        return FALSE;
    }
    DWORD n = 0;
    while (dirent *e = readdir(d))
        if (e->d_name[0] != '.')
            ++n;
    closedir(d);
    *count = n;
    return TRUE;
}

BOOL GetProcessMemoryInfo(HANDLE process, PPROCESS_MEMORY_COUNTERS counters, DWORD cb)
{
    const pid_t pid = PidOf(process);
    if (pid < 0 || cb < sizeof(PROCESS_MEMORY_COUNTERS))
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/status", (int)pid);
    FILE *f = fopen(path, "r");
    if (!f)
    {
        SetErrnoError();
        return FALSE;
    }
    unsigned long long vmSize = 0, vmPeak = 0, vmRss = 0, vmHwm = 0, vmData = 0, vmSwap = 0;
    char line[256];
    while (fgets(line, sizeof(line), f))
    {
        sscanf(line, "VmSize: %llu", &vmSize);
        sscanf(line, "VmPeak: %llu", &vmPeak);
        sscanf(line, "VmRSS: %llu", &vmRss);
        sscanf(line, "VmHWM: %llu", &vmHwm);
        sscanf(line, "VmData: %llu", &vmData);
        sscanf(line, "VmSwap: %llu", &vmSwap);
    }
    fclose(f);
    unsigned long long utime, stime, start, minflt = 0, majflt = 0;
    ReadProcStat(pid, utime, stime, start, minflt, majflt);
    memset(counters, 0, cb);
    counters->cb = cb;
    counters->PageFaultCount = (DWORD)(minflt + majflt);
    counters->WorkingSetSize = (SIZE_T)vmRss * 1024;
    counters->PeakWorkingSetSize = (SIZE_T)vmHwm * 1024;
    counters->PagefileUsage = (SIZE_T)vmData * 1024 + (SIZE_T)vmSwap * 1024;
    counters->PeakPagefileUsage = (SIZE_T)vmPeak * 1024;
    if (cb >= sizeof(PROCESS_MEMORY_COUNTERS_EX))
        reinterpret_cast<PPROCESS_MEMORY_COUNTERS_EX>(counters)->PrivateUsage = (SIZE_T)vmData * 1024;
    return TRUE;
}

BOOL GetProcessAffinityMask(HANDLE process, PDWORD_PTR processMask, PDWORD_PTR systemMask)
{
    const pid_t pid = PidOf(process);
    cpu_set_t set;
    CPU_ZERO(&set);
    if (pid < 0 || sched_getaffinity(pid, sizeof(set), &set) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    DWORD_PTR pm = 0, sm = 0;
    const long online = sysconf(_SC_NPROCESSORS_ONLN);
    for (int i = 0; i < 64 && i < CPU_SETSIZE; ++i)
    {
        if (CPU_ISSET(i, &set))
            pm |= (DWORD_PTR)1 << i;
        if (i < online)
            sm |= (DWORD_PTR)1 << i;
    }
    if (processMask)
        *processMask = pm;
    if (systemMask)
        *systemMask = sm;
    return TRUE;
}

BOOL SetProcessAffinityMask(HANDLE process, DWORD_PTR mask)
{
    const pid_t pid = PidOf(process);
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int i = 0; i < 64 && i < CPU_SETSIZE; ++i)
        if (mask & ((DWORD_PTR)1 << i))
            CPU_SET(i, &set);
    if (pid < 0 || sched_setaffinity(pid, sizeof(set), &set) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

DWORD GetCurrentProcessorNumber()
{
    const int cpu = sched_getcpu();
    return cpu < 0 ? 0 : (DWORD)cpu;
}

DWORD GetPriorityClass(HANDLE process)
{
    errno = 0;
    const int nice = getpriority(PRIO_PROCESS, (id_t)PidOf(process));
    if (errno)
    {
        SetErrnoError();
        return 0;
    }
    if (nice >= 10) return IDLE_PRIORITY_CLASS;
    if (nice > 0) return BELOW_NORMAL_PRIORITY_CLASS;
    if (nice == 0) return NORMAL_PRIORITY_CLASS;
    if (nice > -10) return ABOVE_NORMAL_PRIORITY_CLASS;
    return nice > -15 ? HIGH_PRIORITY_CLASS : REALTIME_PRIORITY_CLASS;
}

BOOL SetPriorityClass(HANDLE process, DWORD cls)
{
    int nice = 0;
    switch (cls)
    {
    case IDLE_PRIORITY_CLASS: nice = 19; break;
    case BELOW_NORMAL_PRIORITY_CLASS: nice = 10; break;
    case NORMAL_PRIORITY_CLASS: nice = 0; break;
    case ABOVE_NORMAL_PRIORITY_CLASS: nice = -5; break;
    case HIGH_PRIORITY_CLASS: nice = -10; break;
    case REALTIME_PRIORITY_CLASS: nice = -15; break;
    default: SetError(kErrorInvalidParameter); return FALSE;
    }
    if (setpriority(PRIO_PROCESS, (id_t)PidOf(process), nice) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

HANDLE CreateToolhelp32Snapshot(DWORD flags, DWORD pid)
{
    if (!(flags & TH32CS_SNAPTHREAD))
    {
        SetError(w32::kErrorNotSupported); // only thread snapshots exist here
        return INVALID_HANDLE_VALUE;
    }
    const pid_t target = pid ? (pid_t)pid : getpid();
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/task", (int)target);
    DIR *d = opendir(path);
    if (!d)
    {
        SetErrnoError();
        return INVALID_HANDLE_VALUE;
    }
    auto *snap = new Snapshot();
    snap->pid = target;
    while (dirent *e = readdir(d))
        if (e->d_name[0] != '.')
            snap->threads.push_back((DWORD)strtoul(e->d_name, nullptr, 10));
    closedir(d);
    return Publish(snap);
}

static BOOL FillThreadEntry(Snapshot *snap, LPTHREADENTRY32 te)
{
    if (snap->next >= snap->threads.size())
    {
        SetError(18); // ERROR_NO_MORE_FILES
        return FALSE;
    }
    const DWORD size = te->dwSize;
    memset(te, 0, sizeof(*te));
    te->dwSize = size;
    te->th32ThreadID = snap->threads[snap->next++];
    te->th32OwnerProcessID = (DWORD)snap->pid;
    te->tpBasePri = 8;
    return TRUE;
}

BOOL Thread32First(HANDLE snapshot, LPTHREADENTRY32 te)
{
    Ref ref(snapshot, Kind::Snapshot);
    if (!ref.object || !te || te->dwSize < sizeof(THREADENTRY32))
    {
        if (ref.object)
            SetError(24); // ERROR_BAD_LENGTH
        return FALSE;
    }
    auto *snap = static_cast<Snapshot *>(ref.object);
    snap->next = 0;
    return FillThreadEntry(snap, te);
}

BOOL Thread32Next(HANDLE snapshot, LPTHREADENTRY32 te)
{
    Ref ref(snapshot, Kind::Snapshot);
    if (!ref.object || !te || te->dwSize < sizeof(THREADENTRY32))
        return FALSE;
    return FillThreadEntry(static_cast<Snapshot *>(ref.object), te);
}

void GetSystemInfo(LPSYSTEM_INFO info)
{
    memset(info, 0, sizeof(*info));
    const long cpus = sysconf(_SC_NPROCESSORS_ONLN);
#if defined(__aarch64__)
    info->wProcessorArchitecture = 12; // PROCESSOR_ARCHITECTURE_ARM64
    info->dwProcessorType = 0;
#else
    info->wProcessorArchitecture = 9;  // PROCESSOR_ARCHITECTURE_AMD64
    info->dwProcessorType = 8664;
#endif
    info->dwPageSize = (DWORD)sysconf(_SC_PAGESIZE);
    info->lpMinimumApplicationAddress = (LPVOID)0x10000;
    info->lpMaximumApplicationAddress = (LPVOID)0x00007FFFFFFEFFFFull;
    info->dwNumberOfProcessors = (DWORD)(cpus > 0 ? cpus : 1);
    info->dwActiveProcessorMask = info->dwNumberOfProcessors >= 64 ? ~(DWORD_PTR)0 : (((DWORD_PTR)1 << info->dwNumberOfProcessors) - 1);
    info->dwAllocationGranularity = 65536;
    FILE *f = fopen("/proc/cpuinfo", "r");
    unsigned family = 0, model = 0, stepping = 0;
    char line[256];
    while (f && fgets(line, sizeof(line), f))
    {
        sscanf(line, "cpu family : %u", &family);
        sscanf(line, "model : %u", &model);
        sscanf(line, "stepping : %u", &stepping);
        if (family && model && stepping)
            break;
    }
    if (f)
        fclose(f);
    info->wProcessorLevel = (WORD)family;
    info->wProcessorRevision = (WORD)((model << 8) | stepping);
}

static void ReadMemInfo(unsigned long long &totalKb, unsigned long long &availKb, unsigned long long &swapTotalKb,
                        unsigned long long &swapFreeKb)
{
    totalKb = availKb = swapTotalKb = swapFreeKb = 0;
    FILE *f = fopen("/proc/meminfo", "r");
    char line[256];
    while (f && fgets(line, sizeof(line), f))
    {
        sscanf(line, "MemTotal: %llu", &totalKb);
        sscanf(line, "MemAvailable: %llu", &availKb);
        sscanf(line, "SwapTotal: %llu", &swapTotalKb);
        sscanf(line, "SwapFree: %llu", &swapFreeKb);
    }
    if (f)
        fclose(f);
}

BOOL GlobalMemoryStatusEx(LPMEMORYSTATUSEX status)
{
    if (!status || status->dwLength < sizeof(MEMORYSTATUSEX))
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    unsigned long long total, avail, swapTotal, swapFree;
    ReadMemInfo(total, avail, swapTotal, swapFree);
    status->ullTotalPhys = total * 1024;
    status->ullAvailPhys = avail * 1024;
    status->ullTotalPageFile = (total + swapTotal) * 1024;
    status->ullAvailPageFile = (avail + swapFree) * 1024;
    status->ullTotalVirtual = 0x00007FFFFFFE0000ull;
    status->ullAvailVirtual = status->ullTotalVirtual;
    status->ullAvailExtendedVirtual = 0;
    status->dwMemoryLoad = total ? (DWORD)(100 - (avail * 100) / total) : 0;
    return TRUE;
}

void GlobalMemoryStatus(LPMEMORYSTATUS status)
{
    MEMORYSTATUSEX ex{};
    ex.dwLength = sizeof(ex);
    GlobalMemoryStatusEx(&ex);
    const auto clamp = [](ULONGLONG v) { return (SIZE_T)v; }; // SIZE_T is 64 bits here, so nothing saturates
    status->dwLength = sizeof(*status);
    status->dwMemoryLoad = ex.dwMemoryLoad;
    status->dwTotalPhys = clamp(ex.ullTotalPhys);
    status->dwAvailPhys = clamp(ex.ullAvailPhys);
    status->dwTotalPageFile = clamp(ex.ullTotalPageFile);
    status->dwAvailPageFile = clamp(ex.ullAvailPageFile);
    status->dwTotalVirtual = clamp(ex.ullTotalVirtual);
    status->dwAvailVirtual = clamp(ex.ullAvailVirtual);
}

BOOL GetVersionExA(LPOSVERSIONINFOA info)
{
    if (!info || info->dwOSVersionInfoSize < sizeof(OSVERSIONINFOA))
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    // Not Windows: the engine only branches on "NT 6.0 or later". Report the Windows 10 family so those checks pass.
    info->dwMajorVersion = 10;
    info->dwMinorVersion = 0;
    info->dwBuildNumber = 19045;
    info->dwPlatformId = 2; // VER_PLATFORM_WIN32_NT
    info->szCSDVersion[0] = 0;
    return TRUE;
}

// ---- debugging and exceptions -------------------------------------------------------------------------------------
static bool DebuggerAttached()
{
    FILE *f = fopen("/proc/self/status", "r");
    char line[256];
    int tracer = 0;
    while (f && fgets(line, sizeof(line), f))
        if (sscanf(line, "TracerPid: %d", &tracer) == 1)
            break;
    if (f)
        fclose(f);
    return tracer != 0;
}

BOOL IsDebuggerPresent()
{
    static std::atomic<uint64_t> lastCheck{0};
    static std::atomic<bool> cached{false};
    const uint64_t now = MonotonicNs();
    const uint64_t last = lastCheck.load();
    if (last == 0 || now - last > 250000000ull)
    {
        cached.store(DebuggerAttached());
        lastCheck.store(now);
    }
    return cached.load();
}

void OutputDebugStringA(LPCSTR s)
{
    if (s && IsDebuggerPresent()) // like Windows, the text only goes somewhere when a debugger is listening
    {
        const size_t n = strlen(s);
        if (write(STDERR_FILENO, s, n) < 0)
            return;
    }
}

void DebugBreak() { __debugbreak(); }

static LPTOP_LEVEL_EXCEPTION_FILTER g_unhandledFilter = nullptr;

static void CrashSignalHandler(int sig, siginfo_t *info, void *)
{
    EXCEPTION_RECORD record{};
    switch (sig)
    {
    case SIGSEGV: case SIGBUS: record.ExceptionCode = EXCEPTION_ACCESS_VIOLATION; break;
    case SIGFPE: record.ExceptionCode = EXCEPTION_INT_DIVIDE_BY_ZERO; break;
    case SIGILL: record.ExceptionCode = EXCEPTION_ILLEGAL_INSTRUCTION; break;
    default: record.ExceptionCode = EXCEPTION_BREAKPOINT; break;
    }
    record.ExceptionAddress = info->si_addr;
    CONTEXT context{};
    EXCEPTION_POINTERS pointers{&record, &context};
    LPTOP_LEVEL_EXCEPTION_FILTER filter = g_unhandledFilter;
    LONG verdict = filter ? filter(&pointers) : EXCEPTION_EXECUTE_HANDLER;
    if (verdict == EXCEPTION_CONTINUE_EXECUTION)
        return;
    signal(sig, SIG_DFL);
    raise(sig);
}

LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
    static std::once_flag once;
    std::call_once(once, [] {
        static char altStack[1 << 16];
        stack_t ss{};
        ss.ss_sp = altStack;
        ss.ss_size = sizeof(altStack);
        sigaltstack(&ss, nullptr);
        struct sigaction sa = {};
        sa.sa_sigaction = CrashSignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL})
            sigaction(sig, &sa, nullptr);
    });
    return __atomic_exchange_n(&g_unhandledFilter, filter, __ATOMIC_SEQ_CST);
}

void RaiseException(DWORD code, DWORD flags, DWORD nargs, const ULONG_PTR *args)
{
    // MSVC's "name this thread" convention: code 0x406D1388, args = {0x1000, name, thread id, flags}.
    if (code == 0x406D1388u && nargs >= 2 && args && args[0] == 0x1000)
    {
        const char *name = reinterpret_cast<const char *>(args[1]);
        if (name)
            Sys_PlatSetCurrentThreadName(name);
        return;
    }
    EXCEPTION_RECORD record{};
    record.ExceptionCode = code;
    record.ExceptionFlags = flags;
    record.NumberParameters = !args ? 0 : (nargs > 15 ? 15 : nargs);
    for (DWORD i = 0; i < record.NumberParameters; ++i)
        record.ExceptionInformation[i] = args[i];
    CONTEXT context{};
    EXCEPTION_POINTERS pointers{&record, &context};
    LPTOP_LEVEL_EXCEPTION_FILTER filter = g_unhandledFilter;
    if (filter && filter(&pointers) == EXCEPTION_CONTINUE_EXECUTION && !(flags & 1u)) // 1 = non-continuable
        return;
    fprintf(stderr, "unhandled exception 0x%08X\n", code);
    fflush(stderr);
    abort();
}

UINT SetErrorMode(UINT) { return 0; } // no error-mode dialogs exist to suppress
