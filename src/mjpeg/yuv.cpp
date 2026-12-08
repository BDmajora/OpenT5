#include "yuv.h"

#include <vector>

#include <gfx_d3d/r_device.h>
#include <gfx_d3d/r_dvars.h>
#include <gfx_d3d/r_init.h>
#include <gfx_d3d/rb_logfile.h>
#include <qcommon/common.h>
#include <qcommon/threads.h>
#include <gfx_d3d/rb_resource.h>
#include <gfx_d3d/rb_backend.h>
#include <gfx_d3d/r_state_utils.h>

const unsigned __int8 g_vs30_mjpeg_shader_vtx[172] =
{
  0u,
  3u,
  254u,
  255u,
  254u,
  255u,
  22u,
  0u,
  67u,
  84u,
  65u,
  66u,
  28u,
  0u,
  0u,
  0u,
  35u,
  0u,
  0u,
  0u,
  0u,
  3u,
  254u,
  255u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  1u,
  0u,
  0u,
  28u,
  0u,
  0u,
  0u,
  118u,
  115u,
  95u,
  51u,
  95u,
  48u,
  0u,
  77u,
  105u,
  99u,
  114u,
  111u,
  115u,
  111u,
  102u,
  116u,
  32u,
  40u,
  82u,
  41u,
  32u,
  72u,
  76u,
  83u,
  76u,
  32u,
  83u,
  104u,
  97u,
  100u,
  101u,
  114u,
  32u,
  67u,
  111u,
  109u,
  112u,
  105u,
  108u,
  101u,
  114u,
  32u,
  57u,
  46u,
  50u,
  57u,
  46u,
  57u,
  53u,
  50u,
  46u,
  51u,
  49u,
  49u,
  49u,
  0u,
  31u,
  0u,
  0u,
  2u,
  0u,
  0u,
  0u,
  128u,
  0u,
  0u,
  15u,
  144u,
  31u,
  0u,
  0u,
  2u,
  5u,
  0u,
  0u,
  128u,
  1u,
  0u,
  15u,
  144u,
  31u,
  0u,
  0u,
  2u,
  0u,
  0u,
  0u,
  128u,
  0u,
  0u,
  15u,
  224u,
  31u,
  0u,
  0u,
  2u,
  5u,
  0u,
  0u,
  128u,
  1u,
  0u,
  3u,
  224u,
  1u,
  0u,
  0u,
  2u,
  0u,
  0u,
  15u,
  224u,
  0u,
  0u,
  228u,
  144u,
  1u,
  0u,
  0u,
  2u,
  1u,
  0u,
  3u,
  224u,
  1u,
  0u,
  228u,
  144u,
  255u,
  255u,
  0u,
  0u
};

