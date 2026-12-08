// Synthetic fixture for tools/audit_tail_subscripts.py (original code, no engine types).
// A pointer set to the address of a member and then indexed with [1] reads the fields that followed that member in the
// 32-bit layout. Once the member grows (a pointer inside it) the index lands somewhere else. Lines that must be reported
// carry an EXPECT marker; all other lines stay silent.
struct Header
{
    int type;
    const char *name; // 4 bytes in the 32-bit layout, 8 here
};

struct Entry
{
    Header header;
    unsigned char zone;
    bool inuse;
    unsigned short next;
};

struct Pool
{
    Entry entries[8];
};

int BadAssignedMember(Pool *pool, int i)
{
    Header *h = &pool->entries[i].header;
    return ((unsigned char *)&h[1])[0] + h[1].type;  // EXPECT: TAIL_SUBSCRIPT
}

int BadLaterAssignment(Pool *pool, int i)
{
    Header *h;
    h = &pool->entries[i].header;
    return h[1].type;                                  // EXPECT: TAIL_SUBSCRIPT
}

int BadDirect(Entry *e) { return (&e->header)[1].type; } // EXPECT: TAIL_SUBSCRIPT

int GoodElement(Pool *pool, int i)
{
    Entry *e = &pool->entries[i]; // the address of an array element: the next element is where [1] goes
    return e[1].zone;
}

int GoodNamedFields(Pool *pool, int i)
{
    Entry *e = &pool->entries[i];
    return e->zone + e->inuse + e->next;
}

int GoodIndexZero(Pool *pool, int i)
{
    Header *h = &pool->entries[i].header;
    return h[0].type;
}

int GoodVariableIndex(Pool *pool, int i, int k)
{
    Header *h = &pool->entries[i].header;
    return h[k].type; // not a constant offset: out of scope
}

int GoodMarked(Pool *pool, int i)
{
    Header *h = &pool->entries[i].header;
    return h[1].type; // audit:size-ok fixture: deliberate
}

int GoodPlainArray(int *values) { return values[1]; }
