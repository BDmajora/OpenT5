#pragma once
// A pointer member of a World at War zone struct: the 4-byte value as stored in the zone (0 = null, 0xFFFFFFFF =
// data follows in the stream, 0xFFFFFFFE = insert, otherwise ((block << 28) | offset) + 1 once loaded).
#include <cstdint>

namespace t4
{
template <typename T>
struct T4Ptr
{
    uint32_t v;
    bool null() const { return v == 0; }
    bool follows() const { return v == 0xFFFFFFFFu; }
    bool inserted() const { return v == 0xFFFFFFFEu; }
};
static_assert(sizeof(T4Ptr<int>) == 4, "T4Ptr is a 4-byte zone handle");
} // namespace t4
