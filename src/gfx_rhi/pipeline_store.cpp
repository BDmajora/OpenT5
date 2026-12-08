// pipeline_store.cpp - see pipeline_store.h.
#include "pipeline_store.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace rhi
{
namespace fs = std::filesystem;

uint64_t Fnv1a64(const void *data, size_t bytes)
{
    uint64_t hash = 14695981039346656037ull;
    for (size_t n = 0; n < bytes; ++n)
    {
        hash ^= static_cast<const uint8_t *>(data)[n];
        hash *= 1099511628211ull;
    }
    return hash;
}

ModuleId HashContent(const void *data, size_t bytes)
{
    ModuleId id;
    id.a = Fnv1a64(data, bytes);
    uint64_t h = 0x243F6A8885A308D3ull ^ bytes;
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < bytes; ++i)
    {
        h = (h ^ p[i]) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 33;
    }
    id.b = h;
    return id;
}

std::string ModuleIdText(const ModuleId &id)
{
    char text[33];
    snprintf(text, sizeof(text), "%016llx%016llx", (unsigned long long)id.a, (unsigned long long)id.b);
    return text;
}

// ---- shaders ------------------------------------------------------------------------------------------------------
namespace
{
constexpr uint8_t kShaderVersion = 2; // 2: ShaderLanguage lost the HLSL values (Direct3D removed)
constexpr uint32_t kMaxShaderBytes = 16u << 20;

template <class T> void Put(std::string &out, const T &v)
{
    static_assert(std::is_trivially_copyable_v<T>);
    out.append(reinterpret_cast<const char *>(&v), sizeof(T));
}

struct Reader
{
    const std::string &bytes;
    size_t pos = 0;
    bool ok = true;
    template <class T> void Get(T &v)
    {
        if (!ok || bytes.size() - pos < sizeof(T))
        {
            ok = false;
            return;
        }
        memcpy(&v, bytes.data() + pos, sizeof(T));
        pos += sizeof(T);
    }
    void GetBytes(std::string &out, size_t size)
    {
        if (!ok || bytes.size() - pos < size)
        {
            ok = false;
            return;
        }
        out.assign(bytes.data() + pos, size);
        pos += size;
    }
    bool Done() const { return ok && pos == bytes.size(); }
};
} // namespace

ShaderDesc StoredShader::Desc() const
{
    ShaderDesc d;
    d.stage = stage;
    d.language = language;
    d.code = code.c_str();
    d.codeSize = code.size();
    d.entryPoint = entryPoint.empty() ? nullptr : entryPoint.c_str();
    d.debugName = nullptr;
    d.samplerMask = samplerMask;
    d.uniformBlocks = uniformBlocks;
    d.samplerCubeMask = samplerCubeMask;
    d.samplerVolumeMask = samplerVolumeMask;
    d.usesDxsoConstants = usesDxsoConstants;
    return d;
}

std::string SerializeShader(const ShaderDesc &desc)
{
    if (!desc.code || desc.stage > ShaderStage::Pixel || desc.language > ShaderLanguage::MSL_SDLGPU)
        return {};
    const bool text = desc.language != ShaderLanguage::SPIRV;
    const size_t size = text ? strnlen(static_cast<const char *>(desc.code), kMaxShaderBytes + 1) : desc.codeSize;
    if (!size || size > kMaxShaderBytes || (!text && size % 4))
        return {};
    const size_t entry = desc.entryPoint ? strlen(desc.entryPoint) : 0;
    if (entry > 255 || (desc.entryPoint && !entry))
        return {};
    std::string out;
    out.reserve(32 + entry + size);
    Put(out, kShaderVersion);
    Put(out, static_cast<uint8_t>(desc.stage));
    Put(out, static_cast<uint8_t>(desc.language));
    Put(out, static_cast<uint8_t>(entry));
    out.append(desc.entryPoint ? desc.entryPoint : "", entry);
    Put(out, desc.samplerMask);
    Put(out, desc.samplerCubeMask);
    Put(out, desc.samplerVolumeMask);
    Put(out, desc.uniformBlocks);
    Put(out, static_cast<uint8_t>(desc.usesDxsoConstants ? 1 : 0));
    Put(out, static_cast<uint32_t>(size));
    out.append(static_cast<const char *>(desc.code), size);
    return out;
}

