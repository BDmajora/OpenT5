#pragma once
// MemFile's miniLZO wrappers. The library reports and takes lengths as a lzo_uint, which is 64 bits wide here (it was
// 32 bits in the Windows build). A MemFile segment stores its compressed length in a 4-byte header slot in the file
// buffer, with the compressed bytes starting right behind it, so handing that slot (or a 4-byte local) to the library as
// a lzo_uint * makes it store 8 bytes: the upper four overwrite the first four bytes of the compressed data (or the next
// stack slot). These wrappers keep the lzo_uint private and store the length as a fixed 32-bit value.
#include <stdint.h>
#include <minilzo/minilzo.h>

// Compresses srcLen bytes to dst. Stores the compressed length in *dstLen. Returns the library's status (LZO_E_OK).
static inline int MemFile_LzoCompress(const unsigned char *src, uint32_t srcLen, unsigned char *dst, uint32_t *dstLen, void *workmem)
{
    lzo_uint outLen = 0;
    const int status = lzo1x_1_compress(src, srcLen, dst, &outLen, workmem);
    *dstLen = (uint32_t)outLen;
    return status;
}

// Decompresses one block using the capacity supplied in *dstLen. Stores the number of bytes produced there.
static inline int MemFile_LzoDecompress(const unsigned char *src, uint32_t srcLen, unsigned char *dst, uint32_t *dstLen)
{
    lzo_uint outLen = *dstLen;
    const int status = lzo1x_decompress_safe(src, srcLen, dst, &outLen, nullptr);
    *dstLen = (uint32_t)outLen;
    return status;
}
