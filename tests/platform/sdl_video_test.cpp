// The KDE main-monitor lookup (src/platform/posix/sdl_video.cpp): which kwinoutputconfig.json setup matches the
// displays SDL sees, and the display order handed to SDL. Synthetic config files; no display server needed.
// With --live it also prints what the running desktop resolves to (read-only, opens no window).
#include <platform/posix/sdl_video.h>

#include <SDL3/SDL_init.h>

#include <cstdio>
#include <cstring>
#include <string>

using sdl_video_detail::KdeOutputsFor;
using sdl_video_detail::PriorityHint;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

// Three outputs like a portrait monitor at the desktop origin, the main monitor to its right and a scaled TV.
static const char *kConfig = R"({"x":[1,2]} )";
static const std::string kThreeMonitors = R"([
 {"name": "outputs", "data": [
   {"connectorName": "HDMI-A-1", "edidIdentifier": "SAM 1 2", "mode": {"width": 3840}},
   {"connectorName": "DP-2", "scale": 1.0, "label": "esc\"aped\\u00e9"},
   {"connectorName": "DP-1", "highDynamicRange": true},
   {"connectorName": "Unknown-1"}
 ]},
 {"name": "setups", "data": [
   {"lidClosed": false, "outputs": [
     {"enabled": true, "outputIndex": 2, "position": {"x": 0, "y": 0}, "priority": 0},
     {"enabled": true, "outputIndex": 1, "position": {"x": 2560, "y": 0}, "priority": 1}]},
   {"lidClosed": false, "outputs": [
     {"enabled": true, "outputIndex": 0, "position": {"x": 4000, "y": 572}, "priority": 2},
     {"enabled": true, "outputIndex": 1, "position": {"x": 0, "y": 0}, "priority": 3},
     {"enabled": true, "outputIndex": 2, "position": {"x": 1440, "y": 622}, "priority": 1},
     {"enabled": false, "outputIndex": 3, "position": {"x": 9000, "y": 0}, "priority": 4}]}
 ]}
])";

static void TestThreeMonitors()
{
    const auto outputs = KdeOutputsFor(kThreeMonitors, {{4000, 572}, {0, 0}, {1440, 622}});
    CHECK(outputs.size() == 3);
    if (outputs.size() == 3)
    {
        CHECK(outputs[0].connector == "DP-1" && outputs[0].x == 1440 && outputs[0].y == 622 && outputs[0].priority == 1);
        CHECK(outputs[1].connector == "HDMI-A-1");
        CHECK(outputs[2].connector == "DP-2");
    }
    CHECK(PriorityHint(outputs) == "DP-1,HDMI-A-1,DP-2");
}

static void TestOtherSetup()
{
    // only two monitors connected: the first setup (DP-1 at the origin is the main one)
    const auto outputs = KdeOutputsFor(kThreeMonitors, {{2560, 0}, {0, 0}});
    CHECK(PriorityHint(outputs) == "DP-1,DP-2");
}

static void TestNoMatch()
{
    CHECK(KdeOutputsFor(kThreeMonitors, {{1, 2}}).empty());
    CHECK(KdeOutputsFor(kThreeMonitors, {}).empty());
    CHECK(KdeOutputsFor("", {{0, 0}}).empty());
    CHECK(KdeOutputsFor(kConfig, {{0, 0}}).empty());
}

static void TestMalformed()
{
    // every truncation of a valid file parses as nothing, never as a wrong order, and never crashes
    for (size_t n = 0; n < kThreeMonitors.size(); ++n)
    {
        const auto outputs = KdeOutputsFor(kThreeMonitors.substr(0, n), {{4000, 572}, {0, 0}, {1440, 622}});
        CHECK(outputs.empty());
    }
    // an output index past the outputs list rejects that setup
    std::string bad = kThreeMonitors;
    const size_t at = bad.find("\"outputIndex\": 2, \"position\": {\"x\": 1440");
    bad.replace(at, std::strlen("\"outputIndex\": 2"), "\"outputIndex\": 9");
    CHECK(KdeOutputsFor(bad, {{4000, 572}, {0, 0}, {1440, 622}}).empty());
    // deep nesting is refused instead of recursing without bound
    CHECK(KdeOutputsFor(std::string(100000, '['), {{0, 0}}).empty());
}

int main(int argc, char **argv)
{
    TestThreeMonitors();
    TestOtherSetup();
    TestNoMatch();
    TestMalformed();
    if (argc > 1 && std::strcmp(argv[1], "--live") == 0)
    {
        if (!Sys_StartSdlVideo())
        {
            std::printf("no video: %s\n", SDL_GetError());
            return 1;
        }
        int count = 0;
        SDL_DisplayID *ids = SDL_GetDisplays(&count);
        for (int i = 0; ids && i < count; ++i)
        {
            SDL_Rect r{};
            SDL_GetDisplayBounds(ids[i], &r);
            const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(ids[i]);
            std::printf("r_monitor %d: %s at %d,%d %dx%d %.2f Hz%s\n", i + 1, SDL_GetDisplayName(ids[i]), r.x, r.y, r.w, r.h,
                mode ? mode->refresh_rate : 0.0f, ids[i] == Sys_SdlGameDisplay(0) ? "  <- r_monitor 0 (main)" : "");
        }
        SDL_free(ids);
        SDL_Quit();
    }
    if (failures)
        return 1;
    std::printf("sdl_video_test: PASS\n");
    return 0;
}
