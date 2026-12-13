// window.cpp: The window itself: UI settings (load / save), DX11 device and swap chain, palette, fonts and
// style, the window procedure and size, and the public ui_* API (ui.h) incl. the frame loop.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// SETTINGS  (persisted as config.json "ui")
// ============================================================
Settings g_set;
static bool     g_set_dirty = false;
static double   g_set_dirty_at = 0;

std::string ColToHex(const ImVec4& c)
{
    char b[8];
    snprintf(b, sizeof(b), "#%02X%02X%02X",
        (int)std::lround(c.x * 255), (int)std::lround(c.y * 255), (int)std::lround(c.z * 255));
    return b;
}

static bool HexToCol(const std::string& s, ImVec4& out)
{
    std::string h = (!s.empty() && s[0] == '#') ? s.substr(1) : s;
    if (h.size() != 6) return false;
    for (char ch : h) if (!isxdigit((unsigned char)ch)) return false;
    unsigned v = std::stoul(h, nullptr, 16);
    out = ImVec4(((v >> 16) & 0xFF) / 255.f, ((v >> 8) & 0xFF) / 255.f, (v & 0xFF) / 255.f, 1);
    return true;
}

void LoadSettings()
{
    json j = json::parse(bridge::ui_settings(), nullptr, false);
    if (!j.is_object()) return;
    auto col = [&](const char* k, ImVec4& c) {
        if (j.contains(k) && j[k].is_string()) HexToCol(j[k].get<std::string>(), c);
    };
    auto num = [&](const char* k, float& v, float lo, float hi) {
        if (j.contains(k) && j[k].is_number()) v = std::clamp(j[k].get<float>(), lo, hi);
    };
    auto flag = [&](const char* k, bool& v) {
        if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>();
    };
    if (j.contains("theme") && j["theme"].is_string()) g_set.theme = j["theme"].get<std::string>();
    col("accent", g_set.accent); col("bg", g_set.bg); col("surface", g_set.surface);
    col("text", g_set.text); col("warn", g_set.warn); col("danger", g_set.danger);
    if (j.contains("font") && j["font"].is_number_integer()) g_set.font = std::clamp(j["font"].get<int>(), 0, 6);
    if (j.contains("ring_shows") && j["ring_shows"].is_number_integer()) g_set.ring_shows = std::clamp(j["ring_shows"].get<int>(), 0, 2);
    num("scale", g_set.scale, 0.75f, 1.75f);
    num("text_scale", g_set.text_scale, 0.85f, 1.3f);
    if (j.contains("win_size") && j["win_size"].is_number_integer()) g_set.win_size = std::clamp(j["win_size"].get<int>(), 0, 2);
    if (j.contains("density") && j["density"].is_number_integer()) g_set.density = std::clamp(j["density"].get<int>(), 0, 2);
    else if (j.contains("compact") && j["compact"].is_boolean()) g_set.density = j["compact"].get<bool>() ? 0 : 1;   // pre-3.0 setting
    flag("hello", g_set.hello); flag("tour_done", g_set.tour_done);
    num("radius", g_set.radius, 0.f, 20.f);
    num("ring_thickness", g_set.ring_thickness, 6.f, 24.f);
    num("anim_speed", g_set.anim_speed, 0.5f, 2.f);
    if (j.contains("glow") && j["glow"].is_number_integer()) g_set.glow = std::clamp(j["glow"].get<int>(), 0, 2);
    num("glow_strength", g_set.glow_strength, 0.25f, 2.f);
    flag("rail_labels", g_set.rail_labels);
    if (j.contains("rail_contrast") && j["rail_contrast"].is_number_integer()) g_set.rail_contrast = std::clamp(j["rail_contrast"].get<int>(), 0, 2);
    if (j.contains("rail_bg") && j["rail_bg"].is_number_integer()) g_set.rail_bg = std::clamp(j["rail_bg"].get<int>(), 0, 2);
    col("rail_color", g_set.rail_color);
    flag("speed_lines", g_set.speed_lines); flag("animations", g_set.animations);
    flag("home_stats", g_set.home_stats); flag("home_active", g_set.home_active);
    flag("open_on_launch", g_set.open_on_launch);
    flag("notices", g_set.notices);
    flag("seasons", g_set.seasons);
    if (j.contains("season_force") && j["season_force"].is_string()) g_set.season_force = j["season_force"].get<std::string>();
    if (j.contains("last_version") && j["last_version"].is_string()) g_set.last_version = j["last_version"].get<std::string>();
    g_set.notices_seen.clear();
    if (j.contains("notices_seen") && j["notices_seen"].is_array())
        for (auto& k : j["notices_seen"]) if (k.is_string()) g_set.notices_seen.push_back(k.get<std::string>());
}

