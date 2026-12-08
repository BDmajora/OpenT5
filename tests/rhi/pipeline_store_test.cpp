// pipeline_store_test.cpp - the backend-neutral pipeline cache (src/gfx_rhi/pipeline_store.*), without a GPU.
//   pipeline_store_test <empty scratch directory>
// Every public function, the on-disk formats under damage (truncation, bit flips, wrong identity, duplicates), write
// failures (RLIMIT_FSIZE), and the prebuild hand-off under concurrency.
#include <gfx_rhi/pipeline_store.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <ios>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace rhi;
namespace fs = std::filesystem;

static int s_checks;
static void Check(bool ok, const char *what, int line)
{
    ++s_checks;
    if (!ok)
    {
        std::fprintf(stderr, "FAIL (line %d): %s\n", line, what);
        std::exit(1);
    }
}
#define CHECK(...) Check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

static std::string Slurp(const fs::path &p)
{
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), {});
}
static void Spit(const fs::path &p, const std::string &bytes)
{
    std::ofstream(p, std::ios::binary | std::ios::trunc) << bytes;
}
static size_t CountEntries(const fs::path &dir)
{
    size_t n = 0;
    for (auto it = fs::directory_iterator(dir); it != fs::directory_iterator(); ++it)
        ++n;
    return n;
}

// A desc with every field away from its default, so a field the record forgets shows up as a mismatch.
static PipelineDesc FullDesc()
{
    PipelineDesc d;
    d.vertexShader = Shader{ 11 };
    d.pixelShader = Shader{ 12 };
    d.vertexLayout.attributeCount = 3;
    d.vertexLayout.attributes[0] = { 0, 0, VertexFormat::Float3, 0 };
    d.vertexLayout.attributes[1] = { 1, 2, VertexFormat::UByte4N_BGRA, 12 };
    d.vertexLayout.attributes[2] = { 15, 7, VertexFormat::Half4, 65535 };
    d.vertexLayout.strides[0] = 32;
    d.vertexLayout.strides[2] = 4;
    d.vertexLayout.strides[7] = 8;
    d.vertexLayout.instanced[7] = 1;
    d.topology = PrimitiveTopology::TriangleFan;
    for (uint32_t i = 0; i < RHI_MAX_RENDER_TARGETS; ++i)
    {
        d.blend[i].enable = i & 1;
        d.blend[i].srcColor = BlendFactor::SrcAlphaSat;
        d.blend[i].dstColor = BlendFactor::InvBlendFactor;
        d.blend[i].colorOp = BlendOp::Max;
        d.blend[i].srcAlpha = BlendFactor::DstColor;
        d.blend[i].dstAlpha = BlendFactor::Zero;
        d.blend[i].alphaOp = BlendOp::RevSubtract;
        d.blend[i].writeMask = (uint8_t)(i + 3);
    }
    d.depthStencil.depthTest = false;
    d.depthStencil.depthWrite = false;
    d.depthStencil.depthFunc = CompareFunc::Greater;
    d.depthStencil.stencilTest = true;
    d.depthStencil.front = { StencilOp::Decr, StencilOp::IncrSat, StencilOp::Invert, CompareFunc::NotEqual };
    d.depthStencil.back = { StencilOp::Zero, StencilOp::Replace, StencilOp::Incr, CompareFunc::Never };
    d.depthStencil.stencilReadMask = 0x0F;
    d.depthStencil.stencilWriteMask = 0xF0;
    d.raster.cull = CullMode::Front;
    d.raster.fill = FillMode::Wireframe;
    d.raster.scissor = true;
    d.raster.depthBias = -0.25f;
    d.raster.slopeScaledBias = 3.5f;
    d.colorFormats[0] = Format::RGBA16_FLOAT;
    d.colorFormats[1] = Format::BGRA8_SRGB;
    d.depthFormat = Format::D24_UNORM_S8_UINT;
    d.sampleCount = 4;
    d.debugName = "full";
    return d;
}

static bool SameState(const PipelineDesc &a, const PipelineDesc &b)
{
    // compare through the record: it is the definition of "same pipeline"
    return SerializePipeline(a, {}, {}) == SerializePipeline(b, {}, {});
}

static void TestHashes()
{
    const ModuleId empty = HashContent("", 0);
    CHECK(!empty.Empty());
    CHECK(HashContent("a", 1) != HashContent("b", 1));
    CHECK(HashContent("ab", 2) != HashContent("ba", 2));
    CHECK(HashContent("abc", 3) == HashContent("abc", 3));
    // same FNV prefix behaviour must not make "a\0" equal "a"
    CHECK(HashContent("a\0", 2) != HashContent("a", 1));
    CHECK(Fnv1a64("", 0) == 14695981039346656037ull);
    CHECK(Fnv1a64("a", 1) == 0xaf63dc4c8601ec8cull); // the published FNV-1a test vector
    const std::string text = ModuleIdText(ModuleId{ 0x0123456789abcdefull, 0xfedcba9876543210ull });
    CHECK(text == "0123456789abcdeffedcba9876543210");
    CHECK(ModuleIdText(ModuleId{}) == std::string(32, '0'));
    CHECK(ModuleId{}.Empty() && !ModuleId{ 0, 1 }.Empty() && !ModuleId{ 1, 0 }.Empty());
    CHECK(ModuleId{ 1, 2 } != ModuleId{ 2, 1 });
    CHECK(ModuleIdHash()(ModuleId{ 1, 2 }) != ModuleIdHash()(ModuleId{ 2, 1 }));
}