ModuleId ShaderId(const ShaderDesc &desc)
{
    const std::string bytes = SerializeShader(desc);
    return bytes.empty() ? ModuleId{} : HashContent(bytes.data(), bytes.size());
}

bool ParseShader(const std::string &bytes, StoredShader &out)
{
    Reader r{bytes};
    uint8_t version = 0, stage = 0, language = 0, entry = 0, uniformBlocks = 0, dxso = 0;
    uint16_t samplers = 0, cube = 0, volume = 0;
    uint32_t size = 0;
    StoredShader s;
    r.Get(version);
    r.Get(stage);
    r.Get(language);
    r.Get(entry);
    r.GetBytes(s.entryPoint, entry);
    r.Get(samplers);
    r.Get(cube);
    r.Get(volume);
    r.Get(uniformBlocks);
    r.Get(dxso);
    r.Get(size);
    if (!r.ok || version != kShaderVersion || stage > (uint8_t)ShaderStage::Pixel ||
        language > (uint8_t)ShaderLanguage::MSL_SDLGPU || dxso > 1 || !size || size > kMaxShaderBytes)
        return false;
    r.GetBytes(s.code, size);
    if (!r.Done() || s.entryPoint.find('\0') != std::string::npos)
        return false;
    s.stage = static_cast<ShaderStage>(stage);
    s.language = static_cast<ShaderLanguage>(language);
    s.text = s.language != ShaderLanguage::SPIRV;
    if (s.text ? s.code.find('\0') != std::string::npos : size % 4 != 0)
        return false;
    s.samplerMask = samplers;
    s.samplerCubeMask = cube;
    s.samplerVolumeMask = volume;
    s.uniformBlocks = uniformBlocks;
    s.usesDxsoConstants = dxso != 0;
    out = std::move(s);
    return true;
}

// ---- pipelines ----------------------------------------------------------------------------------------------------
// Every PipelineDesc field a backend uses, in record order. The same walk writes and reads.
template <class F> static void VisitPipelineState(PipelineDesc &d, F &&f)
{
    VertexLayout &vl = d.vertexLayout;
    f(vl.attributeCount);
    for (uint32_t i = 0; i < std::min<uint32_t>(vl.attributeCount, RHI_MAX_VERTEX_ATTRIBUTES); ++i)
    {
        VertexAttribute &a = vl.attributes[i];
        f(a.location);
        f(a.stream);
        f(a.format);
        f(a.offset);
    }
    for (auto &stride : vl.strides)
        f(stride);
    for (auto &instanced : vl.instanced)
        f(instanced);
    f(d.topology);
    for (BlendState &b : d.blend)
    {
        f(b.enable);
        f(b.srcColor);
        f(b.dstColor);
        f(b.colorOp);
        f(b.srcAlpha);
        f(b.dstAlpha);
        f(b.alphaOp);
        f(b.writeMask);
    }
    DepthStencilState &z = d.depthStencil;
    f(z.depthTest);
    f(z.depthWrite);
    f(z.depthFunc);
    f(z.stencilTest);
    for (StencilFaceState *face : { &z.front, &z.back })
    {
        f(face->fail);
        f(face->depthFail);
        f(face->pass);
        f(face->func);
    }
    f(z.stencilReadMask);
    f(z.stencilWriteMask);
    f(d.raster.cull);
    f(d.raster.fill);
    f(d.raster.scissor);
    f(d.raster.depthBias);
    f(d.raster.slopeScaledBias);
    for (auto &format : d.colorFormats)
        f(format);
    f(d.depthFormat);
    f(d.sampleCount);
}

