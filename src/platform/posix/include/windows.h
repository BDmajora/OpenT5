// Stand-in for <windows.h> on non-Windows hosts. Declares the Win32 subset the engine still calls; the
// implementations are in src/platform/posix/win32_compat.cpp. This is a bridge: call sites move to the Sys_*
// interfaces in src/platform/ over time, and nothing new should use these.
#pragma once
#include "../../win_types.h"
#include "../win32_compat.h"