static void TestShaderRecords()
{
    // round trip, text
    ShaderDesc d;
    d.stage = ShaderStage::Pixel;
    d.language = ShaderLanguage::MSL_SDLGPU;
    d.code = "fragment float4 PSMain() { return 1; }";
    d.codeSize = 9999; // ignored for text
    d.entryPoint = "PSMain";
    d.debugName = "not stored";
    d.samplerMask = 0x8001;
    d.samplerCubeMask = 0x0100;
    d.samplerVolumeMask = 0x4000;
    d.uniformBlocks = 1;
    d.usesDxsoConstants = true;
    const std::string bytes = SerializeShader(d);
    CHECK(!bytes.empty());
    StoredShader s;
    CHECK(ParseShader(bytes, s));
    CHECK(s.stage == ShaderStage::Pixel && s.language == ShaderLanguage::MSL_SDLGPU && s.text);
    CHECK(s.code == (const char *)d.code && s.entryPoint == "PSMain");
    CHECK(s.samplerMask == 0x8001 && s.samplerCubeMask == 0x0100 && s.samplerVolumeMask == 0x4000);
    CHECK(s.uniformBlocks == 1 && s.usesDxsoConstants);
    const ShaderDesc back = s.Desc();
    CHECK(!strcmp((const char *)back.code, (const char *)d.code) && back.codeSize == strlen((const char *)d.code));
    CHECK(!strcmp(back.entryPoint, "PSMain") && back.debugName == nullptr);
    CHECK(SerializeShader(back) == bytes); // a stored shader identifies as itself
    // debug name and codeSize of text do not change the identity
    ShaderDesc renamed = d;
    renamed.debugName = "other";
    renamed.codeSize = 1;
    CHECK(SerializeShader(renamed) == bytes);
    // every identifying field does
    std::set<std::string> variants{ bytes };
    auto variant = [&](auto change) {
        ShaderDesc v = d;
        change(v);
        const std::string b = SerializeShader(v);
        CHECK(!b.empty());
        CHECK(variants.insert(b).second);
    };
    variant([](ShaderDesc &v) { v.stage = ShaderStage::Vertex; });
    variant([](ShaderDesc &v) { v.language = ShaderLanguage::MSL; });
    variant([](ShaderDesc &v) { v.code = "fragment float4 PSMain() { return 0; }"; });
    variant([](ShaderDesc &v) { v.entryPoint = "main"; });
    variant([](ShaderDesc &v) { v.entryPoint = nullptr; });
    variant([](ShaderDesc &v) { v.samplerMask = 1; });
    variant([](ShaderDesc &v) { v.samplerCubeMask = 1; });
    variant([](ShaderDesc &v) { v.samplerVolumeMask = 1; });
    variant([](ShaderDesc &v) { v.uniformBlocks = 0; });
    variant([](ShaderDesc &v) { v.usesDxsoConstants = false; });

    // ShaderId is the id without a store
    CHECK(ShaderId(d) == HashContent(bytes.data(), bytes.size()));
    ShaderDesc unstorable = d;
    unstorable.code = nullptr;
    CHECK(ShaderId(unstorable).Empty());
    // a null entry point survives as null
    ShaderDesc noEntry = d;
    noEntry.entryPoint = nullptr;
    CHECK(ParseShader(SerializeShader(noEntry), s) && s.entryPoint.empty() && s.Desc().entryPoint == nullptr);

    // binary (SPIR-V): codeSize counts, embedded zero bytes are fine
    const uint32_t words[3] = { 0x07230203, 0, 0x00010000 };
    ShaderDesc spirv;
    spirv.language = ShaderLanguage::SPIRV;
    spirv.code = words;
    spirv.codeSize = sizeof(words);
    const std::string spirvBytes = SerializeShader(spirv);
    CHECK(!spirvBytes.empty() && ParseShader(spirvBytes, s) && !s.text && s.code.size() == sizeof(words));
    CHECK(!memcmp(s.code.data(), words, sizeof(words)) && s.Desc().codeSize == sizeof(words));
    CHECK(SerializeShader(s.Desc()) == spirvBytes);

    // what cannot be stored
    ShaderDesc bad = d;
    bad.code = nullptr;
    CHECK(SerializeShader(bad).empty());
    bad = d;
    bad.code = "";
    CHECK(SerializeShader(bad).empty());
    bad = d;
    bad.stage = static_cast<ShaderStage>(2);
    CHECK(SerializeShader(bad).empty());
    bad = d;
    bad.language = static_cast<ShaderLanguage>(9);
    CHECK(SerializeShader(bad).empty());
    bad = spirv;
    bad.codeSize = 0;
    CHECK(SerializeShader(bad).empty());
    bad = spirv;
    bad.codeSize = 6; // not whole words
    CHECK(SerializeShader(bad).empty());
    bad = d;
    bad.entryPoint = "";
    CHECK(SerializeShader(bad).empty());
    const std::string longEntry(256, 'e');
    bad = d;
    bad.entryPoint = longEntry.c_str();
    CHECK(SerializeShader(bad).empty());
    const std::string maxEntry(255, 'e');
    bad = d;
    bad.entryPoint = maxEntry.c_str();
    CHECK(ParseShader(SerializeShader(bad), s) && s.entryPoint == maxEntry);
    // the size limit: 16 MiB stores, one byte more does not (and the scan stops there)
    std::string big((16u << 20), 'x');
    bad = d;
    bad.code = big.c_str();
    CHECK(!SerializeShader(bad).empty());
    big.push_back('x');
    bad.code = big.c_str();
    CHECK(SerializeShader(bad).empty());
    bad = spirv;
    bad.codeSize = (16u << 20) + 4;
    CHECK(SerializeShader(bad).empty());

    // parsing: every truncation fails, trailing bytes fail, damaged fields fail, and no input crashes
    for (size_t n = 0; n < bytes.size(); ++n)
        CHECK(!ParseShader(bytes.substr(0, n), s));
    CHECK(!ParseShader(bytes + "x", s));
    CHECK(!ParseShader(std::string(), s));
    auto corrupt = [&](size_t offset, uint8_t value) {
        std::string b = bytes;
        b[offset] = (char)value;
        return b;
    };
    CHECK(!ParseShader(corrupt(0, 1), s));   // version (1: written before Direct3D was removed)
    CHECK(!ParseShader(corrupt(0, 3), s));   // version
    CHECK(!ParseShader(corrupt(1, 2), s));   // stage
    CHECK(!ParseShader(corrupt(2, 9), s));   // language
    // entry length 6 at offset 3: a longer one runs into the following fields and leaves the sizes inconsistent
    CHECK(!ParseShader(corrupt(3, 7), s));
    const size_t dxsoOffset = 4 + 6 + 2 + 2 + 2 + 1;
    CHECK(!ParseShader(corrupt(dxsoOffset, 2), s)); // usesDxsoConstants must be 0 or 1
    // an embedded NUL in a text shader or the entry point would silently cut it short
    CHECK(!ParseShader(corrupt(bytes.size() - 3, 0), s));
    CHECK(!ParseShader(corrupt(5, 0), s));
    // a text-language flag on SPIR-V words with a zero byte, and SPIR-V whose size is not whole words
    std::string asText = spirvBytes;
    asText[2] = (char)ShaderLanguage::GLSL_Vulkan;
    CHECK(!ParseShader(asText, s));
    ShaderDesc odd = d;
    odd.language = ShaderLanguage::GLSL_Vulkan;
    odd.code = "abcdef";
    std::string oddBytes = SerializeShader(odd);
    oddBytes[2] = (char)ShaderLanguage::SPIRV;
    CHECK(!ParseShader(oddBytes, s));
    // size field: zero and over the limit
    std::string zero = bytes;
    const size_t sizeOffset = dxsoOffset + 1;
    memset(&zero[sizeOffset], 0, 4);
    CHECK(!ParseShader(zero, s));
    std::string huge = bytes;
    const uint32_t over = (16u << 20) + 1;
    memcpy(&huge[sizeOffset], &over, 4);
    CHECK(!ParseShader(huge, s));
    // fuzz: random byte changes never crash, and anything that parses serializes back to the same bytes
    std::mt19937 rng(1234);
    for (int i = 0; i < 20000; ++i)
    {
        std::string b = (i & 1) ? bytes : spirvBytes;
        const int edits = 1 + (int)(rng() % 3);
        for (int e = 0; e < edits; ++e)
            b[rng() % b.size()] = (char)(rng() & 0xFF);
        StoredShader out;
        if (ParseShader(b, out))
            CHECK(SerializeShader(out.Desc()) == b);
    }
    // a failed parse leaves the output alone
    StoredShader keep;
    keep.code = "kept";
    CHECK(!ParseShader("junk", keep) && keep.code == "kept");
}

