#include "r_rendertarget.h"
#include "r_dvars.h"
#include "r_init.h"
#include "rb_backend.h"
#include "r_ui3d.h"
#include "r_image_load_common.h"
#include "rb_logfile.h"
#include <qcommon/threads.h>
#include "rb_resource.h"

ExtraCamSettings g_extraCamSettings;

const char *s_renderTargetNames[44] =
{
  "R_RENDERTARGET_NULL",
  "R_RENDERTARGET_SAVED_SCREEN",
  "R_RENDERTARGET_FRAME_BUFFER",
  "R_RENDERTARGET_SCENE",
  "R_RENDERTARGET_SCENE_NULLCOLOR",
  "R_RENDERTARGET_RESOLVED_POST_SUN",
  "R_RENDERTARGET_RESOLVED_SCENE",
  "R_RENDERTARGET_FLOAT_Z",
  "R_RENDERTARGET_PINGPONG_0",
  "R_RENDERTARGET_PINGPONG_1",
  "R_RENDERTARGET_POST_EFFECT_SRC",
  "R_RENDERTARGET_POST_EFFECT_GODRAYS",
  "R_RENDERTARGET_POST_EFFECT_0",
  "R_RENDERTARGET_POST_EFFECT_1",
  "R_RENDERTARGET_SHADOWMAP_SUN",
  "R_RENDERTARGET_SHADOWMAP_SPOT",
  "R_RENDERTARGET_16BIT_SYSTEM",
  "R_RENDERTARGET_8BIT_SYSTEM",
  "R_RENDERTARGET_8BIT_SWAPCHAIN_BACKBUFFER",
  "R_RENDERTARGET_SEETHRU_DECAL",
  "R_RENDERTARGET_UI3D",
  "R_RENDERTARGET_UI3D_PING_PONG",
  "R_RENDERTARGET_MISSILE_CAM",
  "R_RENDERTARGET_FLOAT_Z_MISSILE_CAM",
  "R_RENDERTARGET_COMPOSITE",
  "R_RENDERTARGET_BLOOM_MIP1",
  "R_RENDERTARGET_BLOOM_MIP2",
  "R_RENDERTARGET_BLOOM_MIP3",
  "R_RENDERTARGET_BLOOM_MIP3_PING",
  "R_RENDERTARGET_BLOOM_MIP3_PONG",
  "R_RENDERTARGET_BLOOM_STREAK",
  "R_RENDERTARGET_SHADOWMAP_SUN_HI_FULL",
  "R_RENDERTARGET_SHADOWMAP_SUN_HI_PARTITION_0",
  "R_RENDERTARGET_SHADOWMAP_SUN_HI_PARTITION_1",
  "R_RENDERTARGET_SHADOWMAP_SUN_LO_FULL",
  "R_RENDERTARGET_SHADOWMAP_SUN_LO_PARTITION_0",
  "R_RENDERTARGET_SHADOWMAP_SUN_LO_PARTITION_1",
  "R_RENDERTARGET_SHADOWMAP_SPOT_FULL",
  "R_RENDERTARGET_SHADOWMAP_SPOT_0",
  "R_RENDERTARGET_SHADOWMAP_SPOT_1",
  "R_RENDERTARGET_SHADOWMAP_SPOT_2",
  "R_RENDERTARGET_SHADOWMAP_SPOT_3",
  "R_RENDERTARGET_SHADOWMAP_SPOT_HI_0",
  "R_RENDERTARGET_SHADOWMAP_SPOT_HI_1"
};




// D24FS8 where the device offers it (a float or fixed 24-bit depth format either way), else D24S8.
GfxFormat __cdecl R_GetDepthStencilFormat()
{
    return Gfx_IsFormatSupported(GFX_FORMAT_D24FS8, GFX_USAGE_DEPTHSTENCIL) ? GFX_FORMAT_D24FS8 : GFX_FORMAT_D24S8;
}

void __cdecl R_InitRenderTargets()
{
    R_InitRenderTargets_PC();
}