std::string SerializePipeline(const PipelineDesc &desc, const ModuleId &vs, const ModuleId &ps)
{
    PipelineDesc d = desc;
    // streams no attribute reads keep whatever was bound last: leave them out of the key
    bool used[RHI_MAX_VERTEX_STREAMS] = {};
    for (uint32_t i = 0; i < std::min<uint32_t>(d.vertexLayout.attributeCount, RHI_MAX_VERTEX_ATTRIBUTES); ++i)
        if (d.vertexLayout.attributes[i].stream < RHI_MAX_VERTEX_STREAMS)
            used[d.vertexLayout.attributes[i].stream] = true;
    for (uint32_t s = 0; s < RHI_MAX_VERTEX_STREAMS; ++s)
        if (!used[s])
            d.vertexLayout.strides[s] = 0, d.vertexLayout.instanced[s] = 0;
    std::string out;
    out.reserve(256);
    auto put = [&out](auto &v) {
        using T = std::remove_reference_t<decltype(v)>;
        if constexpr (std::is_same_v<T, bool>)
            out.push_back(v ? 1 : 0);
        else
            Put(out, v);
    };
    Put(out, vs.a);
    Put(out, vs.b);
    Put(out, ps.a);
    Put(out, ps.b);
    VisitPipelineState(d, put);
    return out;
}

// Every enum and table index of d in range (sample count aside).
static bool StateInRange(const PipelineDesc &d)
{
    if (d.vertexLayout.attributeCount > RHI_MAX_VERTEX_ATTRIBUTES || d.topology > PrimitiveTopology::TriangleFan ||
        d.depthFormat >= Format::Count || d.raster.cull > CullMode::Back || d.raster.fill > FillMode::Wireframe ||
        d.depthStencil.depthFunc > CompareFunc::Always || !d.sampleCount)
        return false;
    for (uint32_t i = 0; i < d.vertexLayout.attributeCount; ++i)
    {
        const VertexAttribute &a = d.vertexLayout.attributes[i];
        if (a.stream >= RHI_MAX_VERTEX_STREAMS || a.location >= RHI_MAX_VERTEX_ATTRIBUTES || a.format > VertexFormat::Half4)
            return false;
    }
    for (uint32_t i = 0; i < RHI_MAX_VERTEX_STREAMS; ++i)
        if (d.vertexLayout.instanced[i] > 1)
            return false;
    for (const BlendState &b : d.blend)
        if (b.srcColor > BlendFactor::InvBlendFactor || b.dstColor > BlendFactor::InvBlendFactor || b.colorOp > BlendOp::Max ||
            b.srcAlpha > BlendFactor::InvBlendFactor || b.dstAlpha > BlendFactor::InvBlendFactor || b.alphaOp > BlendOp::Max ||
            b.writeMask > 0xF)
            return false;
    for (const StencilFaceState *f : { &d.depthStencil.front, &d.depthStencil.back })
        if (f->fail > StencilOp::Decr || f->depthFail > StencilOp::Decr || f->pass > StencilOp::Decr || f->func > CompareFunc::Always)
            return false;
    for (Format f : d.colorFormats)
        if (f >= Format::Count)
            return false;
    return true;
}

bool PipelineDescValid(const PipelineDesc &d, const DeviceCaps &caps)
{
    if (!StateInRange(d) || (d.sampleCount & (d.sampleCount - 1)) || d.sampleCount > std::max(caps.maxSampleCount, 1u))
        return false;
    for (Format f : d.colorFormats)
        if (f != Format::Unknown && (GetFormatInfo(f).depth || GetFormatInfo(f).compressed)) // never a render target
            return false;
    return d.depthFormat == Format::Unknown || GetFormatInfo(d.depthFormat).depth;
}