static void TestPipelineRecords()
{
    const PipelineDesc d = FullDesc();
    const ModuleId vs{ 1, 2 }, ps{ 3, 4 };
    const std::string record = SerializePipeline(d, vs, ps);
    PipelineDesc out;
    ModuleId ovs, ops;
    CHECK(ParsePipeline(record, out, ovs, ops));
    CHECK(ovs == vs && ops == ps);
    CHECK(SameState(d, out));
    CHECK(!out.vertexShader && !out.pixelShader && out.debugName == nullptr);
    CHECK(SerializePipeline(out, vs, ps) == record);
    // field-by-field: the record kept every value
    CHECK(out.vertexLayout.attributeCount == 3 && out.vertexLayout.attributes[2].location == 15 &&
          out.vertexLayout.attributes[2].stream == 7 && out.vertexLayout.attributes[2].format == VertexFormat::Half4 &&
          out.vertexLayout.attributes[2].offset == 65535);
    CHECK(out.vertexLayout.strides[7] == 8 && out.vertexLayout.instanced[7] == 1);
    CHECK(out.topology == PrimitiveTopology::TriangleFan && out.blend[3].writeMask == 6 && out.blend[1].enable && !out.blend[0].enable);
    CHECK(out.depthStencil.front.fail == StencilOp::Decr && out.depthStencil.back.func == CompareFunc::Never);
    CHECK(out.depthStencil.stencilReadMask == 0x0F && out.depthStencil.stencilWriteMask == 0xF0);
    CHECK(out.raster.cull == CullMode::Front && out.raster.fill == FillMode::Wireframe && out.raster.scissor);
    CHECK(out.raster.depthBias == -0.25f && out.raster.slopeScaledBias == 3.5f);
    CHECK(out.colorFormats[1] == Format::BGRA8_SRGB && out.depthFormat == Format::D24_UNORM_S8_UINT && out.sampleCount == 4);

    // what is not part of the key: handles, name, unused streams, attributes past the count
    PipelineDesc same = d;
    same.vertexShader = Shader{ 99 };
    same.debugName = "renamed";
    same.vertexLayout.strides[5] = 1234; // no attribute reads stream 5
    same.vertexLayout.instanced[5] = 1;
    same.vertexLayout.attributes[3] = { 9, 9, VertexFormat::Float1, 9 };
    CHECK(SerializePipeline(same, vs, ps) == record);
    // what is: every used field, and the module ids
    std::set<std::string> variants{ record };
    auto variant = [&](auto change) {
        PipelineDesc v = d;
        change(v);
        CHECK(variants.insert(SerializePipeline(v, vs, ps)).second);
    };
    variant([](PipelineDesc &v) { v.vertexLayout.attributeCount = 2; });
    variant([](PipelineDesc &v) { v.vertexLayout.attributes[0].location = 4; });
    variant([](PipelineDesc &v) { v.vertexLayout.attributes[0].stream = 1; });
    variant([](PipelineDesc &v) { v.vertexLayout.attributes[0].format = VertexFormat::Float4; });
    variant([](PipelineDesc &v) { v.vertexLayout.attributes[0].offset = 4; });
    variant([](PipelineDesc &v) { v.vertexLayout.strides[0] = 36; });
    variant([](PipelineDesc &v) { v.vertexLayout.instanced[0] = 1; });
    variant([](PipelineDesc &v) { v.topology = PrimitiveTopology::PointList; });
    for (uint32_t i = 0; i < RHI_MAX_RENDER_TARGETS; ++i)
    {
        variant([i](PipelineDesc &v) { v.blend[i].enable = !v.blend[i].enable; });
        variant([i](PipelineDesc &v) { v.blend[i].srcColor = BlendFactor::One; });
        variant([i](PipelineDesc &v) { v.blend[i].dstColor = BlendFactor::One; });
        variant([i](PipelineDesc &v) { v.blend[i].colorOp = BlendOp::Add; });
        variant([i](PipelineDesc &v) { v.blend[i].srcAlpha = BlendFactor::One; });
        variant([i](PipelineDesc &v) { v.blend[i].dstAlpha = BlendFactor::One; });
        variant([i](PipelineDesc &v) { v.blend[i].alphaOp = BlendOp::Add; });
        variant([i](PipelineDesc &v) { v.blend[i].writeMask = 0; });
        variant([i](PipelineDesc &v) { v.colorFormats[i] = Format::R32_FLOAT; });
    }
    variant([](PipelineDesc &v) { v.depthStencil.depthTest = true; });
    variant([](PipelineDesc &v) { v.depthStencil.depthWrite = true; });
    variant([](PipelineDesc &v) { v.depthStencil.depthFunc = CompareFunc::Less; });
    variant([](PipelineDesc &v) { v.depthStencil.stencilTest = false; });
    for (int face = 0; face < 2; ++face)
    {
        auto f = [face](PipelineDesc &v) -> StencilFaceState & { return face ? v.depthStencil.back : v.depthStencil.front; };
        variant([f](PipelineDesc &v) { f(v).fail = StencilOp::Keep; });
        variant([f](PipelineDesc &v) { f(v).depthFail = StencilOp::Keep; });
        variant([f](PipelineDesc &v) { f(v).pass = StencilOp::Keep; });
        variant([f](PipelineDesc &v) { f(v).func = CompareFunc::Always; });
    }
    variant([](PipelineDesc &v) { v.depthStencil.stencilReadMask = 0xFF; });
    variant([](PipelineDesc &v) { v.depthStencil.stencilWriteMask = 0xFF; });
    variant([](PipelineDesc &v) { v.raster.cull = CullMode::None; });
    variant([](PipelineDesc &v) { v.raster.fill = FillMode::Solid; });
    variant([](PipelineDesc &v) { v.raster.scissor = false; });
    variant([](PipelineDesc &v) { v.raster.depthBias = 0.0f; });
    variant([](PipelineDesc &v) { v.raster.depthBias = 0.25f; }); // sign matters
    variant([](PipelineDesc &v) { v.raster.slopeScaledBias = 0.0f; });
    variant([](PipelineDesc &v) { v.depthFormat = Format::D32_FLOAT; });
    variant([](PipelineDesc &v) { v.sampleCount = 1; });
    CHECK(variants.insert(SerializePipeline(d, ps, vs)).second); // swapped shaders
    CHECK(variants.insert(SerializePipeline(d, ModuleId{ 1, 3 }, ps)).second);
    // -0.0 and 0.0 are the same bias to every API but different bytes: two records, never a wrong pipeline
    PipelineDesc nz = d, pz = d;
    nz.raster.depthBias = -0.0f;
    pz.raster.depthBias = 0.0f;
    CHECK(SerializePipeline(nz, vs, ps) != SerializePipeline(pz, vs, ps));

    // a stream index past the table in an attribute does not make the normalisation write out of bounds
    PipelineDesc wild = d;
    wild.vertexLayout.attributes[0].stream = 200;
    PipelineDesc wildOut;
    CHECK(!ParsePipeline(SerializePipeline(wild, vs, ps), wildOut, ovs, ops));
    // more attributes than the table holds: recorded (16 of them) but never parsed back into a pipeline
    PipelineDesc many = d;
    many.vertexLayout.attributeCount = RHI_MAX_VERTEX_ATTRIBUTES + 1;
    for (auto &a : many.vertexLayout.attributes)
        a = { 0, 0, VertexFormat::Float1, 0 };
    CHECK(!ParsePipeline(SerializePipeline(many, vs, ps), wildOut, ovs, ops));
    PipelineDesc full16 = many;
    full16.vertexLayout.attributeCount = RHI_MAX_VERTEX_ATTRIBUTES;
    for (uint32_t i = 0; i < RHI_MAX_VERTEX_ATTRIBUTES; ++i)
        full16.vertexLayout.attributes[i].location = (uint8_t)i;
    CHECK(ParsePipeline(SerializePipeline(full16, vs, ps), wildOut, ovs, ops) && wildOut.vertexLayout.attributeCount == 16);
    // the default desc round-trips too
    CHECK(ParsePipeline(SerializePipeline(PipelineDesc{}, {}, {}), wildOut, ovs, ops) && ovs.Empty() && ops.Empty());

    // truncation and trailing bytes
    for (size_t n = 0; n < record.size(); ++n)
        CHECK(!ParsePipeline(record.substr(0, n), out, ovs, ops));
    CHECK(!ParsePipeline(record + '\0', out, ovs, ops));
    // each out-of-range field on its own
    auto bad = [&](auto change) {
        PipelineDesc v = d;
        change(v);
        PipelineDesc o;
        ModuleId a, b;
        CHECK(!ParsePipeline(SerializePipeline(v, vs, ps), o, a, b));
    };
    bad([](PipelineDesc &v) { v.vertexLayout.attributes[1].location = RHI_MAX_VERTEX_ATTRIBUTES; });
    bad([](PipelineDesc &v) { v.vertexLayout.attributes[1].stream = RHI_MAX_VERTEX_STREAMS; });
    bad([](PipelineDesc &v) { v.vertexLayout.attributes[1].format = static_cast<VertexFormat>(17); });
    bad([](PipelineDesc &v) { v.vertexLayout.instanced[0] = 2; });
    bad([](PipelineDesc &v) { v.topology = static_cast<PrimitiveTopology>(6); });
    bad([](PipelineDesc &v) { v.blend[3].srcColor = static_cast<BlendFactor>(13); });
    bad([](PipelineDesc &v) { v.blend[3].dstColor = static_cast<BlendFactor>(13); });
    bad([](PipelineDesc &v) { v.blend[3].colorOp = static_cast<BlendOp>(5); });
    bad([](PipelineDesc &v) { v.blend[3].srcAlpha = static_cast<BlendFactor>(13); });
    bad([](PipelineDesc &v) { v.blend[3].dstAlpha = static_cast<BlendFactor>(13); });
    bad([](PipelineDesc &v) { v.blend[3].alphaOp = static_cast<BlendOp>(5); });
    bad([](PipelineDesc &v) { v.blend[3].writeMask = 0x10; });
    bad([](PipelineDesc &v) { v.depthStencil.depthFunc = static_cast<CompareFunc>(8); });
    bad([](PipelineDesc &v) { v.depthStencil.front.fail = static_cast<StencilOp>(8); });
    bad([](PipelineDesc &v) { v.depthStencil.back.depthFail = static_cast<StencilOp>(8); });
    bad([](PipelineDesc &v) { v.depthStencil.back.pass = static_cast<StencilOp>(8); });
    bad([](PipelineDesc &v) { v.depthStencil.back.func = static_cast<CompareFunc>(8); });
    bad([](PipelineDesc &v) { v.raster.cull = static_cast<CullMode>(3); });
    bad([](PipelineDesc &v) { v.raster.fill = static_cast<FillMode>(2); });
    bad([](PipelineDesc &v) { v.colorFormats[2] = Format::Count; });
    bad([](PipelineDesc &v) { v.depthFormat = Format::Count; });
    bad([](PipelineDesc &v) { v.sampleCount = 0; });
    bad([](PipelineDesc &v) { v.sampleCount = 65; });
    PipelineDesc ok64 = d;
    ok64.sampleCount = 64;
    CHECK(ParsePipeline(SerializePipeline(ok64, vs, ps), out, ovs, ops));
    bad([](PipelineDesc &v) { v.sampleCount = 3; }); // not a power of two
    bad([](PipelineDesc &v) { v.sampleCount = 48; });
    // a bool byte other than 0/1 (only damage can make one)
    {
        std::string b = record;
        const size_t enableOffset = 32 + 1 + 3 * 5 + 16 + 8 + 1; // ids, count, 3 attributes, strides, instanced, topology
        CHECK(b[enableOffset] == 0 && b[enableOffset + 8] == 1); // blend[0].enable, blend[1].enable
        b[enableOffset] = 2;
        CHECK(!ParsePipeline(b, out, ovs, ops));
    }
    // fuzz: never crashes; whatever parses re-serializes to the same bytes (nothing is silently changed)
    std::mt19937 rng(99);
    for (int i = 0; i < 50000; ++i)
    {
        std::string b = record;
        const int edits = 1 + (int)(rng() % 4);
        for (int e = 0; e < edits; ++e)
            b[rng() % b.size()] = (char)(rng() & 0xFF);
        PipelineDesc o;
        ModuleId a, c;
        if (ParsePipeline(b, o, a, c))
            CHECK(SerializePipeline(o, a, c) == b);
    }
    // a failed parse leaves the outputs alone
    PipelineDesc untouched;
    untouched.sampleCount = 7;
    ModuleId keepVs{ 5, 5 };
    CHECK(!ParsePipeline("short", untouched, keepVs, ops) && untouched.sampleCount == 7 && keepVs == ModuleId{ 5, 5 });
}

