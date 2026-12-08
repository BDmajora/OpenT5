#include "rb_postfx.h"
#include "r_dvars.h"
#include "r_foliage.h"
#include "r_state.h"
#include "rb_draw3d.h"
#include "rb_backend.h"
#include <algorithm>

bool __cdecl RB_UsingDepthOfFieldFX(const GfxViewInfo *viewInfo)
{
    if ( viewInfo->dof.viewModelEnd > (float)(viewInfo->dof.viewModelStart + 1.0) )
        return 1;
    if ( viewInfo->dof.nearEnd <= (float)(viewInfo->dof.nearStart + 1.0) )
        return viewInfo->dof.farEnd > viewInfo->dof.farStart;
    return 1;
}

bool __cdecl RB_UsingFlameFX(const GfxViewInfo *viewInfo)
{
    if ( !r_flame_allowed->current.enabled )
        return 0;
    if ( viewInfo->flameFx.enabled )
        return 1;
    return r_flameFX_enable->current.enabled;
}

bool __cdecl RB_UsingElectrifiedFX(const GfxViewInfo *viewInfo)
{
    if ( !r_flame_allowed->current.enabled )
        return 0;
    if ( viewInfo->electrifiedFx.enabled )
        return 1;
    return r_flameFX_enable->current.enabled;
}

bool __cdecl RB_UsingTransportedFX(const GfxViewInfo *viewInfo)
{
    if ( !viewInfo
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp", 59, 0, "%s", "viewInfo") )
    {
        __debugbreak();
    }
    if ( !r_flame_allowed->current.enabled )
        return 0;
    if ( viewInfo->transportedFx.enabled )
        return 1;
    return r_flameFX_enable->current.enabled;
}

bool __cdecl RB_UsingWaterSheetingFX(const GfxViewInfo *viewInfo)
{
    if ( !r_waterSheetingFX_allowed->current.enabled )
        return 0;
    if ( viewInfo->waterSheetingFx.enabled )
        return 1;
    return r_waterSheetingFX_enable->current.enabled && viewInfo->waterSheetingFx.blurRadius > 0.0;
}

bool __cdecl RB_UsingGenericFilter(const GfxViewInfo *viewInfo)
{
    int iPass; // [esp+0h] [ebp-8h]
    int iFilter; // [esp+4h] [ebp-4h]

    if ( !viewInfo
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp", 110, 0, "%s", "viewInfo") )
    {
        __debugbreak();
    }
    for ( iFilter = 0; iFilter < 3; ++iFilter )
    {
        for ( iPass = 0; iPass < 16; ++iPass )
        {
            if ( viewInfo->genericFilter.passEnabled[iFilter][iPass] && viewInfo->genericFilter.passMaterial[iFilter][iPass] )
                return 1;
        }
    }
    return r_genericFilter_enable->current.enabled;
}

bool __cdecl RB_UsingReviveFX(const GfxViewInfo *viewInfo)
{
    return viewInfo->reviveFx.enabled || r_reviveFX_debug->current.enabled;
}

bool __cdecl RB_UsingBlur(const GfxViewInfo *viewInfo)
{
    return r_blur->current.value > 0.0 || viewInfo->blurRadius > 0.0;
}

bool __cdecl RB_SetBloomConstants(const GfxViewInfo *viewInfo)
{
  float v2; // [esp+10h] [ebp-ECh]
  float v3; // [esp+14h] [ebp-E8h]
  float v4; // [esp+18h] [ebp-E4h]
  float v5; // [esp+1Ch] [ebp-E0h]
  float v6; // [esp+20h] [ebp-DCh]
  float v7; // [esp+24h] [ebp-D8h]
  float v8; // [esp+28h] [ebp-D4h]
  float v9; // [esp+2Ch] [ebp-D0h]
  float v10; // [esp+30h] [ebp-CCh]
  float v11; // [esp+34h] [ebp-C8h]
  float v12; // [esp+38h] [ebp-C4h]
  float v13; // [esp+3Ch] [ebp-C0h]
  float v14; // [esp+40h] [ebp-BCh]
  float v15; // [esp+44h] [ebp-B8h]
  float v16; // [esp+48h] [ebp-B4h]
  float v17; // [esp+4Ch] [ebp-B0h]
  float v18; // [esp+50h] [ebp-ACh]
  float v19; // [esp+54h] [ebp-A8h]
  float v20; // [esp+58h] [ebp-A4h]
  float v21; // [esp+6Ch] [ebp-90h]
  float v22; // [esp+70h] [ebp-8Ch]
  float bloomExpansionYpos; // [esp+7Ch] [ebp-80h]
  float v24; // [esp+80h] [ebp-7Ch]
  float v25; // [esp+84h] [ebp-78h]
  float v26; // [esp+90h] [ebp-6Ch]
  float v27; // [esp+94h] [ebp-68h]
  float v28; // [esp+98h] [ebp-64h]
  float tintWeightG; // [esp+E0h] [ebp-1Ch]
  float desaturationA; // [esp+ECh] [ebp-10h]
  float tintWeightB; // [esp+F8h] [ebp-4h]

  tintWeightG = viewInfo->bloom.bloomTintWeights[1];
  tintWeightB = viewInfo->bloom.bloomTintWeights[2];
  desaturationA = viewInfo->bloom.bloomTintWeights[3];
  if ( (float)(viewInfo->bloom.bloomColorScale[3] * 4.0) <= 32.0 )
    v20 = viewInfo->bloom.bloomColorScale[3] * 4.0;
  else
    v20 = 32.0f;
  if ( (float)(viewInfo->bloom.bloomTintScale[3] * 4.0) <= 32.0 )
    v19 = viewInfo->bloom.bloomTintScale[3] * 4.0;
  else
    v19 = 32.0f;
  if ( v20 < v19 )
    v18 = v19;
  else
    v18 = v20 + 0.000030517578;
  if ( (float)(viewInfo->bloom.bloomCurveBreakpoint[0] * 4.0) >= 0.000030517578 )
    v17 = viewInfo->bloom.bloomCurveBreakpoint[0] * 4.0;
  else
    v17 = 0.000030517578f;
  if ( (float)(viewInfo->bloom.bloomCurveBreakpoint[1] * 4.0) >= 0.000030517578 )
    v16 = viewInfo->bloom.bloomCurveBreakpoint[1] * 4.0;
  else
    v16 = 0.000030517578f;
  if ( (float)(viewInfo->bloom.bloomCurveBreakpoint[2] * 4.0) >= 0.000030517578 )
    v15 = viewInfo->bloom.bloomCurveBreakpoint[2] * 4.0;
  else
    v15 = 0.000030517578f;
  if ( (float)(viewInfo->bloom.bloomCurveBreakpoint[3] * 4.0) >= 0.000030517578 )
    v14 = viewInfo->bloom.bloomCurveBreakpoint[3] * 4.0;
  else
    v14 = 0.000030517578f;
  if ( v17 <= 32.0 )
    v13 = v17;
  else
    v13 = 32.0f;
  if ( v16 <= 32.0 )
    v12 = v16;
  else
    v12 = 32.0f;
  if ( v15 <= 32.0 )
    v11 = v15;
  else
    v11 = 32.0f;
  if ( v14 <= 32.0 )
    v10 = v14;
  else
    v10 = 32.0f;
  gfxCmdBufSourceState.input.consts[121][0] = viewInfo->bloom.bloomTintWeights[0];
  gfxCmdBufSourceState.input.consts[121][1] = tintWeightG;
  gfxCmdBufSourceState.input.consts[121][2] = tintWeightB;
  gfxCmdBufSourceState.input.consts[121][3] = desaturationA;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
  gfxCmdBufSourceState.input.consts[122][0] = 1.0 / (float)((float)(v18 - v20) / 32.0);
  //gfxCmdBufSourceState.input.consts[122][1] = COERCE_FLOAT(COERCE_UNSIGNED_INT(v20 / 32.0) ^ _mask__NegFloat_) * (float)(1.0 / (float)((float)(v18 - v20) / 32.0));
  gfxCmdBufSourceState.input.consts[122][1] = (-(v20 / 32.0)) * (float)(1.0 / (float)((float)(v18 - v20) / 32.0));
  gfxCmdBufSourceState.input.consts[122][2] = 0.25f;
  gfxCmdBufSourceState.input.consts[122][3] = 0.5f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
  gfxCmdBufSourceState.input.consts[123][0] = 1.0 / (float)(v13 / 32.0);
  gfxCmdBufSourceState.input.consts[123][1] = 1.0 / (float)(v12 / 32.0);
  gfxCmdBufSourceState.input.consts[123][2] = 1.0 / (float)(v11 / 32.0);
  gfxCmdBufSourceState.input.consts[123][3] = 1.0 / (float)(v10 / 32.0);
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2);
  gfxCmdBufSourceState.input.consts[124][0] = 1.0 / (float)((float)(32.0 - v13) / 32.0);
  gfxCmdBufSourceState.input.consts[124][1] = 1.0 / (float)((float)(32.0 - v12) / 32.0);
  gfxCmdBufSourceState.input.consts[124][2] = 1.0 / (float)((float)(32.0 - v11) / 32.0);
  gfxCmdBufSourceState.input.consts[124][3] = 1.0 / (float)((float)(32.0 - v10) / 32.0);
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL3);
  //gfxCmdBufSourceState.input.consts[125][0] = COERCE_FLOAT(COERCE_UNSIGNED_INT(v13 / 32.0) ^ _mask__NegFloat_) * (float)(1.0 / (float)((float)(32.0 - v13) / 32.0));
  gfxCmdBufSourceState.input.consts[125][0] = (-(v13 / 32.0)) * (float)(1.0 / (float)((float)(32.0 - v13) / 32.0));
  //gfxCmdBufSourceState.input.consts[125][1] = COERCE_FLOAT(COERCE_UNSIGNED_INT(v12 / 32.0) ^ _mask__NegFloat_) * (float)(1.0 / (float)((float)(32.0 - v12) / 32.0));
  gfxCmdBufSourceState.input.consts[125][1] = (-(v12 / 32.0)) * (float)(1.0 / (float)((float)(32.0 - v12) / 32.0));
  //gfxCmdBufSourceState.input.consts[125][2] = COERCE_FLOAT(COERCE_UNSIGNED_INT(v11 / 32.0) ^ _mask__NegFloat_) * (float)(1.0 / (float)((float)(32.0 - v11) / 32.0));
  gfxCmdBufSourceState.input.consts[125][2] = (-(v11 / 32.0)) * (float)(1.0 / (float)((float)(32.0 - v11) / 32.0));
  //gfxCmdBufSourceState.input.consts[125][3] = COERCE_FLOAT(COERCE_UNSIGNED_INT(v10 / 32.0) ^ _mask__NegFloat_) * (float)(1.0 / (float)((float)(32.0 - v10) / 32.0));
  gfxCmdBufSourceState.input.consts[125][3] = (-(v10 / 32.0)) * (float)(1.0 / (float)((float)(32.0 - v10) / 32.0));
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL4);
  if ( viewInfo->bloom.bloomCurveLoGamma[0] == 0.0 )
    v9 = 0.1f;
  else
    v9 = viewInfo->bloom.bloomCurveLoGamma[0];
  if ( viewInfo->bloom.bloomCurveLoGamma[0] == 0.0 )
    v8 = 0.1f;
  else
    v8 = viewInfo->bloom.bloomCurveLoGamma[1];
  if ( viewInfo->bloom.bloomCurveLoGamma[0] == 0.0 )
    v7 = 0.1f;
  else
    v7 = viewInfo->bloom.bloomCurveLoGamma[2];
  if ( viewInfo->bloom.bloomCurveLoGamma[0] == 0.0 )
    v6 = 0.1f;
  else
    v6 = viewInfo->bloom.bloomCurveLoGamma[3];
  gfxCmdBufSourceState.input.consts[126][0] = 1.0 / v9;
  gfxCmdBufSourceState.input.consts[126][1] = 1.0 / v8;
  gfxCmdBufSourceState.input.consts[126][2] = 1.0 / v7;
  gfxCmdBufSourceState.input.consts[126][3] = 1.0 / v6;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL5);
  if ( viewInfo->bloom.bloomCurveHiGamma[0] == 0.0 )
    v5 = 0.1f;
  else
    v5 = viewInfo->bloom.bloomCurveHiGamma[0];
  if ( viewInfo->bloom.bloomCurveHiGamma[0] == 0.0 )
    v4 = 0.1f;
  else
    v4 = viewInfo->bloom.bloomCurveHiGamma[1];
  if ( viewInfo->bloom.bloomCurveHiGamma[0] == 0.0 )
    v3 = 0.1f;
  else
    v3 = viewInfo->bloom.bloomCurveHiGamma[2];
  if ( viewInfo->bloom.bloomCurveHiGamma[0] == 0.0 )
    v2 = 0.1f;
  else
    v2 = viewInfo->bloom.bloomCurveHiGamma[3];
  gfxCmdBufSourceState.input.consts[127][0] = 1.0 / v5;
  gfxCmdBufSourceState.input.consts[127][1] = 1.0 / v4;
  gfxCmdBufSourceState.input.consts[127][2] = 1.0 / v3;
  gfxCmdBufSourceState.input.consts[127][3] = 1.0 / v2;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL6);
  gfxCmdBufSourceState.input.consts[128][0] = v13 / 32.0;
  gfxCmdBufSourceState.input.consts[128][1] = v12 / 32.0;
  gfxCmdBufSourceState.input.consts[128][2] = v11 / 32.0;
  gfxCmdBufSourceState.input.consts[128][3] = v10 / 32.0;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL7);
  gfxCmdBufSourceState.input.consts[129][0] = (float)(32.0 - v13) / 32.0;
  gfxCmdBufSourceState.input.consts[129][1] = (float)(32.0 - v12) / 32.0;
  gfxCmdBufSourceState.input.consts[129][2] = (float)(32.0 - v11) / 32.0;
  gfxCmdBufSourceState.input.consts[129][3] = (float)(32.0 - v10) / 32.0;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL8);
  v26 = viewInfo->bloom.bloomExpansionWeights[1] / 16.0;
  v27 = viewInfo->bloom.bloomExpansionWeights[2] / 16.0;
  v28 = viewInfo->bloom.bloomExpansionWeights[3] / 16.0;
  gfxCmdBufSourceState.input.consts[130][0] = viewInfo->bloom.bloomExpansionWeights[0] / 16.0;
  gfxCmdBufSourceState.input.consts[130][1] = v26;
  gfxCmdBufSourceState.input.consts[130][2] = v27;
  gfxCmdBufSourceState.input.consts[130][3] = v28;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL9);
  bloomExpansionYpos = viewInfo->bloomExpansionYpos;
  v24 = viewInfo->bloom.bloomExpansionControl[0];
  v25 = viewInfo->bloom.bloomExpansionControl[1];
  gfxCmdBufSourceState.input.consts[133][0] = viewInfo->bloomExpansionXpos;
  gfxCmdBufSourceState.input.consts[133][1] = bloomExpansionYpos;
  gfxCmdBufSourceState.input.consts[133][2] = v24;
  gfxCmdBufSourceState.input.consts[133][3] = v25;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLC);
  v21 = viewInfo->bloom.bloomColorScale[1];
  v22 = viewInfo->bloom.bloomColorScale[2];
  gfxCmdBufSourceState.input.consts[135][0] = viewInfo->bloom.bloomColorScale[0];
  gfxCmdBufSourceState.input.consts[135][1] = v21;
  gfxCmdBufSourceState.input.consts[135][2] = v22;
  gfxCmdBufSourceState.input.consts[135][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLE);
  Vec4Set(
    gfxCmdBufSourceState.input.consts[136],
    viewInfo->bloom.bloomTintScale[0],
    viewInfo->bloom.bloomTintScale[1],
    viewInfo->bloom.bloomTintScale[2],
    0.03125);
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLF);
  return (float)((float)((float)(viewInfo->bloom.bloomExpansionWeights[0] + viewInfo->bloom.bloomExpansionWeights[1])
                       + viewInfo->bloom.bloomExpansionWeights[2])
               + viewInfo->bloom.bloomExpansionWeights[3]) != 0.0;
}

