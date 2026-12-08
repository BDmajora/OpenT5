#include "sdl_video.h"

#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_log.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>

namespace
{
// A small JSON reader: enough for kwinoutputconfig.json (objects, arrays, strings, numbers, true/false/null).
struct Json
{
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    double number = 0;
    bool boolean = false;
    std::string text;
    std::vector<Json> items;
    std::map<std::string, Json> members;

    const Json *Get(const char *key) const
    {
        if (type != Object)
            return nullptr;
        const auto it = members.find(key);
        return it == members.end() ? nullptr : &it->second;
    }
    int Int(int fallback = 0) const { return type == Number ? static_cast<int>(number) : fallback; }
};

class JsonParser
{
public:
    explicit JsonParser(const std::string &s) : s_(s) {}

    bool Parse(Json &out)
    {
        if (!Value(out, 0))
            return false;
        Space();
        return pos_ == s_.size();
    }

private:
    const std::string &s_;
    size_t pos_ = 0;

    void Space()
    {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_])))
            ++pos_;
    }
    bool Literal(const char *word)
    {
        const size_t n = strlen(word);
        if (s_.compare(pos_, n, word) != 0)
            return false;
        pos_ += n;
        return true;
    }
    bool StringValue(std::string &out)
    {
        if (pos_ >= s_.size() || s_[pos_] != '"')
            return false;
        ++pos_;
        while (pos_ < s_.size() && s_[pos_] != '"')
        {
            char c = s_[pos_++];
            if (c == '\\')
            {
                if (pos_ >= s_.size())
                    return false;
                c = s_[pos_++];
                switch (c)
                {
                case 'n': c = '\n'; break;
                case 't': c = '\t'; break;
                case 'r': c = '\r'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'u':
                    // connector names are ASCII; keep anything else as '?'
                    if (pos_ + 4 > s_.size())
                        return false;
                    pos_ += 4;
                    c = '?';
                    break;
                default: break; // '"', '\\', '/'
                }
            }
            out += c;
        }
        if (pos_ >= s_.size())
            return false;
        ++pos_;
        return true;
    }
    bool Value(Json &out, int depth)
    {
        if (depth > 64)
            return false;
        Space();
        if (pos_ >= s_.size())
            return false;
        const char c = s_[pos_];
        if (c == '{')
        {
            out.type = Json::Object;
            ++pos_;
            Space();
            if (pos_ < s_.size() && s_[pos_] == '}')
            {
                ++pos_;
                return true;
            }
            for (;;)
            {
                Space();
                std::string key;
                if (!StringValue(key))
                    return false;
                Space();
                if (pos_ >= s_.size() || s_[pos_++] != ':')
                    return false;
                if (!Value(out.members[key], depth + 1))
                    return false;
                Space();
                if (pos_ >= s_.size())
                    return false;
                if (s_[pos_] == ',')
                {
                    ++pos_;
                    continue;
                }
                if (s_[pos_++] != '}')
                    return false;
                return true;
            }
        }
        if (c == '[')
        {
            out.type = Json::Array;
            ++pos_;
            Space();
            if (pos_ < s_.size() && s_[pos_] == ']')
            {
                ++pos_;
                return true;
            }
            for (;;)
            {
                out.items.emplace_back();
                if (!Value(out.items.back(), depth + 1))
                    return false;
                Space();
                if (pos_ >= s_.size())
                    return false;
                if (s_[pos_] == ',')
                {
                    ++pos_;
                    continue;
                }
                if (s_[pos_++] != ']')
                    return false;
                return true;
            }
        }
        if (c == '"')
        {
            out.type = Json::String;
            return StringValue(out.text);
        }
        if (Literal("true"))
        {
            out.type = Json::Bool;
            out.boolean = true;
            return true;
        }
        if (Literal("false"))
        {
            out.type = Json::Bool;
            return true;
        }
        if (Literal("null"))
            return true;
        const char *begin = s_.c_str() + pos_;
        char *end = nullptr;
        out.number = strtod(begin, &end);
        if (end == begin)
            return false;
        out.type = Json::Number;
        pos_ += static_cast<size_t>(end - begin);
        return true;
    }
};

const Json *Section(const Json &root, const char *name)
{
    if (root.type != Json::Array)
        return nullptr;
    for (const Json &section : root.items)
        if (const Json *n = section.Get("name"); n && n->type == Json::String && n->text == name)
            if (const Json *data = section.Get("data"); data && data->type == Json::Array)
                return data;
    return nullptr;
}

