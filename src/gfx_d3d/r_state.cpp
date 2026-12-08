#include "r_state.h"
#include <universal/profile.h>
#include "r_bsp.h"
#include "r_dvars.h"
#include "rb_logfile.h"
#include "r_state_utils.h"
#include <ik/ik_math.h>
#include <qcommon/cm_mesh.h>
#include "rb_stats.h"
#include "rb_draw3d.h"
#include "r_foliage.h"
#include "rb_pixelcost.h"
#include "rb_shade.h"
#include "r_reflection_probe.h"


const GfxViewportBehavior s_viewportBehaviorForRenderTarget[44] =
{
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FOR_VIEW,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL,
  GFX_USE_VIEWPORT_FULL
};



thread_local bool s_pixRenderTargetImage;

// Mip filter for each r_texFilterMipMode and texture mip setting, numbered as in the decoded sampler state:
// 0 none, 1 point, 2 linear.
static const unsigned int s_mipFilterTable[4][3] =
{
  { 0, 1, 2 },
  { 0, 2, 2 },
  { 0, 1, 1 },
  { 0, 0, 0 }
};

unsigned int s_decodeSamplerFilterState[24];

void __cdecl R_PixStartNamedRenderTarget(unsigned __int8 renderTargetId)
{
    const char *v1; // eax
    const char *v2; // eax

    R_PixEndNamedRenderTarget();
    if (gfxRenderTargets[renderTargetId].image)
    {
        v1 = va("Trgt: %s", gfxRenderTargets[renderTargetId].image->name);
    }
    else
    {
        v2 = R_RenderTargetName(renderTargetId);
        v1 = va("Trgt: %s", v2);
    }
    //PIXSetMarker(-1, v1);
    s_pixRenderTargetImage = 1;
}

void R_PixEndNamedRenderTarget()
{
    s_pixRenderTargetImage = 0;
}

void __cdecl R_SetTexFilter()
{
    int v0; // [esp+0h] [ebp-60h]
    int v1; // [esp+4h] [ebp-5Ch]
    int v2; // [esp+8h] [ebp-58h]
    int v3; // [esp+Ch] [ebp-54h]
    int v4; // [esp+10h] [ebp-50h]
    int v5; // [esp+14h] [ebp-4Ch]
    int v6; // [esp+1Ch] [ebp-44h]
    int integer; // [esp+24h] [ebp-3Ch]
    unsigned int entryIndex; // [esp+30h] [ebp-30h]
    int maxAniso; // [esp+34h] [ebp-2Ch]
    unsigned int mipFilterMode; // [esp+38h] [ebp-28h]
    int linearMippedAnisotropy; // [esp+3Ch] [ebp-24h]
    int linearNonMippedFilter; // [esp+40h] [ebp-20h]
    int linearMippedFilter; // [esp+44h] [ebp-1Ch]
    int texFilter; // [esp+48h] [ebp-18h]
    int anisotropicFilter; // [esp+50h] [ebp-10h]
    int anisotropyFor4x; // [esp+54h] [ebp-Ch]
    unsigned int decoded; // [esp+58h] [ebp-8h]
    unsigned int decodeda; // [esp+58h] [ebp-8h]
    int anisotropyFor2x; // [esp+5Ch] [ebp-4h]

    maxAniso = r_texFilterAnisoMax->current.integer;
    if ( maxAniso > gfxMetrics.maxAnisotropy )
        maxAniso = gfxMetrics.maxAnisotropy;
    if ( maxAniso > 1 )
    {
        anisotropicFilter = (gfxMetrics.hasAnisotropicMinFilter ? 768 : 512)
                                            | (gfxMetrics.hasAnisotropicMagFilter ? 12288 : 0x2000);
    }
    else
    {
        maxAniso = 1;
        anisotropicFilter = 8704;
    }
    if ( maxAniso >= r_texFilterAnisoMin->current.integer )
        integer = r_texFilterAnisoMin->current.integer;
    else
        integer = maxAniso;
    if ( integer <= 1 )
        v6 = 1;
    else
        v6 = integer;
    if ( v6 != integer
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    810,
                    0,
                    "%s",
                    "max( minAniso, min( maxAniso, 1 ) ) == minAniso") )
    {
        __debugbreak();
    }
    linearMippedAnisotropy = integer;
    if ( integer == 1 )
    {
        linearMippedFilter = 8704;
    }
    else
    {
        if ( integer <= 1
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                        819,
                        0,
                        "%s",
                        "linearMippedAnisotropy > 1") )
        {
            __debugbreak();
        }
        linearMippedFilter = anisotropicFilter;
    }
    if ( maxAniso >= 2 )
        v5 = 2;
    else
        v5 = maxAniso;
    if ( integer <= v5 )
    {
        if ( maxAniso >= 2 )
            v3 = 2;
        else
            v3 = maxAniso;
        v4 = v3;
    }
    else
    {
        v4 = integer;
    }
    anisotropyFor2x = v4;
    if ( maxAniso >= 4 )
        v2 = 4;
    else
        v2 = maxAniso;
    if ( integer <= v2 )
    {
        if ( maxAniso >= 4 )
            v0 = 4;
        else
            v0 = maxAniso;
        v1 = v0;
    }
    else
    {
        v1 = integer;
    }
    anisotropyFor4x = v1;
    if ( r_texFilterDisable->current.enabled )
    {
        linearMippedAnisotropy = 1;
        anisotropyFor2x = 1;
        anisotropyFor4x = 1;
        anisotropicFilter = 4352;
        linearMippedFilter = 4352;
        linearNonMippedFilter = 4352;
        mipFilterMode = 3;
    }
    else
    {
        linearNonMippedFilter = 8704;
        mipFilterMode = r_texFilterMipMode->current.unsignedInt;
        if ( mipFilterMode >= 4
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                        843,
                        0,
                        "mipFilterMode doesn't index R_MIP_FILTER_COUNT\n\t%i not in [0, %i)",
                        mipFilterMode,
                        4) )
        {
            __debugbreak();
        }
    }
    for ( entryIndex = 0; entryIndex < 0x18; ++entryIndex )
    {
        texFilter = entryIndex & 7;
        decoded = s_mipFilterTable[mipFilterMode][(int)(entryIndex & 0x18) >> 3] << 16;
        switch ( texFilter )
        {
            case 2:
                if ( decoded )
                    decodeda = decoded | linearMippedAnisotropy | linearMippedFilter;
                else
                    decodeda = linearNonMippedFilter | 1;
                break;
            case 3:
                decodeda = decoded | anisotropyFor2x | anisotropicFilter;
                break;
            case 4:
                decodeda = decoded | anisotropyFor4x | anisotropicFilter;
                break;
            default:
                decodeda = decoded | 0x1101;
                break;
        }
        s_decodeSamplerFilterState[entryIndex] = decodeda;
    }
    dx.mipBias = r_texFilterMipBias->current.integer; // audit:dvar-ok the float's bits (D3D9 sampler state DWORD)
}

void __cdecl R_ChangeDepthHackNearClip(GfxCmdBufSourceState *source, float depthHackFlags)
{
    iassert(source);

    if (depthHackFlags != source->depthHackFlags)
    {
        R_DepthHackNearClipChanged(source);
        source->depthHackFlags = depthHackFlags;
    }
}

void __cdecl R_DepthHackNearClipChanged(GfxCmdBufSourceState *source)
{
    ++source->matrixVersions[2];
    ++source->matrixVersions[4];
    ++source->matrixVersions[5];
    //LODWORD(source->input.consts[75][3]) ^= _mask__NegFloat_;
    (source->input.consts[75][3]) = -(source->input.consts[75][3]);
    ++source->constVersions[75];
}

void __cdecl R_ChangeObjectPlacement(GfxCmdBufSourceState *source, const GfxScaledPlacement *placement)
{
    R_ChangeObjectPlacement_Core(source, placement);
}

void __cdecl R_ChangeObjectPlacement_Core(GfxCmdBufSourceState *source, const GfxScaledPlacement *placement)
{
    double v3; // st7
    char *v4; // eax
    double v5; // st7
    char *v6; // eax
    double v7; // st7
    char *v8; // eax
    GfxCmdBufSourceState *matrix; // [esp+40h] [ebp-34h]
    float origin[3]; // [esp+44h] [ebp-30h] BYREF
    float axis[3][3]; // [esp+50h] [ebp-24h] BYREF

    if (!placement
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 980, 0, "%s", "placement"))
    {
        __debugbreak();
    }
    UnitQuatToAxis(placement->base.quat, axis);
    if (!Vec3IsNormalized(axis[0]))
    {
        v3 = Vec3Length(axis[0]);
        v4 = va("(%g %g %g) len %g", axis[0][0], axis[0][1], axis[0][2], v3);
        if (!Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            983,
            0,
            "%s\n\t%s",
            "Vec3IsNormalized( axis[0] )",
            v4))
            __debugbreak();
    }
    if (!Vec3IsNormalized(axis[1]))
    {
        v5 = Vec3Length(axis[1]);
        v6 = va("(%g %g %g) len %g", axis[1][0], axis[1][1], axis[1][2], v5);
        if (!Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            984,
            0,
            "%s\n\t%s",
            "Vec3IsNormalized( axis[1] )",
            v6))
            __debugbreak();
    }
    if (!Vec3IsNormalized(axis[2]))
    {
        v7 = Vec3Length(axis[2]);
        v8 = va("(%g %g %g) len %g", axis[2][0], axis[2][1], axis[2][2], v7);
        if (!Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            985,
            0,
            "%s\n\t%s",
            "Vec3IsNormalized( axis[2] )",
            v8))
            __debugbreak();
    }
    matrix = R_GetActiveWorldMatrix(source);
    origin[0] = placement->base.origin[0] - source->eyeOffset[0];
    origin[1] = placement->base.origin[1] - source->eyeOffset[1];
    origin[2] = placement->base.origin[2] - source->eyeOffset[2];
    ikMatrixSet44((float (*)[4])matrix, origin, axis, placement->scale);
}