const unsigned __int8 g_ps30_mjpeg_shader_yuv[496] =
{
  0u,
  3u,
  255u,
  255u,
  254u,
  255u,
  33u,
  0u,
  67u,
  84u,
  65u,
  66u,
  28u,
  0u,
  0u,
  0u,
  79u,
  0u,
  0u,
  0u,
  0u,
  3u,
  255u,
  255u,
  1u,
  0u,
  0u,
  0u,
  28u,
  0u,
  0u,
  0u,
  0u,
  1u,
  0u,
  0u,
  72u,
  0u,
  0u,
  0u,
  48u,
  0u,
  0u,
  0u,
  3u,
  0u,
  0u,
  0u,
  1u,
  0u,
  2u,
  0u,
  56u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  116u,
  101u,
  120u,
  73u,
  110u,
  0u,
  171u,
  171u,
  4u,
  0u,
  12u,
  0u,
  1u,
  0u,
  1u,
  0u,
  1u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  112u,
  115u,
  95u,
  51u,
  95u,
  48u,
  0u,
  77u,
  105u,
  99u,
  114u,
  111u,
  115u,
  111u,
  102u,
  116u,
  32u,
  40u,
  82u,
  41u,
  32u,
  72u,
  76u,
  83u,
  76u,
  32u,
  83u,
  104u,
  97u,
  100u,
  101u,
  114u,
  32u,
  67u,
  111u,
  109u,
  112u,
  105u,
  108u,
  101u,
  114u,
  32u,
  57u,
  46u,
  50u,
  57u,
  46u,
  57u,
  53u,
  50u,
  46u,
  51u,
  49u,
  49u,
  49u,
  0u,
  81u,
  0u,
  0u,
  5u,
  0u,
  0u,
  15u,
  160u,
  70u,
  246u,
  130u,
  66u,
  0u,
  0u,
  128u,
  65u,
  145u,
  141u,
  0u,
  67u,
  94u,
  186u,
  199u,
  65u,
  81u,
  0u,
  0u,
  5u,
  1u,
  0u,
  15u,
  160u,
  129u,
  128u,
  128u,
  59u,
  240u,
  103u,
  148u,
  66u,
  111u,
  146u,
  187u,
  66u,
  33u,
  48u,
  23u,
  194u,
  81u,
  0u,
  0u,
  5u,
  2u,
  0u,
  15u,
  160u,
  0u,
  0u,
  224u,
  66u,
  0u,
  0u,
  0u,
  67u,
  70u,
  182u,
  145u,
  65u,
  129u,
  128u,
  128u,
  58u,
  81u,
  0u,
  0u,
  5u,
  3u,
  0u,
  15u,
  160u,
  0u,
  0u,
  128u,
  63u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  0u,
  31u,
  0u,
  0u,
  2u,
  5u,
  0u,
  0u,
  128u,
  0u,
  0u,
  3u,
  144u,
  31u,
  0u,
  0u,
  2u,
  0u,
  0u,
  0u,
  144u,
  0u,
  8u,
  15u,
  160u,
  66u,
  0u,
  0u,
  3u,
  0u,
  0u,
  15u,
  128u,
  0u,
  0u,
  228u,
  144u,
  0u,
  8u,
  228u,
  160u,
  4u,
  0u,
  0u,
  4u,
  0u,
  0u,
  8u,
  128u,
  0u,
  0u,
  0u,
  128u,
  0u,
  0u,
  0u,
  160u,
  0u,
  0u,
  85u,
  160u,
  4u,
  0u,
  0u,
  4u,
  0u,
  0u,
  8u,
  128u,
  0u,
  0u,
  85u,
  128u,
  0u,
  0u,
  170u,
  160u,
  0u,
  0u,
  255u,
  128u,
  4u,
  0u,
  0u,
  4u,
  0u,
  0u,
  8u,
  128u,
  0u,
  0u,
  170u,
  128u,
  0u,
  0u,
  255u,
  160u,
  0u,
  0u,
  255u,
  128u,
  5u,
  0u,
  0u,
  3u,
  0u,
  8u,
  1u,
  128u,
  0u,
  0u,
  255u,
  128u,
  1u,
  0u,
  0u,
  160u,
  5u,
  0u,
  0u,
  3u,
  0u,
  0u,
  10u,
  128u,
  0u,
  0u,
  85u,
  128u,
  1u,
  0u,
  164u,
  160u,
  4u,
  0u,
  0u,
  4u,
  0u,
  0u,
  2u,
  128u,
  0u,
  0u,
  0u,
  128u,
  1u,
  0u,
  255u,
  160u,
  0u,
  0u,
  85u,
  129u,
  4u,
  0u,
  0u,
  4u,
  0u,
  0u,
  1u,
  128u,
  0u,
  0u,
  0u,
  128u,
  2u,
  0u,
  0u,
  160u,
  0u,
  0u,
  255u,
  129u,
  4u,
  0u,
  0u,
  4u,
  0u,
  0u,
  1u,
  128u,
  0u,
  0u,
  170u,
  128u,
  2u,
  0u,
  170u,
  161u,
  0u,
  0u,
  0u,
  128u,
  4u,
  0u,
  0u,
  4u,
  0u,
  0u,
  2u,
  128u,
  0u,
  0u,
  170u,
  128u,
  2u,
  0u,
  0u,
  160u,
  0u,
  0u,
  85u,
  128u,
  2u,
  0u,
  0u,
  3u,
  0u,
  0u,
  3u,
  128u,
  0u,
  0u,
  228u,
  128u,
  2u,
  0u,
  85u,
  160u,
  5u,
  0u,
  0u,
  3u,
  0u,
  8u,
  6u,
  128u,
  0u,
  0u,
  196u,
  128u,
  2u,
  0u,
  255u,
  160u,
  1u,
  0u,
  0u,
  2u,
  0u,
  8u,
  8u,
  128u,
  3u,
  0u,
  0u,
  160u,
  255u,
  255u,
  0u,
  0u
};


