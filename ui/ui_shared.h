#pragma once
// ui_shared.h: what the window's files (ui/*.cpp) share. Types and constants used by more
// than one file, then each module's functions and globals that other files use. Anything
// only one file uses stays `static` in that file, so it isn't listed here.
//
// Adding something another file needs: declare it in that module's section below (no
// `static` on its definition). Default arguments go here, not on the definition.

// ============================================================
// SHARED TYPES AND CONSTANTS
// ============================================================
struct Settings {
    std::string theme = "Mint";
    ImVec4 accent = ImVec4(0.431f, 0.906f, 0.784f, 1);   // #6EE7C8
    ImVec4 bg = ImVec4(0.051f, 0.055f, 0.063f, 1);       // #0D0E10
    ImVec4 surface = ImVec4(0.082f, 0.090f, 0.102f, 1);  // #15171A
    ImVec4 text = ImVec4(0.925f, 0.929f, 0.933f, 1);     // #ECEDEE
    ImVec4 warn = ImVec4(0.961f, 0.706f, 0.329f, 1);     // #F5B454
    ImVec4 danger = ImVec4(0.949f, 0.439f, 0.420f, 1);   // #F2706B
    int   font = 0;             // FONT_* index: 0 Sora, 1 JetBrains Mono, 2 Segoe UI, 3 Inter, 4 Geist, 5 Manrope, 6 Outfit
    float scale = 1.0f;         // user UI scale, multiplied with monitor DPI (everything: window, spacing, text)
    float text_scale = 1.0f;    // extra text size on top of the UI scale
    int   win_size = 0;         // 0 default 900x600, 1 large, 2 extra large (more room, same scale)
    int   density = 1;          // 0 compact, 1 comfortable, 2 spacious
    bool  hello = true;         // welcome screen when the window first opens
    bool  tour_done = false;    // the first-run tour has been seen (or skipped)
    bool  rail_labels = false;  // icon rail vs labeled sidebar
    int   rail_contrast = 1;    // sidebar icons and labels: 0 soft (the pre-3.1 look), 1 normal, 2 high
    int   rail_bg = 0;          // sidebar background: 0 the page's, 1 the surface color, 2 rail_color
    ImVec4 rail_color = ImVec4(0.082f, 0.090f, 0.102f, 1);   // #15171A
    float radius = 12.f;
    float ring_thickness = 14.f;
    int   ring_shows = 0;       // 0 tweaks applied, 1 CPU load, 2 memory
    bool  speed_lines = true;
    int   glow = 1;             // 0 off, 1 accents (ring, spinner, slider knob), 2 everywhere
    float glow_strength = 1.0f; // 0.25 .. 2 (brightness, and a little reach)
    bool  animations = true;
    float anim_speed = 1.0f;    // 0.5x (slow, floaty) .. 2x (snappy)
    bool  home_stats = true;
    bool  home_active = true;
    bool  open_on_launch = true;
    bool  notices = true;       // the notice card in the corner (updates, what's new, milestones)
    std::string last_version;   // version the user last saw "what's new" for ("" before 3.1)
    std::vector<std::string> notices_seen;   // notice keys closed or acted on
    bool  seasons = true;       // holiday looks around their dates (Halloween: Oct 24 - Nov 1)
    std::string season_force;   // "" follows the date; a season key ("halloween") shows it now, any time of year
};

struct ThemePreset { const char* name; ImVec4 accent; };

inline const ThemePreset THEMES[] = {
    { "Mint",   ImVec4(0.431f, 0.906f, 0.784f, 1) },
    { "Ice",    ImVec4(0.541f, 0.706f, 1.000f, 1) },
    { "Amber",  ImVec4(0.961f, 0.706f, 0.329f, 1) },
    { "Rose",   ImVec4(0.961f, 0.545f, 0.659f, 1) },
    { "Violet", ImVec4(0.714f, 0.612f, 1.000f, 1) },
    { "Mono",   ImVec4(0.925f, 0.929f, 0.933f, 1) },
};

struct BasePreset { const char* name; ImVec4 bg, surface, text; };