void __cdecl RB_BloomStreak(const GfxViewInfo *viewInfo, GfxRenderTargetId *srcRt, GfxRenderTargetId *dstRt)
{
  float v3; // [esp+10h] [ebp-3B8h]
  float v4; // [esp+14h] [ebp-3B4h]
  float v5; // [esp+20h] [ebp-3A8h]
  float v6; // [esp+70h] [ebp-358h]
  float v7; // [esp+74h] [ebp-354h]
  float v8; // [esp+78h] [ebp-350h]
  float v9; // [esp+84h] [ebp-344h]
  float v10; // [esp+88h] [ebp-340h]
  float v11; // [esp+8Ch] [ebp-33Ch]
  float v12; // [esp+98h] [ebp-330h]
  float v13; // [esp+9Ch] [ebp-32Ch]
  float v14; // [esp+A0h] [ebp-328h]
  float v15; // [esp+ACh] [ebp-31Ch]
  float v16; // [esp+B0h] [ebp-318h]
  float v17; // [esp+B4h] [ebp-314h]
  float v18; // [esp+C0h] [ebp-308h]
  float v19; // [esp+C4h] [ebp-304h]
  float v20; // [esp+C8h] [ebp-300h]
  float v21; // [esp+D4h] [ebp-2F4h]
  float v22; // [esp+D8h] [ebp-2F0h]
  float v23; // [esp+DCh] [ebp-2ECh]
  float v24; // [esp+E8h] [ebp-2E0h]
  float v25; // [esp+ECh] [ebp-2DCh]
  float v26; // [esp+F0h] [ebp-2D8h]
  float v27; // [esp+FCh] [ebp-2CCh]
  float v28; // [esp+100h] [ebp-2C8h]
  float v29; // [esp+104h] [ebp-2C4h]
  float v30; // [esp+110h] [ebp-2B8h]
  float v31; // [esp+114h] [ebp-2B4h]
  float v32; // [esp+118h] [ebp-2B0h]
  float v33; // [esp+124h] [ebp-2A4h]
  float v34; // [esp+128h] [ebp-2A0h]
  float v35; // [esp+12Ch] [ebp-29Ch]
  float v36; // [esp+138h] [ebp-290h]
  float v37; // [esp+13Ch] [ebp-28Ch]
  float v38; // [esp+140h] [ebp-288h]
  float v39; // [esp+150h] [ebp-278h]
  float v40; // [esp+154h] [ebp-274h]
  float v41; // [esp+158h] [ebp-270h]
  float v42; // [esp+164h] [ebp-264h]
  float v43; // [esp+170h] [ebp-258h]
  float v44; // [esp+174h] [ebp-254h]
  float v45; // [esp+178h] [ebp-250h]
  float v46; // [esp+184h] [ebp-244h]
  float v47; // [esp+188h] [ebp-240h]
  float v48; // [esp+18Ch] [ebp-23Ch]
  float v49; // [esp+198h] [ebp-230h]
  float v50; // [esp+19Ch] [ebp-22Ch]
  float v51; // [esp+1A0h] [ebp-228h]
  float v52; // [esp+1ACh] [ebp-21Ch]
  float v53; // [esp+1B0h] [ebp-218h]
  float v54; // [esp+1B4h] [ebp-214h]
  float v55; // [esp+1C0h] [ebp-208h]
  float v56; // [esp+1C4h] [ebp-204h]
  float v57; // [esp+1C8h] [ebp-200h]
  float v58; // [esp+1D4h] [ebp-1F4h]
  float v59; // [esp+1D8h] [ebp-1F0h]
  float v60; // [esp+1DCh] [ebp-1ECh]
  float v61; // [esp+1E8h] [ebp-1E0h]
  float v62; // [esp+1ECh] [ebp-1DCh]
  float v63; // [esp+1F0h] [ebp-1D8h]
  float v64; // [esp+1FCh] [ebp-1CCh]
  float v65; // [esp+200h] [ebp-1C8h]
  float v66; // [esp+204h] [ebp-1C4h]
  float v67; // [esp+210h] [ebp-1B8h]
  float v68; // [esp+214h] [ebp-1B4h]
  float v69; // [esp+218h] [ebp-1B0h]
  float v70; // [esp+224h] [ebp-1A4h]
  float v71; // [esp+228h] [ebp-1A0h]
  float v72; // [esp+22Ch] [ebp-19Ch]
  float v73; // [esp+238h] [ebp-190h]
  float v74; // [esp+23Ch] [ebp-18Ch]
  float v75; // [esp+240h] [ebp-188h]
  float v76; // [esp+24Ch] [ebp-17Ch]
  float v77; // [esp+250h] [ebp-178h]
  float v78; // [esp+254h] [ebp-174h]
  float v79; // [esp+260h] [ebp-168h]
  float v80; // [esp+264h] [ebp-164h]
  float v81; // [esp+268h] [ebp-160h]
  float v82; // [esp+274h] [ebp-154h]
  float v83; // [esp+278h] [ebp-150h]
  float v84; // [esp+27Ch] [ebp-14Ch]
  float v85; // [esp+288h] [ebp-140h]
  float v86; // [esp+28Ch] [ebp-13Ch]
  float v87; // [esp+290h] [ebp-138h]
  float v88; // [esp+29Ch] [ebp-12Ch]
  float v89; // [esp+2A0h] [ebp-128h]
  float v90; // [esp+2A4h] [ebp-124h]
  float v91; // [esp+2B4h] [ebp-114h]
  float v92; // [esp+2B8h] [ebp-110h]
  float v93; // [esp+2BCh] [ebp-10Ch]
  GfxRenderTargetId v94; // [esp+2C6h] [ebp-102h]
  GfxRenderTargetId tmp; // [esp+2C7h] [ebp-101h]
  unsigned int j; // [esp+2C8h] [ebp-100h]
  float dg; // [esp+2CCh] [ebp-FCh]
  float dga; // [esp+2CCh] [ebp-FCh]
  float r; // [esp+2D4h] [ebp-F4h]
  float ra; // [esp+2D4h] [ebp-F4h]
  float rb; // [esp+2D4h] [ebp-F4h]
  float rc; // [esp+2D4h] [ebp-F4h]
  float rd; // [esp+2D4h] [ebp-F4h]
  float re; // [esp+2D4h] [ebp-F4h]
  float rf; // [esp+2D4h] [ebp-F4h]
  float rg; // [esp+2D4h] [ebp-F4h]
  float rh; // [esp+2D4h] [ebp-F4h]
  float ri; // [esp+2D4h] [ebp-F4h]
  float rj; // [esp+2D4h] [ebp-F4h]
  float rk; // [esp+2D4h] [ebp-F4h]
  float rl; // [esp+2D4h] [ebp-F4h]
  float rm; // [esp+2D4h] [ebp-F4h]
  float rn; // [esp+2D4h] [ebp-F4h]
  float ro; // [esp+2D4h] [ebp-F4h]
  float rp; // [esp+2D4h] [ebp-F4h]
  float rq; // [esp+2D4h] [ebp-F4h]
  float rr; // [esp+2D4h] [ebp-F4h]
  float rs; // [esp+2D4h] [ebp-F4h]
  float rt; // [esp+2D4h] [ebp-F4h]
  float ru; // [esp+2D4h] [ebp-F4h]
  float rv; // [esp+2D4h] [ebp-F4h]
  float rw; // [esp+2D4h] [ebp-F4h]
  float rx; // [esp+2D4h] [ebp-F4h]
  float ry; // [esp+2D4h] [ebp-F4h]
  float rz; // [esp+2D4h] [ebp-F4h]
  float rba; // [esp+2D4h] [ebp-F4h]
  float rbb; // [esp+2D4h] [ebp-F4h]
  float rbc; // [esp+2D4h] [ebp-F4h]
  float rbd; // [esp+2D4h] [ebp-F4h]
  float rbe; // [esp+2D4h] [ebp-F4h]
  float wb; // [esp+2D8h] [ebp-F0h]
  float wba; // [esp+2D8h] [ebp-F0h]
  float dr; // [esp+2DCh] [ebp-ECh]
  float dra; // [esp+2DCh] [ebp-ECh]
  float sampleTaps[16]; // [esp+2E0h] [ebp-E8h]
  float g; // [esp+320h] [ebp-A8h]
  float b; // [esp+324h] [ebp-A4h]
  float ob; // [esp+328h] [ebp-A0h]
  float pSize; // [esp+32Ch] [ebp-9Ch]
  float wr; // [esp+330h] [ebp-98h]
  unsigned int i; // [esp+334h] [ebp-94h]
  float ib; // [esp+338h] [ebp-90h]
  float wg; // [esp+33Ch] [ebp-8Ch]
  float sampleWeight[32]; // [esp+340h] [ebp-88h]
  float ow; // [esp+3C0h] [ebp-8h]
  float db; // [esp+3C4h] [ebp-4h]

  for ( i = 0; i < 0x20; ++i )
  {
    v5 = pow(0.89999998, (double)i);
    sampleWeight[i] = v5;
  }
  j = 0;
  for ( i = 0; i < 0x10; ++i )
  {
    sampleTaps[i] = (double)j + sampleWeight[j + 1] / (sampleWeight[j] + sampleWeight[j + 1]);
    sampleWeight[i] = sampleWeight[j] + sampleWeight[j + 1];
    j += 2;
  }
  if ( (float)((float)(viewInfo->bloom.bloomStreakXTint[0] + viewInfo->bloom.bloomStreakXTint[1])
             + viewInfo->bloom.bloomStreakXTint[2]) != 0.0 )
  {
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_STREAK);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_STREAK);
    ib = viewInfo->bloom.bloomStreakXLevels1[0];
    if ( ib < viewInfo->bloom.bloomStreakXLevels1[1] )
      v4 = viewInfo->bloom.bloomStreakXLevels1[1];
    else
      v4 = ib + 0.00048828125;
    ob = viewInfo->bloom.bloomStreakXLevels1[2];
    ow = viewInfo->bloom.bloomStreakXLevels1[3];
    v91 = (float)(1.0 / (float)(v4 - ib)) * viewInfo->bloom.bloomStreakXLevels0[1];
    v92 = (float)(1.0 / (float)(v4 - ib)) * viewInfo->bloom.bloomStreakXLevels0[2];
    v93 = 1.0 / viewInfo->bloom.bloomStreakXLevels0[3];
    gfxCmdBufSourceState.input.consts[121][0] = (float)(1.0 / (float)(v4 - ib)) * viewInfo->bloom.bloomStreakXLevels0[0];
    gfxCmdBufSourceState.input.consts[121][1] = v91;
    gfxCmdBufSourceState.input.consts[121][2] = v92;
    gfxCmdBufSourceState.input.consts[121][3] = v93;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    gfxCmdBufSourceState.input.consts[122][0] = (-(ib)) * (float)(1.0 / (float)(v4 - ib));
    gfxCmdBufSourceState.input.consts[122][1] = ow - ob;
    gfxCmdBufSourceState.input.consts[122][2] = ob;
    gfxCmdBufSourceState.input.consts[122][3] = 0.0f;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].image);
    RB_Filter(rgp.bloomRemapStreak, viewInfo);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_STREAK].image);
    r = viewInfo->bloom.bloomStreakXInnerTint[0];
    g = viewInfo->bloom.bloomStreakXInnerTint[1];
    b = viewInfo->bloom.bloomStreakXInnerTint[2];
    dr = (float)(viewInfo->bloom.bloomStreakXOuterTint[0] - viewInfo->bloom.bloomStreakXInnerTint[0]) * 0.0625;
    dg = (float)(viewInfo->bloom.bloomStreakXOuterTint[1] - viewInfo->bloom.bloomStreakXInnerTint[1]) * 0.0625;
    db = (float)(viewInfo->bloom.bloomStreakXOuterTint[2] - viewInfo->bloom.bloomStreakXInnerTint[2]) * 0.0625;
    pSize = 1.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_STREAK].height;
    v88 = g * sampleWeight[0];
    v89 = b * sampleWeight[0];
    v90 = sampleTaps[0] * pSize;
    gfxCmdBufSourceState.input.consts[121][0] = r * sampleWeight[0];
    gfxCmdBufSourceState.input.consts[121][1] = v88;
    gfxCmdBufSourceState.input.consts[121][2] = v89;
    gfxCmdBufSourceState.input.consts[121][3] = v90;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    ra = r + dr;
    g = g + dg;
    b = b + db;
    v85 = g * sampleWeight[1];
    v86 = b * sampleWeight[1];
    v87 = sampleTaps[1] * pSize;
    gfxCmdBufSourceState.input.consts[122][0] = ra * sampleWeight[1];
    gfxCmdBufSourceState.input.consts[122][1] = v85;
    gfxCmdBufSourceState.input.consts[122][2] = v86;
    gfxCmdBufSourceState.input.consts[122][3] = v87;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
    rb = ra + dr;
    g = g + dg;
    b = b + db;
    v82 = g * sampleWeight[2];
    v83 = b * sampleWeight[2];
    v84 = sampleTaps[2] * pSize;
    gfxCmdBufSourceState.input.consts[123][0] = rb * sampleWeight[2];
    gfxCmdBufSourceState.input.consts[123][1] = v82;
    gfxCmdBufSourceState.input.consts[123][2] = v83;
    gfxCmdBufSourceState.input.consts[123][3] = v84;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2);
    rc = rb + dr;
    g = g + dg;
    b = b + db;
    v79 = g * sampleWeight[3];
    v80 = b * sampleWeight[3];
    v81 = sampleTaps[3] * pSize;
    gfxCmdBufSourceState.input.consts[124][0] = rc * sampleWeight[3];
    gfxCmdBufSourceState.input.consts[124][1] = v79;
    gfxCmdBufSourceState.input.consts[124][2] = v80;
    gfxCmdBufSourceState.input.consts[124][3] = v81;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL3);
    rd = rc + dr;
    g = g + dg;
    b = b + db;
    v76 = g * sampleWeight[4];
    v77 = b * sampleWeight[4];
    v78 = sampleTaps[4] * pSize;
    gfxCmdBufSourceState.input.consts[125][0] = rd * sampleWeight[4];
    gfxCmdBufSourceState.input.consts[125][1] = v76;
    gfxCmdBufSourceState.input.consts[125][2] = v77;
    gfxCmdBufSourceState.input.consts[125][3] = v78;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL4);
    re = rd + dr;
    g = g + dg;
    b = b + db;
    v73 = g * sampleWeight[5];
    v74 = b * sampleWeight[5];
    v75 = sampleTaps[5] * pSize;
    gfxCmdBufSourceState.input.consts[126][0] = re * sampleWeight[5];
    gfxCmdBufSourceState.input.consts[126][1] = v73;
    gfxCmdBufSourceState.input.consts[126][2] = v74;
    gfxCmdBufSourceState.input.consts[126][3] = v75;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL5);
    rf = re + dr;
    g = g + dg;
    b = b + db;
    v70 = g * sampleWeight[6];
    v71 = b * sampleWeight[6];
    v72 = sampleTaps[6] * pSize;
    gfxCmdBufSourceState.input.consts[127][0] = rf * sampleWeight[6];
    gfxCmdBufSourceState.input.consts[127][1] = v70;
    gfxCmdBufSourceState.input.consts[127][2] = v71;
    gfxCmdBufSourceState.input.consts[127][3] = v72;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL6);
    rg = rf + dr;
    g = g + dg;
    b = b + db;
    v67 = g * sampleWeight[7];
    v68 = b * sampleWeight[7];
    v69 = sampleTaps[7] * pSize;
    gfxCmdBufSourceState.input.consts[128][0] = rg * sampleWeight[7];
    gfxCmdBufSourceState.input.consts[128][1] = v67;
    gfxCmdBufSourceState.input.consts[128][2] = v68;
    gfxCmdBufSourceState.input.consts[128][3] = v69;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL7);
    rh = rg + dr;
    g = g + dg;
    b = b + db;
    v64 = g * sampleWeight[8];
    v65 = b * sampleWeight[8];
    v66 = sampleTaps[8] * pSize;
    gfxCmdBufSourceState.input.consts[129][0] = rh * sampleWeight[8];
    gfxCmdBufSourceState.input.consts[129][1] = v64;
    gfxCmdBufSourceState.input.consts[129][2] = v65;
    gfxCmdBufSourceState.input.consts[129][3] = v66;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL8);
    ri = rh + dr;
    g = g + dg;
    b = b + db;
    v61 = g * sampleWeight[9];
    v62 = b * sampleWeight[9];
    v63 = sampleTaps[9] * pSize;
    gfxCmdBufSourceState.input.consts[130][0] = ri * sampleWeight[9];
    gfxCmdBufSourceState.input.consts[130][1] = v61;
    gfxCmdBufSourceState.input.consts[130][2] = v62;
    gfxCmdBufSourceState.input.consts[130][3] = v63;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL9);
    rj = ri + dr;
    g = g + dg;
    b = b + db;
    v58 = g * sampleWeight[10];
    v59 = b * sampleWeight[10];
    v60 = sampleTaps[10] * pSize;
    gfxCmdBufSourceState.input.consts[131][0] = rj * sampleWeight[10];
    gfxCmdBufSourceState.input.consts[131][1] = v58;
    gfxCmdBufSourceState.input.consts[131][2] = v59;
    gfxCmdBufSourceState.input.consts[131][3] = v60;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLA);
    rk = rj + dr;
    g = g + dg;
    b = b + db;
    v55 = g * sampleWeight[11];
    v56 = b * sampleWeight[11];
    v57 = sampleTaps[11] * pSize;
    gfxCmdBufSourceState.input.consts[132][0] = rk * sampleWeight[11];
    gfxCmdBufSourceState.input.consts[132][1] = v55;
    gfxCmdBufSourceState.input.consts[132][2] = v56;
    gfxCmdBufSourceState.input.consts[132][3] = v57;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLB);
    rl = rk + dr;
    g = g + dg;
    b = b + db;
    v52 = g * sampleWeight[12];
    v53 = b * sampleWeight[12];
    v54 = sampleTaps[12] * pSize;
    gfxCmdBufSourceState.input.consts[133][0] = rl * sampleWeight[12];
    gfxCmdBufSourceState.input.consts[133][1] = v52;
    gfxCmdBufSourceState.input.consts[133][2] = v53;
    gfxCmdBufSourceState.input.consts[133][3] = v54;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLC);
    rm = rl + dr;
    g = g + dg;
    b = b + db;
    v49 = g * sampleWeight[13];
    v50 = b * sampleWeight[13];
    v51 = sampleTaps[13] * pSize;
    gfxCmdBufSourceState.input.consts[134][0] = rm * sampleWeight[13];
    gfxCmdBufSourceState.input.consts[134][1] = v49;
    gfxCmdBufSourceState.input.consts[134][2] = v50;
    gfxCmdBufSourceState.input.consts[134][3] = v51;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLD);
    rn = rm + dr;
    g = g + dg;
    b = b + db;
    v46 = g * sampleWeight[14];
    v47 = b * sampleWeight[14];
    v48 = sampleTaps[14] * pSize;
    gfxCmdBufSourceState.input.consts[135][0] = rn * sampleWeight[14];
    gfxCmdBufSourceState.input.consts[135][1] = v46;
    gfxCmdBufSourceState.input.consts[135][2] = v47;
    gfxCmdBufSourceState.input.consts[135][3] = v48;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLE);
    g = g + dg;
    b = b + db;
    v43 = g * sampleWeight[15];
    v44 = b * sampleWeight[15];
    v45 = sampleTaps[15] * pSize;
    gfxCmdBufSourceState.input.consts[136][0] = (float)(rn + dr) * sampleWeight[15];
    gfxCmdBufSourceState.input.consts[136][1] = v43;
    gfxCmdBufSourceState.input.consts[136][2] = v44;
    gfxCmdBufSourceState.input.consts[136][3] = v45;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLF);
    wr = viewInfo->bloom.bloomStreakXTintControl[0];
    wg = viewInfo->bloom.bloomStreakXTintControl[1];
    wb = viewInfo->bloom.bloomStreakXTintControl[2];
    ro = viewInfo->bloom.bloomStreakXTint[0];
    g = viewInfo->bloom.bloomStreakXTint[1];
    b = viewInfo->bloom.bloomStreakXTint[2];
    g = g / 8.0;
    b = b / 8.0;
    v42 = viewInfo->bloom.bloomStreakXTintControl[3];
    gfxCmdBufSourceState.input.consts[137][0] = wr;
    gfxCmdBufSourceState.input.consts[137][1] = wg;
    gfxCmdBufSourceState.input.consts[137][2] = wb;
    gfxCmdBufSourceState.input.consts[137][3] = v42;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_HDRCONTROL_0);
    gfxCmdBufSourceState.input.consts[138][0] = ro / 8.0;
    gfxCmdBufSourceState.input.consts[138][1] = g;
    gfxCmdBufSourceState.input.consts[138][2] = b;
    gfxCmdBufSourceState.input.consts[138][3] = 1.0f;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_HDRCONTROL_1);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, *dstRt);
    R_SetRenderTarget(gfxCmdBufContext, *dstRt);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x23u, gfxRenderTargets[*srcRt].image);
    RB_Filter(rgp.bloomStreakX, viewInfo);
    tmp = *srcRt;
    *srcRt = *dstRt;
    *dstRt = tmp;
  }
  if ( (float)((float)(viewInfo->bloom.bloomStreakYTint[0] + viewInfo->bloom.bloomStreakYTint[1])
             + viewInfo->bloom.bloomStreakYTint[2]) != 0.0 )
  {
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_STREAK);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_STREAK);
    ib = viewInfo->bloom.bloomStreakYLevels1[0];
    if ( ib < viewInfo->bloom.bloomStreakYLevels1[1] )
      v3 = viewInfo->bloom.bloomStreakYLevels1[1];
    else
      v3 = ib + 0.00048828125;
    ob = viewInfo->bloom.bloomStreakYLevels1[2];
    ow = viewInfo->bloom.bloomStreakYLevels1[3];
    v39 = (float)(1.0 / (float)(v3 - ib)) * viewInfo->bloom.bloomStreakYLevels0[1];
    v40 = (float)(1.0 / (float)(v3 - ib)) * viewInfo->bloom.bloomStreakYLevels0[2];
    v41 = 1.0 / viewInfo->bloom.bloomStreakYLevels0[3];
    gfxCmdBufSourceState.input.consts[121][0] = (float)(1.0 / (float)(v3 - ib)) * viewInfo->bloom.bloomStreakYLevels0[0];
    gfxCmdBufSourceState.input.consts[121][1] = v39;
    gfxCmdBufSourceState.input.consts[121][2] = v40;
    gfxCmdBufSourceState.input.consts[121][3] = v41;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    gfxCmdBufSourceState.input.consts[122][0] = (-(ib)) * (float)(1.0 / (float)(v3 - ib));
    gfxCmdBufSourceState.input.consts[122][1] = ow - ob;
    gfxCmdBufSourceState.input.consts[122][2] = ob;
    gfxCmdBufSourceState.input.consts[122][3] = 0.0f;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].image);
    RB_Filter(rgp.bloomRemapStreak, viewInfo);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_STREAK].image);
    rp = viewInfo->bloom.bloomStreakYInnerTint[0];
    g = viewInfo->bloom.bloomStreakYInnerTint[1];
    b = viewInfo->bloom.bloomStreakYInnerTint[2];
    dra = (float)(viewInfo->bloom.bloomStreakYOuterTint[0] - viewInfo->bloom.bloomStreakYInnerTint[0]) * 0.0625;
    dga = (float)(viewInfo->bloom.bloomStreakYOuterTint[1] - viewInfo->bloom.bloomStreakYInnerTint[1]) * 0.0625;
    db = (float)(viewInfo->bloom.bloomStreakYOuterTint[2] - viewInfo->bloom.bloomStreakYInnerTint[2]) * 0.0625;
    pSize = 1.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_STREAK].height;
    v36 = g * sampleWeight[0];
    v37 = b * sampleWeight[0];
    v38 = sampleTaps[0] * pSize;
    gfxCmdBufSourceState.input.consts[121][0] = rp * sampleWeight[0];
    gfxCmdBufSourceState.input.consts[121][1] = v36;
    gfxCmdBufSourceState.input.consts[121][2] = v37;
    gfxCmdBufSourceState.input.consts[121][3] = v38;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    rq = rp + dra;
    g = g + dga;
    b = b + db;
    v33 = g * sampleWeight[1];
    v34 = b * sampleWeight[1];
    v35 = sampleTaps[1] * pSize;
    gfxCmdBufSourceState.input.consts[122][0] = rq * sampleWeight[1];
    gfxCmdBufSourceState.input.consts[122][1] = v33;
    gfxCmdBufSourceState.input.consts[122][2] = v34;
    gfxCmdBufSourceState.input.consts[122][3] = v35;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
    rr = rq + dra;
    g = g + dga;
    b = b + db;
    v30 = g * sampleWeight[2];
    v31 = b * sampleWeight[2];
    v32 = sampleTaps[2] * pSize;
    gfxCmdBufSourceState.input.consts[123][0] = rr * sampleWeight[2];
    gfxCmdBufSourceState.input.consts[123][1] = v30;
    gfxCmdBufSourceState.input.consts[123][2] = v31;
    gfxCmdBufSourceState.input.consts[123][3] = v32;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2);
    rs = rr + dra;
    g = g + dga;
    b = b + db;
    v27 = g * sampleWeight[3];
    v28 = b * sampleWeight[3];
    v29 = sampleTaps[3] * pSize;
    gfxCmdBufSourceState.input.consts[124][0] = rs * sampleWeight[3];
    gfxCmdBufSourceState.input.consts[124][1] = v27;
    gfxCmdBufSourceState.input.consts[124][2] = v28;
    gfxCmdBufSourceState.input.consts[124][3] = v29;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL3);
    rt = rs + dra;
    g = g + dga;
    b = b + db;
    v24 = g * sampleWeight[4];
    v25 = b * sampleWeight[4];
    v26 = sampleTaps[4] * pSize;
    gfxCmdBufSourceState.input.consts[125][0] = rt * sampleWeight[4];
    gfxCmdBufSourceState.input.consts[125][1] = v24;
    gfxCmdBufSourceState.input.consts[125][2] = v25;
    gfxCmdBufSourceState.input.consts[125][3] = v26;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL4);
    ru = rt + dra;
    g = g + dga;
    b = b + db;
    v21 = g * sampleWeight[5];
    v22 = b * sampleWeight[5];
    v23 = sampleTaps[5] * pSize;
    gfxCmdBufSourceState.input.consts[126][0] = ru * sampleWeight[5];
    gfxCmdBufSourceState.input.consts[126][1] = v21;
    gfxCmdBufSourceState.input.consts[126][2] = v22;
    gfxCmdBufSourceState.input.consts[126][3] = v23;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL5);
    rv = ru + dra;
    g = g + dga;
    b = b + db;
    v18 = g * sampleWeight[6];
    v19 = b * sampleWeight[6];
    v20 = sampleTaps[6] * pSize;
    gfxCmdBufSourceState.input.consts[127][0] = rv * sampleWeight[6];
    gfxCmdBufSourceState.input.consts[127][1] = v18;
    gfxCmdBufSourceState.input.consts[127][2] = v19;
    gfxCmdBufSourceState.input.consts[127][3] = v20;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL6);
    rw = rv + dra;
    g = g + dga;
    b = b + db;
    v15 = g * sampleWeight[7];
    v16 = b * sampleWeight[7];
    v17 = sampleTaps[7] * pSize;
    gfxCmdBufSourceState.input.consts[128][0] = rw * sampleWeight[7];
    gfxCmdBufSourceState.input.consts[128][1] = v15;
    gfxCmdBufSourceState.input.consts[128][2] = v16;
    gfxCmdBufSourceState.input.consts[128][3] = v17;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL7);
    rx = rw + dra;
    g = g + dga;
    b = b + db;
    v12 = g * sampleWeight[8];
    v13 = b * sampleWeight[8];
    v14 = sampleTaps[8] * pSize;
    gfxCmdBufSourceState.input.consts[129][0] = rx * sampleWeight[8];
    gfxCmdBufSourceState.input.consts[129][1] = v12;
    gfxCmdBufSourceState.input.consts[129][2] = v13;
    gfxCmdBufSourceState.input.consts[129][3] = v14;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL8);
    ry = rx + dra;
    g = g + dga;
    b = b + db;
    v9 = g * sampleWeight[9];
    v10 = b * sampleWeight[9];
    v11 = sampleTaps[9] * pSize;
    gfxCmdBufSourceState.input.consts[130][0] = ry * sampleWeight[9];
    gfxCmdBufSourceState.input.consts[130][1] = v9;
    gfxCmdBufSourceState.input.consts[130][2] = v10;
    gfxCmdBufSourceState.input.consts[130][3] = v11;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL9);
    rz = ry + dra;
    g = g + dga;
    b = b + db;
    v6 = g * sampleWeight[10];
    v7 = b * sampleWeight[10];
    v8 = sampleTaps[10] * pSize;
    gfxCmdBufSourceState.input.consts[131][0] = rz * sampleWeight[10];
    gfxCmdBufSourceState.input.consts[131][1] = v6;
    gfxCmdBufSourceState.input.consts[131][2] = v7;
    gfxCmdBufSourceState.input.consts[131][3] = v8;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLA);
    rba = rz + dra;
    g = g + dga;
    b = b + db;
    Vec4Set(
      gfxCmdBufSourceState.input.consts[132],
      rba * sampleWeight[11],
      g * sampleWeight[11],
      b * sampleWeight[11],
      sampleTaps[11] * pSize);
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLB);
    rbb = rba + dra;
    g = g + dga;
    b = b + db;
    Vec4Set(
      gfxCmdBufSourceState.input.consts[133],
      rbb * sampleWeight[12],
      g * sampleWeight[12],
      b * sampleWeight[12],
      sampleTaps[12] * pSize);
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLC);
    rbc = rbb + dra;
    g = g + dga;
    b = b + db;
    Vec4Set(
      gfxCmdBufSourceState.input.consts[134],
      rbc * sampleWeight[13],
      g * sampleWeight[13],
      b * sampleWeight[13],
      sampleTaps[13] * pSize);
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLD);
    rbd = rbc + dra;
    g = g + dga;
    b = b + db;
    Vec4Set(
      gfxCmdBufSourceState.input.consts[135],
      rbd * sampleWeight[14],
      g * sampleWeight[14],
      b * sampleWeight[14],
      sampleTaps[14] * pSize);
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLE);
    g = g + dga;
    b = b + db;
    R_SetCodeConstant(
      &gfxCmdBufSourceState,
      CONST_SRC_CODE_POSTFX_CONTROLF,
      (float)(rbd + dra) * sampleWeight[15],
      g * sampleWeight[15],
      b * sampleWeight[15],
      sampleTaps[15] * pSize);
    wr = viewInfo->bloom.bloomStreakYTintControl[0];
    wg = viewInfo->bloom.bloomStreakYTintControl[1];
    wba = viewInfo->bloom.bloomStreakYTintControl[2];
    rbe = viewInfo->bloom.bloomStreakYTint[0];
    g = viewInfo->bloom.bloomStreakYTint[1];
    b = viewInfo->bloom.bloomStreakYTint[2];
    g = g / 8.0;
    b = b / 8.0;
    R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_HDRCONTROL_0, wr, wg, wba, viewInfo->bloom.bloomStreakYTintControl[3]);
    R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_HDRCONTROL_1, rbe / 8.0, g, b, 1.0);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, *dstRt);
    R_SetRenderTarget(gfxCmdBufContext, *dstRt);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x23u, gfxRenderTargets[*srcRt].image);
    RB_Filter(rgp.bloomStreakY, viewInfo);
    v94 = *srcRt;
    *srcRt = *dstRt;
    *dstRt = v94;
  }
}

