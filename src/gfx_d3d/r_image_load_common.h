#pragma once
#include "r_gfx.h"
#include "r_material.h"
#include "r_image.h"

void __cdecl Image_TrackFullscreenTexture(
                GfxImage *image,
                int fullscreenWidth,
                int fullscreenHeight,
                int picmip,
                GfxFormat format);
void __cdecl Image_GetMipmapResolution(
                unsigned int baseWidth,
                unsigned int baseHeight,
                int mipmap,
                unsigned __int16 *mipWidth,
                unsigned __int16 *mipHeight);
int __cdecl Image_GetPlatformScreenWidth(int platform, int screenWidth);
int __cdecl Image_GetPlatformScreenHeight(int platform, int screenHeight);
void __cdecl Image_TrackTexture(GfxImage *image, char imageFlags, GfxFormat format, int width, int height, int depth);
unsigned int __cdecl Image_GetCardMemoryAmountForMipLevel(
                GfxFormat format,
                unsigned int mipWidth,
                unsigned int mipHeight,
                unsigned int mipDepth);
unsigned int __cdecl Image_GetCardMemoryAmount(
                char imageFlags,
                GfxFormat format,
                unsigned int width,
                unsigned int height,
                unsigned int depth);
void __cdecl Image_UploadData(
                GfxImage *image,
                GfxFormat format,
                GfxCubeFace face,
                unsigned int mipLevel,
                unsigned __int8 *src);
void __cdecl Image_Upload2D_CopyData_PC(
                const GfxImage *image,
                GfxFormat format,
                GfxCubeFace face,
                unsigned int mipLevel,
                unsigned __int8 *src);
void __cdecl Image_Upload2D_CopyDataBlock_PC(
                int width,
                int height,
                unsigned __int8 *src,
                GfxFormat format,
                int dstPitch,
                unsigned __int8 *dst);
void __cdecl Image_Upload3D_CopyData_PC(
                const GfxImage *image,
                GfxFormat format,
                unsigned int mipLevel,
                unsigned __int8 *src);
int __cdecl Image_SourceBytesPerSlice_PC(GfxFormat format, int width, int height);
unsigned int __cdecl Image_CountMipmaps(char imageFlags, unsigned int width, unsigned int height, unsigned int depth);
void __cdecl Image_GetPicmip(const GfxImage *image, Picmip *picmip);
void __cdecl Image_Setup(GfxImage *image, int width, int height, int depth, int imageFlags, GfxFormat imageFormat);
void __cdecl Image_SetupAndLoad(
                GfxImage *image,
                int width,
                int height,
                int depth,
                int imageFlags,
                GfxFormat imageFormat);
unsigned int __cdecl Image_CubemapFace(unsigned int faceIndex);