inline const BasePreset BASES[] = {
    { "Carbon", ImVec4(0.051f, 0.055f, 0.063f, 1), ImVec4(0.082f, 0.090f, 0.102f, 1), ImVec4(0.925f, 0.929f, 0.933f, 1) },
    { "Slate",  ImVec4(0.063f, 0.078f, 0.102f, 1), ImVec4(0.090f, 0.114f, 0.145f, 1), ImVec4(0.906f, 0.925f, 0.945f, 1) },
    { "Black",  ImVec4(0.000f, 0.000f, 0.000f, 1), ImVec4(0.055f, 0.055f, 0.060f, 1), ImVec4(0.925f, 0.925f, 0.925f, 1) },
    { "Light",  ImVec4(0.945f, 0.945f, 0.937f, 1), ImVec4(1.000f, 1.000f, 1.000f, 1), ImVec4(0.090f, 0.094f, 0.102f, 1) },
};

static const float TITLE_H = 36;

enum Season { SEASON_NONE, SEASON_HALLOWEEN, SEASON_CHRISTMAS };

struct Palette {
    ImU32 bg, surf, surf2, line, line_soft, text, text2, text3;
    ImU32 accent, accent_soft, on_accent, warn, warn_soft, danger, danger_soft, danger_line;
    ImU32 track_off, knob_off, log_bg, ring_track;
    ImU32 rail_fill, rail_icon, rail_label, rail_label_on, rail_pill;   // sidebar (rail_fill 0: no background)
    ImVec4 v_accent, v_warn, v_danger, v_text, v_text2, v_text3;
};
extern Palette P;

// Every font the UI can use. The index is what config.json "ui.font" stores, so new
// ones only ever get appended. `order` is how the picker lists them.
struct FontChoice { const char* name; const char* note; ImFont* body; ImFont* semi; };

inline const int FONT_ORDER[] = { 0, 3, 4, 5, 6, 2, 1 };

float EaseOutCubic(float t);
float Progress(double start, float dur);
extern float                   S;
void TransformVerts(ImDrawList* dl, int v0, float alpha, ImVec2 off, float scale = 1.f, ImVec2 pivot = ImVec2());
// Fades + slides up everything drawn into the current window while in scope.
struct FadeIn {
    ImDrawList* dl; int v0; float a, dy;
    FadeIn(double start, float dur = 0.30f, float dist = 10.f)
    {
        dl = ImGui::GetWindowDrawList(); v0 = dl->VtxBuffer.Size;
        const float e = EaseOutCubic(Progress(start, dur));
        a = e; dy = (1.f - e) * dist * S;
    }
    ~FadeIn() { if (a < 1.f) TransformVerts(dl, v0, a, ImVec2(0, dy)); }
};

double ATime();
float EaseOutBack(float t);
// Pop-in for a popup/modal window: call right after Begin succeeded. Scales from
// 96% and fades; covers the window's own background (vertex 0 onwards).
struct PopIn {
    ImDrawList* dl; float t, a, sc; ImVec2 pivot;
    PopIn(float dur = 0.22f)
    {
        dl = ImGui::GetWindowDrawList();
        ImGuiStorage* st = ImGui::GetStateStorage();
        const ImGuiID id = ImGui::GetID("##popin");
        if (ImGui::IsWindowAppearing()) st->SetFloat(id, (float)ATime());
        t = Progress(st->GetFloat(id, (float)ATime()), dur);
        a = EaseOutCubic(t);
        sc = 0.96f + 0.04f * EaseOutBack(t);
        pivot = ImGui::GetWindowPos() + ImGui::GetWindowSize() * 0.5f;
    }
    ~PopIn() { if (t < 1.f) TransformVerts(dl, 0, a, ImVec2(), sc, pivot); }
    // A child window (a scrolling list) draws into its own draw list, which the destructor
    // doesn't touch: call this inside the child, before EndChild, so it pops in with the rest.
    void Child() const { if (t < 1.f) TransformVerts(ImGui::GetWindowDrawList(), 0, a, ImVec2(), sc, pivot); }
};

enum Icon {
    I_None, I_Gauge, I_Gamepad, I_Sliders, I_Radar, I_History, I_Output, I_Settings,
    I_Pause, I_Play, I_Revert, I_Minus, I_Close, I_Shield, I_Search, I_Cpu, I_Memory,
    I_Network, I_Monitor, I_Zap, I_Plug, I_Check, I_ChevronDown, I_Plus, I_Trash,
    I_Folder, I_Box, I_Tray, I_Lock, I_Copy, I_Pencil, I_ChevronUp, I_Layers, I_File, I_Info, I_Download, I_Upload,
    I_Message, I_Bug, I_Bulb, I_Heart, I_Send, I_Discord, I_Bell
};

