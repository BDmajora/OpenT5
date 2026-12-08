#!/usr/bin/env python3
"""Classify the unresolved symbols of the POSIX engine link (tools/posix_build.py --link) and flag ABI mismatches.

An unresolved symbol falls into one of:
  mismatch   a function of the same name is defined with other parameter types: a declaration that disagrees with its
             definition (for example a pointer-sized key declared `unsigned int`). These are bugs in the source.
  win32      a Windows API the engine calls directly; the POSIX build has headers for them but no platform layer yet.
  sdk        a closed or Windows-only SDK (Bink, XAudio2/XAPO, DirectSound, D3DX, Direct3D 9).
  vpx        libvpx (src/libs/libvpx-1.5.0 is not part of the unit list).
  editor     editor-only tools (CubeMapGen).
  rhi        the portable renderer, which the CMake build supplies as build/renderer/librhi*.a.
  other      everything else: missing source in the decompile or a missing platform function.

  python3 tools/posix_build.py --link        # writes build/posix-clang/undefined.txt
  python3 tools/link_report.py               # summary and the mismatch / other lists
  python3 tools/link_report.py --check       # exit 1 when any symbol is classified `mismatch`
"""
import argparse
import glob
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

WIN32_NAMES = set("""AcquireSRWLockExclusive AcquireSRWLockShared AdjustWindowRectEx CLSIDFromString ChangeDisplaySettingsA ClientToScreen
CloseClipboard CloseHandle CompareFileTime CreateDirectoryA CreateEventA CreateFileA CreateMutexA CreateSemaphoreA CreateThread
CreateToolhelp32Snapshot CreateWindowExA DXGetErrorDescriptionA DeleteFileA DispatchMessageA DuplicateHandle EmptyClipboard
EnterCriticalSection EnumDisplayMonitors EnumDisplaySettingsA EnumThreadWindows ExitProcess FindClose FindFirstFileA FindNextFileA
FormatMessageA GetActiveWindow GetClientRect GetClipboardData GetCommandLineA GetCurrentDirectoryA GetCurrentProcess
GetCurrentProcessId GetCurrentThread GetCurrentThreadId GetCursorPos GetDC GetDesktopWindow GetFileAttributesA GetFileSize
GetForegroundWindow GetFullPathNameA GetLastError GetMessageA GetModuleFileNameA GetModuleHandleA GetModuleHandleExA GetMonitorInfoA
GetProcAddress GetProcessAffinityMask GetProcessHandleCount GetProcessMemoryInfo GetProcessTimes GetSystemInfo GetSystemTime
GetSystemTimeAsFileTime GetSystemTimes GetThreadTimes GetTickCount GetVersionExA GetWindowLongA GetWindowRect GetWindowTextA
GlobalAlloc GlobalLock GlobalMemoryStatus GlobalMemoryStatusEx GlobalSize GlobalUnlock InitializeCriticalSection IsDebuggerPresent
IsIconic IsProcessDPIAware LeaveCriticalSection LoadLibraryA MessageBoxA MonitorFromPoint MonitorFromWindow OpenClipboard
OpenProcess OpenThread OutputDebugStringA PeekMessageA PostMessageA PulseEvent QueryPerformanceCounter QueryPerformanceFrequency
QueryProcessCycleTime QueryThreadCycleTime RaiseException ReadFile ReadFileEx ReleaseDC ReleaseMutex ReleaseSRWLockExclusive
ReleaseSRWLockShared ReleaseSemaphore RemoveDirectoryA ResetEvent ResumeThread SHGetFolderPathA ScreenToClient SetClipboardData
SetCursorPos SetDeviceGammaRamp SetEvent SetFileAttributesA SetFilePointer SetFocus SetThreadAffinityMask SetThreadIdealProcessor
SetThreadPriority SetWindowLongA SetWindowPos ShellExecuteA ShowCursor Sleep SleepEx SuspendThread SwitchToThread
SystemParametersInfoA SystemTimeToFileTime TerminateProcess Thread32First Thread32Next TranslateMessage TryEnterCriticalSection
VirtualAlloc VirtualFree VirtualQuery WaitForSingleObject WideCharToMultiByte WriteFile timeBeginPeriod timeEndPeriod timeGetTime
_aligned_free _aligned_malloc _aligned_realloc _ctime64 _findclose _findfirst _findnext _gmtime64 _localtime64 _mkdir _time64
IID_IUnknown Sys_PlatSetCurrentThreadName Sys_PlatSetExecutablePath""".split())


def classify(name, defined_by_base):
    base = name.split("(")[0]
    if "(" in name and base in defined_by_base:
        return "mismatch"
    if base in WIN32_NAMES:
        return "win32"
    if base.startswith(("Bink", "CXAPOBase", "XAudio2", "DSound", "DSOUNDRecord", "D3DX", "Direct3DCreate9", "DXGetError")) \
            or "CXAPOBase" in name:
        return "sdk"
    if base.startswith("vpx_"):
        return "vpx"
    if base.startswith("CCubeMapProcessor"):
        return "editor"
    if base.startswith("rhi::"):
        return "rhi"
    return "other"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", default="posix-clang", help="build directory name under build/")
    ap.add_argument("--check", action="store_true", help="exit 1 when an ABI mismatch is found")
    ap.add_argument("--list", action="append", default=["mismatch", "other"], help="categories to list")
    args = ap.parse_args()
    build = os.path.join(ROOT, "build", args.build)
    und_path = os.path.join(build, "undefined.txt")
    if not os.path.exists(und_path):
        sys.exit("no undefined.txt: run tools/posix_build.py --link first")
    undefined = [l.strip() for l in open(und_path, encoding="utf-8") if l.strip()]
    objs = glob.glob(os.path.join(build, "obj", "**", "*.o"), recursive=True)
    defined_by_base = {}
    for i in range(0, len(objs), 200):
        out = subprocess.run(["nm", "-C", "--defined-only"] + objs[i:i + 200], capture_output=True, text=True).stdout
        for line in out.splitlines():
            m = re.match(r"^[0-9a-f]+ [TtWw] (.+)$", line)
            if m and "(" in m.group(1):
                defined_by_base.setdefault(m.group(1).split("(")[0], m.group(1))
    groups = {}
    for name in undefined:
        groups.setdefault(classify(name, defined_by_base), []).append(name)
    print("%d unresolved symbols" % len(undefined))
    for k in ("mismatch", "win32", "sdk", "vpx", "editor", "rhi", "other"):
        print("  %-9s %d" % (k, len(groups.get(k, []))))
    for k in args.list:
        for name in groups.get(k, []):
            extra = "  (defined as %s)" % defined_by_base[name.split("(")[0]] if k == "mismatch" else ""
            print("%s: %s%s" % (k, name, extra))
    return 1 if args.check and groups.get("mismatch") else 0


if __name__ == "__main__":
    sys.exit(main())
