#include "r_init.h"
#include <platform/sys_render_window.h>
#include <universal/com_files.h>
#include <set>
#include <string>
#include <win32/win_main.h>
#include <qcommon/common.h>

#include <gfx_d3d/r_device.h>
#include "rb_backend.h"
#include "r_dvars.h"
#include <database/db_registry.h>
#include "rb_logfile.h"
#include "r_buffers.h"
#include "r_rendertarget.h"
#include "r_model_lighting.h"
#include "r_staticmodelcache.h"
#include "r_utils.h"
#include "r_rendercmds.h"
#include "rb_superflare.h"
#include "rb_sky.h"
#include "rb_corona.h"
#include <win32/win_net.h>
#include <qcommon/threads.h>
#include <win32/win_workercmds.h>
#include "r_draw_method.h"
#include "r_water.h"
#include "r_image.h"
#include "r_font.h"
#include "r_water_load_obj.h"
#include "r_light.h"
#include "r_fog.h"
#include "r_wind.h"
#include "r_water_sim.h"
#include "r_debug.h"
#include "rb_state.h"
#include "r_scene.h"
#include "rb_stream.h"
#include "r_stream.h"
#include <universal/com_buildinfo.h>
#include "r_cmds.h"
#include "r_state.h"
#include "r_model.h"
#include "r_vertexstream2.h"
#include "r_foliage.h"
#include "r_skybox.h"
#include "r_cinematic.h"
#include "rb_imagetouch.h"
#include <cgame/cg_scr_main.h>
#include <universal/com_workercmds.h>
#include <mjpeg/yuv.h>
#include <win32/win_common.h>
#include <charconv>
#include <string_view>
#include "rb_resource.h"
#include "r_state_utils.h"

int g_destroy_window;

GfxConfiguration gfxCfg;
vidConfig_t vidConfig;
DxGlobals dx;
r_global_permanent_t rgp;
r_globals_t rg;
GfxMetrics gfxMetrics;
GfxGlobals r_glob;
GfxWorldDpvsStatic *g_worldDpvs;
GfxWorldDraw *g_worldDraw;
GfxWorldDpvsPlanes *g_worldDpvsPlanes;

bool g_allocateMinimalResources;
GfxAssets gfxAssets;

const dvar_t *r_mode;
const dvar_t *r_displayRefresh;

int g_disableRendering;

#if !defined(BO1_POSIX_SDL)
// The platform's window provider (Sys_SelectRenderWindow) gives each graphics backend it tries a window.
#error "The renderer needs the SDL3 window provider (BO1_POSIX_SDL); build with CMake or tools/posix_build.py"
#endif

static int s_lastRhiPreference = -1;

static SysRenderWindowMode R_RenderWindowMode(const GfxWindowParms &parms)
{
    return {parms.displayWidth, parms.displayHeight, parms.x, parms.y, parms.fullscreen, parms.borderless,
        r_monitor ? r_monitor->current.integer : 0};
}

// Creates the graphics device for the API named by r_rhi. Every backend tried asks the platform for a window it can
// present to (an SDL window created for that API's needs); headless clients render offscreen.
static bool R_CreateGraphicsDevice(const char *api, const GfxWindowParms &wndParms)
{
    GfxDeviceDesc desc;
    if ( !desc.SetBackendPreference(api) )
    {
        Com_PrintWarning(8, "r_rhi '%s' is not a graphics API, using auto\n", api);
        desc.SetBackendPreference("auto");
    }
    Com_Printf(8, "Graphics API: %s\n", api);
    desc.width = wndParms.displayWidth;
    desc.height = wndParms.displayHeight;
    desc.vsync = r_vsync->current.enabled;
    desc.headless = Sys_IsHeadlessClient();
    desc.selectWindow = Sys_SelectRenderWindow;
    // portable build: compiled shaders are kept in the user's data folder, so only a shader's first use compiles it
    // (a map warms about 3000; compiling them takes most of the "Shader Warming" time).
    const std::string shaderCache = std::string(fs_homepath->current.string) + "/shader_cache";
    desc.shaderCacheDirectory = shaderCache.c_str();
    // Every pipeline a previous run used is recorded there (Vulkan) and built again on background threads while the
    // game loads, so only content nobody has played before compiles during play.
    desc.prebuildPipelines = r_shaderCachePrebuild->current.enabled;
    return Gfx_CreateDevice(desc);
}

// The desktop's size and refresh rate; 1920x1080 at 60 Hz when there is no display to ask.
static void R_GetDesktopMode(int &width, int &height, int &refreshRate)
{
    width = 1920;
    height = 1080;
    refreshRate = 60;
    SysRenderWindowMode desktop{0, 0, Dvar_GetInt("vid_xpos"), Dvar_GetInt("vid_ypos"), false, false,
        r_monitor ? r_monitor->current.integer : 0};
    int hz = 0;
    if ( !Sys_IsHeadlessClient() && Sys_GetRenderDesktopMode(desktop, hz) )
    {
        if ( desktop.width && desktop.height )
        {
            width = desktop.width;
            height = desktop.height;
        }
        if ( hz )
            refreshRate = hz;
    }
}

void __cdecl    R_FatalInitError(const char *msg)
{
    Com_Printf(8, "********** The renderer could not be initialized **********\n");
    Com_Printf(8, "\n%s\n", msg);
    Sys_DirectXFatalError();
}

void __cdecl R_SetColorMappings()
{
    GfxGammaRamp gammaRamp; // [esp+0h] [ebp-208h] BYREF

    if ( vidConfig.deviceSupportsGamma )
    {
        R_CalcGammaRamp(&gammaRamp);
        RB_SetGammaRamp(&gammaRamp);
    }
}

void __cdecl R_CalcGammaRamp(GfxGammaRamp *gammaRamp)
{
    float unitScaleValue; // [esp+8h] [ebp-30h]
    float v2; // [esp+Ch] [ebp-2Ch]
    float v3; // [esp+18h] [ebp-20h]
    unsigned __int16 adjustedColorValue; // [esp+28h] [ebp-10h]
    unsigned __int16 colorTableIndex; // [esp+2Ch] [ebp-Ch]
    float exponent; // [esp+30h] [ebp-8h]

    iassert(gammaRamp);
    iassert(r_gamma->current.value > 0);
    exponent = 1.0 / r_gamma->current.value;
    for (colorTableIndex = 0; colorTableIndex < 0x100u; ++colorTableIndex)
    {
        if (exponent == 1.0)
        {
            adjustedColorValue = 257 * colorTableIndex;
        }
        else
        {
            // KB decompilation fix (MP and zombies), SP 0x006b6e04..0x006b6e45: (float)i * (float)(1/255) (mulss
            // [0x00A0ACD0]), the double CRT pow of the two floats, then * 65535.0f rounded (fadd qword [0x009D3F88];
            // fistp at 0x006b6e45) - not i / 255.0, powf and a truncation.
            v2 = (float)colorTableIndex * 0.0039215689f;
            unitScaleValue = (float)pow((double)v2, (double)exponent);
            iassert(unitScaleValue >= 0 && unitScaleValue < 1 + 0.5f / 65535);
            adjustedColorValue = I_RoundBiasToInt((float)(unitScaleValue * 65535.0f));
        }
        gammaRamp->entries[colorTableIndex] = adjustedColorValue;
    }
}