void R_InitRenderTargets_PC()
{
    GfxFormat backBufferFormat; // [esp+0h] [ebp-4h]

    backBufferFormat = R_InitFrameBufferRenderTarget();
    if (r_reflectionProbeGenerate->current.enabled)
    {
        // cubemap shots read the frame buffer back into this
        int readbackWidth = 0;
        int readbackHeight = 0;
        R_GetFullScreenRes(FULLSCREEN_SCENE, &readbackWidth, &readbackHeight);
        GfxRenderTarget &readback = gfxRenderTargets[R_RENDERTARGET_16BIT_SYSTEM];
        readback.surface.color = Gfx_CreateReadbackSurface(readbackWidth, readbackHeight, GFX_FORMAT_A16B16G16R16F);
        readback.width = readbackWidth;
        readback.height = readbackHeight;
        R_InitFullscreenRenderTargetImage(
            13,
            FULLSCREEN_SCENE,
            0,
            GFX_FORMAT_A16B16G16R16F,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_FRAME_BUFFER]);
        R_ShareRenderTarget(R_RENDERTARGET_FRAME_BUFFER, R_RENDERTARGET_SCENE);
    }
    if (!g_allocateMinimalResources)
    {
        if (r_floatz->current.enabled)
        {
            R_InitFullscreenRenderTargetImage(
                2,
                FULLSCREEN_SCENE,
                0,
                GFX_FORMAT_R32F,
                RENDERTARGET_USAGE_RENDER,
                &gfxRenderTargets[R_RENDERTARGET_FLOAT_Z]);
        }
        R_ShareRenderTarget(R_RENDERTARGET_RESOLVED_SCENE, R_RENDERTARGET_RESOLVED_POST_SUN);
        R_InitFullscreenRenderTargetImage(
            10,
            FULLSCREEN_SCENE,
            0,
            backBufferFormat,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_SAVED_SCREEN]);
        R_InitSceneNullRenderTarget_PC();
        dx.sunShadowmapSize = 1024;
        R_InitShadowmapRenderTarget(0, dx.sunShadowmapSize, 2u, &gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SUN], SHADOWMAP_RT_TILE_VERTICAL);
        R_InitShadowmapRenderTarget(1, 0x200u, 4u, &gfxRenderTargets[R_RENDERTARGET_SHADOWMAP_SPOT], SHADOWMAP_RT_TILE_VERTICAL);
        R_InitFullscreenRenderTargetImage(
            5,
            FULLSCREEN_SCENE,
            2,
            backBufferFormat,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_0]);
        R_InitFullscreenRenderTargetImage(
            6,
            FULLSCREEN_SCENE,
            2,
            backBufferFormat,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_1]);
        R_InitFullscreenRenderTargetImage(
            3,
            FULLSCREEN_SCENE,
            2,
            backBufferFormat,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_SRC]);
        R_InitFullscreenRenderTargetImage(
            4,
            FULLSCREEN_SCENE,
            2,
            backBufferFormat,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_GODRAYS]);
        R_InitFullscreenRenderTargetImage(
            7,
            FULLSCREEN_SCENE,
            2,
            backBufferFormat,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_PINGPONG_0]);
        R_InitFullscreenRenderTargetImage(
            8,
            FULLSCREEN_SCENE,
            2,
            backBufferFormat,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_PINGPONG_1]);
        R_InitFullscreenRenderTargetImage(
            23,
            FULLSCREEN_SCENE,
            1,
            GFX_FORMAT_A16B16G16R16,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP1]);
        R_InitFullscreenRenderTargetImage(
            24,
            FULLSCREEN_SCENE,
            2,
            GFX_FORMAT_A16B16G16R16,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP2]);
        R_InitFullscreenRenderTargetImage(
            25,
            FULLSCREEN_SCENE,
            3,
            GFX_FORMAT_A16B16G16R16,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3]);
        R_InitFullscreenRenderTargetImage(
            26,
            FULLSCREEN_SCENE,
            3,
            GFX_FORMAT_A16B16G16R16,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3_PING]);
        R_InitFullscreenRenderTargetImage(
            27,
            FULLSCREEN_SCENE,
            3,
            GFX_FORMAT_A16B16G16R16,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3_PONG]);
        R_InitFullscreenRenderTargetImage(
            28,
            FULLSCREEN_SCENE,
            3,
            GFX_FORMAT_A8R8G8B8,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_BLOOM_STREAK]);
        R_InitRenderTargetImage_Composite(22, &gfxRenderTargets[R_RENDERTARGET_COMPOSITE]);
        R_UI3D_CheckRenderTarget();
        R_CheckExtraCamTargets();
    }
}