enum BtnKind { B_Secondary, B_Ghost, B_Danger, B_Accent };

// Every tweak's name, text and category come from the one tweak table (3.4), which the engine reads
// for the presets and hardware locks too
#include "../shared/tweak_defs.h"
using FeatInfo = fw::TweakDef;
inline constexpr const auto& FEATS = TWEAKS;

// Sidebar order: the first PG_RAIL_TOP pages stack from the top, the rest sit at the bottom.
enum Page { PG_Overview, PG_Games, PG_Tweaks, PG_Detection, PG_History, PG_Profiles, PG_Config, PG_Output,
            PG_Feedback, PG_About, PG_Settings,
#ifdef OPTIMIZER_DEV
            PG_Dev,   // Dev build only (the Dev configuration defines OPTIMIZER_DEV): testing tools, see page_dev.cpp
#endif
            PG_COUNT };
#ifdef OPTIMIZER_DEV
void PageDev(ImVec2 o, float W);
#endif
extern int g_dev_year, g_dev_month, g_dev_day;   // `dev date` (Dev build); 0 = today
void UiLocalTime(SYSTEMTIME& t);                  // GetLocalTime, unless `dev date` pretends

// Last two minutes of CPU / memory / GPU load, one sample a second, for the Overview graphs
static const int SPARK_N = 120;

void Card(ImVec2 a, ImVec2 b, ImU32 fill = 0, ImU32 border = 0);
ImDrawList* DL();
// A card whose height is only known after its contents are laid out: contents
// draw on channel 1, the card itself is filled in behind them on channel 0.
struct LateCard {
    ImVec2 a; float w;
    LateCard(ImVec2 a_, float w_) : a(a_), w(w_) { DL()->ChannelsSplit(2); DL()->ChannelsSetCurrent(1); }
    float End(float bottom, ImU32 border = 0)
    {
        DL()->ChannelsSetCurrent(0);
        Card(a, ImVec2(a.x + w, bottom), 0, border);
        DL()->ChannelsMerge();
        return bottom - a.y;
    }
};

// Each step shows a page and points at either one of its sidebar buttons or a
// specific control. The sidebar buttons are always on screen, so every page gets
// a step without the tour having to know that page's layout.
enum TourTarget { TT_Rail, TT_Preset, TT_Actions, TT_Title, TT_Import };

struct TourStep {
    int page;              // page to show behind the dim
    TourTarget target;
    int rail;              // which sidebar button, when target is TT_Rail
    const char* title;
    const char* body;
};

// The quick tour, what a new user gets (3.4): just enough to get to playing. Its last step offers
// the full tour. (Before 3.4 the only tour was 12 steps through every page, and its first step
// still named Safe, Balanced and Aggressive, though Recommended is picked for new installs.)
inline const TourStep TOUR_QUICK[] = {
    { PG_Overview, TT_Preset,  0, "Already set up for this PC",
      "Recommended is picked for you: Balanced, adjusted for this PC's hardware, so you can leave it as it is. Safe and Aggressive are here if you ever want less or more." },
    { PG_Games, TT_Import, 0, "Add your games",
      "Import games finds the games you already have on Steam, Epic, GOG, the Xbox app and more, in one go. Or just start a game: Optimizer notices it and offers to add it." },
    { PG_History, TT_Rail, PG_History, "Then just play",
      "Start your game like always. Optimizer tunes Windows while it runs and puts everything back when it closes. History shows each session with your FPS." },
    { PG_Overview, TT_Actions, 0, "Undo it all, any time",
      "Revert all puts every setting back instantly, and Ctrl + Alt + R does the same from inside a game. Pause stops new games being touched." },
    { PG_Overview, TT_Title, 0, "Tray or quit",
      "The tray button hides this window and keeps optimizing in the background. X quits, and puts every setting back first. Want to see every page? Take the full tour." },
};

