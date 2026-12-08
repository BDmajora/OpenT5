// Synthetic fixture for tools/audit_byte_buffer.py (original code, no engine types).
// A function that receives raw bytes, casts them to a structure for some calls and writes other fields by byte offset is
// right only while the structure has the layout the offsets came from. Lines that must be reported carry an EXPECT marker.
struct Object
{
    void *tree;       // 4 bytes in the 32-bit layout, 8 here
    unsigned short id;
    unsigned char localClientIndex; // byte 112 in the original; elsewhere here
    unsigned int *ikState;
};

void Init(Object *);

void BadByteStore(unsigned char *buf, unsigned char client)
{
    Init((Object *)buf);
    buf[112] = client;                          // EXPECT: BYTE_BUFFER_OFFSET
}

void BadDwordStore(unsigned char *buf)
{
    Init((Object *)buf);
    *((unsigned int *)buf + 29) = 0;           // EXPECT: BYTE_BUFFER_OFFSET
}

void BadPlusOffset(unsigned char *buf)
{
    Object *o = reinterpret_cast<Object *>(buf);
    *(unsigned int *)(buf + 116) = 0;          // EXPECT: BYTE_BUFFER_OFFSET
    (void)o;
}

void GoodByName(unsigned char *buf, unsigned char client)
{
    Object *o = (Object *)buf;
    o->localClientIndex = client;
    o->ikState = nullptr;
}

void GoodPlainBytes(unsigned char *buf)           // never viewed as a structure: just bytes
{
    buf[112] = 1;
    *((unsigned int *)buf + 29) = 0;
}

void GoodIndexZero(unsigned char *buf)
{
    Init((Object *)buf);
    buf[0] = 0;
}

void GoodMarked(unsigned char *buf)
{
    Init((Object *)buf);
    buf[4] = 0; // audit:size-ok fixture: a one-byte tag at offset 4 in both layouts
}

// ---- literal element sizes --------------------------------------------------------------------------------------------
void *Hunk_Alloc(int bytes, const char *name, int type);
int Compare(const void *, const void *);

void BadStride(int count)  // Object holds a pointer: layout-dependent
{
    char *base = (char *)Hunk_Alloc(40 * count, "defs", 10);       // EXPECT: LITERAL_STRIDE
    for (int i = 0; i < count; ++i)
    {
        Object *o = (Object *)base + i;
        char *raw = (char *)base + 40 * i;                           // EXPECT: LITERAL_STRIDE
        (void)o; (void)raw;
    }
}

void GoodStride(int count)
{
    char *base = (char *)Hunk_Alloc(sizeof(Object) * count, "defs", 10);
    for (int i = 0; i < count; ++i)
    {
        Object *o = (Object *)base + i;
        char *raw = (char *)base + sizeof(Object) * i;
        (void)o; (void)raw;
    }
}

// ---- a stride through a structure pointer that was cast to bytes ----------------------------------------------------------
struct List { Object *items; Object *Notifies() { return items; } };
Object *BadCastStride(List *list, int i) { return (Object *)((char *)list->Notifies() + 40 * i); }   // EXPECT: LITERAL_STRIDE
Object *GoodCastStride(List *list, int i) { return (Object *)((char *)list->Notifies() + sizeof(Object) * i); }
