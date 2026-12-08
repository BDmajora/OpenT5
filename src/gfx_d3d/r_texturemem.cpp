#include "r_texturemem.h"
#include <universal/assertive.h>
#include <qcommon/common.h>
#include <gfx_d3d/r_device.h>

// Texture memory in MB, for the automatic picmip choice: the adapter's video memory, 512 MB when it is unknown.
unsigned int __cdecl R_AvailableTextureMemory()
{
    iassert(Gfx_HasDevice());
    uint64_t bytes = Gfx_AvailableTextureMemory();
    if ( !bytes )
        bytes = 512ull << 20;
    if ( bytes > 0xFFF00000ull )
        bytes = 0xFFF00000ull; // the picmip thresholds are far below this
    const unsigned int megs = (unsigned int)(bytes >> 20);
    Com_Printf(8, "%u MB of texture memory available.\n", megs);
    return megs;
}
