#include "r_state_utils.h"
#include "rb_state.h"
#include <universal/assertive.h>
#include "r_state.h"
#include "r_dvars.h"
#include "rb_logfile.h"
#include "r_init.h"
#include "r_draw_material.h"
#include "r_foliage.h"
#include "r_material_load_obj.h"

void __cdecl R_InitCmdBufSourceState(GfxCmdBufSourceState *source, const GfxCmdBufInput *input, int cameraView)
{
    float *v3; // eax
    unsigned int constant; // [esp+Ch] [ebp-4h]

    if (!source
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state_utils.cpp", 33, 0, "%s", "source"))
    {
        __debugbreak();
    }
    if (!input
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state_utils.cpp", 34, 0, "%s", "input"))
    {
        __debugbreak();
    }
    memset((unsigned __int8 *)source, 0, sizeof(GfxCmdBufSourceState));
    memcpy(&source->input, input, sizeof(source->input));
    for (constant = 0; constant < 0xC5; ++constant)
    {
        if (input == &gfxCmdBufInput || s_codeConstUpdateFreq[constant] != MTL_UPDATE_RARELY || constant < 0x2F)
        {
            source->input.consts[constant][0] = FLT_MAX;
            v3 = source->input.consts[constant];
            v3[1] = FLT_MAX;
            v3[2] = FLT_MAX;
            v3[3] = 0.0f;
        }
        else
        {
            source->constVersions[constant] = 1;
        }
    }
    if (source->shadowableLightForShadowLookupMatrix
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state_utils.cpp",
            68,
            1,
            "%s",
            "source->shadowableLightForShadowLookupMatrix == PRIMARY_LIGHT_NONE"))
    {
        __debugbreak();
    }
    source->skinnedPlacement.base.quat[3] = 1.0f;
    source->skinnedPlacement.scale = 1.0f;
    source->cameraView = cameraView;
}

void __cdecl R_InitCmdBufState(GfxCmdBufState *state)
{
    unsigned int samplerIndex; // [esp+14h] [ebp-Ch]
    unsigned int forceSamplerState; // [esp+1Ch] [ebp-4h]

    if ( !state
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state_utils.cpp", 131, 0, "%s", "state") )
    {
        __debugbreak();
    }
    memset(state->refSamplerState, 0, sizeof(GfxCmdBufState));
    state->depthRangeType = GFX_DEPTH_RANGE_FULL;
    state->depthRangeNear = 0.0f;
    state->depthRangeFar = 1.0f;
    state->renderTargetId = 0;
    R_SetDefaultStateBits(state->activeStateBits);
    R_SetDefaultStateBits(state->refStateBits);
    R_SetCompleteState(state->activeStateBits);
    forceSamplerState = R_DecodeSamplerState(1u);
    for ( samplerIndex = 0; samplerIndex < 0x10; ++samplerIndex )
    {
        R_HW_ForceSamplerState(samplerIndex, forceSamplerState);
        state->refSamplerState[samplerIndex] = 1;
        state->samplerState[samplerIndex] = forceSamplerState;
    }
    state->prim.vertexDecl = (GfxVertexLayoutObj *)-1;
    state->pixelShader = (const MaterialPixelShader *)-1;
    state->prim.viewStats = state->prim.frameStats.viewStats;
}

// The decoded sampler state holds the anisotropy level in the low byte, then the min, mag and mip filters (0 none,
// 1 point, 2 linear, 3 anisotropic) and the three address modes (1 wrap, 2 mirror, 3 clamp), as R_DecodeSamplerState
// and R_SetTexFilter build it.
void __cdecl R_HW_ForceSamplerState(unsigned int samplerIndex, unsigned int samplerState)
{
    const unsigned int minFilter = (samplerState >> 8) & 0xF;
    const unsigned int magFilter = (samplerState >> 12) & 0xF;
    const unsigned int mipFilter = (samplerState >> 16) & 0xF;
    const auto address = [](unsigned int mode) {
        return mode == 2 ? rhi::AddressMode::Mirror : mode == 3 ? rhi::AddressMode::Clamp : rhi::AddressMode::Wrap;
    };

    rhi::SamplerDesc desc;
    desc.minFilter = minFilter <= 1 ? rhi::Filter::Point : rhi::Filter::Linear;
    desc.magFilter = magFilter <= 1 ? rhi::Filter::Point : rhi::Filter::Linear;
    desc.mipFilter = mipFilter == 0 ? rhi::MipFilter::None : mipFilter == 1 ? rhi::MipFilter::Point : rhi::MipFilter::Linear;
    desc.addressU = address((samplerState >> 20) & 3);
    desc.addressV = address((samplerState >> 22) & 3);
    desc.addressW = address((samplerState >> 24) & 3);
    if ( (minFilter == 3 || magFilter == 3) && (samplerState & 0xFF) > 1 )
        desc.maxAnisotropy = samplerState & 0xFF;
    Gfx_SetSampler(samplerIndex, desc);
}

unsigned int __cdecl R_DecodeSamplerState(unsigned __int8 samplerState)
{
    unsigned int tableIndex; // [esp+0h] [ebp-8h]

    tableIndex = samplerState & 0x1F;
    if (tableIndex >= 0x18
        && !Assert_MyHandler(
            "c:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.h",
            2421,
            0,
            "tableIndex doesn't index ARRAY_COUNT(s_decodeSamplerFilterState)\n\t%i not in [0, %i)",
            tableIndex,
            24))
    {
        __debugbreak();
    }
    return s_decodeSamplerFilterState[tableIndex]
        | 0x1500000
        | ((samplerState & 0x20) << 16)
        | ((samplerState & 0x40) << 17)
        | ((samplerState & 0x80) << 18);
}

void __cdecl R_SetDefaultStateBits(unsigned int *stateBits)
{
    *stateBits = 0;
    stateBits[1] = 0;
    *stateBits |= 0x800u;
    *stateBits |= 0x18000000u;
    *stateBits |= 0x4000u;
    *stateBits = *stateBits;
    *stateBits = *stateBits;
    stateBits[1] |= 2u;
    stateBits[1] = stateBits[1];
}

void __cdecl R_InitCmdBufSamplerState(GfxCmdBufState *state)
{
    unsigned int samplerIndex; // [esp+8h] [ebp-Ch]
    unsigned int forceSamplerState; // [esp+10h] [ebp-4h]

    iassert(state);

    forceSamplerState = R_DecodeSamplerState(1);
    for (samplerIndex = 0; samplerIndex < 0x10; ++samplerIndex)
    {
        R_HW_ForceSamplerState(samplerIndex, forceSamplerState);
        state->refSamplerState[samplerIndex] = 1;
        state->samplerState[samplerIndex] = forceSamplerState;
    }
}

GfxCmdBufSourceState *__cdecl R_GetActiveWorldMatrix(GfxCmdBufSourceState *source)
{
    R_WorldMatrixChanged(source);
    return source;
}

void __cdecl R_WorldMatrixChanged(GfxCmdBufSourceState *source)
{
    ++source->matrixVersions[0];
    ++source->matrixVersions[3];
    ++source->matrixVersions[5];
    ++source->matrixVersions[7];

    source->constVersions[CONST_SRC_CODE_WORLD_MATRIX] = source->matrixVersions[0];
}

void __cdecl R_Set2D(GfxCmdBufSourceState *source)
{
    GfxViewport viewport; // [esp+10h] [ebp-10h] BYREF

    if (source->viewMode != VIEW_MODE_2D)
    {
        PROF_SCOPED("R_Set2D");
        source->viewMode = VIEW_MODE_2D;
        source->viewportIsDirty = 1;
        source->eyeOffset[0] = 0.0f;
        source->eyeOffset[1] = 0.0f;
        source->eyeOffset[2] = 0.0f;
        source->eyeOffset[3] = 1.0f;
        R_GetViewport(source, &viewport);
        R_CmdBufSet2D(source, &viewport);
        R_GetViewport(source, &viewport);
        R_CmdBufSet2D(source, &viewport);
    }
}

// local variable allocation has failed, the output may be wrong!
void    R_CmdBufSet2D(GfxCmdBufSourceState *source, GfxViewport *viewport)
{
    // kcod4
    GfxViewParms *v2; // ebp
    float v3[16]; // [esp-8h] [ebp-9Ch] BYREF
    GfxMatrix identity_52; // [esp+38h] [ebp-5Ch] BYREF
    GfxViewParms *transform_56; // [esp+7Ch] [ebp-18h]
    float transform_60; // [esp+80h] [ebp-14h]
    float v7; // [esp+84h] [ebp-10h]
    GfxViewParms *viewParms; // [esp+88h] [ebp-Ch]
    float invHeight; // [esp+8Ch] [ebp-8h]
    float retaddr; // [esp+94h] [ebp+0h]

    //viewParms = v2;
    //invHeight = retaddr;
    iassert(viewport->width > 0);
    iassert(viewport->height > 0);
    
    v7 = 1.0 / (double)viewport->width;
    transform_60 = 1.0 / (double)viewport->height;
    transform_56 = &source->viewParms;
    memset((unsigned __int8 *)&identity_52, 0, sizeof(identity_52));
    identity_52.m[0][0] = v7 * 2.0;
    identity_52.m[1][1] = transform_60 * -2.0;
    identity_52.m[3][0] = -1.0 - v7;
    identity_52.m[3][1] = transform_60 + 1.0;
    identity_52.m[3][2] = 1.0;
    identity_52.m[3][3] = 1.0;
    R_MatrixIdentity44((float (*)[4])v3);
    R_MatrixIdentity44(transform_56->viewMatrix.m);
    memcpy(&transform_56->projectionMatrix, &identity_52, sizeof(transform_56->projectionMatrix));
    memcpy(&transform_56->viewProjectionMatrix, &identity_52, sizeof(transform_56->viewProjectionMatrix));
    memset(
        (unsigned __int8 *)&transform_56->inverseViewProjectionMatrix,
        0,
        sizeof(transform_56->inverseViewProjectionMatrix));
    ++source->matrixVersions[1];
    ++source->matrixVersions[2];
    ++source->matrixVersions[4];

    memcpy(R_GetActiveWorldMatrix(source), v3, 0x40u); // audit:size-ok one 4x4 float matrix (the helper is typed as the state)
}

void __cdecl R_MatrixIdentity44(float (*out)[4])
{
    iassert(out);
    memcpy(out, g_identityMatrix44, 0x40u);
}

void __cdecl R_CmdBufSet3D(GfxCmdBufSourceState *source)
{
  GfxCmdBufSourceState *worldMatrix; // [esp+Ch] [ebp-4h]

  ++source->matrixVersions[1];
  ++source->matrixVersions[2];
  ++source->matrixVersions[4];
  worldMatrix = R_GetActiveWorldMatrix(source);
  R_MatrixIdentity44((float (*)[4])worldMatrix);
  worldMatrix->matrices.matrix[0].m[3][0] = worldMatrix->matrices.matrix[0].m[3][0] - source->eyeOffset[0];
  worldMatrix->matrices.matrix[0].m[3][1] = worldMatrix->matrices.matrix[0].m[3][1] - source->eyeOffset[1];
  worldMatrix->matrices.matrix[0].m[3][2] = worldMatrix->matrices.matrix[0].m[3][2] - source->eyeOffset[2];
}

void __cdecl R_Set3D(GfxCmdBufSourceState *source)
{
    iassert(source->viewParms3D);

    if (source->viewMode != VIEW_MODE_3D)
    {
        PROF_SCOPED("R_Set3D");
        source->viewMode = VIEW_MODE_3D;
        memcpy(&source->viewParms, source->viewParms3D, sizeof(source->viewParms));
        if (source->viewParms.origin[3] == 0.0)
        {
            source->eyeOffset[0] = 0.0f;
            source->eyeOffset[1] = 0.0f;
            source->eyeOffset[2] = 0.0f;
        }
        else
        {
            source->eyeOffset[0] = source->viewParms.origin[0];
            source->eyeOffset[1] = source->viewParms.origin[1];
            source->eyeOffset[2] = source->viewParms.origin[2];
        }
        source->eyeOffset[3] = 1.0f;
        R_CmdBufSet3D(source);
        UpdateVPosToWorld(source);
    }
}

void __cdecl R_BeginView(GfxCmdBufSourceState *source, const GfxSceneDef *sceneDef, const GfxViewParms *viewParms)
{
    source->sceneDef = *sceneDef;
    source->viewParms3D = viewParms;
    source->skinnedPlacement.base.origin[0] = sceneDef->viewOffset[0];
    source->skinnedPlacement.base.origin[1] = sceneDef->viewOffset[1];
    source->skinnedPlacement.base.origin[2] = sceneDef->viewOffset[2];
    source->viewMode = VIEW_MODE_NONE;
    R_Set3D(source);
    source->materialTime = 0.0f;
    source->destructibleBurnAmount = 0.0f;
    source->destructibleFadeAmount = 0.0f;
    source->wetness = 0.0f;
    R_SetGameTime(source, source->sceneDef.floatTime);
    R_DeriveNearPlaneConstantsForView(source);
}

void __cdecl R_DeriveNearPlaneConstantsForView(GfxCmdBufSourceState *source)
{
    const GfxViewParms *viewParms = &source->viewParms;
    const GfxMatrix *mtx = &viewParms->inverseViewProjectionMatrix;

    iassert(fabs(mtx->m[0][3]) < 1.0e-5f * mtx->m[3][3]);
    iassert(fabs(mtx->m[1][3]) < 1.0e-5f * mtx->m[3][3]);
    iassert(mtx->m[3][3] != 0);

    float scale = 1.0 / source->viewParms.inverseViewProjectionMatrix.m[3][3];

    R_SetCodeConstant(source,
        CONST_SRC_CODE_NEARPLANE_ORG,
    (scale * source->viewParms.inverseViewProjectionMatrix.m[3][0]) - source->viewParms.origin[0],
    (scale * source->viewParms.inverseViewProjectionMatrix.m[3][1]) - source->viewParms.origin[1],
    (scale * source->viewParms.inverseViewProjectionMatrix.m[3][2]) - source->viewParms.origin[2],
    0.0f
    );

    float scale2 = scale + scale;

    R_SetCodeConstant(
        source,
        CONST_SRC_CODE_NEARPLANE_DX,
        scale2 * source->viewParms.inverseViewProjectionMatrix.m[0][0],
        scale2 * source->viewParms.inverseViewProjectionMatrix.m[0][1],
        scale2 * source->viewParms.inverseViewProjectionMatrix.m[0][2],
        0.0f
        );
    R_SetCodeConstant(
        source,
        CONST_SRC_CODE_NEARPLANE_DY,
        -scale2 * source->viewParms.inverseViewProjectionMatrix.m[1][0],
        -scale2 * source->viewParms.inverseViewProjectionMatrix.m[1][1],
        -scale2 * source->viewParms.inverseViewProjectionMatrix.m[1][2],
        0.0f
    );
}

void __cdecl R_SetShadowLookupMatrix(GfxCmdBufSourceState *source, const GfxMatrix *matrix)
{
    ++source->matrixVersions[6];
    memcpy(&source->shadowLookupMatrix, matrix, sizeof(source->shadowLookupMatrix));
}

