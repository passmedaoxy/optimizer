// page_settings.cpp: Settings page: Appearance, Layout, Behavior, Advanced.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: SETTINGS
// ============================================================

int g_set_tab = 0;
static int g_confirm = 0;   // uninstall confirm: 1 app, 2 config, 3 both

static void ApplyTheme(const ThemePreset& t) { g_set.theme = t.name; g_set.accent = t.accent; MarkDirty(); ApplyStyle(); }

static float SettingsAppearance(ImVec2 o, float W)
{
    float y = o.y;
    Label(ImVec2(o.x, y), "Theme"); y += 18 * S;
    {
        const int n = IM_ARRAYSIZE(THEMES);
        const float tw = (W - (n - 1) * 8 * S) / n, th = 60 * S * D();
        for (int i = 0; i < n; ++i) {
            ImVec2 a(o.x + i * (tw + 8 * S), y), b(a.x + tw, y + th);
            ImGui::PushID(i);
            bool hov;
            if (Hit("##th", a, b - a, &hov)) ApplyTheme(THEMES[i]);
            ImGui::PopID();
            const bool on = g_set.theme == THEMES[i].name;
            DL()->AddRectFilled(a, b, hov ? P.surf2 : P.surf, Rad(12));
            DL()->AddRect(a, b, on ? U32(THEMES[i].accent) : P.line_soft, Rad(12), 0, on ? 1.5f : 1.f);
            ImVec2 c(a.x + 22 * S, (a.y + b.y) * 0.5f);
            DL()->AddCircle(c, 10 * S, P.track_off, 32, 3.5f * S);
            if (on && GlowAll()) GlowArc(DL(), c, 10 * S, -IM_PI * 0.5f, IM_PI * 0.95f, 1.75f * S, 6 * S, Alpha(U32(THEMES[i].accent), 0.45f));
            DL()->PathArcTo(c, 10 * S, -IM_PI * 0.5f, IM_PI * 0.95f, 32);
            DL()->PathStroke(U32(THEMES[i].accent), 0, 3.5f * S);
            ImVec2 ts = TextSize(Body(), 12, THEMES[i].name);
            Txt(Body(), 12, ImVec2(a.x + 40 * S, c.y - ts.y * 0.5f), P.text, THEMES[i].name);
        }
        y += th + 14 * S * D();
    }
    Label(ImVec2(o.x, y), "Base"); y += 18 * S;
    {
        const int n = IM_ARRAYSIZE(BASES);
        const char* names[n];
        int sel = -1;
        for (int i = 0; i < n; ++i) {
            names[i] = BASES[i].name;
            if (ColToHex(g_set.bg) == ColToHex(BASES[i].bg) && ColToHex(g_set.surface) == ColToHex(BASES[i].surface)) sel = i;
        }
        int s = sel;
        if (Segmented("##base", ImVec2(o.x, y), std::min(W, 420 * S), 40 * S, names, n, &s)) {
            g_set.bg = BASES[s].bg; g_set.surface = BASES[s].surface; g_set.text = BASES[s].text;
            MarkDirty(); ApplyStyle();
        }
        if (sel < 0) {
            ImVec2 cs = TextSize(Body(), 11, "Custom colors");
            Txt(Body(), 11, ImVec2(o.x + std::min(W, 420 * S) + 12 * S, y + (40 * S - cs.y) * 0.5f), P.text3, "Custom colors");
        }
        y += 40 * S + 16 * S * D();
    }

    const float gap = 14 * S, cw = (W - gap) * 0.5f, rh = 40 * S * D();
    // colors card
    {
        struct { const char* name; ImVec4* c; } rows[] = {
            { "Accent", &g_set.accent }, { "Background", &g_set.bg }, { "Surface", &g_set.surface },
            { "Text", &g_set.text }, { "Warning", &g_set.warn }, { "Danger", &g_set.danger },
        };
        const float h = 40 * S + IM_ARRAYSIZE(rows) * rh + 4 * S;
        ImVec2 a(o.x, y), b(o.x + cw, y + h);
        Card(a, b);
        Txt(Semi(), 12.5f, a + ImVec2(16 * S, 12 * S), P.text, "Colors");
        DL()->AddLine(ImVec2(a.x + 16 * S, a.y + 40 * S), ImVec2(b.x - 16 * S, a.y + 40 * S), P.line_soft, 1.f);
        float ry = a.y + 40 * S;
        for (int i = 0; i < IM_ARRAYSIZE(rows); ++i) {
            ImGui::PushID(i);
            if (Swatch("##c", ImVec2(a.x + 16 * S, ry + (rh - 24 * S) * 0.5f), rows[i].c)) {
                if (i == 0) g_set.theme = "Custom";
                MarkDirty(); ApplyStyle();
            }
            ImGui::PopID();
            ImVec2 ts = TextSize(Body(), 12.5f, rows[i].name);
            Txt(Body(), 12.5f, ImVec2(a.x + 52 * S, ry + (rh - ts.y) * 0.5f), P.text, rows[i].name);
            std::string hx = ColToHex(*rows[i].c);
            ImVec2 hs = TextSize(F_mono, 11.5f, hx.c_str());
            Txt(F_mono, 11.5f, ImVec2(b.x - 16 * S - hs.x, ry + (rh - hs.y) * 0.5f), P.text2, hx.c_str());
            if (i + 1 < IM_ARRAYSIZE(rows))
                DL()->AddLine(ImVec2(a.x + 16 * S, ry + rh), ImVec2(b.x - 16 * S, ry + rh), P.line_soft, 1.f);
            ry += rh;
        }
    }
    // ring & type card
    float h2;
    {
        const float x = o.x + cw + gap;
        const float rr = 42 * S * D();
        h2 = 40 * S + 7 * rr + 4 * S;
        ImVec2 a(x, y), b(x + cw, y + h2);
        Card(a, b);
        Txt(Semi(), 12.5f, a + ImVec2(16 * S, 12 * S), P.text, "Ring and type");
        DL()->AddLine(ImVec2(a.x + 16 * S, a.y + 40 * S), ImVec2(b.x - 16 * S, a.y + 40 * S), P.line_soft, 1.f);
        float ry = a.y + 40 * S;
        const float iw = cw - 32 * S;
        ImVec2 e;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rr, "Font", nullptr, false);
        { int v = g_set.font;
          if (FontPicker("##font", ImVec2(e.x - 184 * S, e.y - 15 * S), 184 * S, 30 * S, &v)) { g_set.font = v; MarkDirty(); } }
        ry += rr;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rr, "Ring shows", nullptr, false);
        { const char* f[] = { "Tweaks", "CPU", "Memory" }; int v = g_set.ring_shows;
          if (Segmented("##rs", ImVec2(e.x - 184 * S, e.y - 15 * S), 184 * S, 30 * S, f, 3, &v, nullptr, 11.5f)) { g_set.ring_shows = v; MarkDirty(); } }
        ry += rr;
        auto slider_row = [&](const char* id, const char* name, float* v, float lo, float hi, float step,
                              const char* fmt, float mul, bool last) {
            Row(ImVec2(a.x + 16 * S, ry), iw, rr, name, nullptr, last);
            char b2[16]; snprintf(b2, sizeof(b2), fmt, *v * mul);
            ImVec2 vs = NumSize(Body(), 11.5f, b2);
            NumTxt(Body(), 11.5f, ImVec2(a.x + 16 * S + iw - vs.x, ry + (rr - vs.y) * 0.5f), P.text2, b2);
            float sx = a.x + 16 * S + 118 * S;
            if (Slider(id, ImVec2(sx, ry + (rr - 22 * S) * 0.5f), iw - 118 * S - 56 * S, v, lo, hi, step)) { MarkDirty(); ApplyStyle(); }
            ry += rr;
        };
        slider_row("##rt", "Ring thickness", &g_set.ring_thickness, 6, 24, 1, "%.0f px", 1, false);
        slider_row("##cr", "Corner radius", &g_set.radius, 0, 20, 1, "%.0f px", 1, false);
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rr, "Speed lines by the ring", nullptr, false);
        if (Toggle("##sl", ImVec2(e.x - 38 * S, e.y - 11 * S), &g_set.speed_lines)) MarkDirty();
        ry += rr;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rr, "Animations", nullptr, false);
        if (Toggle("##an", ImVec2(e.x - 38 * S, e.y - 11 * S), &g_set.animations)) MarkDirty();
        ry += rr;
        slider_row("##as", "Animation speed", &g_set.anim_speed, 0.5f, 2.f, 0.25f, "%.2fx", 1, true);
    }
    y += std::max(40 * S + 6 * rh + 4 * S, h2) + 14 * S;   // colors card vs ring card, whichever is taller

    // glow card
    {
        const float grh = 58 * S * D(), iw = W - 32 * S;
        const float h = 40 * S + 2 * grh + 4 * S;
        const ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        Txt(Semi(), 12.5f, a + ImVec2(16 * S, 12 * S), P.text, "Glow");
        DL()->AddLine(ImVec2(a.x + 16 * S, a.y + 40 * S), ImVec2(b.x - 16 * S, a.y + 40 * S), P.line_soft, 1.f);
        float ry = a.y + 40 * S;
        RowTextW = iw - 320 * S;
        static const char* caps[] = {
            "No glow anywhere",
            "The ring, the spinner and a slider you're dragging",
            "Also buttons, toggles, the sidebar, graphs and status dots",
        };
        ImVec2 e = Row(ImVec2(a.x + 16 * S, ry), iw, grh, "Glow", caps[std::clamp(g_set.glow, 0, 2)], false);
        { const char* f[] = { "Off", "Accents", "Everywhere" }; int v = g_set.glow;
          if (Segmented("##glow", ImVec2(e.x - 270 * S, e.y - 16 * S), 270 * S, 32 * S, f, 3, &v, nullptr, 11.5f)) { g_set.glow = v; MarkDirty(); } }
        ry += grh;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, grh, "Strength", g_set.glow ? "How bright it is and how far it spreads" : "Turn glow on to see this", true);
        {
            char b2[16]; snprintf(b2, sizeof(b2), "%d%%", (int)std::lround(g_set.glow_strength * 100));
            const ImVec2 vs = NumSize(Body(), 11.5f, b2);
            NumTxt(Body(), 11.5f, ImVec2(e.x - vs.x, e.y - vs.y * 0.5f), g_set.glow ? P.text2 : P.text3, b2);
            if (Slider("##gs", ImVec2(e.x - 270 * S, e.y - 11 * S), 210 * S, &g_set.glow_strength, 0.25f, 2.f, 0.05f)) MarkDirty();
        }
        RowTextW = 0;
        y = b.y;
    }

    // seasons card: every season stays here to replay any time of year
    {
        y += 14 * S;
        const float srh = 58 * S * D(), iw = W - 32 * S;
        const float h = 40 * S + 3 * srh + 4 * S;
        const ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        Txt(Semi(), 12.5f, a + ImVec2(16 * S, 12 * S), P.text, "Seasons");
        DL()->AddLine(ImVec2(a.x + 16 * S, a.y + 40 * S), ImVec2(b.x - 16 * S, a.y + 40 * S), P.line_soft, 1.f);
        float ry = a.y + 40 * S;
        RowTextW = iw - 150 * S;
        ImVec2 e = Row(ImVec2(a.x + 16 * S, ry), iw, srh, "Seasonal looks",
                       g_set.seasons ? "The app dresses up around the holidays, then your own colors come back"
                                     : "Off: your own colors all year", false);
        if (Toggle("##seas", ImVec2(e.x - 38 * S, e.y - 11 * S), &g_set.seasons)) MarkDirty();
        ry += srh;
        // Before its first run a season is a surprise: no button. While its dates last it's
        // simply on. After, it can be put back on (and taken off) any time.
        auto season = [&](Season se, const char* key, const char* name, const char* soon, const char* until, const char* back, bool last) {
            const bool forced = g_set.season_force == key;
            const bool dated = SeasonByDate(se), happened = SeasonHappened(se);
            const bool on = g_set.seasons && (forced || (dated && g_set.season_force.empty()));
            const char* cap = !happened && !dated ? soon : dated ? until : back;
            if (!g_set.seasons) RowCapCol = P.text3;
            ImVec2 e = Row(ImVec2(a.x + 16 * S, ry), iw, srh, name, cap, last,
                           g_set.seasons ? 0 : P.text3, on ? "On now" : nullptr, P.accent);
            RowCapCol = 0;
            if (g_set.seasons && (forced || (happened && !dated))) {
                const char* bl = forced ? "Take it off" : "Put it on";
                const float bw = BtnWidth(bl, I_None, nullptr, 12.5f);
                ImGui::PushID(key);
                if (Btn("##put", ImVec2(e.x - bw, e.y - 16 * S), 32 * S, bl, forced ? B_Secondary : B_Ghost, I_None, nullptr, bw, 12.5f)) {
                    g_set.season_force = forced ? "" : key;
                    g_season_block = false;
                    MarkDirty();
                }
                ImGui::PopID();
            }
            ry += srh;
        };
        season(SEASON_HALLOWEEN, "halloween", "Halloween", "Shows up Oct 24 - Nov 1: pumpkin orange, embers, bats, cobwebs and a ghost",
               "Until Nov 1: pumpkin orange, embers, bats, cobwebs and a ghost", "Back every Oct 24 - Nov 1, or put it on any time", false);
        season(SEASON_CHRISTMAS, "christmas", "Christmas", "Shows up Dec 1 - Jan 1: Christmas red, snowfall, string lights and a sleigh",
               "Until Jan 1: Christmas red, snowfall, string lights and a sleigh", "Back every Dec 1 - Jan 1, or put it on any time", true);
        RowTextW = 0;
        y = b.y;
    }
    return y - o.y;
}