#if 0
void __cdecl RB_SetBlurConstants(float radius, float textureScaler)
{
  double v2; // xmm0_8
  long double v3; // [esp+0h] [ebp-A8h]
  float v4; // [esp+0h] [ebp-A8h]
  float v5; // [esp+4h] [ebp-A4h]
  float v6; // [esp+8h] [ebp-A0h]
  float v7; // [esp+Ch] [ebp-9Ch]
  float v8; // [esp+10h] [ebp-98h]
  float v9; // [esp+14h] [ebp-94h]
  float v10; // [esp+18h] [ebp-90h]
  float v11; // [esp+20h] [ebp-88h]
  float v12; // [esp+2Ch] [ebp-7Ch]
  float v13; // [esp+30h] [ebp-78h]
  float v14; // [esp+34h] [ebp-74h]
  float v15; // [esp+44h] [ebp-64h]
  int j; // [esp+48h] [ebp-60h]
  int i; // [esp+4Ch] [ebp-5Ch]
  float t; // [esp+50h] [ebp-58h]
  float blurWeights[12]; // [esp+64h] [ebp-44h]
  float tap67; // [esp+94h] [ebp-14h]
  float tap89; // [esp+98h] [ebp-10h]
  float x; // [esp+9Ch] [ebp-Ch]
  float tapAB; // [esp+A0h] [ebp-8h]
  float tap45; // [esp+A4h] [ebp-4h]

  if ( (float)(radius - 3.0) < 0.0 )
    v15 = radius;
  else
    v15 = 3.0f;
  if ( (float)(1.0 - radius) < 0.0 )
    v10 = v15;
  else
    v10 = 1.0f;
  x = 0.5f;
  t = 0.0f;
  for ( i = 0; i < 12; ++i )
  {
    v2 = (float)((float)(x * x) * (float)(-0.5 / (float)(v10 * v10)));
    __libm_sse2_exp(v3);
    *(float *)&v2 = v2;
    blurWeights[i] = *(float *)&v2;
    t = (float)(*(float *)&v2 + *(float *)&v2) + t;
    x = x + 1.0;
  }

  for ( j = 0; j < 12; ++j )
    blurWeights[j] = blurWeights[j] / t;
  if ( (float)(blurWeights[0] + blurWeights[1]) == 0.0 )
    v9 = 0.0f;
  else
    v9 = (float)(blurWeights[1] / (float)(blurWeights[0] + blurWeights[1])) + 0.0;
  if ( (float)(blurWeights[2] + blurWeights[3]) == 0.0 )
    v8 = 0.0f;
  else
    v8 = (float)(blurWeights[3] / (float)(blurWeights[2] + blurWeights[3])) + 2.0;
  if ( (float)(blurWeights[4] + blurWeights[5]) == 0.0 )
    v7 = 0.0f;
  else
    v7 = (float)(blurWeights[5] / (float)(blurWeights[4] + blurWeights[5])) + 4.0;
  tap45 = v7;
  if ( (float)(blurWeights[6] + blurWeights[7]) == 0.0 )
    v6 = 0.0f;
  else
    v6 = (float)(blurWeights[7] / (float)(blurWeights[6] + blurWeights[7])) + 6.0;
  tap67 = v6;
  if ( (float)(blurWeights[8] + blurWeights[9]) == 0.0 )
    v5 = 0.0f;
  else
    v5 = (float)(blurWeights[9] / (float)(blurWeights[8] + blurWeights[9])) + 8.0;
  tap89 = v5;
  if ( (float)(blurWeights[10] + blurWeights[11]) == 0.0 )
    v4 = 0.0f;
  else
    v4 = (float)(blurWeights[11] / (float)(blurWeights[10] + blurWeights[11])) + 10.0;
  tap45 = tap45 * textureScaler;
  tap67 = tap67 * textureScaler;
  tap89 = tap89 * textureScaler;
  tapAB = v4 * textureScaler;
  gfxCmdBufSourceState.input.consts[121][0] = v9 * textureScaler;
  gfxCmdBufSourceState.input.consts[121][1] = v8 * textureScaler;
  gfxCmdBufSourceState.input.consts[121][2] = tap45;
  gfxCmdBufSourceState.input.consts[121][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, 0x79u);
  gfxCmdBufSourceState.input.consts[122][0] = tap67;
  gfxCmdBufSourceState.input.consts[122][1] = tap89;
  gfxCmdBufSourceState.input.consts[122][2] = tapAB;
  gfxCmdBufSourceState.input.consts[122][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, 0x7Au);
  v12 = blurWeights[2] + blurWeights[3];
  v13 = blurWeights[4] + blurWeights[5];
  v14 = blurWeights[6] + blurWeights[7];
  gfxCmdBufSourceState.input.consts[123][0] = blurWeights[0] + blurWeights[1];
  gfxCmdBufSourceState.input.consts[123][1] = v12;
  gfxCmdBufSourceState.input.consts[123][2] = v13;
  gfxCmdBufSourceState.input.consts[123][3] = v14;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, 0x7Bu);
  v11 = blurWeights[10] + blurWeights[11];
  gfxCmdBufSourceState.input.consts[124][0] = blurWeights[8] + blurWeights[9];
  gfxCmdBufSourceState.input.consts[124][1] = v11;
  gfxCmdBufSourceState.input.consts[124][2] = 0.0f;
  gfxCmdBufSourceState.input.consts[124][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, 0x7Cu);
}
#endif

