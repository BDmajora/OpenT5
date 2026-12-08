#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <sys/types.h>

namespace media
{
class Process
{
public:
    using Clock = std::chrono::steady_clock;

    Process() = default;
    ~Process();
    Process(const Process &) = delete;
    Process &operator=(const Process &) = delete;

    // The command receives a readable file on stdin and writes decoded bytes on stdout.
    bool Start(std::span<const char *const> command, int input);
    ssize_t Read(std::span<uint8_t> destination, Clock::time_point deadline);
    bool Finish(Clock::time_point deadline);

private:
    pid_t child_ = -1;
    int output_ = -1;
};
}
