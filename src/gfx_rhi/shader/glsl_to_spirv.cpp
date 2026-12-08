// glsl_to_spirv.cpp - compiles the translator's Vulkan GLSL to SPIR-V with glslang (linked statically).
#include "glsl_to_spirv.h"

#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>
#include <glslang/build_info.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace rhi
{

static std::once_flag s_glslangInit;

namespace
{

namespace fs = std::filesystem;
constexpr uint64_t cacheSignature = 0x3156524950534843ull;
constexpr size_t maxCacheBytes = 4 * 1024 * 1024;
uint32_t SpirvVersion(SpirvTarget target) { return target == SpirvTarget::Vulkan10 ? 0x00010000 : 0x00010300; }
// Bump the revision when changing the target environment, compiler options, or cache format.
constexpr uint32_t cacheRevision = 2;
using CacheHeader = std::array<uint64_t, 5>; // signature, shader key, source bytes, SPIR-V words, SPIR-V checksum

uint64_t HashBytes(const void *data, size_t bytes)
{
    uint64_t hash = 14695981039346656037ull;
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t n = 0; n < bytes; ++n)
    {
        hash ^= p[n];
        hash *= 1099511628211ull;
    }
    return hash;
}

fs::path ShaderCachePath(const char *directory, ShaderStage stage, uint64_t sourceHash, SpirvTarget target)
{
    char name[96];
    // Stage is part of the key even when the two stages use identical source text.
    std::snprintf(name, sizeof(name), "spv%u-%05x-glslang%d.%d.%d-%u-%016llx.cache", cacheRevision, SpirvVersion(target),
                  GLSLANG_VERSION_MAJOR, GLSLANG_VERSION_MINOR, GLSLANG_VERSION_PATCH, static_cast<unsigned>(stage),
                  static_cast<unsigned long long>(sourceHash));
    const std::string_view utf8(directory);
    return fs::path(std::u8string(utf8.begin(), utf8.end())) / name;
}

bool LoadCachedShader(const fs::path &path, uint64_t key, std::string_view source, std::vector<uint32_t> &out,
                      SpirvTarget target)
{
    std::error_code error;
    const auto fileBytes = fs::file_size(path, error);
    if (error || fileBytes > maxCacheBytes || fileBytes < sizeof(CacheHeader) + source.size() + 5 * sizeof(uint32_t))
        return false;

    std::ifstream file(path, std::ios::binary);
    CacheHeader header{};
    if (!file.read(reinterpret_cast<char *>(header.data()), sizeof(header)) || header[0] != cacheSignature ||
        header[1] != key || header[2] != source.size() || header[3] > maxCacheBytes / sizeof(uint32_t) ||
        header[3] < 5 || fileBytes != sizeof(header) + header[2] + header[3] * sizeof(uint32_t))
        return false;

    // Check the exact source so a hash collision cannot change the shader that gets loaded.
    std::string savedSource(source.size(), '\0');
    if (!file.read(savedSource.data(), savedSource.size()) || savedSource != source)
        return false;
    std::vector<uint32_t> words(static_cast<size_t>(header[3]));
    const size_t bytes = words.size() * sizeof(uint32_t);
    if (!file.read(reinterpret_cast<char *>(words.data()), bytes) || file.peek() != std::char_traits<char>::eof() ||
        words[0] != 0x07230203 || words[1] != SpirvVersion(target) || header[4] != HashBytes(words.data(), bytes))
        return false;

    // The checks above prove these are the words saved for this source. Running the SPIR-V validator over them as
    // well cost more than everything else in a cached load together (4.6 s for the 3000 shaders of one map).
    out = std::move(words);
    return true;
}

void SaveCachedShader(const fs::path &path, uint64_t key, std::string_view source, const std::vector<uint32_t> &words)
{
    const size_t bytes = words.size() * sizeof(uint32_t);
    if (bytes > maxCacheBytes - sizeof(CacheHeader) - source.size())
        return;

    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    if (error)
        return;

    // An exclusively created directory keeps simultaneous writers from sharing a temporary file.
    static std::atomic<uint64_t> sequence;
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto staging = path.parent_path() / (".shader-" + std::to_string(ticks) + "-" + std::to_string(sequence++));
    if (!fs::create_directory(staging, error))
        return;

    const auto temp = staging / "shader";
    const CacheHeader header{cacheSignature, key, source.size(), words.size(), HashBytes(words.data(), bytes)};
    std::ofstream file(temp, std::ios::binary);
    file.write(reinterpret_cast<const char *>(header.data()), sizeof(header));
    file.write(source.data(), source.size());
    file.write(reinterpret_cast<const char *>(words.data()), bytes);
    file.close();
    if (file)
        fs::rename(temp, path, error);
    fs::remove(temp, error);
    fs::remove(staging, error);
}

bool CompileShader(ShaderStage stage, const char *source, const char *debugName, std::vector<uint32_t> &out, SpirvTarget target)
{
    std::call_once(s_glslangInit, [] { glslang_initialize_process(); });

    glslang_input_t input = {};
    input.language = GLSLANG_SOURCE_GLSL;
    input.stage = stage == ShaderStage::Vertex ? GLSLANG_STAGE_VERTEX : GLSLANG_STAGE_FRAGMENT;
    input.client = GLSLANG_CLIENT_VULKAN;
    input.client_version = target == SpirvTarget::Vulkan10 ? GLSLANG_TARGET_VULKAN_1_0 : GLSLANG_TARGET_VULKAN_1_1;
    input.target_language = GLSLANG_TARGET_SPV;
    input.target_language_version = target == SpirvTarget::Vulkan10 ? GLSLANG_TARGET_SPV_1_0 : GLSLANG_TARGET_SPV_1_3;
    input.code = source;
    input.default_version = 450;
    input.default_profile = GLSLANG_NO_PROFILE;
    input.force_default_version_and_profile = false;
    input.forward_compatible = false;
    input.messages = GLSLANG_MSG_DEFAULT_BIT;
    input.resource = glslang_default_resource();

    glslang_shader_t *shader = glslang_shader_create(&input);
    if (!shader)
        return false;
    bool ok = false;
    if (!glslang_shader_preprocess(shader, &input) || !glslang_shader_parse(shader, &input))
    {
        Log(2, "GLSL compile failed (%s):\n%s\n%s", debugName ? debugName : "?", glslang_shader_get_info_log(shader),
            glslang_shader_get_info_debug_log(shader));
    }
    else
    {
        glslang_program_t *program = glslang_program_create();
        glslang_program_add_shader(program, shader);
        if (!glslang_program_link(program, GLSLANG_MSG_SPV_RULES_BIT | GLSLANG_MSG_VULKAN_RULES_BIT))
        {
            Log(2, "GLSL link failed (%s):\n%s", debugName ? debugName : "?", glslang_program_get_info_log(program));
        }
        else
        {
            glslang_program_SPIRV_generate(program, input.stage);
            const size_t words = glslang_program_SPIRV_get_size(program);
            if (words > 0)
            {
                out.resize(words);
                glslang_program_SPIRV_get(program, out.data());
            }
            if (const char *msg = glslang_program_SPIRV_get_messages(program))
                if (*msg)
                    Log(1, "SPIR-V (%s): %s", debugName ? debugName : "?", msg);
            ok = words > 0;
        }
        glslang_program_delete(program);
    }
    glslang_shader_delete(shader);
    return ok;
}

} // namespace