// aislop
void RB_SetBlurConstants(float radius, float textureScaler)
{
    float sigma;
    float x;
    float t = 0.0f;
    float blurWeights[12];
    int i;

    // Clamp radius into [1, 3]
    if (radius > 3.0f)
        sigma = 3.0f;
    else if (radius < 1.0f)
        sigma = 1.0f;
    else
        sigma = radius;

    // Generate Gaussian weights
    x = 0.5f;
    for (i = 0; i < 12; ++i)
    {
        float exponent = -(x * x) / (2.0f * sigma * sigma);
        float w = expf(exponent);

        blurWeights[i] = w;
        t += 2.0f * w;
        x += 1.0f;
    }

    // Normalize
    for (i = 0; i < 12; ++i)
        blurWeights[i] /= t;

    // Compute bilinear tap offsets
    float tap01 = (blurWeights[0] + blurWeights[1]) != 0.0f
        ? (blurWeights[1] / (blurWeights[0] + blurWeights[1])) + 0.0f
        : 0.0f;

    float tap23 = (blurWeights[2] + blurWeights[3]) != 0.0f
        ? (blurWeights[3] / (blurWeights[2] + blurWeights[3])) + 2.0f
        : 0.0f;

    float tap45 = (blurWeights[4] + blurWeights[5]) != 0.0f
        ? (blurWeights[5] / (blurWeights[4] + blurWeights[5])) + 4.0f
        : 0.0f;

    float tap67 = (blurWeights[6] + blurWeights[7]) != 0.0f
        ? (blurWeights[7] / (blurWeights[6] + blurWeights[7])) + 6.0f
        : 0.0f;

    float tap89 = (blurWeights[8] + blurWeights[9]) != 0.0f
        ? (blurWeights[9] / (blurWeights[8] + blurWeights[9])) + 8.0f
        : 0.0f;

    float tapAB = (blurWeights[10] + blurWeights[11]) != 0.0f
        ? (blurWeights[11] / (blurWeights[10] + blurWeights[11])) + 10.0f
        : 0.0f;

    // Apply texture scaling
    tap01 *= textureScaler;
    tap23 *= textureScaler;
    tap45 *= textureScaler;
    tap67 *= textureScaler;
    tap89 *= textureScaler;
    tapAB *= textureScaler;

    // Upload tap offsets
    gfxCmdBufSourceState.input.consts[121][0] = tap01;
    gfxCmdBufSourceState.input.consts[121][1] = tap23;
    gfxCmdBufSourceState.input.consts[121][2] = tap45;
    gfxCmdBufSourceState.input.consts[121][3] = 0.0f;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);

    gfxCmdBufSourceState.input.consts[122][0] = tap67;
    gfxCmdBufSourceState.input.consts[122][1] = tap89;
    gfxCmdBufSourceState.input.consts[122][2] = tapAB;
    gfxCmdBufSourceState.input.consts[122][3] = 0.0f;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);

    // Upload combined weights
    gfxCmdBufSourceState.input.consts[123][0] = blurWeights[0] + blurWeights[1];
    gfxCmdBufSourceState.input.consts[123][1] = blurWeights[2] + blurWeights[3];
    gfxCmdBufSourceState.input.consts[123][2] = blurWeights[4] + blurWeights[5];
    gfxCmdBufSourceState.input.consts[123][3] = blurWeights[6] + blurWeights[7];
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2);

    gfxCmdBufSourceState.input.consts[124][0] = blurWeights[8] + blurWeights[9];
    gfxCmdBufSourceState.input.consts[124][1] = blurWeights[10] + blurWeights[11];
    gfxCmdBufSourceState.input.consts[124][2] = 0.0f;
    gfxCmdBufSourceState.input.consts[124][3] = 0.0f;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL3);
}

void __cdecl RB_SetFilmCurveConstants(const GfxViewInfo *viewInfo)
{
  float D; // [esp+Ch] [ebp-20h]
  float A; // [esp+10h] [ebp-1Ch]
  float F; // [esp+18h] [ebp-14h]
  float C; // [esp+1Ch] [ebp-10h]
  float B; // [esp+20h] [ebp-Ch]
  float E; // [esp+28h] [ebp-4h]

  A = viewInfo->film.sCurveShoulderStrength;
  B = viewInfo->film.sCurveLinearStrength;
  C = viewInfo->film.sCurveLinearAngle;
  D = viewInfo->film.sCurveToeStrength;
  E = viewInfo->film.sCurveToeNumerator;
  F = viewInfo->film.sCurveToeDenominator;
  gfxCmdBufSourceState.input.consts[121][0] = A;
  gfxCmdBufSourceState.input.consts[121][1] = B;
  gfxCmdBufSourceState.input.consts[121][2] = D * F;
  gfxCmdBufSourceState.input.consts[121][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
  gfxCmdBufSourceState.input.consts[122][0] = A;
  gfxCmdBufSourceState.input.consts[122][1] = C * B;
  gfxCmdBufSourceState.input.consts[122][2] = D * E;
  gfxCmdBufSourceState.input.consts[122][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
  gfxCmdBufSourceState.input.consts[123][0] = (-(E)) / F;
  gfxCmdBufSourceState.input.consts[123][1] = 1.0
                                            / (float)((float)((float)((float)((float)((float)(A * 8.0) + (float)(C * B))
                                                                            * 8.0)
                                                                    + (float)(D * E))
                                                            / (float)((float)((float)((float)(A * 8.0) + B) * 8.0)
                                                                    + (float)(D * F)))
                                                    - (float)(E / F));
  gfxCmdBufSourceState.input.consts[123][2] = 0.0f;
  gfxCmdBufSourceState.input.consts[123][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2);
}

void    RB_SetVisionSetColorCorrection(const GfxViewInfo *viewInfo)
{
    float filmMidEnd; // xmm0_4
    float v3; // xmm0_4
    float v4; // xmm0_4
    float midEAdd; // [esp+18h] [ebp-274h]
    float midEMul; // [esp+1Ch] [ebp-270h]
    float midSAdd; // [esp+20h] [ebp-26Ch]
    float midSMul; // [esp+24h] [ebp-268h]
    float lE; // [esp+30h] [ebp-25Ch]
    float lS; // [esp+34h] [ebp-258h]
    float v11; // [esp+3Ch] [ebp-250h]
    float v12; // [esp+3Ch] [ebp-250h]
    float midS; // [esp+48h] [ebp-244h]
    GfxMatrix finalMatrix; // [esp+110h] [ebp-17Ch] BYREF
    GfxMatrix tempMatrix; // [esp+150h] [ebp-13Ch] BYREF
    GfxMatrix saturationMatrix; // [esp+190h] [ebp-FCh] BYREF
    GfxMatrix hueMatrix; // [esp+1D0h] [ebp-BCh] BYREF
    GfxMatrix whiteTempMatrix; // [esp+210h] [ebp-7Ch] BYREF

    const GfxFilm &film = viewInfo->film;
    const float colorScale = 1.0f - 2.0f * film.invert;

    if (r_filmTweakRangeDebug->current.enabled)
    {
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0, 0.25f, 0.5f, 0.25f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1, 0.0f, 0.0f, 0.0f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2, 0.25f, 0.5f, 0.25f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL3, 0.0f, 0.0f, 0.0f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL4, 0.25f, 0.5f, 0.25f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL5, 0.25f, 0.5f, 0.25f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL6, 0.25f, 0.5f, 0.25f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL7, 0.25f, 0.5f, 0.25f, 0.0f);
        R_SetCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL8, 0.0f, 0.0f, 0.0f, 0.0f);
    }
    else
    {
        const float *tints[] = {film.filmDarkTint, film.filmMidTint, film.filmLightTint};
        for (int range = 0; range < 3; ++range)
        {
            colorTempMatrix(whiteTempMatrix.m, film.filmColorTemp[range]);
            colorHueMatrix(hueMatrix.m, film.filmHue[range]);
            colorSaturationMatrix(saturationMatrix.m, film.filmSaturation[range]);
            MatrixMultiply44(whiteTempMatrix.m, hueMatrix.m, tempMatrix.m);
            MatrixMultiply44(tempMatrix.m, saturationMatrix.m, finalMatrix.m);

            const float contrast = film.filmContrast[range];
            const float bias = (0.5f * (1.0f - contrast) + film.brightness) * colorScale + film.invert;
            for (int channel = 0; channel < 3; ++channel)
            {
                const float tint = tints[range][channel] * contrast * colorScale;
                const auto constant = static_cast<CodeConstant>(CONST_SRC_CODE_POSTFX_CONTROL0 + range * 3 + channel);
                R_SetCodeConstant(&gfxCmdBufSourceState, constant, finalMatrix.m[0][channel] * tint,
                    finalMatrix.m[1][channel] * tint, finalMatrix.m[2][channel] * tint, bias);
            }
        }
    }

    R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL9, viewInfo->film.filmBleach[0], viewInfo->film.filmBleach[1], viewInfo->film.filmBleach[2], 1.0);

    midS = viewInfo->film.filmMidStart;
    if (midS <= viewInfo->film.filmMidEnd)
        filmMidEnd = viewInfo->film.filmMidEnd;
    else
        filmMidEnd = viewInfo->film.filmMidStart;
    v11 = midS - (float)(midS * viewInfo->film.filmDarkFeather);
    lS = filmMidEnd;
    lE = (float)((float)(1.0 - filmMidEnd) * viewInfo->film.filmLightFeather) + filmMidEnd;
    if (v11 == midS)
        v3 = v11 - 0.000061035156;
    else
        v3 = midS - (float)(midS * viewInfo->film.filmDarkFeather);
    v12 = v3;
    if (lS == lE)
        v4 = lE + 0.000061035156;
    else
        v4 = lE;
    midSMul = 1.0 / (float)(midS - v12);
    midSAdd = (-(v12)) * midSMul;
    midEMul = 1.0 / (float)(v4 - lS);
    midEAdd = (-(lS)) * midEMul;

    R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROLA, midSMul, midSAdd, midEMul, midEAdd);
}

