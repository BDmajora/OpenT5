// pipeline_store.h - the on-disk record of every shader and pipeline a backend has built, shared by all backends.
//
// <shader cache>/<backend>/ holds:
//   modules/<id>.bin   each shader as CreateShader received it (stage, language, flags, code), named by its content
//   pipelines.bin      one record per distinct pipeline (two module ids + fixed-function state), added on first use
//   *.pack             keyed driver/compiler output for one driver identity (GL program binaries)
// When a device starts, the backend rebuilds every recorded pipeline in the background and offers each result to the
// store; CreatePipeline takes a held one instead of building it. A pipeline first seen during a run is recorded and
// built at the next start, so only content nobody has used before compiles during play.
#pragma once
#include "rhi.h"

#include <atomic>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rhi
{

struct ModuleId
{
    uint64_t a = 0, b = 0;
    bool operator==(const ModuleId &o) const { return a == o.a && b == o.b; }
    bool operator!=(const ModuleId &o) const { return !(*this == o); }
    bool Empty() const { return !a && !b; }
};

struct ModuleIdHash
{
    size_t operator()(const ModuleId &m) const { return (size_t)(m.a ^ (m.b * 0x9E3779B97F4A7C15ull)); }
};

uint64_t Fnv1a64(const void *data, size_t bytes);
// Two independent 64-bit hashes of the bytes: a collision would put the wrong shader into a pipeline.
ModuleId HashContent(const void *data, size_t bytes);
std::string ModuleIdText(const ModuleId &id); // 32 hex digits

// A shader as CreateShader received it, owning its code and entry point.
struct StoredShader
{
    ShaderStage stage = ShaderStage::Vertex;
    ShaderLanguage language = ShaderLanguage::GLSL_Vulkan;
    std::string code;       // text shaders keep their terminating NUL out of the string: code.c_str() is the text
    bool text = true;       // false: binary (SPIR-V), codeSize = code.size()
    std::string entryPoint = "main";
    uint16_t samplerMask = 0, samplerCubeMask = 0, samplerVolumeMask = 0;
    uint8_t uniformBlocks = 0;
    bool usesDxsoConstants = false;
    // A ShaderDesc that points into this object (valid while it lives and is not modified).
    ShaderDesc Desc() const;
};

// The bytes that identify a shader; empty when desc cannot be stored (no code, unknown stage or language).
std::string SerializeShader(const ShaderDesc &desc);
// The id RecordShader gives desc, without recording it (empty when it cannot be stored).
ModuleId ShaderId(const ShaderDesc &desc);
bool ParseShader(const std::string &bytes, StoredShader &out);

// The bytes that identify a pipeline: the module ids and every state field. Streams no attribute reads, attributes past
// attributeCount, the shader handles and the debug name are left out.
std::string SerializePipeline(const PipelineDesc &desc, const ModuleId &vs, const ModuleId &ps);
// Rejects truncated or trailing bytes and out-of-range enums; the shader handles of out are zero.
bool ParsePipeline(const std::string &bytes, PipelineDesc &out, ModuleId &vs, ModuleId &ps);
// What every backend accepts: enums in range, vertex attributes inside the tables, a power-of-two sample count the
// device supports, colour targets that are uncompressed colour formats and a depth target that is a depth format. Checked before a
// description reaches a driver (some never check it themselves), whether the game or a damaged record asks.
bool PipelineDescValid(const PipelineDesc &desc, const DeviceCaps &caps);

bool ReadWholeFile(const std::filesystem::path &path, std::string &out);
// Written beside the target and renamed over it, so a crash never leaves half a file under the real name.
bool WriteFileAtomic(const std::filesystem::path &path, const void *data, size_t bytes);

// An append-only file of keyed blobs produced by one driver or compiler (identity). Opening it with another identity
// starts it again; a torn or damaged tail is dropped. Thread-safe.
class BlobPack
{
  public:
    ~BlobPack() { Close(); }
    // false when the file cannot be written; lookups of what was read still work.
    bool Open(const std::filesystem::path &path, const std::string &identity);
    bool Find(const ModuleId &key, std::string &out) const;
    // false when the key is already present or the blob could not be appended (it is still found this run).
    bool Add(const ModuleId &key, const void *data, size_t bytes);
    // Like Add, but a present key gets the new blob (an entry the driver rejected); the last one written wins on Open.
    bool Replace(const ModuleId &key, const void *data, size_t bytes);
    size_t Count() const;
    void Close();

  private:
    // Where a blob's checksummed frame body (key + blob) is in the file; blobs are read when asked for, so a pack of
    // GL program binaries (tens of MB) costs no memory beyond this index.
    struct Entry
    {
        uint64_t offset = 0;
        uint32_t size = 0; // key + blob
        uint64_t check = 0;
    };
    bool Append(const ModuleId &key, const void *data, size_t bytes); // m_mutex held
    mutable std::mutex m_mutex;
    std::unordered_map<ModuleId, Entry, ModuleIdHash> m_index;
    std::unordered_map<ModuleId, std::string, ModuleIdHash> m_memory; // blobs that could not be written
    FILE *m_file = nullptr; // read and append, or read only
    bool m_readOnly = false;
};

struct PipelineStoreStats
{
    uint32_t recorded = 0, held = 0, hits = 0;
    bool busy = false;
};

class PipelineStore
{
  public:
    using DestroyFn = std::function<void(void *)>;
    ~PipelineStore() { Close(); }

    // directory: this backend's folder. false when it cannot be used: the store then records nothing, holds
    // nothing, and every call below is a harmless no-op.
    bool Open(const std::filesystem::path &directory, DestroyFn destroyHeld, size_t maxHeld = 8192);
    bool IsOpen() const { return m_open; }
    const std::filesystem::path &Directory() const { return m_directory; }
    // Stops the prebuild (joining its thread), destroys held objects and closes the files.
    void Close();

    // ---- render thread ----
    // The shader's id (empty when it cannot be stored); its module file is written the first time.
    ModuleId RecordShader(const ShaderDesc &desc);
    // Adds a pipeline record (from SerializePipeline); true when it was new.
    bool RecordPipeline(const std::string &record);
    // The records pipelines.bin held when the store opened, oldest first.
    const std::vector<std::string> &LoadedRecords() const { return m_loaded; }
    // A held prebuilt object for record, or null. While the prebuild runs a miss claims the record, so the prebuild
    // drops its own copy when it finishes it.
    void *Take(const std::string &record);
    PipelineStoreStats Stats() const;

    // ---- any thread ----
    bool LoadShader(const ModuleId &id, StoredShader &out) const;
    bool Claimed(const std::string &record) const;
    // Gives a prebuilt object to the store. false when it is not wanted (claimed, already held, at the cap, or the
    // store is closing): the caller destroys it.
    bool Offer(const std::string &record, void *object);
    bool Stopping() const { return m_stop; }

    // ---- prebuild ----
    // Runs work on a background thread; IsBusy() until it returns and every queued render-thread step has run.
    void StartPrebuild(std::function<void(PipelineStore &)> work);
    bool IsBusy() const;
    // From the background work: a step that must run on the render thread (driver calls that are not free-threaded).
    void QueueRenderStep(std::function<void()> step);
    // Render thread: runs queued steps until the queue is empty or seconds have passed (at least one step runs).
    // Returns the number run.
    size_t RunRenderSteps(double seconds);
    // A line for the render thread to log once the prebuild is over (set by the background work).
    void SetSummary(std::string summary);
    bool TakeSummary(std::string &out);

    // count items on up to threads threads (the caller included); stops early when stop becomes true.
    static void ParallelFor(size_t count, unsigned threads, const std::atomic<bool> &stop, const std::function<void(size_t)> &fn);
    // The worker count for a prebuild: a quarter of the cores, 1 to 4.
    static unsigned PrebuildThreads();

  private:
    bool m_open = false;
    std::filesystem::path m_directory;
    DestroyFn m_destroy;
    size_t m_maxHeld = 0;
    FILE *m_manifest = nullptr;
    std::vector<std::string> m_loaded;
    std::unordered_set<std::string> m_known;
    std::unordered_set<ModuleId, ModuleIdHash> m_knownModules;

    mutable std::mutex m_mutex; // guards everything below
    std::unordered_map<std::string, void *> m_held;
    std::unordered_set<std::string> m_claimed;
    std::deque<std::function<void()>> m_steps;
    std::string m_summary;
    bool m_workDone = true;
    uint32_t m_hits = 0;

    std::atomic<bool> m_stop{false};
    std::thread m_thread;
};

// Messages logged on this thread are queued instead of printed until the scope ends; FlushDeferredLogs prints them
// (the engine's console is not for worker threads).
struct ScopedDeferredLog
{
    ScopedDeferredLog();
    ~ScopedDeferredLog();
    ScopedDeferredLog(const ScopedDeferredLog &) = delete;
    ScopedDeferredLog &operator=(const ScopedDeferredLog &) = delete;
};
void FlushDeferredLogs();

} // namespace rhi
