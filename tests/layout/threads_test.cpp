// Tests for engine thread contexts, spawned threads, per thread values and the event handshakes between threads.
#include <qcommon/threads.h>
#include <win32/win_common.h>
#include <universal/q_shared.h>
#include <universal/dvar.h>
#include <Windows.h>
#include <tl/jobqueue/jobqueue_all.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstddef>
#include <cstring>
#include <thread>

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
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                            \
    } while (0)

extern DWORD threadId[15];
extern void *threadHandle[15];
extern void (*threadFunc[15])(unsigned int);
extern unsigned int s_cpuCount;
extern void *renderCompletedEvent;
extern void *backendEvent[2];
extern void *d3dDeviceOKEvent;
extern int g_databaseStopServer;
extern unsigned int g_networkOverrideThread;
extern void *serverNetworkCompletedEvent;
extern void *databaseCompletedEvent;
extern void *wakeServerEvent;
extern void *serverCompletedEvent;

// Thread context passed to Com_InitThreadData last.
static std::atomic<int> g_initContext{ -1 };
// Value the assertion handler returns.
static bool g_assertResult = true;
// Number of assertion handler calls.
static std::atomic<int> g_asserts;
// Number of debug traps raised after refused assertions.
static volatile sig_atomic_t g_traps;
// Number of emergency socket frames.
static std::atomic<int> g_socketFrames;
// Number of resource updates.
static std::atomic<int> g_resourceUpdates;
// Per thread value slots for the stub thread data.
static void *g_values[15][5];
// Whether the stub dedicated dvar reports a dedicated server.
static bool g_dedicated;
// Critical section that guards the network override.
static CRITICAL_SECTION g_section;

// Records the context and stores a marker in the first value slot.
void Com_InitThreadData(int context)
{
    g_initContext = context;
    Sys_SetValue(0, &g_values[context][0]);
}

// Ignores the print.
void Com_Printf(int, const char *, ...)
{
}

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

// Counts emergency frames.
void SocketRouter_EmergencyFrame()
{
    ++g_socketFrames;
}

// Does nothing.
void R_Cinematic_ForceRelinquishIO()
{
}

// Counts resource updates.
void RB_Resource_Update(int)
{
    ++g_resourceUpdates;
}

// Enters the shared critical section.
void Sys_EnterCriticalSection(CriticalSection)
{
    EnterCriticalSection(&g_section);
}

// Leaves the shared critical section.
void Sys_LeaveCriticalSection(CriticalSection)
{
    LeaveCriticalSection(&g_section);
}

// Whether the zone profiler records.
bool g_bo1ProfOn;
// Thread the zone profiler treats as main.
unsigned long g_bo1ProfMainThread;

// Ignores profiler zone registration.
void BO1_ProfRegister(BO1ProfZone *)
{
}

// Job queue workers the worker context copies thread ids from.
jqWorker *jqWorkers;

// Dedicated server dvar.
static dvar_s s_dedicated;
const dvar_t *dedicated = &s_dedicated;

// Context each spawned thread observed.
static std::atomic<int> g_seen[15];
// Whether each spawned thread saw itself as the expected kind.
static std::atomic<bool> g_kind[15];

// Records what the backend thread sees and completes the render handshake.
static void BackendMain(unsigned int context)
{
    g_seen[context] = Sys_GetThreadContext();
    g_kind[context] = Sys_IsRenderThread() && !Sys_IsMainThread() && !std::strcmp(Sys_GetCurrentThreadName(), "Backend");
    Sys_WaitBackendEvent(5000);
    void *data = Sys_RendererSleep();
    g_kind[context] = g_kind[context] && data == reinterpret_cast<void *>(0x1234);
    Sys_RenderCompleted();
}

// Records what the server thread sees and finishes one server frame.
static void ServerMain(unsigned int context)
{
    g_seen[context] = Sys_GetThreadContext();
    g_kind[context] = Sys_IsServerThread();
    Sys_WaitAllowServerNetworkLoop();
    Sys_ResetServerNetworkCompletedEvent();
    Sys_SetServerNetworkCompletedEvent();
    Sys_ServerCompleted();
}

