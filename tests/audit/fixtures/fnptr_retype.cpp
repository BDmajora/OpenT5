// Synthetic fixture for tools/audit_fnptr_retype.py (original code, no engine types).
// A callback registered through a cast that hides its real argument type, then indexed by 32-bit slot number, reads the wrong
// bytes on 64-bit. Lines that must be reported carry an EXPECT marker; all other lines stay silent.
struct Widget;
struct Capture { int a, b, c, d; float x, y; Widget *item; int dir; };
typedef void (*CaptureFn)(int, void *);
void UseWidget(Widget *w);

CaptureFn g_func;
void *g_data;
Capture g_capture;

void BadSlotIndex(int client, Widget **p)
{
    UseWidget(p[6]);                                                         // EXPECT: RETYPE
}

void BadSlotOffset(int client, int *p)
{
    int v = *(p + 3);                                                        // EXPECT: RETYPE
    (void)v;
}

void GoodMember(int client, void *p)
{
    UseWidget(static_cast<Capture *>(p)->item);
}

void GoodFirstSlot(int client, int *p)
{
    int v = p[0];   // offset 0 is the same in both builds
    (void)v;
}

void NotRetyped(int client, Widget **p)
{
    UseWidget(p[2]);   // never cast: its callers pass real arrays
}

void Register()
{
    g_data = &g_capture;
    g_func = (CaptureFn)BadSlotIndex;
    g_func = (CaptureFn)BadSlotOffset;
    g_func = GoodMember;
    g_func = (CaptureFn)GoodFirstSlot;
    Widget *arr[4] = {};
    NotRetyped(0, arr);
}
