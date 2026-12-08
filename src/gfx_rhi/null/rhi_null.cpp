// rhi_null.cpp - the null backend: every call succeeds and nothing is drawn.
// Used by dedicated / headless servers (no GPU, no window) and as the reference for what a backend must accept.
#include "../rhi.h"

#include <string.h>
#include <vector>

namespace rhi
{

class NullDevice final : public Device
{
  public:
    explicit NullDevice(const DeviceDesc &desc)
    {
        m_caps.backend = Backend::Null;
        strcpy(m_caps.adapterName, "null");
        m_caps.videoMemoryBytes = 512ull << 20;
        m_caps.maxTextureSize = 16384;
        m_caps.maxAnisotropy = 16;
        m_caps.maxSampleCount = 8;
        m_caps.supportsTimestampQueries = true;
        for (bool &f : m_caps.formatSupported)
            f = true;
        m_width = desc.surface.width ? desc.surface.width : 1280;
        m_height = desc.surface.height ? desc.surface.height : 720;
    }

    const DeviceCaps &Caps() const override { return m_caps; }
    Buffer CreateBuffer(const BufferDesc &, const void *) override { return Buffer{ ++m_next }; }
    void DestroyBuffer(Buffer) override {}
    void UpdateBuffer(Buffer, uint64_t, const void *, uint64_t, bool) override {}
    Texture CreateTexture(const TextureDesc &) override { return Texture{ ++m_next }; }
    void DestroyTexture(Texture) override {}
    void UpdateTexture(Texture, const TextureRegion &, const void *, uint32_t) override {}
    void GenerateMips(Texture) override {}
    Sampler CreateSampler(const SamplerDesc &) override { return Sampler{ ++m_next }; }
    void DestroySampler(Sampler) override {}
    Shader CreateShader(const ShaderDesc &) override { return Shader{ ++m_next }; }
    void DestroyShader(Shader) override {}
    Pipeline CreatePipeline(const PipelineDesc &) override { return Pipeline{ ++m_next }; }
    void DestroyPipeline(Pipeline) override {}
    bool BeginFrame() override { return true; }
    void EndFrame(bool) override {}
    void ResizeSwapchain(uint32_t w, uint32_t h, bool) override { m_width = w; m_height = h; }
    void GetSwapchainSize(uint32_t *w, uint32_t *h) const override { *w = m_width; *h = m_height; }
    void SetPresentAspect(float) override {}
    Format SwapchainFormat() const override { return Format::BGRA8_UNORM; }
    void BeginRenderPass(const RenderPassDesc &) override {}
    void EndRenderPass() override {}
    void ClearAttachments(uint32_t, const float *, float, uint8_t, const Rect *) override {}
    void SetPipeline(Pipeline) override {}
    void SetViewport(const Viewport &) override {}
    void SetScissor(const Rect &) override {}
    void SetStencilReference(uint8_t) override {}
    void SetBlendConstant(const float *) override {}
    void SetVertexBuffer(uint32_t, Buffer, uint64_t, uint32_t) override {}
    void SetIndexBuffer(Buffer, uint64_t, bool) override {}
    void SetConstants(ShaderStage, const void *, uint32_t) override {}
    void SetTexture(ShaderStage, uint32_t, Texture, Sampler) override {}
    void Draw(uint32_t, uint32_t, uint32_t) override {}
    void DrawIndexed(uint32_t, uint32_t, int32_t, uint32_t) override {}
    void CopyTexture(Texture, const TextureRegion &, Texture, const TextureRegion &, bool) override {}
    void CopyBackbufferToTexture(Texture, const TextureRegion &, bool) override {}
    bool ReadTexture(Texture, const TextureRegion &, void *, uint32_t) override { return false; }
    bool ReadBackbuffer(void *, uint32_t) override { return false; }
    Query CreateQuery(bool) override { return Query{ ++m_next }; }
    void DestroyQuery(Query) override {}
    void BeginQuery(Query) override {}
    void EndQuery(Query) override {}
    bool GetQueryResult(Query, uint64_t *result, bool) override
    {
        *result = 1; // occlusion: visible
        return true;
    }
    void WaitIdle() override {}

  private:
    DeviceCaps m_caps;
    uint32_t m_next = 0;
    uint32_t m_width, m_height;
};

Device *CreateNullDevice(const DeviceDesc &desc)
{
    return new NullDevice(desc);
}

} // namespace rhi