// Records what the database thread sees and completes both database stages.
static void DatabaseMain(unsigned int context)
{
    g_seen[context] = Sys_GetThreadContext();
    g_kind[context] = Sys_IsDatabaseThread();
    Sys_WaitStartDatabase();
    Sys_DatabaseCompleted();
    Sys_DatabaseCompleted2();
}

// Records what the stream thread sees and sleeps once.
static void StreamMain(unsigned int context)
{
    g_seen[context] = Sys_GetThreadContext();
    g_kind[context] = Sys_IsStreamThread();
    Sys_StreamSleep();
}

// Records what the occlusion thread sees and signals once.
static void OcclusionMain(unsigned int context)
{
    g_seen[context] = Sys_GetThreadContext();
    g_kind[context] = true;
    Sys_SetOcclusion();
}

// Checks the main thread setup, worker counts and per thread values.
static void TestMainThread()
{
    InitializeCriticalSection(&g_section);
    Sys_InitMainThread();
    CHECK(Sys_IsMainThread() && !Sys_IsRenderThread() && !Sys_IsServerThread() && !Sys_IsDatabaseThread());
    CHECK(Sys_GetThreadContext() == 0 && !std::strcmp(Sys_GetCurrentThreadName(), "Main") && g_initContext == 0);
    CHECK(Sys_GetValue(0) == &g_values[0][0] && Sys_GetCurrentThreadId() == Sys_GetCurrentThreadId());
    Sys_SetValue(3, &g_values[0][3]);
    CHECK(Sys_GetValue(3) == &g_values[0][3]);
    const unsigned int cpus = Sys_GetCpuCount();
    CHECK(cpus >= 1 && cpus <= 8);
    for (unsigned int count : { 1u, 2u, 4u, 5u, 8u, 10u, 11u, 16u })
    {
        s_cpuCount = count;
        const unsigned int workers = Sys_GetDefaultWorkerThreadsCount();
        CHECK(workers == (count <= 4 ? 2u : count > 10 ? 8u : count - 2));
    }
    s_cpuCount = cpus;
    Sys_InitThread(-1);
    Sys_InitThread(15);
    CHECK(g_initContext == 0);
}

// Checks spawning every engine thread and the handshakes each one uses.
static void TestSpawnedThreads()
{
    CHECK(Sys_SpawnRenderThread(BackendMain) == 1);
    Sys_WakeRenderer(reinterpret_cast<void *>(0x1234));
    CHECK(Sys_WaitForSingleObjectTimeout(&renderCompletedEvent, 5000));
    CHECK(!Sys_RendererReady());
    Sys_NotifyRenderer();
    CHECK(Sys_WaitBackendEvent(0));

    CHECK(Sys_SpawnServerThread(ServerMain) == 1);
    CHECK(Sys_WaitServer(5000));
    Sys_WaitServerNetworkCompleted();
    Sys_InitServerEvents();
    CHECK(g_networkOverrideThread == 0);
    Sys_WakeServer();
    Sys_SleepServer();
    Sys_ResetServerAllowNetworkEvent();
    Sys_SetServerAllowNetworkEvent();

    Sys_ServerCompleted();
    CHECK(Sys_SpawnDatabaseThread(DatabaseMain) == 1);
    Sys_WakeDatabase();
    Sys_WakeDatabase2();
    Sys_NotifyDatabase();
    Sys_SyncDatabase();
    CHECK(Sys_IsDatabaseReady());
    for (int i = 0; i < 500 && !Sys_IsDatabaseReady2(); ++i)
        Sleep(10);
    CHECK(Sys_IsDatabaseReady2() && g_databaseStopServer == 0);

    CHECK(Sys_SpawnStreamThread(StreamMain) == 1);
    Sys_SetSndInitializedEvent();
    Sys_WakeStream();
    Sys_SpawnOcclusion(OcclusionMain);
    Sys_WaitForOcclusion();

    for (int context : { 1, 10, 13, 14, 11 })
    {
        if (threadHandle[context])
            WaitForSingleObject(threadHandle[context], 5000);
        CHECK(g_seen[context] == context && g_kind[context]);
    }
    Sys_SpawnOcclusion(OcclusionMain);
    CHECK(threadFunc[1] == BackendMain);
    void (*nothing)(unsigned int) = nullptr;
    Sys_CreateThread(nothing, 5);
    Sys_CreateThread(BackendMain, 1);
    Sys_CreateThread(BackendMain, 15);
    CHECK(threadFunc[5] == nullptr && threadFunc[1] == BackendMain);
    CHECK(Sys_ThreadMain(reinterpret_cast<void *>(uintptr_t{ 15 })) == 1 && Sys_ThreadMain(reinterpret_cast<void *>(uintptr_t{ 6 })) == 1);
}

