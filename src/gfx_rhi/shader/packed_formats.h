#pragma once

#include "../rhi.h"
#include <cstring>

namespace rhi
{

// Format codes consumed by the SM2/3 translator when a native normalized input carries packed bytes.
inline unsigned PackedVertexFormat(VertexFormat format)
{
    switch (format)
    {
    case VertexFormat::UByte4N_BGRA: return 1;
    case VertexFormat::UByte4: return 2;
    case VertexFormat::Short2: return 3;
    case VertexFormat::Short4: return 4;
    case VertexFormat::UDec3: return 5;
    case VertexFormat::Dec3N: return 6;
    default: return 0;
    }
}

inline unsigned SampleSwizzle(Format format)
{
    switch (format)
    {
    case Format::L8_UNORM: return 1;
    case Format::A8_UNORM: return 2;
    case Format::L8A8_UNORM: return 3;
    case Format::BGRX8_UNORM: return 4;
    default: return 0;
    }
}

class PackedFormats
{
  public:
    void Set(unsigned slot, unsigned value) { m_words[slot / 4] |= value << (slot % 4 * 4); }
    void Write(uint8_t *data) const
    {
        const float words[] = {float(m_words[0]), float(m_words[1]), float(m_words[2]), float(m_words[3])};
        std::memcpy(data, words, sizeof(words));
    }

  private:
    uint32_t m_words[4]{};
};

} // namespace rhi
