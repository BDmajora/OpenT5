#pragma once
#include <clientscript/cscr_stringlist.h>

struct ClientNotifyData // sizeof=0x10
{                                       // XREF: XAnimAddClientNotify/r
    unsigned int notetrackName;         // XREF: XAnimAddClientNotify+52/w
    unsigned int notifyType;            // XREF: XAnimAddClientNotify+69/w
    unsigned int notifyName;            // XREF: XAnimAddClientNotify+5F/w
    float timeFrac;                     // XREF: XAnimAddClientNotify+5A/w
};

struct XAnimClientNotifyAdder // sizeof=0x0
{                                       // XREF: ?CG_UpdateViewWeaponAnim@@YAXHH@Z/r
};

struct XAnimClientNotify // sizeof=0x14
{
    const char *name;
    unsigned int svNotetrackName;
    unsigned int clNotetrackName;
    unsigned int notifyType;
    unsigned int clNotifyName;
    float timeFrac;

    XAnimClientNotify(const ClientNotifyData *notifyData);
    ~XAnimClientNotify();

    bool IsClientAnimNotify();
    void swap(XAnimClientNotify *otherNotify);
    const char *GetNotifyStringName();
    unsigned int GetNotifyName();
    unsigned int GetNotifyType();
    unsigned int GetNotetrackCLName();
};

// The list holds up to 64 notifies in place. The decompile addressed them with a 24-byte stride and sized the storage for it
// (24 * 64 = 1536): that is the 32-bit sizeof(XAnimClientNotify); with the name pointer widened the entry is larger, so the
// storage is sized by the native type and every access indexes the array as XAnimClientNotify.
struct XAnimClientNotifyList
{
    static constexpr int MAX_NOTIFIES = 64;
    alignas(XAnimClientNotify) unsigned char m_clientNotifyMemory[MAX_NOTIFIES * sizeof(XAnimClientNotify)];
    int m_numNotifies;

    XAnimClientNotifyList();
    ~XAnimClientNotifyList();

    XAnimClientNotifyList *GetNotifyList();
    XAnimClientNotify *Notifies() { return reinterpret_cast<XAnimClientNotify *>(m_clientNotifyMemory); }
    void AddNotify(const ClientNotifyData *notifyData);
};