static void SaveSettings()
{
    json j;
    j["theme"] = g_set.theme;
    j["accent"] = ColToHex(g_set.accent); j["bg"] = ColToHex(g_set.bg);
    j["surface"] = ColToHex(g_set.surface); j["text"] = ColToHex(g_set.text);
    j["warn"] = ColToHex(g_set.warn); j["danger"] = ColToHex(g_set.danger);
    j["font"] = g_set.font; j["scale"] = g_set.scale; j["text_scale"] = g_set.text_scale;
    j["win_size"] = g_set.win_size; j["density"] = g_set.density; j["hello"] = g_set.hello; j["tour_done"] = g_set.tour_done;
    j["rail_labels"] = g_set.rail_labels; j["radius"] = g_set.radius;
    j["rail_contrast"] = g_set.rail_contrast; j["rail_bg"] = g_set.rail_bg; j["rail_color"] = ColToHex(g_set.rail_color);
    j["ring_thickness"] = g_set.ring_thickness; j["ring_shows"] = g_set.ring_shows;
    j["speed_lines"] = g_set.speed_lines; j["animations"] = g_set.animations;
    j["anim_speed"] = g_set.anim_speed;
    j["glow"] = g_set.glow; j["glow_strength"] = g_set.glow_strength;
    j["home_stats"] = g_set.home_stats; j["home_active"] = g_set.home_active;
    j["open_on_launch"] = g_set.open_on_launch;
    j["notices"] = g_set.notices; j["last_version"] = g_set.last_version; j["notices_seen"] = g_set.notices_seen;
    j["seasons"] = g_set.seasons; j["season_force"] = g_set.season_force;
    bridge::save_ui_settings(j.dump());
}

void MarkDirty() { g_set_dirty = true; g_set_dirty_at = ImGui::GetTime(); }

// ============================================================
// WINDOW / DX11 STATE
// ============================================================

HWND                    g_hwnd = nullptr;
ID3D11Device*           g_dev = nullptr;
ID3D11DeviceContext*    g_ctx = nullptr;
IDXGISwapChain*         g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
static bool                    g_visible = false;
bool                    g_warp = false;         // no GPU driver: software rendering (WARP)
bool                    g_active = false;       // window has focus
static bool                    g_dev_keep_active = false;   // preview --show focused: measure as if focused
static double                  g_fast_until = 0;       // render at full rate until then
static float                   g_dpi = 1.f;            // monitor DPI scale
float                   S = 1.f;                // total scale = DPI * user scale
bool                    g_rescale = false;      // apply size/scale change next frame
bool                    g_modal = false;        // a modal is open (titlebar stops dragging)
static std::wstring            g_capture_path;

static ImFont* F_ui = nullptr;
static ImFont* F_semi = nullptr;
ImFont* F_mono = nullptr;
// Window size before scaling. Bigger sizes give pages more room; the UI scale stays the same.
static float BaseW() { static const float w[3] = { 900, 1040, 1180 }; return w[std::clamp(g_set.win_size, 0, 2)]; }
static float BaseH() { static const float h[3] = { 600, 690, 780 }; return h[std::clamp(g_set.win_size, 0, 2)]; }

double Now() { return (double)GetTickCount64() / 1000.0; }
void   WantFrames(double secs) { g_fast_until = std::max(g_fast_until, Now() + secs); }
double        g_amb_until = 0;   // slow motion (seasonal ambient, the Live ripple, gliding numbers) wants ~30 fps until then
// Motion that reads the same at 30 fps (a slow ripple, numbers stepping between readings)
// asks for this instead of WantFrames, so a 240 Hz monitor doesn't redraw 240 times a second for it.
void   WantSlowFrames(double secs) { g_amb_until = std::max(g_amb_until, Now() + secs); }
static LARGE_INTEGER g_frame_qpc{};     // when the last frame started

// Timer waits land on exact times, not the next 15.6 ms scheduler tick (Win10 1803+;
// older builds fall back to a normal timer).
static HANDLE HiResTimer()
{
    static HANDLE t = [] {
        HANDLE h = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
        return h ? h : CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    }();
    return t;
}

static void CreateRTV()
{
    ID3D11Texture2D* bb = nullptr;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&bb))) && bb) {
        g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
        bb->Release();
    }
}
static void DestroyRTV() { if (g_rtv) { g_rtv->Release(); g_rtv = nullptr; } }

static bool InitDX11(HWND hw)
{
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hw;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;   // Win10+
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &fl, &g_ctx);
    if (FAILED(hr)) {   // no GPU driver / RDP: fall back to WARP software rendering
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
            levels, 2, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &fl, &g_ctx);
        g_warp = SUCCEEDED(hr);
    }
    else g_warp = false;
    if (FAILED(hr)) return false;
    // One queued frame: Present(1) then paces animation to the monitor's refresh
    // (60, 144, 240 Hz...) with the lowest input lag, instead of a fixed 16 ms sleep.
    IDXGIDevice1* dxgi = nullptr;
    if (SUCCEEDED(g_dev->QueryInterface(IID_PPV_ARGS(&dxgi))) && dxgi) { dxgi->SetMaximumFrameLatency(1); dxgi->Release(); }
    CreateRTV();
    return true;
}

static void ShutdownDX11()
{
    DestroyRTV();
    if (g_swap) { g_swap->Release(); g_swap = nullptr; }
    if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
    if (g_dev) { g_dev->Release(); g_dev = nullptr; }
}
Palette P;


// ============================================================
// PALETTE  (derived from the settings every frame)
// ============================================================
ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, 1);
}
float Lum(const ImVec4& c) { return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; }
ImU32 U32(const ImVec4& c) { return ImGui::ColorConvertFloat4ToU32(c); }
ImU32 Alpha(ImU32 c, float a)
{
    ImVec4 v = ImGui::ColorConvertU32ToFloat4(c); v.w *= a; return ImGui::ColorConvertFloat4ToU32(v);
}