bool ParsePipeline(const std::string &bytes, PipelineDesc &out, ModuleId &vs, ModuleId &ps)
{
    Reader r{bytes};
    PipelineDesc d;
    bool boolsOk = true;
    auto get = [&](auto &v) {
        using T = std::remove_reference_t<decltype(v)>;
        if constexpr (std::is_same_v<T, bool>)
        {
            uint8_t b = 0;
            r.Get(b);
            boolsOk &= b <= 1;
            v = b != 0;
        }
        else
            r.Get(v);
    };
    ModuleId v, p;
    r.Get(v.a);
    r.Get(v.b);
    r.Get(p.a);
    r.Get(p.b);
    VisitPipelineState(d, get);
    if (!r.Done() || !boolsOk || !StateInRange(d) || (d.sampleCount & (d.sampleCount - 1)) || d.sampleCount > 64)
        return false;
    // only the form SerializePipeline writes: a damaged byte in a field the key drops (an unused stream's stride)
    // would otherwise build a pipeline under a record nothing asks for
    if (SerializePipeline(d, v, p) != bytes)
        return false;
    out = d;
    vs = v;
    ps = p;
    return true;
}

// ---- files --------------------------------------------------------------------------------------------------------
bool ReadWholeFile(const fs::path &path, std::string &out)
{
    out.clear();
    FILE *f = fopen(path.string().c_str(), "rb");
    if (!f)
        return false;
    char chunk[65536];
    size_t n;
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0)
        out.append(chunk, n);
    const bool ok = !ferror(f);
    fclose(f);
    if (!ok)
        out.clear();
    return ok;
}