void __cdecl R_ShareRenderTarget(GfxRenderTargetId idFrom, GfxRenderTargetId idTo)
{
    AssertUninitializedRenderTarget(&gfxRenderTargets[idTo]);

    gfxRenderTargets[idTo] = gfxRenderTargets[idFrom];

    Gfx_AddRef(gfxRenderTargets[idTo].surface.color);
    Gfx_AddRef(gfxRenderTargets[idTo].surface.depthStencil);
}

void __cdecl AssertUninitializedRenderTarget(const GfxRenderTarget *renderTarget)
{
    if ( !renderTarget
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp", 783, 0, "%s", "renderTarget") )
    {
        __debugbreak();
    }
    if ( renderTarget->image
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    784,
                    0,
                    "%s",
                    "renderTarget->image == NULL") )
    {
        __debugbreak();
    }
    if ( renderTarget->surface.color
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    786,
                    0,
                    "%s",
                    "renderTarget->surface.color == NULL") )
    {
        __debugbreak();
    }
    if ( renderTarget->surface.depthStencil
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    787,
                    0,
                    "%s",
                    "renderTarget->surface.depthStencil == NULL") )
    {
        __debugbreak();
    }
    if ( renderTarget->width
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    789,
                    0,
                    "%s",
                    "renderTarget->width == 0") )
    {
        __debugbreak();
    }
    if ( renderTarget->height )
    {
        if ( !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                        790,
                        0,
                        "%s",
                        "renderTarget->height == 0") )
            __debugbreak();
    }
}

void __cdecl R_InitFullscreenRenderTargetImage(
                int imageProgType,
                FullscreenType screenType,
                int picmip,
                GfxFormat format,
                RenderTargetUsage usage,
                GfxRenderTarget *renderTarget)
{
    unsigned __int16 v6; // [esp+0h] [ebp-20h]
    unsigned __int16 v7; // [esp+4h] [ebp-1Ch]
    int fullscreenWidth; // [esp+18h] [ebp-8h] BYREF
    int fullscreenHeight; // [esp+1Ch] [ebp-4h] BYREF

    fullscreenWidth = 0;
    fullscreenHeight = 0;
    R_GetFullScreenRes(screenType, &fullscreenWidth, &fullscreenHeight);
    if ( fullscreenWidth >> picmip > 1 )
        v7 = fullscreenWidth >> picmip;
    else
        v7 = 1;
    if ( fullscreenHeight >> picmip > 1 )
        v6 = fullscreenHeight >> picmip;
    else
        v6 = 1;
    R_InitRenderTargetImage(imageProgType, v7, v6, format, usage, renderTarget);
    if ( usage == RENDERTARGET_USAGE_RENDER_SHARE_SCENE )
    {
        if ( !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                        1479,
                        0,
                        "RENDERTARGET_USAGE_RENDER_SHARE_SCENE only implemented for XBOX") )
            __debugbreak();
    }
    else if ( usage == RENDERTARGET_USAGE_RENDER )
    {
        renderTarget->surface.depthStencil = R_AssignSingleSampleDepthStencilSurface();
    }
    Image_TrackFullscreenTexture(renderTarget->image, fullscreenWidth, fullscreenHeight, picmip, format);
}

