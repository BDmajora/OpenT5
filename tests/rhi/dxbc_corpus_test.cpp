// dxbc_corpus_test.cpp - translates every Direct3D 10 shader (*.dxbc: the Black Ops II zones' vs_4_0 / ps_4_0
// programs, dumped by tests/t6zone t6zone_tool --shaders) to Vulkan GLSL and GL 3.3 GLSL and validates both with
// glslang. Reports the first errors by message.
//   dxbc_corpus_test <dir> [--dump name] [--max N]
#include <gfx_rhi/shader/dxbc.h>

#include <glslang/Include/glslang_c_interface.h>
#include <glslang/Public/resource_limits_c.h>

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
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
    std::vector<std::string> files;
    if (DIR *d = opendir(argv[1]))
    {
        while (dirent *e = readdir(d))
            if (strstr(e->d_name, ".dxbc"))
                files.push_back(e->d_name);
        closedir(d);
    }
    std::sort(files.begin(), files.end());
    std::map<std::string, int> errors;
    int n = 0, translated = 0, valid = 0, shown = 0;
    for (const std::string &f : files)
    {
        if (n >= maxN)
            break;
        ++n;
        FILE *fp = fopen((std::string(argv[1]) + "/" + f).c_str(), "rb");
        std::vector<char> data;
        char buf[65536];
        size_t r;
        while (fp && (r = fread(buf, 1, sizeof(buf), fp)) > 0)
            data.insert(data.end(), buf, buf + r);
        if (fp)
            fclose(fp);
        bool allOk = true;
        for (ShaderLanguage lang : { ShaderLanguage::GLSL_Vulkan, ShaderLanguage::GLSL_GL330 })
        {
            std::string src, err;
            DxbcShaderInfo info;
            if (!DxbcTranslate(data.data(), data.size(), lang, &src, &info, &err))
            {
                if (errors[err]++ < 1)
                    printf("TRANSLATE %s: %s\n", f.c_str(), err.c_str());
                allOk = false;
                break;
            }
            if (dump && f.find(dump) != std::string::npos && lang == ShaderLanguage::GLSL_Vulkan)
                printf("---- %s\n%s\n", f.c_str(), src.c_str());
            std::string log;
            const bool vk = lang == ShaderLanguage::GLSL_Vulkan;
            if (!Validate(src, info.stage, GLSLANG_SOURCE_GLSL, vk ? GLSLANG_CLIENT_VULKAN : GLSLANG_CLIENT_NONE, vk ? 450 : 330, &log))
            {
                std::string key = log.substr(0, log.find('\n'));
                const size_t colon = key.find(':', key.find("0:") + 2);
                if (errors[key]++ < 1 && shown++ < 12)
                    printf("INVALID %s (%s): %s\n", f.c_str(), vk ? "vk" : "gl", log.substr(0, 400).c_str());
                (void)colon;
                allOk = false;
                break;
            }
        }
        translated += allOk;
        valid += allOk;
    }
    glslang_finalize_process();
    printf("%d shaders, %d translate and validate (Vulkan GLSL and GL 3.3); %zu distinct errors\n", n, valid, errors.size());
    if (valid == n)
        printf("PASS: DXBC corpus\n");
    return valid == n ? 0 : 1;
}
