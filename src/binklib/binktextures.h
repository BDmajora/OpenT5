#pragma once
// binktextures.h - the frame textures of a Bink video, in the layout RAD's texture helpers use. The engine
// (gfx_d3d/r_cinematic.cpp) decodes into one set of buffers and draws from `tex_draw`.

#include <gfx_d3d/r_device.h>

#include "bink.h"

typedef struct BINKFRAMETEXTURES
{
    U32 Ysize;
    U32 cRsize;
    U32 cBsize;
    U32 Asize;

    GfxTextureObj *Ytexture;
    GfxTextureObj *cRtexture;
    GfxTextureObj *cBtexture;
    GfxTextureObj *Atexture;
} BINKFRAMETEXTURES;

typedef struct BINKTEXTURESET
{
    // the Bink description of the frame buffers
    BINKFRAMEBUFFERS bink_buffers;

    // per frame buffer
    BINKFRAMETEXTURES textures[BINKMAXFRAMEBUFFERS];

    // the textures drawn from
    BINKFRAMETEXTURES tex_draw;
} BINKTEXTURESET;
