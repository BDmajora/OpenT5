#include <gfx_rhi/backend_selection.h>
#include <gfx_rhi/sdl/rhi_sdl.h>
#include <gfx_d3d/r_device.h>
#include <input/in_xinput_sdl.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{

constexpr int menuWidth = 426;
constexpr int menuHeight = 216;
constexpr int previewWidth = 200;
constexpr int previewHeight = 112;
constexpr SDL_FRect applyButton{20, 178, 110, 21};
constexpr SDL_FRect previewArea{206, 56, previewWidth, previewHeight};
constexpr SDL_Color text{231, 239, 248, 255};
constexpr SDL_Color muted{161, 180, 199, 255};
constexpr SDL_Color accent{105, 222, 186, 255};

using Option = rhi::GraphicsBackendOption;
constexpr auto &options = rhi::graphicsBackendOptions;

const Option &ReadPreference(const std::string &path)
{
    SDL_PathInfo info{};
    if (!SDL_GetPathInfo(path.c_str(), &info) || info.type != SDL_PATHTYPE_FILE || info.size > 32)
        return options[0];
    size_t size = 0;
    std::unique_ptr<void, decltype(&SDL_free)> bytes{SDL_LoadFile(path.c_str(), &size), SDL_free};
    rhi::BackendSelection selection;
    if (bytes && rhi::ParseBackendSelection({static_cast<const char *>(bytes.get()), size}, selection) &&
        !selection.allowFallback)
    {
        for (const auto &option : options)
            if (option.backend == selection.preferred)
                return option;
    }
    return options[0];
}

bool SavePreference(const std::string &path, const Option &option)
{
    const auto tmpPath = path + '.' + std::to_string(SDL_GetPerformanceCounter()) + ".tmp";
    const auto contents = std::string(option.Key()) + '\n';
    if (SDL_SaveFile(tmpPath.c_str(), contents.data(), contents.size()) && SDL_RenamePath(tmpPath.c_str(), path.c_str()))
        return true;
    std::fprintf(stderr, "Could not save graphics preference. %s\n", SDL_GetError());
    SDL_RemovePath(tmpPath.c_str());
    return false;
}

struct Preview
{
    rhi::Backend backend;
    std::string adapter;
    std::array<uint8_t, previewWidth * previewHeight * 4> pixels;
};

std::unique_ptr<Preview> RenderPreview(const Option &option)
{
    rhi::SDLWindow window("Renderer preview", SDL_WINDOW_HIDDEN);
    GfxDeviceDesc desc;
    desc.width = previewWidth;
    desc.height = previewHeight;
    desc.vsync = false;
    desc.selectWindow = rhi::SDLWindow::Select;
    desc.windowContext = &window;
    if (!desc.SetBackendPreference(option.Key()) || !Gfx_CreateDevice(desc))
        return nullptr;
    struct DeviceGuard { ~DeviceGuard() { Gfx_DestroyDevice(); } } device;

    uint32_t width = 0, height = 0;
    Gfx_BeginScene();
    Gfx_GetBackbufferSize(&width, &height);
    if (width != previewWidth || height != previewHeight)
        return nullptr;

    Gfx_Clear(rhi::CLEAR_COLOR, 0xFF0A121C, 1, 0);
    struct Swatch
    {
        rhi::Rect bounds;
        uint32_t color;
    };
    const Swatch swatches[] = {
        {{12, 12, 70, 88}, 0xFF26AB8A},
        {{86, 12, 102, 42}, 0xFF599CE3},
        {{86, 58, 49, 42}, 0xFFEDAD5E},
        {{139, 58, 49, 42}, 0xFFAD87D9},
    };
    for (const auto &swatch : swatches)
        Gfx_Clear(rhi::CLEAR_COLOR, swatch.color, 1, 0, &swatch.bounds, 1);

    std::unique_ptr<GfxSurfaceObj, void (*)(GfxSurfaceObj *)> readback{
        Gfx_CreateReadbackSurface(width, height, GFX_FORMAT_A8B8G8R8), Gfx_Release,
    };
    if (!readback || !Gfx_ReadSurface(Gfx_Backbuffer(), readback.get()))
        return nullptr;
    auto preview = std::make_unique<Preview>();
    const auto *pixels = Gfx_LockSurface(readback.get(), nullptr);
    if (!pixels)
        return nullptr;
    std::memcpy(preview->pixels.data(), pixels, preview->pixels.size());
    Gfx_UnlockSurface(readback.get());
    Gfx_Present();
    preview->backend = Gfx_Backend();
    preview->adapter = Gfx_Caps().adapterName;
    return preview;
}