void BuildPalette()
{
    const Settings& s = g_set;
    const bool light = Lum(s.bg) > 0.5f;
    P.bg = U32(s.bg);
    P.surf = U32(s.surface);
    P.surf2 = U32(Mix(s.surface, s.text, light ? 0.06f : 0.045f));
    P.line = U32(Mix(s.surface, s.text, light ? 0.13f : 0.08f));
    P.line_soft = U32(Mix(s.surface, s.text, light ? 0.08f : 0.045f));
    P.v_text = s.text;
    P.v_text2 = Mix(s.text, s.bg, 0.30f);
    P.v_text3 = Mix(s.text, s.bg, 0.47f);
    P.text = U32(P.v_text); P.text2 = U32(P.v_text2); P.text3 = U32(P.v_text3);
    const ImVec4 acc = Accent();
    P.v_accent = acc; P.accent = U32(acc);
    P.accent_soft = U32(Mix(s.surface, acc, 0.16f));
    P.on_accent = Lum(acc) > 0.45f ? IM_COL32(13, 14, 16, 255) : IM_COL32(255, 255, 255, 255);
    P.v_warn = s.warn; P.warn = U32(s.warn); P.warn_soft = U32(Mix(s.surface, s.warn, 0.15f));
    P.v_danger = s.danger; P.danger = U32(s.danger);
    P.danger_soft = U32(Mix(s.bg, s.danger, 0.13f));
    P.danger_line = U32(Mix(s.bg, s.danger, 0.38f));
    P.track_off = U32(Mix(s.surface, s.text, light ? 0.18f : 0.12f));
    P.knob_off = U32(Mix(s.text, s.bg, 0.40f));
    P.log_bg = U32(Mix(s.bg, light ? ImVec4(1, 1, 1, 1) : ImVec4(0, 0, 0, 1), 0.25f));
    // the ring's empty track: surf2 is all but invisible on a light background
    P.ring_track = light ? U32(Mix(s.surface, s.text, 0.13f)) : P.surf2;

    // Sidebar: its own background if chosen, and icon / label contrast. A custom color
    // too close to the text color gets black or white text instead, so it stays readable.
    const ImVec4 rfill = s.rail_bg == 1 ? s.surface : s.rail_bg == 2 ? s.rail_color : s.bg;
    ImVec4 rtext = s.text;
    if (std::fabs(Lum(rfill) - Lum(rtext)) < 0.4f)
        rtext = Lum(rfill) > 0.5f ? ImVec4(0.09f, 0.094f, 0.102f, 1) : ImVec4(0.925f, 0.929f, 0.933f, 1);
    static const float icon_k[3] = { 0.47f, 0.34f, 0.18f }, label_k[3] = { 0.30f, 0.20f, 0.08f };
    const int rc = std::clamp(s.rail_contrast, 0, 2);
    P.rail_fill = s.rail_bg == 0 ? 0 : U32(rfill);
    P.rail_icon = U32(Mix(rtext, rfill, icon_k[rc]));
    P.rail_label = U32(Mix(rtext, rfill, label_k[rc]));
    P.rail_label_on = U32(rtext);
    P.rail_pill = s.rail_bg == 0 ? P.surf2 : U32(Mix(rfill, rtext, Lum(rfill) > 0.5f ? 0.07f : 0.08f));
}

float Rad(float v) { return std::min(v < 0 ? g_set.radius : v, g_set.radius) * S; }
float D() { static const float k[3] = { 0.84f, 1.f, 1.16f }; return k[std::clamp(g_set.density, 0, 2)]; }   // vertical rhythm: compact / comfortable / spacious
float FS() { return S * g_set.text_scale; }   // pixel scale for text (UI scale x text size)

// ============================================================
// FONTS + STYLE
// ============================================================

static std::string FontsDir()
{
    char dir[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_FONTS, nullptr, 0, dir);
    return dir;
}

// ImGui 1.92 rasterizes glyphs on demand at the exact pixel size in use, so every
// font stays sharp at any UI scale / DPI (no pre-baked atlas sizes to blur).
// A Windows font file, memory-mapped once for the life of the process. Segoe UI is
// merged in behind every embedded face (12 of them); reading the file each time kept
// ~13 MB of identical copies. A mapped view is one shared, read-only copy (the same
// pages the system already has cached), so it costs next to nothing.
static void* MapFontFile(const std::string& path, int& size)
{
    static std::map<std::string, std::pair<void*, int>> maps;
    if (auto it = maps.find(path); it != maps.end()) { size = it->second.second; return it->second.first; }
    void* view = nullptr;
    size = 0;
    HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER len{};
        if (GetFileSizeEx(f, &len) && len.QuadPart > 0 && len.QuadPart < (64LL << 20)) {
            if (HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
                view = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
                CloseHandle(m);   // the view keeps the mapping alive
                if (view) size = (int)len.QuadPart;
            }
        }
        CloseHandle(f);
    }
    maps[path] = { view, size };
    return view;
}

static ImFont* TryFont(const std::string& dir, std::initializer_list<const char*> names, bool merge = false)
{
    ImGuiIO& io = ImGui::GetIO();
    for (const char* n : names) {
        int size = 0;
        if (void* data = MapFontFile(dir + "\\" + n, size)) {
            ImFontConfig cfg; cfg.OversampleH = 2; cfg.PixelSnapH = false; cfg.MergeMode = merge;
            cfg.FontDataOwnedByAtlas = false;   // borrowed from the mapping, never copied
            if (ImFont* f = io.Fonts->AddFontFromMemoryTTF(data, size, 13.0f, &cfg)) return f;
        }
    }
    return nullptr;
}

