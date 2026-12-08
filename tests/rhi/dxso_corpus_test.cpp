// dxso_corpus_test.cpp - translates every shader in a directory of D3D9 bytecode (tools/zone/extract_shaders.py) to
// each language and validates the result: Vulkan GLSL and GL 3.3 GLSL with glslang's GLSL front end. MSL has no
// validator on this host and is only translated. Every shader is translated twice: as it is, and
// with every 2D sampler read as a depth comparison (a bound shadow map).
//   dxso_corpus_test <dir> [--dump name] [--max N]
#include <gfx_rhi/shader/dxso.h>

#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>

#include <algorithm>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

using namespace rhi;

static bool Validate(const std::string &src, ShaderStage stage, glslang_source_t lang, glslang_client_t client, int version, std::string *log)
{
    glslang_input_t in = {};
    in.language = lang;
    in.stage = stage == ShaderStage::Vertex ? GLSLANG_STAGE_VERTEX : GLSLANG_STAGE_FRAGMENT;
    in.client = client;
    in.client_version = client == GLSLANG_CLIENT_VULKAN ? GLSLANG_TARGET_VULKAN_1_1 : (glslang_target_client_version_t)0;
    // plain GLSL for OpenGL (no SPIR-V rules: GL 3.3 binds blocks and samplers by name)
    in.target_language = client == GLSLANG_CLIENT_VULKAN ? GLSLANG_TARGET_SPV : GLSLANG_TARGET_NONE;
    in.target_language_version = client == GLSLANG_CLIENT_VULKAN ? GLSLANG_TARGET_SPV_1_3 : (glslang_target_language_version_t)0;
    in.code = src.c_str();
    in.default_version = version;
    in.default_profile = GLSLANG_NO_PROFILE;
    in.messages = (glslang_messages_t)(GLSLANG_MSG_DEFAULT_BIT | (lang == GLSLANG_SOURCE_HLSL ? GLSLANG_MSG_READ_HLSL_BIT : 0));
    in.resource = glslang_default_resource();
    glslang_shader_t *sh = glslang_shader_create(&in);
    if (lang == GLSLANG_SOURCE_HLSL)
        glslang_shader_set_entry_point(sh, "main");
    bool ok = glslang_shader_preprocess(sh, &in) && glslang_shader_parse(sh, &in);
    if (!ok)
        *log = glslang_shader_get_info_log(sh);
    glslang_shader_delete(sh);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        printf("usage: %s <dir> [--dump name] [--max N]\n", argv[0]);
        return 2;
    }
    const char *dump = nullptr;
    int maxN = 1 << 30;
    for (int i = 2; i < argc; ++i)
    {
        if (!strcmp(argv[i], "--dump") && i + 1 < argc)
            dump = argv[++i];
        else if (!strcmp(argv[i], "--max") && i + 1 < argc)
            maxN = atoi(argv[++i]);
    }
    glslang_initialize_process();
    DIR *d = opendir(argv[1]);
    if (!d)
        return 2;
    std::vector<std::string> files;
    while (dirent *e = readdir(d))
        if (strstr(e->d_name, ".bin"))
            files.push_back(e->d_name);
    closedir(d);
    std::sort(files.begin(), files.end());
    struct Lang { ShaderLanguage l; const char *name; } langs[] = {
        { ShaderLanguage::GLSL_Vulkan, "glsl-vk" }, { ShaderLanguage::GLSL_GL330, "glsl-gl" }, { ShaderLanguage::MSL, "msl" } };
    std::map<std::string, int> fails, translateErrors;
    int n = 0, shown = 0;
    for (const std::string &f : files)
    {
        if (n >= maxN)
            break;
        std::string path = std::string(argv[1]) + "/" + f;
        FILE *fp = fopen(path.c_str(), "rb");
        std::vector<uint32_t> tok(1 << 16);
        size_t bytes = fread(tok.data(), 1, tok.size() * 4, fp);
        fclose(fp);
        tok.resize(bytes / 4);
        ++n;
        for (const Lang &L : langs)
        for (const uint16_t depthCompare : {uint16_t(0), uint16_t(0xFFFF)})
        {
            const std::string name = std::string(L.name) + (depthCompare ? " compare" : "");
            std::string src, err;
            DxsoShaderInfo info;
            if (!DxsoTranslate(tok.data(), tok.size(), L.l, &src, &info, &err, depthCompare))
            {
                translateErrors[name + ": " + err]++;
                continue;
            }
            if (dump && f.find(dump) != std::string::npos)
                printf("==== %s %s\n%s\n", f.c_str(), name.c_str(), src.c_str());
            std::string log;
            bool ok = true;
            if (L.l == ShaderLanguage::GLSL_Vulkan)
                ok = Validate(src, info.stage, GLSLANG_SOURCE_GLSL, GLSLANG_CLIENT_VULKAN, 450, &log);
            else if (L.l == ShaderLanguage::GLSL_GL330)
                ok = Validate(src, info.stage, GLSLANG_SOURCE_GLSL, GLSLANG_CLIENT_NONE, 330, &log);
            if (!ok)
            {
                if (fails[name]++ < 2)
                    printf("---- %s %s\n%s\n", f.c_str(), name.c_str(), log.substr(0, 600).c_str());
            }
        }
    }
    printf("%d shaders\n", n);
    for (auto &kv : translateErrors)
        printf("  translate error x%d: %s\n", kv.second, kv.first.c_str());
    for (const Lang &L : langs)
        if (L.l != ShaderLanguage::MSL)
            for (const std::string &name : {std::string(L.name), std::string(L.name) + " compare"})
                printf("  %-16s %d invalid\n", name.c_str(), fails[name]);
    return 0;
}
