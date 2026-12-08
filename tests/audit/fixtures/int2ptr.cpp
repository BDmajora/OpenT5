// Synthetic fixture for tools/audit_int2ptr.py (original code, no engine types).
// A pointer parked in a 32-bit integer or enumeration slot keeps only its low half on a 64-bit build; converting the slot
// back with a cast makes a wild pointer. Lines that must be reported carry an EXPECT marker; all other lines stay silent.
#include <stdint.h>

enum Slot : int
{
    SLOT_EMPTY = 0
};

struct Entry
{
    Slot link; // the original decompile stores the next-free pointer here
    int handle;
    unsigned short tag;
};

struct Node
{
    int value;
};

Node *BadEnumLink(const Entry *e) { return (Node *)e->link; }                           // EXPECT: INT2PTR
Node *BadIntHandle(const Entry *e) { return (Node *)e->handle; }                        // EXPECT: INT2PTR
Node *BadUnsigned(unsigned v) { return (Node *)v; }                                     // EXPECT: INT2PTR
Node *BadReinterpret(uint32_t v) { return reinterpret_cast<Node *>(v); }                // EXPECT: INT2PTR
Node *BadShortTag(const Entry *e) { return (Node *)e->tag; }                            // EXPECT: INT2PTR
void *BadHighConstant() { return (void *)0xFFFFFFFE; }                                  // EXPECT: INT2PTR

Node *GoodNull() { return (Node *)0; }
void *GoodMinusOne() { return (void *)-1; }                                            // the (HWND)-1 idiom: the same at both widths
Node *GoodWide(uintptr_t v) { return (Node *)v; }
Node *GoodLongLong(long long v) { return (Node *)v; }
Node *GoodPointer(void *p) { return (Node *)p; }
Node *GoodSmallConstant() { return (Node *)0x1000; }
Node *GoodMarked(unsigned v) { return (Node *)v; } // audit:size-ok fixture: v is an index scaled elsewhere
