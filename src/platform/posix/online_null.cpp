// online_null.cpp - the Steamworks flat API entry points the engine links against, for builds without Steam.
//
// Steam is an optional online backend (docs/PORTING_ROADMAP.md, phase 2). Without it, every interface accessor
// (SteamUser(), SteamFriends(), ...) yields null, and g_steamInitialized stays false, so the engine takes the same
// paths as a Windows launch with no Steam client: offline play, LAN and direct-IP connects.
#include <stdint.h>
#include <stddef.h>

typedef int32_t HSteamUser;
typedef uint64_t SteamAPICall_t;
class CCallbackBase;

extern "C" {

void SteamAPI_RunCallbacks() {}
void SteamGameServer_RunCallbacks() {}
HSteamUser SteamAPI_GetHSteamUser() { return 0; }
HSteamUser SteamGameServer_GetHSteamUser() { return 0; }

// Mirrors the real function: run the context's init callback once, then hand back the context. Its Init() asks
// SteamInternal_FindOrCreate*Interface for each interface and stores the (null) results.
struct SteamContextInitData
{
    void (*pFn)(void *pCtx);
    uintptr_t counter;
    unsigned char ctx[1];
};

void *SteamInternal_ContextInit(void *pContextInitData)
{
    SteamContextInitData *data = (SteamContextInitData *)pContextInitData;
    if ( data->counter != 1 )
    {
        data->counter = 1;
        if ( data->pFn )
            data->pFn(&data->ctx);
    }
    return &data->ctx;
}

void *SteamInternal_FindOrCreateUserInterface(HSteamUser hSteamUser, const char *pszVersion) { return nullptr; }
void *SteamInternal_FindOrCreateGameServerInterface(HSteamUser hSteamUser, const char *pszVersion) { return nullptr; }
void SteamAPI_RegisterCallback(CCallbackBase *pCallback, int iCallback) {}
void SteamAPI_UnregisterCallback(CCallbackBase *pCallback) {}
void SteamAPI_RegisterCallResult(CCallbackBase *pCallback, SteamAPICall_t hAPICall) {}
void SteamAPI_UnregisterCallResult(CCallbackBase *pCallback, SteamAPICall_t hAPICall) {}

}