// Checks the event wrappers that the renderer, effects and window code use.
static void TestEvents()
{
    Sys_ClearD3DDeviceOKEvent();
    CHECK(!Sys_QueryD3DDeviceOKEvent());
    Sys_SetD3DDeviceOKEvent();
    CHECK(Sys_QueryD3DDeviceOKEvent());
    Sys_WaitD3DDeviceOKEvent();
    Sys_ClearResourcesFlushedEvent();
    Sys_SetResourcesFlushedEvent();
    Sys_WaitResourcesFlushedEvent();
    Sys_ClearResourcesQueuedEvent();
    Sys_SetResourcesQueuedEvent();
    Sys_WaitResourcesQueuedEvent(0);
    Sys_SetD3DDeviceStartEvent();
    Sys_ClearD3DDeviceStartEvent();
    Sys_ClearRGRegisteredEvent();
    CHECK(!Sys_QueryRGRegisteredEvent());
    Sys_SetRGRegisteredEvent();
    Sys_WaitRGRegisteredEvent();
    CHECK(Sys_QueryRGRegisteredEvent() && !Sys_QueryRenderEvent());
    Sys_ClearD3DShutdownEvent();
    CHECK(!Sys_QueryD3DShutdownEvent());
    Sys_SetD3DShutdownEvent();
    CHECK(Sys_QueryD3DShutdownEvent());
    CHECK(!Sys_QueryWin32QuitEvent());
    Sys_SetWin32QuitEvent();
    CHECK(Sys_QueryWin32QuitEvent());
    Sys_ResetUpdateSpotLightEffectEvent();
    Sys_SetUpdateSpotLightEffectEvent();
    Sys_ResetUpdateNonDependentEffectsEvent();
    Sys_SetUpdateNonDependentEffectsEvent();
    Sys_WaitUpdateNonDependentEffectsCompleted();
    Sys_StopRenderer();
    Sys_StartRenderer();
    Sys_FrontEndSleep();
    Sys_InitDemoStreamingEvent();
    Sys_SetDemoStreamingEvent();
    Sys_WaitForDemoStreamingEvent();
    Sys_SetEvent(&renderCompletedEvent);
    CHECK(Sys_WaitRenderer() == 0);
    g_dedicated = true;
    s_dedicated.current.integer = 1;
    CHECK(Sys_WaitRenderer() == 0);
    s_dedicated.current.integer = 0;

    Sys_SuspendDiscReads(THREAD_OWNER_DATABASE);
    CHECK(Sys_HaveSuspendedDiscReads(THREAD_OWNER_DATABASE) && !Sys_HaveSuspendedDiscReads(THREAD_OWNER_NONE));
    Sys_ResumeDiscReads(THREAD_OWNER_DATABASE);
    Sys_WaitDiscReads();
    CHECK(Sys_HaveSuspendedDiscReads(THREAD_OWNER_NONE));

    Win_LockThreadAffinity();
    Win_LockThreadAffinity();
    Win_UnlockThreadAffinity();
    Win_UnlockThreadAffinity();
    const unsigned int cpus = s_cpuCount;
    for (unsigned int count : { 1u, 2u, 3u, 4u })
    {
        s_cpuCount = count;
        Win_LockThreadAffinity();
        Win_UnlockThreadAffinity();
    }
    s_cpuCount = cpus;
}

// Ends at once.
static void QuickMain(unsigned int)
{
}