static float SettingsLayout(ImVec2 o, float W)
{
    const float rh = 58 * S * D();
    const float iw = W - 32 * S;
    float y = o.y;
    ImVec2 e;
    // a slider row with a value readout; `live` sliders apply while dragging, the others on release
    auto slider_row = [&](float ry, const char* id, float* setting, float lo, float hi, float step, bool live, bool* commit) {
        ImGuiStorage* st = ImGui::GetStateStorage();
        const ImGuiID pid = ImGui::GetID(id);
        float v = st->GetFloat(pid, -1.f) > 0 ? st->GetFloat(pid) : *setting;
        char b2[16]; snprintf(b2, sizeof(b2), "%d%%", (int)std::lround(v * 100));
        ImVec2 vs = NumSize(Body(), 11.5f, b2);
        const ImVec2 re(o.x + 16 * S + iw, ry + rh * 0.5f);
        NumTxt(Body(), 11.5f, ImVec2(re.x - vs.x, re.y - vs.y * 0.5f), P.text2, b2);
        bool released = false;
        if (Slider(id, ImVec2(re.x - 270 * S, re.y - 11 * S), 210 * S, &v, lo, hi, step, &released)) {
            if (live) { *setting = v; *commit = true; }
            else st->SetFloat(pid, v);
        }
        if (released && !live && st->GetFloat(pid, -1.f) > 0) { *setting = st->GetFloat(pid); st->SetFloat(pid, -1.f); *commit = true; }
    };

    // ---- size ----
    {
        const float h = 44 * S + 4 * rh + 4 * S;
        const ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        Label(a + ImVec2(16 * S, 15 * S), "SIZE");
        {
            const float bw = BtnWidth("Reset sizes", I_None, nullptr, 11.5f);
            if (Btn("##rsz", ImVec2(b.x - 12 * S - bw, a.y + 8 * S), 28 * S, "Reset sizes", B_Ghost, I_None, nullptr, bw, 11.5f)) {
                Settings d;
                g_set.scale = d.scale; g_set.text_scale = d.text_scale; g_set.win_size = d.win_size; g_set.density = d.density;
                MarkDirty(); g_rescale = true;
            }
        }
        float ry = a.y + 40 * S;
        RowTextW = iw - 320 * S;
        bool commit = false;
        Row(ImVec2(a.x + 16 * S, ry), iw, rh, "UI scale", "Everything: window, spacing, icons and text. Applies when you let go.", false);
        slider_row(ry, "##sc", &g_set.scale, 0.75f, 1.75f, 0.05f, false, &commit);
        if (commit) { MarkDirty(); g_rescale = true; commit = false; }
        ry += rh;
        Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Text size", "Just the text, on top of the UI scale", false);
        slider_row(ry, "##ts", &g_set.text_scale, 0.85f, 1.3f, 0.05f, true, &commit);
        if (commit) { MarkDirty(); ApplyStyle(); commit = false; }
        ry += rh;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Window size", "More room for every page, without making things bigger", false);
        { const char* f[] = { "Default", "Large", "Extra large" }; int v = g_set.win_size;
          if (Segmented("##ws", ImVec2(e.x - 270 * S, e.y - 16 * S), 270 * S, 32 * S, f, 3, &v, nullptr, 11.5f)) { g_set.win_size = v; MarkDirty(); g_rescale = true; } }
        ry += rh;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Density", "Space between rows and cards", true);
        { const char* f[] = { "Compact", "Comfortable", "Spacious" }; int v = g_set.density;
          if (Segmented("##den", ImVec2(e.x - 270 * S, e.y - 16 * S), 270 * S, 32 * S, f, 3, &v, nullptr, 11.5f)) { g_set.density = v; MarkDirty(); } }
        RowTextW = 0;
        y = b.y + 14 * S;
    }
    // ---- layout ----
    {
        const float h = 44 * S + 5 * rh + 4 * S;
        const ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        Label(a + ImVec2(16 * S, 15 * S), "LAYOUT");
        float ry = a.y + 40 * S;
        RowTextW = iw - 300 * S;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Sidebar", "Icons only, or icons with labels", false);
        { const char* f[] = { "Icons", "Icons + labels" }; int v = g_set.rail_labels ? 1 : 0;
          if (Segmented("##rail", ImVec2(e.x - 230 * S, e.y - 16 * S), 230 * S, 32 * S, f, 2, &v, nullptr, 11.5f)) { g_set.rail_labels = v == 1; MarkDirty(); } }
        ry += rh;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Sidebar contrast", "How bright the icons and labels you're not on are", false);
        { const char* f[] = { "Soft", "Normal", "High" }; int v = g_set.rail_contrast;
          if (Segmented("##rcon", ImVec2(e.x - 230 * S, e.y - 16 * S), 230 * S, 32 * S, f, 3, &v, nullptr, 11.5f)) { g_set.rail_contrast = v; MarkDirty(); } }
        ry += rh;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Sidebar color",
                g_set.rail_bg == 2 ? "Click the swatch to pick a color" : "Its own background, or the page's", false);
        { const char* f[] = { "Page", "Panel", "Custom" }; int v = g_set.rail_bg;
          if (Segmented("##rbg", ImVec2(e.x - 230 * S, e.y - 16 * S), 230 * S, 32 * S, f, 3, &v, nullptr, 11.5f)) { g_set.rail_bg = v; MarkDirty(); }
          if (g_set.rail_bg == 2 && Swatch("##rcol", ImVec2(e.x - 230 * S - 36 * S, e.y - 12 * S), &g_set.rail_color)) MarkDirty(); }
        ry += rh;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Live CPU and memory", "The two stat cards on Overview", false);
        if (Toggle("##hs", ImVec2(e.x - 38 * S, e.y - 11 * S), &g_set.home_stats)) MarkDirty();
        ry += rh;
        e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Active tweaks list", "The list next to the ring while a game runs", true);
        if (Toggle("##ha", ImVec2(e.x - 38 * S, e.y - 11 * S), &g_set.home_active)) MarkDirty();
        RowTextW = 0;
        y = b.y;
    }
    return y - o.y;
}

