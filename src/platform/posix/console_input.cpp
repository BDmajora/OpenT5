#include "console_input.h"

#include <poll.h>
#include <string.h>
#include <unistd.h>

char *PosixConsole_ReadLine(int fd)
{
    static char line[512];
    static char returned[512];
    static size_t length;

    // Poll before every read. stdin is normally blocking, and the main loop calls this every frame; setting
    // O_NONBLOCK instead would also change the terminal of the shell that started the game.
    pollfd ready{fd, POLLIN, 0};
    char c;
    while ( poll(&ready, 1, 0) > 0 && read(fd, &c, 1) == 1 )
    {
        if ( c == '\n' || c == '\r' )
        {
            if ( !length )
                continue;
            line[length] = 0;
            memcpy(returned, line, length + 1);
            length = 0;
            return returned;
        }
        if ( length < sizeof(line) - 1 )
            line[length++] = c;
    }
    return nullptr;
}
