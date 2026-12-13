// uistate.cpp: Looking up tweaks in the tweak table (FEATS, shared/tweak_defs.h), UI state and data caches
// refreshed from the bridge, toasts and file dialogs.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// FEATURE CATALOG  (friendly names for config feature keys)
// ============================================================
const char* CAT_NAMES[C_COUNT] = { "CPU", "Memory", "Network", "System", "GPU", "Power", "Optimizer" };
const Icon  CAT_ICONS[C_COUNT] = { I_Cpu, I_Memory, I_Network, I_Monitor, I_Zap, I_Plug, I_Box };

const FeatInfo* FindFeat(const std::string& key)
{
    for (auto& f : FEATS) if (key == f.key) return &f;
    return nullptr;
}

std::string FeatName(const std::string& key)
{
    if (const FeatInfo* f = FindFeat(key)) return f->name;
    // Tweaks that are gone still show up in older History entries
    if (key == "cpu_advanced") return "Advanced CPU tuning";
    if (key == "memory_compression_disable") return "Memory compression off";
    return key;
}
// ============================================================
// UI STATE + DATA CACHES
// ============================================================
const int PG_RAIL_TOP = PG_Feedback;
const char* PAGE_NAMES[PG_COUNT] = { "Overview", "Games", "Tweaks", "Detection", "History", "Profiles", "Config", "Output", "Feedback", "About", "Settings"
#ifdef OPTIMIZER_DEV
    , "Dev"
#endif
};
const Icon  PAGE_ICONS[PG_COUNT] = { I_Gauge, I_Gamepad, I_Sliders, I_Radar, I_History, I_Layers, I_File, I_Output, I_Message, I_Info, I_Settings
#ifdef OPTIMIZER_DEV
    , I_Bug
#endif
};
int g_page = PG_Overview;
// First-run tour: rects of the things each step points at, captured while they draw.
ImVec4 g_rail_rects[PG_COUNT];   // sidebar buttons, captured as they draw
ImVec4 g_rect_preset, g_rect_actions, g_rect_title, g_rect_import;   // things on Overview / the title bar
int    g_tour = -1;              // current step, -1 = not running
bool   g_dev_no_tour = false;    // preview harness: keep screenshots clean
bool   g_tw_focus = false;       // Ctrl+F: focus the tweak search box next frame
float g_dev_ov_scroll = -1;    // preview harness: Overview's body scrolled this far (px), -1 = not
bool  g_dev_ov_bottom = false;   // preview harness: the page (or Overview's body) scrolled to the bottom
FILE* g_dev_scroll_log = nullptr;   // preview harness: per-frame scroll trace
std::vector<ImVec4> g_dev_input;      // preview harness: queued (x, y, wheel, _) mouse events
double g_page_at = 0;   // when the current page appeared (entrance animation)

UiStatus g_st;
double   g_st_at = -100;
std::vector<UiPreset> g_presets;
double   g_presets_at = -100;
double   g_games_at = -100;
std::vector<UiSession> g_hist;
UiLifetime g_life;   // all-time totals (g_hist is only the last 50)
static double   g_hist_at = -100;
std::vector<UiLogLine> g_log;
static uint64_t g_log_seq = 0;
bool     g_log_new = false;
std::string g_disc_exe;
bool     g_disc_pending = false;
double   g_disc_at = -100;
float    g_ring_t = 0;       // animated ring fill
bool     g_ring_reset = true;   // sweep the ring up from 0 next time Overview draws
float  g_spark[3][SPARK_N];
int    g_spark_count = 0;
double g_spark_at = -10;
std::vector<UiCheck> g_checks;
double g_checks_at = -100;

void RefreshData(bool force)
{
    const double t = ImGui::GetTime();
    if (force || t - g_st_at > 0.5) { bridge::status(g_st); g_st_at = t; }
    if (force || t - g_presets_at > 2.0) { bridge::presets(g_presets); g_presets_at = t; }
    if (force || ((g_page == PG_Games || g_page == PG_Overview) && t - g_games_at > 2.0)) { bridge::games(g_games); g_games_at = t; }
    if (g_page == PG_Overview && (force || t - g_checks_at > 5.0)) { bridge::system_checks(g_checks); g_checks_at = t; }
    if (t - g_spark_at >= 1.0) {   // graph samples, oldest first
        g_spark_at = t;
        const float v[3] = { (float)g_st.cpu, (float)g_st.mem, (float)g_st.gpu };
        for (int k = 0; k < 3; ++k) {
            if (g_spark_count == SPARK_N) memmove(g_spark[k], g_spark[k] + 1, (SPARK_N - 1) * sizeof(float));
            g_spark[k][g_spark_count == SPARK_N ? SPARK_N - 1 : g_spark_count] = v[k];
        }
        if (g_spark_count < SPARK_N) ++g_spark_count;
    }
    if (force || ((g_page == PG_History || g_page == PG_About || g_page == PG_Overview) && t - g_hist_at > 5.0)) { bridge::history(g_hist); bridge::lifetime(g_life); g_hist_at = t; }
    if (force || t - g_disc_at > 0.5) { g_disc_pending = bridge::pending_discovery(g_disc_exe); g_disc_at = t; }
    std::vector<UiLogLine> fresh;
    bridge::log_since(g_log_seq, fresh);
    if (!fresh.empty()) {
        g_log_seq = fresh.back().seq;
        g_log.insert(g_log.end(), fresh.begin(), fresh.end());
        if (g_log.size() > 3000) g_log.erase(g_log.begin(), g_log.begin() + (g_log.size() - 3000));
        g_log_new = true;
    }
}