// Offline mode, and exactly when Optimizer uses the internet. Every connection goes through
// one function in the engine (http_request), so the switch covers all of them.
static float SettingsInternet(ImVec2 o, float W)
{
    struct Use { const char* title; const char* text; };
    static const Use USES[] = {
        { "Update check", "When Optimizer starts, and when you click Check for updates, it asks GitHub for the newest version number. Nothing about you or your PC is sent." },
        { "Release notes", "The About page reads them from GitHub and keeps a copy, so they still show offline." },
        { "News", "Every 30 minutes (and when you open the window), it reads a small news file from Optimizer's GitHub page. Nothing about you is sent, and you can turn it off in Behavior." },
        { "Updates", "Only when you click Update: the new version comes from Optimizer's GitHub releases." },
        { "Feedback and reports", "Only when you press Send: your message, or a crash or freeze report, goes through Optimizer's relay to the developer. It holds only what that page or card says it does." },
        { "Nothing else", "No tracking or analytics, nothing sent in the background, and Optimizer never opens a port, so nothing on the internet can connect to it." },
    };
    const float iw = W - 32 * S, rh = 58 * S * D();
    LateCard card(o, W);
    Label(o + ImVec2(16 * S, 15 * S), "INTERNET");
    float y = o.y + 40 * S;
    RowTextW = iw - 80 * S;
    int lvl = bridge::config_int("offline", 0);
    RowTextW = iw - 250 * S;
    const char* cap = lvl == 0 ? "Optimizer only goes online for the things below"
                    : lvl == 1 ? "Optimizer makes no connections: no update checks, release notes, updates or feedback"
                               : "Basic, plus a Windows Firewall rule that blocks Optimizer, so Windows enforces it";
    ImVec2 e = Row(ImVec2(o.x + 16 * S, y), iw, rh, "Offline mode", cap, false);
    { const char* f[] = { "Off", "Basic", "Strict" };
      if (Segmented("##off", ImVec2(e.x - 230 * S, e.y - 16 * S), 230 * S, 32 * S, f, 3, &lvl, nullptr, 11.5f)) bridge::set_offline(lvl); }
    RowTextW = 0;
    y += rh + 12 * S;
    if (lvl == 2) {   // what Windows says about the rule
        const int fw = bridge::offline_firewall();
        const char* msg = fw == 1 ? "Windows Firewall is blocking Optimizer, in and out. You can see the rules in Windows Defender Firewall."
                        : fw == 2 ? "Windows Firewall is off on this network, so the rule does nothing here. Basic still applies."
                        : fw == 3 ? "Couldn't add the firewall rule (another firewall may be in charge). Basic still applies."
                                  : "Adding the firewall rule...";
        const ImU32 col = fw == 1 ? P.accent : fw == 0 ? P.text2 : P.warn;
        DrawIcon(fw == 1 ? I_Check : I_Info, ImVec2(o.x + 22 * S, y + 7 * S), 12, col);
        DL()->AddText(Body(), 11.5f * FS(), ImVec2(o.x + 36 * S, y), col, msg, nullptr, iw - 20 * S);
        y += Body()->CalcTextSizeA(11.5f * FS(), FLT_MAX, iw - 20 * S, msg).y + 14 * S;
        if (fw == 0) WantFrames(0.2);
    }
    for (auto& u : USES) {
        Txt(Semi(), 12.5f, ImVec2(o.x + 16 * S, y), P.text, u.title);
        y += TextSize(Semi(), 12.5f, u.title).y + 4 * S;
        DL()->AddText(Body(), 11.5f * FS(), ImVec2(o.x + 16 * S, y), P.text2, u.text, nullptr, iw);
        y += Body()->CalcTextSizeA(11.5f * FS(), FLT_MAX, iw, u.text).y + 12 * S;
    }
    return card.End(y + 4 * S);
}