std::string ReadFile(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

std::string KwinOutputConfigPath()
{
    if (const char *config = getenv("XDG_CONFIG_HOME"); config && *config)
        return std::string(config) + "/kwinoutputconfig.json";
    if (const char *home = getenv("HOME"); home && *home)
        return std::string(home) + "/.config/kwinoutputconfig.json";
    return {};
}

std::vector<SDL_Point> DisplayPositions()
{
    std::vector<SDL_Point> positions;
    int count = 0;
    if (SDL_DisplayID *ids = SDL_GetDisplays(&count))
    {
        for (int i = 0; i < count; ++i)
        {
            SDL_Rect bounds;
            if (SDL_GetDisplayBounds(ids[i], &bounds))
                positions.push_back({bounds.x, bounds.y});
        }
        SDL_free(ids);
    }
    return positions;
}

bool PrimaryAt(int x, int y)
{
    SDL_Rect bounds;
    return SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &bounds) && bounds.x == x && bounds.y == y;
}

std::once_flag g_videoOnce;
bool g_videoStarted = false;

void StartVideoOnce()
{
    g_videoStarted = SDL_WasInit(SDL_INIT_VIDEO) != 0 || SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (!g_videoStarted)
        return;
    const char *driver = SDL_GetCurrentVideoDriver();
    if (!driver || strcmp(driver, "wayland") != 0 || SDL_GetHint(SDL_HINT_VIDEO_DISPLAY_PRIORITY))
        return;
    const std::string path = KwinOutputConfigPath();
    if (path.empty())
        return;
    const auto outputs = sdl_video_detail::KdeOutputsFor(ReadFile(path), DisplayPositions());
    if (outputs.empty() || PrimaryAt(outputs.front().x, outputs.front().y))
        return;
    // SDL reads the display order when the video subsystem starts.
    const std::string hint = sdl_video_detail::PriorityHint(outputs);
    SDL_SetHint(SDL_HINT_VIDEO_DISPLAY_PRIORITY, hint.c_str());
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    g_videoStarted = SDL_InitSubSystem(SDL_INIT_VIDEO);
    SDL_Log("Display order from KDE: %s (main monitor %s)", hint.c_str(),
        g_videoStarted && PrimaryAt(outputs.front().x, outputs.front().y) ? "found" : "not found");
}
} // namespace

namespace sdl_video_detail
{
std::vector<KdeOutput> KdeOutputsFor(const std::string &text, const std::vector<SDL_Point> &positions)
{
    Json root;
    if (text.empty() || positions.empty() || !JsonParser(text).Parse(root))
        return {};
    const Json *outputs = Section(root, "outputs");
    const Json *setups = Section(root, "setups");
    if (!outputs || !setups)
        return {};
    std::multiset<std::pair<int, int>> wanted;
    for (const SDL_Point &p : positions)
        wanted.insert({p.x, p.y});
    // the last matching setup: KWin appends the newest one
    for (auto setup = setups->items.rbegin(); setup != setups->items.rend(); ++setup)
    {
        const Json *list = setup->Get("outputs");
        if (!list || list->type != Json::Array)
            continue;
        std::vector<KdeOutput> result;
        std::multiset<std::pair<int, int>> found;
        bool valid = true;
        for (const Json &entry : list->items)
        {
            const Json *enabled = entry.Get("enabled");
            if (enabled && enabled->type == Json::Bool && !enabled->boolean)
                continue;
            const Json *index = entry.Get("outputIndex");
            const Json *position = entry.Get("position");
            const Json *priority = entry.Get("priority");
            const int i = index ? index->Int(-1) : -1;
            if (i < 0 || i >= static_cast<int>(outputs->items.size()) || !position || !priority)
            {
                valid = false;
                break;
            }
            const Json *connector = outputs->items[static_cast<size_t>(i)].Get("connectorName");
            const Json *x = position->Get("x");
            const Json *y = position->Get("y");
            if (!connector || connector->type != Json::String || connector->text.empty() || !x || !y)
            {
                valid = false;
                break;
            }
            KdeOutput output;
            output.connector = connector->text;
            output.x = x->Int();
            output.y = y->Int();
            output.priority = priority->Int();
            found.insert({output.x, output.y});
            result.push_back(std::move(output));
        }
        if (!valid || found != wanted)
            continue;
        std::stable_sort(result.begin(), result.end(),
            [](const KdeOutput &a, const KdeOutput &b) { return a.priority < b.priority; });
        return result;
    }
    return {};
}

std::string PriorityHint(const std::vector<KdeOutput> &outputs)
{
    std::string hint;
    for (const KdeOutput &output : outputs)
    {
        if (!hint.empty())
            hint += ',';
        hint += output.connector;
    }
    return hint;
}
} // namespace sdl_video_detail

bool Sys_StartSdlVideo()
{
    std::call_once(g_videoOnce, StartVideoOnce);
    return g_videoStarted && SDL_WasInit(SDL_INIT_VIDEO) != 0;
}

SDL_DisplayID Sys_SdlGameDisplay(int monitor)
{
    if (!Sys_StartSdlVideo())
        return 0;
    SDL_DisplayID display = 0;
    int count = 0;
    if (SDL_DisplayID *ids = SDL_GetDisplays(&count))
    {
        if (monitor > 0 && monitor <= count)
            display = ids[monitor - 1];
        SDL_free(ids);
    }
    return display ? display : SDL_GetPrimaryDisplay();
}