void __cdecl R_GetFullScreenRes(FullscreenType screenType, int *fullscreenWidth, int *fullscreenHeight)
{
    unsigned int sceneHeight; // [esp+0h] [ebp-8h]
    unsigned int sceneWidth; // [esp+4h] [ebp-4h]

    if ( (unsigned int)screenType > FULLSCREEN_SCENE
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    1108,
                    0,
                    "%s\n\t(screenType) = %i",
                    "(screenType == FULLSCREEN_DISPLAY || screenType == FULLSCREEN_MIXED || screenType == FULLSCREEN_SCENE)",
                    screenType) )
    {
        __debugbreak();
    }
    if ( screenType )
        sceneWidth = vidConfig.sceneWidth;
    else
        sceneWidth = vidConfig.displayWidth;
    *fullscreenWidth = sceneWidth;
    if ( screenType == FULLSCREEN_SCENE )
        sceneHeight = vidConfig.sceneHeight;
    else
        sceneHeight = vidConfig.displayHeight;
    *fullscreenHeight = sceneHeight;
}

GfxSurfaceObj *R_AssignSingleSampleDepthStencilSurface()
{
    int depthStencilWidth; // [esp+8h] [ebp-8h] BYREF
    int depthStencilHeight; // [esp+Ch] [ebp-4h] BYREF

    if (!dx.singleSampleDepthStencilSurface && dx.multiSampleCount == 1)
        dx.singleSampleDepthStencilSurface = gfxRenderTargets[R_RENDERTARGET_FRAME_BUFFER].surface.depthStencil;
    if (dx.singleSampleDepthStencilSurface)
    {
        Gfx_AddRef(dx.singleSampleDepthStencilSurface);
        return dx.singleSampleDepthStencilSurface;
    }
    R_GetFrameBufferDepthStencilRes(&depthStencilWidth, &depthStencilHeight);
    dx.singleSampleDepthStencilSurface =
        Gfx_CreateDepthStencil(depthStencilWidth, depthStencilHeight, dx.depthStencilFormat, 1);
    iassert(dx.singleSampleDepthStencilSurface);
    return dx.singleSampleDepthStencilSurface;
}

void __cdecl R_GetFrameBufferDepthStencilRes(int *depthStencilWidth, int *depthStencilHeight)
{
    *depthStencilWidth = vidConfig.displayWidth;
    *depthStencilHeight = vidConfig.displayHeight;
}

void __cdecl R_InitRenderTargetImage(
                int imageProgType,
                unsigned __int16 width,
                unsigned __int16 height,
                GfxFormat format,
                RenderTargetUsage usage,
                GfxRenderTarget *renderTarget)
{
    unsigned int renderTargetId; // [esp+0h] [ebp-4h]

    AssertUninitializedRenderTarget(renderTarget);
    if ( !width
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    1332,
                    0,
                    "%s\n\t(width) = %i",
                    "(width > 0)",
                    0) )
    {
        __debugbreak();
    }
    if ( !height
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    1333,
                    0,
                    "%s\n\t(height) = %i",
                    "(height > 0)",
                    0) )
    {
        __debugbreak();
    }
    renderTargetId = renderTarget - gfxRenderTargets;
    if ( renderTargetId >= 0x2C
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    1336,
                    0,
                    "renderTargetId doesn't index R_RENDERTARGET_COUNT\n\t%i not in [0, %i)",
                    renderTargetId,
                    44) )
    {
        __debugbreak();
    }
    renderTarget->image = Image_AllocProg(imageProgType, 6u, 0);
    if ( !renderTarget->image
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                    1339,
                    1,
                    "%s",
                    "renderTarget->image") )
    {
        __debugbreak();
    }
    Image_SetupRenderTarget(renderTarget->image, width, height, format);
    if ( usage )
        R_AssignImageToRenderTargetColor(renderTarget, renderTarget->image);
    else
        R_AssignImageToRenderTargetDepthStencil(renderTarget, renderTarget->image);
    renderTarget->width = width;
    renderTarget->height = height;
}

void __cdecl R_AssignImageToRenderTargetDepthStencil(GfxRenderTarget *renderTarget, GfxImage *image)
{
    renderTarget->surface.depthStencil = Image_GetSurface(image);
}

void __cdecl R_AssignImageToRenderTargetColor(GfxRenderTarget *renderTarget, GfxImage *image)
{
    renderTarget->surface.color = Image_GetSurface(image);
}

