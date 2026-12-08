// sys_desktop_posix.cpp - POSIX counterparts of the Windows-desktop units of src/win32:
// win_syscon.cpp (the dedicated-server console window), win_wndproc.cpp (the game window's message procedure),
// win_voice.cpp (DirectSound / mixer voice chat), win_steam.cpp (Steamworks), win_splash.cpp and
// win_mini_dumper.cpp. Same exported names and behaviour where the concept exists off Windows:
//   console     stdout for output, a non-blocking line reader on stdin for the dedicated server's command line
//   window      no Win32 window: the platform window (SDL3 backend) feeds VID_AppActivate / input events instead
//   voice       not available yet (snd_out capture backend): reports no voice, as with no microphone
//   Steam       optional online backend, off: same paths as a Windows launch without a Steam client
//   minidumps   crash logging is the signal handler in win_main.cpp
#include <win32/win_main.h>
#include <win32/win_syscon.h>
#include <win32/win_wndproc.h>
#include <win32/win_voice.h>
#include <win32/win_steam.h>
#include <win32/win_splash.h>
#include <win32/win_mini_dumper.h>
#include <win32/win_input.h>
#include <qcommon/common.h>
#include <client/client.h>
#include <client/cl_keys.h>
#include <gfx_d3d/r_init.h>
#include <live/live.h>
#include <live/live_sessions_win.h>
#include <universal/com_memory.h>
#include "console_input.h"

#include <unistd.h>

// ---- win_wndproc ------------------------------------------------------------------------------------------------
WinVars_t g_wv;

void __cdecl Sys_SetBlockSystemHotkeys(int block) {}

bool __cdecl Sys_AllowVidRestart()
{
    return CL_GetLocalClientConnectionState(0) == 0;
}

void __cdecl Sys_UpdateHotkeyBlock()
{
    // Windows blocks the Windows key / Alt+Tab in exclusive full screen; desktops elsewhere handle that themselves.
}

int __stdcall MainWndProc(HWND__ *hWnd, UINT uMsg, signed int wParam, LPARAM lParam)
{
    return 0;
}

void __cdecl VID_AppActivate(unsigned int activeState, int minimize)
{
    g_wv.isMinimized = minimize;
    Key_ClearStates(0);
    const bool active = activeState && !g_wv.isMinimized;
    g_wv.activeApp = active;
    if ( active )
        Com_TouchMemory();
    IN_Activate(g_wv.activeApp);
    Sys_UpdateHotkeyBlock();
}

// ---- win_syscon ---------------------------------------------------------------------------------------------------
void __cdecl Sys_CreateConsole(HINSTANCE__ *hInstance) {}

void __cdecl Sys_DestroyConsole() {}

void __cdecl Sys_ShowConsole() {}

// Called by every build on every event pump, so it must not block whatever stdin is (terminal, pipe, socket).
char *__cdecl Sys_ConsoleInput()
{
    return PosixConsole_ReadLine(STDIN_FILENO);
}

char *__cdecl Conbuf_CleanText(const char *source, char *target, int sizeofTarget)
{
    // color codes (^n) are dropped; everything else is copied
    char *out = target;
    char *end = target + sizeofTarget - 1;
    while ( *source && out < end )
    {
        if ( source[0] == '^' && source[1] && source[1] != '^' && source[1] >= '0' && source[1] <= '9' )
        {
            source += 2;
            continue;
        }
        *out++ = *source++;
    }
    *out = 0;
    return target;
}

void __cdecl Conbuf_AppendText(char *pMsg)
{
    char clean[32768];
    Conbuf_CleanText(pMsg, clean, sizeof(clean));
    fputs(clean, stdout);
    fflush(stdout);
}

void __cdecl Conbuf_AppendTextInMainThread(char *msg)
{
    Conbuf_AppendText(msg);
}

void __cdecl Sys_SetErrorText(const char *buf)
{
    fprintf(stderr, "%s\n", buf);
}

// ---- win_voice ----------------------------------------------------------------------------------------------------
float voice_current_scaler = 1.0f;

bool __cdecl Voice_Init() { return false; }
void __cdecl Voice_StopClientSamples() {}
void __cdecl Voice_Shutdown() {}
double __cdecl Voice_GetVoiceLevel() { return 0.0; }
void __cdecl Voice_Playback() {}
int __cdecl Voice_GetLocalVoiceData() { return 0; }
void __cdecl Voice_IncomingVoiceData(unsigned __int8 talker, unsigned __int8 *data, int packetDataSize) {}
bool __cdecl Voice_IsClientTalking(unsigned int clientNum) { return false; }
char __cdecl Voice_StartRecording() { return 0; }
char __cdecl Voice_StopRecording() { return 0; }
unsigned int __cdecl mixerGetRecordLevel(char *SrcName) { return 0; }
int __cdecl mixerSetRecordLevel(char *SrcName, unsigned __int16 newLevel) { return 0; }
int __cdecl mixerGetRecordSource(char *srcName) { return 0; }
int __cdecl mixerSetRecordSource(char *SrcName) { return 0; }
int __cdecl mixerSetMicrophoneMute(unsigned __int8 bMute) { return 0; }

int __cdecl Live_GetClientNumForXuid(const SessionData_s *session, unsigned __int64 xuid)
{
    return Session_FindRegisteredUser(session, xuid);
}

// ---- win_steam ----------------------------------------------------------------------------------------------------
bool g_steamInitialized = false;
bool g_steamAPIInitialized = false;

void Steam_Init() {}
void Steam_PrintInitStatus() { Com_Printf(16, "Steam: not available on this platform (offline / LAN only)\n"); }
void Steam_Shutdown() {}
bool Steam_UpdateClientAuthTicket(netadr_t serverIpv4) { return true; }
bool Steam_GetRawClientTicket(unsigned char **pBuffer, uint32 *pSize)
{
    if ( pBuffer )
        *pBuffer = nullptr;
    if ( pSize )
        *pSize = 0;
    return false;
}
void Steam_CancelClientTicket() {}
uint64_t Steam_GetClientSteamID64() { return 0; }
bool Steam_CheckClientTicket(const void *pAuthTicket, uint32 authTicketLen, uint64_t steamID64) { return true; }
void Steam_CheckClients() {}
void Steam_OnClientDropped(uint64_t steamID64) {}
void Steam_SV_AddTestCommands() {}

// ---- win_splash / win_mini_dumper ---------------------------------------------------------------------------------
void __cdecl Sys_DestroySplashWindow() {}
void __cdecl Sys_HideSplashWindow() {}
void __cdecl Sys_StartMiniDump(bool prompt) {}
bool __cdecl Sys_IsMiniDumpStarted() { return false; }