static void TestPipelineValid()
{
    DeviceCaps caps;
    caps.maxSampleCount = 4;
    PipelineDesc d = FullDesc(); // 4 samples, RGBA16F + BGRA8 sRGB colour, D24S8 depth
    CHECK(PipelineDescValid(d, caps));
    auto invalid = [&](auto change) {
        PipelineDesc v = d;
        change(v);
        CHECK(!PipelineDescValid(v, caps));
    };
    invalid([](PipelineDesc &v) { v.sampleCount = 8; });  // more than the device has
    invalid([](PipelineDesc &v) { v.sampleCount = 0; });
    invalid([](PipelineDesc &v) { v.sampleCount = 3; });
    invalid([](PipelineDesc &v) { v.colorFormats[2] = Format::D32_FLOAT; }); // depth as colour
    invalid([](PipelineDesc &v) { v.colorFormats[0] = Format::BC1_UNORM; }); // compressed: never a render target
    invalid([](PipelineDesc &v) { v.colorFormats[3] = Format::BC5_UNORM; });
    invalid([](PipelineDesc &v) { v.depthFormat = Format::RGBA8_UNORM; });   // colour as depth
    invalid([](PipelineDesc &v) { v.depthFormat = Format::Count; });
    invalid([](PipelineDesc &v) { v.colorFormats[0] = Format::Count; });
    invalid([](PipelineDesc &v) { v.vertexLayout.attributeCount = 17; });
    invalid([](PipelineDesc &v) { v.vertexLayout.attributes[0].location = 16; });
    invalid([](PipelineDesc &v) { v.vertexLayout.attributes[0].stream = 8; });
    invalid([](PipelineDesc &v) { v.vertexLayout.attributes[0].format = static_cast<VertexFormat>(99); });
    invalid([](PipelineDesc &v) { v.vertexLayout.instanced[3] = 7; });
    invalid([](PipelineDesc &v) { v.topology = static_cast<PrimitiveTopology>(9); });
    invalid([](PipelineDesc &v) { v.blend[1].colorOp = static_cast<BlendOp>(9); });
    invalid([](PipelineDesc &v) { v.blend[1].writeMask = 0x1F; });
    invalid([](PipelineDesc &v) { v.depthStencil.back.pass = static_cast<StencilOp>(9); });
    invalid([](PipelineDesc &v) { v.raster.cull = static_cast<CullMode>(9); });
    invalid([](PipelineDesc &v) { v.raster.fill = static_cast<FillMode>(9); });
    invalid([](PipelineDesc &v) { v.depthStencil.depthFunc = static_cast<CompareFunc>(9); });
    // a depth-only pass, a colour-only pass, and the default description are fine
    PipelineDesc depthOnly = d;
    for (auto &f : depthOnly.colorFormats)
        f = Format::Unknown;
    CHECK(PipelineDescValid(depthOnly, caps));
    PipelineDesc colourOnly = d;
    colourOnly.depthFormat = Format::Unknown;
    CHECK(PipelineDescValid(colourOnly, caps));
    CHECK(PipelineDescValid(PipelineDesc{}, caps));
    // a device that reports no multisampling still takes one sample
    DeviceCaps none;
    none.maxSampleCount = 0;
    CHECK(PipelineDescValid(PipelineDesc{}, none));
    PipelineDesc two;
    two.sampleCount = 2;
    CHECK(!PipelineDescValid(two, none));
}

static void TestFiles(const fs::path &root)
{
    const fs::path dir = root / "files";
    fs::create_directories(dir);
    std::string out = "stale";
    CHECK(!ReadWholeFile(dir / "missing", out) && out.empty());
    // empty, small, and larger than the read chunk
    CHECK(WriteFileAtomic(dir / "empty", "", 0) && ReadWholeFile(dir / "empty", out) && out.empty());
    std::string big(200000, '\0');
    for (size_t i = 0; i < big.size(); ++i)
        big[i] = (char)(i * 7);
    CHECK(WriteFileAtomic(dir / "big", big.data(), big.size()) && ReadWholeFile(dir / "big", out) && out == big);
    // overwrite replaces the whole file
    CHECK(WriteFileAtomic(dir / "big", "abc", 3) && ReadWholeFile(dir / "big", out) && out == "abc");
    // no temporaries left behind
    CHECK(CountEntries(dir) == 2);
    // a missing directory, and a directory in the target's place
    CHECK(!WriteFileAtomic(dir / "no" / "such", "x", 1));
    fs::create_directories(dir / "isdir");
    CHECK(!WriteFileAtomic(dir / "isdir", "x", 1));
    CHECK(fs::is_directory(dir / "isdir") && CountEntries(dir) == 3);
#if !defined(_WIN32)
    CHECK(!ReadWholeFile(dir / "isdir", out) && out.empty()); // reading a directory fails cleanly
    // many writers racing on one name: every result is one complete version
    std::vector<std::thread> writers;
    for (int t = 0; t < 8; ++t)
        writers.emplace_back([&dir, t]() {
            const std::string body(5000 + t, (char)('a' + t));
            for (int i = 0; i < 50; ++i)
                WriteFileAtomic(dir / "race", body.data(), body.size());
        });
    for (auto &w : writers)
        w.join();
    CHECK(ReadWholeFile(dir / "race", out) && out.size() >= 5000 && out.size() < 5008 &&
          std::all_of(out.begin(), out.end(), [&](char c) { return c == out[0]; }) && out.size() == 5000u + (size_t)(out[0] - 'a'));
    CHECK(CountEntries(dir) == 4);
#endif
}

#if !defined(_WIN32)
// Files may not grow past limit bytes while it lives (writes fail with EFBIG instead of the signal).
struct FileSizeLimit
{
    rlimit saved{};
    explicit FileSizeLimit(rlim_t limit)
    {
        signal(SIGXFSZ, SIG_IGN);
        getrlimit(RLIMIT_FSIZE, &saved);
        rlimit l = saved;
        l.rlim_cur = limit;
        setrlimit(RLIMIT_FSIZE, &l);
    }
    ~FileSizeLimit() { setrlimit(RLIMIT_FSIZE, &saved); }
};
#endif

