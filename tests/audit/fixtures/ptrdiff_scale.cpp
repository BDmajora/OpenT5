// Synthetic fixture for tools/audit_ptrdiff_scale.py (original code, no engine types).
// A byte difference divided by a literal element size was right for the 32-bit layout of a structure holding a pointer
// and is wrong once the pointer widens. Lines that must be reported carry an EXPECT marker; all other lines stay silent.
struct Node
{
    int key;
    Node *next; // 32-bit: sizeof(Node) == 8   64-bit: 16
};

struct Plain // no pointer: the same size in both layouts, a literal that matches or is a granularity is not a port defect
{
    int a;
    int b;
};

int BadDivide(Node *list, Node *item) { return ((char *)item - (char *)list) / 8; }                 // EXPECT: PTRDIFF
int BadShift(Node *list, Node *item) { return (int)((char *)item - (char *)list) >> 3; }            // EXPECT: PTRDIFF
int BadMixedPun(Node *list, Plain *item) { return ((char *)item - (char *)list) / 8; }              // EXPECT: PTRDIFF

int GoodSizeof(Node *list, Node *item) { return ((char *)item - (char *)list) / sizeof(Node); }
int GoodTyped(Node *list, Node *item) { return (int)(item - list); }
int GoodBitIndex(Node *list, Node *item) { return (int)(item - list) >> 5; }             // typed difference, not bytes
int GoodPlain(Plain *list, Plain *item) { return ((char *)item - (char *)list) / 8; }    // no pointers: same in both layouts
