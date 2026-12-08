// nvapi_stub.h - NVIDIA's driver API (stereo 3D, SLI state, INTZ depth resolve) on platforms that do not have it.
// NVAPI is a Windows driver library. Off Windows every call reports NVAPI_ERROR, which each caller in
// src/gfx_d3d already treats as "no NVIDIA driver": stereo stays off, SLI groups stay 1, the depth resolve takes
// its non-NVAPI path. Backends query their own capabilities instead (docs/PORTING_ROADMAP.md, phase 4).
#pragma once
#if defined(_WIN32)
#error "nvapi_stub.h is for non-Windows builds"
#endif
#include "../platform/win_types.h"

typedef uint8_t NvU8;
typedef uint16_t NvU16;
typedef uint32_t NvU32;
typedef int32_t NvS32;
typedef float NvF32;
typedef enum _NvAPI_Status { NVAPI_OK = 0, NVAPI_ERROR = -1, NVAPI_LIBRARY_NOT_FOUND = -2, NVAPI_NOT_SUPPORTED = -104 } NvAPI_Status;
typedef char NvAPI_ShortString[64];
struct NVDX_ObjectHandle__ { int unused; };
typedef NVDX_ObjectHandle__ *NVDX_ObjectHandle;
typedef void *StereoHandle;
#define NVDX_OBJECT_NONE ((NVDX_ObjectHandle)0)

typedef struct {
    NvU32 version;
    NvU32 maxNumAFRGroups;
    NvU32 numAFRGroups;
    NvU32 currentAFRIndex;
    NvU32 nextFrameAFRIndex;
    NvU32 previousFrameAFRIndex;
    NvU32 bIsCurAFRGroupNew;
} NV_GET_CURRENT_SLI_STATE;

typedef struct {
    NvU32 version;
    NvU32 drvVersion;
    NvU32 bldChangeListNum;
    NvAPI_ShortString szBuildBranchString;
    NvAPI_ShortString szAdapterString;
} NV_DISPLAY_DRIVER_VERSION;
#define NV_DISPLAY_DRIVER_VERSION_VER 0x10000 | sizeof(NV_DISPLAY_DRIVER_VERSION)

static inline NvAPI_Status NvAPI_Initialize() { return NVAPI_LIBRARY_NOT_FOUND; }
static inline NvAPI_Status NvAPI_Unload() { return NVAPI_OK; }
static inline NvAPI_Status NvAPI_Stereo_CreateHandleFromIUnknown(void *, StereoHandle *h) { if (h) *h = nullptr; return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_Stereo_DestroyHandle(StereoHandle) { return NVAPI_OK; }
static inline NvAPI_Status NvAPI_Stereo_IsActivated(StereoHandle, NvU8 *on) { if (on) *on = 0; return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_Stereo_IsEnabled(NvU8 *on) { if (on) *on = 0; return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_Stereo_SetConvergence(StereoHandle, float) { return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_D3D_GetCurrentSLIState(void *, NV_GET_CURRENT_SLI_STATE *) { return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_GetDisplayDriverVersion(NvU32, NV_DISPLAY_DRIVER_VERSION *) { return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_D3D9_GetTextureHandle(void *, NVDX_ObjectHandle *h) { if (h) *h = nullptr; return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_D3D9_GetCurrentZBufferHandle(void *, NVDX_ObjectHandle *h) { if (h) *h = nullptr; return NVAPI_ERROR; }
static inline NvAPI_Status NvAPI_D3D9_StretchRect(void *, NVDX_ObjectHandle, const RECT *, NVDX_ObjectHandle, const RECT *, int) { return NVAPI_ERROR; }
