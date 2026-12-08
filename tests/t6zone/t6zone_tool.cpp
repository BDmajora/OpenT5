// Black Ops II zone reader checks.
//   t6zone_tool --selftest              SHA-1 and Salsa20 against published test vectors
//   t6zone_tool <file.ff> [--out FILE]   decrypt + inflate a zone, print the XFile header (and write the stream)
//   t6zone_tool --zone <file.ff>          parse the zone and list its assets by type
//   t6zone_tool --list <file.ff>          every asset with its name
//   t6zone_tool --images <file.ff> <zone dir> [--dump DIR]  find every material image in the .ipak packs, decode and
//                                         check it (IWI v27 size and dimensions); --dump writes them as IWI v13
#include "t6_fastfile.h"
#include "t6_zone.h"
#include "t6_ipak.h"

#include <dirent.h>
#include <set>

#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

static int failures;
static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        printf("FAIL: %s\n", what);
        ++failures;
    }
}

static std::string Hex(const uint8_t *p, size_t n)
{
    std::string s;
    char b[3];
    for (size_t i = 0; i < n; ++i)
    {
        snprintf(b, sizeof(b), "%02x", p[i]);
        s += b;
    }
    return s;
}

static int SelfTest()
{
    t6::Sha1 sha;
    uint8_t d[20];
    sha.Init();
    sha.Update("abc", 3);
    sha.Final(d);
    Check(Hex(d, 20) == "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA-1 of abc");
    sha.Init();
    const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    sha.Update(two, strlen(two));
    sha.Final(d);
    Check(Hex(d, 20) == "84983e441c3bd26ebaae4aa1f95129e5e54670f1", "SHA-1 of the two-block message");
    sha.Init();
    std::string million(1000000, 'a');
    for (size_t i = 0; i < million.size(); i += 777) // odd split sizes
        sha.Update(million.data() + i, std::min<size_t>(777, million.size() - i));
    sha.Final(d);
    Check(Hex(d, 20) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f", "SHA-1 of a million a");

    // Salsa20/20 eSTREAM set 1 vector 0: key 0x80 then zeros, IV zero; first 64 keystream bytes
    uint8_t key[32] = { 0x80 }, iv[8] = {}, zero[64] = {}, out[64];
    t6::Salsa20Xor(key, iv, zero, out, 64);
    Check(Hex(out, 64) == "e3be8fdd8beca2e3ea8ef9475b29a6e7003951e1097a5c38d23b7a5fad9f6844"
                          "b22c97559e2723c7cbbd3fe4fc8d9a0744652a83e72a9c461876af4d7ef1a117",
          "Salsa20 set 1 vector 0");
    // the counter carries into the next block: bytes 64..127 of the same stream
    uint8_t zero2[128] = {}, out2[128];
    t6::Salsa20Xor(key, iv, zero2, out2, 128);
    Check(!memcmp(out2, out, 64), "Salsa20 block 0 is the same in a longer call");
    Check(memcmp(out2 + 64, out, 64) != 0, "Salsa20 block 1 differs from block 0");
    if (!failures)
        printf("PASS: SHA-1 and Salsa20 test vectors\n");
    return failures ? 1 : 0;
}

static uint32_t Le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--selftest"))
        return SelfTest();
    if (argc > 3 && !strcmp(argv[1], "--shaders"))
    {
        // every vertex / pixel shader program of the zone's technique sets, written once by name to <dir>
        t6::Zone zone;
        if (!zone.Load(argv[2]))
        {
            printf("FAIL: %s: %s\n", argv[2], zone.error().c_str());
            return 1;
        }
        std::set<std::string> written;
        auto dump = [&](const char *name, const char *ext, t6::T6Ptr<char> prog, unsigned size) {
            const char *data = zone.Resolve(prog);
            if (!data || !size || !written.insert(std::string(name) + ext).second)
                return;
            std::string file = std::string(argv[3]) + "/" + name + ext;
            if (FILE *f = fopen(file.c_str(), "wb"))
            {
                fwrite(data, 1, size, f);
                fclose(f);
            }
        };
        for (const t6::ZoneAsset &a : zone.assets())
        {
            if (a.type != t6::ASSET_TYPE_TECHNIQUE_SET)
                continue;
            const t6::MaterialTechniqueSet *ts = (const t6::MaterialTechniqueSet *)zone.ResolveRaw(a.header);
            for (int t = 0; ts && t < t6::TECHNIQUE_COUNT; ++t)
            {
                const t6::MaterialTechnique *tech = zone.Resolve(ts->techniques[t]);
                for (int pi = 0; tech && pi < tech->passCount; ++pi)
                {
                    const t6::MaterialPass &pass = tech->passArray[pi];
                    if (const t6::MaterialVertexShader *vs = zone.Resolve(pass.vertexShader))
                        dump(zone.String(vs->name), ".vs.dxbc", vs->prog.loadDef.program, vs->prog.loadDef.programSize);
                    if (const t6::MaterialPixelShader *ps = zone.Resolve(pass.pixelShader))
                        dump(zone.String(ps->name), ".ps.dxbc", ps->prog.loadDef.program, ps->prog.loadDef.programSize);
                }
            }
        }
        printf("%s: %zu shader programs\n", argv[2], written.size());
        return 0;
    }
    if (argc > 3 && !strcmp(argv[1], "--images"))
    {
        t6::Zone zone;
        if (!zone.Load(argv[2]))
        {
            printf("FAIL: %s: %s\n", argv[2], zone.error().c_str());
            return 1;
        }
        const char *dumpDir = argc > 5 && !strcmp(argv[4], "--dump") ? argv[5] : nullptr;
        std::vector<std::unique_ptr<t6::IPak>> paks;
        if (DIR *d = opendir(argv[3]))
        {
            while (dirent *e = readdir(d))
            {
                const std::string n = e->d_name;
                if (n.size() > 5 && n.compare(n.size() - 5, 5, ".ipak") == 0)
                {
                    auto pak = std::make_unique<t6::IPak>();
                    std::string err;
                    if (pak->Open((std::string(argv[3]) + "/" + n).c_str(), err))
                        paks.push_back(std::move(pak));
                    else
                        printf("  %s\n", err.c_str());
                }
            }
            closedir(d);
        }
        std::set<uint32_t> seen;
        int inZone = 0, found = 0, missing = 0, bad = 0, total = 0;
        std::map<int, int> formats;
        for (const t6::ZoneAsset &a : zone.assets())
        {
            if (a.type != t6::ASSET_TYPE_MATERIAL)
                continue;
            const t6::Material *m = (const t6::Material *)zone.ResolveRaw(a.header);
            const t6::MaterialTextureDef *tex = m ? zone.Resolve(m->textureTable) : nullptr;
            for (int i = 0; tex && i < m->textureCount; ++i)
            {
                const t6::GfxImage *img = zone.Resolve(tex[i].image);
                if (!img || !seen.insert(tex[i].image.v).second)
                    continue;
                ++total;
                if (img->streamedPartCount == 0)
                {
                    ++inZone;
                    continue;
                }
                const char *name = zone.String(img->name);
                if (img->hash != t6::IPakHashName(name))
                    printf("  note: %s hash %08x, name hashes to %08x\n", name, img->hash, t6::IPakHashName(name));
                std::vector<uint8_t> iwi;
                std::string err;
                bool ok = false;
                for (auto &pak : paks)
                    if (pak->Read(img->hash, img->streamedParts[0].hash, iwi, err))
                    {
                        ok = true;
                        break;
                    }
                if (!ok)
                {
                    if (missing++ < 5)
                        printf("  missing: %s (%08x/%08x)\n", name, img->hash, img->streamedParts[0].hash);
                    continue;
                }
                t6::Iwi27Info info;
                if (!t6::ParseIwi27(iwi.data(), iwi.size(), info) || info.fileSizeForPicmip[0] != iwi.size() ||
                    info.width != img->width || info.height != img->height)
                {
                    if (bad++ < 5)
                        printf("  bad: %s: %zu bytes, header size %u, %ux%u vs %ux%u\n", name, iwi.size(),
                               info.fileSizeForPicmip[0], info.width, info.height, img->width, img->height);
                    continue;
                }
                ++found;
                ++formats[info.format];
                if (dumpDir)
                {
                    std::vector<uint8_t> v13;
                    t6::Iwi27ToIwi13(iwi, v13);
                    std::string file = std::string(dumpDir) + "/" + name + ".iwi";
                    for (size_t c = strlen(dumpDir) + 1; c < file.size(); ++c)
                        if (file[c] == '/' || file[c] == '\\' || file[c] == '~' || file[c] == '$')
                            file[c] = '_';
                    if (FILE *f = fopen(file.c_str(), "wb"))
                    {
                        fwrite(v13.data(), 1, v13.size(), f);
                        fclose(f);
                    }
                }
            }
        }
        printf("%s: %d images: %d decoded from %zu packs, %d in the zone, %d missing, %d bad; formats:", argv[2], total,
               found, paks.size(), inZone, missing, bad);
        for (const auto &kv : formats)
            printf(" %d x%d", kv.first, kv.second);
        printf("\n");
        return missing || bad ? 1 : 0;
    }
    if (argc > 2 && (!strcmp(argv[1], "--zone") || !strcmp(argv[1], "--list")))
    {
        const bool list = !strcmp(argv[1], "--list");
        t6::Zone zone;
        const bool ok = zone.Load(argv[2]);
        std::map<std::string, int> counts;
        for (const t6::ZoneAsset &a : zone.assets())
        {
            ++counts[t6::AssetTypeName(a.type)];
            if (list)
                printf("%-24s %s\n", t6::AssetTypeName(a.type), a.name ? a.name : "(unparsed)");
        }
        if (!list)
            for (const auto &kv : counts)
                printf("%6d %s\n", kv.second, kv.first.c_str());
        printf("%s: %zu assets, %zu script strings, %s\n", argv[2], zone.assets().size(), zone.scriptStrings().size(),
               ok ? "parsed" : zone.error().c_str());
        if (ok)
            for (int b = 0; b < t6::kBlockCount; ++b)
                printf("  block %d (%s): used %u of %zu\n", b, t6::BlockName(b), zone.blockUsed(b), zone.blockSize(b));
        return ok ? 0 : 1;
    }
    if (argc < 2)
    {
        fprintf(stderr, "usage: t6zone_tool --selftest | <file.ff> [--out FILE] | --zone <file.ff> | --list <file.ff>\n");
        return 2;
    }
    std::vector<uint8_t> stream;
    std::string error;
    t6::FastFileInfo info;
    if (!t6::ReadFastFile(argv[1], stream, error, &info))
    {
        printf("FAIL: %s: %s\n", argv[1], error.c_str());
        return 1;
    }
    printf("%s: zone %s, %zu chunks, %zu bytes decompressed\n", argv[1], info.zoneName.c_str(), info.chunks, stream.size());
    // XFile: size, externalSize, blockSize[8]; then XAssetList: stringList {count, ptr}, dependCount, depends, assetCount, assets
    if (stream.size() >= 40)
    {
        printf("  XFile size %u external %u blocks", Le32(&stream[0]), Le32(&stream[4]));
        for (int b = 0; b < 8; ++b)
            printf(" %u", Le32(&stream[8 + 4 * b]));
        printf("\n");
    }
    if (stream.size() >= 64)
        printf("  strings %u (ptr %08x) depends %u (ptr %08x) assets %u (ptr %08x)\n", Le32(&stream[40]),
               Le32(&stream[44]), Le32(&stream[48]), Le32(&stream[52]), Le32(&stream[56]), Le32(&stream[60]));
    for (int i = 2; i + 1 < argc; ++i)
        if (!strcmp(argv[i], "--out"))
        {
            FILE *f = fopen(argv[i + 1], "wb");
            if (!f || fwrite(stream.data(), 1, stream.size(), f) != stream.size())
                printf("FAIL: cannot write %s\n", argv[i + 1]);
            if (f)
                fclose(f);
        }
    return 0;
}
