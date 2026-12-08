// pcompat_paths.h - C runtime file calls on engine paths. The engine builds Windows-style paths (backslash separators,
// case-insensitive names); the host's stdio wants '/' and exact case. On Windows these are the CRT functions; elsewhere
// they convert the path first (the same translation CreateFileA and the other Win32 file functions apply, see
// platform/posix/win32_file.cpp) and call the CRT.
#pragma once
#include <stdio.h>

#if defined(_WIN32)
#define Sys_PlatFopen fopen
#define Sys_PlatRemove remove
#define Sys_PlatRename rename
#else
FILE *Sys_PlatFopen(const char *path, const char *mode);
int Sys_PlatRemove(const char *path);
int Sys_PlatRename(const char *from, const char *to);
#endif
