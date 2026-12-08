#pragma once

#include "r_bsp.h"

#define MATERIAL_MAX_INDEX_BUFFER_SIZE 0x200000

enum Action_t : __int32 // not a real enum
{
    ACTION_CREATE_TEXTURE = 1,
    ACTION_RELEASE_TEXTURE = 2,
    ACTION_LOADTEXTURE = 3,
    ACTION_RELOADTEXTURE = 4,
    ACTION_CALLBACK = 5,
    ACTION_CALLBACKPARAM = 6,
    ACTION_CREATEVERTEXDECL = 7,
    ACTION_CREATEVERTEXSHADER = 8,
    ACTION_CREATEPIXELSHADER = 9,
    ACTION_LOADVERTEXBUFFER = 10,
    ACTION_LOADINDEXBUFFER = 11,
    ACTION_RELEASE_SURFACE = 12,
    ACTION_RELEASE_SHADER = 13,
    ACTION_RELEASE_VERTEXDECL = 14,
};

struct r_resource_action // sizeof=0x18
{                                       // XREF: .data:r_resource_action * resourceActions/r
    Action_t action;
    void *resource;
    void *data;
    int p1;
    int p2;
    int p3;
};

void __cdecl RB_Resource_Lock();
void __cdecl RB_Resource_Unlock();
void __cdecl RB_Resource_CreateTexture(
                GfxImage *image,
                void *imageBuffer,
                int mipCount,
                int flags,
                GfxFormat imageFormat);
r_resource_action *__cdecl RB_Resource_AllocEntry();
void __cdecl RB_Resource_Release(GfxTextureObj *texture);
void __cdecl RB_Resource_Release(GfxSurfaceObj *surface);
void __cdecl RB_Resource_Release(GfxShaderObj *shader);
void __cdecl RB_Resource_Release(GfxVertexLayoutObj *layout);
void __cdecl RB_Resource_ReloadTexture(GfxImage *image, void *data);
void __cdecl RB_Resource_Callback(void (__cdecl *callback)());
void __cdecl RB_Resource_CallbackParam(void (__cdecl *callback)(void *), void *data);
void __cdecl RB_Resource_CreateVertexDeclaration(
                const GfxVertexElement *elements,
                unsigned int elementCount,
                GfxVertexLayoutObj **declaration);
bool R_CreateMaterialShader(rhi::ShaderStage stage, const DWORD *program, unsigned int tokenCount, GfxShaderObj **shader);
void __cdecl RB_Resource_CreateVertexShader(DWORD *program, unsigned int tokenCount, GfxShaderObj **shader);
void __cdecl RB_Resource_CreatePixelShader(DWORD *program, unsigned int tokenCount, GfxShaderObj **shader);
void __cdecl RB_Resource_LoadVertexBuffer(GfxBufferObj **vb, void *bufferData, int sizeInBytes);
void __cdecl RB_Resource_Update(int msec);
void RB_Resource_Update_Internal();
void __cdecl RB_Resource_Flush();
