#include <gfx_d3d/r_material.h>
#include <ui/ui_main_pc.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

sharedUiInfo_t sharedUiInfo{};

namespace
{
Material missing{}, thumbnail{}, loadingScreen{};
unsigned requests;

void Check(bool valid, const char *message)
{
    if (!valid)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}
}

char *va(const char *format, ...)
{
    static char name[64];
    va_list args;
    va_start(args, format);
    std::vsnprintf(name, sizeof(name), format, args);
    va_end(args);
    return name;
}

Material *Material_RegisterHandle(char *name, int)
{
    ++requests;
    if (std::strcmp(name, "menu_map_explicit") == 0)
        return &thumbnail;
    if (std::strcmp(name, "loadscreen_fixture") == 0)
        return &loadingScreen;
    return &missing;
}

bool Material_IsDefault(const Material *material) { return material == &missing; }

int main()
{
    Check(UI_GetLevelShot(0) == nullptr && requests == 0, "an empty catalog does not attempt a material lookup");
    sharedUiInfo.mapCount = 2;
    auto &first = sharedUiInfo.mapList[0];
    std::strcpy(first.mapLoadName, "fixture");
    std::strcpy(first.imageName, "menu_map_missing");
    Check(UI_GetLevelShot(-1) == &loadingScreen && requests == 2, "use the loaded map artwork for a missing preview");
    Check(UI_GetLevelShot(0) == &loadingScreen && requests == 2, "reuse the selected artwork");

    auto &second = sharedUiInfo.mapList[1];
    std::strcpy(second.mapLoadName, "fixture");
    std::strcpy(second.imageName, "menu_map_explicit");
    Check(UI_GetLevelShot(1) == &thumbnail && requests == 3, "prefer a registered preview over the loading artwork");
    second.levelShot = nullptr;
    std::strcpy(second.mapLoadName, "missing");
    std::strcpy(second.imageName, "menu_map_missing");
    Check(UI_GetLevelShot(1) == nullptr && !second.levelShot, "omit the preview when neither material is present");
    std::puts("PASS: map preview asset selection");
}