void __cdecl RB_BloomLDR(const GfxViewInfo *viewInfo)
{
    float v1; // [esp+14h] [ebp-50h]
    float v2; // [esp+18h] [ebp-4Ch]
    float v3; // [esp+1Ch] [ebp-48h]
    float v4; // [esp+28h] [ebp-3Ch]
    float v5; // [esp+2Ch] [ebp-38h]
    float v6; // [esp+30h] [ebp-34h]
    float v7; // [esp+3Ch] [ebp-28h]
    float v8; // [esp+40h] [ebp-24h]
    float v9; // [esp+44h] [ebp-20h]
    float v10; // [esp+50h] [ebp-14h]
    float v11; // [esp+54h] [ebp-10h]
    float v12; // [esp+58h] [ebp-Ch]
    GfxRenderTargetId srcRt; // [esp+61h] [ebp-3h] BYREF
    GfxRenderTargetId dstRt; // [esp+62h] [ebp-2h] BYREF
    GfxRenderTargetId tmp; // [esp+63h] [ebp-1h]

    PROF_SCOPED("LDR Bloom");

    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_MIP1);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_MIP1);
    v10 = -2.0 / (float)gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].height;
    v11 = 2.0 / (float)gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].width;
    v12 = 2.0 / (float)gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].height;
    gfxCmdBufSourceState.input.consts[121][0] = -2.0 / (float)gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].width;
    gfxCmdBufSourceState.input.consts[121][1] = v10;
    gfxCmdBufSourceState.input.consts[121][2] = v11;
    gfxCmdBufSourceState.input.consts[121][3] = v12;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    RB_Filter(rgp.bloomDownsampleLDR, viewInfo);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_MIP2);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_MIP2);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP1].image);
    RB_Filter(rgp.resampleFinal, viewInfo);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_MIP3);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_MIP3);
    v7 = -2.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP2].height;
    v8 = 2.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP2].width;
    v9 = 2.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP2].height;
    gfxCmdBufSourceState.input.consts[121][0] = -2.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP2].width;
    gfxCmdBufSourceState.input.consts[121][1] = v7;
    gfxCmdBufSourceState.input.consts[121][2] = v8;
    gfxCmdBufSourceState.input.consts[121][3] = v9;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP2].image);
    RB_Filter(rgp.bloomDownsampleConvolution, viewInfo);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_MIP3_PING);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_MIP3_PING);
    RB_SetBloomConstants(viewInfo);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].image);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x23u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].image);
    RB_Filter(rgp.bloomRemap, viewInfo);
    RB_SetBlurConstants(viewInfo->bloom.bloomBlurRadius, 1.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].width);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_MIP3_PONG);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_MIP3_PONG);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3_PING].image);
    RB_Filter(rgp.bloomBlurX, viewInfo);
    RB_SetBlurConstants(viewInfo->bloom.bloomBlurRadius, 1.0 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].height);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_BLOOM_MIP3_PING);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_BLOOM_MIP3_PING);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3_PONG].image);
    RB_Filter(rgp.bloomBlurY, viewInfo);
    srcRt = R_RENDERTARGET_BLOOM_MIP3_PING;
    dstRt = R_RENDERTARGET_BLOOM_MIP3_PONG;
    RB_BloomStreak(viewInfo, &srcRt, &dstRt);
    v4 = 0.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].height;
    v5 = 0.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].width;
    v6 = -1.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].height;
    gfxCmdBufSourceState.input.consts[121][0] = 1.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].width;
    gfxCmdBufSourceState.input.consts[121][1] = v4;
    gfxCmdBufSourceState.input.consts[121][2] = v5;
    gfxCmdBufSourceState.input.consts[121][3] = v6;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    v1 = -0.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].height;
    v2 = -0.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].width;
    v3 = 1.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].height;
    gfxCmdBufSourceState.input.consts[122][0] = -1.5 / (float)gfxRenderTargets[R_RENDERTARGET_BLOOM_MIP3].width;
    gfxCmdBufSourceState.input.consts[122][1] = v1;
    gfxCmdBufSourceState.input.consts[122][2] = v2;
    gfxCmdBufSourceState.input.consts[122][3] = v3;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, dstRt);
    R_SetRenderTarget(gfxCmdBufContext, dstRt);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[srcRt].image);
    RB_Filter(rgp.bloomSmoothA, viewInfo);
    tmp = srcRt;
    srcRt = dstRt;
    dstRt = tmp;
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
    RB_SetFilmCurveConstants(viewInfo);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x23u, gfxRenderTargets[srcRt].image);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x24u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    RB_Filter(rgp.bloomApplyLDR, viewInfo);
    RB_SetVisionSetColorCorrection(viewInfo);
    R_Resolve(gfxCmdBufContext, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0xAu, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    RB_Filter(rgp.postFxColorMaterial, viewInfo);
}

bool __cdecl R_UsingDoubleVision(const GfxViewInfo *viewInfo)
{
    return viewInfo->doubleVision.cur > 0.0;
}

bool __cdecl RB_UsingColorManipulation(const GfxViewInfo *viewInfo)
{
    if ( !viewInfo
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp", 2191, 0, "%s", "viewInfo") )
    {
        __debugbreak();
    }
    return viewInfo->film.filmLut >= 1.0 || viewInfo->film.enabled;
}

#if 0
void __cdecl RB_PoisonFX(const GfxViewInfo *viewInfo)
{
  double v1; // xmm0_8
  double v2; // xmm0_8
  double v3; // xmm0_8
  double v4; // xmm0_8
  double v5; // xmm0_8
  long double v6; // [esp+10h] [ebp-5Ch]
  long double v7; // [esp+10h] [ebp-5Ch]
  long double v8; // [esp+10h] [ebp-5Ch]
  long double v9; // [esp+10h] [ebp-5Ch]
  long double v10; // [esp+10h] [ebp-5Ch]
  long double v11; // [esp+10h] [ebp-5Ch]
  long double v12; // [esp+10h] [ebp-5Ch]
  float v13; // [esp+1Ch] [ebp-50h]
  float v14; // [esp+1Ch] [ebp-50h]
  float v15; // [esp+20h] [ebp-4Ch]
  float v16; // [esp+20h] [ebp-4Ch]
  float v17; // [esp+24h] [ebp-48h]
  float v18; // [esp+24h] [ebp-48h]
  float dvision0a; // [esp+2Ch] [ebp-40h]
  float dvision0; // [esp+2Ch] [ebp-40h]
  float dvision0b; // [esp+2Ch] [ebp-40h]
  float v22; // [esp+34h] [ebp-38h]
  float v23; // [esp+38h] [ebp-34h]
  float x; // [esp+44h] [ebp-28h]
  float v25; // [esp+48h] [ebp-24h]
  float pulseX1; // [esp+54h] [ebp-18h]
  float pulseX1a; // [esp+54h] [ebp-18h]
  float v28; // [esp+58h] [ebp-14h]
  float v29; // [esp+5Ch] [ebp-10h]
  float v30; // [esp+5Ch] [ebp-10h]

  R_SetRenderTargetSize(&gfxCmdBufSourceState, 3u);
  R_SetRenderTarget(gfxCmdBufContext, 3u);
  v29 = r_poisonFX_pulse->current.value - 1.0;
  if ( v29 < 0.0 )
    v29 = 0.0f;
  v30 = (float)((float)((float)(-2.0 * v29) + 3.0) * v29) * v29;
  pulseX1 = viewInfo->sceneDef.floatTime / 8.4499998;
  v1 = (float)((float)((float)(viewInfo->sceneDef.floatTime / 10.0) * 3.1415927) * 2.0);
  __libm_sse2_sin(v6);
  *(float *)&v1 = v1;
  v28 = r_poisonFX_warpX->current.value * *(float *)&v1;
  __libm_sse2_sin(v7);
  pulseX1a = r_poisonFX_warpY->current.value * (float)((float)((float)(pulseX1 * 3.1415927) * 2.0) + 1.5707964);
  x = viewInfo->sceneDef.floatTime / 4.2249999;
  v2 = (float)((float)((float)(viewInfo->sceneDef.floatTime / 5.0) * 3.1415927) * 2.0);
  __libm_sse2_sin(v8);
  *(float *)&v2 = v2;
  v25 = r_poisonFX_warpX->current.value * *(float *)&v2;
  __libm_sse2_sin(v9);
  v23 = (float)((float)((float)(1.0 - v30) * v28) + (float)(v30 * v25)) * viewInfo->poisonFx.curAmount;
  v22 = (float)((float)((float)(1.0 - v30) * pulseX1a)
              + (float)(v30
                      * (float)(r_poisonFX_warpY->current.value
                              * (float)((float)((float)(x * 3.1415927) * 2.0) + 1.5707964))))
      * viewInfo->poisonFx.curAmount;
  R_UpdateCodeConstant(
    &gfxCmdBufSourceState,
    0x79u,
    v23,
    v22,
    (float)(1.0 / (float)(1.0 - v23)) * 0.5,
    (float)(1.0 / (float)(1.0 - v22)) * 0.5);
  v3 = (float)(r_poisonFX_dvisionA->current.value * 0.017453292);
  __libm_sse2_cos(v10);
  *(float *)&v3 = v3;
  dvision0a = *(float *)&v3;
  v4 = (float)(r_poisonFX_dvisionA->current.value * 0.017453292);
  __libm_sse2_sin(v11);
  *(float *)&v4 = v4;
  dvision0 = dvision0a * r_poisonFX_dvisionX->current.value;
  v17 = *(float *)&v4 * r_poisonFX_dvisionY->current.value;
  v15 = viewInfo->sceneDef.floatTime / 4.0;
  if ( ((int)v15 & 1) != 0 )
  {
    v16 = 0.0f;
  }
  else
  {
    __libm_sse2_sin(v12);
    v16 = (float)(v15 * 3.1415927) * 3.25;
  }
  v13 = viewInfo->sceneDef.floatTime / 2.0;
  if ( ((int)v13 & 1) != 0 )
  {
    v14 = 0.0f;
  }
  else
  {
    __libm_sse2_sin(v12);
    v14 = (float)(v13 * 3.1415927) * 3.75;
  }
  v5 = (float)((float)((float)(viewInfo->sceneDef.floatTime / 12.0) * 3.1415927) * 2.0);
  __libm_sse2_cos(v12);
  *(float *)&v5 = v5;
  dvision0b = (float)((float)((float)(*(float *)&v5 * 1.25)
                            + (float)((float)((float)((float)(1.0 - v30) * v16) + (float)(v30 * v14)) + dvision0))
                    / viewInfo->fullSceneViewMesh->width)
            * viewInfo->poisonFx.curAmount;
  v18 = (float)(v17 / viewInfo->fullSceneViewMesh->height) * viewInfo->poisonFx.curAmount;
  R_UpdateCodeConstant(
    &gfxCmdBufSourceState,
    0x7Au,
    dvision0b + 0.5,
    v18 + 0.5,
    (-(dvision0b)) + 0.5,
    (-(v18)) + 0.5);
  RB_Filter(rgp.poisonFXMaterial, viewInfo);
}
#endif

#include <math.h>
#include "rb_logfile.h"
#include "rb_shade.h"
#include "r_state_utils.h"
#include "rb_imagefilter.h"
#include "r_image.h"

void RB_PoisonFX(const GfxViewInfo *viewInfo)
{
    float pulse, pulseSmooth;
    float warpX0, warpY0;
    float warpX1, warpY1;
    float finalWarpX, finalWarpY;
    float dvisionX, dvisionY;
    float dvisionPhase0, dvisionPhase1;
    float time;

    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);

    /* smooth pulse (clamped cubic) */
    pulse = r_poisonFX_pulse->current.value - 1.0f;
    if (pulse < 0.0f)
        pulse = 0.0f;

    pulseSmooth = pulse * pulse * (3.0f - 2.0f * pulse);

    /* primary warp */
    time = viewInfo->sceneDef.floatTime;

    warpX0 =
        r_poisonFX_warpX->current.value *
        sinf((time / 10.0f) * (2.0f * (float)M_PI));

    warpY0 =
        r_poisonFX_warpY->current.value *
        sinf((time / 8.45f) * (2.0f * (float)M_PI) + (float)M_PI_2);

    /* secondary warp */
    warpX1 =
        r_poisonFX_warpX->current.value *
        sinf((time / 5.0f) * (2.0f * (float)M_PI));

    warpY1 =
        r_poisonFX_warpY->current.value *
        sinf((time / 4.225f) * (2.0f * (float)M_PI) + (float)M_PI_2);

    /* blend warps by pulse */
    finalWarpX =
        ((1.0f - pulseSmooth) * warpX0 + pulseSmooth * warpX1) *
        viewInfo->poisonFx.curAmount;

    finalWarpY =
        ((1.0f - pulseSmooth) * warpY0 + pulseSmooth * warpY1) *
        viewInfo->poisonFx.curAmount;

    /* upload warp constants */
    R_UpdateCodeConstant(
        &gfxCmdBufSourceState,
        CONST_SRC_CODE_POSTFX_CONTROL0,
        finalWarpX,
        finalWarpY,
        (1.0f / (1.0f - finalWarpX)) * 0.5f,
        (1.0f / (1.0f - finalWarpY)) * 0.5f);

    /* double vision base direction */
    dvisionPhase0 = r_poisonFX_dvisionA->current.value * (float)(M_PI / 180.0);

    dvisionX =
        cosf(dvisionPhase0) *
        r_poisonFX_dvisionX->current.value;

    dvisionY =
        sinf(dvisionPhase0) *
        r_poisonFX_dvisionY->current.value;

    /* oscillating distortion phases */
    time = viewInfo->sceneDef.floatTime;

    if (((int)(time / 4.0f)) & 1)
        dvisionPhase0 = 0.0f;
    else
        dvisionPhase0 = sinf(time * (float)M_PI) * 3.25f;

    if (((int)(time / 2.0f)) & 1)
        dvisionPhase1 = 0.0f;
    else
        dvisionPhase1 = sinf(time * (float)M_PI) * 3.75f;

    /* final double vision offset */
    dvisionX =
        ((cosf((time / 12.0f) * (2.0f * (float)M_PI)) * 1.25f) +
            ((1.0f - pulseSmooth) * dvisionPhase0 + pulseSmooth * dvisionPhase1) +
            dvisionX)
        / viewInfo->fullSceneViewMesh->width
        * viewInfo->poisonFx.curAmount;

    dvisionY =
        (dvisionY / viewInfo->fullSceneViewMesh->height) *
        viewInfo->poisonFx.curAmount;

    /* upload double vision constants */
    R_UpdateCodeConstant(
        &gfxCmdBufSourceState,
        CONST_SRC_CODE_POSTFX_CONTROL1,
        dvisionX + 0.5f,
        dvisionY + 0.5f,
        -dvisionX + 0.5f,
        -dvisionY + 0.5f);

    /* final pass */
    RB_Filter(rgp.poisonFXMaterial, viewInfo);
}