void __cdecl R_InitRenderTargetImage_Composite(int imageProgType, GfxRenderTarget *renderTarget)
{
    R_InitRenderTargetImage(imageProgType, 0x100u, 0x100u, GFX_FORMAT_A8R8G8B8, RENDERTARGET_USAGE_RENDER, renderTarget);
}

void __cdecl R_InitShadowmapRenderTarget(
                int imageProgType,
                unsigned __int16 tileRes,
                unsigned __int16 tileRowCount,
                GfxRenderTarget *renderTarget,
                ShadowmapRTTiling tilingMethond)
{
    unsigned __int16 totalHeight; // [esp+14h] [ebp-Ch]
    RenderTargetUsage usage; // [esp+18h] [ebp-8h]
    unsigned __int16 totalWidth; // [esp+1Ch] [ebp-4h]

    AssertUninitializedRenderTarget(renderTarget);
    if ( tilingMethond )
    {
        totalWidth = tileRowCount / 2 * tileRes;
        totalHeight = totalWidth;
    }
    else
    {
        totalWidth = tileRes;
        totalHeight = tileRowCount * tileRes;
    }
    iassert((totalWidth & (totalWidth - 1)) == 0);
    iassert((totalHeight & (totalHeight - 1)) == 0);
    usage = (RenderTargetUsage)(gfxMetrics.shadowmapBuildTechType != 2);
    R_InitAndTrackRenderTargetImage(
        imageProgType,
        totalWidth,
        totalHeight,
        gfxMetrics.shadowmapFormatPrimary,
        usage,
        renderTarget);
    if ( usage )
        renderTarget->surface.depthStencil =
            Gfx_CreateDepthStencil(totalWidth, totalHeight, gfxMetrics.shadowmapFormatSecondary, 1);
    else
        renderTarget->surface.color =
            Gfx_CreateRenderTarget(totalWidth, totalHeight, gfxMetrics.shadowmapFormatSecondary, 1);
}

void __cdecl R_InitAndTrackRenderTargetImage(
                int imageProgType,
                unsigned __int16 width,
                unsigned __int16 height,
                GfxFormat format,
                RenderTargetUsage usage,
                GfxRenderTarget *renderTarget)
{
    R_InitRenderTargetImage(imageProgType, width, height, format, usage, renderTarget);
    Image_TrackTexture(renderTarget->image, 3, format, width, height, 1);
}

// Returns the format of the engine's full-screen targets. The back buffer itself belongs to the swap chain.
GfxFormat __cdecl R_InitFrameBufferRenderTarget()
{
    const GfxFormat format = GFX_FORMAT_A8R8G8B8;
    if ( r_reflectionProbeGenerate->current.enabled )
    {
        R_InitBackBufferRenderTarget(&gfxRenderTargets[R_RENDERTARGET_8BIT_SWAPCHAIN_BACKBUFFER]);
        if ( !g_allocateMinimalResources )
            R_InitFullscreenRenderTargetImage(
                9,
                FULLSCREEN_SCENE,
                0,
                GFX_FORMAT_A16B16G16R16F,
                RENDERTARGET_USAGE_RENDER,
                &gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE]);
    }
    else
    {
        R_InitBackBufferRenderTarget(&gfxRenderTargets[R_RENDERTARGET_FRAME_BUFFER]);
        R_ShareRenderTarget(R_RENDERTARGET_FRAME_BUFFER, R_RENDERTARGET_SCENE);
        if ( !g_allocateMinimalResources )
            R_InitFullscreenRenderTargetImage(
                9,
                FULLSCREEN_SCENE,
                0,
                format,
                RENDERTARGET_USAGE_RENDER,
                &gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE]);
    }
    return format;
}