// Spawns context again with function after clearing its slot and waits for it to finish.
static bool Respawn(char (*spawn)(void (*)(unsigned int)), int context, unsigned int cpus)
{
    s_cpuCount = cpus;
    threadFunc[context] = nullptr;
    threadHandle[context] = nullptr;
    const char started = spawn(QuickMain);
    if (threadHandle[context])
        WaitForSingleObject(threadHandle[context], 5000);
    return started == 1;
}

// Checks cpu count placement, failed thread creation, waits that must loop and the remaining helpers.
static void TestBranches()
{
    const unsigned int cpus = s_cpuCount;
    for (unsigned int count : { 1u, 2u, 3u, 4u })
    {
        CHECK(Respawn(Sys_SpawnRenderThread, 1, count));
        CHECK(Respawn(Sys_SpawnDatabaseThread, 13, count));
        CHECK(Respawn(Sys_SpawnStreamThread, 14, count));
        CHECK(Respawn(Sys_SpawnServerThread, 10, count));
        threadFunc[11] = nullptr;
        threadHandle[11] = nullptr;
        Sys_SpawnOcclusion(QuickMain);
        WaitForSingleObject(threadHandle[11], 5000);
    }
    s_cpuCount = cpus;
    for (int context : { 1, 10, 13, 14 })
    {
        threadHandle[context] = nullptr;
        threadFunc[context] = QuickMain;
    }
    CHECK(Sys_SpawnRenderThread(QuickMain) == 0 && Sys_SpawnServerThread(QuickMain) == 0);
    CHECK(Sys_SpawnDatabaseThread(QuickMain) == 0 && Sys_SpawnStreamThread(QuickMain) == 0);

    ResetEvent(serverNetworkCompletedEvent);
    g_networkOverrideThread = 12345;
    std::thread releaser([] {
        Sleep(30);
        EnterCriticalSection(&g_section);
        g_networkOverrideThread = 0;
        LeaveCriticalSection(&g_section);
        SetEvent(serverNetworkCompletedEvent);
    });
    Sys_InitServerEvents();
    releaser.join();
    CHECK(g_networkOverrideThread == 0);

    Sys_WakeServer();
    g_databaseStopServer = 0;
    CHECK(Sys_WaitStartServer(0));
    g_databaseStopServer = 1;
    Sys_WakeServer();
    CHECK(!Sys_WaitStartServer(0));
    g_databaseStopServer = 0;
    ResetEvent(wakeServerEvent);
    CHECK(!Sys_WaitStartServer(0));

    ResetEvent(databaseCompletedEvent);
    const DWORD saved = threadId[1];
    threadId[1] = Sys_GetCurrentThreadId();
    const int updates = g_resourceUpdates;
    std::thread finisher([] {
        Sleep(30);
        SetEvent(databaseCompletedEvent);
    });
    Sys_SyncDatabase();
    finisher.join();
    threadId[1] = saved;
    CHECK(g_resourceUpdates > updates);

    Sys_InitWorkerThreadContext();
    alignas(jqWorker) static unsigned char workers[3 * sizeof(jqWorker)] = {};
    const LONG64 ids[2] = { 77, 88 };
    std::memcpy(workers + sizeof(jqWorker) + offsetof(jqWorker, ThreadId), &ids[0], sizeof(LONG64));
    std::memcpy(workers + 2 * sizeof(jqWorker) + offsetof(jqWorker, ThreadId), &ids[1], sizeof(LONG64));
    jqWorkers = reinterpret_cast<jqWorker *>(workers);
    Sys_InitWorkerThreadContext();
    CHECK(threadId[2] == 77 && threadId[3] == 88);
    jqWorkers = nullptr;

    void *savedHandles[15];
    DWORD savedIds[15];
    std::memcpy(savedHandles, threadHandle, sizeof(savedHandles));
    std::memcpy(savedIds, threadId, sizeof(savedIds));
    threadHandle[2] = threadHandle[0];
    threadHandle[3] = threadHandle[0];
    for (unsigned int count : { 3u, 4u })
    {
        s_cpuCount = count;
        Win_LockThreadAffinity();
        Win_UnlockThreadAffinity();
    }
    s_cpuCount = cpus;
    for (int i = 1; i < 15; ++i)
    {
        threadId[i] = 0;
        threadHandle[i] = nullptr;
    }
    static std::atomic<int> ticks{ 0 };
    static std::atomic<bool> stop{ false };
    DWORD victimId = 0;
    HANDLE victim = CreateThread(nullptr, 0, [](LPVOID) -> DWORD {
        while (!stop)
        {
            ++ticks;
            Sleep(1);
        }
        return 0;
    }, nullptr, 0, &victimId);
    Sleep(20);
    threadHandle[5] = victim;
    threadId[5] = victimId;
    Sys_SuspendOtherThreads();
    Sleep(20);
    const int frozen = ticks;
    Sleep(40);
    CHECK(ticks - frozen <= 1);
    ResumeThread(victim);
    Sleep(40);
    CHECK(ticks > frozen + 1);
    stop = true;
    WaitForSingleObject(victim, 5000);
    std::memcpy(threadHandle, savedHandles, sizeof(savedHandles));
    std::memcpy(threadId, savedIds, sizeof(savedIds));
    CHECK(Sys_IsMainThread() && Sys_ModOnPCore() == -1);
    Sys_ModApplyPCore(1);
    Sys_ModApplyPriority(1);
}

