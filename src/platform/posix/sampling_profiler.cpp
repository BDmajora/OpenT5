// Diagnostics: a statistical CPU profiler that needs no privileges (perf is often unavailable to users).
// BO1_PROFILE=<file> turns it on: ITIMER_PROF delivers SIGPROF to whichever thread is using CPU every
// BO1_PROFILE_US microseconds (default 1000); the handler records that thread's id and return addresses. A helper
// thread rewrites <file> every 10 s with one line per sample: "<tid> <module offset> <module offset> ..." (offsets
// from the executable's load address; frames outside the executable are written as "x<absolute>").
// Symbolize offline: tools/profile_report.py <file> <executable>.
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <string>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <execinfo.h>
#include <link.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <thread>
#include <unistd.h>

namespace
{
constexpr int kDepth = 48;
constexpr size_t kMaxSamples = 1u << 20;

struct Sample
{
    int tid;
    int depth;
    void *frames[kDepth];
};

Sample *g_samples;
std::atomic<size_t> g_count{0};
uintptr_t g_base, g_end;

void OnProf(int, siginfo_t *, void *)
{
    const int saved = errno;
    const size_t index = g_count.fetch_add(1, std::memory_order_relaxed);
    if (index < kMaxSamples)
    {
        Sample &s = g_samples[index];
        s.tid = static_cast<int>(syscall(SYS_gettid));
        s.depth = backtrace(s.frames, kDepth);
    }
    errno = saved;
}

int FindExecutable(dl_phdr_info *info, size_t, void *)
{
    if (info->dlpi_name && info->dlpi_name[0])
        return 0; // the main program has an empty name
    g_base = info->dlpi_addr;
    for (int i = 0; i < info->dlpi_phnum; ++i)
        if (info->dlpi_phdr[i].p_type == PT_LOAD)
        {
            const uintptr_t end = info->dlpi_addr + info->dlpi_phdr[i].p_vaddr + info->dlpi_phdr[i].p_memsz;
            if (end > g_end)
                g_end = end;
        }
    return 1;
}

void Write(const char *path)
{
    const size_t count = std::min(g_count.load(), kMaxSamples);
    const std::string temporary = std::string(path) + ".tmp";
    FILE *file = fopen(temporary.c_str(), "w");
    if (!file)
        return;
    for (size_t i = 0; i < count; ++i)
    {
        const Sample &s = g_samples[i];
        if (s.depth <= 0)
            continue;
        fprintf(file, "%d", s.tid);
        // frames[0..1] are the handler and the signal trampoline
        for (int f = 2; f < s.depth; ++f)
        {
            const uintptr_t pc = reinterpret_cast<uintptr_t>(s.frames[f]);
            if (pc >= g_base && pc < g_end)
                fprintf(file, " %zx", static_cast<size_t>(pc - g_base));
            else
                fprintf(file, " x%zx", static_cast<size_t>(pc));
        }
        fputc('\n', file);
    }
    fclose(file);
    rename(temporary.c_str(), path);
}

struct Profiler
{
    Profiler()
    {
        const char *path = getenv("BO1_PROFILE");
        if (!path || !*path)
            return;
        g_samples = static_cast<Sample *>(calloc(kMaxSamples, sizeof(Sample)));
        if (!g_samples)
            return;
        dl_iterate_phdr(FindExecutable, nullptr);
        void *warm[4];
        backtrace(warm, 4); // loads libgcc's unwinder outside the signal handler
        struct sigaction action = {};
        action.sa_sigaction = OnProf;
        action.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&action.sa_mask);
        sigaction(SIGPROF, &action, nullptr);
        const char *us = getenv("BO1_PROFILE_US");
        const long interval = us ? std::max(100L, atol(us)) : 1000L;
        itimerval timer = {};
        timer.it_interval.tv_usec = interval;
        timer.it_value.tv_usec = interval;
        setitimer(ITIMER_PROF, &timer, nullptr);
        std::thread([path] {
            sigset_t block;
            sigemptyset(&block);
            sigaddset(&block, SIGPROF);
            pthread_sigmask(SIG_BLOCK, &block, nullptr);
            for (;;)
            {
                std::this_thread::sleep_for(std::chrono::seconds(10));
                Write(path);
            }
        }).detach();
        fprintf(stderr, "BO1_PROFILE: sampling every %ld us into %s\n", interval, path);
    }
};

Profiler g_profiler;
} // namespace
