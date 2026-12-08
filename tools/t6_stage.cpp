// Build-time Black Ops II stager (CMake target bo1_stage_bo2). The game never reads the Black Ops II install: this tool
// does, at build time, and writes what the engine loads into <bin>/bo2:
//   bo2/zone/<zone>.t6z      the zone decrypted and inflated: "T6ZS", format version, zone name[32], then the plain
//                            zone stream that t6::Zone parses (src/database/t6/t6_zone.h)
//   bo2/images/<image>.iwi   every texture the staged zones' materials stream from the .ipak packs, rewritten from
//                            IWI v27 to the version 13 file the engine's image loader reads
// Incremental: a zone is rewritten when its .ff is newer than the staged file; an image is written once.
//   t6_stage <Black Ops II install> <out dir> [zone ...]   (default: the zones Town needs)
#include "t6_fastfile.h"
#include "t6_ipak.h"
#include "t6_zone.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
const char *const kTownZones[] = { "common_zm", "zm_transit", "zm_transit_patch", "so_zsurvival_zm_transit" };

bool WriteFile(const fs::path &path, const void *head, size_t headSize, const std::vector<uint8_t> &body)
{
    const fs::path tmp = path.string() + ".tmp";
    FILE *f = fopen(tmp.string().c_str(), "wb");
    if (!f)
        return false;
    bool ok = (!headSize || fwrite(head, 1, headSize, f) == headSize) && fwrite(body.data(), 1, body.size(), f) == body.size();
    ok = fclose(f) == 0 && ok;
    std::error_code ec;
    if (ok)
        fs::rename(tmp, path, ec);
    return ok && !ec;
}

std::string ImageFileName(const char *name)
{
    std::string out = name;
    for (char &c : out)
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
            c = '_';
    return out + ".iwi";
}
} // namespace

int main(int argc, char **argv)
{
    if (argc < 3)
    {
        fprintf(stderr, "usage: t6_stage <Black Ops II install> <out dir> [zone ...]\n");
        return 2;
    }
    const fs::path install = argv[1], zoneDir = install / "zone" / "all", out = argv[2];
    std::vector<std::string> zones;
    for (int i = 3; i < argc; ++i)
        zones.push_back(argv[i]);
    if (zones.empty())
        zones.assign(std::begin(kTownZones), std::end(kTownZones));
    std::error_code ec;
    fs::create_directories(out / "zone", ec);
    fs::create_directories(out / "images", ec);

    std::vector<std::unique_ptr<t6::IPak>> paks;
    for (const auto &entry : fs::directory_iterator(zoneDir, ec))
        if (entry.path().extension() == ".ipak")
        {
            auto pak = std::make_unique<t6::IPak>();
            std::string err;
            if (pak->Open(entry.path().string().c_str(), err))
                paks.push_back(std::move(pak));
            else
                fprintf(stderr, "t6_stage: %s\n", err.c_str());
        }

    int failures = 0, zonesWritten = 0, imagesWritten = 0, imagesKept = 0, imagesMissing = 0;
    std::set<std::string> imagesSeen;
    for (const std::string &name : zones)
    {
        const fs::path src = zoneDir / (name + ".ff"), dst = out / "zone" / (name + ".t6z");
        if (!fs::exists(src))
        {
            fprintf(stderr, "t6_stage: no %s\n", src.string().c_str());
            ++failures;
            continue;
        }
        std::vector<uint8_t> stream;
        std::string err;
        t6::FastFileInfo info;
        if (!t6::ReadFastFile(src.string().c_str(), stream, err, &info))
        {
            fprintf(stderr, "t6_stage: %s: %s\n", src.string().c_str(), err.c_str());
            ++failures;
            continue;
        }
        const bool fresh = fs::exists(dst) && fs::last_write_time(dst, ec) >= fs::last_write_time(src, ec);
        if (!fresh)
        {
            uint8_t head[4 + 4 + 32] = { 'T', '6', 'Z', 'S', 1, 0, 0, 0 };
            strncpy(reinterpret_cast<char *>(head + 8), info.zoneName.c_str(), 31);
            if (!WriteFile(dst, head, sizeof(head), stream))
            {
                fprintf(stderr, "t6_stage: cannot write %s\n", dst.string().c_str());
                ++failures;
                continue;
            }
            ++zonesWritten;
        }
        // parse to find the materials' streamed images (and to prove the staged zone loads)
        t6::Zone zone;
        if (!zone.LoadStream(std::move(stream), &info))
        {
            fprintf(stderr, "t6_stage: %s does not parse: %s\n", name.c_str(), zone.error().c_str());
            ++failures;
            continue;
        }
        std::set<uint32_t> seen;
        for (const t6::ZoneAsset &a : zone.assets())
        {
            if (a.type != t6::ASSET_TYPE_MATERIAL)
                continue;
            const t6::Material *m = (const t6::Material *)zone.ResolveRaw(a.header);
            const t6::MaterialTextureDef *tex = m ? zone.Resolve(m->textureTable) : nullptr;
            for (int i = 0; tex && i < m->textureCount; ++i)
            {
                const t6::GfxImage *img = zone.Resolve(tex[i].image);
                if (!img || !seen.insert(tex[i].image.v).second || img->streamedPartCount == 0)
                    continue;
                const char *imageName = zone.String(img->name);
                if (!imagesSeen.insert(imageName).second)
                    continue;
                const fs::path file = out / "images" / ImageFileName(imageName);
                if (fs::exists(file))
                {
                    ++imagesKept;
                    continue;
                }
                std::vector<uint8_t> iwi, v13;
                std::string perr;
                bool found = false;
                for (auto &pak : paks)
                    if (pak->Read(img->hash, img->streamedParts[0].hash, iwi, perr))
                    {
                        found = true;
                        break;
                    }
                if (!found || !t6::Iwi27ToIwi13(iwi, v13) || !WriteFile(file, nullptr, 0, v13))
                {
                    ++imagesMissing;
                    continue;
                }
                ++imagesWritten;
            }
        }
        printf("t6_stage: %s: %zu assets%s\n", name.c_str(), zone.assets().size(), fresh ? " (up to date)" : " (written)");
    }
    printf("t6_stage: %d zone(s) written, images %d written / %d up to date / %d missing -> %s\n", zonesWritten,
           imagesWritten, imagesKept, imagesMissing, out.string().c_str());
    return failures || imagesMissing ? 1 : 0;
}