bool CompileGLSLToSPIRV(ShaderStage stage, const char *source, const char *debugName, std::vector<uint32_t> *out,
                       const char *cacheDirectory, SpirvTarget target)
{
    if (!out)
        return false;
    out->clear();
    if (!source || !*source || (stage != ShaderStage::Vertex && stage != ShaderStage::Pixel))
        return false;

    if (!cacheDirectory || !*cacheDirectory)
        return CompileShader(stage, source, debugName, *out, target);
    const std::string_view text(source);
    if (text.size() > maxCacheBytes - sizeof(CacheHeader))
        return CompileShader(stage, source, debugName, *out, target);

    const std::array<uint32_t, 6> compiler{cacheRevision, SpirvVersion(target), GLSLANG_VERSION_MAJOR, GLSLANG_VERSION_MINOR,
                                           GLSLANG_VERSION_PATCH, static_cast<uint32_t>(stage)};
    const uint64_t key = HashBytes(text.data(), text.size()) ^ HashBytes(compiler.data(), sizeof(compiler));
    const auto path = ShaderCachePath(cacheDirectory, stage, key, target);
    if (LoadCachedShader(path, key, text, *out, target))
        return true;
    if (!CompileShader(stage, source, debugName, *out, target))
        return false;
    SaveCachedShader(path, key, text, *out);
    return true;
}

} // namespace rhi