UiPreset* FindPreset(const std::string& key)
{
    for (auto& p : g_presets) if (p.key == key) return &p;
    return nullptr;
}

// The preset the global mode points at (what the next game gets)
UiPreset* ActivePreset()
{
    if (UiPreset* p = FindPreset(g_st.mode)) return p;
    if (UiPreset* p = FindPreset("recommended")) return p;
    if (UiPreset* p = FindPreset("balanced")) return p;
    return g_presets.empty() ? nullptr : &g_presets[0];
}

std::string PresetName(const std::string& key)
{
    const UiPreset* p = FindPreset(key);
    if (p) return p->name;
    std::string k = key;   // presets not loaded yet (or since deleted): at least "Balanced", not "balanced"
    if (!k.empty()) k[0] = (char)toupper((unsigned char)k[0]);
    return k;
}

bool PresetFlag(const UiPreset* p, const std::string& key)
{
    if (!p) return false;
    for (auto& f : p->features) if (f.first == key) return f.second;
    return false;
}

int PresetOnCount(const UiPreset& p)
{
    int n = 0;
    for (auto& f : p.features) n += f.second ? 1 : 0;
    return n;
}

bool FeatOn(const std::string& key) { return PresetFlag(ActivePreset(), key); }

void SetFeat(const std::string& key, bool on)
{
    if (UiPreset* p = ActivePreset()) for (auto& f : p->features) if (f.first == key) f.second = on;
    bridge::set_feature(key, on);
    g_presets_at = ImGui::GetTime();   // keep the optimistic value until the next refresh
}

void SelectPreset(const std::string& key)
{
    bridge::set_mode(key);
    g_st.mode = key;
    g_st_at = ImGui::GetTime();
}

// The built-in presets, Recommended (made for this PC) first
int ModeIndex(const std::string& m) { return m == "recommended" ? 0 : m == "safe" ? 1 : m == "balanced" ? 2 : m == "aggressive" ? 3 : -1; }
const char* MODE_KEYS[4] = { "recommended", "safe", "balanced", "aggressive" };
const char* MODE_LABELS[4] = { "Recommended", "Safe", "Balanced", "Aggressive" };
const ImU32 MODE_DOTS[4] = { IM_COL32(242, 196, 92, 255), IM_COL32(126, 214, 166, 255), IM_COL32(138, 180, 255, 255), IM_COL32(242, 112, 107, 255) };

// ---- quitting ----
bool   g_quit_req = false;   // the user asked to quit; overlay until the process ends
double g_quit_at = 0;

void RequestQuit()
{
    if (g_quit_req) return;
    g_quit_req = true;
    g_quit_at = ATime();
    bridge::exit_app();
}

// ============================================================
// NOTICES + FILE DIALOGS
// ============================================================

static std::string g_notice;
static double g_notice_at = -10;
static bool   g_notice_bad = false;

void Notice(const std::string& text, bool bad) { g_notice = text; g_notice_at = ATime(); g_notice_bad = bad; }

void DrawNotice(float W, float H)
{
    const float t = (float)(ATime() - g_notice_at);
    if (g_notice.empty() || t > 3.6f) return;
    const float in = EaseOutCubic(t / 0.25f), out = 1.f - std::clamp((t - 3.2f) / 0.4f, 0.f, 1.f);
    const float a = Anim() ? in * out : 1.f;
    WantFrames(0.1);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 ts = TextSize(Body(), 12.5f, g_notice.c_str());
    const float w = ts.x + 44 * S, h = 38 * S;
    const ImVec2 pa(W * 0.5f - w * 0.5f, H - 24 * S - h + (1.f - (Anim() ? in : 1.f)) * 12 * S);
    dl->AddRectFilled(pa, pa + ImVec2(w, h), Alpha(P.surf2, a), h * 0.5f);
    dl->AddRect(pa, pa + ImVec2(w, h), Alpha(g_notice_bad ? P.danger_line : P.line, a), h * 0.5f, 0, 1.f);
    if (GlowAll()) GlowDot(dl, pa + ImVec2(20 * S, h * 0.5f), 3.5f * S, 6 * S, Alpha(g_notice_bad ? P.danger : P.accent, 0.5f * a));
    dl->AddCircleFilled(pa + ImVec2(20 * S, h * 0.5f), 3.5f * S, Alpha(g_notice_bad ? P.danger : P.accent, a));
    dl->AddText(Body(), 12.5f * FS(), pa + ImVec2(32 * S, (h - ts.y) * 0.5f), Alpha(P.text, a), g_notice.c_str());
}

std::wstring Wide(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    if (!w.empty() && w.back() == 0) w.pop_back();
    return w;
}

static std::string Narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    if (!s.empty() && s.back() == 0) s.pop_back();
    return s;
}

// Windows open/save dialog for preset files. Returns "" when cancelled.
std::wstring PresetFileDialog(bool save, const std::wstring& suggested)
{
    wchar_t buf[MAX_PATH] = {};
    if (!suggested.empty()) wcsncpy_s(buf, suggested.c_str(), _TRUNCATE);
    OPENFILENAMEW ofn{ sizeof(ofn) };
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"Optimizer preset (*.optpreset)\0*.optpreset;*.json\0All files\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"optpreset";
    ofn.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    WantFrames(0.3);   // the dialog ate our frames; catch up smoothly
    return ok ? std::wstring(buf) : std::wstring();
}

std::string FileNameOf(const std::wstring& path)
{
    size_t k = path.find_last_of(L"\\/");
    return Narrow(k == std::wstring::npos ? path : path.substr(k + 1));
}
