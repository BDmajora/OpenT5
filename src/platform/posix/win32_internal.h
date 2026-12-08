// win32_internal.h - shared internals of the Win32 compatibility layer (win32_kernel.cpp, win32_file.cpp,
// win32_desktop.cpp). Not for engine code: engine code sees only win32_compat.h.
#pragma once
#include "win32_compat.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <new>
#include <mutex>
#include <string>
#include <unordered_set>
#include <vector>

namespace w32
{
// ---- last error ---------------------------------------------------------------------------------------------------
constexpr DWORD kErrorInvalidParameter = 87;
constexpr DWORD kErrorNotSupported = 50;
constexpr DWORD kErrorCallNotImplemented = 120;
constexpr DWORD kErrorModNotFound = 126;
constexpr DWORD kErrorProcNotFound = 127;
constexpr DWORD kErrorGenFailure = 31;

void SetError(DWORD error);
DWORD ErrnoToWin32(int err);
inline void SetErrnoError() { SetError(ErrnoToWin32(errno)); }

// ---- kernel objects -----------------------------------------------------------------------------------------------
// A HANDLE identifies a registry entry with its own reference to an object. An operation retains its object across
// a concurrent CloseHandle, and every handle is checked against the registry.
enum class Kind : uint8_t { Event, Mutex, Semaphore, Thread, Process, File, Find, Snapshot };

struct Object
{
    explicit Object(Kind k) : kind(k) {}
    virtual ~Object() = default;
    const Kind kind;
    std::atomic<int> refs{1};
};

HANDLE Publish(Object *object);          // registers the object and returns it as a HANDLE (takes the creator's reference)
Object *Acquire(HANDLE h);               // validated lookup that adds a reference; nullptr (and last error) if unknown
Object *AddRef(Object *object);          // another reference to an object the caller already holds (or knows is alive)
void Release(Object *object);
Object *AcquireKind(HANDLE h, Kind kind);

struct Ref
{
    explicit Ref(HANDLE h) : object(Acquire(h)) {}
    Ref(HANDLE h, Kind kind) : object(AcquireKind(h, kind)) {}
    ~Ref() { if (object) Release(object); }
    Ref(const Ref &) = delete;
    Ref &operator=(const Ref &) = delete;
    Object *object;
};

// Storage for an object that is constructed during start-up and never destroyed. Windows lets other threads keep running
// while a process exits (ExitProcess just ends them), and the engine's workers sit in waits on the objects below while
// Sys_Quit calls exit(). Running their destructors then is wrong on POSIX: glibc's pthread_cond_destroy blocks until
// every waiter has left, so exit() hangs, and a container destroyed under a running reader is a data race.
template <class T>
class Immortal
{
public:
    Immortal() { new (&storage.value) T(); }
    ~Immortal() {} // deliberately leaves `value` alone
    Immortal(const Immortal &) = delete;
    Immortal &operator=(const Immortal &) = delete;
    T &get() { return storage.value; }

private:
    union Storage
    {
        Storage() {}
        ~Storage() {}
        T value;
    } storage;
};

// All waitable state changes happen under this lock and are announced with the shared condition variable. Waits are
// short-lived and thread counts small, so one lock keeps WaitForMultipleObjects(waitAll) trivially atomic.
extern std::mutex g_syncLock;
extern std::condition_variable &g_syncCv; // never destroyed, see Immortal

bool IsPseudoProcess(HANDLE h);
bool IsPseudoThread(HANDLE h);
DWORD CurrentThreadId();

// ---- paths --------------------------------------------------------------------------------------------------------
// Converts a Windows-style path to the host's: backslashes become slashes, and a component that exists only with a
// different case (Windows file systems are case-insensitive, Linux ones are not) is replaced by the existing spelling.
// Components that do not exist yet (a file about to be created) are kept as written.
std::string HostPath(const char *path);

// ---- time ---------------------------------------------------------------------------------------------------------
uint64_t MonotonicNs();
uint64_t CpuCyclesFromNs(uint64_t ns);
FILETIME UnixToFileTime(int64_t seconds, long nanoseconds);

struct Thread;
Thread *CurrentThreadState();
} // namespace w32
