#pragma once
#include "db_layout.h"

#include <cstring>
#include <type_traits>

struct StreamDelayInfo
{
    const void *ptr;
    int size;              // 32-bit bytes on disk
    const DbLayout *layout; // null: raw bytes
    unsigned int count;
};

// Raw bytes: same in the fastfile and natively.
void __cdecl Load_Stream(bool atStreamStart, unsigned __int8 *ptr, int size);
// `size32` bytes of 32-bit records of `layout`, expanded into native records at ptr.
void __cdecl Load_StreamRecords(bool atStreamStart, unsigned __int8 *ptr, int size32, const DbLayout *layout);
// The fixed head of a record that ends in a variable-length member: size32 bytes on disk, headSize64 bytes natively
// (the native offset of that member, where the caller streams the tail).
void __cdecl Load_StreamHead(unsigned __int8 *ptr, int size32, unsigned int headSize64, const DbLayout *layout);
#define DB_LoadStreamHead(ptr, size32, tail)                                                                          \
    Load_StreamHead((unsigned __int8 *)(ptr), size32,                                                                 \
                    (unsigned int)((unsigned __int8 *)&(ptr)->tail - (unsigned __int8 *)(ptr)),                       \
                    DB_LayoutOf<std::remove_pointer_t<decltype(ptr)>>())
void __cdecl Load_DelayStream();
// Fastfile offset in a pointer slot -> the alias it names (the pointer stored at that offset) / its native address.
void __cdecl DB_ConvertOffsetToAlias(void *slot);
void __cdecl DB_ConvertOffsetToPointer(void *slot);
void __cdecl Load_XStringCustom(const char **str);
void __cdecl Load_TempStringCustom(const char **str);

// A union whose pointer arm overlaps a different member of another arm on 64-bit (the expander widens the pointer,
// then copies the other arm over its high half): once the loader knows the pointer arm is the live one, widen the
// pointer again from its low 4 bytes, which hold the fastfile value.
inline void DB_RewidenPointer(void *slot)
{
    uint32_t value;
    memcpy(&value, slot, sizeof(value));
    const uintptr_t wide = DB_WidenZonePointer(value);
    memcpy(slot, &wide, sizeof(wide));
}

// One pointer slot: 4 bytes on disk.
extern const DbLayout g_dbPointerLayout;

template <typename T>
constexpr bool DB_StreamIsRaw()
{
    using E = std::remove_cv_t<std::remove_all_extents_t<T>>; // vec3_t and friends are scalar arrays
    return std::is_void_v<E> || std::is_arithmetic_v<E> || std::is_enum_v<E>;
}

// Load_Stream for an object (or array) of T: the generated layout table of T expands it; pointer slots widen.
// Raw types (bytes, shorts, ints, floats, void) stream as is.
template <typename T>
inline void DB_LoadStream(bool atStreamStart, T *ptr, int size32)
{
    if constexpr (DB_StreamIsRaw<T>())
        Load_Stream(atStreamStart, (unsigned __int8 *)ptr, size32);
    else if constexpr (std::is_pointer_v<std::remove_cv_t<T>>)
        Load_StreamRecords(atStreamStart, (unsigned __int8 *)ptr, size32, &g_dbPointerLayout);
    else
        Load_StreamRecords(atStreamStart, (unsigned __int8 *)ptr, size32, DB_LayoutOf<T>());
}