static void TestBlobPack(const fs::path &root)
{
    const fs::path dir = root / "pack";
    fs::create_directories(dir);
    const fs::path path = dir / "a.pack";
    const ModuleId k1{ 1, 1 }, k2{ 2, 2 }, k3{ 3, 3 };
    std::string out;
    {
        BlobPack pack;
        CHECK(!pack.Find(k1, out) && pack.Count() == 0); // before Open
        CHECK(!pack.Add(k1, "x", 1));                     // not open: kept for this run only
        CHECK(pack.Find(k1, out) && out == "x");
        CHECK(pack.Open(path, "driver A"));
        CHECK(pack.Count() == 0); // Open starts from the file
        CHECK(pack.Add(k1, "one", 3) && pack.Add(k2, "", 0));
        CHECK(!pack.Add(k1, "again", 5)); // first value wins
        CHECK(pack.Find(k1, out) && out == "one" && pack.Find(k2, out) && out.empty() && !pack.Find(k3, out));
        CHECK(pack.Count() == 2);
        std::string binary(70000, '\0');
        binary[69999] = 'z';
        CHECK(pack.Add(k3, binary.data(), binary.size()));
    }
    {
        BlobPack pack;
        CHECK(pack.Open(path, "driver A") && pack.Count() == 3);
        CHECK(pack.Find(k1, out) && out == "one" && pack.Find(k3, out) && out.size() == 70000 && out[69999] == 'z');
        pack.Close();
        CHECK(!pack.Find(k1, out) && pack.Count() == 0);
        pack.Close(); // twice is fine
    }
    // another identity, or one that is a prefix of it, starts over
    {
        BlobPack pack;
        CHECK(pack.Open(path, "driver A2") && pack.Count() == 0);
        CHECK(pack.Add(k1, "B", 1));
    }
    {
        BlobPack pack;
        CHECK(pack.Open(path, "driver A") && pack.Count() == 0);
        CHECK(pack.Add(k1, "one", 3) && pack.Add(k2, "two", 3));
    }
    // Replace: a present key takes the new blob, now and after reopening (the last entry in the file wins)
    {
        BlobPack pack;
        CHECK(pack.Open(path, "driver A") && pack.Count() == 2);
        CHECK(pack.Replace(k1, "ONE!", 4) && pack.Find(k1, out) && out == "ONE!");
        CHECK(pack.Replace(k3, "new", 3) && pack.Count() == 3); // an absent key is added
        CHECK(pack.Replace(k1, "uno", 3));
        CHECK(Slurp(path).size() > 0);
        pack.Close();
        const size_t withDuplicates = fs::file_size(path);
        CHECK(pack.Open(path, "driver A") && pack.Count() == 3 && pack.Find(k1, out) && out == "uno");
        CHECK(pack.Find(k2, out) && out == "two" && pack.Find(k3, out) && out == "new");
        pack.Close();
        CHECK(fs::file_size(path) < withDuplicates); // compacted to one entry per key
        CHECK(pack.Open(path, "driver A") && pack.Count() == 3 && pack.Find(k1, out) && out == "uno");
        // not open: kept for this run only
        pack.Close();
        CHECK(!pack.Replace(k1, "mem", 3) && pack.Find(k1, out) && out == "mem");
    }
    {
        Spit(path, "");
        BlobPack pack;
        CHECK(pack.Open(path, "driver A") && pack.Add(k1, "one", 3) && pack.Add(k2, "two", 3));
    }
    // blobs are read from the file when asked for: interleaved appends and reads see every blob intact, and a blob
    // another process overwrote after Open is reported missing instead of returned damaged
    {
        const fs::path lazy = dir / "lazy.pack";
        BlobPack pack;
        CHECK(pack.Open(lazy, "lazy"));
        for (uint64_t i = 0; i < 300; ++i)
        {
            const std::string value(1 + i * 37 % 5000, (char)('a' + i % 26));
            CHECK(pack.Add(ModuleId{ i, i }, value.data(), value.size()));
            std::string back;
            CHECK(pack.Find(ModuleId{ i / 2, i / 2 }, back) && back.size() == 1 + (i / 2) * 37 % 5000);
        }
        pack.Close();
        CHECK(pack.Open(lazy, "lazy") && pack.Count() == 300);
        std::string back;
        // (damaged before the first read: once read, stdio may serve the intact bytes it already buffered, which is
        // also fine: intact data or a miss, never damaged data)
        {
            std::fstream f(lazy, std::ios::in | std::ios::out | std::ios::binary);
            f.seekp(-2, std::ios::end); // inside the last blob
            f.put('#');
        }
        CHECK(!pack.Find(ModuleId{ 299, 299 }, back));
        CHECK(pack.Find(ModuleId{ 7, 7 }, back) && back.size() == 1 + 7 * 37 % 5000);
        // the file shrinking under it: a miss, not a crash
        fs::resize_file(lazy, 100);
        CHECK(!pack.Find(ModuleId{ 200, 200 }, back));
    }
    // a torn last entry costs only that entry, and the file is repaired
    const std::string whole = Slurp(path);
    for (size_t cut = 1; cut < 4 + 8 + 16 + 3; ++cut)
    {
        Spit(path, whole.substr(0, whole.size() - cut));
        BlobPack pack;
        CHECK(pack.Open(path, "driver A") && pack.Count() == 1 && pack.Find(k1, out) && out == "one" && !pack.Find(k2, out));
        pack.Close();
        CHECK(Slurp(path).size() == whole.size() - (4 + 8 + 16 + 3));
    }
    // a damaged byte in an entry stops the read there
    Spit(path, whole);
    {
        std::string damaged = whole;
        damaged[damaged.size() - 1] ^= 0x40;
        Spit(path, damaged);
        BlobPack pack;
        CHECK(pack.Open(path, "driver A") && pack.Count() == 1);
    }
    // an entry too short to hold a key ends the read
    {
        std::string file = whole.substr(0, whole.size() - (4 + 8 + 16 + 3) * 2);
        const uint32_t size = 4;
        const uint64_t check = Fnv1a64("abcd", 4);
        file.append((const char *)&size, 4).append((const char *)&check, 8).append("abcd");
        Spit(path, file);
        BlobPack pack;
        CHECK(pack.Open(path, "driver A") && pack.Count() == 0);
    }
    // a duplicated entry (two runs that both added it) is read once and dropped from the file
    {
        Spit(path, "");
        BlobPack a;
        CHECK(a.Open(path, "dup") && a.Add(k1, "v1", 2));
        a.Close();
        std::string file = Slurp(path);
        const std::string entry = file.substr(file.size() - (4 + 8 + 16 + 2));
        Spit(path, file + entry);
        BlobPack b;
        CHECK(b.Open(path, "dup") && b.Count() == 1);
        b.Close();
        CHECK(Slurp(path) == file);
    }
    // garbage, an empty file, and a header from a newer version all start over
    for (const std::string &junk : { std::string(), std::string("OBBLOBPK"), std::string(100, '\xff') })
    {
        Spit(path, junk);
        BlobPack pack;
        CHECK(pack.Open(path, "x") && pack.Count() == 0 && pack.Add(k1, "y", 1));
    }
    // an unusable location: Open fails, lookups of what was added still work
    {
        BlobPack pack;
        CHECK(!pack.Open(dir / "no" / "such.pack", "x"));
        CHECK(!pack.Add(k1, "z", 1) && pack.Find(k1, out) && out == "z");
    }
#if !defined(_WIN32)
    // a read-only pack that is already clean opens for reading but cannot be appended to
    {
        Spit(path, "");
        BlobPack a;
        CHECK(a.Open(path, "ro") && a.Add(k1, "kept", 4));
        a.Close();
        chmod(path.c_str(), 0444);
        BlobPack pack;
        const bool root = geteuid() == 0;
        CHECK(pack.Open(path, "ro") == root && pack.Find(k1, out) && out == "kept");
        if (!root)
        {
            // nothing can be appended: new blobs live in memory for the run, the file is unchanged
            const auto size = fs::file_size(path);
            CHECK(!pack.Add(k2, "mem", 3) && pack.Find(k2, out) && out == "mem" && pack.Count() == 2);
            CHECK(!pack.Replace(k1, "new", 3) && pack.Find(k1, out) && out == "new" && fs::file_size(path) == size);
        }
        chmod(path.c_str(), 0644);
    }
    // a full disk while appending: Add reports it, the value is still found this run, the file stays readable
    {
        Spit(path, "");
        BlobPack pack;
        CHECK(pack.Open(path, "full"));
        const auto size = fs::file_size(path);
        {
            FileSizeLimit limit(size + 10);
            CHECK(!pack.Add(k1, "0123456789", 10));
        }
        CHECK(pack.Find(k1, out) && out == "0123456789");
        // an entry larger than stdio's buffer fails inside fwrite rather than at the flush
        const std::string large(100000, 'L');
        {
            FileSizeLimit limit(fs::file_size(path) + 1000);
            CHECK(!pack.Add(k2, large.data(), large.size()));
        }
        CHECK(pack.Find(k2, out) && out == large);
        pack.Close();
        CHECK(pack.Open(path, "full") && pack.Count() == 0); // the partial entry was dropped
    }
    // WriteFileAtomic on a full disk: a short fwrite and a failing fclose both fail it, leaving no temporary
    {
        const size_t before = CountEntries(dir);
        const std::string large(100000, 'w'), small(100, 's');
        FileSizeLimit limit(1000);
        CHECK(!WriteFileAtomic(dir / "large", large.data(), large.size()));
        CHECK(!WriteFileAtomic(dir / "small", small.data(), small.size()) || small.size() <= 1000);
        CHECK(!WriteFileAtomic(dir / "medium", large.data(), 2000));
        CHECK(CountEntries(dir) == before + (fs::exists(dir / "small") ? 1 : 0));
        fs::remove(dir / "small");
    }
    // a full disk while repairing a damaged pack: Open fails without leaving temporaries
    {
        Spit(path, std::string(64, 'q'));
        const size_t before = CountEntries(dir);
        FileSizeLimit limit(8);
        BlobPack pack;
        CHECK(!pack.Open(path, "identity longer than the limit"));
        CHECK(CountEntries(dir) == before);
    }
    // many threads adding and finding at once
    {
        Spit(path, "");
        BlobPack pack;
        CHECK(pack.Open(path, "threads"));
        std::vector<std::thread> threads;
        for (int t = 0; t < 8; ++t)
            threads.emplace_back([&pack, t]() {
                for (uint64_t i = 0; i < 200; ++i)
                {
                    const ModuleId key{ i, 0 };
                    const std::string value = std::to_string(i);
                    pack.Add(key, value.data(), value.size());
                    std::string v;
                    if (!pack.Find(key, v) || v != value)
                        std::abort();
                    (void)t;
                }
            });
        for (auto &t : threads)
            t.join();
        CHECK(pack.Count() == 200);
        pack.Close();
        CHECK(pack.Open(path, "threads") && pack.Count() == 200);
    }
#endif
}