void __cdecl R_InitBackBufferRenderTarget(GfxRenderTarget *renderTarget)
{
    int depthStencilWidth; // [esp+8h] [ebp-18h] BYREF
    int depthStencilHeight; // [esp+Ch] [ebp-14h] BYREF

    iassert(renderTarget);
    renderTarget->width = vidConfig.displayWidth;
    renderTarget->height = vidConfig.displayHeight;
    renderTarget->surface.color = Gfx_Backbuffer();
    iassert(renderTarget->surface.color);
    if ( g_allocateMinimalResources )
    {
        renderTarget->surface.depthStencil = 0;
    }
    else
    {
        R_GetFrameBufferDepthStencilRes(&depthStencilWidth, &depthStencilHeight);
        renderTarget->surface.depthStencil = Gfx_CreateDepthStencil(depthStencilWidth, depthStencilHeight,
                                                                    dx.depthStencilFormat, dx.multiSampleCount);
    }
}

// A colour target that is never written, for depth-only scene passes.
void R_InitSceneNullRenderTarget_PC()
{
    dx.supportsSceneNullRenderTarget = 0;
    if ( !r_allow_null_rt->current.enabled )
        return;
    GfxSurfaceObj *nullColor = Gfx_CreateRenderTarget(gfxRenderTargets[R_RENDERTARGET_SCENE].width,
                                                      gfxRenderTargets[R_RENDERTARGET_SCENE].height,
                                                      GFX_FORMAT_NULL, dx.multiSampleCount);
    if ( nullColor )
    {
        dx.supportsSceneNullRenderTarget = 1;
        R_ShareRenderTarget_ReplaceColor(3u, 4u, nullColor);
        Gfx_Release(nullColor);
    }
}

void R_ShareRenderTarget_ReplaceColor(
    unsigned __int8 idFrom,
    unsigned __int8 idTo,
    GfxSurfaceObj *colorSurface)
{
    AssertUninitializedRenderTarget(&gfxRenderTargets[idTo]);

    gfxRenderTargets[idTo] = gfxRenderTargets[idFrom];
    gfxRenderTargets[idTo].surface.color = colorSurface;
    Gfx_AddRef(gfxRenderTargets[idTo].surface.color);
    Gfx_AddRef(gfxRenderTargets[idTo].surface.depthStencil);
}

void __cdecl R_ShutdownRenderTargets()
{
    int renderTargetId; // [esp+0h] [ebp-4h]

    for ( renderTargetId = 0; renderTargetId < 44; ++renderTargetId )
        R_ShutDownSingleRenderTarget(&gfxRenderTargets[renderTargetId]);
    dx.singleSampleDepthStencilSurface = 0;
}

void __cdecl R_ShutDownSingleRenderTarget(GfxRenderTarget *rt)
{
    if ( Sys_IsRenderThread() )
    {
        Gfx_Release(rt->surface.color);
        Gfx_Release(rt->surface.depthStencil);
    }
    else
    {
        if ( rt->surface.color )
            RB_Resource_Release(rt->surface.color);
        if ( rt->surface.depthStencil )
            RB_Resource_Release(rt->surface.depthStencil);
    }
    if ( rt->image )
        Image_Release(rt->image);
    rt->image = 0;
    rt->surface.color = 0;
    rt->surface.depthStencil = 0;
    rt->width = 0;
    rt->height = 0;
}

const char *__cdecl R_RenderTargetName(unsigned __int8 renderTargetId)
{
    return s_renderTargetNames[renderTargetId];
}

void __cdecl R_CheckExtraCamTargets()
{
    if ( g_extraCamSettings.enabled && !gfxRenderTargets[R_RENDERTARGET_MISSILE_CAM].image )
        R_InitExtraCamRenderTargets(g_extraCamSettings.width, g_extraCamSettings.height, g_extraCamSettings.location);
}

void __cdecl R_InitExtraCamRenderTargets(unsigned int width, unsigned int height, int location)
{
    g_extraCamSettings.enabled = 1;
    g_extraCamSettings.width = width;
    g_extraCamSettings.height = height;
    g_extraCamSettings.location = location;
    // the frame buffer's format
    const GfxFormat format = r_reflectionProbeGenerate->current.enabled ? GFX_FORMAT_A16B16G16R16F : GFX_FORMAT_A8R8G8B8;
    R_InitSizedRenderTargetImage(
        20,
        width,
        height,
        0,
        format,
        RENDERTARGET_USAGE_RENDER,
        &gfxRenderTargets[R_RENDERTARGET_MISSILE_CAM]);
    R_InitSizedRenderTargetImage(21, width, height, 0, GFX_FORMAT_R32F, RENDERTARGET_USAGE_RENDER, &gfxRenderTargets[R_RENDERTARGET_FLOAT_Z_MISSILE_CAM]);
}