bool WriteFileAtomic(const fs::path &path, const void *data, size_t bytes)
{
    static std::atomic<uint64_t> sequence{0};
    fs::path tmp = path;
    tmp += ".tmp" + std::to_string((unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
           std::to_string((unsigned long long)sequence++);
    FILE *f = fopen(tmp.string().c_str(), "wb");
    if (!f)
        return false;
    const bool written = !bytes || fwrite(data, 1, bytes, f) == bytes;
    std::error_code ec;
    if (fclose(f) != 0 || !written)
    {
        fs::remove(tmp, ec);
        return false;
    }
    fs::rename(tmp, path, ec);
    if (ec)
    {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        return false;
    }
    return true;
}

// ---- blob packs ---------------------------------------------------------------------------------------------------
namespace
{
const char kPackMagic[8] = { 'O', 'B', 'B', 'L', 'O', 'B', 'P', 'K' };
constexpr uint32_t kPackVersion = 1;
const char kManifestMagic[8] = { 'O', 'B', 'P', 'I', 'P', 'E', 'S', '1' };
constexpr uint32_t kManifestVersion = 1;

void AppendEntry(std::string &out, const void *data, size_t size)
{
    Put(out, static_cast<uint32_t>(size));
    Put(out, Fnv1a64(data, size));
    out.append(static_cast<const char *>(data), size);
}

// One { u32 size, u64 FNV-1a, bytes } entry at pos; false at the end or on a torn or damaged entry.
bool NextEntry(const std::string &file, size_t &pos, std::string &out)
{
    uint32_t size;
    uint64_t check;
    if (file.size() - pos < sizeof(size) + sizeof(check))
        return false;
    memcpy(&size, file.data() + pos, sizeof(size));
    memcpy(&check, file.data() + pos + sizeof(size), sizeof(check));
    const size_t start = pos + sizeof(size) + sizeof(check);
    if (size > file.size() - start || Fnv1a64(file.data() + start, size) != check)
        return false;
    out.assign(file.data() + start, size);
    pos = start + size;
    return true;
}
} // namespace

bool BlobPack::Open(const fs::path &path, const std::string &identity)
{
    Close();
    std::lock_guard<std::mutex> lock(m_mutex);
    std::string header(kPackMagic, sizeof(kPackMagic));
    Put(header, kPackVersion);
    AppendEntry(header, identity.data(), identity.size());

    std::string file;
    bool rewrite = !ReadWholeFile(path, file) || file.size() < header.size() || file.compare(0, header.size(), header) != 0;
    std::string clean = header;
    std::unordered_map<ModuleId, std::pair<size_t, size_t>, ModuleIdHash> latest; // key -> body offset, size in file
    std::vector<ModuleId> order;
    size_t entries = 0;
    if (!rewrite)
    {
        size_t pos = header.size();
        std::string body;
        for (size_t start = pos; NextEntry(file, pos, body); start = pos)
        {
            ModuleId key;
            if (body.size() < sizeof(key.a) + sizeof(key.b))
            {
                pos = start;
                break;
            }
            memcpy(&key.a, body.data(), sizeof(key.a));
            memcpy(&key.b, body.data() + sizeof(key.a), sizeof(key.b));
            ++entries;
            // a later entry for the same key replaced the earlier one (Replace)
            if (latest.insert_or_assign(key, std::make_pair(start + sizeof(uint32_t) + sizeof(uint64_t), body.size())).second)
                order.push_back(key);
        }
        rewrite = pos != file.size() || entries != order.size();
    }
    const std::string *source = &file;
    if (rewrite)
    {
        // one entry per key, in first-seen order, each with its latest blob
        for (const ModuleId &key : order)
        {
            const auto &[offset, size] = latest[key];
            const size_t frame = clean.size();
            AppendEntry(clean, file.data() + offset, size);
            latest[key] = { frame + sizeof(uint32_t) + sizeof(uint64_t), size };
        }
        if (!WriteFileAtomic(path, clean.data(), clean.size()))
            return false;
        source = &clean;
    }
    for (const ModuleId &key : order)
    {
        const auto &[offset, size] = latest[key];
        m_index[key] = Entry{ offset, (uint32_t)size, Fnv1a64(source->data() + offset, size) };
    }
    m_file = fopen(path.string().c_str(), "a+b");
    if (m_file)
        return true;
    // read-only (another user's cache, a read-only medium): what is there can still be used, nothing is added to it
    m_file = fopen(path.string().c_str(), "rb");
    m_readOnly = m_file != nullptr;
    if (!m_file)
        m_index.clear(); // nothing to read from: it is as if the pack were empty
    return false;
}

bool BlobPack::Find(const ModuleId &key, std::string &out) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (const auto memory = m_memory.find(key); memory != m_memory.end())
    {
        out = memory->second;
        return true;
    }
    const auto found = m_index.find(key);
    if (found == m_index.end() || !m_file)
        return false;
    const Entry &e = found->second;
    std::string body(e.size, '\0');
    // the file may have been changed by another process since it was read: the checksum says whether it still holds
    // this blob
    if (fseek(m_file, (long)e.offset, SEEK_SET) != 0 || fread(&body[0], 1, e.size, m_file) != e.size ||
        Fnv1a64(body.data(), body.size()) != e.check)
        return false;
    out.assign(body, sizeof(key.a) + sizeof(key.b), std::string::npos);
    return true;
}

bool BlobPack::Add(const ModuleId &key, const void *data, size_t bytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_index.count(key) || m_memory.count(key))
        return false;
    return Append(key, data, bytes);
}

bool BlobPack::Replace(const ModuleId &key, const void *data, size_t bytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return Append(key, data, bytes);
}

bool BlobPack::Append(const ModuleId &key, const void *data, size_t bytes)
{
    std::string body;
    Put(body, key.a);
    Put(body, key.b);
    body.append(static_cast<const char *>(data), bytes);
    std::string framed;
    AppendEntry(framed, body.data(), body.size());
    long end = -1;
    if (m_file && !m_readOnly && fseek(m_file, 0, SEEK_END) == 0)
        end = ftell(m_file);
    if (end >= 0 && fwrite(framed.data(), 1, framed.size(), m_file) == framed.size() && fflush(m_file) == 0)
    {
        m_memory.erase(key);
        m_index[key] = Entry{ (uint64_t)end + sizeof(uint32_t) + sizeof(uint64_t), (uint32_t)body.size(), Fnv1a64(body.data(), body.size()) };
        return true;
    }
    // not written (no file, or a full disk): found from memory for the rest of the run
    m_index.erase(key);
    m_memory[key].assign(static_cast<const char *>(data), bytes);
    return false;
}