// *WARNING* One or more selections were skipped as they could not be interpreted as c data


struct //$9B0FD635EC932744DEFCA28AAEF2899C // sizeof=0x3C
{                                       // XREF: .data:_unnamed_type_yuv_globals_ yuv_globals/r
    bool init;                          // XREF: yuv_init_internal(void):loc_9B46DF/w
    bool lost_device;                   // XREF: yuv_lost_device(void)+15/w
    bool double_buffer;                 // XREF: yuv_init_internal(void)+1BC/r
    // padding byte

    int frame;                          // XREF: yuv_init(int,int,bool)+2A/w
    int width;                          // XREF: yuv_init_internal(void)+9/r
    int height;                         // XREF: yuv_init_internal(void)+11/r
                                        // yuv_init(int,int,bool)+1C/w ...
    unsigned __int8 *outY;              // XREF: yuv_init_internal(void)+40/w
    unsigned __int8 *outU;              // XREF: yuv_init_internal(void)+83/w
    unsigned __int8 *outV;              // XREF: yuv_init_internal(void)+D9/w
                                        // yuv_init_internal(void)+F5/r ...
    GfxTextureObj *renderTarget1;   // XREF: yuv_init_internal(void)+13F/o
    GfxTextureObj *renderTarget2;   // XREF: yuv_init_internal(void)+207/o
    GfxTextureObj *srcTexture;      // XREF: yuv_init_internal(void)+2BE/o
    GfxSurfaceObj *readback;        // CPU copy of a converted frame
    GfxShaderObj *pixelShader; // XREF: yuv_init_internal(void)+95F/o
    GfxShaderObj *vertexShader;
    GfxBufferObj *vertexBuffer;
    GfxVertexLayoutObj *vertexDeclaration;
} yuv_globals;

// The conversion shaders are stored as bytes; the device takes SM3 tokens.
static GfxShaderObj *yuv_create_shader(rhi::ShaderStage stage, const unsigned __int8 *code, size_t bytes)
{
    std::vector<uint32_t> tokens(bytes / sizeof(uint32_t));
    memcpy(tokens.data(), code, tokens.size() * sizeof(uint32_t));
    return Gfx_CreateShader(stage, tokens.data(),
                            static_cast<uint32_t>(rhi::DxsoByteLength(tokens.data(), tokens.size())));
}

static GfxTextureObj *yuv_create_target(int width, int height)
{
    return Gfx_CreateTexture(rhi::TextureType::Tex2D, width, height, 1, 1, GFX_FORMAT_A8R8G8B8, GFX_USAGE_RENDERTARGET,
                             "video capture");
}

