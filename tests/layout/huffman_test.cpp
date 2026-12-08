// Huffman coder test (64-bit port): checks the network compression tables initialise completely, independent of what
// the memory held before, and that a coded message survives the round trip.
//
// Regression for Huff_Init clearing 19476 bytes (sizeof(huffman_t) in the 32-bit exe) of a 32800 byte structure.
#include <qcommon/huffman.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// Engine services the coder links against.
void Com_Memset(void *dest, const int val, const size_t count) { memset(dest, val, count); }

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s\n", what);
        exit(1);
    }
}

// A fixed, skewed byte distribution (the engine seeds its tables from measured packet statistics).
static void FillDistribution(int *weights)
{
    unsigned int state = 12345u;
    for (int i = 0; i < 256; ++i)
    {
        state = state * 1664525u + 1013904223u;
        weights[i] = 1 + (int)((state >> 16) % 1000u) / (1 + i % 7);
    }
}

int main()
{
    // Init must not depend on the previous contents: the same structure, pre-filled two ways, ends up byte identical
    // apart from the pointers, which are compared by node index.
    static huffman_t zeros, ones;
    memset(&zeros, 0x00, sizeof(zeros));
    memset(&ones, 0xFF, sizeof(ones));
    Huff_Init(&zeros);
    Huff_Init(&ones);
    const unsigned char *a = (const unsigned char *)&zeros;
    const unsigned char *b = (const unsigned char *)&ones;
    size_t firstDifference = sizeof(zeros);
    for (size_t i = 0; i < sizeof(zeros); ++i)
    {
        // pointer members hold different addresses in the two objects: skip the 8 bytes of any pointer slot
        const bool inPointerSlot = (i >= offsetof(huff_t, tree) && i < offsetof(huff_t, tree) + sizeof(void *))
            || (i >= offsetof(huff_t, loc) && i < offsetof(huff_t, loc) + sizeof(void *) * 257)
            || (i >= offsetof(huff_t, freelist) && i < offsetof(huff_t, freelist) + sizeof(void *));
        if (!inPointerSlot && a[i] != b[i])
        {
            firstDifference = i;
            break;
        }
    }
    printf("sizeof(huffman_t) = %zu bytes (the 32-bit exe cleared 19476)\n", sizeof(huffman_t));
    Check(firstDifference == sizeof(zeros), "Huff_Init leaves bytes that depend on the previous contents");
    Check(zeros.compressDecompress.loc[256] == &zeros.compressDecompress.nodeList[0], "root node is nodeList[0]");
    Check(ones.compressDecompress.loc[256] == &ones.compressDecompress.nodeList[0], "root node is nodeList[0] (dirty memory)");

    // Round trip: build the tree from the distribution, code a message, decode it.
    static huffman_t coder;
    memset(&coder, 0xA5, sizeof(coder));
    Huff_Init(&coder);
    int weights[256];
    FillDistribution(weights);
    Huff_BuildFromData(&coder.compressDecompress, weights);

    std::vector<int> message;
    unsigned int state = 99u;
    for (int i = 0; i < 4000; ++i)
    {
        state = state * 1103515245u + 12345u;
        message.push_back((int)((state >> 16) & 0xFF));
    }
    std::vector<unsigned char> bits(message.size() * 2 + 16, 0);
    int offset = 0;
    for (int ch : message)
        Huff_offsetTransmit(&coder.compressDecompress, ch, bits.data(), &offset);
    const int bitCount = offset;

    offset = 0;
    size_t decoded = 0;
    while (offset < bitCount)
    {
        int ch = -1;
        Huff_offsetReceive(coder.compressDecompress.tree, &ch, bits.data(), &offset);
        Check(ch >= 0 && ch < 256, "decoded symbol out of range");
        Check(decoded < message.size() && ch == message[decoded], "decoded symbol differs from the message");
        ++decoded;
    }
    Check(decoded == message.size(), "decoded message is shorter than the original");
    int missing = -1;
    int missingOffset = 5;
    Huff_offsetReceive(nullptr, &missing, bits.data(), &missingOffset);
    Check(missing == 0 && missingOffset == 5, "a missing tree decodes zero and keeps the offset");
    nodetype dangling = {};
    dangling.symbol = 257;
    Huff_offsetReceive(&dangling, &missing, bits.data(), &missingOffset);
    Check(missing == 0 && missingOffset == 5, "an internal node without children decodes zero");
    printf("PASS: Huffman tables initialise independent of prior memory; %zu symbols (%d bits) round trip\n", decoded, bitCount);
    return 0;
}