void R_InitSizedRenderTargetImage(
    int imageProgType,
    int fullscreenWidth,
    int fullscreenHeight,
    char picmip,
    GfxFormat format,
    RenderTargetUsage usage,
    GfxRenderTarget *renderTarget)
{
    unsigned __int16 v9; // [esp+0h] [ebp-20h]
    unsigned __int16 v10; // [esp+4h] [ebp-1Ch]

    if (fullscreenWidth >> picmip > 1)
        v10 = fullscreenWidth >> picmip;
    else
        v10 = 1;
    if (fullscreenHeight >> picmip > 1)
        v9 = fullscreenHeight >> picmip;
    else
        v9 = 1;
    R_InitRenderTargetImage(imageProgType, v10, v9, format, usage, renderTarget);
    if (usage == RENDERTARGET_USAGE_RENDER_SHARE_SCENE)
    {
        if (!gfxRenderTargets[R_RENDERTARGET_SCENE].surface.depthStencil
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                1390,
                0,
                "%s",
                "gfxRenderTargets[R_RENDERTARGET_SCENE].surface.depthStencil"))
        {
            __debugbreak();
        }
        renderTarget->surface.depthStencil = gfxRenderTargets[R_RENDERTARGET_SCENE].surface.depthStencil;
        Gfx_AddRef(renderTarget->surface.depthStencil);
        if (!gfxRenderTargets[R_RENDERTARGET_SCENE].surface.color
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_rendertarget.cpp",
                1394,
                0,
                "%s",
                "gfxRenderTargets[R_RENDERTARGET_SCENE].surface.color"))
        {
            __debugbreak();
        }
        renderTarget->surface.color = gfxRenderTargets[R_RENDERTARGET_SCENE].surface.color;
        Gfx_AddRef(renderTarget->surface.color);
    }
    else if (usage == RENDERTARGET_USAGE_RENDER)
    {
        renderTarget->surface.depthStencil =
            Gfx_CreateDepthStencil(fullscreenWidth, fullscreenHeight, dx.depthStencilFormat, 1);
    }
}

void __cdecl R_ShutdownExtraCamRenderTargets()
{
    g_extraCamSettings.enabled = 0;
    R_ShutDownSingleRenderTarget(&gfxRenderTargets[R_RENDERTARGET_MISSILE_CAM]);
    R_ShutDownSingleRenderTarget(&gfxRenderTargets[R_RENDERTARGET_FLOAT_Z_MISSILE_CAM]);
}

void R_InitUI3DRenderTarget(
    unsigned __int16 width,
    unsigned __int16 height,
    int location,
    bool allocatePingPongBuffer)
{

    R_InitSizedRenderTargetImage(
        18,
        width,
        height,
        0,
        GFX_FORMAT_A8R8G8B8,
        RENDERTARGET_USAGE_RENDER,
        &gfxRenderTargets[R_RENDERTARGET_UI3D]);
    if (allocatePingPongBuffer)
        R_InitSizedRenderTargetImage(
            19,
            width,
            height,
            0,
            GFX_FORMAT_A8R8G8B8,
            RENDERTARGET_USAGE_RENDER,
            &gfxRenderTargets[R_RENDERTARGET_UI3D_PING_PONG]);
}

void __cdecl R_ShutdownUI3DRenderTarget(bool freePingPongBuffer)
{
    if (freePingPongBuffer)
        R_ShutDownSingleRenderTarget(&gfxRenderTargets[R_RENDERTARGET_UI3D_PING_PONG]);
    R_ShutDownSingleRenderTarget(&gfxRenderTargets[R_RENDERTARGET_UI3D]);
}