static ShaderDesc TextShader(const char *code, ShaderStage stage = ShaderStage::Vertex)
{
    ShaderDesc d;
    d.stage = stage;
    d.language = ShaderLanguage::GLSL_GL330;
    d.code = code;
    return d;
}

static void TestStore(const fs::path &root)
{
    const fs::path dir = root / "store";
    std::vector<void *> destroyed;
    auto destroy = [&destroyed](void *p) { destroyed.push_back(p); };
    int objects[64];
    void *const A = &objects[0], *const B = &objects[1], *const C = &objects[2];

    // unusable locations
    {
        PipelineStore store;
        CHECK(!store.Open({}, destroy));
        Spit(root / "plainfile", "x");
        CHECK(!store.Open(root / "plainfile", destroy));
        CHECK(!store.Open(root / "plainfile" / "below", destroy));
        // a closed store does nothing, and says so
        CHECK(!store.IsOpen() && store.Directory().empty() && store.LoadedRecords().empty());
        const ModuleId id = store.RecordShader(TextShader("void main() {}"));
        CHECK(!id.Empty()); // ids do not depend on the store
        CHECK(!store.RecordPipeline("r") && store.Take("r") == nullptr && !store.Offer("r", A) && !store.Claimed("r"));
        StoredShader s;
        CHECK(!store.LoadShader(id, s));
        bool ran = false;
        store.StartPrebuild([&ran](PipelineStore &) { ran = true; });
        CHECK(!ran && !store.IsBusy());
        const PipelineStoreStats st = store.Stats();
        CHECK(st.recorded == 0 && st.held == 0 && st.hits == 0 && !st.busy);
        store.Close();
    }

    // first run: shaders and pipelines are recorded once
    const ShaderDesc vs = TextShader("#version 330\nvoid main() { gl_Position = vec4(0.0); }\n");
    const ShaderDesc ps = TextShader("#version 330\nout vec4 c; void main() { c = vec4(1.0); }\n", ShaderStage::Pixel);
    ModuleId vsId, psId;
    std::string r1, r2, r3;
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy) && store.IsOpen() && store.Directory() == dir && store.LoadedRecords().empty());
        vsId = store.RecordShader(vs);
        psId = store.RecordShader(ps);
        CHECK(!vsId.Empty() && vsId != psId);
        CHECK(store.RecordShader(vs) == vsId && ShaderId(vs) == vsId); // same content, same id
        CHECK(CountEntries(dir / "modules") == 2);
        const auto written = fs::last_write_time(dir / "modules" / (ModuleIdText(vsId) + ".bin"));
        StoredShader s;
        CHECK(store.LoadShader(vsId, s) && s.code == (const char *)vs.code && store.LoadShader(psId, s) && s.stage == ShaderStage::Pixel);
        CHECK(!store.LoadShader(ModuleId{ 7, 7 }, s) && !store.LoadShader(ModuleId{}, s));
        CHECK(store.RecordShader(ShaderDesc{}).Empty()); // no code: nothing recorded
        CHECK(CountEntries(dir / "modules") == 2);

        PipelineDesc p = FullDesc();
        r1 = SerializePipeline(p, vsId, psId);
        p.topology = PrimitiveTopology::LineList;
        r2 = SerializePipeline(p, vsId, psId);
        p.topology = PrimitiveTopology::PointList;
        r3 = SerializePipeline(p, vsId, psId);
        CHECK(store.RecordPipeline(r1) && !store.RecordPipeline(r1) && store.RecordPipeline(r2));
        CHECK(!store.RecordPipeline(std::string()));
        CHECK(store.Stats().recorded == 2);
        // not prebuilding: a miss claims nothing
        CHECK(store.Take(r1) == nullptr && !store.Claimed(r1));
        // offers outside a prebuild are held too (a backend may warm things itself)
        CHECK(store.Offer(r1, A) && !store.Offer(r1, B)); // one object per record
        CHECK(!store.Offer(r2, nullptr));
        CHECK(store.Stats().held == 1);
        CHECK(store.Take(r1) == A && store.Take(r1) == nullptr && store.Stats().hits == 1);
        (void)written;
    }
    CHECK(destroyed.empty());

    // second run: the records come back in order, modules are not rewritten
    {
        const auto before = fs::last_write_time(dir / "modules" / (ModuleIdText(vsId) + ".bin"));
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        CHECK(store.LoadedRecords().size() == 2 && store.LoadedRecords()[0] == r1 && store.LoadedRecords()[1] == r2);
        CHECK(store.Stats().recorded == 2 && !store.RecordPipeline(r2) && store.RecordPipeline(r3));
        CHECK(store.RecordShader(vs) == vsId);
        CHECK(fs::last_write_time(dir / "modules" / (ModuleIdText(vsId) + ".bin")) == before);
        // held objects are destroyed exactly once at Close
        CHECK(store.Offer(r1, A) && store.Offer(r2, B));
        CHECK(store.Take(r2) == B);
        store.Close();
        CHECK(destroyed.size() == 1 && destroyed[0] == A);
        CHECK(!store.IsOpen() && store.Directory().empty() && store.LoadedRecords().empty());
        store.Close();
        CHECK(destroyed.size() == 1);
        // reopening the same object works and sees the third record
        CHECK(store.Open(dir, destroy) && store.LoadedRecords().size() == 3);
        // opening again while open closes first
        CHECK(store.Offer(r1, C));
        CHECK(store.Open(dir, destroy) && destroyed.size() == 2 && destroyed[1] == C);
    }
    destroyed.clear();

    // module files: a damaged or swapped one is not loaded; one with the wrong size is rewritten
    {
        const fs::path vsFile = dir / "modules" / (ModuleIdText(vsId) + ".bin");
        const fs::path psFile = dir / "modules" / (ModuleIdText(psId) + ".bin");
        const std::string good = Slurp(vsFile);
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        StoredShader s;
        std::string flipped = good;
        flipped[flipped.size() - 2] ^= 1;
        Spit(vsFile, flipped);
        CHECK(!store.LoadShader(vsId, s));
        fs::copy_file(psFile, vsFile, fs::copy_options::overwrite_existing);
        CHECK(!store.LoadShader(vsId, s));
        Spit(vsFile, good.substr(0, 10));
        CHECK(!store.LoadShader(vsId, s));
        CHECK(store.RecordShader(vs) == vsId && Slurp(vsFile) == good); // wrong size: written again
        // same size, wrong bytes: kept (a stat is all a recorded shader costs); LoadShader catches it
        Spit(vsFile, flipped);
        PipelineStore other;
        CHECK(other.Open(dir, destroy) && other.RecordShader(vs) == vsId && Slurp(vsFile) == flipped && !other.LoadShader(vsId, s));
        Spit(vsFile, good);
        // a file that hashes to its name but is not a shader record
        const std::string junk = "not a shader record";
        const ModuleId junkId = HashContent(junk.data(), junk.size());
        Spit(dir / "modules" / (ModuleIdText(junkId) + ".bin"), junk);
        CHECK(!store.LoadShader(junkId, s));
        fs::remove(dir / "modules" / (ModuleIdText(junkId) + ".bin"));
        fs::remove(vsFile);
        CHECK(!store.LoadShader(vsId, s));
        Spit(vsFile, good);
    }

    // the manifest under damage
    const fs::path manifest = dir / "pipelines.bin";
    const std::string clean = Slurp(manifest);
    auto openCount = [&](size_t expect) {
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        CHECK(store.LoadedRecords().size() == expect);
        return store.LoadedRecords();
    };
    // torn at every byte of the last record: the others survive and the file is repaired
    const size_t lastEntry = 4 + 8 + r3.size();
    for (size_t cut = 1; cut <= lastEntry; cut += (cut < 20 ? 1 : 37))
    {
        Spit(manifest, clean.substr(0, clean.size() - cut));
        const auto records = openCount(2);
        CHECK(records[0] == r1 && records[1] == r2);
        CHECK(Slurp(manifest) == clean.substr(0, clean.size() - lastEntry));
    }
    // damage in the middle stops there (later records cannot be trusted to be framed right)
    {
        std::string damaged = clean;
        damaged[12 + 4 + 8 + 5] ^= 0x10; // inside the first record
        Spit(manifest, damaged);
        openCount(0);
    }
    // duplicates (two processes appending the same record) are read once and removed
    {
        Spit(manifest, clean);
        std::string entry = clean.substr(12, 4 + 8 + r1.size());
        Spit(manifest, clean + entry + entry);
        const auto records = openCount(3);
        CHECK(records[0] == r1 && records[2] == r3);
        CHECK(Slurp(manifest) == clean);
    }
    // wrong magic, newer version, empty, missing: start empty
    for (const std::string &junk : { std::string("OBPIPES1") + std::string("\x02\0\0\0", 4), std::string("XXXXXXXX\x01\0\0\0", 12),
                                     std::string(), std::string("OB") })
    {
        Spit(manifest, junk);
        openCount(0);
    }
    fs::remove(manifest);
    openCount(0);
    Spit(manifest, clean);

