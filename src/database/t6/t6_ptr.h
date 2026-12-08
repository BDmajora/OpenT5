#pragma once
// A pointer member of a Black Ops II zone struct: the 4-byte value as stored in the zone (0 = null, 0xFFFFFFFF =
// data follows in the stream, 0xFFFFFFFE = insert, otherwise ((block << 29) | offset) + 1 once loaded).
#include <cstdint>

namespace t6
{
template <typename T>
struct T6Ptr
{
    uint32_t v;
    bool null() const { return v == 0; }
    bool follows() const { return v == 0xFFFFFFFFu; }
    bool inserted() const { return v == 0xFFFFFFFEu; }
};
static_assert(sizeof(T6Ptr<int>) == 4, "T6Ptr is a 4-byte zone handle");
} // namespace t6
