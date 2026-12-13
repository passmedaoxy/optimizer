// page_games.cpp: Games page: game list, rename, per-game settings modal, import.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: GAMES
// ============================================================

static char g_add_exe[128] = {};
static int  g_add_mode = 0;   // MODE_KEYS: Recommended
static int  g_add_launcher = 1;
static std::string g_remove_armed;
static double g_remove_armed_at = 0;
static const char* LAUNCHERS[] = { "None", "Steam", "Epic", "EA", "Ubisoft", "Battle.net", "GOG" };
static const char* LAUNCHER_KEYS[] = { "none", "steam", "epic", "ea", "ubisoft", "battlenet", "gog" };

// ---- game icons (pulled from the exe, cached as textures) ----
std::map<std::string, ID3D11ShaderResourceView*> g_icon_cache;

static ID3D11ShaderResourceView* ExeIcon(const std::string& path)
{
    if (path.empty() || !g_dev) return nullptr;
    auto it = g_icon_cache.find(path);
    if (it != g_icon_cache.end()) return it->second;
    ID3D11ShaderResourceView* srv = nullptr;
    HICON ic = nullptr;
    if (SHDefExtractIconW(Wide(path).c_str(), 0, 0, &ic, nullptr, MAKELONG(64, 16)) != S_OK) ic = nullptr;
    if (ic) {
        ICONINFO ii{};
        if (GetIconInfo(ic, &ii) && ii.hbmColor) {
            BITMAP bm{};
            GetObject(ii.hbmColor, sizeof(bm), &bm);
            const int w = bm.bmWidth, h = bm.bmHeight;
            std::vector<uint32_t> px((size_t)w * h), mask((size_t)w * h);
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;   // top-down
            bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
            HDC dc = GetDC(nullptr);
            const bool ok = w > 0 && h > 0 && GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS) == h;
            bool has_alpha = false;
            for (uint32_t v : px) if (v >> 24) { has_alpha = true; break; }
            if (ok && !has_alpha && ii.hbmMask && GetDIBits(dc, ii.hbmMask, 0, h, mask.data(), &bi, DIB_RGB_COLORS) == h)
                for (size_t i = 0; i < px.size(); ++i) px[i] |= (mask[i] & 0xFFFFFF) ? 0u : 0xFF000000u;   // old icons: alpha from the mask
            ReleaseDC(nullptr, dc);
            if (ok) {
                for (auto& v : px) v = (v & 0xFF00FF00u) | ((v & 0xFFu) << 16) | ((v >> 16) & 0xFFu);   // BGRA -> RGBA
                D3D11_TEXTURE2D_DESC td{};
                td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA sd{ px.data(), (UINT)(w * 4), 0 };
                ID3D11Texture2D* tex = nullptr;
                if (SUCCEEDED(g_dev->CreateTexture2D(&td, &sd, &tex)) && tex) {
                    g_dev->CreateShaderResourceView(tex, nullptr, &srv);
                    tex->Release();
                }
            }
        }
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        DestroyIcon(ic);
    }
    g_icon_cache[path] = srv;   // failures are cached too (nullptr), so a missing exe isn't retried every frame
    return srv;
}

// Game tile: the exe's own icon once we know where it lives, a gamepad until then.
void GameIcon(const UiGame& g, ImVec2 a, float size, bool dim)
{
    DL()->AddRectFilled(a, a + ImVec2(size, size), P.surf2, 8 * S);
    if (ID3D11ShaderResourceView* srv = ExeIcon(g.path)) {
        const float pad = 4 * S;
        DL()->AddImageRounded((ImTextureID)(intptr_t)srv, a + ImVec2(pad, pad), a + ImVec2(size - pad, size - pad),
            ImVec2(0, 0), ImVec2(1, 1), dim ? IM_COL32(255, 255, 255, 110) : IM_COL32_WHITE, 5 * S);
    }
    else DrawIcon(I_Gamepad, a + ImVec2(size * 0.5f, size * 0.5f), 15, dim ? P.text3 : P.text2);
}

// ---- renaming a game ----
std::string g_rename_exe;         // game being renamed inline on the Games page
bool        g_rename_focus = false;

