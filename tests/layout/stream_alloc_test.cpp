#include <database/db_registry.h>
#include <gfx_d3d/r_stream.h>
#include <gfx_d3d/r_streamalloc.h>

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <limits>

StreamImageParts s_streamImages;
StreamFrontendGlob streamFrontendGlob;
int Image_TrackBytes;

static XAssetPoolEntry<GfxImage> image;

XAssetPoolEntry<GfxImage> *DB_GetImageAtIndex(unsigned int index)
{
    return index == 0 ? &image : nullptr;
}

static void Check(bool result, const char *message)
{
    if (!result)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

int main()
{
    GfxImage *unload = nullptr;
    streamFrontendGlob.mainBufferSize = 1024;
    Image_TrackBytes = 768;
    Check(R_StreamAlloc_CanAllocate(256, 1.0f, &unload) && !unload, "allocation fits at the budget boundary");
    Check(!R_StreamAlloc_CanAllocate(257, 1.0f, &unload) && !unload, "allocation exceeds the budget");
    Image_TrackBytes = INT_MAX - 1;
    Check(!R_StreamAlloc_CanAllocate(256, 1.0f, &unload) && !unload, "allocation accounting cannot overflow");

    streamFrontendGlob.totalBytesWanted = 1;
    s_streamImages.use[0] = 1;
    s_streamImages.force[0] = 1;
    s_streamImages.importance[0] = 1.0f;
    image.entry.streaming = true;
    image.entry.loadedSize = 256;
    Check(!R_StreamAlloc_CanAllocate(256, 2.0f, &unload) && !unload, "ordinary requests preserve forced textures");
    Check(R_StreamAlloc_CanAllocate(256, std::numeric_limits<float>::max(), &unload) && unload == &image.entry,
          "the maximum-priority request can evict a forced texture");
    std::puts("PASS: texture streaming budget and eviction priority");
}