void __cdecl R_ChangeObjectPlacementRemote(GfxCmdBufSourceState *source, const GfxScaledPlacement *remotePlacement)
{
    R_ChangeObjectPlacement(source, remotePlacement);
}

float *__cdecl R_GetCodeMatrix(
    GfxCmdBufSourceState *source,
    unsigned int sourceIndex,
    unsigned int firstRow)
{
    unsigned int baseIndex; // [esp+10Ch] [ebp-18h]
    unsigned int transposeIndex; // [esp+110h] [ebp-14h]
    unsigned int matrixIndex; // [esp+118h] [ebp-Ch]
    unsigned int inverseIndex; // [esp+11Ch] [ebp-8h]
    unsigned int matrixVersion; // [esp+120h] [ebp-4h]

    iassert(source->matrixVersions[MATRIX_VERSIONS_INDEX(sourceIndex)]);
    bcassert2(firstRow, 3);

    matrixVersion = source->matrixVersions[MATRIX_VERSIONS_INDEX(sourceIndex)];
    matrixIndex = MATRIX_INDEX(sourceIndex);

    if (source->constVersions[sourceIndex] == matrixVersion)
    {
        return source->matrices.matrix[matrixIndex].m[firstRow];
    }

    baseIndex = matrixIndex & 0xFFFFFFFC;

    if (source->constVersions[(matrixIndex & 0xFFFFFFFC) + CONST_SRC_FIRST_CODE_MATRIX] != matrixVersion)
    {
        R_DeriveCodeMatrix(source, &source->matrices, baseIndex);
        if (matrixIndex == baseIndex)
            return source->matrices.matrix[matrixIndex].m[firstRow];

        iassert(source->constVersions[sourceIndex] != matrixVersion);
    }

    source->constVersions[sourceIndex] = matrixVersion;
    transposeIndex = matrixIndex ^ 2;
    if (source->constVersions[(matrixIndex ^ 2) + CONST_SRC_FIRST_CODE_MATRIX] == matrixVersion)
    {
        MatrixTranspose44(
            *(mat4x4*)&source->matrices.matrix[transposeIndex],
            *(mat4x4*)&source->matrices.matrix[matrixIndex]);
        return source->matrices.matrix[matrixIndex].m[firstRow];
    }

    inverseIndex = matrixIndex ^ 1;
    if (source->constVersions[(matrixIndex ^ 1) + CONST_SRC_FIRST_CODE_MATRIX] == matrixVersion)
    {
        MatrixInverse44(
            *(mat4x4*)&source->matrices.matrix[inverseIndex],
            *(mat4x4*)&source->matrices.matrix[matrixIndex]);
        return source->matrices.matrix[matrixIndex].m[firstRow];
    }

    iassert(matrixIndex == (baseIndex | CONST_SRC_MATRIX_INVERSE_BIT | CONST_SRC_MATRIX_TRANSPOSE_BIT));
    iassert(transposeIndex == (baseIndex | CONST_SRC_MATRIX_INVERSE_BIT));
    iassert(inverseIndex == (baseIndex | CONST_SRC_MATRIX_TRANSPOSE_BIT));

    MatrixTranspose44(*(mat4x4*)&source->matrices.matrix[baseIndex], *(mat4x4 *)&source->matrices.matrix[inverseIndex]);
    source->constVersions[inverseIndex + CONST_SRC_FIRST_CODE_MATRIX] = matrixVersion;
    MatrixInverse44(*(mat4x4*)&source->matrices.matrix[inverseIndex], *(mat4x4*)&source->matrices.matrix[matrixIndex]);

    return source->matrices.matrix[matrixIndex].m[firstRow];
}

void __cdecl R_DeriveCodeMatrix(GfxCmdBufSourceState *source, GfxCodeMatrices *activeMatrices, unsigned int baseIndex)
{
    const char *v3; // eax
    int savedregs; // [esp+110h] [ebp+0h] BYREF

    switch ( baseIndex )
    {
        case 4u:
            R_DeriveViewMatrix(source);
            break;
        case 8u:
            R_DeriveProjectionMatrix(source);
            break;
        case 0xCu:
            R_DeriveWorldViewMatrix(source);
            break;
        case 0x10u:
            R_DeriveViewProjectionMatrix(source);
            break;
        case 0x14u:
            R_DeriveWorldViewProjectionMatrix(source);
            break;
        case 0x18u:
            R_DeriveShadowLookupMatrix(source);
            break;
        case 0x1Cu:
            R_GenerateWorldOutdoorLookupMatrix(source, activeMatrices->matrix[baseIndex].m);
            break;
        default:
            v3 = va("unhandled case %i", baseIndex);
            if ( !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 1262, 1, v3) )
                __debugbreak();
            break;
    }
}

void __cdecl R_DeriveViewMatrix(GfxCmdBufSourceState *source)
{
    memcpy(&source->matrices.matrix[4], &source->viewParms, sizeof(source->matrices.matrix[4]));
    MatrixTransformVector44(source->eyeOffset, source->matrices.matrix[4].m, source->matrices.matrix[4].m[3]);
    source->constVersions[201] = source->matrixVersions[1];
}

void    R_DeriveWorldViewMatrix(GfxCmdBufSourceState *source)
{
    const GfxViewParms *viewParms = &source->viewParms;
    GfxCodeMatrices *activeMatrices = &source->matrices;

    iassert(R_IsMatrixConstantUpToDate(source, CONST_SRC_CODE_WORLD_MATRIX));

    GfxMatrix world = activeMatrices->matrix[MATRIX_INDEX(CONST_SRC_CODE_WORLD_MATRIX)];
    Vec3Add(world.m[3], source->eyeOffset, world.m[3]);
    GfxMatrix *worldView = &activeMatrices->matrix[MATRIX_INDEX(CONST_SRC_CODE_WORLD_VIEW_MATRIX)];
    MatrixMultiply44(world.m, viewParms->viewMatrix.m, worldView->m);
    //source->constVersions[CONST_SRC_CODE_WORLD_VIEW_MATRIX] = source->matrixVersions[3];
    static_assert(MATRIX_VERSIONS_INDEX(CONST_SRC_CODE_WORLD_VIEW_MATRIX) == 3);
    source->constVersions[CONST_SRC_CODE_WORLD_VIEW_MATRIX] = source->matrixVersions[MATRIX_VERSIONS_INDEX(CONST_SRC_CODE_WORLD_VIEW_MATRIX)];
}

void __cdecl R_DeriveProjectionMatrix(GfxCmdBufSourceState *source)
{
    int i; // [esp+8h] [ebp-18h]
    int j; // [esp+Ch] [ebp-14h]
    float inv; // [esp+10h] [ebp-10h]

    memcpy(&source->matrices.matrix[8], &source->viewParms.projectionMatrix, sizeof(source->matrices.matrix[8]));
    if (source->depthHackFlags == 2)
        source->matrices.matrix[8].m[3][2] = source->viewParms.depthHackNearClip;
    if (source->matrices.matrix[8].m[2][3] != 0.0 && source->matrices.matrix[8].m[2][3] != 1.0)
    {
        inv = 1.0 / source->matrices.matrix[8].m[2][3];
        for (j = 0; j < 4; ++j)
        {
            for (i = 0; i < 4; ++i)
                source->matrices.matrix[8].m[i][j] = source->matrices.matrix[8].m[i][j] * inv;
        }
    }
    source->constVersions[205] = source->matrixVersions[2];
}

void __cdecl R_DeriveViewProjectionMatrix(GfxCmdBufSourceState *source)
{
    GfxMatrix *viewProj; // [esp+20h] [ebp-10h]

    viewProj = &source->matrices.matrix[16];
    if (source->depthHackFlags == 2)
    {
        if (source->constVersions[205] != source->matrixVersions[2])
            R_DeriveProjectionMatrix(source);
        MatrixMultiply44(source->viewParms.viewMatrix.m, source->matrices.matrix[8].m, viewProj->m);
    }
    else
    {
        memcpy(viewProj, &source->viewParms.viewProjectionMatrix, sizeof(GfxMatrix));
    }
    MatrixTransformVector44(source->eyeOffset, source->matrices.matrix[16].m, source->matrices.matrix[16].m[3]);
    source->constVersions[213] = source->matrixVersions[4];
}