// Font embedded as an RCDATA resource (see optimizer.rc). The resource memory lives
// as long as the module, so the atlas borrows it instead of copying.
static ImFont* ResFont(int id)
{
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC r = FindResourceW(mod, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10) /* RT_RCDATA, wide in any build */);
    if (!r) return nullptr;
    HGLOBAL h = LoadResource(mod, r);
    void* data = h ? LockResource(h) : nullptr;
    const DWORD size = SizeofResource(mod, r);
    if (!data || !size) return nullptr;
    ImFontConfig cfg; cfg.OversampleH = 2; cfg.PixelSnapH = false; cfg.FontDataOwnedByAtlas = false;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(data, (int)size, 13.0f, &cfg);
}

static ImFont* F_mono_semi = nullptr;
ImFont* F_icons = nullptr;        // Phosphor Icons, the glyphs DrawIcon draws
ImFont* F_icons_fill = nullptr;   // the filled weight, for the Discord logo (solid, like the real one)
static ImFont* F_sys = nullptr;
static ImFont* F_sys_semi = nullptr;
FontChoice g_fonts[7] = {
    { "Sora",           "Geometric, the default" },
    { "JetBrains Mono", "Monospaced, every letter the same width" },
    { "Segoe UI",       "Windows' own font" },
    { "Inter",          "Neutral, very readable when small" },
    { "Geist",          "Crisp and technical" },
    { "Manrope",        "Rounded and friendly" },
    { "Outfit",         "Airy and minimal" },
};

static void LoadFonts()
{
    const std::string dir = FontsDir();
    ImGuiIO& io = ImGui::GetIO();
    // Each embedded face gets Segoe UI merged in behind it, so characters the
    // Latin subsets lack (accented game names, symbols) still render.
    auto embedded = [&](int id, std::initializer_list<const char*> fallback) {
        ImFont* f = ResFont(id);
        if (f) TryFont(dir, fallback, true);
        return f;
    };
    F_ui = embedded(IDR_FONT_SORA, { "segoeui.ttf" });
    F_semi = embedded(IDR_FONT_SORA_SEMI, { "seguisb.ttf", "segoeuib.ttf" });
    F_mono = embedded(IDR_FONT_MONO, { "segoeui.ttf" });
    F_mono_semi = embedded(IDR_FONT_MONO_SEMI, { "seguisb.ttf", "segoeuib.ttf" });
    F_sys = TryFont(dir, { "segoeui.ttf" });
    F_sys_semi = TryFont(dir, { "seguisb.ttf", "segoeuib.ttf" });
    if (!F_sys) F_sys = io.Fonts->AddFontDefault();
    if (!F_sys_semi) F_sys_semi = F_sys;
    if (!F_ui) F_ui = F_sys;
    if (!F_semi) F_semi = F_sys_semi;
    if (!F_mono) F_mono = TryFont(dir, { "CascadiaMono.ttf", "consola.ttf" });
    if (!F_mono) F_mono = F_sys;
    if (!F_mono_semi) F_mono_semi = F_mono;
    auto pair = [&](int idx, int reg, int semi) {
        g_fonts[idx].body = embedded(reg, { "segoeui.ttf" });
        g_fonts[idx].semi = embedded(semi, { "seguisb.ttf", "segoeuib.ttf" });
        if (!g_fonts[idx].body) g_fonts[idx].body = F_ui;
        if (!g_fonts[idx].semi) g_fonts[idx].semi = g_fonts[idx].body;
    };
    g_fonts[0].body = F_ui;   g_fonts[0].semi = F_semi;
    g_fonts[1].body = F_mono; g_fonts[1].semi = F_mono_semi;
    g_fonts[2].body = F_sys;  g_fonts[2].semi = F_sys_semi;
    pair(3, IDR_FONT_INTER, IDR_FONT_INTER_SEMI);
    pair(4, IDR_FONT_GEIST, IDR_FONT_GEIST_SEMI);
    pair(5, IDR_FONT_MANROPE, IDR_FONT_MANROPE_SEMI);
    pair(6, IDR_FONT_OUTFIT, IDR_FONT_OUTFIT_SEMI);
    F_icons = ResFont(IDR_ICONS);
    F_icons_fill = ResFont(IDR_ICONS_FILL);
    io.FontDefault = F_ui;
}


ImFont* Body() { const FontChoice& f = g_fonts[std::clamp(g_set.font, 0, 6)]; return f.body ? f.body : F_ui; }
ImFont* Semi() { const FontChoice& f = g_fonts[std::clamp(g_set.font, 0, 6)]; return f.semi ? f.semi : F_semi; }