// The full tour (3.4: offered at the end of the quick one, and by `dev tour full`): every page.
inline const TourStep TOUR_FULL[] = {
    { PG_Overview, TT_Preset,  0, "Pick how hard to push",
      "Recommended is picked for you: Balanced, adjusted for this PC's hardware. Safe and Aggressive do less or more. Whatever is selected here is what your games get, unless a game has its own preset." },
    { PG_Overview, TT_Actions, 0, "Undo it all, any time",
      "While a game runs, Revert all puts every setting back instantly. Ctrl + Alt + R does the same from inside a game, and Pause stops new games being touched." },
    { PG_Games, TT_Rail, PG_Games, "Your games",
      "Games on this list get optimized the moment they start. Import games finds the ones you already have. Each one can use its own preset, be switched off, or force single tweaks on or off." },
    { PG_Tweaks, TT_Rail, PG_Tweaks, "Tweaks and presets",
      "Every tweak lives here, grouped by what it touches. Click a tweak's description to read what it does for performance and what it costs. Built-in presets are read-only, so duplicate one to make it yours." },
    { PG_Detection, TT_Rail, PG_Detection, "Finding new games",
      "Optimizer watches for apps that behave like games (fullscreen, heavy CPU, a graphics API) and offers to add them, so you don't have to add each one by hand." },
    { PG_History, TT_Rail, PG_History, "What happened",
      "Every session is listed with how long you played. Click one to see the preset it used, every tweak that was applied, and whether everything was put back afterwards." },
    { PG_Profiles, TT_Rail, PG_Profiles, "Save your whole setup",
      "A profile is a snapshot of your settings, games and presets in one file. Save one before experimenting, or copy it to another PC." },
    { PG_Config, TT_Rail, PG_Config, "Every setting",
      "The simple view has the switches and sliders: RAM cleaner, timer resolution, which apps get closed and reopened. The Raw JSON view edits the files directly, and checks them before saving." },
    { PG_Output, TT_Rail, PG_Output, "The log",
      "Everything Optimizer does, as it happens, and it's saved to a file too. The box at the bottom takes commands if you like typing." },
    { PG_Feedback, TT_Rail, PG_Feedback, "Tell me what to change",
      "Found a bug, or want something added? Send it from here and it reaches the developer directly." },
    { PG_Overview, TT_Title, 0, "Tray or quit",
      "The tray button hides this window and keeps optimizing in the background. X quits, and puts every setting back first." },
    { PG_Settings, TT_Rail, PG_Settings, "Make it yours",
      "Themes, colors, fonts, window size, density and animations. The welcome screen and this tour can be turned off here too." },
};

// One card at a time, most important first. Each notice is remembered by key in
// ui.notices_seen once it's closed or its button is used, so it never comes back.
struct InboxItem {
    std::string key;      // "upd:3.1", "ms:hours:100", "new:3.1", "sum:<timestamp>|<game>"
    int         kind = 0; // 0 update, 1 milestone, 2 what's new, 3 session summary, 4 tuning, 5 crash, 6 PC froze, 7 news
    std::string title, body, button;
    int         ref = -1; // session summary: its index in g_hist
    std::string exe;      // tuning result: the game
};


// ---- window.cpp: The window itself: UI settings (load / save), DX11 device and swap chain, palette, fonts and...
extern Settings g_set;
std::string ColToHex(const ImVec4& c);
void LoadSettings();
void MarkDirty();
extern HWND                    g_hwnd;
extern ID3D11Device*           g_dev;
extern ID3D11DeviceContext*    g_ctx;
extern IDXGISwapChain*         g_swap;
extern ID3D11RenderTargetView* g_rtv;
extern bool                    g_warp;
extern bool                    g_active;
extern bool                    g_rescale;
extern bool                    g_modal;
extern ImFont* F_mono;
extern ImFont* F_icons;
extern ImFont* F_icons_fill;
double Now();
void   WantFrames(double secs);
extern double        g_amb_until;
void WantSlowFrames(double secs);
void GpuDown();   // releases the graphics device while nothing is on screen (below)
#include "../fork.h"   // the Discord invite, the publisher, the repo
inline const char* DISCORD_INVITE = OPT_DISCORD_INVITE;   // About and Feedback's Discord button ("" hides it)
const ImVec4 HW_ORANGE(0.961f, 0.620f, 0.294f, 1);   // #F59E4B pumpkin
const ImVec4 HW_PURPLE(0.608f, 0.482f, 1.000f, 1);   // #9B7BFF
const ImVec4 XM_RED(0.898f, 0.282f, 0.302f, 1);      // #E5484D Christmas red
const ImVec4 XM_GREEN(0.239f, 0.667f, 0.420f, 1);    // #3DAA6B evergreen
const ImVec4 XM_GOLD(0.949f, 0.757f, 0.306f, 1);     // #F2C14E
const ImVec4 XM_BLUE(0.424f, 0.722f, 1.000f, 1);     // #6CB8FF
ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t);
float Lum(const ImVec4& c);
ImU32 U32(const ImVec4& c);
ImU32 Alpha(ImU32 c, float a);
void BuildPalette();
float Rad(float v = -1);
float D();
float FS();
extern FontChoice g_fonts[7];
ImFont* Body();
ImFont* Semi();
void ApplyStyle();
void ui_hide();