// local variable allocation has failed, the output may be wrong!
static_assert(CONST_SRC_CODE_CAMERA_LOOK == 180 && CONST_SRC_CODE_CAMERA_UP == 181 && CONST_SRC_CODE_CAMERA_SIDE == 182
    && CONST_SRC_CODE_GENERIC_PARAM0 == 183 && CONST_SRC_CODE_GENERIC_PARAM3 == 186 && CONST_SRC_CODE_EYEOFFSET == 191
    && CONST_SRC_CODE_DLIGHT_POSITION == 146 && CONST_SRC_CODE_DLIGHT_SPOT_MATRIX_0 == 151
    && CONST_SRC_CODE_DLIGHT_SHADOW_LOOKUP_MATRIX_0 == 157, "code constant slots used by the generic filter");
static_assert(CONST_SRC_CODE_DLIGHT_DIFFUSE == CONST_SRC_CODE_DLIGHT_POSITION + 1
    && CONST_SRC_CODE_DLIGHT_SPECULAR == CONST_SRC_CODE_DLIGHT_POSITION + 2
    && CONST_SRC_CODE_DLIGHT_ATTENUATION == CONST_SRC_CODE_DLIGHT_POSITION + 3
    && CONST_SRC_CODE_DLIGHT_SPOT_MATRIX_3 == CONST_SRC_CODE_DLIGHT_SPOT_MATRIX_0 + 3
    && CONST_SRC_CODE_DLIGHT_SHADOW_LOOKUP_MATRIX_3 == CONST_SRC_CODE_DLIGHT_SHADOW_LOOKUP_MATRIX_0 + 3
    && CONST_SRC_CODE_GENERIC_PARAM1 == CONST_SRC_CODE_GENERIC_PARAM0 + 1
    && CONST_SRC_CODE_GENERIC_PARAM2 == CONST_SRC_CODE_GENERIC_PARAM0 + 2, "contiguous code constant groups");

static void RB_SetCodeConstant4(CodeConstant constant, float x, float y, float z, float w)
{
    float *slot = gfxCmdBufSourceState.input.consts[constant];
    slot[0] = x;
    slot[1] = y;
    slot[2] = z;
    slot[3] = w;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, constant);
}

static void RB_SetCodeConstantRow(CodeConstant constant, const float *row)
{
    RB_SetCodeConstant4(constant, row[0], row[1], row[2], row[3]);
}

// Which render targets one sampler of a generic filter pass reads: the target that has to be resolved before the pass
// (0 = none) and the target whose image is bound as the code image.
struct GenericFilterSampler
{
    unsigned __int8 resolveTarget;
    unsigned __int8 imageTarget;
};

void    RB_GenericFilterFX(const GfxViewInfo *viewInfo)
{
  const GfxGenericFilter *p_genericFilter = &viewInfo->genericFilter;
  const float (*viewMatrix)[4] = viewInfo->viewParms.viewMatrix.m;
  const float (*projectionMatrix)[4] = viewInfo->viewParms.projectionMatrix.m;
  float viewProjectionMatrix[4][4];
  MatrixMultiply44(viewMatrix, projectionMatrix, viewProjectionMatrix);

  for ( int i = 0; i < 3; ++i )
  {
    bool flaresDrawn = false;
    bool screenCleared = false;
    for ( int j = 0; j < 16; ++j )
    {
      if ( !p_genericFilter->passEnabled[i][j]
        || !p_genericFilter->passMaterial[i][j]
        || (p_genericFilter->passQuads[i][j] > 0
         && !((float)(p_genericFilter->passParam[i][j][4] * p_genericFilter->passFlareOcclusion[i][j]) > 0.0))
        || !r_superFlare_enable->current.enabled )
        continue;

      // Where the pass renders to: 1 and 2 are the post effect targets, 3 the scene; 4 (post sun) draws nothing.
      GfxRenderTargetId target;
      switch ( p_genericFilter->passTarget[i][j] )
      {
        case 1:
          target = R_RENDERTARGET_POST_EFFECT_0;
          break;
        case 2:
          target = R_RENDERTARGET_POST_EFFECT_1;
          break;
        case 3:
          target = R_RENDERTARGET_SCENE;
          break;
        default:
          continue;
      }

      GenericFilterSampler sampler0 = { 0, 0 };
      switch ( p_genericFilter->passSampler0[i][j] )
      {
        case 1:
          sampler0.resolveTarget = R_RENDERTARGET_POST_EFFECT_0;
          sampler0.imageTarget = R_RENDERTARGET_POST_EFFECT_0;
          break;
        case 2:
          sampler0.resolveTarget = R_RENDERTARGET_POST_EFFECT_1;
          sampler0.imageTarget = R_RENDERTARGET_POST_EFFECT_1;
          break;
        case 3:
          sampler0.resolveTarget = R_RENDERTARGET_SCENE;
          sampler0.imageTarget = R_RENDERTARGET_RESOLVED_SCENE;
          break;
        case 4:
          sampler0.resolveTarget = R_RENDERTARGET_NONE;
          sampler0.imageTarget = R_RENDERTARGET_RESOLVED_POST_SUN;
          break;
        default:
          break;
      }
      GenericFilterSampler sampler1 = { 0, 0 };
      switch ( p_genericFilter->passSampler1[i][j] )
      {
        case 1:
          sampler1.resolveTarget = R_RENDERTARGET_POST_EFFECT_0;
          sampler1.imageTarget = R_RENDERTARGET_POST_EFFECT_0;
          break;
        case 2:
          sampler1.resolveTarget = R_RENDERTARGET_POST_EFFECT_1;
          sampler1.imageTarget = R_RENDERTARGET_POST_EFFECT_1;
          break;
        case 3:
          sampler1.resolveTarget = R_RENDERTARGET_SCENE;
          sampler1.imageTarget = R_RENDERTARGET_RESOLVED_SCENE;
          break;
        case 4:
          sampler1.resolveTarget = R_RENDERTARGET_NONE;
          sampler1.imageTarget = R_RENDERTARGET_RESOLVED_POST_SUN;
          break;
        default:
          break;
      }

      if ( sampler0.resolveTarget == R_RENDERTARGET_POST_EFFECT_0 || sampler1.resolveTarget == R_RENDERTARGET_POST_EFFECT_0 )
      {
        R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_POST_EFFECT_0);
        R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_POST_EFFECT_0);
        R_Resolve(gfxCmdBufContext, gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_0].image);
      }
      if ( sampler0.resolveTarget == R_RENDERTARGET_POST_EFFECT_1 || sampler1.resolveTarget == R_RENDERTARGET_POST_EFFECT_1 )
      {
        R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_POST_EFFECT_1);
        R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_POST_EFFECT_1);
        R_Resolve(gfxCmdBufContext, gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_1].image);
      }
      if ( sampler0.resolveTarget == R_RENDERTARGET_SCENE || sampler1.resolveTarget == R_RENDERTARGET_SCENE )
      {
        R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
        R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
        GfxSurfaceObj *imageSurface = Image_GetSurface(gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
        iassert(imageSurface);
        Gfx_CopySurface(gfxRenderTargets[gfxCmdBufContext.state->renderTargetId].surface.color, nullptr, imageSurface,
                        nullptr, true);
        Gfx_Release(imageSurface);
      }
      if ( sampler0.imageTarget )
        R_SetCodeImageTexture(&gfxCmdBufSourceState, 0xDu, gfxRenderTargets[sampler0.imageTarget].image);
      if ( sampler1.imageTarget )
        R_SetCodeImageTexture(&gfxCmdBufSourceState, 0xEu, gfxRenderTargets[sampler1.imageTarget].image);
      R_SetRenderTargetSize(&gfxCmdBufSourceState, target);
      R_SetRenderTarget(gfxCmdBufContext, target);

      float param0to3[4] = {
        p_genericFilter->passParam[i][j][0],
        p_genericFilter->passParam[i][j][1],
        p_genericFilter->passParam[i][j][2],
        p_genericFilter->passParam[i][j][3]
      };
      if ( p_genericFilter->passQuads[i][j] > 0
        && p_genericFilter->passParam[i][j][0] == 0.0
        && p_genericFilter->passParam[i][j][1] == 0.0
        && p_genericFilter->passParam[i][j][2] == 0.0 )
      {
        param0to3[0] = p_genericFilter->sunPosition[0];
        param0to3[1] = p_genericFilter->sunPosition[1];
        param0to3[2] = p_genericFilter->sunPosition[2];
      }
      // The camera axes are the columns of the view matrix.
      RB_SetCodeConstant4(CONST_SRC_CODE_CAMERA_SIDE, viewMatrix[0][0], viewMatrix[1][0], viewMatrix[2][0], 0.0f);
      RB_SetCodeConstant4(CONST_SRC_CODE_CAMERA_UP, viewMatrix[0][1], viewMatrix[1][1], viewMatrix[2][1], 0.0f);
      RB_SetCodeConstant4(CONST_SRC_CODE_CAMERA_LOOK, viewMatrix[0][2], viewMatrix[1][2], viewMatrix[2][2], 0.0f);
      RB_SetCodeConstant4(
        CONST_SRC_CODE_EYEOFFSET,
        viewInfo->viewParms.origin[0],
        viewInfo->viewParms.origin[1],
        viewInfo->viewParms.origin[2],
        0.0f);
      // The filter shaders read the matrices through the (unused here) spot light and shadow lookup slots.
      for ( int row = 0; row < 4; ++row )
      {
        RB_SetCodeConstantRow((CodeConstant)(CONST_SRC_CODE_DLIGHT_SPOT_MATRIX_0 + row), viewProjectionMatrix[row]);
        RB_SetCodeConstantRow((CodeConstant)(CONST_SRC_CODE_DLIGHT_SHADOW_LOOKUP_MATRIX_0 + row), viewMatrix[row]);
        RB_SetCodeConstantRow((CodeConstant)(CONST_SRC_CODE_DLIGHT_POSITION + row), projectionMatrix[row]);
      }
      RB_SetCodeConstant4(CONST_SRC_CODE_GENERIC_PARAM0, param0to3[0], param0to3[1], param0to3[2], param0to3[3]);
      RB_SetCodeConstant4(
        CONST_SRC_CODE_GENERIC_PARAM1,
        p_genericFilter->passParam[i][j][4],
        p_genericFilter->passParam[i][j][5],
        p_genericFilter->passParam[i][j][6],
        p_genericFilter->passParam[i][j][7]);
      RB_SetCodeConstant4(
        CONST_SRC_CODE_GENERIC_PARAM2,
        p_genericFilter->passParam[i][j][8],
        p_genericFilter->passParam[i][j][9],
        p_genericFilter->passParam[i][j][10],
        p_genericFilter->passParam[i][j][11]);
      RB_SetCodeConstant4(
        CONST_SRC_CODE_GENERIC_PARAM3,
        p_genericFilter->passParam[i][j][12],
        p_genericFilter->passParam[i][j][13],
        (float)gfxRenderTargets[target].width,
        (float)gfxRenderTargets[target].height);
      R_Set2D(&gfxCmdBufSourceState);
      if ( p_genericFilter->passQuads[i][j] <= 0 )
      {
        RB_Filter(p_genericFilter->passMaterial[i][j], viewInfo);
      }
      else
      {
        const float flareIntensity = p_genericFilter->passParam[i][j][4] * p_genericFilter->passFlareOcclusion[i][j];
        if ( !screenCleared )
        {
          float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
          R_ClearScreen(1u, clearColor, 0.0, 0, 0);
          screenCleared = true;
        }
        RB_SetCodeConstant4(CONST_SRC_CODE_CAMERA_LOOK, flareIntensity, flareIntensity, flareIntensity, flareIntensity);
        RB_DrawSW4Quads(p_genericFilter->passMaterial[i][j], p_genericFilter->passQuads[i][j]);
        flaresDrawn = true;
      }
    }
    if ( flaresDrawn )
    {
        RB_SetBlurConstants(viewInfo->bloom.bloomBlurRadius, 1.0 / gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_1].width);
        R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_POST_EFFECT_1);
        R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_POST_EFFECT_1);
        R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_0].image);
        RB_Filter(rgp.bloomBlurX, viewInfo);
        RB_SetBlurConstants(viewInfo->bloom.bloomBlurRadius, 1.0 / gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_0].height);
        R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_POST_EFFECT_0);
        R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_POST_EFFECT_0);
        R_SetCodeImageTexture(&gfxCmdBufSourceState, 0x22u, gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_1].image);
        RB_Filter(rgp.bloomBlurY, viewInfo);
        gfxCmdBufSourceState.input.codeImageRenderTargetControl[13].packed = 0xC800062;
        R_SetRenderTargetSize(&gfxCmdBufSourceState, viewInfo->sceneComposition.mainScene);
        R_SetRenderTarget(gfxCmdBufContext, viewInfo->sceneComposition.mainScene);
        R_Set2D(&gfxCmdBufSourceState);
        RB_DrawFullSceneQuad(
            rgp.superFlareApply,
            viewInfo->sceneComposition.mainScene,
            0.0,
            0.0,
            1.0,
            1.0,
            GFX_PRIM_STATS_CODE);
        RB_EndTessSurface();
    }
  }
}