#if !defined(_WIN32)
    // a manifest that cannot be rewritten or appended to: Open fails rather than losing records silently
    {
        std::string torn = clean.substr(0, clean.size() - 1);
        Spit(manifest, torn);
        chmod(dir.c_str(), 0555);
        chmod(manifest.c_str(), 0444);
        PipelineStore store;
        if (geteuid() != 0)
            CHECK(!store.Open(dir, destroy));
        chmod(dir.c_str(), 0755);
        chmod(manifest.c_str(), 0644);
        Spit(manifest, clean);
        // clean but read-only: no append handle, Open fails
        chmod(manifest.c_str(), 0444);
        if (geteuid() != 0)
            CHECK(!store.Open(dir, destroy));
        chmod(manifest.c_str(), 0644);
    }
    // a full disk: new records are known for this run, the file keeps whole records only
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        std::string r4 = r3;
        r4[40] ^= 1;
        {
            FileSizeLimit limit(fs::file_size(manifest) + 5);
            CHECK(store.RecordPipeline(r4));
            CHECK(!store.RecordPipeline(r4));
            CHECK(store.RecordPipeline(std::string(50000, 'R'))); // fails inside fwrite: still known this run
            // module files too (one larger than the per-file limit): the id comes back, the module is just not saved
            const std::string large = "void main() { /*" + std::string(fs::file_size(manifest) + 100, 'x') + "*/ }";
            const ModuleId id = store.RecordShader(TextShader(large.c_str()));
            CHECK(!id.Empty() && !fs::exists(dir / "modules" / (ModuleIdText(id) + ".bin")));
            CHECK(store.RecordShader(TextShader(large.c_str())) == id); // tried again later
            CHECK(CountEntries(dir / "modules") == 2);                   // and no temporary left behind
        }
        store.Close();
        openCount(3);
        Spit(manifest, clean);
    }
    // leftovers in modules/: an older format's files and a crashed write's temporary are removed, modules stay
    {
        const size_t before = CountEntries(dir / "modules");
        Spit(dir / "modules" / "0001dfddbcd58eb9a289fd2950a14003.spv", "old format");
        Spit(dir / "modules" / (ModuleIdText(vsId) + ".bin.tmp123-4"), "half written");
        Spit(dir / "modules" / "ABCDEF0123456789ABCDEF0123456789.bin", "upper case: not ours");
        fs::create_directories(dir / "modules" / "stray-folder");
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        CHECK(CountEntries(dir / "modules") == before);
        StoredShader s;
        CHECK(store.LoadShader(vsId, s));
    }
    // a modules folder that is a file
    {
        const fs::path other = root / "store-file-modules";
        fs::create_directories(other);
        Spit(other / "modules", "x");
        PipelineStore store;
        CHECK(!store.Open(other, destroy));
    }
#endif
}

