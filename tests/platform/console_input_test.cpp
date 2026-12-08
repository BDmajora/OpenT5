// PosixConsole_ReadLine runs on the main thread every frame (and while loading), whatever stdin is. It used to read
// a blocking descriptor, which froze the game at startup when it was launched from a terminal or with a pipe.
#include <platform/posix/console_input.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

static void Send(int fd, const char *text)
{
    Check(write(fd, text, std::strlen(text)) == (ssize_t)std::strlen(text), "write to the pipe");
}

static bool Is(const char *line, const char *expected)
{
    return line && std::strcmp(line, expected) == 0;
}

int main()
{
    alarm(10); // a blocking read ends the test with SIGALRM instead of hanging the run

    int ends[2];
    Check(pipe(ends) == 0, "create a pipe");
    const int flags = fcntl(ends[0], F_GETFL, 0);

    Check(!PosixConsole_ReadLine(ends[0]), "an idle pipe yields no line and does not block");
    Send(ends[1], "map zom");
    Check(!PosixConsole_ReadLine(ends[0]), "a partial line is held back");
    Send(ends[1], "bie_theater\n");
    Check(Is(PosixConsole_ReadLine(ends[0]), "map zombie_theater"), "the completed line is returned whole");
    Send(ends[1], "\r\n\nstatus\r\nquit\n");
    Check(Is(PosixConsole_ReadLine(ends[0]), "status"), "empty lines are skipped");
    Check(Is(PosixConsole_ReadLine(ends[0]), "quit"), "one line per call");
    Check(!PosixConsole_ReadLine(ends[0]), "nothing left");
    Check(fcntl(ends[0], F_GETFL, 0) == flags, "the descriptor keeps its flags");

    char longLine[700];
    std::memset(longLine, 'a', sizeof(longLine));
    longLine[sizeof(longLine) - 2] = '\n';
    longLine[sizeof(longLine) - 1] = 0;
    Send(ends[1], longLine);
    const char *clipped = PosixConsole_ReadLine(ends[0]);
    Check(clipped && std::strlen(clipped) == 511, "an overlong line is clipped to the buffer");

    close(ends[1]);
    Check(!PosixConsole_ReadLine(ends[0]), "a closed writer ends the read");
    close(ends[0]);

    const int null = open("/dev/null", O_RDONLY);
    Check(null >= 0 && !PosixConsole_ReadLine(null), "/dev/null yields no line");
    close(null);

    std::printf("PASS: console input reads complete lines without blocking\n");
}