void    R_DeriveWorldViewProjectionMatrix(GfxCmdBufSourceState *source)
{
    const GfxViewParms *viewParms = &source->viewParms;
    GfxCodeMatrices *activeMatrices = &source->matrices;

    iassert(R_IsMatrixConstantUpToDate(source, CONST_SRC_CODE_WORLD_MATRIX));

    GfxMatrix world = activeMatrices->matrix[MATRIX_INDEX(CONST_SRC_CODE_WORLD_MATRIX)];
    GfxMatrix *worldViewProj = &activeMatrices->matrix[MATRIX_INDEX(CONST_SRC_CODE_WORLD_VIEW_PROJECTION_MATRIX)];

    if (source->depthHackFlags == 2)
    {
        if (!R_IsMatrixConstantUpToDate(source, CONST_SRC_CODE_VIEW_PROJECTION_MATRIX))
        {
            R_DeriveViewProjectionMatrix(source);
        }
        const GfxMatrix *viewProj = &activeMatrices->matrix[MATRIX_INDEX(CONST_SRC_CODE_VIEW_PROJECTION_MATRIX)];
        MatrixMultiply44(world.m, viewProj->m, worldViewProj->m);
    }
    else
    {
        Vec3Add(world.m[3], source->eyeOffset, world.m[3]);
        MatrixMultiply44(world.m, viewParms->viewProjectionMatrix.m, worldViewProj->m);
    }

    static_assert(MATRIX_VERSIONS_INDEX(CONST_SRC_CODE_WORLD_VIEW_PROJECTION_MATRIX) == 5);
    source->constVersions[CONST_SRC_CODE_WORLD_VIEW_PROJECTION_MATRIX] = source->matrixVersions[MATRIX_VERSIONS_INDEX(CONST_SRC_CODE_WORLD_VIEW_PROJECTION_MATRIX)];
}

void __cdecl R_DeriveShadowLookupMatrix(GfxCmdBufSourceState *source)
{
    memcpy(&source->matrices.matrix[24], &source->shadowLookupMatrix, sizeof(source->matrices.matrix[24]));
    MatrixTransformVector44(source->eyeOffset, source->matrices.matrix[24].m, source->matrices.matrix[24].m[3]);
    source->constVersions[221] = source->matrixVersions[6];
}

void    R_GenerateWorldOutdoorLookupMatrix(GfxCmdBufSourceState *source, float (*outMatrix)[4])
{
    GfxMatrix worldMatrix; // [esp-Ch] [ebp-8Ch] BYREF
    float zInTimesInvViewTimesOutdoorLookup[4]; // [esp+40h] [ebp-40h] BYREF
    float zInTimesInvView[4]; // [esp+50h] [ebp-30h] BYREF
    float worldOffset[4]; // [esp+34h] [ebp-4Ch] BYREF
    float zIn[4]; // [esp+60h] [ebp-20h]
    const float *invViewProjMatrix; // [esp+70h] [ebp-10h]

    const float awayBias = r_outdoorAwayBias->current.value;
    const float downBias = r_outdoorDownBias->current.value;

    zInTimesInvView[0] = 0.0;
    zInTimesInvView[1] = 0.0;
    zInTimesInvView[2] = -awayBias;
    zInTimesInvView[3] = 0.0;

    MatrixTransformVector44(zInTimesInvView, (const float (*)[4])R_GetCodeMatrix(source, 202, 0), zInTimesInvViewTimesOutdoorLookup);
    zInTimesInvViewTimesOutdoorLookup[2] += downBias;
    MatrixTransformVector44(zInTimesInvViewTimesOutdoorLookup, g_drawConsts.outdoorLookupMatrix, worldOffset);

    iassert(R_IsMatrixConstantUpToDate(source, CONST_SRC_CODE_WORLD_MATRIX));

    memcpy(&worldMatrix, source, sizeof(worldMatrix));

    Vec3Add(worldMatrix.m[3], source->eyeOffset, worldMatrix.m[3]);

    MatrixMultiply44(worldMatrix.m, g_drawConsts.outdoorLookupMatrix, outMatrix);

    Vec4Add(&outMatrix[3][0], worldOffset, &outMatrix[3][0]);

    static_assert(MATRIX_VERSIONS_INDEX(CONST_SRC_CODE_WORLD_OUTDOOR_LOOKUP_MATRIX) == 7);
    source->constVersions[CONST_SRC_CODE_WORLD_OUTDOOR_LOOKUP_MATRIX] = source->matrixVersions[MATRIX_VERSIONS_INDEX(CONST_SRC_CODE_WORLD_OUTDOOR_LOOKUP_MATRIX)];
}

const GfxImage *__cdecl R_GetTextureFromCode(
                GfxCmdBufSourceState *source,
                unsigned int codeTexture,
                unsigned __int8 *samplerState)
{
    bcassert(codeTexture, TEXTURE_SRC_CODE_COUNT);
    iassert(source);

    *samplerState = source->input.codeImageSamplerStates[codeTexture];

    iassert(*samplerState & SAMPLER_FILTER_MASK);
    return source->input.codeImages[codeTexture];
}

void __cdecl R_TextureFromCodeError(const GfxCmdBufContext context, unsigned int codeTexture)
{
    if ( rg.codeImageNames[codeTexture] )
        Com_Error(
            ERR_DROP,
            "Code texture %u '%s' isn't valid. Material='%s', tech='%s', techType=%d\n",
            codeTexture,
            rg.codeImageNames[codeTexture],
            context.state->material->info.name,
            context.state->technique->name,
            context.state->techType);
    else
        Com_Error(
            ERR_DROP,
            "Code texture %u '%s' isn't valid. Material='%s', tech='%s', techType=%d\n",
            codeTexture,
            "noname",
            context.state->material->info.name,
            context.state->technique->name,
            context.state->techType);
}

const GfxImage *__cdecl R_OverrideGrayscaleImage(const dvar_s *dvar)
{
    const char *v2; // eax

    if ( dvar->current.integer == 2 )
        return rgp.whiteImage;
    if ( !dvar->current.integer )
        return rgp.blackImage;
    if ( dvar->current.integer != 3 )
    {
        v2 = va("%s = %i", dvar->name, dvar->current.integer);
        if ( !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                        1359,
                        0,
                        "%s\n\t%s",
                        "dvar->current.integer == R_COLOR_OVERRIDE_GRAY",
                        v2) )
            __debugbreak();
    }
    return rgp.grayImage;
}

void __cdecl R_SetLightmap(GfxCmdBufContext context, unsigned int lmapIndex)
{
    const MaterialPass *pass; // [esp+0h] [ebp-8h]
    GfxImage *overrideImage; // [esp+4h] [ebp-4h]

    if ( !g_worldDraw
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 1372, 0, "%s", "g_worldDraw") )
    {
        __debugbreak();
    }
    pass = context.state->pass;
    if ( lmapIndex == 31 )
    {
        if ( (pass->customSamplerFlags & 6) != 0
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                        1378,
                        0,
                        "%s",
                        "!(pass->customSamplerFlags & ((1 << CUSTOM_SAMPLER_LIGHTMAP_PRIMARY) | (1 << CUSTOM_SAMPLER_LIGHTMAP_SECONDARY)))") )
        {
            __debugbreak();
        }
    }
    else
    {
        if ( lmapIndex >= g_worldDraw->lightmapCount
            && !Assert_MyHandler(
                        "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                        1382,
                        0,
                        "lmapIndex doesn't index g_worldDraw->lightmapCount\n\t%i not in [0, %i)",
                        lmapIndex,
                        g_worldDraw->lightmapCount) )
        {
            __debugbreak();
        }
        if ( r_lightMap->current.integer == 1 )
        {
            if ( (pass->customSamplerFlags & 2) != 0 )
            {
                if ( context.source->input.data->prim.hasSunDirChanged )
                    R_SetSampler(context, 0xCu, 0x62u, rgp.whiteImage);
                else
                    R_SetSampler(context, 0xCu, 0x62u, g_worldDraw->lightmaps[lmapIndex].primary);
            }
            if ( (pass->customSamplerFlags & 4) != 0 )
                R_SetSampler(context, 0xDu, 0x62u, g_worldDraw->lightmaps[lmapIndex].secondary);
            if ( (pass->customSamplerFlags & 8) != 0 )
                R_SetSampler(context, 0xEu, 0x62u, g_worldDraw->lightmaps[lmapIndex].secondaryB);
        }
        else
        {
            overrideImage = rgp.r5g6b5Image;
            if ( (pass->customSamplerFlags & 2) != 0 )
                R_SetSampler(context, 0xCu, 0x62u, rgp.r5g6b5Image);
            if ( (pass->customSamplerFlags & 4) != 0 )
                R_SetSampler(context, 0xDu, 0x62u, overrideImage);
            if ( (pass->customSamplerFlags & 8) != 0 )
                R_SetSampler(context, 0xEu, 0x62u, rgp.g16r16Image);
        }
    }
}

