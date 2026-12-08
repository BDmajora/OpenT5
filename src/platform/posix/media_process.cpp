#include "media_process.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

extern char **environ;

namespace media
{
Process::~Process()
{
    if (output_ != -1)
        close(output_);
    if (child_ != -1)
    {
        kill(child_, SIGKILL);
        while (waitpid(child_, nullptr, 0) == -1 && errno == EINTR)
        {
        }
    }
}

bool Process::Start(std::span<const char *const> command, int input)
{
    if (command.empty() || child_ != -1 || output_ != -1 || input < 0)
        return false;
    std::vector<char *> argv;
    argv.reserve(command.size() + 1);
    for (const char *argument : command)
        argv.push_back(const_cast<char *>(argument));
    argv.push_back(nullptr);

    int pipeFds[2];
    if (pipe2(pipeFds, O_CLOEXEC) == -1)
        return false;

    // Both ends must stay distinct from standard IO, including launches with a closed console.
    const int writeEnd = fcntl(pipeFds[1], F_DUPFD_CLOEXEC, 3);
    close(pipeFds[1]);
    if (writeEnd == -1)
    {
        close(pipeFds[0]);
        return false;
    }

    posix_spawn_file_actions_t actions;
    int result = posix_spawn_file_actions_init(&actions);
    if (result == 0)
    {
        result = posix_spawn_file_actions_adddup2(&actions, input, STDIN_FILENO);
        if (result == 0)
            result = posix_spawn_file_actions_adddup2(&actions, writeEnd, STDOUT_FILENO);
#ifdef __GLIBC_PREREQ
#if __GLIBC_PREREQ(2, 34)
        if (result == 0)
            result = posix_spawn_file_actions_addclosefrom_np(&actions, 3);
#endif
#endif
        if (result == 0)
            result = posix_spawnp(&child_, argv[0], &actions, nullptr, argv.data(), environ);
        posix_spawn_file_actions_destroy(&actions);
    }
    close(writeEnd);
    if (result != 0)
    {
        child_ = -1;
        close(pipeFds[0]);
        errno = result;
        return false;
    }
    output_ = pipeFds[0];
    return true;
}

ssize_t Process::Read(std::span<uint8_t> destination, Clock::time_point deadline)
{
    if (output_ == -1 || destination.empty())
        return -1;
    for (;;)
    {
        const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (left <= 0)
            return -1;
        pollfd descriptor{output_, POLLIN, 0};
        const int ready = poll(&descriptor, 1, static_cast<int>(std::min<int64_t>(left, INT_MAX)));
        if (ready == -1 && errno == EINTR)
            continue;
        if (ready <= 0)
            return -1;
        const auto count = read(output_, destination.data(), destination.size());
        if (count != -1 || errno != EINTR)
            return count;
    }
}

bool Process::Finish(Clock::time_point deadline)
{
    if (child_ == -1)
        return false;
    for (;;)
    {
        int status = 0;
        const pid_t result = waitpid(child_, &status, WNOHANG);
        if (result == child_)
        {
            child_ = -1;
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }
        if (result == -1 && errno != EINTR)
        {
            if (errno == ECHILD)
                child_ = -1;
            return false;
        }
        if (Clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
}
