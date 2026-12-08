#include <qcommon/threads.h>
#include <qcommon/common.h>

#include <cstdio>
#include <cstdlib>

extern DWORD_PTR s_affinityMaskForProcess;
extern DWORD_PTR s_affinityMaskForCpu[];

namespace
{
DWORD_PTR allowed;
bool queryFailed;
bool createFailed = true;
unsigned attempts;
int initialized = -1;
unsigned ran;
LPTHREAD_START_ROUTINE launch;
LPVOID argument;

constexpr DWORD_PTR Cpu(unsigned number) { return DWORD_PTR{1} << number; }

void Check(bool valid, const char *message)
{
    if (!valid)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}
}

HANDLE GetCurrentProcess() { return nullptr; }
DWORD GetCurrentThreadId() { return 99; }
DWORD GetLastError() { return 8; }
void Sys_PlatSetCurrentThreadName(const char *) {}
void Com_InitThreadData(int context) { initialized = context; }
void Com_Printf(int, const char *, ...) {}

HANDLE CreateThread(LPSECURITY_ATTRIBUTES, SIZE_T, LPTHREAD_START_ROUTINE entry, LPVOID context, DWORD flags, LPDWORD id)
{
    ++attempts;
    Check(flags == CREATE_SUSPENDED, "configure the worker before resuming it");
    if (createFailed)
        return nullptr;
    launch = entry;
    argument = context;
    *id = 101;
    return &attempts;
}

BOOL GetProcessAffinityMask(HANDLE, PDWORD_PTR process, PDWORD_PTR system)
{
    if (queryFailed)
        return FALSE;
    *process = allowed;
    *system = allowed;
    return TRUE;
}

int main()
{
    allowed = Cpu(36) | Cpu(41);
    Win_InitThreads();
    Check(Sys_GetCpuCount() == 2 && s_affinityMaskForProcess == allowed, "preserve a mask with only high CPU bits");
    Check(s_affinityMaskForCpu[0] == Cpu(36) && s_affinityMaskForCpu[1] == Cpu(41), "assign the two enabled CPUs");

    allowed = Cpu(4) | Cpu(11) | Cpu(39) | Cpu(63);
    Win_InitThreads();
    Check(Sys_GetCpuCount() == 4 && s_affinityMaskForCpu[0] == Cpu(4) && s_affinityMaskForCpu[1] == Cpu(63) &&
          s_affinityMaskForCpu[2] == Cpu(11) && s_affinityMaskForCpu[3] == Cpu(39), "keep the four-core lane placement on a sparse mask");

    allowed = Cpu(1) | Cpu(5) | Cpu(9) | Cpu(22) | Cpu(31) | Cpu(37) | Cpu(40) | Cpu(53) | Cpu(60);
    Win_InitThreads();
    Check(Sys_GetCpuCount() == 8 && s_affinityMaskForCpu[0] == allowed && s_affinityMaskForCpu[3] == allowed,
          "limit worker concurrency and keep the original restriction on larger CPU sets");

    queryFailed = true;
    Win_InitThreads();
    Check(Sys_GetCpuCount() == 1 && s_affinityMaskForProcess == 0, "use the single-CPU path on query failure");

    Check(Sys_ThreadMain(reinterpret_cast<void *>(Cpu(36))) != 0, "reject a thread context outside the array before narrowing");
    const auto worker = +[](unsigned int context) { ran = context; };
    Sys_CreateThread(worker, THREAD_CONTEXT_COUNT);
    Check(attempts == 0, "reject invalid thread creation before accessing the context array");
    Sys_CreateThread(worker, THREAD_CONTEXT_STREAM);
    createFailed = false;
    Sys_CreateThread(worker, THREAD_CONTEXT_STREAM);
    Check(attempts == 2 && launch && launch(argument) == 0 && initialized == THREAD_CONTEXT_STREAM && ran == THREAD_CONTEXT_STREAM,
          "a failed thread creation can be retried with the same context");
    std::puts("PASS: native-width thread affinity and thread creation recovery");
}