void __cdecl R_SetReflectionProbe(GfxCmdBufContext context, unsigned int reflectionProbeIndex)
{
    if ( !g_worldDraw
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 1464, 0, "%s", "g_worldDraw") )
    {
        __debugbreak();
    }
    if ( reflectionProbeIndex == 255
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    1465,
                    0,
                    "%s",
                    "reflectionProbeIndex != REFLECTION_PROBE_INVALID") )
    {
        __debugbreak();
    }
    if ( reflectionProbeIndex >= g_worldDraw->reflectionProbeCount
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    1466,
                    0,
                    "reflectionProbeIndex doesn't index g_worldDraw->reflectionProbeCount\n\t%i not in [0, %i)",
                    reflectionProbeIndex,
                    g_worldDraw->reflectionProbeCount) )
    {
        __debugbreak();
    }
    if ( !g_worldDraw->reflectionProbes[reflectionProbeIndex].reflectionImage
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    1467,
                    0,
                    "%s",
                    "g_worldDraw->reflectionProbes[reflectionProbeIndex].reflectionImage") )
    {
        __debugbreak();
    }
    if ( (context.state->pass->customSamplerFlags & 1) != 0 )
        R_SetSampler(context, 0xFu, 0x72u, g_worldDraw->reflectionProbes[reflectionProbeIndex].reflectionImage);
}

void __cdecl R_ChangeDepthRange(GfxCmdBufState *state, GfxDepthRangeType depthRangeType)
{
    float v2; // [esp+30h] [ebp-Ch]
    float v3; // [esp+34h] [ebp-8h]

    if ( state->depthRangeType == depthRangeType
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    1507,
                    1,
                    "state->depthRangeType != depthRangeType\n\t%i, %i",
                    state->depthRangeType,
                    depthRangeType) )
    {
        __debugbreak();
    }
    state->depthRangeType = depthRangeType;
    if ( depthRangeType )
        v3 = 0.0f;
    else
        v3 = 0.015625f;
    state->depthRangeNear = v3;
    if ( depthRangeType )
        v2 = 0.015625f;
    else
        v2 = 1.0f;
    state->depthRangeFar = v2;
    R_HW_SetViewport(&state->viewport, state->depthRangeNear, state->depthRangeFar);
}

void __cdecl R_HW_SetViewport(const GfxViewport *viewport, float nearValue, float farValue)
{
    iassert(nearValue < farValue);
    Gfx_SetViewport({ (float)viewport->x, (float)viewport->y, (float)viewport->width, (float)viewport->height,
                      nearValue, farValue });
}

int __cdecl R_BeginMaterial(GfxCmdBufState *state, const Material *material, unsigned __int8 techType)
{
    const char *v4; // eax
    const char *v5; // eax
    const MaterialTechnique *technique; // [esp+8h] [ebp-4h]

    if ( !material
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 1525, 0, "%s", "material") )
    {
        __debugbreak();
    }
    technique = Material_GetTechnique(material, techType);
    if ( !technique )
        return 0;
    if ( r_logFile->current.integer )
    {
        v4 = RB_LogTechniqueType(techType);
        v5 = va("R_BeginMaterial( %s, %s, %s )\n", material->info.name, technique->name, v4);
        RB_LogPrint(v5);
    }
    state->material = material;
    state->techType = techType;
    state->technique = technique;
    return 1;
}

void __cdecl R_ChangeIndices(GfxCmdBufPrimState *state, GfxBufferObj *ib)
{
    iassert(ib != state->indexBuffer);
    state->indexBuffer = ib;
    Gfx_SetIndices(ib);
}

void __cdecl R_ChangeStreamSource(
                GfxCmdBufPrimState *state,
                unsigned int streamIndex,
                GfxBufferObj *vb,
                unsigned int vertexOffset,
                unsigned int vertexStride)
{
    iassert(state->streams[streamIndex].vb != vb || state->streams[streamIndex].offset != vertexOffset
            || state->streams[streamIndex].stride != vertexStride);
    state->streams[streamIndex].vb = vb;
    state->streams[streamIndex].offset = vertexOffset;
    state->streams[streamIndex].stride = vertexStride;
    Gfx_SetStream(streamIndex, vb, vertexOffset, vertexStride);
}

void __cdecl R_ClearAllStreamSources(GfxCmdBufPrimState *state)
{
    if ( state->streams[0].vb || state->streams[0].offset || state->streams[0].stride )
        R_ChangeStreamSource(state, 0, 0, 0, 0);
    if ( state->streams[1].vb || state->streams[1].offset || state->streams[1].stride )
        R_ChangeStreamSource(state, 1u, 0, 0, 0);
    if ( state->streams[2].vb || state->streams[2].offset || state->streams[2].stride )
        R_ChangeStreamSource(state, 2u, 0, 0, 0);
}

void __cdecl R_DrawIndexedPrimitive(GfxCmdBufPrimState *state, const GfxDrawPrimArgs *args)
{
    int triCount = args->triCount;
    if ( triCount >= r_drawPrimFloor->current.integer
        && (!r_drawPrimCap->current.integer || triCount <= r_drawPrimCap->current.integer) )
    {
        if ( r_skipDrawTris->current.enabled )
            triCount = 1;
        RB_TrackDrawPrimCall(state, triCount);
        Gfx_DrawIndexed(rhi::PrimitiveTopology::TriangleList, 0, args->baseIndex, triCount);
    }
}

// The material state bits hold the fixed-function state in groups. Each helper turns one group into device state.
namespace
{
void R_ApplyColorMask(unsigned int stateBits0)
{
    // GFXS0_COLORWRITE_RGB / GFXS0_COLORWRITE_ALPHA
    Gfx_SetColorWriteMask(((stateBits0 & 0x8000000) != 0 ? 7 : 0) | ((stateBits0 & 0x10000000) != 0 ? 8 : 0));
}

void R_ApplyAlphaTest(unsigned int stateBits0)
{
    if ( (stateBits0 & 0x800) != 0 ) // GFXS0_ATEST_DISABLE
    {
        Gfx_SetAlphaTest(false, rhi::CompareFunc::Always, 0);
        return;
    }
    switch ( stateBits0 & 0x3000 )
    {
    case 0x1000: // GFXS0_ATEST_GT_0
        Gfx_SetAlphaTest(true, rhi::CompareFunc::Greater, 0);
        break;
    case 0x2000: // GFXS0_ATEST_GE_255
        Gfx_SetAlphaTest(true, rhi::CompareFunc::GreaterEqual, 255);
        break;
    default:     // GFXS0_ATEST_GE_128
        iassert((stateBits0 & 0x3000) == 0x3000);
        Gfx_SetAlphaTest(true, rhi::CompareFunc::GreaterEqual, 128);
        break;
    }
}

void R_ApplyCull(unsigned int stateBits0)
{
    switch ( stateBits0 & 0xC000 )
    {
    case 0x8000: // GFXS0_CULL_BACK
        Gfx_SetCull(rhi::CullMode::Back);
        break;
    case 0xC000: // GFXS0_CULL_FRONT
        Gfx_SetCull(rhi::CullMode::Front);
        break;
    default:     // GFXS0_CULL_NONE
        iassert((stateBits0 & 0xC000) == 0x4000);
        Gfx_SetCull(rhi::CullMode::None);
        break;
    }
}

void R_ApplyPolygonMode(unsigned int stateBits0)
{
    // GFXS0_POLYMODE_LINE
    Gfx_SetFill((stateBits0 & 0x80000000) != 0 ? rhi::FillMode::Wireframe : rhi::FillMode::Solid);
}

// The state bits count blend factors, blend operations and stencil operations from 1; compare functions are tables.
rhi::BlendFactor R_BlendFactor(unsigned int bits)
{
    iassert(bits >= 1 && bits <= 11);
    return (rhi::BlendFactor)(bits ? bits - 1 : 0);
}

rhi::BlendOp R_BlendOp(unsigned int bits)
{
    iassert(bits >= 1 && bits <= 5);
    return (rhi::BlendOp)(bits ? bits - 1 : 0);
}

void R_ApplyBlend(unsigned int stateBits0)
{
    if ( (stateBits0 & 0x700) == 0 ) // GFXS_BLENDOP_DISABLED
    {
        Gfx_SetBlend(false, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendOp::Add, rhi::BlendFactor::One,
                     rhi::BlendFactor::Zero, rhi::BlendOp::Add);
        return;
    }
    Gfx_SetBlend(true, R_BlendFactor(stateBits0 & 0xF), R_BlendFactor((stateBits0 >> 4) & 0xF),
                 R_BlendOp((stateBits0 >> 8) & 7), R_BlendFactor((stateBits0 >> 16) & 0xF),
                 R_BlendFactor((stateBits0 >> 20) & 0xF), R_BlendOp((stateBits0 >> 24) & 7));
}

// Materials without an alpha blend operation blend alpha the way they blend color.
unsigned int R_ExpandAlphaBlend(unsigned int stateBits0)
{
    if ( (stateBits0 & 0x700) != 0 && (stateBits0 & 0x7000000) == 0 )
        stateBits0 = stateBits0 & 0xF800FFFF | ((stateBits0 & 0x7FF) << 16);
    return stateBits0;
}

void R_ApplyDepth(unsigned int stateBits1)
{
    static const rhi::CompareFunc func[4] = { rhi::CompareFunc::Always, rhi::CompareFunc::Less, rhi::CompareFunc::Equal,
                                              rhi::CompareFunc::LessEqual };
    // GFXS1_DEPTHTEST_DISABLE, GFXS1_DEPTHWRITE, GFXS1_DEPTHTEST_MASK. Materials expect depth to be written only
    // while the test is on.
    const bool test = (stateBits1 & 2) == 0;
    Gfx_SetDepth(test, test && (stateBits1 & 1) != 0, func[(stateBits1 & 0xC) >> 2]);
}

rhi::StencilFaceState R_StencilFace(unsigned int faceBits)
{
    // pass, fail and depth-fail operations, then the compare function: three bits each, in the table order
    rhi::StencilFaceState face;
    face.pass = (rhi::StencilOp)(faceBits & 7);
    face.fail = (rhi::StencilOp)((faceBits >> 3) & 7);
    face.depthFail = (rhi::StencilOp)((faceBits >> 6) & 7);
    face.func = (rhi::CompareFunc)((faceBits >> 9) & 7);
    return face;
}

void R_ApplyStencil(unsigned int stateBits1)
{
    const bool enable = (stateBits1 & 0x40) != 0; // GFXS1_STENCIL_FRONT_ENABLE
    // without a separate back face (GFXS1_STENCIL_BACK_ENABLE) both faces use the front settings
    const unsigned int back = (stateBits1 & 0x80) != 0 ? stateBits1 >> 20 : stateBits1 >> 8;
    Gfx_SetStencil(enable, true, R_StencilFace((stateBits1 >> 8) & 0xFFF), R_StencilFace(back & 0xFFF), 0xFF, 0xFF);
}
} // namespace

