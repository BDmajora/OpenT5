// Synthetic fixture for tools/audit_raw_offsets.py (original code, no engine types).
// Offsets in the "Bad" functions were computed for a 32-bit layout: `owner` is a pointer, so every later member moves
// when the pointer widens. Lines that must be reported carry an EXPECT marker comment; all other lines must stay silent.
struct Entity
{
    int number;         // 32-bit: 0   64-bit: 0
    Entity *owner;      // 32-bit: 4   64-bit: 8
    int health;         // 32-bit: 8   64-bit: 16
    short type;         // 32-bit: 12  64-bit: 20
    short pad;
    unsigned int flags; // 32-bit: 16  64-bit: 24
};

struct Prefix // only integers before the accessed member: the offset is the same in both layouts
{
    int a;
    int b;
    Entity *tail;
};

int Bad(Entity *e)
{
    int hp = *(int *)((char *)e + 8);                // EXPECT: RAW
    unsigned int f = *((unsigned int *)e + 4);        // EXPECT: RAW
    short t = *((short *)e + 6);                      // EXPECT: RAW
    return hp + (int)f + t;
}

int Good(Entity *e, Prefix *p)
{
    int a = *(int *)((char *)p + 4);    // Prefix::b is at 4 in both layouts
    int n = *(int *)e;                  // Entity::number is at 0 in both layouts
    return a + n + e->health + (int)e->flags;
}