void __cdecl yuv_init_internal()
{
    // position (x, y, z, w) and texture coordinate of a full screen quad, as a fan
    static const float quad[4][6] = {
        { -1.0f, -1.0f, 0.0f, 1.0f, 0.0f, 1.0f },
        { 1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f },
        { 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f },
        { -1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f },
    };
    static const GfxVertexElement elements[2] = {
        { 0, 0, rhi::VertexFormat::Float4, GFX_DECLUSAGE_POSITION, 0 },
        { 0, 16, rhi::VertexFormat::Float2, GFX_DECLUSAGE_TEXCOORD, 0 },
    };
    const int width = yuv_globals.width;
    const int height = yuv_globals.height;

    yuv_globals.outY = (unsigned __int8 *)operator new[](width * (height + 16));
    memset(yuv_globals.outY, 0, width * (height + 16));
    yuv_globals.outU = (unsigned __int8 *)operator new[](width * (height + 16) / 4);
    memset(yuv_globals.outU, 0, width * (height + 16) / 4);
    yuv_globals.outV = (unsigned __int8 *)operator new[](width * (height + 16) / 4);
    memset(yuv_globals.outV, 0, width * (height + 16) / 4);
    yuv_globals.renderTarget1 = yuv_create_target(width, height);
    if ( yuv_globals.double_buffer )
        yuv_globals.renderTarget2 = yuv_create_target(width, height);
    yuv_globals.srcTexture = yuv_create_target(width, height);
    yuv_globals.readback = Gfx_CreateReadbackSurface(width, height, GFX_FORMAT_A8R8G8B8);
    yuv_globals.vertexBuffer = Gfx_CreateVertexBuffer(sizeof(quad), 0, quad);
    yuv_globals.vertexDeclaration = Gfx_CreateVertexLayout(elements, ARRAY_COUNT(elements));
    yuv_globals.vertexShader = yuv_create_shader(rhi::ShaderStage::Vertex, g_vs30_mjpeg_shader_vtx,
                                                 sizeof(g_vs30_mjpeg_shader_vtx));
    yuv_globals.pixelShader = yuv_create_shader(rhi::ShaderStage::Pixel, g_ps30_mjpeg_shader_yuv,
                                                sizeof(g_ps30_mjpeg_shader_yuv));
    yuv_globals.init = 1;
}

void __cdecl yuv_init(int width, int height, bool double_buffer)
{
    if ( !yuv_globals.init )
    {
        yuv_globals.width = width;
        yuv_globals.height = height;
        yuv_globals.double_buffer = double_buffer;
        yuv_globals.frame = 0;
        if ( Sys_IsRenderThread() )
        {
            yuv_init_internal();
        }
        else
        {
            RB_Resource_Callback(yuv_init_internal);
            RB_Resource_Flush();
        }
    }
}

char __cdecl yuv_encode_frame()
{
    if ( !yuv_globals.init )
        return 0;
    Gfx_CopySurface(gfxRenderTargets[R_RENDERTARGET_FRAME_BUFFER].surface.color, nullptr,
                    Gfx_TextureSurface(yuv_globals.srcTexture, 0, 0), nullptr, false);

    // with two targets the frame converted now is read back next frame
    GfxTextureObj *drawTarget = yuv_globals.renderTarget1;
    if ( yuv_globals.double_buffer && (yuv_globals.frame & 1) == 0 )
        drawTarget = yuv_globals.renderTarget2;

    rhi::SamplerDesc sampler;
    sampler.mipFilter = rhi::MipFilter::None;
    sampler.addressU = sampler.addressV = sampler.addressW = rhi::AddressMode::Clamp;
    const rhi::StencilFaceState face;
    Gfx_BeginScene();
    Gfx_SetDepthStencil(nullptr);
    Gfx_SetRenderTarget(0, Gfx_TextureSurface(drawTarget, 0, 0));
    Gfx_SetBlend(false, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendOp::Add, rhi::BlendFactor::One,
                 rhi::BlendFactor::Zero, rhi::BlendOp::Add);
    Gfx_SetColorWriteMask(0xF);
    Gfx_SetAlphaTest(false, rhi::CompareFunc::Always, 0);
    Gfx_SetDepth(false, false, rhi::CompareFunc::Always);
    Gfx_SetStencil(false, false, face, face, 0xFF, 0xFF);
    Gfx_SetCull(rhi::CullMode::None);
    Gfx_SetScissorEnable(false);
    Gfx_SetTexture(0, yuv_globals.srcTexture);
    Gfx_SetSampler(0, sampler);
    Gfx_SetVertexShader(yuv_globals.vertexShader);
    Gfx_SetPixelShader(yuv_globals.pixelShader);
    Gfx_SetVertexLayout(yuv_globals.vertexDeclaration);
    Gfx_SetStream(0, yuv_globals.vertexBuffer, 0, 24);
    Gfx_Draw(rhi::PrimitiveTopology::TriangleFan, 0, 2);

    if ( yuv_globals.double_buffer && !yuv_globals.frame )
    {
        memset(yuv_globals.outY, 0, yuv_globals.height * yuv_globals.width);
        memset(yuv_globals.outU, 0, yuv_globals.height * yuv_globals.width / 4);
        memset(yuv_globals.outV, 0, yuv_globals.height * yuv_globals.width / 4);
    }
    else
    {
        GfxTextureObj *readTarget = yuv_globals.renderTarget1;
        if ( yuv_globals.double_buffer && (yuv_globals.frame & 1) != 0 )
            readTarget = yuv_globals.renderTarget2;
        uint32_t pitch = 0;
        const unsigned __int8 *pixels = nullptr;
        if ( Gfx_ReadSurface(Gfx_TextureSurface(readTarget, 0, 0), yuv_globals.readback) )
            pixels = (const unsigned __int8 *)Gfx_LockSurface(yuv_globals.readback, &pitch);
        if ( pixels )
        {
            unsigned __int8 *outY = yuv_globals.outY;
            unsigned __int8 *outU = yuv_globals.outU;
            unsigned __int8 *outV = yuv_globals.outV;
            const int width = yuv_globals.width;
            const int height = yuv_globals.height;
            for ( int row = 0; row < height; row += 2 )
            {
                for ( int col = 0; col < width; col += 2 )
                {
                    const unsigned __int8 *pixel1 = &pixels[4 * col + (size_t)pitch * row];
                    const unsigned __int8 *pixel3 = &pixels[4 * col + (size_t)pitch * (row + 1)];
                    outY[col + width * row] = pixel1[2];
                    outY[col + 1 + width * row] = pixel1[6];
                    outY[col + width * (row + 1)] = pixel3[2];
                    outY[col + 1 + width * (row + 1)] = pixel3[6];
                    *outU++ = pixel3[5] + pixel3[1] + pixel1[5] + pixel1[1];
                    *outV++ = pixel3[4] + *pixel3 + pixel1[4] + *pixel1;
                }
            }
            Gfx_UnlockSurface(yuv_globals.readback);
        }
    }
    R_InitCmdBufState(&gfxCmdBufState);
    ++yuv_globals.frame;
    return 1;
}