static float SettingsBehavior(ImVec2 o, float W)
{
    const float rh = 58 * S * D();
    const int n = 9;
    const float h = n * rh + 8 * S;
    ImVec2 a(o.x, o.y), b(o.x + W, o.y + h);
    Card(a, b);
    const float iw = W - 32 * S;
    float ry = a.y + 4 * S;
    RowTextW = iw - 80 * S;
    // Draws a toggle row for the current value `v`; returns true when the user flipped it.
    auto row = [&](const char* id, const char* name, const char* cap, bool v, bool last) -> bool {
        ImVec2 e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, name, cap, last);
        bool changed = Toggle(id, ImVec2(e.x - 38 * S, e.y - 11 * S), &v);
        ry += rh;
        return changed;
    };
    bool v;
    v = g_set.open_on_launch;
    if (row("##ool", "Open this window when Optimizer starts", "Off starts quietly in the tray. The title bar's tray button hides it, X quits.", v, false)) { g_set.open_on_launch = !v; MarkDirty(); }
    v = g_set.hello;
    if (row("##hel", "Welcome screen", "A short hello when the window first opens. Click it to skip.", v, false)) { g_set.hello = !v; MarkDirty(); }
    static bool startup = bridge::startup_enabled();
    v = startup;
    if (row("##sw", "Start with Windows", "Adds Optimizer to your startup folder", v, false)) { startup = !v; bridge::set_startup(startup); }
    v = g_set.notices;
    if (row("##nc", "Notice card", "A card in the corner for updates, what's new and milestones", v, false)) { g_set.notices = !v; MarkDirty(); }
    v = bridge::config_bool("news", true);
    if (row("##news", "News", "Announcements about Optimizer, read from its GitHub page every 30 minutes", v, false)) bridge::set_config_bool("news", !v);
    v = bridge::config_bool("features.fps_tracking", true);
    if (row("##fps", "Measure FPS", "Reads the game's frame times from Windows (no overlay) for History's average FPS and 1% lows", v, false))
        bridge::set_config_bool("features.fps_tracking", !v);
    v = bridge::config_bool("notifications", true);
    if (row("##nt", "Notifications", "Tray pop-ups when a game is optimized and restored", v, false)) bridge::set_config_bool("notifications", !v);
    v = bridge::config_bool("panic_hotkey", true);
    if (row("##pk", "Panic hotkey  Ctrl + Alt + R", "Reverts every tweak instantly, even while a game has focus", v, false)) bridge::set_config_bool("panic_hotkey", !v);
    v = g_st.paused;
    if (row("##ps", "Pause optimizing", "Games still launch, nothing gets applied", v, true)) { bridge::set_paused(!v); g_st.paused = !v; }
    RowTextW = 0;
    return h + 14 * S + SettingsInternet(ImVec2(o.x, b.y + 14 * S), W);
}