// Text box for a game's display name. Saves on Enter or when it loses focus (Esc undoes).
// Returns true on the frame editing ends.
static bool GameNameField(const char* id, const UiGame& g, ImVec2 p, float w, ImFont* f, float px, bool focus, float pad_y = 5.f)
{
    static std::unordered_map<ImGuiID, std::array<char, 64>> bufs;
    const ImGuiID iid = ImGui::GetID(id);
    auto& buf = bufs[iid];
    if (ImGui::GetActiveID() != iid) strncpy_s(buf.data(), buf.size(), g.name.c_str(), _TRUNCATE);
    ImGui::SetCursorScreenPos(p);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(P.surf2));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8 * S, pad_y * S));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Rad(8));
    ImGui::PushFont(f, px);
    ImGui::SetNextItemWidth(w);
    if (focus) ImGui::SetKeyboardFocusHere();
    const std::string hint = ExeStem(g.exe);
    const bool enter = ImGui::InputTextWithHint(id, hint.c_str(), buf.data(), buf.size(),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
    const bool done = enter || ImGui::IsItemDeactivated();
    ImGui::PopFont();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    if (done) {
        std::string nm = buf.data();
        while (!nm.empty() && isspace((unsigned char)nm.back())) nm.pop_back();
        while (!nm.empty() && isspace((unsigned char)nm.front())) nm.erase(nm.begin());
        if (_stricmp(nm.c_str(), hint.c_str()) == 0) nm.clear();   // typing the exe name back = no custom name
        if (nm != g.name) {
            const std::string exe = g.exe;
            bridge::set_game_name(exe, nm);
            for (auto& x : g_games) if (x.exe == exe) x.name = nm;
            g_games_at = ImGui::GetTime();
        }
    }
    return done;
}

// ---- per-game settings modal ----
static std::string g_gs_exe;
static bool g_gs_open_req = false;
static UiFlags g_gs_over;

void OpenGameSettings(const UiGame& g)
{
    g_gs_exe = g.exe;
    g_gs_open_req = true;
    bridge::game_overrides(g.exe, g_gs_over);
}

// ---- "Why does it still stutter?" ----
// Some stutter comes from the game, the connection or the hardware, and no Windows setting
// fixes it. Saying so beats letting people think Optimizer is broken (or turning on every
// tweak chasing it). One general list for every game: nothing game-specific in here.
struct StutterCause { const char* title; const char* text; };
static const StutterCause STUTTER_CAUSES[] = {
    { "Shader compiling",
      "Many games build their shaders while you play, especially after a game or graphics driver update, so the first minutes "
      "(or the first rounds on each map) can hitch. It settles down once they're built." },
    { "Loading and streaming",
      "Games load maps, models and effects from disk, and open-world games load the world as you move. Hitches while that "
      "happens come from the disk and the game's engine; an SSD helps." },
    { "Your connection and the server",
      "In online games, packet loss, jitter or a busy server make other players and shots stutter even when your FPS is fine. "
      "Many games can show your connection quality on screen, which tells you if this is the cause." },
    { "An uncapped frame rate",
      "Running far above your monitor's refresh rate makes frame times swing, which can feel stuttery. A frame cap, in the game "
      "or your graphics driver, often gives steadier frames." },
    { "Running out of video memory",
      "Texture settings too high for your graphics card's memory make it swap data in and out, which shows up as sudden hitches. "
      "Lowering textures one step usually fixes it." },
    { "Overlays and recording",
      "Discord, Steam, NVIDIA and AMD overlays, and background recording, add work to every frame. Turning them off for a game "
      "can help." },
    { "The CPU and RAM",
      "Some games lean hard on the CPU and memory. RAM running below its rated speed (System checks warns about it) or a CPU "
      "that's overheating causes stutter that no setting can fix." },
    { "An overheating graphics card",
      "A graphics card that runs too hot lowers its clocks to cool down, which shows up as drops and hitches. Cleaning out dust "
      "and good airflow help." },
};

bool g_stutter_open_req = false;