void __cdecl R_MakeDedicated(const GfxConfiguration *config)
{
    SetGfxConfig(config);
    if ( !r_loadForRenderer )
        R_RegisterDvars();
    Dvar_SetBool((dvar_s *)r_loadForRenderer, 0);
    Dvar_MakeLatchedValueCurrent((dvar_s *)r_loadForRenderer);
    DB_LoadGraphicsAssetsForPC();
}

void __cdecl SetGfxConfig(const GfxConfiguration *config)
{
    const char *unitScaleValue; // eax

    if ( !config && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 1192, 0, "%s", "config") )
        __debugbreak();
    if ( (!config->maxClientViews || config->maxClientViews > 4)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp",
                    1193,
                    0,
                    "config->maxClientViews not in [1, GFX_MAX_CLIENT_VIEWS]\n\t%i not in [%i, %i]",
                    config->maxClientViews,
                    1,
                    4) )
    {
        __debugbreak();
    }
    if ( config->critSectCount != 75 )
    {
        unitScaleValue = va("%d != %d", config->critSectCount, 75);
        if ( !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp",
                        1195,
                        0,
                        "%s\n\t%s",
                        "config->critSectCount == CRITSECT_COUNT",
                        unitScaleValue) )
            __debugbreak();
    }
    memcpy(&gfxCfg, config, sizeof(gfxCfg));
}

void __cdecl R_ReleaseForShutdownOrReset()
{
    R_ShutdownRenderTargets();
    R_ShutdownModelLightingImage();
    R_ShutdownStaticModelCache();
    R_DestroyDynamicBuffers();
    R_DestroyParticleCloudBuffer();

    if (!g_allocateMinimalResources)
        R_ShutdownRenderBuffers();

    iassert(!gfxBuf.smodelCacheVb);

    RB_FreeSuperFlareQueries();
    RB_FreeSunSpriteQueries();
    RB_FreeCoronaSpriteQueries();
    for (int i = 0; i < 4; ++i)
    {
        Gfx_Release(gfxAssets.pixelCountQuery[i]);
        gfxAssets.pixelCountQuery[i] = nullptr;
    }
}

// Whether r_rhi asks for another API than the device was created with. A change from the console is latched; the
// options menu writes the current value directly, so both are compared.
bool __cdecl R_GraphicsApiChanged()
{
    return r_rhi && (Dvar_HasLatchedValue(r_rhi) || (s_lastRhiPreference >= 0 && r_rhi->current.integer != s_lastRhiPreference));
}

char __cdecl R_CreateDevice(GfxWindowParms *wndParms)
{
    iassert(wndParms);
    iassert(dx.windowCount == 0);
    iassert(!Gfx_HasDevice());

    const int requested = r_rhi->current.integer;
    bool created = R_CreateGraphicsDevice(Dvar_EnumToString(r_rhi), *wndParms);
    if ( !created && s_lastRhiPreference >= 0 && s_lastRhiPreference != requested )
    {
        Com_PrintWarning(8, "Couldn't start %s. Restoring %s.\n", r_rhiNames[requested], r_rhiNames[s_lastRhiPreference]);
        DvarValue restored{};
        restored.integer = s_lastRhiPreference;
        Dvar_SetVariant(const_cast<dvar_s *>(r_rhi), restored, DVAR_SOURCE_INTERNAL);
        created = R_CreateGraphicsDevice(r_rhiNames[s_lastRhiPreference], *wndParms);
    }
    if ( !created )
    {
        Com_Printf(8, "Couldn't create a graphics device\n");
        return 0;
    }
    s_lastRhiPreference = r_rhi->current.integer;

    uint32_t width, height;
    Gfx_GetBackbufferSize(&width, &height);
    wndParms->hwnd = static_cast<HWND>(Sys_GetRenderWindow());
    wndParms->sceneWidth = wndParms->displayWidth = width;
    wndParms->sceneHeight = wndParms->displayHeight = height;
    dx.adapterNativeIsValid = R_GetMonitorDimensions(&dx.adapterNativeWidth, &dx.adapterNativeHeight);
    dx.adapterFullscreenWidth = dx.adapterNativeWidth;
    dx.adapterFullscreenHeight = dx.adapterNativeHeight;
    R_StoreDeviceCaps();
    dx.depthStencilFormat = R_GetDepthStencilFormat();
    R_SetupAntiAliasing(wndParms);
    Com_Printf(8, "Graphics API %s selected %s on %s\n", Dvar_EnumToString(r_rhi), rhi::BackendName(Gfx_Backend()),
               Gfx_Caps().adapterName);
    return 1;
}

// The back buffer and render targets are single sampled: r_aaSamples has no effect yet.
void __cdecl R_SetupAntiAliasing(const GfxWindowParms *wndParms)
{
    iassert(wndParms);
    iassert(wndParms->aaSamples >= 1 && wndParms->aaSamples <= 16);
    dx.multiSampleCount = 1;
}

bool __cdecl R_GetMonitorDimensions(int *width, int *height)
{
    int refreshRate;
    R_GetDesktopMode(*width, *height, refreshRate);
    return true;
}

// borderless: a full-screen borderless window mode (L11; neither BO1 exe has one). r_fullscreen 0 + r_borderless 1: a
// window without a frame over the whole monitor at vid_xpos/vid_ypos (else the primary), the back buffer at the
// monitor's size (r_mode / r_customMode ignored). r_fullscreen 1 is full screen; r_fullscreen 0 + r_borderless 0 the
// normal window.
static bool s_borderlessWindow; // borderless: the game window is the borderless one now

bool __cdecl R_IsBorderlessWindow()
{
    return s_borderlessWindow;
}