static void TestPrebuild(const fs::path &root)
{
    const fs::path dir = root / "prebuild";
    std::atomic<int> destroyedCount{0};
    auto destroy = [&destroyedCount](void *) { ++destroyedCount; };
    std::vector<std::string> records;
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        for (int i = 0; i < 300; ++i)
        {
            PipelineDesc d;
            d.vertexLayout.strides[0] = (uint16_t)i;
            d.vertexLayout.attributeCount = 1;
            d.vertexLayout.attributes[0] = { 0, 0, VertexFormat::Float4, 0 };
            records.push_back(SerializePipeline(d, ModuleId{ 1, 1 }, ModuleId{ 2, 2 }));
            CHECK(store.RecordPipeline(records.back()));
        }
    }
    static int pool[300];
    // background work + render steps: misses during the prebuild claim records, and claimed records are dropped
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy) && store.LoadedRecords().size() == 300);
        std::atomic<bool> release{false};
        store.StartPrebuild([&](PipelineStore &s) {
            s.SetSummary("early"); // not handed out while the work runs
            while (!release)
                std::this_thread::yield();
            for (size_t i = 0; i < s.LoadedRecords().size(); ++i)
            {
                const std::string &record = s.LoadedRecords()[i];
                if (i % 2)
                {
                    if (!s.Claimed(record) && !s.Offer(record, &pool[i]))
                        destroy(&pool[i]);
                }
                else
                    s.QueueRenderStep([&s, &record, i, &destroy]() {
                        if (!s.Claimed(record) && !s.Offer(record, &pool[i]))
                            destroy(&pool[i]);
                    });
            }
            s.SetSummary("done");
        });
        CHECK(store.IsBusy() && store.Stats().busy);
        store.StartPrebuild([](PipelineStore &) { std::abort(); }); // only one prebuild at a time
        // claim the first 10 before the work starts
        for (int i = 0; i < 10; ++i)
            CHECK(store.Take(records[i]) == nullptr && store.Claimed(records[i]));
        std::string summary;
        while (!store.Claimed(records[0])) // wait until the work has started and set its early summary
            std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        CHECK(!store.TakeSummary(summary));
        // the race the backends guard against: the render thread claims a record after the prebuild checked
        // Claimed() and before it offers its object; the offer must be refused so the object is destroyed, not leaked
        CHECK(store.Take(records[11]) == nullptr && store.Claimed(records[11]));
        CHECK(!store.Offer(records[11], &pool[11]));
        release = true;
        // the render thread pumps steps; a zero budget still runs one step
        while (store.IsBusy())
        {
            const size_t ran = store.RunRenderSteps(0.0);
            CHECK(ran <= 1);
            if (!ran)
                std::this_thread::yield();
        }
        CHECK(store.RunRenderSteps(1.0) == 0);
        CHECK(store.TakeSummary(summary) && summary == "done" && !store.TakeSummary(summary));
        const PipelineStoreStats st = store.Stats();
        CHECK(st.held == 289 && !st.busy && destroyedCount == 0);
        // after the prebuild a miss claims nothing and clears the old claims
        CHECK(store.Take(records[0]) == nullptr && !store.Claimed(records[0]) && !store.Claimed(records[5]));
        int taken = 0;
        for (size_t i = 10; i < records.size(); ++i)
            taken += store.Take(records[i]) == &pool[i];
        CHECK(taken == 289 && store.Stats().hits == 289 && store.Stats().held == 0);
    }
    // the cap on held objects
    destroyedCount = 0;
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy, 5));
        int kept = 0;
        for (size_t i = 0; i < 20; ++i)
            kept += store.Offer(records[i], &pool[i]);
        CHECK(kept == 5 && store.Stats().held == 5);
        CHECK(store.Open(dir, destroy, 0)); // reopen: the 5 are destroyed, and a zero cap holds nothing
        CHECK(destroyedCount == 5 && !store.Offer(records[0], &pool[0]));
    }
    // closing while the prebuild runs: it stops, queued steps are dropped, held objects destroyed once
    destroyedCount = 0;
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        std::atomic<int> offered{0};
        std::atomic<bool> sawStop{false};
        store.StartPrebuild([&](PipelineStore &s) {
            for (size_t i = 0; i < s.LoadedRecords().size(); ++i)
            {
                if (s.Stopping())
                {
                    sawStop = true;
                    // offers and steps after the stop are refused
                    if (s.Offer(s.LoadedRecords()[i], &pool[i]))
                        std::abort();
                    s.QueueRenderStep([]() { std::abort(); });
                    return;
                }
                if (s.Offer(s.LoadedRecords()[i], &pool[i]))
                    ++offered;
                s.QueueRenderStep([]() {});
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        });
        while (offered < 20)
            std::this_thread::yield();
        store.Close();
        CHECK(sawStop && destroyedCount == offered && !store.IsBusy() && store.RunRenderSteps(1.0) == 0);
    }
    // the store's own destructor does the same
    destroyedCount = 0;
    {
        auto store = std::make_unique<PipelineStore>();
        CHECK(store->Open(dir, destroy));
        CHECK(store->Offer(records[0], &pool[0]));
        store.reset();
        CHECK(destroyedCount == 1);
    }
    // a step that queues another step, and steps queued without a prebuild
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        int order = 0;
        store.QueueRenderStep([&]() {
            CHECK(order++ == 0);
            store.QueueRenderStep([&]() { CHECK(order++ == 1); });
        });
        store.QueueRenderStep(nullptr); // ignored
        CHECK(store.IsBusy() && store.Stats().busy);
        // a summary waits for queued steps even without background work
        store.SetSummary("later");
        std::string early;
        CHECK(!store.TakeSummary(early));
        CHECK(store.RunRenderSteps(10.0) == 2 && order == 2 && !store.IsBusy() && !store.Stats().busy);
        CHECK(store.TakeSummary(early) && early == "later");
        // claims made while steps were pending are cleared by the first miss after them
        store.QueueRenderStep([]() {});
        CHECK(store.Take(records[1]) == nullptr && store.Claimed(records[1]));
        store.RunRenderSteps(1.0);
        CHECK(store.Take(records[2]) == nullptr && !store.Claimed(records[1]));
        store.StartPrebuild(nullptr); // ignored
        CHECK(!store.IsBusy());
        // a summary is only handed out once the work is over
        store.SetSummary("x");
        std::string s;
        CHECK(store.TakeSummary(s) && s == "x");
        store.SetSummary("");
        CHECK(!store.TakeSummary(s));
    }
    // a time budget actually bounds a slice
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        for (int i = 0; i < 100; ++i)
            store.QueueRenderStep([]() { std::this_thread::sleep_for(std::chrono::milliseconds(2)); });
        const size_t ran = store.RunRenderSteps(0.010);
        CHECK(ran >= 1 && ran <= 7);
        store.Close(); // drops the rest
    }
    // concurrent takers and offerers: every object ends up taken or destroyed exactly once
    destroyedCount = 0;
    {
        PipelineStore store;
        CHECK(store.Open(dir, destroy));
        std::atomic<int> builtByPrebuild{0};
        store.StartPrebuild([&](PipelineStore &s) {
            std::atomic<bool> stop{false};
            PipelineStore::ParallelFor(s.LoadedRecords().size(), 4, stop, [&](size_t i) {
                const std::string &record = s.LoadedRecords()[i];
                if (s.Claimed(record))
                    return;
                ++builtByPrebuild;
                if (!s.Offer(record, &pool[i]))
                    destroy(&pool[i]);
            });
        });
        int hits = 0, misses = 0;
        for (size_t i = 0; i < records.size(); i += 3)
        {
            void *p = store.Take(records[i]);
            if (p)
            {
                CHECK(p == &pool[i]);
                ++hits;
            }
            else
                ++misses;
        }
        while (store.IsBusy())
            std::this_thread::yield();
        const PipelineStoreStats st = store.Stats();
        CHECK((int)st.hits == hits && hits + misses == 100);
        CHECK((int)st.held + hits + destroyedCount == builtByPrebuild);
        store.Close();
        CHECK(destroyedCount == builtByPrebuild - hits);
    }
}

static void TestParallelFor()
{
    std::atomic<bool> stop{false};
    // every index exactly once, for several sizes and thread counts (0 means one)
    for (size_t count : { (size_t)0, (size_t)1, (size_t)2, (size_t)7, (size_t)1000 })
        for (unsigned threads : { 0u, 1u, 3u, 16u })
        {
            std::vector<std::atomic<int>> seen(count);
            PipelineStore::ParallelFor(count, threads, stop, [&](size_t i) { ++seen[i]; });
            for (auto &s : seen)
                CHECK(s == 1);
        }
    // stop ends it early (and a stop set beforehand runs nothing)
    std::atomic<int> ran{0};
    stop = true;
    PipelineStore::ParallelFor(100, 4, stop, [&](size_t) { ++ran; });
    CHECK(ran == 0);
    stop = false;
    PipelineStore::ParallelFor(100000, 4, stop, [&](size_t) {
        if (++ran == 50)
            stop = true;
    });
    CHECK(ran >= 50 && ran < 100000);
    // helpers log through the deferred queue, the calling thread does not
    stop = false;
    PipelineStore::ParallelFor(8, 8, stop, [&](size_t) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); });
    const unsigned t = PipelineStore::PrebuildThreads();
    CHECK(t >= 1 && t <= 4);
}

static std::vector<std::string> s_logged;
static void CaptureLog(int level, const char *message) { s_logged.push_back(std::to_string(level) + message); }

static void TestDeferredLog()
{
    SetLogCallback(CaptureLog);
    Log(0, "direct");
    CHECK(s_logged.size() == 1 && s_logged[0] == "0direct");
    {
        ScopedDeferredLog outer;
        Log(1, "a%d", 1);
        {
            ScopedDeferredLog inner;
            Log(2, "b");
        }
        Log(0, "c"); // still deferred: the outer scope is open
        CHECK(s_logged.size() == 1);
    }
    Log(0, "after");
    CHECK(s_logged.size() == 2 && s_logged[1] == "0after");
    FlushDeferredLogs();
    CHECK(s_logged.size() == 5 && s_logged[2] == "1a1" && s_logged[3] == "2b" && s_logged[4] == "0c");
    FlushDeferredLogs();
    CHECK(s_logged.size() == 5);
    // other threads' messages are queued; a runaway thread is capped
    std::thread worker([]() {
        ScopedDeferredLog d;
        for (int i = 0; i < 5000; ++i)
            Log(0, "w%d", i);
    });
    worker.join();
    CHECK(s_logged.size() == 5);
    FlushDeferredLogs();
    CHECK(s_logged.size() == 5 + 4096 && s_logged[5] == "0w0" && s_logged.back() == "0w4095");
    // a thread without the scope prints directly
    std::thread direct([]() { Log(0, "t"); });
    direct.join();
    CHECK(s_logged.back() == "0t");
    // long messages are cut, not overflowed
    const std::string longText(5000, 'L');
    Log(0, "%s", longText.c_str());
    CHECK(s_logged.back().size() == 1 + 2047);
    SetLogCallback(nullptr);
    s_logged.clear();
}

int main(int argc, char **argv)
{
    if (argc != 2)
    {
        std::fprintf(stderr, "usage: pipeline_store_test <empty scratch directory>\n");
        return 2;
    }
    const fs::path root = fs::path(argv[1]) / "pipeline_store";
    fs::remove_all(root);
    fs::create_directories(root);
    TestHashes();
    TestShaderRecords();
    TestPipelineRecords();
    TestPipelineValid();
    TestFiles(root);
    TestBlobPack(root);
    TestStore(root);
    TestPrebuild(root);
    TestParallelFor();
    TestDeferredLog();
    fs::remove_all(root);
    std::printf("PASS: pipeline store (%d checks)\n", s_checks);
    return 0;
}