void ApplyStyle()
{
    ImGuiStyle st;
    ImGui::StyleColorsDark(&st);
    st.WindowPadding = ImVec2(0, 0);
    st.WindowRounding = 0; st.ChildRounding = 0; st.PopupRounding = 10; st.FrameRounding = 8;
    st.ScrollbarRounding = 6; st.GrabRounding = 6;
    st.WindowBorderSize = 0; st.ChildBorderSize = 0; st.PopupBorderSize = 1; st.FrameBorderSize = 0;
    st.ItemSpacing = ImVec2(8, 6); st.FramePadding = ImVec2(10, 7);
    st.ScrollbarSize = 8;
    st.ScaleAllSizes(S);
    st.HoverDelayNormal = 1.0f;   // tooltips wait until you've paused on something (see Tip)
    st.FontSizeBase = 13.0f;
    st.FontScaleDpi = S;
    st.FontScaleMain = g_set.text_scale;   // ImGui-drawn text (inputs, lists) follows Text size too
    ImVec4* c = st.Colors;
    const ImVec4 bg = g_set.bg, surf = g_set.surface, txt = g_set.text, acc = Accent();
    c[ImGuiCol_Text] = txt;
    c[ImGuiCol_TextDisabled] = Mix(txt, bg, 0.47f);
    c[ImGuiCol_WindowBg] = bg;
    c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = Mix(surf, txt, 0.03f);
    c[ImGuiCol_Border] = Mix(surf, txt, 0.10f);
    c[ImGuiCol_FrameBg] = Mix(bg, surf, 0.6f);
    c[ImGuiCol_FrameBgHovered] = Mix(surf, txt, 0.05f);
    c[ImGuiCol_FrameBgActive] = Mix(surf, txt, 0.08f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = Mix(surf, txt, 0.14f);
    c[ImGuiCol_ScrollbarGrabHovered] = Mix(surf, txt, 0.22f);
    c[ImGuiCol_ScrollbarGrabActive] = acc;
    c[ImGuiCol_TextSelectedBg] = ImVec4(acc.x, acc.y, acc.z, 0.30f);
    c[ImGuiCol_NavCursor] = acc;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.55f);
    c[ImGuiCol_Header] = Mix(surf, txt, 0.06f);
    c[ImGuiCol_HeaderHovered] = Mix(surf, txt, 0.09f);
    c[ImGuiCol_HeaderActive] = Mix(surf, acc, 0.20f);
    c[ImGuiCol_Button] = Mix(surf, txt, 0.06f);
    c[ImGuiCol_ButtonHovered] = Mix(surf, txt, 0.10f);
    c[ImGuiCol_ButtonActive] = Mix(surf, acc, 0.25f);
    c[ImGuiCol_CheckMark] = acc;
    c[ImGuiCol_SliderGrab] = acc;
    c[ImGuiCol_SliderGrabActive] = acc;
    ImGui::GetStyle() = st;
}

// ============================================================
// WINDOW PROC + SIZE
// ============================================================

static void ApplyWindowSize(bool recenter)
{
    if (!g_hwnd) return;
    S = g_dpi * g_set.scale;
    RECT rc; GetWindowRect(g_hwnd, &rc);
    {   // never bigger than the screen: shrink the scale until the window fits the work area
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
        const float fit = std::min((mi.rcWork.right - mi.rcWork.left) * 0.96f / BaseW(), (mi.rcWork.bottom - mi.rcWork.top) * 0.96f / BaseH());
        if (S > fit) S = fit;
    }
    const int w = (int)std::lround(BaseW() * S), h = (int)std::lround(BaseH() * S);
    int x = rc.left, y = rc.top;
    if (recenter) {
        HMONITOR mon = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{ sizeof(mi) };
        GetMonitorInfoW(mon, &mi);
        x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2;
        y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2;
    }
    else {   // keep the window centered on where it was
        x = (rc.left + rc.right) / 2 - w / 2;
        y = (rc.top + rc.bottom) / 2 - h / 2;
    }
    SetWindowPos(g_hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    ApplyStyle();
}

static LRESULT WINAPI WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if ((msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR)
        WantFrames(0.25);
    if (ImGui::GetCurrentContext() && ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp) return 0;   // client area covers the whole window (custom title bar)
        break;
    case WM_NCACTIVATE:
        return DefWindowProcW(hwnd, msg, wp, -1);   // don't repaint a system frame
    case WM_NCHITTEST: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &p);
        RECT rc; GetClientRect(hwnd, &rc);
        // the title bar drags the window, except where its buttons are (window buttons, the news bell, the envelope)
        const LONG hot = (LONG)std::max(138.f * S, g_title_hot_w);
        if (!g_modal && p.y >= 0 && p.y < (LONG)(TITLE_H * S) && p.x < rc.right - hot) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED) { GpuDown(); return 0; }   // nothing to draw until it's restored
        if (g_dev) {
            DestroyRTV();
            g_swap->ResizeBuffers(0, (UINT)LOWORD(lp), (UINT)HIWORD(lp), DXGI_FORMAT_UNKNOWN, 0);
            CreateRTV();
        }
        return 0;
    case WM_DPICHANGED:
        g_dpi = HIWORD(wp) / 96.f;
        g_rescale = true;
        return 0;
    case WM_ACTIVATE:
        g_active = LOWORD(wp) != WA_INACTIVE || g_dev_keep_active;
        WantFrames(0.3);
        break;
    case WM_CLOSE:   // X, Alt+F4, taskbar "Close window": all mean quit (the tray button hides)
        RequestQuit();
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xfff0) == SC_KEYMENU) return 0;
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================
// PUBLIC API
// ============================================================