class GraphicsMenu
{
  public:
    GraphicsMenu(SDL_Renderer *renderer, std::string path)
        : m_renderer(renderer), m_path(std::move(path))
    {
        for (const auto &option : options)
            if (option.Available())
                m_options.push_back(&option);

        const auto &saved = ReadPreference(m_path);
        const auto selected = std::find(m_options.begin(), m_options.end(), &saved);
        if (selected != m_options.end())
        {
            m_pending = selected - m_options.begin();
            m_saved = &saved;
            m_preview = MakeTexture(saved);
        }
        if (!m_preview && saved.backend)
        {
            m_status = "Saved backend unavailable";
            m_preview = MakeTexture(options[0]);
        }
        if (!m_preview)
            m_status = "No graphics backend started";
    }

    bool Handle(SDL_Event event)
    {
        const auto windowID = SDL_GetWindowID(SDL_GetRenderWindow(m_renderer));
        if (event.type == SDL_EVENT_QUIT || (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == windowID))
            return false;
        SDL_Keycode key = SDLK_UNKNOWN;
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.windowID == windowID &&
            !(event.key.repeat && event.key.key == SDLK_RETURN))
            key = event.key.key;
        if (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
        {
            switch (event.gbutton.button)
            {
            case SDL_GAMEPAD_BUTTON_DPAD_UP: key = SDLK_UP; break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: key = SDLK_DOWN; break;
            case SDL_GAMEPAD_BUTTON_SOUTH: key = SDLK_RETURN; break;
            case SDL_GAMEPAD_BUTTON_EAST: key = SDLK_ESCAPE; break;
            default: break;
            }
        }
        if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED)
            SDLXInput_Refresh();
        switch (key)
        {
        case SDLK_ESCAPE: return false;
        case SDLK_UP: m_pending = (m_pending + m_options.size() - 1) % m_options.size(); break;
        case SDLK_DOWN: m_pending = (m_pending + 1) % m_options.size(); break;
        case SDLK_RETURN: Apply(); break;
        default: break;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.windowID == windowID && event.button.button == SDL_BUTTON_LEFT &&
            SDL_ConvertEventToRenderCoordinates(m_renderer, &event))
        {
            const SDL_FPoint point{event.button.x, event.button.y};
            for (size_t row = 0; row < m_options.size(); ++row)
            {
                const auto bounds = Row(row);
                if (SDL_PointInRectFloat(&point, &bounds))
                    m_pending = row;
            }
            if (SDL_PointInRectFloat(&point, &applyButton))
                Apply();
        }
        return true;
    }

    void Draw()
    {
        Color({17, 24, 35, 255});
        SDL_RenderClear(m_renderer);
        Write(20, 17, "Graphics", text);
        Write(20, 39, "Graphics API", muted);
        Write(206, 39, "Renderer preview", muted);
        for (size_t row = 0; row < m_options.size(); ++row)
        {
            const auto bounds = Row(row);
            Color(row == m_pending ? SDL_Color{33, 69, 67, 255} : SDL_Color{27, 39, 52, 255});
            SDL_RenderFillRect(m_renderer, &bounds);
            Write(29, bounds.y + 6, m_options[row]->label, row == m_pending ? accent : text);
            if (m_options[row] == m_saved)
                Write(121, bounds.y + 6, "Saved", accent);
        }
        if (m_preview)
            SDL_RenderTexture(m_renderer, m_preview->texture.get(), nullptr, &previewArea);
        Color({32, 85, 76, 255});
        SDL_RenderFillRect(m_renderer, &applyButton);
        Write(30, 185, "Apply", text);
        if (m_preview)
            Write(206, 177, m_preview->name.c_str(), accent);
        Write(206, 192, m_status.c_str(), muted);
    }

    bool Check(bool expectFallback)
    {
        if (!m_preview)
            return false;
        if (expectFallback && (m_saved != &options[1] || m_preview->backend != rhi::Backend::OpenGL ||
                               &ReadPreference(m_path) != m_saved))
            return false;

        Draw();
        const auto windowID = SDL_GetWindowID(SDL_GetRenderWindow(m_renderer));
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = windowID;
        for (const auto *option : m_options)
        {
            while (m_options[m_pending] != option)
            {
                event.key.key = SDLK_DOWN;
                Handle(event);
            }
            const Option *before = &ReadPreference(m_path);
            const auto *previewBefore = m_preview->texture.get();
            SDL_Event click{};
            click.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            click.button.button = SDL_BUTTON_LEFT;
            click.button.windowID = windowID;
            if (!SDL_RenderCoordinatesToWindow(m_renderer, applyButton.x + 5, applyButton.y + 5, &click.button.x, &click.button.y))
                return false;
            Handle(click);
            if (expectFallback && option->backend == rhi::Backend::Vulkan)
            {
                if (&ReadPreference(m_path) != before || !m_preview || m_preview->texture.get() != previewBefore ||
                    m_status != "Could not start backend")
                    return false;
            }
            else if (&ReadPreference(m_path) != option || !m_preview || !m_status.empty() ||
                     (option->backend && m_preview->backend != option->backend))
                return false;
            if (expectFallback && !option->backend && m_preview->backend != rhi::Backend::OpenGL)
                return false;
            Draw();
            if (!SDL_RenderPresent(m_renderer))
                return false;
        }

        const GraphicsMenu restored(m_renderer, m_path);
        if (restored.m_saved != m_saved || !restored.m_preview || restored.m_preview->backend != m_preview->backend)
            return false;

        SDL_Event button{};
        button.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        button.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_DOWN;
        Handle(button);
        if (m_pending != 0)
            return false;
        button.gbutton.button = SDL_GAMEPAD_BUTTON_DPAD_UP;
        Handle(button);
        if (m_pending != m_options.size() - 1)
            return false;
        button.gbutton.button = SDL_GAMEPAD_BUTTON_EAST;
        return !Handle(button);
    }

  private:
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    struct DisplayPreview
    {
        Texture texture;
        rhi::Backend backend;
        std::string name;
    };

    static SDL_FRect Row(size_t row) { return {20, 56.0f + 23.0f * row, 153, 19}; }

    void Color(SDL_Color color) { SDL_SetRenderDrawColor(m_renderer, color.r, color.g, color.b, color.a); }

    void Write(float x, float y, const char *value, SDL_Color color)
    {
        Color(color);
        SDL_RenderDebugText(m_renderer, x, y, value);
    }

    std::optional<DisplayPreview> MakeTexture(const Option &option)
    {
        auto preview = RenderPreview(option);
        if (!preview)
            return std::nullopt;

        Texture texture{SDL_CreateTexture(m_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                         previewWidth, previewHeight), SDL_DestroyTexture};
        if (!texture || !SDL_UpdateTexture(texture.get(), nullptr, preview->pixels.data(), previewWidth * 4))
            return std::nullopt;

        const auto *actual = std::find_if(std::begin(options), std::end(options),
                                          [&](const Option &entry) { return entry.backend == preview->backend; });
        const char *label = actual == std::end(options) ? rhi::BackendName(preview->backend) : actual->label;
        std::string name = std::string(label) + " / " + preview->adapter;
        if (name.size() > 25)
            name = name.substr(0, 22) + "...";
        return DisplayPreview{std::move(texture), preview->backend, std::move(name)};
    }

    void Apply()
    {
        const auto &option = *m_options[m_pending];
        auto candidate = MakeTexture(option);
        if (!candidate)
        {
            m_status = "Could not start backend";
            return;
        }
        if (!SavePreference(m_path, option))
        {
            m_status = "Could not save preference";
            return;
        }
        m_saved = &option;
        m_preview = std::move(candidate);
        m_status.clear();
    }

    SDL_Renderer *m_renderer;
    std::string m_path;
    std::vector<const Option *> m_options;
    size_t m_pending = 0;
    const Option *m_saved = nullptr;
    std::optional<DisplayPreview> m_preview;
    std::string m_status;
};

} // namespace