// borderless: what R_SetWndParms will pick (the headless client never goes exclusive, see there)
// borderless: 4K monitors often run at 200% scaling. A DPI-unaware process sees each one as 1920x1080 and the DWM
// stretches its window, so the borderless back buffer would hold a quarter of the monitor's pixels. The process
// becomes per-monitor DPI aware (v2, else v1, else system aware) before the game window exists, and only when that
// window is created borderless, so the r_fullscreen 0/1 paths keep their DPI-unaware behaviour. A window switched to
// borderless later by vid_restart keeps the awareness it was created with (R_BorderlessLogWindow prints it).
// borderless: the DPI awareness of a window (0 unaware, 1 system, 2 per monitor; -1 unknown before Windows 10 1607)
// borderless: L21 - a borderless run behaves as if r_mode were the back buffer's (the monitor's) size. vidConfig
// already follows the window parms; this makes the r_mode dvar say the same, so the video settings menu shows the
// mode actually drawn and applying it from there does not ask for a different one. Set internally (current and
// latched together, so no vid_restart is queued), and only when the adapter lists that mode.
// borderless: the window parms - the monitor at (vid_xpos, vid_ypos), else the primary; its full rect, no frame
// borderless: the window parms - the monitor at (vid_xpos, vid_ypos), else the primary; its full rect, no frame
static void R_BorderlessSetWndParms(GfxWindowParms *wndParms)
{
    SysRenderWindowMode mode{1920, 1080, Dvar_GetInt("vid_xpos"), Dvar_GetInt("vid_ypos"), false, true,
        r_monitor ? r_monitor->current.integer : 0};
    int hz = 60;
    Sys_GetRenderDesktopMode(mode, hz);
    wndParms->displayWidth = wndParms->sceneWidth = mode.width;
    wndParms->displayHeight = wndParms->sceneHeight = mode.height;
    wndParms->x = mode.x;
    wndParms->y = mode.y;
    wndParms->hz = hz;
    wndParms->hwnd = nullptr;
    wndParms->aaSamples = r_aaSamples->current.integer;
}

// borderless: one line of evidence - the window's style, its client rect on screen against its monitor's rect, the back
// buffer, whether it is minimized, and the DPI awareness. Only for the borderless window.
void __cdecl R_CheckResizeWindow()
{
    if ( Dvar_HasLatchedValue(r_aspectRatio)
        || Dvar_HasLatchedValue(r_mode)
        || Dvar_HasLatchedValue(r_customMode)
        || Dvar_HasLatchedValue(r_fullscreen)
        || Dvar_HasLatchedValue(r_aaSamples)
        || Dvar_HasLatchedValue(r_displayRefresh)
        || Dvar_HasLatchedValue(r_vsync)
        || Dvar_HasLatchedValue(r_borderless) // borderless: vid_restart applies a changed r_borderless
        || Dvar_HasLatchedValue(r_monitor) )
    {
        dx.resizeWindow = 1;
        while ( dx.resizeWindow )
            NET_Sleep(5u);
        Sys_WaitD3DDeviceOKEvent();
    }
}

void __cdecl R_ResizeWindow()
{
    GfxWindowParms wndParms; // [esp+Ch] [ebp-38h] BYREF

    Dvar_MakeLatchedValueCurrent((dvar_s*)r_aspectRatio);
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_mode);
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_customMode);
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_fullscreen);
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_aaSamples);
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_vsync);
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_displayRefresh);
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_borderless); // borderless
    Dvar_MakeLatchedValueCurrent((dvar_s*)r_monitor);
    R_SetWndParms(&wndParms);
    R_StoreWindowSettings(&wndParms);
    dx.windows[0].width = wndParms.displayWidth;
    dx.windows[0].height = wndParms.displayHeight;
    Sys_ResizeRenderWindow(R_RenderWindowMode(wndParms));
    s_borderlessWindow = wndParms.borderless;
}

void __cdecl R_StoreWindowSettings(const GfxWindowParms *wndParms)
{
    const char *unitScaleValue; // eax
    bool v2; // [esp+0h] [ebp-3Ch]
    int monitorHeight; // [esp+2Ch] [ebp-10h]
    int monitorWidth; // [esp+30h] [ebp-Ch]
    int aspectHeight; // [esp+38h] [ebp-4h]

    if ( !r_aspectRatio
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 476, 0, "%s", "r_aspectRatio") )
    {
        __debugbreak();
    }
    vidConfig.sceneWidth = wndParms->sceneWidth;
    vidConfig.sceneHeight = wndParms->sceneHeight;
    vidConfig.displayWidth = wndParms->displayWidth;
    vidConfig.displayHeight = wndParms->displayHeight;
    vidConfig.displayFrequency = wndParms->hz;
    vidConfig.isFullscreen = wndParms->fullscreen;
    switch ( r_aspectRatio->current.integer )
    {
        case 0:
            if ( vidConfig.isFullscreen && dx.adapterNativeIsValid )
            {
                monitorWidth = dx.adapterNativeWidth;
                monitorHeight = dx.adapterNativeHeight;
            }
            else
            {
                monitorWidth = vidConfig.displayWidth;
                monitorHeight = vidConfig.displayHeight;
            }
            // KB decompilation fix (MP and zombies): round, not truncate (SP 0x006b696f: fld; fadd qword [0x009D3F88]; fistp).
            // With auto aspect at 1280x768 / 1600x960 / 800x480 the exe picks 16:10 where the truncation picked 16:9.
            aspectHeight = I_RoundBiasToInt((float)((float)((float)monitorHeight * 16.0) / (float)monitorWidth));
            if ( aspectHeight == 10 )
            {
                vidConfig.aspectRatioWindow = 1.6f;
            }
            else if ( aspectHeight >= 10 )
            {
                vidConfig.aspectRatioWindow = (1.0f + (1.0f / 3.0f));
            }
            else
            {
                //vidConfig.aspectRatioWindow = FLOAT_1_7777778;
                vidConfig.aspectRatioWindow = 1.7777778f;
            }
            break;
        case 1:
            vidConfig.aspectRatioWindow = (1.0f + (1.0f / 3.0f));
            break;
        case 2:
            vidConfig.aspectRatioWindow = 1.6f;
            break;
        case 3:
            vidConfig.aspectRatioWindow = 1.7777778f;
            break;
        default:
            unitScaleValue = va("unhandled case, aspectRatio = %i\n", r_aspectRatio->current.integer);
            if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 521, 1, unitScaleValue) )
                __debugbreak();
            break;
    }
    if ( !com_wideScreen
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 537, 0, "%s", "com_wideScreen") )
    {
        __debugbreak();
    }
    if ( vidConfig.aspectRatioWindow == 1.3333334f )
        Dvar_SetBool((dvar_s *)com_wideScreen, 0);
    else
        Dvar_SetBool((dvar_s *)com_wideScreen, 1);
    vidConfig.aspectRatioScenePixel = (double)vidConfig.sceneHeight
                                                                    * vidConfig.aspectRatioWindow
                                                                    / (double)vidConfig.sceneWidth;
    if ( vidConfig.isFullscreen )
        vidConfig.aspectRatioDisplayPixel = (float)((float)dx.adapterFullscreenHeight * vidConfig.aspectRatioWindow)
                                                                            / (float)dx.adapterFullscreenWidth;
    else
        vidConfig.aspectRatioDisplayPixel = 1.0f;
    // a window of another size (resized, maximized) shows the picture in its own shape
    Gfx_SetPresentAspect(vidConfig.aspectRatioWindow);
    if ( !Sys_IsHeadlessClient() )
        Sys_SetRenderPictureAspect(vidConfig.aspectRatioWindow);
    vidConfig.isToolMode = 0;
    v2 = r_reflectionProbeGenerate && r_reflectionProbeGenerate->current.enabled;
    vidConfig.isToolMode = v2;
}