void __cdecl RB_FlameFX(const GfxViewInfo *viewInfo)
{
    float x; // [esp+10h] [ebp-34h]
    float v2; // [esp+2Ch] [ebp-18h]
    float fadeEffect; // [esp+3Ch] [ebp-8h]
    const Material *flameFxMaterial; // [esp+40h] [ebp-4h]

    R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
    flameFxMaterial = rgp.permapAssets.flameThrowerFXMaterial;
    R_UpdateCodeConstant(
        &gfxCmdBufSourceState,
        CONST_SRC_CODE_COMPOSITE_FX_OVERLAY_TEXCOORD,
        rgp.permapAssets.flameThrowerFXMaterial->info.textureAtlasColumnCount,
        rgp.permapAssets.flameThrowerFXMaterial->info.textureAtlasRowCount,
        (rgp.permapAssets.flameThrowerFXMaterial->info.textureAtlasColumnCount
            * rgp.permapAssets.flameThrowerFXMaterial->info.textureAtlasRowCount),
        viewInfo->flameFx.frameRate);
    if (viewInfo->flameFx.duration)
    {
        fadeEffect = 1.0
            - ((viewInfo->flameFx.duration - (viewInfo->flameFx.currentTime - viewInfo->flameFx.startMSec))
                / viewInfo->flameFx.duration);
        if ((fadeEffect - 1.0) < 0.0)
            v2 = 1.0
            - ((viewInfo->flameFx.duration - (viewInfo->flameFx.currentTime - viewInfo->flameFx.startMSec))
                / viewInfo->flameFx.duration);
        else
            v2 = 1.0f;
        if ((0.0 - fadeEffect) < 0.0)
            x = v2;
        else
            x = 0.0f;
        R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_FADE_EFFECT, x, 0.0, 0.0, 0.0);
    }
    else
    {
        R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_FADE_EFFECT, 0.0, 0.0, 0.0, 0.0);
    }
    if (viewInfo->flameFx.distortionScale[1] <= 0.0)
        R_UpdateCodeConstant(
            &gfxCmdBufSourceState,
            CONST_SRC_CODE_COMPOSITE_FX_DISTORTION,
            viewInfo->flameFx.distortionScale[0],
            viewInfo->flameFx.distortionScale[1],
            0.0,
            viewInfo->flameFx.distortionMagnitude);
    else
        R_UpdateCodeConstant(
            &gfxCmdBufSourceState,
            CONST_SRC_CODE_COMPOSITE_FX_DISTORTION,
            viewInfo->flameFx.distortionScale[0],
            viewInfo->flameFx.distortionScale[1],
            1.0 / viewInfo->flameFx.distortionScale[1],
            viewInfo->flameFx.distortionMagnitude);
    RB_Filter(flameFxMaterial, viewInfo);
}

void __cdecl RB_ElectrifiedFX(const GfxViewInfo *viewInfo)
{
    float x; // [esp+10h] [ebp-34h]
    float v2; // [esp+2Ch] [ebp-18h]
    const Material *electrifiedMtl; // [esp+3Ch] [ebp-8h]
    float fadeEffect; // [esp+40h] [ebp-4h]

    R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
    electrifiedMtl = rgp.permapAssets.electrifiedFXMaterial;
    R_UpdateCodeConstant(
        &gfxCmdBufSourceState,
        CONST_SRC_CODE_COMPOSITE_FX_OVERLAY_TEXCOORD,
        rgp.permapAssets.electrifiedFXMaterial->info.textureAtlasColumnCount,
        rgp.permapAssets.electrifiedFXMaterial->info.textureAtlasRowCount,
        (rgp.permapAssets.electrifiedFXMaterial->info.textureAtlasColumnCount
            * rgp.permapAssets.electrifiedFXMaterial->info.textureAtlasRowCount),
        viewInfo->electrifiedFx.frameRate);
    if (viewInfo->electrifiedFx.duration)
    {
        fadeEffect = 1.0
            - ((viewInfo->electrifiedFx.duration
                - (viewInfo->electrifiedFx.currentTime
                    - viewInfo->electrifiedFx.startMSec))
                / viewInfo->electrifiedFx.duration);
        if ((fadeEffect - 1.0) < 0.0)
            v2 = 1.0
            - ((viewInfo->electrifiedFx.duration - (viewInfo->electrifiedFx.currentTime - viewInfo->electrifiedFx.startMSec))
                / viewInfo->electrifiedFx.duration);
        else
            v2 = 1.0f;
        if ((0.0 - fadeEffect) < 0.0)
            x = v2;
        else
            x = 0.0f;
        R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_FADE_EFFECT, x, 0.0, 0.0, 0.0);
    }
    else
    {
        R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_FADE_EFFECT, 0.0, 0.0, 0.0, 0.0);
    }
    if (viewInfo->electrifiedFx.distortionScale[1] <= 0.0)
        R_UpdateCodeConstant(
            &gfxCmdBufSourceState,
            CONST_SRC_CODE_COMPOSITE_FX_DISTORTION,
            viewInfo->electrifiedFx.distortionScale[0],
            viewInfo->electrifiedFx.distortionScale[1],
            0.0,
            viewInfo->electrifiedFx.distortionMagnitude);
    else
        R_UpdateCodeConstant(
            &gfxCmdBufSourceState,
            CONST_SRC_CODE_COMPOSITE_FX_DISTORTION,
            viewInfo->electrifiedFx.distortionScale[0],
            viewInfo->electrifiedFx.distortionScale[1],
            1.0 / viewInfo->electrifiedFx.distortionScale[1],
            viewInfo->electrifiedFx.distortionMagnitude);
    RB_Filter(electrifiedMtl, viewInfo);
}

void __cdecl RB_TransportedFX(const GfxViewInfo *viewInfo)
{
    float x; // [esp+10h] [ebp-34h]
    float v2; // [esp+2Ch] [ebp-18h]
    const Material *transportedMtl; // [esp+3Ch] [ebp-8h]
    float fadeEffect; // [esp+40h] [ebp-4h]

    R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
    transportedMtl = rgp.permapAssets.transportedFXMaterial;
    R_UpdateCodeConstant(
        &gfxCmdBufSourceState,
        CONST_SRC_CODE_COMPOSITE_FX_OVERLAY_TEXCOORD,
        rgp.permapAssets.transportedFXMaterial->info.textureAtlasColumnCount,
        rgp.permapAssets.transportedFXMaterial->info.textureAtlasRowCount,
        (rgp.permapAssets.transportedFXMaterial->info.textureAtlasColumnCount
            * rgp.permapAssets.transportedFXMaterial->info.textureAtlasRowCount),
        viewInfo->transportedFx.frameRate);
    if (viewInfo->transportedFx.duration)
    {
        fadeEffect = 1.0
            - ((viewInfo->transportedFx.duration
                - (viewInfo->transportedFx.currentTime
                    - viewInfo->transportedFx.startMSec))
                / viewInfo->transportedFx.duration);
        if ((fadeEffect - 1.0) < 0.0)
            v2 = 1.0
            - ((viewInfo->transportedFx.duration - (viewInfo->transportedFx.currentTime - viewInfo->transportedFx.startMSec))
                / viewInfo->transportedFx.duration);
        else
            v2 = 1.0f;
        if ((0.0 - fadeEffect) < 0.0)
            x = v2;
        else
            x = 0.0f;
        R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_FADE_EFFECT, x, 0.0, 0.0, 0.0);
    }
    else
    {
        R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_FADE_EFFECT, 0.0, 0.0, 0.0, 0.0);
    }
    if (viewInfo->transportedFx.distortionScale[1] <= 0.0)
        R_UpdateCodeConstant(
            &gfxCmdBufSourceState,
            CONST_SRC_CODE_COMPOSITE_FX_DISTORTION,
            viewInfo->transportedFx.distortionScale[0],
            viewInfo->transportedFx.distortionScale[1],
            0.0,
            viewInfo->transportedFx.distortionMagnitude);
    else
        R_UpdateCodeConstant(
            &gfxCmdBufSourceState,
            CONST_SRC_CODE_COMPOSITE_FX_DISTORTION,
            viewInfo->transportedFx.distortionScale[0],
            viewInfo->transportedFx.distortionScale[1],
            1.0 / viewInfo->transportedFx.distortionScale[1],
            viewInfo->transportedFx.distortionMagnitude);
    RB_Filter(transportedMtl, viewInfo);
}

void __cdecl RB_WaterSheetingFX(const GfxViewInfo *viewInfo)
{
    float distortionMagnitude; // [esp+8h] [ebp-4Ch]
    float v2; // [esp+14h] [ebp-40h]
    float v3; // [esp+18h] [ebp-3Ch]
    float v4; // [esp+24h] [ebp-30h]
    float v5; // [esp+28h] [ebp-2Ch]
    float gameTimeVec[4]; // [esp+38h] [ebp-1Ch] BYREF
    float y_speed; // [esp+48h] [ebp-Ch]
    float fadeEffect; // [esp+4Ch] [ebp-8h]
    float x_speed; // [esp+50h] [ebp-4h]

    R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
    R_CalcGameTimeVec(gfxCmdBufSourceState.sceneDef.floatTime, gameTimeVec);
    x_speed = viewInfo->waterSheetingFx.distortionScale[0];
    if (viewInfo->waterSheetingFx.distortionScale[1] <= 0.0)
        y_speed = 0.0f;
    else
        y_speed = 1.0 / viewInfo->waterSheetingFx.distortionScale[1];
    if (viewInfo->waterSheetingFx.duration)
        fadeEffect = 1.0
        - ((viewInfo->waterSheetingFx.duration
            - (viewInfo->waterSheetingFx.currentTime
                - viewInfo->waterSheetingFx.startMSec))
            / viewInfo->waterSheetingFx.duration);
    else
        fadeEffect = 0.0f;
    v4 = gameTimeVec[1] * 0.5;
    v5 = gameTimeVec[0] * 0.5;
    gfxCmdBufSourceState.input.consts[121][0] = 1.0f;
    gfxCmdBufSourceState.input.consts[121][1] = 0.475;
    gfxCmdBufSourceState.input.consts[121][2] = v4;
    gfxCmdBufSourceState.input.consts[121][3] = v5;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
    v2 = 1.0 - (gameTimeVec[3] * y_speed);
    v3 = (gameTimeVec[0] * x_speed) * 0.47499999;
    gfxCmdBufSourceState.input.consts[122][0] = gameTimeVec[0] * x_speed;
    gfxCmdBufSourceState.input.consts[122][1] = v2;
    gfxCmdBufSourceState.input.consts[122][2] = v3;
    gfxCmdBufSourceState.input.consts[122][3] = v2 * 0.47499999;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
    distortionMagnitude = viewInfo->waterSheetingFx.distortionMagnitude;
    gfxCmdBufSourceState.input.consts[123][0] = 1.0 - (2.0 * fadeEffect);
    gfxCmdBufSourceState.input.consts[123][1] = distortionMagnitude;
    gfxCmdBufSourceState.input.consts[123][2] = 0.0f;
    gfxCmdBufSourceState.input.consts[123][3] = 0.0f;
    R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2);
    RB_Filter(rgp.waterSheetingFXMaterial, viewInfo);
}

void __cdecl RB_ReviveFX(const GfxViewInfo *viewInfo)
{
  float reviveEdgeAmount; // [esp+1Ch] [ebp-108h]
  float v2; // [esp+28h] [ebp-FCh]
  float v3; // [esp+2Ch] [ebp-F8h]
  float v4; // [esp+30h] [ebp-F4h]
  float v5; // [esp+3Ch] [ebp-E8h]
  float v6; // [esp+40h] [ebp-E4h]
  float v7; // [esp+44h] [ebp-E0h]
  float v8; // [esp+50h] [ebp-D4h]
  float v9; // [esp+54h] [ebp-D0h]
  float v10; // [esp+58h] [ebp-CCh]
  float saturationMatrix[4][4]; // [esp+64h] [ebp-C0h] BYREF
  float finalMatrix[4][4]; // [esp+A4h] [ebp-80h] BYREF
  float whiteTempMatrix[4][4]; // [esp+E4h] [ebp-40h] BYREF

  PROF_SCOPED("RB_ReviveFX");

  RB_GaussianFilterImage(6.4000001, R_RENDERTARGET_RESOLVED_SCENE, R_RENDERTARGET_POST_EFFECT_0);
  R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
  R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
  R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
  colorTempMatrix(whiteTempMatrix, viewInfo->reviveFx.reviveEdgeColorTemp);
  colorSaturationMatrix(saturationMatrix, viewInfo->reviveFx.reviveEdgeSaturation);
  MatrixMultiply44(whiteTempMatrix, saturationMatrix, finalMatrix);
  finalMatrix[0][0] = (float)(viewInfo->reviveFx.reviveEdgeScale[0] * viewInfo->reviveFx.reviveEdgeContrast[0])
                    * finalMatrix[0][0];
  finalMatrix[1][0] = (float)(viewInfo->reviveFx.reviveEdgeScale[0] * viewInfo->reviveFx.reviveEdgeContrast[0])
                    * finalMatrix[1][0];
  finalMatrix[2][0] = (float)(viewInfo->reviveFx.reviveEdgeScale[0] * viewInfo->reviveFx.reviveEdgeContrast[0])
                    * finalMatrix[2][0];
  finalMatrix[0][1] = (float)(viewInfo->reviveFx.reviveEdgeScale[1] * viewInfo->reviveFx.reviveEdgeContrast[1])
                    * finalMatrix[0][1];
  finalMatrix[1][1] = (float)(viewInfo->reviveFx.reviveEdgeScale[1] * viewInfo->reviveFx.reviveEdgeContrast[1])
                    * finalMatrix[1][1];
  finalMatrix[2][1] = (float)(viewInfo->reviveFx.reviveEdgeScale[1] * viewInfo->reviveFx.reviveEdgeContrast[1])
                    * finalMatrix[2][1];
  finalMatrix[0][2] = (float)(viewInfo->reviveFx.reviveEdgeScale[2] * viewInfo->reviveFx.reviveEdgeContrast[2])
                    * finalMatrix[0][2];
  finalMatrix[1][2] = (float)(viewInfo->reviveFx.reviveEdgeScale[2] * viewInfo->reviveFx.reviveEdgeContrast[2])
                    * finalMatrix[1][2];
  finalMatrix[2][2] = (float)(viewInfo->reviveFx.reviveEdgeScale[2] * viewInfo->reviveFx.reviveEdgeContrast[2])
                    * finalMatrix[2][2];
  v8 = finalMatrix[1][0];
  v9 = finalMatrix[2][0];
  v10 = viewInfo->reviveFx.reviveEdgeOffset[0] + (float)((float)(1.0 - viewInfo->reviveFx.reviveEdgeContrast[0]) * 0.5);
  gfxCmdBufSourceState.input.consts[121][0] = finalMatrix[0][0];
  gfxCmdBufSourceState.input.consts[121][1] = v8;
  gfxCmdBufSourceState.input.consts[121][2] = v9;
  gfxCmdBufSourceState.input.consts[121][3] = v10;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL0);
  v5 = finalMatrix[1][1];
  v6 = finalMatrix[2][1];
  v7 = viewInfo->reviveFx.reviveEdgeOffset[1] + (float)((float)(1.0 - viewInfo->reviveFx.reviveEdgeContrast[1]) * 0.5);
  gfxCmdBufSourceState.input.consts[122][0] = finalMatrix[0][1];
  gfxCmdBufSourceState.input.consts[122][1] = v5;
  gfxCmdBufSourceState.input.consts[122][2] = v6;
  gfxCmdBufSourceState.input.consts[122][3] = v7;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL1);
  v2 = finalMatrix[1][2];
  v3 = finalMatrix[2][2];
  v4 = viewInfo->reviveFx.reviveEdgeOffset[2] + (float)((float)(1.0 - viewInfo->reviveFx.reviveEdgeContrast[2]) * 0.5);
  gfxCmdBufSourceState.input.consts[123][0] = finalMatrix[0][2];
  gfxCmdBufSourceState.input.consts[123][1] = v2;
  gfxCmdBufSourceState.input.consts[123][2] = v3;
  gfxCmdBufSourceState.input.consts[123][3] = v4;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL2);
  reviveEdgeAmount = viewInfo->reviveFx.reviveEdgeAmount;
  gfxCmdBufSourceState.input.consts[124][0] = viewInfo->reviveFx.reviveEdgeMaskAdjust;
  gfxCmdBufSourceState.input.consts[124][1] = reviveEdgeAmount;
  gfxCmdBufSourceState.input.consts[124][2] = 0.0f;
  gfxCmdBufSourceState.input.consts[124][3] = 0.0f;
  R_DirtyCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_POSTFX_CONTROL3);
  RB_Filter(rgp.reviveFXMaterial, viewInfo);
}