// ---- seasons.cpp: Seasons: which one is on (CurrentSeason, Accent) and their drawing (Halloween, Christmas)
extern Season g_season_secret;
extern bool g_season_block;
Season CurrentSeason();
bool Halloween();
bool Christmas();
const char* SeasonName(Season se);
bool SeasonHappened(Season se);
bool SeasonByDate(Season se);
ImVec4 Accent();
extern bool   g_dev_season_pose;
void DrawSeasonAmbient(float W, float H);
void OverviewSeason(ImVec2 c);   // the ghost / sleigh behind the ring
void StartSeasonBurst(ImVec2 c);
void DrawSeasonBurst();

// ---- widgets.cpp: Drawing building blocks: text and shape helpers, animation (Ease / Spring / Progress), icons...
ImVec2 TextSize(ImFont* f, float px, const char* s, const char* e = nullptr);
void Txt(ImFont* f, float px, ImVec2 pos, ImU32 col, const char* s, const char* e = nullptr);
void TxtClip(ImFont* f, float px, ImVec2 pos, ImU32 col, const std::string& s, float max_w);
ImVec2 NumSize(ImFont* f, float px, const char* s);
void NumTxt(ImFont* f, float px, ImVec2 pos, ImU32 col, const char* s);
void NumCenter(ImFont* f, float px, float cx, float y, ImU32 col, const char* s);
bool Hit(const char* id, ImVec2 p, ImVec2 size, bool* hov = nullptr, bool* held = nullptr);
extern std::string g_tip_text;
extern float       g_tip_alpha;
extern bool        g_dev_tip;
void Tip(const char* text);
bool  Anim();
float Dt();
float Ease(ImGuiID id, float target, float rate = 14.f, float eps = 0.001f, bool slow = false);   // slow: ~30 fps is enough
float Spring(ImGuiID id, float target, float stiffness = 520.f, float damping = 34.f, float* vel_out = nullptr);
float HoverT(const char* key, bool on, float rate = 22.f);
ImU32 LerpCol(ImU32 a, ImU32 b, float t);
void DrawIcon(Icon ic, ImVec2 center, float size_px, ImU32 col);
void DrawIconOn(ImDrawList* dl, Icon ic, ImVec2 center, float size_px, ImU32 col);
extern bool g_dev_icon_sheet;
void DrawLogo(ImVec2 c, float size_px, ImU32 col);
bool GlowAll();
ImU32 GlowCol(ImU32 col, float a);
void GlowArc(ImDrawList* dl, ImVec2 c, float r, float a0, float a1, float core, float spread, ImU32 col);
void GlowDot(ImDrawList* dl, ImVec2 c, float core, float spread, ImU32 col);
void GlowRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float spread, ImU32 col);
void ShadowRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float spread, ImU32 col);
void GlowLine(ImDrawList* dl, const ImVec2* pts, int n, float core, float spread, ImU32 col);
float BtnWidth(const char* label, Icon ic, const char* kbd, float px = 13);
bool Btn(const char* id, ImVec2 p, float h, const char* label, BtnKind k,
    Icon ic = I_None, const char* kbd = nullptr, float w = 0, float px = 13);
extern ImGuiID g_shake_id;
extern int g_tw_view;
extern bool g_rec_why;
extern bool g_stutter_open_req;   // a game's "Why does it still stutter?" window   // Tweaks page: the Recommended preset's reasons are open   // Tweaks page: 0 While playing (presets), 1 Always on
extern double  g_shake_at;
void ToggleVisual(ImGuiID id, ImVec2 p, bool on, float hover_t, bool locked = false);
bool Toggle(const char* id, ImVec2 p, bool* v, bool locked = false);
bool Segmented(const char* id, ImVec2 p, float w, float h, const char* const* items, int n,
    int* sel, const ImU32* dots = nullptr, float px = 12.5f);