void __cdecl yuv_get_buffers(unsigned __int8 **y, unsigned __int8 **u, unsigned __int8 **v)
{
    *y = yuv_globals.outY;
    *u = yuv_globals.outU;
    *v = yuv_globals.outV;
}

void __cdecl yuv_shutdown_internal()
{
    operator delete[](yuv_globals.outY);
    operator delete[](yuv_globals.outU);
    operator delete[](yuv_globals.outV);
    Gfx_Release(yuv_globals.renderTarget1);
    Gfx_Release(yuv_globals.renderTarget2);
    Gfx_Release(yuv_globals.srcTexture);
    Gfx_Release(yuv_globals.readback);
    Gfx_Release(yuv_globals.pixelShader);
    Gfx_Release(yuv_globals.vertexShader);
    Gfx_Release(yuv_globals.vertexBuffer);
    Gfx_Release(yuv_globals.vertexDeclaration);
    yuv_globals.renderTarget1 = nullptr;
    yuv_globals.renderTarget2 = nullptr;
    yuv_globals.srcTexture = nullptr;
    yuv_globals.readback = nullptr;
    yuv_globals.pixelShader = nullptr;
    yuv_globals.vertexShader = nullptr;
    yuv_globals.vertexBuffer = nullptr;
    yuv_globals.vertexDeclaration = nullptr;
    yuv_globals.init = 0;
}

void __cdecl yuv_shutdown()
{
    if ( yuv_globals.init )
    {
        if ( Sys_IsRenderThread() )
        {
            yuv_shutdown_internal();
        }
        else
        {
            RB_Resource_Callback(yuv_shutdown_internal);
            RB_Resource_Flush();
        }
    }
}

void __cdecl yuv_lost_device()
{
    if ( yuv_globals.init )
    {
        yuv_shutdown();
        yuv_globals.lost_device = 1;
    }
}

void __cdecl yuv_recover_device()
{
    if ( yuv_globals.lost_device )
    {
        yuv_init(yuv_globals.width, yuv_globals.height, yuv_globals.double_buffer);
        yuv_globals.lost_device = 0;
    }
}