void __cdecl R_SetWndParms(GfxWindowParms *wndParms)
{
    const char *resolutionString; // [esp+0h] [ebp-Ch]
    int refreshRate; // [esp+4h] [ebp-8h] BYREF
    const char *refreshRateString; // [esp+8h] [ebp-4h]

    wndParms->fullscreen = Dvar_GetBool("r_fullscreen");
    if ( Sys_IsHeadlessClient() ) // zombies: a headless client never goes fullscreen (that changes the display mode)
        wndParms->fullscreen = 0;
    // borderless: r_fullscreen 0 + r_borderless 1 - the monitor's rect; r_mode, r_customMode and the clamp below are unused
    wndParms->borderless = !wndParms->fullscreen && r_borderless && r_borderless->current.enabled;
    if ( wndParms->borderless )
    {
        R_BorderlessSetWndParms(wndParms);
        return;
    }
    if ( wndParms->fullscreen || !R_SetCustomResolution(wndParms) )
    {
        resolutionString = Dvar_EnumToString(r_mode);
        sscanf(resolutionString, "%ix%i", &wndParms->displayWidth, &wndParms->displayHeight);
    }
    // zombies HARNESS ONLY: no monitor clamp for the headless client (see R_SetCustomResolution).
    if ( !wndParms->fullscreen && !Sys_IsHeadlessClient() )
    {
        if ( !dx.adapterNativeIsValid )
            dx.adapterNativeIsValid = R_GetMonitorDimensions(&dx.adapterNativeWidth, &dx.adapterNativeHeight);
        if ( dx.adapterNativeIsValid && (wndParms->displayWidth > dx.adapterNativeWidth || wndParms->displayHeight > dx.adapterNativeHeight) )
        {
            wndParms->displayWidth = dx.adapterNativeWidth;
            wndParms->displayHeight = dx.adapterNativeHeight;
        }
    }
    wndParms->sceneWidth = wndParms->displayWidth;
    wndParms->sceneHeight = wndParms->displayHeight;
    if ( wndParms->fullscreen )
    {
        refreshRate = 0;
        refreshRateString = Dvar_EnumToString(r_displayRefresh);
        sscanf(refreshRateString, "%i Hz", &refreshRate);
        // desktop full screen: the monitor keeps its own rate, and the chosen one paces the frames (Com_Frame)
        int desktopWidth, desktopHeight, monitorRate;
        R_GetDesktopMode(desktopWidth, desktopHeight, monitorRate);
        wndParms->hz = refreshRate > 0 ? refreshRate : monitorRate;
    }
    else
    {
        int desktopWidth, desktopHeight;
        R_GetDesktopMode(desktopWidth, desktopHeight, wndParms->hz); // a window updates at its monitor's rate
    }
    wndParms->x = Dvar_GetInt("vid_xpos");
    wndParms->y = Dvar_GetInt("vid_ypos");
    wndParms->hwnd = 0;
    wndParms->aaSamples = r_aaSamples->current.integer;
}

// mod: the frame rate com_maxfps 0 caps at: the refresh rate the window was set up with (R_SetWndParms: the one chosen in
// the graphics menu in full screen, the monitor's own in a window); 0 (no cap) before a window exists.
int R_GetFrameRateLimit()
{
    return vidConfig.displayFrequency > 0 ? static_cast<int>(vidConfig.displayFrequency) : 0;
}

int __cdecl R_ClosestRefreshRateForMode(unsigned int width, unsigned int height, int refreshRate)
{
    unsigned int lower = 0, higher = 0;
    for ( unsigned int i = 0; i < dx.displayModeCount; ++i )
    {
        const auto &mode = dx.displayModes[i];
        if ( mode.width != width || mode.height != height )
            continue;
        const unsigned int hz = mode.refreshRate ? mode.refreshRate : 60;
        if ( refreshRate > 0 && hz <= static_cast<unsigned int>(refreshRate) )
        {
            if ( hz > lower )
                lower = hz;
        }
        else if ( !higher || hz < higher )
        {
            higher = hz;
        }
    }
    if ( lower )
        return static_cast<int>(lower);
    if ( higher )
        return static_cast<int>(higher);
    return refreshRate > 0 ? refreshRate : 60;
}

bool __cdecl R_SetCustomResolution(GfxWindowParms *wndParms)
{
    const std::string_view mode(r_customMode->current.string);
    const auto separator = mode.find('x');
    if ( separator == std::string_view::npos )
        return false;

    int width = 0, height = 0;
    const char *const split = mode.data() + separator;
    const char *const end = mode.data() + mode.size();
    const auto parsedWidth = std::from_chars(mode.data(), split, width);
    const auto parsedHeight = std::from_chars(split + 1, end, height);
    if ( parsedWidth.ec != std::errc{} || parsedWidth.ptr != split ||
         parsedHeight.ec != std::errc{} || parsedHeight.ptr != end || width <= 0 || height <= 0 )
        return false;

    int monitorHeight; // [esp+0h] [ebp-8h] BYREF
    int monitorWidth; // [esp+4h] [ebp-4h] BYREF
    if ( !Sys_IsHeadlessClient() && R_GetMonitorDimensions(&monitorWidth, &monitorHeight) &&
         (width > monitorWidth || height > monitorHeight) )
        return false;
    wndParms->displayWidth = width;
    wndParms->displayHeight = height;
    return true;
}

void __cdecl R_AllocateMinimalResources()
{
    g_allocateMinimalResources = 1;
}

void __cdecl R_SetIsMultiplayer(bool isMp)
{
    r_glob.isMultiplayer = isMp;
}