bool Chip(const char* id, ImVec2 p, const char* label, const char* count, bool on, float* out_w = nullptr);
bool Slider(const char* id, ImVec2 p, float w, float* v, float lo, float hi, float step, bool* released = nullptr);
extern ImGuiWindow* g_page_win;
extern float        g_popup_need;
extern std::string g_dev_dd;
extern bool        g_dev_dd_now;
bool Dropdown(const char* id, ImVec2 p, float w, float h, const char* const* items, int n, int* sel);
extern bool g_dev_open_fonts;
bool FontPicker(const char* id, ImVec2 p, float w, float h, int* sel);
bool Swatch(const char* id, ImVec2 p, ImVec4* col);
extern float RowTextW;
extern ImU32 RowCapCol;
ImVec2 Row(ImVec2 p, float w, float h, const char* label, const char* caption, bool last,
    ImU32 label_col = 0, const char* note = nullptr, ImU32 note_col = 0);
void Label(ImVec2 p, const char* s);
std::string Clock(int secs);
std::string Duration(int secs);
std::string Lower(std::string s);
std::string ExeStem(const std::string& exe);
extern std::vector<UiGame> g_games;
std::string GameName(const std::string& exe);
std::string ShortGpu(std::string s);
std::string ShortCpu(std::string s);
void BlurRelease();
void BlurDisc(ImVec2 c, float r, float sigma);

// ---- uistate.cpp: The feature catalog (FEATS: every tweak's name, text and category), UI state and data caches...
extern const char* CAT_NAMES[C_COUNT];
extern const Icon  CAT_ICONS[C_COUNT];
const FeatInfo* FindFeat(const std::string& key);
std::string FeatName(const std::string& key);
extern const int PG_RAIL_TOP;
extern const char* PAGE_NAMES[PG_COUNT];
extern const Icon  PAGE_ICONS[PG_COUNT];
extern int g_page;
extern ImVec4 g_rail_rects[PG_COUNT];
extern ImVec4 g_rect_preset, g_rect_actions, g_rect_title, g_rect_import;
extern int    g_tour;
extern bool   g_dev_no_tour;
extern bool   g_tw_focus;
extern bool  g_dev_ov_bottom;
extern float g_dev_ov_scroll;
void UiDevTweaksCat(int c);   // preview: the Tweaks page filtered to one category
extern std::string g_dev_keepmenu;   // preview: a tweak row's right-click menu opened
extern FILE* g_dev_scroll_log;
extern std::vector<ImVec4> g_dev_input;
extern double g_page_at;
extern UiStatus g_st;
extern double   g_st_at;
extern std::vector<UiPreset> g_presets;
extern double   g_presets_at;
extern double   g_games_at;
extern std::vector<UiSession> g_hist;
extern UiLifetime g_life;
extern std::vector<UiLogLine> g_log;
extern bool     g_log_new;
extern std::string g_disc_exe;
extern bool     g_disc_pending;
extern double   g_disc_at;
extern float    g_ring_t;
extern bool     g_ring_reset;
extern float  g_spark[3][SPARK_N];
extern int    g_spark_count;
extern double g_spark_at;
extern std::vector<UiCheck> g_checks;
extern double g_checks_at;
void RefreshData(bool force = false);
UiPreset* FindPreset(const std::string& key);
UiPreset* ActivePreset();
std::string PresetName(const std::string& key);
bool PresetFlag(const UiPreset* p, const std::string& key);
int PresetOnCount(const UiPreset& p);
bool FeatOn(const std::string& key);
void SetFeat(const std::string& key, bool on);
void SelectPreset(const std::string& key);
int ModeIndex(const std::string& m);
extern const char* MODE_KEYS[4];   // recommended, safe, balanced, aggressive
extern const char* MODE_LABELS[4];
extern const ImU32 MODE_DOTS[4];
extern bool   g_quit_req;
extern double g_quit_at;
void RequestQuit();
void Notice(const std::string& text, bool bad = false);
void DrawNotice(float W, float H);
std::wstring Wide(const std::string& s);
std::wstring PresetFileDialog(bool save, const std::wstring& suggested = L"");
std::string FileNameOf(const std::wstring& path);

