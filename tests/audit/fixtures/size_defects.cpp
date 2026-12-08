// Synthetic fixture for tools/audit_size_literals.py (original code, no engine types).
// Every line that must be reported ends in `// EXPECT: <KIND>`; every other line must stay silent.
#include <cstdlib>
#include <cstring>

// 8 bytes in a 32-bit build, 16 in a 64-bit one: the pointer widens the structure.
struct Node
{
    int id;
    Node *next;
};

struct alignas(64) Wide // needs 64-byte alignment
{
    int values[16];
};

struct Plain // no pointers: the same size everywhere
{
    int a;
    int b;
};

void *Alloc(int bytes);
void *DynEnt_Alloc(int count, int size);                       // size is ONE element
unsigned char *_PMem_Alloc(unsigned int bytes, unsigned int alignment, const char *name);
void *AllocAligned(int bytes, int alignment, const char *name);   // alignment is argument 1
void *Hunk_UserAlloc(void *hunk, int bytes, int alignment, const char *name);
void R_DebugAlloc(void **out, int bytes, const char *name); // stores the block through its first argument
int CompareNodes(const void *a, const void *b);

// A transient/bump allocator reached through a method: the solver and broad-phase code uses these.
struct TransientBuffer
{
    void *allocate(int bytes, int alignment, bool noError, const char *message);
};

void Bad(Node *n, Node **ptrs, int count, Plain *plain)
{
    Node local;
    memset(&local, 0, 8);                                         // EXPECT: PARTIAL
    memset(n, 0, 8);                                              // EXPECT: MISMATCH
    Node *list = (Node *)Alloc(8 * count);                        // EXPECT: ELEMSIZE
    memset(list, 0, 8 * count);                                   // EXPECT: ELEMSIZE
    memmove(ptrs, ptrs + 1, 4 * (count - 1));                     // EXPECT: ELEMSIZE
    qsort(ptrs, count, 4, CompareNodes);                          // EXPECT: SORTSIZE
    qsort(list, count, 8u, CompareNodes);                         // EXPECT: SORTSIZE
    memcpy(n, &list[1], 20);                                      // EXPECT: MISMATCH
    Node *outList = nullptr;
    R_DebugAlloc((void **)&outList, 8 * count, "list");           // EXPECT: ELEMSIZE
    Node *outOne = nullptr;
    R_DebugAlloc((void **)&outOne, 12, "one");                    // EXPECT: ALLOC
    Node *perElement = (Node *)DynEnt_Alloc(count, 8);                                         // EXPECT: ELEMSIZE
    (void)perElement;
    Wide *wide = (Wide *)Hunk_UserAlloc(nullptr, sizeof(Wide) * count, 4, "wide");           // EXPECT: ALIGN
    (void)wide;
    TransientBuffer arena;
    Node **sortedPtrs = (Node **)arena.allocate(4 * count, 4, false, "ptrs");                // EXPECT: ELEMSIZE
    Node *one = (Node *)arena.allocate(8, 4, false, "one");                                  // EXPECT: ALLOC
    (void)sortedPtrs; (void)one;
    Node *physical = (Node *)_PMem_Alloc(0x3Cu, 0x80u, "physical");                          // EXPECT: ALLOC
    (void)physical;
    (void)plain;
}

void Good(Node *n, Node **ptrs, int count, Plain *plain, unsigned char *bytes)
{
    memset(n, 0, sizeof(*n));
    Node *list = (Node *)Alloc(sizeof(Node) * count);
    memset(list, 0, sizeof(Node) * count);
    memmove(ptrs, ptrs + 1, sizeof(*ptrs) * (count - 1));
    qsort(ptrs, count, sizeof(*ptrs), CompareNodes);
    qsort(list, count, sizeof(Node), CompareNodes);
    memset(plain, 0, 8);                 // Plain has no pointers: its size does not depend on the target
    memset(bytes, 0, 12);                // untyped byte buffer
    memset(n, 0, 8);                     // audit:size-ok clears the id and padding only; next is set by the caller
    Node *lists = (Node *)Alloc(2 * sizeof(Node));
    (void)lists;
    Node *outList = nullptr;
    R_DebugAlloc((void **)&outList, sizeof(Node) * count, "list");
    Node *outOne = nullptr;
    R_DebugAlloc((void **)&outOne, sizeof(Node), "one");
    Node *perElement = (Node *)DynEnt_Alloc(count, sizeof(Node));
    (void)perElement;
    Wide *wide = (Wide *)Hunk_UserAlloc(nullptr, sizeof(Wide) * count, alignof(Wide), "wide");
    Wide *wideDefault = (Wide *)Hunk_UserAlloc(nullptr, sizeof(Wide), 64, "wide");
    (void)wide; (void)wideDefault;
    TransientBuffer arena;
    Node **sortedPtrs = (Node **)arena.allocate(sizeof(Node *) * count, alignof(Node *), false, "ptrs");
    Node *one = (Node *)arena.allocate(sizeof(Node), alignof(Node), false, "one");
    (void)sortedPtrs; (void)one;
    Node *physical = (Node *)_PMem_Alloc(10 * sizeof(Node), 0x80u, "physical");
    (void)physical;
    Plain *outPlain = nullptr;
    R_DebugAlloc((void **)&outPlain, 8 * count, "plain");        // Plain has no pointers: 8 bytes everywhere
}