bool ui_create(HINSTANCE inst, bool show_now)
{
    ImGui_ImplWin32_EnableDpiAwareness();
    LoadSettings();

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APPICON));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"OptimizerUI";
    RegisterClassExW(&wc);

    POINT origin{ 0, 0 };
    g_dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY));
    S = g_dpi * g_set.scale;
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"Optimizer",
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        0, 0, (int)(BaseW() * S), (int)(BaseH() * S), nullptr, nullptr, inst, nullptr);
    if (!g_hwnd) return false;

    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    int corners = 2;   // DWMWCP_ROUND (Windows 11; ignored on 10)
    DwmSetWindowAttribute(g_hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corners, sizeof(corners));
    MARGINS m{ 0, 0, 0, 1 };   // keeps the DWM drop shadow on a frameless window
    DwmExtendFrameIntoClientArea(g_hwnd, &m);
    SetWindowPos(g_hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);

    // Taskbar / Alt-Tab / title icons at this monitor's DPI (the .ico has 16-256 px images,
    // so Windows picks a real one instead of stretching the 32 px default)
    {
        const int big_px = (int)std::lround(GetSystemMetrics(SM_CXICON) * g_dpi), small_px = (int)std::lround(GetSystemMetrics(SM_CXSMICON) * g_dpi);
        if (HICON hb = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, big_px, big_px, LR_DEFAULTCOLOR))
            SendMessageW(g_hwnd, WM_SETICON, ICON_BIG, (LPARAM)hb);
        if (HICON hs = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, small_px, small_px, LR_DEFAULTCOLOR))
            SendMessageW(g_hwnd, WM_SETICON, ICON_SMALL, (LPARAM)hs);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui_ImplWin32_Init(g_hwnd);
    LoadFonts();   // CPU side only; the graphics device comes up with the first frame (GpuUp)
    ApplyWindowSize(true);
    if (show_now) ui_show();
    return true;
}

// ---- graphics device only while the window is on screen ----
// Hidden in the tray (how it sits while you play) or minimized, the window draws
// nothing, so it holds nothing: the D3D device, swap chain, font texture and game
// icons are released and the freed pages go back to Windows. The first frame after
// it reappears builds them again (ImGui re-uploads its font texture by itself).
static bool GpuUp()
{
    if (g_dev) return true;
    if (!g_hwnd || !InitDX11(g_hwnd)) return false;
    ImGui_ImplDX11_Init(g_dev, g_ctx);
    return true;
}

// Hide and minimize usually come from inside a frame (the title bar buttons), and the
// rest of that frame still renders and presents. So while a frame is running, the
// release waits for it to finish; tearing the device down mid-frame crashed the app.
static bool g_in_frame = false;
static bool g_gpu_down_pending = false;

void GpuDown()
{
    if (g_in_frame) { g_gpu_down_pending = true; return; }
    if (!g_dev) return;
    for (auto& kv : g_icon_cache) if (kv.second) kv.second->Release();
    g_icon_cache.clear();
    BlurRelease();
    ImGui_ImplDX11_Shutdown();
    ShutdownDX11();
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);   // hand the freed pages back now
}

void ui_show()
{
    if (!g_hwnd) return;
    static bool first = true;   // the first time the window appears, say hello
    if (first) { first = false; g_hello_pending = g_set.hello; }
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    else ShowWindow(g_hwnd, SW_SHOW);
    SetForegroundWindow(g_hwnd);
    g_visible = true;
    bridge::news_poke();   // check for news now if it's been a while
    WantFrames(0.6);
}

void ui_hide()
{
    if (!g_hwnd) return;
    ShowWindow(g_hwnd, SW_HIDE);
    g_visible = false;
    if (g_set_dirty) { SaveSettings(); g_set_dirty = false; }
    GpuDown();
}

void ui_toggle() { if (ui_visible()) ui_hide(); else ui_show(); }
bool ui_visible() { return g_hwnd && g_visible && !IsIconic(g_hwnd); }

void ui_wait()
{
    // While something moves, don't sleep at all: Present(1) with a one-frame queue
    // blocks until the next vblank, so frames land exactly on the monitor's refresh.
    if (Now() < g_fast_until) return;
    if (Now() < g_amb_until) {
        // Seasonal ambient motion (embers, bats): 30 fps is plenty. A plain timeout
        // rounds up to the 15.6 ms scheduler tick (frames 31 or 47 ms apart, visibly
        // uneven), so wait on the high-resolution timer, still waking for input.
        LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f);
        const double left = 33.3 - (double)(q.QuadPart - g_frame_qpc.QuadPart) * 1000.0 / (double)f.QuadPart;
        if (left <= 0.5) return;
        HANDLE timer = HiResTimer();
        LARGE_INTEGER due; due.QuadPart = -(LONGLONG)(left * 10000.0);   // relative, 100 ns units
        if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
            MsgWaitForMultipleObjectsEx(1, &timer, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            return;
        }
        MsgWaitForMultipleObjectsEx(0, nullptr, (DWORD)left, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        return;
    }
    MsgWaitForMultipleObjectsEx(0, nullptr, g_active ? 100 : 400, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
}

static void DoCapture()
{
    ID3D11Texture2D* bb = nullptr;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&bb))) || !bb) return;
    D3D11_TEXTURE2D_DESC d; bb->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &st)) && st) {
        g_ctx->CopyResource(st, bb);
        D3D11_MAPPED_SUBRESOURCE mp;
        if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &mp))) {
            std::ofstream f(g_capture_path, std::ios::binary);
            BITMAPFILEHEADER fh{}; BITMAPINFOHEADER ih{};
            const DWORD row = d.Width * 4, size = row * d.Height;
            fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih); fh.bfSize = fh.bfOffBits + size;
            ih.biSize = sizeof(ih); ih.biWidth = (LONG)d.Width; ih.biHeight = -(LONG)d.Height;
            ih.biPlanes = 1; ih.biBitCount = 32; ih.biCompression = BI_RGB; ih.biSizeImage = size;
            f.write((const char*)&fh, sizeof(fh)); f.write((const char*)&ih, sizeof(ih));
            std::vector<unsigned char> line(row);
            for (UINT yy = 0; yy < d.Height; ++yy) {
                const unsigned char* src = (const unsigned char*)mp.pData + yy * mp.RowPitch;
                for (UINT xx = 0; xx < d.Width; ++xx) {   // RGBA -> BGRA
                    line[xx * 4 + 0] = src[xx * 4 + 2]; line[xx * 4 + 1] = src[xx * 4 + 1];
                    line[xx * 4 + 2] = src[xx * 4 + 0]; line[xx * 4 + 3] = 255;
                }
                f.write((const char*)line.data(), row);
            }
            g_ctx->Unmap(st, 0);
        }
        st->Release();
    }
    bb->Release();
}