void __cdecl R_InitThreads()
{
    if ( r_glob.isRenderingRemoteUpdate
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp",
                    3198,
                    0,
                    "%s",
                    "!r_glob.isRenderingRemoteUpdate") )
    {
        __debugbreak();
    }
    Com_Printf(8, "Trying SMP acceleration...\n");
    R_InitRenderThread();
    R_InitWorkerThreads();
    Com_Printf(8, "...succeeded.\n");
}

void __cdecl R_Init()
{

    Com_Printf(8, "----- R_Init -----\n");
    r_glob.remoteScreenLastSceneResolveTarget = 0;
    Swap_Init();
    R_Register();
    R_InitGlobalStructs();
    R_InitDrawMethod();
    R_InitGraphicsApi();
    RB_RegisterBackendAssets();
    R_InitWater();
    dx.sunSpriteSamples = RB_CalcSunSpriteSamples();
    if ( !dx.sunSpriteSamples )
    {
        Com_Printf(8, "Sun sprite occlusion query calibration failed; reverting to low-quality sun visibility test");
        RB_FreeSunSpriteQueries();
    }
}

void R_InitGraphicsApi()
{
    GfxWindowParms wndParms; // [esp+4h] [ebp-28h] BYREF

    if ( Gfx_HasDevice() )
    {
        R_InitSystems();
    }
    else
    {
        R_PreCreateWindow();
        while ( 1 )
        {
            R_SetWndParms(&wndParms);
            if ( R_CreateGameWindow(&wndParms) )
                break;
            if ( !R_ReduceWindowSettings() )
                R_FatalInitError("Couldn't initialize renderer");
        }
    }
}

void R_InitSystems()
{
    R_InitImages();
    Material_Init();
    R_InitFonts();
    R_InitLoadWater();
    R_InitLightDefs();
    R_ClearFogs();
    R_InitWind();
    R_InitWaterSimulation();
    R_InitDebug();
    rg.registered = 1;
}

char __cdecl R_PreCreateWindow()
{
    iassert(!Gfx_HasDevice());
    Dvar_MakeLatchedValueCurrent(const_cast<dvar_s *>(r_rhi));
    Dvar_MakeLatchedValueCurrent(const_cast<dvar_s *>(r_monitor));
    R_EnumDisplayModes();
    return 1;
}

void __cdecl R_StoreDeviceCaps()
{
    const rhi::DeviceCaps &caps = Gfx_Caps();

    vidConfig.maxTextureSize = caps.maxTextureSize;
    vidConfig.maxTextureMaps = 16;
    vidConfig.deviceSupportsGamma = false; // there are no display gamma ramps to set
    gfxMetrics.maxClipPlanes = 6;
    gfxMetrics.hasAnisotropicMinFilter = caps.maxAnisotropy > 1;
    gfxMetrics.hasAnisotropicMagFilter = caps.maxAnisotropy > 1;
    gfxMetrics.maxAnisotropy = caps.maxAnisotropy > 1 ? caps.maxAnisotropy : 1;
    gfxMetrics.slopeScaleDepthBias = true;
    // Keep the original engine's base-level cubemap sampling. Its packed reflection probes have
    // progressively filtered mips, so enabling them here changes the appearance of glossy materials.
    gfxMetrics.canMipCubemaps = false;
    R_SetShadowmapFormats();
}

void __cdecl R_SetShadowmapFormats()
{
    // Shadow maps are depth textures compared as they are sampled, with an unused 16-bit colour target beside them.
    if ( Gfx_IsFormatSupported(GFX_FORMAT_D24S8, GFX_USAGE_DEPTHSTENCIL) )
    {
        gfxMetrics.shadowmapFormatPrimary = GFX_FORMAT_D24S8;
        gfxMetrics.shadowmapFormatSecondary = GFX_FORMAT_R5G6B5;
        gfxMetrics.shadowmapBuildTechType = 2;
        gfxMetrics.hasHardwareShadowmap = 1;
        gfxMetrics.shadowmapSamplerState = 98;
        Dvar_SetBoolByName("ui_showShadowOptions", 1);
        return;
    }
    gfxMetrics.shadowmapFormatPrimary = GFX_FORMAT_R32F;
    gfxMetrics.shadowmapFormatSecondary = GFX_FORMAT_D24X8;
    gfxMetrics.shadowmapBuildTechType = 3;
    gfxMetrics.hasHardwareShadowmap = 0;
    gfxMetrics.shadowmapSamplerState = 97;
    Dvar_SetBool((dvar_s *)sm_enable, 0);
    Dvar_SetBoolByName("ui_showShadowOptions", 0);
}

