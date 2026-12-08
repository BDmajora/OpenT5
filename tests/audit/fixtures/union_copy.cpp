// Synthetic fixture for tools/audit_union_copy.py (original code, no engine types).
// A value union of an int, a float and a pointer was 4 bytes in the 32-bit executable. Copying one 32-bit member between two of
// them now drops half of a pointer. Lines that must be reported carry an EXPECT marker; all other lines stay silent.
union Value
{
    int intValue;
    unsigned stringValue;
    float floatValue;
    const char *text;
};

union Small // no pointer member: a narrow copy is the whole value
{
    int intValue;
    float floatValue;
};

struct Slot
{
    Value val;
    Small small;
    int tag;
};

void BadCopyString(Slot &to, const Slot &from) { to.val.stringValue = from.val.stringValue; }   // EXPECT: PARTIAL
void BadCopyInt(Slot *to, const Slot *from) { to->val.intValue = from->val.intValue; }          // EXPECT: PARTIAL
void BadCopyThroughRef(Value &a, Value &b) { a.floatValue = b.floatValue; }                      // EXPECT: PARTIAL

void GoodWholeCopy(Slot &to, const Slot &from) { to.val = from.val; }
void GoodNoPointerUnion(Slot &to, const Slot &from) { to.small.intValue = from.small.intValue; }
void GoodDifferentMembers(Slot &to, const Slot &from) { to.val.intValue = from.val.stringValue; } // a conversion, not a same-member copy
void GoodFromPlainInt(Slot &to, int n) { to.val.intValue = n; }
void GoodNotUnion(Slot &to, const Slot &from) { to.tag = from.tag; }
void GoodMarked(Slot &to, const Slot &from) { to.val.intValue = from.val.intValue; } // audit:size-ok fixture: the slot holds an int here

// The same bug between two different value unions: a variable's slot filled from a value through one 32-bit member.
union Stored
{
    unsigned next;
    Value u;
};
struct Entry { Stored u; };
void BadCrossUnion(Entry *entry, const Slot &value) { entry->u.next = value.val.intValue; }      // EXPECT: PARTIAL
void GoodCrossUnionWhole(Entry *entry, const Slot &value) { entry->u.u = value.val; }
int Extract(const Slot &s);
int ExtractMember(Value v);
void GoodFromCallResult(Slot &to, const Slot &from) { to.val.intValue = ExtractMember(from.val); }

// A conversion operator on a pointer-bearing union returns one member: a pointer held in it is cut to 32 bits.
union Operand8
{
    int intVal;
    float floatVal;
    const char *string;
    operator int() { return intVal; }
};
int BadConversion(Operand8 &operand) { return (int)operand; }                // EXPECT: PARTIAL
int BadImplicit(Operand8 &operand) { int copy = operand; return copy; }      // EXPECT: PARTIAL
int GoodMember(Operand8 &operand) { return operand.intVal; }
Operand8 GoodWhole(const Operand8 &operand) { Operand8 copy = operand; return copy; }