int main(int argc, char **argv)
{
    const bool check = argc == 3 && (std::strcmp(argv[1], "--check") == 0 || std::strcmp(argv[1], "--check-fallback") == 0);
    if (argc != 1 && !check)
    {
        std::fprintf(stderr, "Usage: %s [--check <preference-file>]\n", argv[0]);
        return 2;
    }
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }
    struct SDLSession { ~SDLSession() { SDLXInput_Shutdown(); SDL_Quit(); } } session;
    if (!SDLXInput_Init())
        std::fprintf(stderr, "Gamepad initialization failed. %s\n", SDL_GetError());
    std::string path;
    if (check)
        path = argv[2];
    else
    {
        std::unique_ptr<char, decltype(&SDL_free)> directory{SDL_GetPrefPath("OpenBO1", "Graphics"), SDL_free};
        if (!directory)
        {
            std::fprintf(stderr, "%s\n", SDL_GetError());
            return 1;
        }
        path = std::string(directory.get()) + "backend.txt";
    }

    using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
    using Renderer = std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
    Window window{SDL_CreateWindow("Graphics Settings", menuWidth * 2, menuHeight * 2,
                                  check ? SDL_WINDOW_HIDDEN : SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY), SDL_DestroyWindow};
    Renderer renderer{window ? SDL_CreateRenderer(window.get(), "software") : nullptr, SDL_DestroyRenderer};
    if (!renderer || !SDL_SetRenderLogicalPresentation(renderer.get(), menuWidth, menuHeight, SDL_LOGICAL_PRESENTATION_LETTERBOX))
    {
        std::fprintf(stderr, "%s\n", SDL_GetError());
        return 1;
    }
    GraphicsMenu menu(renderer.get(), path);
    if (check)
    {
        const bool passed = menu.Check(std::strcmp(argv[1], "--check-fallback") == 0);
        std::puts(passed ? "PASS: graphics menu selection and persistence" : "FAIL: graphics menu selection or persistence");
        return passed ? 0 : 1;
    }

    SDL_Event event{};
    do
    {
        menu.Draw();
        SDL_RenderPresent(renderer.get());
    } while (SDL_WaitEvent(&event) && menu.Handle(event));
    return 0;
}