void __cdecl RB_ProcessPostEffects(const GfxViewInfo *viewInfo)
{
  float blurRadius; // [esp+58h] [ebp-8h]
  int savedregs; // [esp+60h] [ebp+0h] BYREF

  if ( !viewInfo
    && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp", 4305, 0, "%s", "viewInfo") )
  {
    __debugbreak();
  }
  RB_GetResolvedScene();
  RB_BloomLDR(viewInfo);
  if ( RB_UsingPostEffects(viewInfo) )
  {
    RB_GetResolvedScene();
    if ( RB_UsingFlameFX(viewInfo) )
    {
        PROF_SCOPED("RB_ApplyFlameFX");
        RB_FlameFX(viewInfo);
    }
    else
    {
      if ( RB_UsingReviveFX(viewInfo) )
      {
        PROF_SCOPED("RB_ApplyReviveFX");
        RB_ReviveFX(viewInfo);
        goto LABEL_29;
      }
      if ( RB_UsingElectrifiedFX(viewInfo) )
      {
        PROF_SCOPED("RB_ApplyElectrifiedFX");
        RB_ElectrifiedFX(viewInfo);
      }
      else if ( RB_UsingTransportedFX(viewInfo) )
      {
        PROF_SCOPED("RB_ApplyTransportedFX");
        RB_TransportedFX(viewInfo);
      }
      else if ( RB_UsingWaterSheetingFX(viewInfo) )
      {
        PROF_SCOPED("RB_WaterSheetingFX");
        RB_WaterSheetingFX(viewInfo);
      }
      else
      {
        if ( !RB_UsingPoison(viewInfo) )
        {
          if (!RB_UsingDepthOfFieldFX(viewInfo))
          {
            goto LABEL_29;
          }
          PROF_SCOPED("RB_ApplyDepthOfField");
          RB_ApplyDepthOfField(viewInfo);
          goto LABEL_29;
        }
        PROF_SCOPED("RB_PoisonFX");
        RB_PoisonFX(viewInfo);
      }
    }
LABEL_29:
    if ( RB_UsingGenericFilter(viewInfo) && !rg.renderHiResShot )
    {
      PROF_SCOPED("genericFilter effect");
      RB_GenericFilterFX(viewInfo);
    }
    if ( RB_UsingBlur(viewInfo) )
    {
      blurRadius = RB_GetBlurRadius(viewInfo->blurRadius);
      if ( blurRadius <= 0.0
        && !Assert_MyHandler(
              "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp",
              4388,
              1,
              "%s\n\t(blurRadius) = %g",
              "(blurRadius > 0.0f)",
              blurRadius) )
      {
        __debugbreak();
      }
      
      PROF_SCOPED("RB_BlurScreen()");
      RB_BlurScreen(viewInfo, blurRadius);
    }
    if ( viewInfo->saveScreenFx.blendBlurredParam.enabled
      || viewInfo->saveScreenFx.blendFlashedParam.enabled
      || viewInfo->saveScreenFx.saveScreenParam.mode )
    {
      PROF_SCOPED("saveScreenFx");
      RB_SaveScreen_BlendBlurred(&viewInfo->saveScreenFx.blendBlurredParam, viewInfo);
      RB_SaveScreen_BlendFlashed(&viewInfo->saveScreenFx.blendFlashedParam, viewInfo);
      RB_SaveScreen(&viewInfo->saveScreenFx.saveScreenParam, viewInfo);
    }
    R_Resolve(gfxCmdBufContext, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 0xAu, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
  }
}

bool __cdecl RB_UsingPoison(const GfxViewInfo *viewInfo)
{
    return viewInfo->poisonFx.curAmount > 0.0;
}

bool __cdecl RB_UsingPostEffects(const GfxViewInfo *viewInfo)
{
    if ( r_showFbColorDebug->current.integer == 2 )
        return 1;
    if ( RB_UsingBlur(viewInfo) )
        return 1;
    if ( RB_UsingReviveFX(viewInfo) )
        return 1;
    if ( RB_UsingFlameFX(viewInfo) )
        return 1;
    if ( RB_UsingElectrifiedFX(viewInfo) )
        return 1;
    if ( RB_UsingTransportedFX(viewInfo) )
        return 1;
    if ( RB_UsingWaterSheetingFX(viewInfo) )
        return 1;
    if ( R_UsingDoubleVision(viewInfo) )
        return 1;
    if ( RB_UsingGenericFilter(viewInfo) )
        return 1;
    if ( RB_UsingPoison(viewInfo) )
        return 1;
    if ( viewInfo->saveScreenFx.saveScreenParam.mode )
        return 1;
    if ( viewInfo->saveScreenFx.blendFlashedParam.enabled )
        return 1;
    if ( viewInfo->saveScreenFx.blendBlurredParam.enabled )
        return 1;
    return RB_UsingMergedPostEffects(viewInfo);
}

bool __cdecl RB_UsingMergedPostEffects(const GfxViewInfo *viewInfo)
{
    return RB_UsingDepthOfFieldFX(viewInfo) || RB_UsingColorManipulation(viewInfo);
}

void RB_GetResolvedScene()
{
  if ( gfxCmdBufState.renderTargetId != 3
    && !Assert_MyHandler(
          "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp",
          2486,
          0,
          "gfxCmdBufState.renderTargetId == R_RENDERTARGET_SCENE\n\t%i, %i",
          gfxCmdBufState.renderTargetId,
          3) )
  {
    __debugbreak();
  }
  R_Resolve(gfxCmdBufContext, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
  R_SetCodeImageTexture(&gfxCmdBufSourceState, 0xAu, gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
}

void    RB_ApplyDepthOfField(const GfxViewInfo *viewInfo)
{
    float mediumFrac; // [esp+24h] [ebp-34h]
    float smallFrac; // [esp+28h] [ebp-30h]
    float dofEquation[4]; // [esp+3Ch] [ebp-1Ch] BYREF

    iassert(RB_UsingDepthOfFieldFX(viewInfo));
    iassert(!viewInfo->isMissileCamera);
    iassert(viewInfo->needsFloatZ);

    RB_GetSceneDepthOfFieldEquation(
        viewInfo->dof.nearStart,
        viewInfo->dof.nearEnd,
        viewInfo->dof.farStart,
        viewInfo->dof.farEnd,
        dofEquation,
        viewInfo->cullViewInfo.viewParms.zNear);
    R_UpdateCodeConstantFromVec4(&gfxCmdBufSourceState, CONST_SRC_CODE_DOF_EQUATION_SCENE, dofEquation);
    RB_GetViewModelDepthOfFieldEquation(viewInfo->dof.viewModelStart, viewInfo->dof.viewModelEnd, dofEquation);
    dofEquation[3] = pow((float)(viewInfo->dof.farBlur / viewInfo->dof.nearBlur), r_dof_bias->current.value);
    R_UpdateCodeConstantFromVec4(&gfxCmdBufSourceState, CONST_SRC_CODE_DOF_EQUATION_VIEWMODEL_AND_FAR_BLUR, dofEquation);
    R_UpdateCodeConstant(&gfxCmdBufSourceState, CONST_SRC_CODE_DOF_ROW_DELTA, 0.0, 1.0 / (double)vidConfig.sceneHeight, 0.0, 0.0);
    // Below the reference resolution, the medium kernel can already exceed
    // the requested blur. Keep the interpolation intervals ordered at that scale.
    constexpr float minBlendInterval = 0.001f;
    mediumFrac = std::clamp(float(RB_GetDepthOfFieldBlurFraction(viewInfo, 3.6f)),
                            2.0f * minBlendInterval, 1.0f - minBlendInterval);
    smallFrac = std::clamp(float(RB_GetDepthOfFieldBlurFraction(viewInfo, 1.4f)),
                           minBlendInterval, mediumFrac - minBlendInterval);
    R_UpdateCodeConstant(
        &gfxCmdBufSourceState,
        CONST_SRC_CODE_DOF_LERP_SCALE,
        -1.0 / smallFrac,
        -1.0 / (float)(mediumFrac - smallFrac),
        -1.0 / (float)(1.0 - mediumFrac),
        1.0 / (float)(1.0 - mediumFrac));
    R_UpdateCodeConstant(
        &gfxCmdBufSourceState,
        CONST_SRC_CODE_DOF_LERP_BIAS,
        1.0,
        mediumFrac / (float)(mediumFrac - smallFrac),
        1.0 / (float)(1.0 - mediumFrac),
        -mediumFrac / (float)(1.0 - mediumFrac));
    RB_GetDepthOfFieldInputImages(viewInfo->dof.nearBlur);
    R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_FRAME_BUFFER);
    R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_FRAME_BUFFER);
    RB_Filter(rgp.postFxDofMaterial, viewInfo);
}

void __cdecl RB_GetSceneDepthOfFieldEquation(
                float nearOutOfFocus,
                float nearInFocus,
                float farInFocus,
                float farOutOfFocus,
                float *dofEquation,
                float zNear)
{
    float v6; // [esp+0h] [ebp-14h]
    float v7; // [esp+4h] [ebp-10h]
    float v8; // [esp+8h] [ebp-Ch]
    float v9; // [esp+Ch] [ebp-8h]
    float depthScale; // [esp+10h] [ebp-4h]

    if ( zNear == 0.0
        && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp", 2396, 0, "%s", "zNear") )
    {
        __debugbreak();
    }
    depthScale = 1.0f;
    v8 = nearOutOfFocus;
    v9 = nearInFocus;
    if ( (float)(nearOutOfFocus - zNear) < 0.0 )
        v7 = zNear;
    else
        v7 = nearOutOfFocus;
    if ( v7 >= nearInFocus )
    {
        v9 = 0.5 * zNear;
        v8 = 0.0f;
    }
    *dofEquation = depthScale / (float)(v8 - v9);
    dofEquation[2] = v9 / (float)(v9 - v8);
    if ( (float)(zNear - farInFocus) < 0.0 )
        v6 = farInFocus;
    else
        v6 = zNear;
    if ( v6 < farOutOfFocus )
    {
        dofEquation[1] = depthScale / (float)(farOutOfFocus - farInFocus);
        dofEquation[3] = farInFocus / (float)(farInFocus - farOutOfFocus);
    }
    else
    {
        dofEquation[1] = 0.0f;
        dofEquation[3] = 0.0f;
    }
}

void __cdecl RB_GetViewModelDepthOfFieldEquation(float outOfFocus, float inFocus, float *dofEquation)
{
    float v3; // [esp+0h] [ebp-14h]
    float v4; // [esp+4h] [ebp-10h]
    float v5; // [esp+8h] [ebp-Ch]
    float nearClip; // [esp+Ch] [ebp-8h]
    float depthScale; // [esp+10h] [ebp-4h]

    nearClip = r_znear_depthhack->current.value;
    dofEquation[1] = 0.0f;
    depthScale = 1.0f;
    v4 = outOfFocus;
    v5 = inFocus;
    if ( (float)(outOfFocus - nearClip) < 0.0 )
        v3 = nearClip;
    else
        v3 = outOfFocus;
    if ( v3 >= inFocus )
    {
        v5 = 0.5 * nearClip;
        v4 = 0.0f;
    }
    *dofEquation = depthScale / (float)(v4 - v5);
    dofEquation[2] = v5 / (float)(v5 - v4);
}

double __cdecl RB_GetDepthOfFieldBlurFraction(const GfxViewInfo *viewInfo, float pixelRadiusAtSceneRes)
{
    float normalizedRadius; // [esp+1Ch] [ebp-4h]

    if ( viewInfo->dof.nearBlur < 4.0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp",
                    3709,
                    0,
                    "%s\n\t(viewInfo->dof.nearBlur) = %g",
                    "(viewInfo->dof.nearBlur >= 4.0f)",
                    viewInfo->dof.nearBlur) )
    {
        __debugbreak();
    }
    normalizedRadius = pixelRadiusAtSceneRes * 480.0 / (double)vidConfig.sceneHeight;
    return (float)pow((float)(normalizedRadius / viewInfo->dof.nearBlur), r_dof_bias->current.value);
}

void __cdecl RB_GetDepthOfFieldInputImages(float radius)
{
  R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_POST_EFFECT_1);
  R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_POST_EFFECT_1);
  RB_FullScreenFilter(rgp.dofDownsampleMaterial);
  RB_GaussianFilterImage(radius * 0.25, R_RENDERTARGET_POST_EFFECT_1, R_RENDERTARGET_POST_EFFECT_0);
  R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_PINGPONG_0);
  R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_PINGPONG_0);
  RB_FullScreenFilter(rgp.dofNearCocMaterial);
  R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_POST_EFFECT_1);
  R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_POST_EFFECT_1);
  R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, gfxRenderTargets[R_RENDERTARGET_PINGPONG_0].image);
  RB_FullScreenFilter(rgp.smallBlurMaterial);
}

double __cdecl RB_GetBlurRadius(float blurRadiusFromCode)
{
    float blurRadiusFinal; // [esp+Ch] [ebp-8h]

    blurRadiusFinal = sqrtf(
                                            (float)(r_blur->current.value * r_blur->current.value)
                                        + (float)(blurRadiusFromCode * blurRadiusFromCode));
    if ( blurRadiusFinal < 0.0
        && !Assert_MyHandler(
                    "C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp",
                    4042,
                    1,
                    "%s\n\t(blurRadiusFinal) = %g",
                    "(blurRadiusFinal >= 0.0f)",
                    blurRadiusFinal) )
    {
        __debugbreak();
    }
    return blurRadiusFinal;
}

void __cdecl RB_BlurScreen(const GfxViewInfo *viewInfo, float blurRadius)
{
  float blurRadiusMin; // [esp+54h] [ebp-18h]
  GfxSurfaceObj *imageSurface; // [esp+58h] [ebp-14h]
  unsigned int color; // [esp+64h] [ebp-8h]

  if ( !viewInfo
    && !Assert_MyHandler("C:\\projects_pc\\cod\\codsrc\\src\\gfx_d3d\\rb_postfx.cpp", 4238, 0, "%s", "viewInfo") )
  {
    __debugbreak();
  }
  blurRadiusMin = 1440.0 / (float)gfxCmdBufSourceState.sceneViewport.height;
  color = -1;
  if ( blurRadiusMin > blurRadius )
  {
    // KB decompilation fix (MP and zombies): round, not truncate (SP 0x00734125: fld; fadd qword [0x009D3F88]; fistp).
    HIBYTE(color) = I_RoundBiasToInt((float)((float)(blurRadius / blurRadiusMin) * 255.0));
    blurRadius = 1440.0 / (float)gfxCmdBufSourceState.sceneViewport.height;
  }
  imageSurface = Image_GetSurface(gfxRenderTargets[R_RENDERTARGET_RESOLVED_SCENE].image);
  iassert(imageSurface);
  Gfx_CopySurface(gfxRenderTargets[R_RENDERTARGET_SCENE].surface.color, nullptr, imageSurface, nullptr, true);
  Gfx_Release(imageSurface);
  RB_GaussianFilterImage(blurRadius, R_RENDERTARGET_RESOLVED_SCENE, R_RENDERTARGET_POST_EFFECT_0);
  R_SetRenderTargetSize(&gfxCmdBufSourceState, R_RENDERTARGET_SCENE);
  R_SetRenderTarget(gfxCmdBufContext, R_RENDERTARGET_SCENE);
  R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, gfxRenderTargets[R_RENDERTARGET_POST_EFFECT_0].image);
  RB_ColoredFilter(rgp.feedbackBlendMaterial, viewInfo, color);
}