// The resolutions the video menu offers - these and the desktop's own, which is the default - all at the desktop's
// refresh rate.
void __cdecl R_EnumDisplayModes()
{
    static const unsigned int resolutions[][2] = {
        {800, 600}, {1024, 768}, {1280, 720}, {1280, 1024}, {1366, 768},
        {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160},
    };
    const char *unitScaleValue; // eax
    int v2; // eax
    int v3; // eax
    int refreshRateCount; // [esp+0h] [ebp-C30h]
    int resolutionCount; // [esp+4h] [ebp-C2Ch]
    int availableResolutions[256][2]; // [esp+8h] [ebp-C28h] BYREF
    unsigned int modeIndex; // [esp+814h] [ebp-41Ch]
    int resolutionIndex; // [esp+818h] [ebp-418h]
    int defaultRefreshRateIndex; // [esp+81Ch] [ebp-414h]
    int availableRefreshRates[257]; // [esp+820h] [ebp-410h] BYREF
    char *modeText; // [esp+C24h] [ebp-Ch]
    int refreshRateIndex; // [esp+C28h] [ebp-8h]
    int defaultResolutionIndex; // [esp+C2Ch] [ebp-4h]
    int desktopWidth;
    int desktopHeight;
    int desktopRefreshRate;

    R_GetDesktopMode(desktopWidth, desktopHeight, desktopRefreshRate);
    std::set<std::pair<unsigned int, unsigned int>> sizes; // ordered by width, then height
    for ( const auto &size : resolutions )
        sizes.insert({size[0], size[1]});
    sizes.insert({static_cast<unsigned int>(desktopWidth), static_cast<unsigned int>(desktopHeight)});
    dx.displayModeCount = 0;
    for ( const auto &size : sizes )
        dx.displayModes[dx.displayModeCount++] = {size.first, size.second, static_cast<unsigned int>(desktopRefreshRate)};
    resolutionCount = 0;
    refreshRateCount = 0;
    for ( modeIndex = 0; modeIndex < dx.displayModeCount; ++modeIndex )
    {
        resolutionCount = R_AddValidResolution(
                                                dx.displayModes[modeIndex].width,
                                                dx.displayModes[modeIndex].height,
                                                resolutionCount,
                                                availableResolutions);
        refreshRateCount = R_AddValidRefreshRate(
                                                 dx.displayModes[modeIndex].refreshRate,
                                                 refreshRateCount,
                                                 availableRefreshRates);
    }
    // Full screen is the desktop at its own rate (no display mode switch, and Wayland cannot switch modes), so the
    // chosen rate is the frame rate com_maxfps 0 paces to: the monitor's own (the default), the common rates up to
    // 540 Hz, and every other connected monitor's rate. A rate above the monitor's runs the game faster than the
    // screen updates (lower input latency with "sync every frame" off, as with com_maxfps).
    static const int commonRefreshRates[] = { 60, 75, 100, 120, 144, 165, 180, 200, 240, 280, 300, 360, 390, 480, 500, 540 };
    for ( const int hz : commonRefreshRates )
        refreshRateCount = R_AddValidRefreshRate(hz, refreshRateCount, availableRefreshRates);
    for ( int monitor = 1; monitor <= 8 && !Sys_IsHeadlessClient(); ++monitor )
    {
        SysRenderWindowMode other{0, 0, 0, 0, false, false, monitor};
        int otherHz = 0;
        if ( Sys_GetRenderDesktopMode(other, otherHz) && otherHz > 0 && refreshRateCount < 256 )
            refreshRateCount = R_AddValidRefreshRate(otherHz, refreshRateCount, availableRefreshRates);
    }
    modeText = dx.modeText;
    if ( !resolutionCount )
    {
        unitScaleValue = va("No valid resolutions of %i x %i or above found", 800, 600);
        R_FatalInitError(unitScaleValue);
    }
    defaultResolutionIndex = 0;
    for ( resolutionIndex = 0; resolutionIndex < resolutionCount; ++resolutionIndex )
    {
        dx.resolutionNameTable[resolutionIndex] = modeText;
        v2 = sprintf(modeText, "%ix%i", availableResolutions[resolutionIndex][0], availableResolutions[resolutionIndex][1]);
        modeText += v2 + 1;
        if ( availableResolutions[resolutionIndex][0] == desktopWidth
            && availableResolutions[resolutionIndex][1] == desktopHeight )
            defaultResolutionIndex = resolutionIndex;
    }
    dx.resolutionNameTable[resolutionIndex] = 0;
    r_mode = _Dvar_RegisterEnum(
                         "r_mode",
                         dx.resolutionNameTable,
                         defaultResolutionIndex,
                         0x21u,
                         "Video resolution mode");
    qsort(availableRefreshRates, refreshRateCount, sizeof(*(availableRefreshRates)), (int (__cdecl *)(const void *, const void *))R_CompareRefreshRates);
    defaultRefreshRateIndex = 0;
    for ( refreshRateIndex = 0; refreshRateIndex < refreshRateCount; ++refreshRateIndex )
    {
        dx.refreshRateNameTable[refreshRateIndex] = modeText;
        v3 = sprintf(modeText, "%i Hz", availableRefreshRates[refreshRateIndex]);
        modeText += v3 + 1;
        if ( availableRefreshRates[refreshRateIndex] == desktopRefreshRate )
            defaultRefreshRateIndex = refreshRateIndex;
    }
    dx.refreshRateNameTable[refreshRateIndex] = 0;
    r_displayRefresh = _Dvar_RegisterEnum(
                                             "r_displayRefresh",
                                             dx.refreshRateNameTable,
                                             defaultRefreshRateIndex,
                                             0x221u,
                                             "Refresh rate");
}

int __cdecl R_AddValidRefreshRate(int refreshRate, int rateCount, int *availableRefreshRates)
{
    int rateIndex; // [esp+4h] [ebp-4h]
    int rateIndexa; // [esp+4h] [ebp-4h]

    for ( rateIndex = 0; rateIndex < rateCount; ++rateIndex )
    {
        if ( availableRefreshRates[rateIndex] == refreshRate )
            return rateCount;
    }
    for ( rateIndexa = rateCount; rateIndexa > 0 && availableRefreshRates[rateIndexa - 1] > refreshRate; --rateIndexa )
        availableRefreshRates[rateIndexa] = availableRefreshRates[rateIndexa - 1];
    availableRefreshRates[rateIndexa] = refreshRate;
    return rateCount + 1;
}

int __cdecl R_CompareRefreshRates(unsigned int *e0, unsigned int *e1)
{
    return *e0 - *e1;
}

int __cdecl R_AddValidResolution(int width, int height, int resolutionCount, int (*availableResolutions)[2])
{
    if ( resolutionCount < 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp",
                    1483,
                    0,
                    "%s\n\t(resolutionCount) = %i",
                    "(resolutionCount >= 0)",
                    resolutionCount) )
    {
        __debugbreak();
    }
    if ( resolutionCount > 0
        && (*availableResolutions)[2 * resolutionCount - 2] == width
        && (*availableResolutions)[2 * resolutionCount - 1] == height )
    {
        return resolutionCount;
    }
    if ( width < 800 || height < 600 )
        return resolutionCount;
    (*availableResolutions)[2 * resolutionCount] = width;
    (*availableResolutions)[2 * resolutionCount + 1] = height;
    return resolutionCount + 1;
}


char __cdecl R_CreateGameWindow(GfxWindowParms *wndParms)
{
    // zombies: the one place the game window is created; headless (a dedicated server) must never get here. The
    // headless client may, and renders offscreen without a window.
    if ( Sys_IsHeadless() && !Sys_IsHeadlessClient() )
        Com_Error(ERR_FATAL, "bo1_headless: the renderer tried to create the game window");
    if ( Sys_IsHeadlessClient() && wndParms->fullscreen )
        Com_Error(ERR_FATAL, "bo1_headless_client: the renderer tried to create a fullscreen window");
    if (!Sys_IsHeadlessClient())
        Sys_PrepareRenderWindow(Com_GetBuildOfficialNameR(), R_RenderWindowMode(*wndParms));

    if ( !R_InitHardware(wndParms) )
    {
        // If a device was created, release it before replacing its window on a retry.
        if (Gfx_HasDevice())
            R_ShutdownDirect3DInternal();
        else
            Sys_DestroyRenderWindow();
        return 0;
    }

    dx.targetWindowIndex = 0;
    s_borderlessWindow = wndParms->borderless;
    Sys_ShowRenderWindow();
    return 1;
}