void __cdecl R_ChangeState_0(GfxCmdBufState *state, unsigned int stateBits0)
{
    int changedBits = state->activeStateBits[0] ^ stateBits0;
    if ( !changedBits && ((state->refStateBits[0] ^ stateBits0) & 0x7000700) == 0 )
        return;
    if ( r_logFile->current.integer )
        RB_LogPrintState_0(stateBits0, changedBits);

    // a disabled alpha test or blend keeps the settings last used, so that comparing bits stays meaningful
    if ( (stateBits0 & 0x800) != 0 )
    {
        iassert((stateBits0 & 0x3000) == 0);
        stateBits0 |= state->activeStateBits[0] & 0x3000;
    }
    if ( (stateBits0 & 0x700) != 0 )
    {
        stateBits0 = R_ExpandAlphaBlend(stateBits0);
    }
    else
    {
        iassert((stateBits0 & 0x7000000) == 0);
        stateBits0 = stateBits0 & 0xF800F800 | state->activeStateBits[0] & 0x7FF07FF;
        // the retained factors do not enable blending; the operation fields say whether it is on
        stateBits0 &= ~0x7000700u;
    }
    changedBits = state->activeStateBits[0] ^ stateBits0;

    if ( (changedBits & 0x18000000) != 0 )
        R_ApplyColorMask(stateBits0);
    if ( (changedBits & 0x3800) != 0 )
        R_ApplyAlphaTest(stateBits0);
    if ( (changedBits & 0xC000) != 0 )
        R_ApplyCull(stateBits0);
    if ( changedBits < 0 )
        R_ApplyPolygonMode(stateBits0);
    if ( (changedBits & 0x7FF07FF) != 0 )
        R_ApplyBlend(stateBits0);
    state->activeStateBits[0] = stateBits0;
}

void __cdecl R_ChangeState_1(GfxCmdBufState *state, unsigned int stateBits1)
{
    int changedBits = state->activeStateBits[1] ^ stateBits1;
    if ( !changedBits )
        return;
    iassert((stateBits1 & 0x40) != 0 || (stateBits1 & 0x80) == 0); // no back face stencil without the front
    if ( r_logFile->current.integer )
        RB_LogPrintState_1(stateBits1, changedBits);

    // a disabled depth or stencil test keeps the settings last used
    if ( (stateBits1 & 2) != 0 )
    {
        iassert((stateBits1 & 0xC) == 0);
        stateBits1 |= state->activeStateBits[1] & 0xC;
    }
    if ( (stateBits1 & 0x40) == 0 )
        stateBits1 = stateBits1 & 0x7F | state->activeStateBits[1] & 0xFFFFFF80;
    if ( (stateBits1 & 0x80) == 0 )
        stateBits1 = stateBits1 & 0xFFFFF | ((stateBits1 & 0xFFF00) << 12);
    changedBits = state->activeStateBits[1] ^ stateBits1;

    if ( (changedBits & 0xF) != 0 )
        R_ApplyDepth(stateBits1);
    if ( (changedBits & 0x30) != 0 )
        R_ForceSetPolygonOffset(stateBits1);
    if ( (changedBits & 0xFFFFFFC0) != 0 )
        R_ApplyStencil(stateBits1);
    state->activeStateBits[1] = stateBits1;
}

void __cdecl R_ForceSetPolygonOffset(char stateBits1)
{
    float bias;
    float scale;

    const unsigned int offset = stateBits1 & 0x30;
    if ( offset == 48 )
    {
        bias = sm_polygonOffsetBias->current.value * 0.000015258789;
        scale = sm_polygonOffsetScale->current.value;
    }
    else
    {
        bias = (double)(offset >> 4) * r_polygonOffsetBias->current.value * 0.000015258789;
        scale = (double)(offset >> 4) * r_polygonOffsetScale->current.value;
    }
    R_HW_SetPolygonOffset(scale, bias);
}

void __cdecl R_HW_SetPolygonOffset(float scale, float bias)
{
    if ( !gfxMetrics.slopeScaleDepthBias )
    {
        scale = 0.0f;
        bias = bias * 2.0;
    }
    Gfx_SetDepthBias(bias, scale);
}

void __cdecl R_SetTextureSamplerCodeImageRenderTarget(
                GfxCmdBufContext context,
                unsigned int samplerIndex,
                GfxCodeImageRenderTarget textureControl)
{
    context.state->samplerTexture[samplerIndex] = 0;
    const unsigned int decodedSamplerState = R_DecodeSamplerState(*(_QWORD *)&textureControl.fields >> 12);
    if ( context.state->samplerState[samplerIndex] != decodedSamplerState )
        context.state->samplerState[samplerIndex] = R_HW_SetSamplerState(
                                                        samplerIndex,
                                                        decodedSamplerState,
                                                        context.state->samplerState[samplerIndex]);
}

// Returns the state now in effect: without a new anisotropy level the previous one is kept.
unsigned int __cdecl R_HW_SetSamplerState(
                unsigned int samplerIndex,
                unsigned int samplerState,
                unsigned int oldSamplerState)
{
    iassert(samplerState != oldSamplerState);
    if ( (unsigned __int8)samplerState <= 1u )
        samplerState = (unsigned __int8)oldSamplerState | samplerState & 0xFFFFFF00;
    R_HW_ForceSamplerState(samplerIndex, samplerState);
    return samplerState;
}

void __cdecl R_SetSampler(
                GfxCmdBufContext context,
                unsigned int samplerIndex,
                unsigned __int8 samplerState,
                const GfxImage *image)
{
    iassert(image);
    if ( (const GfxImage *)context.state->samplerTexture[samplerIndex] != image )
    {
        context.state->samplerTexture[samplerIndex] = &image->texture;
        if ( r_logFile->current.integer )
            RB_LogPrint(va("---------- texture %i: %s\n", samplerIndex, image->name));
        R_HW_SetSamplerTexture(samplerIndex, &image->texture);
    }
    iassert((samplerState & 0x1F) != 0); // SAMPLER_FILTER_MASK | SAMPLER_MIPMAP_MASK
    if ( context.state->refSamplerState[samplerIndex] != samplerState )
    {
        context.state->refSamplerState[samplerIndex] = samplerState;
        const unsigned int decodedSamplerState = R_DecodeSamplerState(samplerState);
        if ( context.state->samplerState[samplerIndex] != decodedSamplerState )
            context.state->samplerState[samplerIndex] = R_HW_SetSamplerState(
                                                            samplerIndex,
                                                            decodedSamplerState,
                                                            context.state->samplerState[samplerIndex]);
    }
}

void __cdecl R_HW_SetSamplerTexture(unsigned int samplerIndex, const GfxTexture *texture)
{
    iassert(texture);
    if ( g_bo1ProfOn ) // p1: bo1_frameperf first-use counts (measurement only)
        BO1_ProfFirstUse(BO1_FIRST_TEXTURE, (unsigned long long)(size_t)texture->basemap, 0);
    Gfx_SetTexture(samplerIndex, texture->basemap);
}