// Checks a thread the engine never registered and refused assertions.
static void TestUnregistered()
{
    std::signal(SIGTRAP, CountTrap);
    g_assertResult = false;
    std::thread stranger([] {
        CHECK(Sys_GetThreadContext() == 15 && !std::strcmp(Sys_GetCurrentThreadName(), "Unknown"));
        CHECK(!Sys_IsMainThread() && !Sys_IsRenderThread());
    });
    stranger.join();
    int traps = g_traps;
    Sys_SuspendDiscReads(THREAD_OWNER_NONE);
    Sys_ResumeDiscReads(THREAD_OWNER_NONE);
    Sys_ResumeDiscReads(THREAD_OWNER_DATABASE);
    CHECK(g_traps >= traps + 3);
    traps = g_traps;
    Sys_ResumeThread(15);
    Sys_ResumeThread(5);
    CHECK(g_traps == traps + 2);
    traps = g_traps;
    Sys_WaitForSingleObjectTimeout(&renderCompletedEvent, 0xFFFFFFFFu);
    void *never = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    CloseHandle(never);
    void *bad = nullptr;
    Sys_WaitForSingleObject(&bad);
    CHECK(g_traps >= traps + 2);
    void *saved = backendEvent[1];
    backendEvent[1] = nullptr;
    traps = g_traps;
    Sys_NotifyRenderer();
    CHECK(g_traps == traps + 1);
    backendEvent[1] = saved;
    g_networkOverrideThread = 1;
    traps = g_traps;
    Sys_ResetServerNetworkCompletedEvent();
    g_networkOverrideThread = 1;
    Sys_SetServerNetworkCompletedEvent();
    CHECK(g_traps == traps + 2);
    const unsigned int cpus = s_cpuCount;
    s_cpuCount = 0;
    traps = g_traps;
    Win_LockThreadAffinity();
    Win_UnlockThreadAffinity();
    CHECK(g_traps == traps + 2);
    s_cpuCount = cpus;
    traps = g_traps;
    Sys_WaitAllowServerNetworkLoop();
    std::thread waiter([] { Sys_WaitServerNetworkCompleted(); });
    waiter.join();
    CHECK(g_traps == traps + 2);
    std::thread other([] {
        CHECK(Sys_WaitRenderer() == 0);
    });
    other.join();
    g_assertResult = true;
    std::signal(SIGTRAP, SIG_DFL);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestMainThread();
    TestSpawnedThreads();
    TestEvents();
    TestBranches();
    TestUnregistered();
    if (g_failures)
    {
        std::fprintf(stderr, "threads_test: %d of %d checks failed\n", g_failures.load(), g_checks.load());
        return 1;
    }
    std::printf("PASS: engine threads and event handshakes (%d checks)\n", g_checks.load());
    return 0;
}
