// Parses World at War fastfiles with the engine's T4 zone reader and prints the asset counts (or the first error).
// Usage: t4zone_tool [-v] <zone.ff or directory>...
#include "../../src/database/t4/t4_zone.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        fprintf(stderr, "Usage: t4zone_tool [-v] <zone.ff or directory>...\n");
        return 2;
    }
    bool verbose = false;
    int failures = 0;
    for (int i = 1; i < argc; ++i)
    {
        if (!strcmp(argv[i], "-v"))
        {
            verbose = true;
            continue;
        }
        std::vector<std::string> paths;
        std::error_code ec;
        if (std::filesystem::is_directory(argv[i], ec))
        {
            for (const auto &entry : std::filesystem::recursive_directory_iterator(argv[i]))
            {
                if (!entry.is_regular_file())
                    continue;
                std::string path = entry.path().string();
                if (t4::ZoneFileVersion(path.c_str()) == t4::kZoneVersion)
                    paths.push_back(std::move(path));
            }
            std::sort(paths.begin(), paths.end());
            if (paths.empty())
            {
                fprintf(stderr, "%s: no World at War fastfiles found\n", argv[i]);
                ++failures;
            }
        }
        else
        {
            paths.emplace_back(argv[i]);
        }
        for (const std::string &path : paths)
        {
            t4::Zone zone;
            const bool ok = zone.Load(path.c_str());
            std::map<std::string, int> counts;
            for (const auto &a : zone.assets())
                ++counts[t4::AssetTypeName(a.type)];
            printf("%s: %s, %zu assets", path.c_str(), ok ? "OK" : "FAILED", zone.assets().size());
            for (const auto &c : counts)
                printf(" %s=%d", c.first.c_str(), c.second);
            printf("\n");
            for (int b = 1; b < t4::kBlockCount; ++b)
                if (zone.blockSize(b) || zone.blockUsed(b))
                    printf("  block %d: used %u of %zu%s\n", b, zone.blockUsed(b), zone.blockSize(b),
                           ok && zone.blockUsed(b) != zone.blockSize(b) ? "  MISMATCH" : "");
            if (!zone.firstSuspect().empty())
                printf("  suspect: %s\n", zone.firstSuspect().c_str());
            if (!ok)
            {
                printf("  error: %s\n", zone.error().c_str());
                ++failures;
                if (!zone.assets().empty())
                {
                    const auto &last = zone.assets().back();
                    printf("  last good asset: %s '%s'\n", t4::AssetTypeName(last.type), last.name);
                }
            }
            if (verbose)
                for (const auto &a : zone.assets())
                    printf("  %s %s\n", t4::AssetTypeName(a.type), a.name);
        }
    }
    return failures ? 1 : 0;
}