char __cdecl R_InitHardware(GfxWindowParms *wndParms)
{
    if ( !R_CreateDevice(wndParms) )
        return 0;
    if ( useFastFile->current.enabled )
    {
        DB_LoadGraphicsAssetsForPC();
        // Registration blocks the main thread. Publish the patch zones before material lookup.
        DB_SyncXAssets();
    }
    R_StoreWindowSettings(wndParms);
    RB_InitSceneViewport();
    //BLOPS_NULLSUB();
    if ( !R_CreateForInitOrReset() )
        return 0;
    Com_Printf(8, "Setting initial state...\n");
    RB_SetInitialState();
    R_InitGamma();
    R_InitScene();
    R_InitSystems();
    //BLOPS_NULLSUB();
    R_FinishAttachingToWindow(wndParms);
    return 1;
}

void R_InitGamma()
{
    Dvar_SetModified(r_gamma);
}

void __cdecl R_FinishAttachingToWindow(const GfxWindowParms *wndParms)
{
    iassert(dx.windowCount >= 0 && dx.windowCount < 1);

    dx.windows[dx.windowCount].hwnd = wndParms->hwnd;
    dx.windows[dx.windowCount].width = wndParms->displayWidth;
    dx.windows[dx.windowCount].height = wndParms->displayHeight;
    dx.windowCount++;
}

char __cdecl R_CreateForInitOrReset()
{
    Com_Printf(8, "Initializing render targets...\n");
    R_InitRenderTargets();
    RB_StreamInit();
    R_StreamInit();
    if ( !g_allocateMinimalResources )
    {
        R_InitRenderBuffers();
        R_InitModelLightingImage();
        Com_Printf(8, "Initializing static model cache...\n");
        R_InitStaticModelCache();
    }
    Com_Printf(8, "Initializing dynamic buffers...\n");
    R_CreateDynamicBuffers();
    if ( !g_allocateMinimalResources )
    {
        Com_Printf(8, "Initializing particle cloud buffer...\n");
        R_CreateParticleCloudBuffer();
    }

    if ( !g_allocateMinimalResources )
    {
        Com_Printf(8, "Creating queries...\n");
        RB_AllocSunSpriteQueries();
        RB_AllocCoronaSpriteQueries();
        RB_AllocSuperFlareQueries();
        for ( int gpuIdx = 0; gpuIdx < 4; ++gpuIdx )
            gfxAssets.pixelCountQuery[gpuIdx] = RB_HW_AllocOcclusionQuery();
    }
    return 1;
}

GfxQueryObj *__cdecl RB_HW_AllocOcclusionQuery()
{
    GfxQueryObj *query = Gfx_CreateQuery(GFX_QUERY_OCCLUSION);
    if ( !query )
        Com_Printf(8, "Occlusion query creation failed\n");
    return query;
}

char __cdecl R_ReduceWindowSettings()
{
    if ( r_aaSamples->current.integer <= 1 )
    {
        if ( r_displayRefresh->current.integer <= 0 || vidConfig.displayFrequency <= 0x3C )
        {
            if ( r_mode->current.integer <= 0 || vidConfig.displayWidth <= 0x280 && vidConfig.displayHeight <= 0x1E0 )
            {
                return 0;
            }
            else
            {
                Dvar_SetInt((dvar_s *)r_mode, r_mode->current.integer - 1);
                return 1;
            }
        }
        else
        {
            Dvar_SetInt((dvar_s *)r_displayRefresh, r_displayRefresh->current.integer - 1);
            return 1;
        }
    }
    else
    {
        Dvar_SetInt((dvar_s *)r_aaSamples, r_aaSamples->current.integer - 1);
        return 1;
    }
}

void R_Register()
{
    R_RegisterDvars();
    R_RegisterCmds();
    //BLOPS_NULLSUB();
}

void R_InitGlobalStructs()
{
    memset((unsigned __int8 *)&rg, 0, sizeof(rg));
    memset((unsigned __int8 *)&rgp, 0, sizeof(rgp));
    RB_InitBackendGlobalStructs();
    g_drawConsts.identityPlacement.base.quat[0] = 0.0f;
    g_drawConsts.identityPlacement.base.quat[1] = 0.0f;
    g_drawConsts.identityPlacement.base.quat[2] = 0.0f;
    g_drawConsts.identityPlacement.base.quat[3] = 1.0f;
    g_drawConsts.identityPlacement.base.origin[0] = 0.0f;
    g_drawConsts.identityPlacement.base.origin[1] = 0.0f;
    g_drawConsts.identityPlacement.base.origin[2] = 0.0f;
    g_drawConsts.identityPlacement.scale = 1.0f;
    MatrixIdentity44(rg.identityViewParms.viewMatrix.m);
    MatrixIdentity44(rg.identityViewParms.projectionMatrix.m);
    MatrixIdentity44(rg.identityViewParms.viewProjectionMatrix.m);
    MatrixIdentity44(rg.identityViewParms.inverseViewProjectionMatrix.m);
}

void __cdecl R_ShutdownStreams()
{
    if ( Gfx_HasDevice() )
        R_ClearAllStreamSources(&gfxCmdBufState.prim);
}

void __cdecl R_ShutdownInternal()
{

    if ( rg.registered )
    {
        R_SyncRenderThread();
        rg.registered = 0;
        Sys_ClearRGRegisteredEvent();
        r_glob.startedRenderThread = 0;
        R_StreamSyncThenFlush(0);
        R_StreamShutdown();
        R_ShutdownStreams();
        R_ShutdownMaterialUsage();
        R_ShutdownDebug();
        R_SaveLightVisHistory();
        R_ShutdownLightDefs();
        R_ShutdownWorld();
        R_ShutdownModels();
        if ( !useFastFile->current.enabled )
        {
            R_ShutdownLoadWater();
            R_ShutdownFonts();
            Material_Shutdown();
            R_ShutdownImages();
        }
        R_VertexStream2_Shutdown();
        R_FoliageShutdown();
        R_ClearSkyboxModel();
        R_ResetModelLighting();
        rgp.world = 0;
        R_UnlockSkinnedCache();
        R_FlushStaticModelCache();
        if ( g_destroy_window )
        {
            R_ShutdownDirect3D();
            R_ShutdownRenderCommands();
        }
        R_UnregisterCmds();
    }
}

void R_ShutdownDirect3D()
{
    R_ShutdownDirect3DInternal();
}