static float SettingsAdvanced(ImVec2 o, float W)
{
    float y = o.y;
    auto section = [&](const char* title, const char* cap, std::initializer_list<std::pair<const char*, int>> btns, bool danger) {
        const float h = 118 * S * D();
        ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b, 0, danger ? Alpha(P.danger, 0.35f) : 0);
        Txt(Semi(), 12.5f, a + ImVec2(16 * S, 14 * S), danger ? P.danger : P.text, title);
        Txt(Body(), 11.5f, a + ImVec2(16 * S, 36 * S), P.text3, cap);
        float x = a.x + 16 * S;
        for (auto& bt : btns) {
            ImGui::PushID(bt.second);
            float w = BtnWidth(bt.first, I_None, nullptr, 12.5f);
            if (Btn("##b", ImVec2(x, b.y - 52 * S * D()), 36 * S, bt.first, danger ? B_Danger : B_Secondary, I_None, nullptr, w, 12.5f)) {
                switch (bt.second) {
                case 1: bridge::open_config_folder(); break;
                case 2: bridge::open_log_file(); break;
                case 3: bridge::submit_input("backup"); g_page = PG_Output; break;
                case 4: bridge::submit_input("restore"); g_page = PG_Output; break;
                case 5: bridge::submit_input("update"); g_page = PG_Output; break;
                case 6: bridge::submit_input("shadercache"); g_page = PG_Output; break;
                case 7: bridge::submit_input("dnsflush"); g_page = PG_Output; break;
                case 8: {   // defaults, but notices already seen stay seen
                    Settings d; d.last_version = g_set.last_version; d.notices_seen = g_set.notices_seen; d.tour_done = g_set.tour_done;
                    g_set = d; MarkDirty(); ApplyStyle(); g_rescale = true; break;
                }
                case 9: RequestQuit(); break;
                case 10: g_confirm = 1; break;
                case 11: g_confirm = 2; break;
                case 12: g_confirm = 3; break;
                }
            }
            ImGui::PopID();
            x += w + 8 * S;
        }
        y = b.y + 14 * S;
    };
    section("Files", "Your games, settings and logs live in AppData\\Local\\Optimizer",
        { {"Open config folder", 1}, {"Open log file", 2}, {"Back up configs", 3}, {"Restore latest backup", 4} }, false);
    section("Maintenance", "One-off fixes, run immediately",
        { {"Check for updates", 5}, {"Clear shader cache", 6}, {"Flush DNS", 7}, {"Reset UI settings", 8} }, false);
    section("Quit or uninstall", "Every option reverts all tweaks first",
        { {"Quit Optimizer", 9}, {"Remove app", 10}, {"Remove configs", 11}, {"Remove both", 12} }, true);

    if (g_confirm) ImGui::OpenPopup("##uninst");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(400 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##uninst", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        const char* what = g_confirm == 1 ? "the app" : g_confirm == 2 ? "all configs, logs and profiles" : "the app and all configs";
        Txt(Semi(), 15, p, P.text, "Uninstall");
        std::string msg = std::string("Optimizer will revert every tweak, close, and permanently delete ") + what + ".";
        ImGui::SetCursorScreenPos(p + ImVec2(0, 32 * S));
        ImGui::PushFont(Body(), 12.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, P.v_text2);
        ImGui::PushTextWrapPos(p.x + w);
        ImGui::TextUnformatted(msg.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        p.y = ImGui::GetCursorScreenPos().y + 18 * S;
        float dw = BtnWidth("Delete", I_None, nullptr);
        if (Btn("##del", ImVec2(p.x + w - dw, p.y), 38 * S, "Delete", B_Danger)) {
            const char* arg = g_confirm == 1 ? "app" : g_confirm == 2 ? "config" : "all";
            bridge::submit_input(std::string("uninstall ") + arg);
            bridge::submit_input("YES");
            g_confirm = 0;
            ImGui::CloseCurrentPopup();
        }
        float cw = BtnWidth("Cancel", I_None, nullptr);
        if (Btn("##cn", ImVec2(p.x + w - dw - 10 * S - cw, p.y), 38 * S, "Cancel", B_Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            g_confirm = 0;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    return y - o.y;
}

void PageSettings(ImVec2 o, float W)
{
    PageHeader(o, "Settings", "Everything saves instantly and applies live");
    if (g_set_tab == 0) {
        float bw = BtnWidth("Reset appearance", I_None, nullptr, 12.5f);
        if (Btn("##ra", ImVec2(o.x + W - bw, o.y + 2 * S), 36 * S, "Reset appearance", B_Ghost, I_None, nullptr, bw, 12.5f)) {
            Settings d;
            g_set.theme = d.theme; g_set.accent = d.accent; g_set.bg = d.bg; g_set.surface = d.surface;
            g_set.text = d.text; g_set.warn = d.warn; g_set.danger = d.danger; g_set.font = d.font;
            g_set.radius = d.radius; g_set.ring_thickness = d.ring_thickness; g_set.ring_shows = d.ring_shows;
            g_set.speed_lines = d.speed_lines; g_set.animations = d.animations; g_set.anim_speed = d.anim_speed;
            g_set.glow = d.glow; g_set.glow_strength = d.glow_strength;
            MarkDirty(); ApplyStyle();
        }
    }
    const char* tabs[] = { "Appearance", "Layout", "Behavior", "Advanced" };
    float y = o.y + 56 * S * D();
    static int shown_tab = g_set_tab;   // page entry has its own fade; this one is for tab switches
    static double tab_at = 0;
    if (Segmented("##tabs", ImVec2(o.x, y), 440 * S, 40 * S, tabs, 4, &g_set_tab) || shown_tab != g_set_tab) {
        shown_tab = g_set_tab; tab_at = ATime();
    }
    y += 40 * S + 16 * S * D();
    float h = 0;
    FadeIn fade(tab_at, 0.26f, 8.f);   // tab content eases in under the tabs
    switch (g_set_tab) {
    case 0: h = SettingsAppearance(ImVec2(o.x, y), W); break;
    case 1: h = SettingsLayout(ImVec2(o.x, y), W); break;
    case 2: h = SettingsBehavior(ImVec2(o.x, y), W); break;
    case 3: h = SettingsAdvanced(ImVec2(o.x, y), W); break;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y + h));
    ImGui::Dummy(ImVec2(1, 8 * S));
}