void __cdecl R_SetSamplerState(GfxCmdBufState *state, unsigned int samplerIndex, unsigned __int8 samplerState)
{
    state->samplerTexture[samplerIndex] = 0;
    iassert((samplerState & 0x1F) != 0); // SAMPLER_FILTER_MASK | SAMPLER_MIPMAP_MASK
    if ( state->refSamplerState[samplerIndex] != samplerState )
    {
        state->refSamplerState[samplerIndex] = samplerState;
        const unsigned int decodedSamplerState = R_DecodeSamplerState(samplerState);
        if ( state->samplerState[samplerIndex] != decodedSamplerState )
            state->samplerState[samplerIndex] = R_HW_SetSamplerState(
                                                    samplerIndex,
                                                    decodedSamplerState,
                                                    state->samplerState[samplerIndex]);
    }
}

void __cdecl R_TextureOverride(
                const GfxBackEndData *data,
                GfxCmdBufContext context,
                char modelIndex,
                int textureOverride)
{
    signed int i; // [esp+8h] [ebp-18h]
    const Material *material; // [esp+Ch] [ebp-14h]

    material = context.state->material;
    while ( textureOverride >= 0 )
    {
        if ( (!data->textureOverrides[textureOverride].material
             || data->textureOverrides[textureOverride].material == material)
            && ((unsigned __int16)(1 << modelIndex) & data->textureOverrides[textureOverride].dobjModelMask) != 0
            && data->textureOverrides[textureOverride].img2 )
        {
            for ( i = 0; i < 16; ++i )
            {
                if ( context.state->samplerTexture[i] == &data->textureOverrides[textureOverride].img1->texture )
                {
                    context.state->samplerTexture[i] = &data->textureOverrides[textureOverride].img2->texture;
                    R_HW_SetSamplerTexture(i, &data->textureOverrides[textureOverride].img2->texture);
                }
            }
        }
        textureOverride = data->textureOverrides[textureOverride].prev;
    }
}

void __cdecl R_GetViewport(GfxCmdBufSourceState *source, GfxViewport *outViewport)
{
    int v2; // [esp+0h] [ebp-10h]
    int v3; // [esp+4h] [ebp-Ch]

    if (!source && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 2503, 0, "%s", "source"))
        __debugbreak();
    if (source->viewportBehavior == GFX_USE_VIEWPORT_FULL)
    {
        if (source->renderTargetWidth <= 0
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                2507,
                0,
                "%s\n\t(source->renderTargetWidth) = %i",
                "(source->renderTargetWidth > 0)",
                source->renderTargetWidth))
        {
            __debugbreak();
        }
        if (source->renderTargetHeight <= 0
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                2508,
                0,
                "%s\n\t(source->renderTargetHeight) = %i",
                "(source->renderTargetHeight > 0)",
                source->renderTargetHeight))
        {
            __debugbreak();
        }
        outViewport->x = 0;
        outViewport->y = 0;
        outViewport->width = source->renderTargetWidth;
        outViewport->height = source->renderTargetHeight;
    }
    else
    {
        if (source->sceneViewport.width <= 0
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                2517,
                0,
                "%s\n\t(source->sceneViewport.width) = %i",
                "(source->sceneViewport.width > 0)",
                source->sceneViewport.width))
        {
            __debugbreak();
        }
        if (source->sceneViewport.height <= 0
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                2518,
                0,
                "%s\n\t(source->sceneViewport.height) = %i",
                "(source->sceneViewport.height > 0)",
                source->sceneViewport.height))
        {
            __debugbreak();
        }
        *outViewport = source->sceneViewport;
        if (outViewport->width <= 0
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                2521,
                0,
                "%s\n\t(outViewport->width) = %i",
                "(outViewport->width > 0)",
                outViewport->width))
        {
            __debugbreak();
        }
        if (outViewport->height <= 0
            && !Assert_MyHandler(
                "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                2522,
                0,
                "%s\n\t(outViewport->height) = %i",
                "(outViewport->height > 0)",
                outViewport->height))
        {
            __debugbreak();
        }
    }
    if (source->viewMode != VIEW_MODE_2D && r_scaleViewport->current.value != 1.0)
    {
        outViewport->x += (int)(float)((float)((float)outViewport->width * (float)(1.0 - r_scaleViewport->current.value))
            * 0.5);
        outViewport->y += (int)(float)((float)((float)outViewport->height * (float)(1.0 - r_scaleViewport->current.value))
            * 0.5);
        if ((int)(float)((float)outViewport->width * r_scaleViewport->current.value) > 1)
            v3 = (int)(float)((float)outViewport->width * r_scaleViewport->current.value);
        else
            v3 = 1;
        outViewport->width = v3;
        if ((int)(float)((float)outViewport->height * r_scaleViewport->current.value) > 1)
            v2 = (int)(float)((float)outViewport->height * r_scaleViewport->current.value);
        else
            v2 = 1;
        outViewport->height = v2;
    }
}

void __cdecl R_SetViewport(GfxCmdBufState *state, const GfxViewport *viewport)
{
    const char *v2; // eax

    if ( r_logFile->current.integer )
    {
        v2 = va("Viewport at (%i, %i) with size %i x %i\n", viewport->x, viewport->y, viewport->width, viewport->height);
        RB_LogPrint(v2);
    }
    if ( viewport->x < 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    2542,
                    0,
                    "%s\n\t(viewport->x) = %i",
                    "(viewport->x >= 0)",
                    viewport->x) )
    {
        __debugbreak();
    }
    if ( viewport->y < 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    2543,
                    0,
                    "%s\n\t(viewport->y) = %i",
                    "(viewport->y >= 0)",
                    viewport->y) )
    {
        __debugbreak();
    }
    if ( viewport->width <= 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    2544,
                    0,
                    "%s\n\t(viewport->width) = %i",
                    "(viewport->width > 0)",
                    viewport->width) )
    {
        __debugbreak();
    }
    if ( viewport->height <= 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    2545,
                    0,
                    "%s\n\t(viewport->height) = %i",
                    "(viewport->height > 0)",
                    viewport->height) )
    {
        __debugbreak();
    }
    if ( viewport->x != state->viewport.x
        || viewport->y != state->viewport.y
        || viewport->width != state->viewport.width
        || viewport->height != state->viewport.height )
    {
        state->viewport = *viewport;
        R_HW_SetViewport(viewport, state->depthRangeNear, state->depthRangeFar);
    }
}

void __cdecl R_SetViewportStruct(GfxCmdBufSourceState *source, const GfxViewport *viewport)
{
    source->sceneViewport = *viewport;
    iassert(source->sceneViewport.width > 0);
    iassert(source->sceneViewport.height > 0);

    source->viewMode = VIEW_MODE_NONE;
    source->viewportIsDirty = 1;
}

void __cdecl R_SetScissorStruct(GfxCmdBufSourceState *source, const GfxViewport *scissor)
{
    iassert(scissor->width > 0);
    iassert(scissor->height > 0);

    source->scissorViewport = *scissor;
    source->scissorViewport.x += source->sceneViewport.x;
    source->scissorViewport.y += source->sceneViewport.y;
    source->scissorEnabled = 1;
    source->viewportIsDirty = 1;
}

void __cdecl R_ClearScissorStruct(GfxCmdBufSourceState *source)
{
    source->scissorEnabled = 0;
    source->viewportIsDirty = 1;
}

char __cdecl R_GetScissor(GfxCmdBufSourceState *source, GfxViewport *outScissor)
{
    iassert(source);

    if (!source->scissorEnabled)
        return 0;

    *outScissor = source->scissorViewport;
    return 1;
}

void R_SetScissor(GfxCmdBufState *state, const GfxViewport *_scissor)
{
    char *v3; // eax
    GfxViewport scissor; // [esp+20h] [ebp-10h]

    scissor = *_scissor;
    if (r_logFile->current.integer)
    {
        v3 = va("Scissor at (%i, %i) with size %i x %i\n", scissor.x, scissor.y, scissor.width, scissor.height);
        RB_LogPrint(v3);
    }
    if (scissor.x < 0)
    {
        scissor.width += scissor.x;
        if (scissor.width <= 0)
            scissor.width = 0;
        scissor.x = 0;
    }
    if (scissor.y < 0)
    {
        scissor.height += scissor.y;
        if (scissor.height <= 0)
            scissor.height = 0;
        scissor.y = 0;
    }
    if (scissor.x > gfxRenderTargets[state->renderTargetId].width)
    {
        scissor.x = gfxRenderTargets[state->renderTargetId].width;
        scissor.width = 0;
    }
    if (scissor.width + scissor.x > gfxRenderTargets[state->renderTargetId].width)
        scissor.width = gfxRenderTargets[state->renderTargetId].width - scissor.x;
    if (scissor.y > gfxRenderTargets[state->renderTargetId].height)
    {
        scissor.y = gfxRenderTargets[state->renderTargetId].height;
        scissor.height = 0;
    }
    if (scissor.height + scissor.y > gfxRenderTargets[state->renderTargetId].height)
        scissor.height = gfxRenderTargets[state->renderTargetId].height - scissor.y;
    if (scissor.width < 0
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            2661,
            0,
            "%s\n\t(scissor.width) = %i",
            "(scissor.width >= 0)",
            scissor.width))
    {
        __debugbreak();
    }
    if (scissor.height < 0
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            2662,
            0,
            "%s\n\t(scissor.height) = %i",
            "(scissor.height >= 0)",
            scissor.height))
    {
        __debugbreak();
    }
    if (!state->scissorEnabled
        || scissor.x != state->scissor.x
        || scissor.y != state->scissor.y
        || scissor.width != state->scissor.width
        || scissor.height != state->scissor.height)
    {
        state->scissor = scissor;
        state->scissorEnabled = 1;
        R_HW_EnableScissor(scissor.x, scissor.y, scissor.width, scissor.height);
    }
}