static void StutterModal(const UiGame& g)
{
    if (g_stutter_open_req) { ImGui::OpenPopup("##stutter"); g_stutter_open_req = false; }
    const StutterCause* list = STUTTER_CAUSES;
    const int n = IM_ARRAYSIZE(STUTTER_CAUSES);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##stutter", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        const std::string title = "Why " + GameName(g.exe) + " can still stutter";
        Txt(Semi(), 15, p, P.text, title.c_str());
        p.y += 26 * S;
        const char* intro = "Optimizer handles Windows: priorities, power, background apps and the network. These causes come from "
                            "the game, your connection or your hardware, so no Windows setting fixes them.";
        p.y += Body()->CalcTextSizeA(11.5f * FS(), FLT_MAX, w, intro).y;
        DL()->AddText(Body(), 11.5f * FS(), ImVec2(p.x, p.y - Body()->CalcTextSizeA(11.5f * FS(), FLT_MAX, w, intro).y), P.text2, intro, nullptr, w);
        p.y += 14 * S;

        // the causes, in a scrolling box so a small window still fits
        float content = 0;
        const float tw = w - 24 * S - 16 * S;
        for (int i = 0; i < n; ++i)
            content += TextSize(Semi(), 12.5f, list[i].title).y + 4 * S + Body()->CalcTextSizeA(11 * FS(), FLT_MAX, tw, list[i].text).y + 14 * S;
        const float vh = ImGui::GetMainViewport()->Size.y;
        const float bh = std::min(content + 16 * S, std::max(160 * S, vh - 260 * S));
        DL()->AddRect(p, p + ImVec2(w, bh), P.line_soft, Rad(10), 0, 1.f);   // the popup's own color, outlined
        ImGui::SetCursorScreenPos(p);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * S, 10 * S));
        if (ImGui::BeginChild("##causes", ImVec2(w, bh), ImGuiChildFlags_AlwaysUseWindowPadding)) {
            for (int i = 0; i < n; ++i) {
                const ImVec2 q = ImGui::GetCursorScreenPos();
                DL()->AddCircleFilled(ImVec2(q.x + 4 * S, q.y + TextSize(Semi(), 12.5f, "A").y * 0.5f), 3 * S, P.warn);
                Txt(Semi(), 12.5f, ImVec2(q.x + 14 * S, q.y), P.text, list[i].title);
                const float ty = q.y + TextSize(Semi(), 12.5f, list[i].title).y + 4 * S;
                DL()->AddText(Body(), 11 * FS(), ImVec2(q.x + 14 * S, ty), P.text3, list[i].text, nullptr, tw);
                const float h = (ty - q.y) + Body()->CalcTextSizeA(11 * FS(), FLT_MAX, tw, list[i].text).y + 14 * S;
                ImGui::Dummy(ImVec2(w - 24 * S, h));
            }
        }
        pop.Child();   // the list pops in with the popup
        ImGui::EndChild();
        ImGui::PopStyleVar();
        p.y += bh + 16 * S;

        const float dw = BtnWidth("Got it", I_None, nullptr);
        if (Btn("##stok", ImVec2(p.x + w - dw, p.y), 38 * S, "Got it", B_Accent) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

static void GameSettingsModal()
{
    if (g_gs_open_req) { ImGui::OpenPopup("##gameset"); g_gs_open_req = false; }
    const UiGame* g = nullptr;
    for (auto& x : g_games) if (x.exe == g_gs_exe) g = &x;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(560 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##gameset", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        if (!g) { ImGui::CloseCurrentPopup(); }
        else {
            ImVec2 p = ImGui::GetCursorScreenPos();
            const float y0 = p.y;
            const float w = ImGui::GetContentRegionAvail().x;
            GameIcon(*g, p, 34 * S, !g->enabled);
            Txt(Semi(), 15, p + ImVec2(46 * S, 0), P.text, GameName(g->exe).c_str());
            Txt(F_mono, 11, p + ImVec2(46 * S, 21 * S), P.text3, g->exe.c_str());
            p.y += 50 * S;

            // display name
            RowTextW = w - 290 * S;
            ImVec2 ne = Row(p, w, 54 * S, "Name", "What Optimizer calls it. Empty uses the exe name.", false);
            RowTextW = 0;
            GameNameField("##gsname", *g, ImVec2(ne.x - 240 * S, ne.y - 12.5f * FS() * 0.5f - 5 * S), 240 * S, Body(), 12.5f, false);
            p.y += 54 * S;

            // on/off for the whole game
            bool en = g->enabled;
            RowTextW = w - 80 * S;
            ImVec2 e = Row(p, w, 54 * S, "Optimize this game", "Off keeps it on your list but leaves it alone when it runs", false);
            RowTextW = 0;
            if (Toggle("##en", ImVec2(e.x - 38 * S, e.y - 11 * S), &en)) {
                bridge::set_game_enabled(g->exe, en);
                for (auto& x : g_games) if (x.exe == g_gs_exe) x.enabled = en;
                g_games_at = ImGui::GetTime();
            }
            p.y += 54 * S;

            // find my best preset (status re-read once a second while the window is open)
            {
                static UiTune tn;
                static std::string tn_exe;
                static double tn_at = -10;
                if (tn_exe != g->exe || ImGui::GetTime() - tn_at > 1.0) { bridge::tune_status(g->exe, tn); tn_exe = g->exe; tn_at = ImGui::GetTime(); }
                std::string label, cap, btn;
                if (tn.state == 1) {
                    label = "Finding the best preset";
                    std::string next;
                    int least = 1 << 30;
                    for (auto& tp : tn.presets) {
                        cap += (cap.empty() ? "" : ",  ") + PresetName(tp.key) + " " + std::to_string(std::min(tp.sessions, tn.need)) + "/" + std::to_string(tn.need);
                        if (tp.sessions < least) { least = tp.sessions; next = tp.key; }
                    }
                    cap += ".  Next session: " + PresetName(next);
                    btn = "Stop";
                }
                else if (tn.state == 2) {
                    label = "Best preset: " + PresetName(tn.winner);
                    for (auto& tp : tn.presets) {
                        char b[96];
                        snprintf(b, sizeof(b), "%s%s %.0f / %.0f", cap.empty() ? "" : ",   ", PresetName(tp.key).c_str(), tp.avg, tp.low);
                        cap += b;
                    }
                    cap += "   (average / 1% low fps)";
                    btn = "Clear";
                }
                else {
                    label = "Find my best preset";
                    cap = "Tests each preset over your next sessions and keeps the one with the best 1% lows";
                    btn = "Start";
                }
                const float bw2 = BtnWidth(btn.c_str(), I_None, nullptr, 12);
                RowTextW = w - bw2 - 30 * S;
                ImVec2 te = Row(p, w, 60 * S, label.c_str(), cap.c_str(), false);
                RowTextW = 0;
                if (Btn("##tune", ImVec2(te.x - bw2, te.y - 15 * S), 30 * S, btn.c_str(), tn.state == 0 ? B_Secondary : B_Ghost, I_None, nullptr, bw2, 12)) {
                    if (tn.state == 0) { bridge::start_tune(g->exe); Notice("The next sessions of " + GameName(g->exe) + " will test each preset"); }
                    else bridge::cancel_tune(g->exe);
                    tn_at = -10;
                    g_games_at = -100;
                }
                if (tn.state == 0) Tip("Each preset gets 2 sessions of 5 minutes or more with FPS measured. The winner becomes this game's preset.");
                p.y += 60 * S;
            }

            // what Optimizer can't fix
            {
                const float bw3 = BtnWidth("Show", I_None, nullptr, 12);
                RowTextW = w - bw3 - 30 * S;
                ImVec2 se = Row(p, w, 54 * S, "Why does it still stutter?", "What causes stutter that no Windows setting can fix", false);
                RowTextW = 0;
                if (Btn("##stut", ImVec2(se.x - bw3, se.y - 15 * S), 30 * S, "Show", B_Secondary, I_None, nullptr, bw3, 12))
                    g_stutter_open_req = true;
                StutterModal(*g);
                p.y += 54 * S + 12 * S;
            }

            const std::string pkey = g->mode.empty() ? g_st.mode : g->mode;
            const UiPreset* pr = FindPreset(pkey);
            Txt(Semi(), 12.5f, p, P.text, "Per-tweak overrides");
            std::string cap = "Force a tweak on or off for this game only. The rest follow its preset (" + (pr ? pr->name : pkey) + ").";
            TxtClip(Body(), 11, p + ImVec2(0, 20 * S), P.text3, cap, w);
            p.y += 44 * S;

            // scrolling list of tweaks, each Preset / On / Off
            ImGui::SetCursorScreenPos(p);
            // the list takes what's left, so Done always fits on screen (it scrolls anyway)
            const float vh = ImGui::GetMainViewport()->Size.y;
            const float lh = std::clamp(vh - 24 * S - 36 * S - (p.y - y0) - 16 * S - 38 * S, 120 * S, 300 * S);
            DL()->AddRect(p, p + ImVec2(w, lh), P.line_soft, Rad(10), 0, 1.f);   // the popup's own color, outlined
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * S, 8 * S));
            if (ImGui::BeginChild("##ovr", ImVec2(w, lh), ImGuiChildFlags_AlwaysUseWindowPadding)) {
                const float rw = ImGui::GetContentRegionAvail().x, rh = 40 * S;
                int last_cat = -1;
                for (auto& f : FEATS) {
                    if (!IsTweak(f)) continue;
                    ImVec2 q = ImGui::GetCursorScreenPos();
                    if (f.cat != last_cat) {
                        last_cat = f.cat;
                        Label(q + ImVec2(0, 6 * S), CAT_NAMES[f.cat]);
                        ImGui::Dummy(ImVec2(rw, 26 * S));
                        q = ImGui::GetCursorScreenPos();
                    }
                    int state = 0;   // 0 preset, 1 on, 2 off
                    for (auto& ov : g_gs_over) if (ov.first == f.key) state = ov.second ? 1 : 2;
                    const bool pv = PresetFlag(pr, f.key);
                    const ImVec2 ns = TextSize(Body(), 12, f.name);
                    Txt(Body(), 12, ImVec2(q.x, q.y + (rh - ns.y) * 0.5f), state ? P.text : P.text2, f.name);
                    Txt(Body(), 10.5f, ImVec2(q.x + ns.x + 10 * S, q.y + (rh - TextSize(Body(), 10.5f, "A").y) * 0.5f),
                        P.text3, pv ? "preset: on" : "preset: off");
                    if (const char* why = BlockedWhy(f.key)) {   // can't run on this PC, nothing to choose
                        const ImVec2 ws = TextSize(Body(), 11, why);
                        Txt(Body(), 11, ImVec2(q.x + rw - ws.x - 4 * S, q.y + (rh - ws.y) * 0.5f), P.text3, why);
                        ImGui::SetCursorScreenPos(q);
                        ImGui::Dummy(ImVec2(rw, rh));
                        continue;
                    }
                    const char* opts[] = { "Preset", "On", "Off" };
                    ImGui::PushID(f.key);
                    int v = state;
                    if (Segmented("##ov", ImVec2(q.x + rw - 190 * S, q.y + 5 * S), 190 * S, rh - 10 * S, opts, 3, &v, nullptr, 11)) {
                        bridge::set_game_override(g->exe, f.key, v == 0 ? -1 : v == 1 ? 1 : 0);
                        bridge::game_overrides(g->exe, g_gs_over);
                        g_games_at = -100;
                    }
                    ImGui::PopID();
                    ImGui::SetCursorScreenPos(q);
                    ImGui::Dummy(ImVec2(rw, rh));
                }
            }
            pop.Child();   // the list pops in with the popup
            ImGui::EndChild();
            ImGui::PopStyleVar();
            p.y += lh + 16 * S;

            const float dw = BtnWidth("Done", I_None, nullptr);
            if (Btn("##gsd", ImVec2(p.x + w - dw, p.y), 38 * S, "Done", B_Accent) || ImGui::IsKeyPressed(ImGuiKey_Escape))
                ImGui::CloseCurrentPopup();
            if (!g_gs_over.empty()) {
                const float cw = BtnWidth("Clear overrides", I_None, nullptr);
                if (Btn("##gsc", ImVec2(p.x, p.y), 38 * S, "Clear overrides", B_Ghost)) {
                    for (auto& ov : UiFlags(g_gs_over)) bridge::set_game_override(g->exe, ov.first, -1);
                    bridge::game_overrides(g->exe, g_gs_over);
                    g_games_at = -100;
                }
                (void)cw;
            }
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
            ImGui::Dummy(ImVec2(w, 1));
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// ---- import installed games ----
bool g_imp_open_req = false;
static bool g_imp_loaded = false;
static std::vector<UiFoundGame> g_imp;
static std::set<std::string> g_imp_pick;   // exes ticked

static const char* LauncherName(const std::string& l)
{
    if (l == "steam") return "Steam";
    if (l == "epic") return "Epic";
    if (l == "gog") return "GOG";
    if (l == "xbox") return "Xbox app";
    if (l == "riot") return "Riot";
    if (l == "battlenet") return "Battle.net";
    if (l == "ea") return "EA app";
    if (l == "ubisoft") return "Ubisoft Connect";
    if (l == "rockstar") return "Rockstar";
    return "";
}

static void ImportModal()
{
    if (g_imp_open_req) {
        ImGui::OpenPopup("##import");
        g_imp_open_req = false;
        g_imp_loaded = false;
        g_imp.clear();
        g_imp_pick.clear();
        bridge::scan_games();
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(540 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##import", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        if (!g_imp_loaded) {
            int state = 0;
            std::vector<UiFoundGame> res;
            bridge::scan_results(res, state);
            if (state == 2) {
                g_imp = res;
                g_imp_loaded = true;
                for (auto& f : g_imp) if (!f.listed) g_imp_pick.insert(f.exe);
            }
        }
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        Txt(Semi(), 15, p, P.text, "Import games");
        int fresh = 0;
        for (auto& f : g_imp) fresh += f.listed ? 0 : 1;
        std::string sub = !g_imp_loaded ? "Looking through Steam, Epic, GOG, the Xbox app, Riot, Battle.net, EA and Ubisoft..."
            : g_imp.empty() ? "No installed games found. You can still add them one by one."
            : std::to_string(g_imp.size()) + " installed, " + std::to_string(fresh) + " not listed yet. Tick the ones Optimizer should watch.";
        TxtClip(Body(), 11.5f, p + ImVec2(0, 24 * S), P.text3, sub, w);
        p.y += 54 * S;

        const float rh = 46 * S;
        const float lh = !g_imp_loaded ? 120 * S : std::min(380 * S, std::max(1, (int)g_imp.size()) * rh + 8 * S);
        DL()->AddRect(p, p + ImVec2(w, lh), P.line_soft, Rad(10), 0, 1.f);   // the popup's own color, outlined
        if (!g_imp_loaded) {   // spinner while it looks
            const ImVec2 c = p + ImVec2(w * 0.5f, lh * 0.5f);
            const float spin = (float)ATime() * 5.f;
            DL()->AddCircle(c, 14 * S, P.track_off, 48, 4 * S);
            DL()->PathArcTo(c, 14 * S, spin, spin + 1.6f, 24);
            DL()->PathStroke(P.accent, 0, 4 * S);
            WantFrames(0.1);
        }
        else {
            ImGui::SetCursorScreenPos(p);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8 * S, 4 * S));
            if (ImGui::BeginChild("##implist", ImVec2(w, lh), ImGuiChildFlags_AlwaysUseWindowPadding)) {
                const float rw = ImGui::GetContentRegionAvail().x;
                for (size_t i = 0; i < g_imp.size(); ++i) {
                    const UiFoundGame& f = g_imp[i];
                    const ImVec2 q = ImGui::GetCursorScreenPos();
                    ImGui::PushID((int)i);
                    bool hov = false;
                    if (!f.listed && Hit("##r", q, ImVec2(rw, rh), &hov)) {
                        if (g_imp_pick.count(f.exe)) g_imp_pick.erase(f.exe); else g_imp_pick.insert(f.exe);
                    }
                    const float ht = HoverT("##h", hov);
                    ImGui::PopID();
                    if (ht > 0.01f) DL()->AddRectFilled(q, q + ImVec2(rw, rh), Alpha(P.surf2, 0.7f * ht), Rad(8));
                    const float cy = q.y + rh * 0.5f;
                    const bool on = g_imp_pick.count(f.exe) > 0;
                    const ImVec2 ba(q.x + 10 * S, cy - 9 * S), bb(ba.x + 18 * S, ba.y + 18 * S);
                    if (f.listed) DL()->AddRect(ba, bb, Alpha(P.line, 0.5f), 5 * S, 0, 1.f);
                    else if (on) { DL()->AddRectFilled(ba, bb, P.accent, 5 * S); DrawIcon(I_Check, (ba + bb) * 0.5f, 12, P.on_accent); }
                    else DL()->AddRect(ba, bb, P.line, 5 * S, 0, 1.2f);
                    const float tx = q.x + 40 * S;
                    TxtClip(Semi(), 12.5f, ImVec2(tx, q.y + 7 * S), f.listed ? P.text3 : P.text, f.name, rw - 180 * S);
                    std::string cap = f.exe;
                    if (const char* ln = LauncherName(f.launcher); ln[0]) cap += std::string("  -  ") + ln;
                    TxtClip(F_mono, 10.5f, ImVec2(tx, q.y + 26 * S), P.text3, cap, rw - 180 * S);
                    if (f.listed) {
                        const char* t = "Already listed";
                        const ImVec2 ts = TextSize(Body(), 10.5f, t);
                        const ImVec2 ta(q.x + rw - ts.x - 22 * S, cy - ts.y * 0.5f - 2 * S);
                        DL()->AddRectFilled(ta, ta + ts + ImVec2(12 * S, 4 * S), Alpha(P.text2, 0.12f), 6 * S);
                        Txt(Body(), 10.5f, ta + ImVec2(6 * S, 2 * S), P.text2, t);
                    }
                    ImGui::SetCursorScreenPos(ImVec2(q.x, q.y + rh));
                    ImGui::Dummy(ImVec2(rw, 0));
                }
            }
            pop.Child();   // the list pops in with the popup
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }
        p.y += lh + 16 * S;

        // footer: select all / none on the left, cancel and add on the right
        if (g_imp_loaded && fresh > 0) {
            const bool all = (int)g_imp_pick.size() == fresh;
            const char* sl = all ? "Select none" : "Select all";
            const float sw = BtnWidth(sl, I_None, nullptr, 12);
            if (Btn("##impsel", ImVec2(p.x, p.y + 2 * S), 34 * S, sl, B_Ghost, I_None, nullptr, sw, 12)) {
                g_imp_pick.clear();
                if (!all) for (auto& f : g_imp) if (!f.listed) g_imp_pick.insert(f.exe);
            }
        }
        const int n = (int)g_imp_pick.size();
        const std::string al = n == 0 ? "Add games" : "Add " + std::to_string(n) + (n == 1 ? " game" : " games");
        const float aw = BtnWidth(al.c_str(), I_Plus, nullptr);
        if (Btn("##impadd", ImVec2(p.x + w - aw, p.y), 38 * S, al.c_str(), n ? B_Accent : B_Secondary, I_Plus, nullptr, aw) && n) {
            std::vector<UiFoundGame> picked;
            for (auto& f : g_imp) if (g_imp_pick.count(f.exe)) picked.push_back(f);
            bridge::import_games(picked);
            bridge::games(g_games);
            g_games_at = ImGui::GetTime();
            Notice("Added " + std::to_string(n) + (n == 1 ? " game" : " games"));
            ImGui::CloseCurrentPopup();
        }
        const float cw = BtnWidth("Cancel", I_None, nullptr);
        if (Btn("##impcn", ImVec2(p.x + w - aw - 10 * S - cw, p.y), 38 * S, "Cancel", B_Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

void PageGames(ImVec2 o, float W)
{
    std::string sub = std::to_string(g_games.size()) + (g_games.size() == 1 ? " game" : " games") +
        " configured. A game's own preset overrides the global one.";
    PageHeader(o, "Games", sub.c_str());
    // "Find icons": look up where each game lives, so its own icon can be shown
    {
        int missing = 0;
        for (auto& g : g_games) missing += g.path.empty() ? 1 : 0;
        if (missing > 0) {
            const float fw = BtnWidth("Find icons", I_Search, nullptr, 12.5f);
            const bool busy = bridge::busy();
            const float left = o.x + W - BtnWidth("Add game", I_Plus, nullptr) - 8 * S - BtnWidth("Import games", I_Download, nullptr, 12.5f) - 8 * S;
            if (Btn("##find", ImVec2(left - fw, o.y + 2 * S), 38 * S,
                busy ? "Looking..." : "Find icons", B_Ghost, I_Search, nullptr, fw, 12.5f) && !busy) {
                bridge::find_game_paths();
                Notice("Looking for your games on disk...");
                g_games_at = -100;
            }
            char tip[160];
            snprintf(tip, sizeof(tip), "%d game%s still without an icon. Checks Steam, Epic and the usual install folders for them.",
                missing, missing == 1 ? "" : "s");
            Tip(tip);
        }
    }
    const float bw = BtnWidth("Add game", I_Plus, nullptr);
    {
        const float iw = BtnWidth("Import games", I_Download, nullptr, 12.5f);
        const ImVec2 ip(o.x + W - bw - 8 * S - iw, o.y + 2 * S);
        g_rect_import = ImVec4(ip.x, ip.y, ip.x + iw, ip.y + 38 * S);   // the quick tour points here
        if (Btn("##imp", ip, 38 * S, "Import games", B_Ghost, I_Download, nullptr, iw, 12.5f))
            g_imp_open_req = true;
        Tip("Finds games installed through Steam, Epic, GOG, the Xbox app, Riot, Battle.net, EA and Ubisoft");
    }
    if (Btn("##addg", ImVec2(o.x + W - bw, o.y + 2 * S), 38 * S, "Add game", B_Accent, I_Plus)) {
        g_add_exe[0] = 0; g_add_mode = 0; g_add_launcher = 1;
        ImGui::OpenPopup("##addgame");
    }

    float y = o.y + 62 * S * D();
    if (g_games.empty()) {
        ImVec2 a(o.x, y), b(o.x + W, y + 120 * S);
        Card(a, b);
        // the quickest start: import what's installed (3.4; before, this only described the options)
        Txt(Semi(), 13, a + ImVec2(20 * S, 22 * S), P.text, "No games yet");
        Txt(Body(), 12, a + ImVec2(20 * S, 46 * S), P.text2,
            "Import finds the games you already have. Or launch one with auto-detection on, and Optimizer offers to add it.");
        if (Btn("##impempty", a + ImVec2(20 * S, 72 * S), 34 * S, "Import games", B_Accent, I_Download, nullptr, 0, 12.5f))
            g_imp_open_req = true;
    }
    else {
        const float rh = 58 * S * D();
        const float h = g_games.size() * rh + 8 * S;
        Card(ImVec2(o.x, y), ImVec2(o.x + W, y + h));
        float ry = y + 4 * S;
        if (Now() - g_remove_armed_at > 4) g_remove_armed.clear();
        for (size_t i = 0; i < g_games.size(); ++i) {
            const UiGame& g = g_games[i];
            ImGui::PushID(g.exe.c_str());
            const float cy = ry + rh * 0.5f;
            GameIcon(g, ImVec2(o.x + 16 * S, cy - 16 * S), 32 * S, !g.enabled);
            const std::string gname = GameName(g.exe);
            const bool renaming = g_rename_exe == g.exe;
            float tx = o.x + 58 * S;   // where the status tags start
            float nt = 0;              // hover on the name (shows a pencil after the tags)
            if (renaming) {
                const bool focus = g_rename_focus;
                g_rename_focus = false;
                const float fw = std::min(300 * S, W * 0.4f);
                // a slim box centered on the name line, so the exe line under it stays visible
                if (GameNameField("##rn", g, ImVec2(o.x + 50 * S, cy - 20 * S), fw, Semi(), 13, focus, 3.f) && !focus)
                    g_rename_exe.clear();
                tx += fw;
            }
            else {   // the name doubles as a rename button
                const ImVec2 ns = TextSize(Semi(), 13, gname.c_str());
                bool nh;
                if (Hit("##nm", ImVec2(o.x + 58 * S, cy - 19 * S), ImVec2(ns.x, ns.y + 4 * S), &nh)) {
                    g_rename_exe = g.exe; g_rename_focus = true;
                }
                if (nh) ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
                Tip("Click to rename");
                nt = HoverT("##nmh", nh);
                Txt(Semi(), 13, ImVec2(o.x + 58 * S, cy - 17 * S), LerpCol(g.enabled ? P.text : P.text3, P.accent, nt), gname.c_str());
                tx += ns.x + 8 * S;
            }
            {   // status tags after the name
                auto tag = [&](const std::string& t, ImU32 col) {
                    const ImVec2 ts = TextSize(Body(), 10.5f, t.c_str());
                    const ImVec2 ta(tx, cy - 17 * S + 1 * S);
                    DL()->AddRectFilled(ta, ta + ts + ImVec2(12 * S, 4 * S), Alpha(col, 0.14f), 6 * S);
                    Txt(Body(), 10.5f, ta + ImVec2(6 * S, 2 * S), col, t.c_str());
                    tx += ts.x + 18 * S;
                };
                if (!g.enabled) tag("Not optimized", P.text2);
                if (g.tune == 1) tag("Tuning " + std::to_string(g.tune_done) + "/" + std::to_string(g.tune_total), P.accent);
                if (g.overrides > 0) tag(std::to_string(g.overrides) + (g.overrides == 1 ? " override" : " overrides"), P.warn);
                for (auto& r : g_st.games_running) if (Lower(r) == Lower(g.exe)) tag("Running", P.accent);
            }
            if (nt > 0.01f) DrawIcon(I_Pencil, ImVec2(tx + 2 * S, cy - 17 * S + TextSize(Semi(), 13, "A").y * 0.5f), 11, Alpha(P.accent, nt));
            std::string cap = g.exe + (g.launcher.empty() || g.launcher == "none" ? "" : "  -  " + g.launcher);
            Txt(F_mono, 11, ImVec2(o.x + 58 * S, cy + 2 * S), P.text3, cap.c_str());

            // remove (two-click confirm)
            const bool armed = g_remove_armed == g.exe;
            const char* rl = armed ? "Confirm" : "Remove";
            float rbw = BtnWidth(rl, armed ? I_None : I_Trash, nullptr, 12);
            float rx = o.x + W - 16 * S - rbw;   // moves left as each control is placed
            if (Btn("##rm", ImVec2(rx, cy - 16 * S), 32 * S, rl, armed ? B_Danger : B_Ghost, armed ? I_None : I_Trash, nullptr, rbw, 12)) {
                if (armed) { bridge::remove_game(g.exe); g_remove_armed.clear(); g_games_at = -100; }
                else { g_remove_armed = g.exe; g_remove_armed_at = Now(); }
            }
            // per-game settings
            const float sbw = BtnWidth("Settings", I_Sliders, nullptr, 12);
            rx -= sbw + 8 * S;
            if (Btn("##gs", ImVec2(rx, cy - 16 * S), 32 * S, "Settings", B_Secondary, I_Sliders, nullptr, sbw, 12)) OpenGameSettings(g);
            Tip("Turn this game off, or force single tweaks on or off just for it");
            // preset: "Default" follows the global one, or any built-in / custom preset
            std::vector<const char*> names = { "Default" };
            int m = 0;
            for (size_t k = 0; k < g_presets.size(); ++k) {
                names.push_back(g_presets[k].name.c_str());
                if (g_presets[k].key == g.mode) m = (int)k + 1;
            }
            if (!g_dev_dd.empty() && g_dev_dd == g.exe) { g_dev_dd_now = true; g_dev_dd.clear(); }
            if (Dropdown("##gm", ImVec2(rx - 150 * S, cy - 16 * S), 138 * S, 32 * S, names.data(), (int)names.size(), &m)) {
                std::string nm = m == 0 ? "" : g_presets[m - 1].key;
                bridge::set_game_mode(g.exe, nm);
                g_games[i].mode = nm;
            }
            if (i + 1 < g_games.size())
                DL()->AddLine(ImVec2(o.x + 16 * S, ry + rh), ImVec2(o.x + W - 16 * S, ry + rh), P.line_soft, 1.f);
            ImGui::PopID();
            ry += rh;
        }
        y += h;
    }

    GameSettingsModal();
    ImportModal();

    // add-game modal
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(420 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##addgame", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        Txt(Semi(), 15, p, P.text, "Add game");
        p.y += 34 * S;
        Label(p, "Process name"); p.y += 18 * S;
        ImGui::SetCursorScreenPos(p);
        ImGui::PushFont(F_mono, 12.5f);
        ImGui::SetNextItemWidth(w);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool enter = ImGui::InputTextWithHint("##exe", "cs2.exe", g_add_exe, sizeof(g_add_exe), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopFont();
        p.y += 38 * S;
        Label(p, "Mode"); p.y += 18 * S;
        Segmented("##am", p, w, 42 * S, MODE_LABELS, 4, &g_add_mode, nullptr, 12.f);
        p.y += 54 * S;
        Label(p, "Launcher (kept open when background apps are closed)"); p.y += 18 * S;
        Dropdown("##al", p, w, 34 * S, LAUNCHERS, 7, &g_add_launcher);
        p.y += 52 * S;
        std::string exe = g_add_exe;
        while (!exe.empty() && isspace((unsigned char)exe.back())) exe.pop_back();
        while (!exe.empty() && isspace((unsigned char)exe.front())) exe.erase(exe.begin());
        if (!exe.empty() && Lower(exe).find(".exe") == std::string::npos) exe += ".exe";
        const bool ok = !exe.empty();
        float abw = BtnWidth("Add game", I_None, nullptr);
        if ((Btn("##ok", ImVec2(p.x + w - abw, p.y), 38 * S, "Add game", ok ? B_Accent : B_Ghost) || enter) && ok) {
            bridge::add_game(Lower(exe), MODE_KEYS[g_add_mode], LAUNCHER_KEYS[g_add_launcher]);
            g_games_at = -100;
            ImGui::CloseCurrentPopup();
        }
        float cbw = BtnWidth("Cancel", I_None, nullptr);
        if (Btn("##cancel", ImVec2(p.x + w - abw - 10 * S - cbw, p.y), 38 * S, "Cancel", B_Ghost) ||
            ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 8 * S));
}