size_t BlobPack::Count() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_index.size() + m_memory.size();
}

void BlobPack::Close()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_file)
        fclose(m_file);
    m_file = nullptr;
    m_readOnly = false;
    m_index.clear();
    m_memory.clear();
}

// ---- store --------------------------------------------------------------------------------------------------------
bool PipelineStore::Open(const fs::path &directory, DestroyFn destroyHeld, size_t maxHeld)
{
    Close();
    if (directory.empty())
        return false;
    std::error_code ec; // also set when "modules" (or a parent) exists as a file
    fs::create_directories(directory / "modules", ec);
    if (ec)
        return false;

    const fs::path manifestPath = directory / "pipelines.bin";
    std::string header(kManifestMagic, sizeof(kManifestMagic));
    Put(header, kManifestVersion);
    std::string file;
    std::vector<std::string> records;
    std::unordered_set<std::string> known;
    bool rewrite = !ReadWholeFile(manifestPath, file) || file.size() < header.size() || file.compare(0, header.size(), header) != 0;
    std::string clean = header;
    if (!rewrite)
    {
        size_t pos = header.size();
        std::string record;
        while (NextEntry(file, pos, record))
            if (known.insert(record).second)
            {
                AppendEntry(clean, record.data(), record.size());
                records.push_back(std::move(record));
            }
        rewrite = pos != file.size() || clean.size() != file.size(); // torn tail or duplicates
    }
    if (rewrite && !WriteFileAtomic(manifestPath, clean.data(), clean.size()))
        return false;
    FILE *manifest = fopen(manifestPath.string().c_str(), "ab");
    if (!manifest)
        return false;
    // modules/ holds only <32 hex digits>.bin: files of an older format (*.spv) and temporaries of a write that never
    // finished (a crash) would otherwise stay forever
    for (fs::directory_iterator it(directory / "modules", ec), end; !ec && it != end; it.increment(ec))
    {
        const std::string name = it->path().filename().string();
        const bool module = name.size() == 36 && name.compare(32, 4, ".bin") == 0 &&
                            name.find_first_not_of("0123456789abcdef") == 32;
        if (!module)
        {
            std::error_code ignored;
            fs::remove_all(it->path(), ignored);
        }
    }

    m_directory = directory;
    m_destroy = std::move(destroyHeld);
    m_maxHeld = maxHeld;
    m_manifest = manifest;
    m_loaded = std::move(records);
    m_known = std::move(known);
    m_stop = false;
    m_open = true;
    return true;
}

void PipelineStore::Close()
{
    m_stop = true;
    if (m_thread.joinable())
        m_thread.join();
    std::unordered_map<std::string, void *> held;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        held.swap(m_held);
        m_steps.clear();
        m_claimed.clear();
        m_summary.clear();
        m_workDone = true;
        m_hits = 0;
    }
    if (m_destroy)
        for (auto &entry : held)
            m_destroy(entry.second);
    if (m_manifest)
        fclose(m_manifest);
    m_manifest = nullptr;
    m_open = false;
    m_directory.clear();
    m_destroy = nullptr;
    m_loaded.clear();
    m_known.clear();
    m_knownModules.clear();
}

ModuleId PipelineStore::RecordShader(const ShaderDesc &desc)
{
    const std::string bytes = SerializeShader(desc);
    if (bytes.empty())
        return {};
    const ModuleId id = HashContent(bytes.data(), bytes.size());
    if (!m_open || m_knownModules.count(id))
        return id;
    const fs::path path = m_directory / "modules" / (ModuleIdText(id) + ".bin");
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if ((!ec && size == bytes.size()) || WriteFileAtomic(path, bytes.data(), bytes.size()))
        m_knownModules.insert(id);
    return id;
}