// ---- frame.cpp: Each frame's outer parts: title bar, sidebar rail, the root that lays out the page, tooltip card...
float RailWidth();
extern bool g_dev_hide_in_frame;
void DrawRoot();

// ---- overlays.cpp: Things drawn over the page: new-game discovery modal, quit overlay, welcome ring, first-run tour...
void StartTour(bool full = false);   // the quick tour, or the full one
int TourCount();                     // steps in the tour that's running
const TourStep& TourStepAt(int i);
void OpenDiscovery();
void DrawDiscovery();
void DrawQuitOverlay(float W, float H);
extern bool   g_hello_pending;
void DrawHello(float W, float H);
extern double g_tour_at;
extern bool g_tour_full;
void DrawTour(float W, float H);
void IbAdd(InboxItem it);
extern std::vector<InboxItem> g_ib;
extern int    g_ib_cur;
extern double g_ib_ready_at;
extern double g_ib_at;
extern float  g_ib_dist;
extern double g_ib_out_at;
extern bool   g_ib_built;
extern bool   g_ib_dev;
extern bool   g_ib_replay;
InboxItem IbSessionCard(const UiSession& s, int index);
void DrawInbox(float W, float H);
extern bool g_dev_letter;
void OpenLetter();
void DrawLetterButton(float x_right);   // Christmas Day's envelope, in the title bar
float DrawNewsButton(float x_right);    // the bell in the title bar (returns its width)
void DrawNewsMenu(float W);
void OpenNewsMenu();
extern float g_title_hot_w;             // how much of the title bar, from the right, is buttons (not drag area)
void DrawLetter();

// ---- page_overview.cpp: Overview page: ring, stat cards, your games, this week, system checks.
void PageHeader(ImVec2 o, const char* title, const char* sub);
void CenterText(ImFont* f, float px, float cx, float y, ImU32 col, const char* s);
time_t ParseCtime(const std::string& ts);
void PageOverview(ImVec2 o, float W, float H);

// ---- page_tweaks.cpp: Tweaks page: presets strip and editor, categories, tweak rows.
bool IsTweak(const FeatInfo& f);
const char* BlockedWhy(const std::string& key);
extern std::set<std::string> g_tw_open;
void PageTweaks(ImVec2 o, float W);

// ---- page_games.cpp: Games page: game list, rename, per-game settings modal, import.
void GameIcon(const UiGame& g, ImVec2 a, float size, bool dim);   // Games page section
extern std::map<std::string, ID3D11ShaderResourceView*> g_icon_cache;
extern std::string g_rename_exe;
extern bool        g_rename_focus;
void OpenGameSettings(const UiGame& g);
extern bool g_imp_open_req;
void PageGames(ImVec2 o, float W);

// ---- page_detection.cpp: Detection page.
void PageDetection(ImVec2 o, float W);

// ---- page_history.cpp: History page: tiles, by game (with the FPS trend), sessions.
extern std::set<int> g_hist_open;
bool PresetDelta(const UiSession& s, std::string& other, int& n, double& d_avg, double& d_low);
extern std::set<std::string> g_hist_game_open;
void PageHistory(ImVec2 o, float W);

// ---- page_output.cpp: Output page: log view, command box, and the window-side dev commands.
bool UiDevCommand(const std::string& line);   // dev commands for the window (below)
void PageOutput(ImVec2 o, float W, float H);
extern bool g_dev_fps;

// ---- page_settings.cpp: Settings page: Appearance, Layout, Behavior, Advanced.
extern int g_set_tab;
void PageSettings(ImVec2 o, float W);

// ---- page_files.cpp: Profiles and Config pages, plus the card and chip helpers they share.
float CenterWrap(ImFont* f, float px, const std::string& text, float cx, float y, float width, ImU32 col);
std::string Trimmed(const char* s);
extern double g_profs_at;
void PageProfiles(ImVec2 o, float W);
extern int  g_cfg_view;
extern int  g_raw_loaded;
extern double g_lists_at;
void PageConfig(ImVec2 o, float W);

// ---- page_feedback.cpp: Feedback page.
extern std::string g_fb_text;
void PageFeedback(ImVec2 o, float W);

// ---- page_about.cpp: About page: version, updates, release notes, how it works.
extern bool g_about_notes;
void PageAbout(ImVec2 o, float W);
void CheckConfigEpoch();