static unsigned g_dev_fast = 0, g_dev_occluded = 0;   // preview --measure: why frames happen
static double   g_dev_present_ms = 0;
void ui_dev_stats(unsigned& fast, unsigned& occluded, double& present_ms) { fast = g_dev_fast; occluded = g_dev_occluded; present_ms = g_dev_present_ms; }
void ui_dev_atlas(int& w, int& h, int& textures) { ImTextureData* t = ImGui::GetIO().Fonts->TexData; w = t ? t->Width : 0; h = t ? t->Height : 0; textures = ImGui::GetPlatformIO().Textures.Size; }

void ui_frame()
{
    if (!g_hwnd || !g_visible) return;
    if (!GpuUp()) return;
    QueryPerformanceCounter(&g_frame_qpc);
    g_in_frame = true;
    if (g_rescale) { g_rescale = false; ApplyWindowSize(false); }
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    for (auto& e : g_dev_input) { ImGui::GetIO().AddMousePosEvent(e.x, e.y); if (e.z != 0) ImGui::GetIO().AddMouseWheelEvent(0, e.z); }
    g_dev_input.clear();
    ImGui::NewFrame();
    // Enter or the arrow keys in a text box count as keyboard navigation, which outlines the
    // focused item in the accent color. A text box being typed in already shows its caret, so
    // that outline was just a second box inside the command box (and the search / rename fields).
    if (ImGui::GetIO().WantTextInput) ImGui::SetNavCursorVisible(false);
    RefreshData();
    DrawRoot();
    ImGui::Render();
    const ImVec4 bg = g_set.bg;
    const float clear[4] = { bg.x, bg.y, bg.z, 1.f };
    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
    g_ctx->ClearRenderTargetView(g_rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (!g_capture_path.empty()) { DoCapture(); g_capture_path.clear(); }
    {
        // Present(1) should wait for the next screen refresh, but a driver setting can
        // force vsync off ("Wait for vertical refresh: always off"), and a covered window
        // doesn't wait either. Then every animating frame ran thousands of times a second
        // and burned a whole CPU core. So: if Present came back early, wait for the next
        // desktop composition (DwmFlush lines up with the refresh), and as a last resort
        // never draw faster than ~400 fps. That last wait uses a high-resolution timer:
        // Sleep(1) really sleeps a whole 15.6 ms timer tick, and on a 240 Hz screen it
        // turned every few frames into a 16 ms stall (visible as choppy motion).
        static LARGE_INTEGER last{};
        LARGE_INTEGER q0, q1, qf; QueryPerformanceCounter(&q0); QueryPerformanceFrequency(&qf);
        const HRESULT hr = g_swap->Present(1, 0);
        QueryPerformanceCounter(&q1);
        const double present_ms = (q1.QuadPart - q0.QuadPart) * 1000.0 / qf.QuadPart;
        if (present_ms < 1.0) DwmFlush();
        QueryPerformanceCounter(&q1);
        const double since_ms = last.QuadPart ? (q1.QuadPart - last.QuadPart) * 1000.0 / qf.QuadPart : 1000.0;
        if (since_ms < 2.5) {
            const HANDLE timer = HiResTimer();
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)((2.5 - since_ms) * 10000.0);   // relative, 100 ns units
            if (timer && SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 10);
        }
        QueryPerformanceCounter(&last);
        g_dev_present_ms += present_ms;
        if (hr == DXGI_STATUS_OCCLUDED) ++g_dev_occluded;
        if (Now() < g_fast_until) ++g_dev_fast;
    }
    if (g_set_dirty && ImGui::GetTime() - g_set_dirty_at > 0.6) { SaveSettings(); g_set_dirty = false; }
    g_in_frame = false;
    if (g_gpu_down_pending) { g_gpu_down_pending = false; if (!ui_visible()) GpuDown(); }
}

bool ui_capture_bmp(const wchar_t* path) { g_capture_path = path ? path : L""; return g_hwnd != nullptr; }