bool PipelineStore::RecordPipeline(const std::string &record)
{
    if (!m_open || record.empty() || !m_known.insert(record).second)
        return false;
    std::string entry;
    AppendEntry(entry, record.data(), record.size());
    // a failed write leaves it known for this run only; the next start simply does not prebuild it
    if (fwrite(entry.data(), 1, entry.size(), m_manifest) == entry.size())
        fflush(m_manifest);
    return true;
}

bool PipelineStore::LoadShader(const ModuleId &id, StoredShader &out) const
{
    if (!m_open || id.Empty())
        return false;
    std::string bytes;
    return ReadWholeFile(m_directory / "modules" / (ModuleIdText(id) + ".bin"), bytes) &&
           HashContent(bytes.data(), bytes.size()) == id && ParseShader(bytes, out);
}

void *PipelineStore::Take(const std::string &record)
{
    if (!m_open)
        return nullptr;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (const auto found = m_held.find(record); found != m_held.end())
    {
        void *object = found->second;
        m_held.erase(found);
        ++m_hits;
        return object;
    }
    if (!m_workDone || !m_steps.empty())
        m_claimed.insert(record);
    else
        m_claimed.clear();
    return nullptr;
}

bool PipelineStore::Claimed(const std::string &record) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_claimed.count(record) != 0;
}

bool PipelineStore::Offer(const std::string &record, void *object)
{
    if (!object)
        return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_open || m_stop || m_claimed.count(record) || m_held.count(record) || m_held.size() >= m_maxHeld)
        return false;
    m_held.emplace(record, object);
    return true;
}

PipelineStoreStats PipelineStore::Stats() const
{
    PipelineStoreStats s;
    s.recorded = (uint32_t)m_known.size();
    std::lock_guard<std::mutex> lock(m_mutex);
    s.held = (uint32_t)m_held.size();
    s.hits = m_hits;
    s.busy = !m_workDone || !m_steps.empty();
    return s;
}

void PipelineStore::StartPrebuild(std::function<void(PipelineStore &)> work)
{
    if (!m_open || m_thread.joinable() || !work)
        return;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_workDone = false;
    }
    m_thread = std::thread([this, work = std::move(work)]() {
        {
            ScopedDeferredLog deferred;
            work(*this);
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        m_workDone = true;
    });
}

bool PipelineStore::IsBusy() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    return !m_workDone || !m_steps.empty();
}

void PipelineStore::QueueRenderStep(std::function<void()> step)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_stop && step)
        m_steps.push_back(std::move(step));
}

size_t PipelineStore::RunRenderSteps(double seconds)
{
    const auto start = std::chrono::steady_clock::now();
    size_t run = 0;
    for (;;)
    {
        std::function<void()> step;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_steps.empty()) // Close empties it: nothing runs after a stop
                break;
            step = std::move(m_steps.front());
            m_steps.pop_front();
        }
        step();
        ++run;
        if (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() >= seconds)
            break;
    }
    return run;
}

void PipelineStore::SetSummary(std::string summary)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    m_summary = std::move(summary);
}

bool PipelineStore::TakeSummary(std::string &out)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_summary.empty() || !m_workDone || !m_steps.empty())
        return false;
    out = std::move(m_summary);
    m_summary.clear();
    return true;
}

void PipelineStore::ParallelFor(size_t count, unsigned threads, const std::atomic<bool> &stop, const std::function<void(size_t)> &fn)
{
    std::atomic<size_t> next{0};
    auto work = [&]() {
        for (size_t i; !stop && (i = next++) < count;)
            fn(i);
    };
    std::vector<std::thread> helpers;
    for (unsigned t = 1; t < std::min<size_t>(std::max(threads, 1u), std::max<size_t>(count, 1)); ++t)
        helpers.emplace_back([&work]() {
            ScopedDeferredLog deferred;
            work();
        });
    work();
    for (std::thread &helper : helpers)
        helper.join();
}

unsigned PipelineStore::PrebuildThreads()
{
    return std::clamp(std::max(1u, std::thread::hardware_concurrency()) / 4, 1u, 4u);
}

} // namespace rhi