void __cdecl R_ClearScissor(GfxCmdBufState *state)
{
    const char *v1; // eax

    if ( r_logFile->current.integer )
    {
        v1 = va("Clear Scissor\n");
        RB_LogPrint(v1);
    }
    if ( state->scissorEnabled )
    {
        state->scissorEnabled = 0;
        R_HW_DisableScissor();
    }
}

void __cdecl R_SetViewportValues(GfxCmdBufSourceState *source, int x, int y, int width, int height)
{
    GfxViewport viewport; // [esp+0h] [ebp-10h] BYREF

    viewport.x = x;
    viewport.y = y;
    viewport.width = width;
    viewport.height = height;
    R_SetViewportStruct(source, &viewport);
}

float renderTargetHeight; // [esp+1Ch] [ebp-40h]
unsigned int lookupScale; // [esp+34h] [ebp-28h]
float lookupScale_4; // [esp+38h] [ebp-24h]
__int64 invWidth; // [esp+3Ch] [ebp-20h]
__int64 lookupOffset; // [esp+54h] [ebp-8h]



void R_UpdateViewport(GfxCmdBufSourceState *source, GfxViewport *viewport)
{
    // (kcod4)
    float lookupScale[2];
    float invWidth;
    float invHeight;
    float lookupOffset[2];

    iassert( source );
    iassert( source->viewMode != VIEW_MODE_NONE );

    source->viewportIsDirty = 0;

    iassert(source->renderTargetWidth > 0);
    iassert(source->renderTargetHeight > 0);

    invWidth = 1.0 / (double)source->renderTargetWidth;
    invHeight = 1.0 / (double)source->renderTargetHeight;

    lookupScale[0] = 0.5 * invWidth * (double)viewport->width;
    lookupScale[1] = 0.5 * invHeight * (double)viewport->height;

    lookupOffset[0] = lookupScale[0] + (invWidth * (double)viewport->x);
    lookupOffset[1] = lookupScale[1] + (invHeight * (double)viewport->y);

    lookupOffset[0] += invWidth * 0.5;
    lookupOffset[1] += invHeight * 0.5;

    R_SetCodeConstant(source,
        CONST_SRC_CODE_RENDER_TARGET_SIZE,
        (float)source->renderTargetWidth,
        (float)source->renderTargetHeight,
        invWidth,
        invHeight
    );
    R_SetCodeConstant(source,
        CONST_SRC_CODE_CLIP_SPACE_LOOKUP_SCALE,
        lookupScale[0],
        -lookupScale[1],
        0.0,
        1.0
    );
    R_SetCodeConstant(source,
        CONST_SRC_CODE_CLIP_SPACE_LOOKUP_OFFSET,
        lookupOffset[0],
        lookupOffset[1],
        0.0,
        0.0
    );
}

void __cdecl R_DisableSampler(GfxCmdBufState *state, unsigned int samplerIndex)
{
    state->samplerTexture[samplerIndex] = 0;
    R_HW_DisableSampler(samplerIndex);
}

void __cdecl R_HW_DisableSampler(unsigned int samplerIndex)
{
    Gfx_SetTexture(samplerIndex, nullptr);
}

void __cdecl UpdateVPosToWorld(GfxCmdBufSourceState *source)
{
    float v1; // [esp+10h] [ebp-60h]
    float v2; // [esp+14h] [ebp-5Ch]
    float v3; // [esp+1Ch] [ebp-54h]
    float invWidth; // [esp+20h] [ebp-50h]
    float invHeight; // [esp+24h] [ebp-4Ch]
    float vposx_to_world[4]; // [esp+28h] [ebp-48h] BYREF
    float scale1[4]; // [esp+38h] [ebp-38h] BYREF
    const float (*projM44)[4]; // [esp+48h] [ebp-28h]
    float vpos1_to_world[4]; // [esp+4Ch] [ebp-24h] BYREF
    const float (*invViewM44)[4]; // [esp+5Ch] [ebp-14h]
    float vposy_to_world[4]; // [esp+60h] [ebp-10h] BYREF

    if (source->viewMode == VIEW_MODE_3D)
    {
        invWidth = 1.0 / (float)source->renderTargetWidth;
        invHeight = 1.0 / (float)source->renderTargetHeight;
        projM44 = (const float (*)[4])R_GetCodeMatrix(source, 0xCDu, 0);
        invViewM44 = (const float (*)[4])R_GetCodeMatrix(source, 0xCBu, 0);
        v3 = (float)(-2.0 * invWidth) / (*projM44)[0];
        vposx_to_world[0] = v3 * (*invViewM44)[0];
        vposx_to_world[1] = v3 * (float)(*invViewM44)[1];
        vposx_to_world[2] = v3 * (float)(*invViewM44)[2];
        vposx_to_world[3] = v3 * (float)(*invViewM44)[3];
        v2 = (float)(2.0 * invHeight) / (float)projM44[1][1];
        vposy_to_world[0] = v2 * (float)invViewM44[1][0];
        vposy_to_world[1] = v2 * (float)invViewM44[1][1];
        vposy_to_world[2] = v2 * (float)invViewM44[1][2];
        vposy_to_world[3] = v2 * (float)invViewM44[1][3];
        v1 = -1.0 / (float)projM44[1][1];
        scale1[0] = 1.0 / (*projM44)[0];
        scale1[1] = v1;
        scale1[2] = -1.0f;
        scale1[3] = 0.0f;
        MatrixTransformVector44(scale1, invViewM44, vpos1_to_world);
        R_SetCodeConstantFromVec4(source, CONST_SRC_VPOSX_TO_WORLD, vposx_to_world);
        R_SetCodeConstantFromVec4(source, CONST_SRC_VPOSY_TO_WORLD, vposy_to_world);
        R_SetCodeConstantFromVec4(source, CONST_SRC_VPOS1_TO_WORLD, vpos1_to_world);
    }
}

bool g_renderTargetIsOverridden;
void R_SetRenderTargetSize(GfxCmdBufSourceState *source, GfxRenderTargetId newTargetId)
{
    const char *v3; // eax
    const char *v4; // eax
    GfxRenderTargetId actualTargetId; // [esp+3h] [ebp-1h]

    if (!source
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 2819, 0, "%s", "source"))
    {
        __debugbreak();
    }
    g_renderTargetIsOverridden = 0;
    if (pixelCostMode > GFX_PIXEL_COST_MODE_MEASURE_MSEC)
    {
        actualTargetId = RB_PixelCost_OverrideRenderTarget(newTargetId);
        g_renderTargetIsOverridden = newTargetId != actualTargetId;
        newTargetId = actualTargetId;
    }
    if (newTargetId >= 0x2Cu
        && !Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            2834,
            0,
            "%s\n\t(newTargetId) = %i",
            "(newTargetId < R_RENDERTARGET_COUNT)",
            newTargetId))
    {
        __debugbreak();
    }
    source->viewportBehavior = R_ViewportBehaviorForRenderTarget(newTargetId);
    source->renderTargetWidth = gfxRenderTargets[newTargetId].width;
    source->renderTargetHeight = gfxRenderTargets[newTargetId].height;
    if (source->renderTargetWidth <= 0)
    {
        v3 = R_RenderTargetName(newTargetId);
        if (!Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            2852,
            0,
            "%s\n\t(R_RenderTargetName(newTargetId)) = %s",
            "(source->renderTargetWidth > 0)",
            v3))
            __debugbreak();
    }
    if (source->renderTargetHeight <= 0)
    {
        v4 = R_RenderTargetName(newTargetId);
        if (!Assert_MyHandler(
            "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
            2853,
            0,
            "%s\n\t(R_RenderTargetName(newTargetId)) = %s",
            "(source->renderTargetHeight > 0)",
            v4))
            __debugbreak();
    }
    UpdateVPosToWorld(source);
}

GfxViewportBehavior __cdecl R_ViewportBehaviorForRenderTarget(GfxRenderTargetId renderTargetId)
{
    if ( renderTargetId >= 0x2Cu
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    2751,
                    0,
                    "%s\n\t(renderTargetId) = %i",
                    "(renderTargetId < R_RENDERTARGET_COUNT)",
                    renderTargetId) )
    {
        __debugbreak();
    }
    return s_viewportBehaviorForRenderTarget[renderTargetId];
}