void ui_destroy()
{
    if (!g_hwnd) return;
    if (g_set_dirty) { SaveSettings(); g_set_dirty = false; }
    GpuDown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    DestroyWindow(g_hwnd);
    g_hwnd = nullptr;
    g_visible = false;
}

// ---- dev hooks for the preview harness ----
void ui_dev_set_page(int page) { if (page >= 0 && page < PG_COUNT) g_page = page; }
void ui_dev_set_settings_tab(int tab) { g_set_tab = std::clamp(tab, 0, 3); g_cfg_view = std::clamp(tab, 0, 1); g_tw_view = std::clamp(tab, 0, 1); }   // --tab: Settings tab, Config view or Tweaks view
void ui_dev_force_visible() { g_visible = true; }
void ui_dev_set_dpi(float dpi) { g_dpi = dpi > 0 ? dpi : 1.f; g_rescale = true; }
void ui_dev_hello() { g_hello_pending = true; }
void ui_dev_fill_graphs()   // screenshots render faster than the 1 s sampling: give the graphs some history
{
    for (int i = 0; i < SPARK_N; ++i) {
        g_spark[0][i] = 30 + 14 * std::sin(i * 0.21f) + 6 * std::sin(i * 0.67f);
        g_spark[1][i] = 40 + 3 * std::sin(i * 0.05f);
        g_spark[2][i] = 60 + 20 * std::sin(i * 0.33f);
    }
    g_spark_count = SPARK_N;
    g_spark_at = 1e9;
}
// preview: "gameset:<exe>" opens a game's settings, "hist:<n>" opens history row n, "fonts" the font list
void ui_dev_open(const char* what)
{
    std::string w = what;
    if (w.rfind("gameset:", 0) == 0) { bridge::games(g_games); g_games_at = 1e9; for (auto& g : g_games) if (g.exe == w.substr(8)) OpenGameSettings(g); }
    else if (w.rfind("hist:", 0) == 0) g_hist_open.insert(atoi(w.c_str() + 5));
    else if (w == "fonts") g_dev_open_fonts = true;
    else if (w == "bottom") g_dev_ov_bottom = true;
    else if (w.rfind("keepmenu:", 0) == 0) g_dev_keepmenu = w.substr(9);   // preview: a row's right-click menu
    else if (w.rfind("twcat:", 0) == 0) UiDevTweaksCat(atoi(w.c_str() + 6));   // preview: one tweak category
    else if (w.rfind("ovscroll:", 0) == 0) g_dev_ov_scroll = (float)atof(w.c_str() + 9);   // preview: Overview scrolled partway
    else if (w.rfind("dd:", 0) == 0) g_dev_dd = w.substr(3);
    else if (w == "inbox") g_ib_dev = true;
    else if (w == "why") g_rec_why = true;
    else if (w.rfind("stutter:", 0) == 0) {   // a game's settings with its stutter window open
        bridge::games(g_games); g_games_at = 1e9;
        for (auto& g : g_games) if (g.exe == w.substr(8)) OpenGameSettings(g);
        g_stutter_open_req = true;
    }
    else if (w == "tip") g_dev_tip = true;
    else if (w == "icons") g_dev_icon_sheet = true;   // every icon in a grid
    else if (w.rfind("trend:", 0) == 0) { g_page = PG_History; g_hist_game_open.insert(w.substr(6)); }   // History > By game, that game opened
    else if (w == "focused") g_dev_keep_active = g_active = true;
    else if (w == "halloween") { g_season_secret = SEASON_HALLOWEEN; g_dev_season_pose = true; }   // with a bat and the ghost in view
    else if (w == "letter") g_dev_letter = true;   // Christmas Day's envelope, any day
    else if (w == "newsmenu") OpenNewsMenu();   // the title bar's news menu, open
    else if (w == "letteropen") { g_dev_letter = true; OpenLetter(); }
    else if (w == "christmas") { g_season_secret = SEASON_CHRISTMAS; g_dev_season_pose = true; }   // with the sleigh in view
    else if (w == "fbtext") g_fb_text = "The ring on the Overview page stutters for a second whenever a game starts, and then it's fine. It happens every time with cs2 and sometimes with Rust. Also it would be cool if the tray icon showed the FPS when you hover it.";
    else if (w == "import") { g_page = PG_Games; g_imp_open_req = true; }
    else if (w == "hidenow") g_dev_hide_in_frame = true;
    else if (w.rfind("rename:", 0) == 0) { g_rename_exe = w.substr(7); g_rename_focus = true; }
}
void ui_dev_tour(int step) { g_dev_no_tour = step < 0; if (step >= 0) { g_tour_full = step >= 100; g_tour = std::min(step % 100, TourCount() - 1); g_tour_at = -10; } }
void ui_dev_set_animations(bool on) { g_set.animations = on; }   // screenshots want the settled frame
void ui_dev_open_tweak(const char* key) { g_tw_open.insert(key); }
void ui_dev_command(const char* line) { if (!UiDevCommand(line)) bridge::submit_input(line); }   // as if typed on Output
void ui_dev_scroll_log(const wchar_t* path) { _wfopen_s(&g_dev_scroll_log, path, L"w"); }
void ui_dev_mouse(float x, float y, float wheel) { g_dev_input.push_back(ImVec4(x, y, wheel, 0)); }
