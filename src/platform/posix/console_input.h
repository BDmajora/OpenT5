#pragma once

// Line reader behind Sys_ConsoleInput (the dedicated server's command line on stdin).

// The next complete line available on fd, without its line ending, or nullptr when none is complete yet.
// Never blocks, and leaves the descriptor's flags alone. The returned text is valid until the next line is returned.
char *PosixConsole_ReadLine(int fd);