void R_SetRenderTarget(GfxCmdBufContext context, GfxRenderTargetId newTargetId)
{
    if (pixelCostMode > GFX_PIXEL_COST_MODE_MEASURE_MSEC)
        newTargetId = RB_PixelCost_OverrideRenderTarget(newTargetId);

    if (newTargetId != context.state->renderTargetId)
    {
        if (r_logFile->current.integer)
        {
            RB_LogPrint(va("\n========== R_SetRenderTarget( %s ) ==========\n\n", R_RenderTargetName(newTargetId)));
        }

        R_UpdateStatsTarget(context);

        if (gfxRenderTargets[newTargetId].image)
            R_UnbindImage(context.state, gfxRenderTargets[newTargetId].image);

        iassert(context.source->renderTargetHeight == (int)gfxRenderTargets[newTargetId].height);
        iassert(context.source->renderTargetWidth > 0);
        iassert(context.source->renderTargetHeight > 0);

        R_HW_SetRenderTarget(context.state, newTargetId);

        context.state->renderTargetId = newTargetId;
        context.source->viewMode = VIEW_MODE_NONE;
        context.source->viewportIsDirty = 1;
    }
}

void R_HW_SetRenderTarget(GfxCmdBufState *state, GfxRenderTargetId newTargetId)
{
    R_PixStartNamedRenderTarget(newTargetId);
    if (gfxRenderTargets[state->renderTargetId].surface.color != gfxRenderTargets[newTargetId].surface.color)
    {
        Gfx_SetRenderTarget(0, gfxRenderTargets[newTargetId].surface.color);
        state->viewport.x = 0;
        state->viewport.y = 0;
        state->viewport.width = gfxRenderTargets[newTargetId].width;
        state->viewport.height = gfxRenderTargets[newTargetId].height;
        state->depthRangeType = GFX_DEPTH_RANGE_FULL;
        state->depthRangeNear = 0.0f;
        state->depthRangeFar = 1.0f;
    }
    if (gfxRenderTargets[state->renderTargetId].surface.depthStencil != gfxRenderTargets[newTargetId].surface.depthStencil)
        Gfx_SetDepthStencil(gfxRenderTargets[newTargetId].surface.depthStencil);
}

void __cdecl R_UpdateStatsTarget(GfxCmdBufContext context)
{
    context.state->prim.viewStats = context.state->prim.frameStats.viewStats;
}

void __cdecl R_UnbindImage(GfxCmdBufState *state, const GfxImage *image)
{
    unsigned int samplerIndex; // [esp+0h] [ebp-8h]
    unsigned int maxTextureMaps; // [esp+4h] [ebp-4h]

    maxTextureMaps = vidConfig.maxTextureMaps;
    for ( samplerIndex = 0; samplerIndex < maxTextureMaps; ++samplerIndex )
    {
        if ( (const GfxImage *)state->samplerTexture[samplerIndex] == image )
            R_DisableSampler(state, samplerIndex);
    }
}

void __cdecl R_ClearScreenInternal(
                unsigned __int8 whichToClear,
                const float *color,
                float depth,
                unsigned __int8 stencil,
                const GfxViewport *viewport)
{
    GfxColor nativeColor;

    iassert(whichToClear);
    iassert(color);
    iassert(depth >= 0.0f && depth <= 1.0f);
    if ( r_logFile->current.integer )
    {
        RB_LogPrint("---------- R_ClearScreenInternal\n");
        RB_LogPrint(va("---------- (%c) color %g %g %g %g\n", (whichToClear & 1) != 0 ? 42 : 32, color[0], color[1],
                       color[2], color[3]));
        RB_LogPrint(va("---------- (%c) depth %g\n", (whichToClear & 2) != 0 ? 42 : 32, depth));
        RB_LogPrint(va("---------- (%c) stencil %i\n", (whichToClear & 4) != 0 ? 42 : 32, stencil));
    }
    Byte4PackPixelColor(color, (unsigned __int8 *)&nativeColor);
    if ( viewport )
    {
        const rhi::Rect rect{ viewport->x, viewport->y, viewport->width, viewport->height };
        Gfx_Clear(whichToClear, nativeColor.packed, depth, stencil, &rect, 1);
    }
    else
    {
        Gfx_Clear(whichToClear, nativeColor.packed, depth, stencil);
    }
}

void __cdecl Byte4PackPixelColor(const float *from, unsigned __int8 *to)
{
    // KB decompilation fix (MP and zombies): each channel rounds, not truncates (SP 0x00724ab0: fld; fadd qword
    // [0x009D3F88]; fistp at 0x00724adf and three more), then clamps to [0, 255]; B, G, R, A byte order kept.
    static const int order[4] = { 2, 1, 0, 3 };
    for (int i = 0; i < 4; ++i)
    {
        int v = I_RoundBiasToInt((float)(255.0f * from[i]));
        if (v >= 255)
            v = 255;
        else if (v <= 0)
            v = 0;
        to[order[i]] = (unsigned __int8)v;
    }
}

void __cdecl R_ClearScreen(
                unsigned __int8 whichToClear,
                const float *color,
                float depth,
                unsigned __int8 stencil,
                const GfxViewport *viewport)
{
    if ( !whichToClear
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 3125, 0, "%s", "whichToClear") )
    {
        __debugbreak();
    }
    if ( (whichToClear & 0xF8) != 0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    3126,
                    0,
                    "%s\n\t(whichToClear) = %i",
                    "((whichToClear & ~(0x00000001l | 0x00000002l | 0x00000004l)) == 0)",
                    whichToClear) )
    {
        __debugbreak();
    }
    if ( !color && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp", 3127, 0, "%s", "color") )
        __debugbreak();
    if ( (depth < 0.0 || depth > 1.0)
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\r_state.cpp",
                    3128,
                    0,
                    "%s\n\t(depth) = %g",
                    "(depth >= 0.0f && depth <= 1.0f)",
                    depth) )
    {
        __debugbreak();
    }
    if ( pixelCostMode <= GFX_PIXEL_COST_MODE_MEASURE_MSEC || (whichToClear &= ~1u) != 0 )
        R_ClearScreenInternal(whichToClear, color, depth, stencil, viewport);
}

void __cdecl R_SetMeshStream(GfxCmdBufState *state, GfxMeshData *mesh)
{
    R_SetStreamSource(&state->prim, mesh->vb.buffer, 0, mesh->vertSize);
}

void __cdecl R_SetCompleteState(unsigned int *stateBits)
{
    iassert((stateBits[0] & 0x800) != 0); // GFXS0_ATEST_DISABLE
    R_ApplyColorMask(stateBits[0]);
    R_ApplyAlphaTest(stateBits[0]);
    R_ApplyCull(stateBits[0]);
    R_ApplyPolygonMode(stateBits[0]);
    R_ForceSetBlendState(stateBits[0]);
    R_ApplyDepth(stateBits[1]);
    R_ForceSetPolygonOffset(stateBits[1]);
    R_ForceSetStencilState(stateBits[1]);
}

void __cdecl R_ForceSetBlendState(unsigned int stateBits0)
{
    R_ApplyBlend(R_ExpandAlphaBlend(stateBits0));
}

void __cdecl R_ForceSetStencilState(unsigned int stateBits1)
{
    R_ApplyStencil(stateBits1);
}

void __cdecl R_Set_Texture_SeeThruDecal(GfxCmdBufSourceState *source)
{
    R_SetCodeImageTexture(source, 0x26u, rgp.r32fWhiteImage);
}

void R_DrawCall(
    void(__cdecl *callback)(const void *, GfxCmdBufContext, GfxCmdBufContext),
    const void *userData,
    GfxCmdBufSourceState *source,
    const GfxViewInfo *viewInfo,
    GfxDrawSurfListInfo *info,
    const GfxViewParms *viewParms)
{
    GfxCmdBufState cmdBuf; // [esp-1400h] [ebp-140Ch] BYREF
    GfxCmdBufContext context;

    context.source = source;
    context.state = &cmdBuf;

    if (info)
        info->isMissileCamera = viewInfo->isMissileCamera;

    R_BeginView(source, &viewInfo->sceneDef, viewParms);

    R_InitLocalCmdBufState(&cmdBuf);

    R_Set_Texture_SeeThruDecal(source);
    R_SetCodeImageTexture(source, 0x27u, gfxRenderTargets[R_RENDERTARGET_UI3D].image);

    if (viewInfo->isMissileCamera)
        R_SetCodeImageTexture(source, 0x28u, rgp.blackImage);
    else
        R_SetCodeImageTexture(source, 0x28u, gfxRenderTargets[R_RENDERTARGET_MISSILE_CAM].image);

    // no draw list records a separate depth prepass, so callbacks get an empty prepass context
    callback(userData, context, GfxCmdBufContext{ nullptr, nullptr });
    memcpy(gfxCmdBufState.refSamplerState, cmdBuf.refSamplerState, sizeof(gfxCmdBufState));
}
