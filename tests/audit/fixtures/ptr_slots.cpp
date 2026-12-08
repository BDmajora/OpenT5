// Synthetic fixture for tools/audit_ptr_slots.py (original code, no engine types).
// A pointer array indexed by byte position through a 4-byte integer reads half a pointer once pointers are 8 bytes.
// Lines that must be reported carry an EXPECT marker; all other lines stay silent.
struct Model;

struct Def
{
    Model **worldModel;   // an array of pointers
    Model *twoModels[2];  // a fixed array of pointers
    int ids[4];
    Model *single;
};

bool BadSecondByOffset(const Def *d) { return *((unsigned int *)d->worldModel + 1) != 0; }       // EXPECT: INT_VIEW_OF_PTR
bool BadFixedArray(const Def *d) { return *((unsigned int *)d->twoModels + 1) != 0; }            // EXPECT: INT_VIEW_OF_PTR
unsigned BadAddressOfPointer(Def *d) { return *(unsigned int *)&d->single; }                      // EXPECT: INT_VIEW_OF_PTR
Model *BadPointerFromInts(Def *d) { return *(Model **)&d->ids[0]; }                               // EXPECT: PTR_VIEW_OF_INT
Model *BadPointerFromIntArray(Def *d) { return *((Model **)d->ids + 1); }                         // EXPECT: PTR_VIEW_OF_INT

Model *GoodIndexed(const Def *d) { return d->worldModel[1]; }
Model *GoodFixedIndexed(const Def *d) { return d->twoModels[1]; }
bool GoodIntArray(const Def *d) { return *((unsigned int *)d->ids + 1) != 0; }                    // integers through an integer
Model *GoodPointerThroughPointer(Def *d) { return *(Model **)&d->single; }
unsigned long long GoodWideView(Def *d) { return *(unsigned long long *)&d->single; }              // as wide as the pointer
unsigned GoodMarked(Def *d) { return *(unsigned int *)&d->single; } // audit:size-ok fixture: only the low bits are hashed

void ConvertSlot(void *slot);
void GoodErasedToVoid(Def *d) { ConvertSlot((unsigned int *)&d->single); }                       // the narrow type is erased at once

void *Allocate(unsigned bytes);
Model **GoodAllocationResult(unsigned n) { return (Model **)Allocate(n * sizeof(Model *)); }       // a new block, not an existing slot

const char **FillTwo(const char **out);
void BadFilterSlot()
{
    int filter;
    FillTwo((const char **)&filter);                                   // EXPECT: WIDER_VIEW
}
void GoodFilterSlot()
{
    const char *filter[2];
    FillTwo(filter);
    long long wide;
    unsigned char *bytes = (unsigned char *)&wide;                      // a byte view of a larger object is fine
    int whole;
    int *same = (int *)&whole;
    (void)bytes; (void)same;
}

struct Native { void *a; void *b; int c; };           // 24 bytes here, 12 in the 32-bit layout
unsigned int g_slots[8][3];                            // 12 bytes a slot: the 32-bit sizeof(Native)
Native *BadSlotRow(int i) { return (Native *)g_slots[i]; }                 // EXPECT: WIDER_VIEW
Native *GoodSlotRow(int i) { static unsigned int fit[4][6]; return (Native *)fit[i]; }
