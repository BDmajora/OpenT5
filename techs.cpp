#include "t4_zone.h"
#include <cstdio>
#include <map>
#include <set>
#include <string>
using namespace t4;
int main(int argc, char **argv)
{
    std::map<int, std::map<std::string,int>> names;
    for (int a = 1; a < argc; ++a) {
        Zone z; if (!z.Load(argv[a])) { printf("fail %s\n", argv[a]); continue; }
        for (auto &as : z.assets()) {
            if (as.type != ASSET_TYPE_TECHNIQUE_SET) continue;
            auto *ts = (MaterialTechniqueSet *)z.ResolveRaw(as.header);
            for (int i = 0; i < 59; ++i) {
                auto *t = z.Resolve(ts->techniques[i]);
                if (t) names[i][z.String(t->name)]++;
            }
        }
    }
    for (auto &n : names) { printf("%2d:", n.first); for (auto &s : n.second) printf(" %s(%d)", s.first.c_str(), s.second); printf("\n"); }
}