void R_ShutdownDirect3DInternal()
{
    R_FreeWaterSimulationBuffers();
    if (useFastFile->current.enabled)
        R_UnloadGraphicsAssets();
    R_Cinematic_Shutdown();
    R_ReleaseForShutdownOrReset();
    Gfx_DestroyDevice();
    while (dx.windowCount)
        dx.windows[--dx.windowCount].hwnd = nullptr;
    Sys_DestroyRenderWindow();
}

void R_UnloadGraphicsAssets()
{
    DB_ShutdownXAssets();
}

void __cdecl R_Shutdown(int destroyWindow)
{
    if ( Sys_QueryD3DShutdownEvent()
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp",
                    3389,
                    0,
                    "%s",
                    "Sys_QueryD3DShutdownEvent() == qfalse") )
    {
        __debugbreak();
    }
    g_destroy_window = destroyWindow;
    Sys_SetD3DShutdownEvent();
    while ( Sys_QueryD3DShutdownEvent() )
        NET_Sleep(1u);
}

void __cdecl R_UnloadWorld()
{
    if ( !useFastFile->current.enabled
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 3408, 0, "%s", "IsFastFileLoad()") )
    {
        __debugbreak();
    }
    if ( rgp.world )
        Sys_Error((char*)"Cannot unload bsp while it is in use");
}

void __cdecl R_BeginRegistrationInternal()
{
    if ( rg.registered
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 3418, 0, "%s", "!rg.registered") )
    {
        __debugbreak();
    }
    R_Init();
    iassert(Gfx_HasDevice());
    Sys_WaitRGRegisteredEvent();
    if ( !rg.registered
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp",
                    3435,
                    1,
                    "%s",
                    "rg.registered == true") )
    {
        __debugbreak();
    }
}

void __cdecl R_BeginRegistration(vidConfig_t *vidConfigOut)
{
    Sys_SetRGRegisteredEvent();
    while ( Sys_QueryRGRegisteredEvent() )
        NET_Sleep(0);
    if ( !vidConfigOut
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 3491, 0, "%s", "vidConfigOut") )
    {
        __debugbreak();
    }
    memcpy(vidConfigOut, &vidConfig, sizeof(vidConfig_t));
    if ( r_glob.startedRenderThread
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp",
                    3495,
                    0,
                    "%s",
                    "!r_glob.startedRenderThread") )
    {
        __debugbreak();
    }
    r_glob.startedRenderThread = 1;
    //BLOPS_NULLSUB();
}

void __cdecl R_EndRegistration()
{
    if ( !rg.registered
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_init.cpp", 3505, 0, "%s", "rg.registered") )
    {
        __debugbreak();
    }
    //BLOPS_NULLSUB();
    if ( !useFastFile->current.enabled )
    {
        R_SyncRenderThread();
        RB_TouchAllImages();
    }
}

void __cdecl R_TrackStatistics(trStatistics_t *stats)
{
    rg.globalstats = stats;
}

void __cdecl R_UpdateTeamColors(const float *color_allies, const float *color_axis)
{
    Byte4PackRgba(color_allies, (unsigned __int8 *)&rg.color_allies);
    Byte4PackRgba(color_axis, (unsigned __int8 *)&rg.color_axis);
}

void __cdecl R_ConfigureRenderer(const GfxConfiguration *config)
{
    SetGfxConfig(config);
    R_InitRenderCommands();
}

char __cdecl R_ReleaseLostDeviceAssets2()
{

    while ( !R_FinishedFrontendWorkerCmds() )
        NET_Sleep(1u);
    yuv_lost_device();
    Com_Printf(8, " - R_Cinematic_BeginLostDevice()...\n");
    R_Cinematic_BeginLostDevice();
    Com_Printf(8, "DB_BeginRecoverLostDevice()...\n");
    while ( !Sys_IsDatabaseReady() )
    {
        if ( r_glob.isRenderingRemoteUpdate )
            Sys_LeaveCriticalSection(CRITSECT_DBHASH);
        RB_Resource_Update(5);
        NET_Sleep(1u);
        if ( r_glob.isRenderingRemoteUpdate )
            Sys_EnterCriticalSection(CRITSECT_DBHASH);
    }
    DB_BeginRecoverLostDevice();
    Com_Printf(8, "R_ResetModelLighting()...\n");
    R_ResetModelLighting();
    Com_Printf(8, "R_ReleaseAllModels()...\n");
    R_ReleaseAllModels();
    Com_Printf(8, "R_ReleaseLostImages()...\n");
    R_ReleaseLostImages();
    Com_Printf(8, "R_ReleaseWorld()...\n");
    R_ReleaseWorld();
    return 1;
}

char __cdecl R_RecoverLostDevice()
{
    iassert(Gfx_HasDevice());
    Com_Printf(8, "Rebuilding the renderer for the new display settings...\n");
    Com_Printf(8, "R_ResetDevice()...\n");
    if ( !R_ResetDevice() )
        return 0;
    yuv_recover_device();
    Com_Printf(8, "R_ReloadWorld()...\n");
    R_ReloadWorld();
    Com_Printf(8, "R_ReloadLostImages()...\n");
    R_ReloadLostImages();
    Com_Printf(8, "R_OptimizeAllModels()...\n");
    R_OptimizeAllModels();
    Com_Printf(8, "DB_EndRecoverLostDevice()...\n");
    DB_EndRecoverLostDevice();
    Com_Printf(8, "R_Cinematic_EndLostDevice()...\n");
    R_Cinematic_EndLostDevice();
    Com_Printf(8, "R_AbortRenderCommands()...\n");
    R_AbortRenderCommands();
    Com_Printf(8, "R_PushRemoteScreenUpdate()...\n");
    Com_Printf(8, "Finished rebuilding the renderer.\n");
    return 1;
}

// Resizes the back buffer to the window's new settings and recreates what was sized for the old ones.
char __cdecl R_ResetDevice()
{
    Com_Printf(8, "Resizing the back buffer to %i x %i.\n", dx.windows[0].width, dx.windows[0].height);
    Gfx_ResizeBackbuffer(dx.windows[0].width, dx.windows[0].height, r_vsync->current.enabled);
    Gfx_ResetState();
    if (!R_CreateForInitOrReset())
        R_FatalInitError("Couldn't reinitialize after a display change");
    R_InitCmdBufSourceState(&gfxCmdBufSourceState, &gfxCmdBufInput, 0);
    R_InitCmdBufState(&gfxCmdBufState);
    RB_InitSceneViewport();
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_FRAME_BUFFER);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_FRAME_BUFFER);
    return 1;
}

void __cdecl R_ComErrorCleanup()
{
    iassert(Sys_IsMainThread());
    R_AbortRenderCommands();
    R_SyncRenderThread();
    dx.inScene = 0; // the next present ends the frame
}

