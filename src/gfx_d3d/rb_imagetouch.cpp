#include "rb_imagetouch.h"
#include "r_init.h"
#include "r_dvars.h"
#include "rb_logfile.h"
#include "rb_shade.h"
#include "r_image.h"
#include "rb_draw3d.h"
#include "r_state_utils.h"

void __cdecl RB_TouchAllImages()
{
  unsigned int i; // [esp+14h] [ebp-4214h]
  int v9; // [esp+1Ch] [ebp-420Ch]
  ImageList imageList; // [esp+20h] [ebp-4208h] BYREF

  Gfx_BeginScene();
  if ( tess.indexCount )
    RB_EndTessSurface();
  R_GetImageList(&imageList);
  qsort(imageList.image, imageList.count, sizeof(imageList.image[0]), RB_CompareTouchImages);
  v9 = 0;
  for ( i = 0; i < imageList.count && imageList.image[i]->semantic; ++i )
  {
    RB_TouchImage(imageList.image[i]);
    v9 += imageList.image[i]->cardMemory.platform[0];
  }
  R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, 0);
}

void __cdecl RB_TouchImage(GfxImage *image)
{
  if ( image->mapType == 3 )
  {
    R_SetCodeImageTexture(&gfxCmdBufSourceState, 8u, image);
    R_Set2D(&gfxCmdBufSourceState);
    RB_DrawStretchPic(
      rgp.feedbackReplaceMaterial,
      0.0,
      0.0,
      8.0,
      8.0,
      0.0,
      0.0,
      1.0,
      1.0,
      0xFFFFFFFF,
      GFX_PRIM_STATS_CODE);
    RB_EndTessSurface();
  }
}

int __cdecl RB_CompareTouchImages(const void *e0, const void *e1)
{
    const GfxImage &left = **static_cast<GfxImage *const *>(e0);
    const GfxImage &right = **static_cast<GfxImage *const *>(e1);
    if (!left.semantic || !right.semantic)
        return (left.semantic == 0) - (right.semantic == 0);

    const int leftBytes = left.cardMemory.platform[0];
    const int rightBytes = right.cardMemory.platform[0];
    if (leftBytes != rightBytes)
        return leftBytes < rightBytes ? 1 : -1;
    return static_cast<int>(left.semantic) - static_cast<int>(right.semantic);
}
