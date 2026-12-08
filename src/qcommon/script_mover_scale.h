#pragma once

#include <cmath>
#include <cstdint>

constexpr float SCRIPT_MOVER_SCALE_UNITS = 256.0f;

inline bool EncodeScriptMoverScale(float scale, uint16_t &encoded)
{
    constexpr float minScale = 1.0f / SCRIPT_MOVER_SCALE_UNITS;
    constexpr float maxScale = 65535.0f / SCRIPT_MOVER_SCALE_UNITS;
    if (!std::isfinite(scale) || scale < minScale || scale > maxScale)
        return false;
    // A zero-initialized snapshot uses the original model size.
    encoded = scale == 1.0f ? 0 : static_cast<uint16_t>(std::lround(scale * SCRIPT_MOVER_SCALE_UNITS));
    return true;
}

inline float DecodeScriptMoverScale(uint16_t encoded)
{
    return encoded ? encoded / SCRIPT_MOVER_SCALE_UNITS : 1.0f;
}
