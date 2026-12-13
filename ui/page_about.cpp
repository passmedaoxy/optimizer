// page_about.cpp: About page: version, updates, release notes, how it works.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: ABOUT
// ============================================================

static bool g_howto = false;

static void HowItWorksModal()
{
    if (g_howto) { ImGui::OpenPopup("##howto"); g_howto = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(540 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22 * S, 20 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##howto", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        Txt(Semi(), 16, p, P.text, "How Optimizer works");
        bool hov;
        if (Hit("##hx", ImVec2(p.x + w - 26 * S, p.y - 4 * S), ImVec2(26 * S, 26 * S), &hov) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        DrawIcon(I_Close, ImVec2(p.x + w - 13 * S, p.y + 9 * S), 14, hov ? P.text : P.text3);
        p.y += 38 * S;

        struct Sec { Icon ic; const char* title; const char* body; };
        static const Sec secs[] = {
            { I_Radar, "Spotting your game",
              "Optimizer watches running processes for the games on your list. With auto-detection on, it also keeps an eye on apps it "
              "doesn't know, checking three signals: fullscreen, sustained CPU above 30%, and a graphics API being loaded. When two of the "
              "three match, it asks whether to add the app as a game." },
            { I_Sliders, "What gets applied",
              "Your active preset decides which of the tweaks run: Safe, Balanced, Aggressive, or one you made. A game can have its own "
              "preset that overrides the global one. Open any tweak on the Tweaks page to read what it does for performance and what it "
              "costs." },
            { I_Revert, "Putting it all back",
              "Before each tweak changes something, the old value is saved. When the game closes, everything is restored before the next "
              "game can be picked up. Quitting (the X button, the tray's Exit, or the exit command) ends the session the same way. If "
              "Optimizer crashes mid-game, it restores everything the next time it starts. Ctrl + Alt + R reverts it all instantly." },
            { I_Shield, "What it doesn't do",
              "No permanent changes. The one exception is Dynamic tick off, which needs a reboot both to apply and to undo. No drivers, "
              "no scheduled tasks, and it only starts with Windows if you turn that on. Its files stay in AppData\\Local\\Optimizer." },
        };
        const float body_w = w - 30 * S;
        for (auto& s : secs) {
            DrawIcon(s.ic, ImVec2(p.x + 8 * S, p.y + 8 * S), 15, P.accent);
            Txt(Semi(), 13, ImVec2(p.x + 26 * S, p.y), P.accent, s.title);
            p.y += 24 * S;
            const ImVec2 ts = Body()->CalcTextSizeA(12.f * FS(), FLT_MAX, body_w, s.body);
            DL()->AddText(Body(), 12.f * FS(), ImVec2(p.x + 26 * S, p.y), P.text2, s.body, nullptr, body_w);
            p.y += ts.y + 18 * S;
        }
        const float cw = BtnWidth("Close", I_None, nullptr);
        if (Btn("##hcl", ImVec2(p.x + w - cw, p.y), 36 * S, "Close", B_Secondary)) ImGui::CloseCurrentPopup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 36 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

bool g_about_notes = false;   // scroll to "What's new" (the notice card's button)

void PageAbout(ImVec2 o, float W)
{
    const std::string ver = "v" + g_st.version;
    PageHeader(o, "About", ("Optimizer " + ver).c_str());
    float y = o.y + 62 * S * D();
    const float cx = o.x + W * 0.5f;

    // hero
    {
        LateCard card(ImVec2(o.x, y), W);
        float yy = y + 30 * S;
        DrawLogo(ImVec2(cx, yy + 16 * S), 40, P.accent);
        yy += 48 * S;
        CenterText(Semi(), 22, cx, yy, P.text, "Optimizer"); yy += 34 * S;
        CenterText(Body(), 11.5f, cx, yy, P.text3, (ver + "  -  Windows 10/11 x64").c_str()); yy += 28 * S;
        yy += CenterWrap(Body(), 12.5f,
            "Spots when you launch a game and tunes Windows for it: CPU scheduling, power, memory, network and more. "
            "When the game closes, every change is put back. Nothing is left behind.", cx, yy, std::min(W - 80 * S, 520 * S), P.text2);
        yy += 22 * S;
        // stats
        int total_sec = 0;
        for (auto& s : g_hist) total_sec += s.duration_sec;
        const int all_sec = (int)std::max<double>(g_life.seconds, total_sec);
        const std::string stats[3][2] = {
            { std::to_string(g_st.games_configured), "Games configured" },
            { std::to_string(g_st.total_features), "Tweaks available" },
            { all_sec <= 0 ? "0m" : Duration(all_sec), "Time optimized" },
        };
        const float tw = (W - 40 * S - 24 * S) / 3.f, th = 70 * S;
        for (int i = 0; i < 3; ++i) {
            const ImVec2 a(o.x + 20 * S + i * (tw + 12 * S), yy), b(a.x + tw, yy + th);
            DL()->AddRectFilled(a, b, P.surf2, Rad(12));
            CenterText(Semi(), 20, (a.x + b.x) * 0.5f, a.y + 14 * S, P.accent, stats[i][0].c_str());
            CenterText(Body(), 11, (a.x + b.x) * 0.5f, a.y + 44 * S, P.text3, stats[i][1].c_str());
        }
        yy += th + 18 * S;
        const float bw = BtnWidth("How it works", I_Info, nullptr, 12.5f);
        const float tw2 = BtnWidth("Replay the tour", I_Play, nullptr, 12.5f);
        const float dw = *DISCORD_INVITE ? BtnWidth("Discord", I_Discord, nullptr, 12.5f) : 0.f;
        const float bx = cx - (bw + 8 * S + tw2 + (dw > 0 ? 8 * S + dw : 0.f)) * 0.5f;
        if (Btn("##how", ImVec2(bx, yy), 36 * S, "How it works", B_Secondary, I_Info, nullptr, bw, 12.5f)) g_howto = true;
        if (Btn("##tour", ImVec2(bx + bw + 8 * S, yy), 36 * S, "Replay the tour", B_Ghost, I_Play, nullptr, tw2, 12.5f)) StartTour();
        if (dw > 0) {
            if (Btn("##discord", ImVec2(bx + bw + tw2 + 16 * S, yy), 36 * S, "Discord", B_Ghost, I_Discord, nullptr, dw, 12.5f))
                bridge::open_url(DISCORD_INVITE);
            Tip("Join the Optimizer Discord: help, ideas and news (opens in your browser)");
        }
        yy += 36 * S + 24 * S;
        y += card.End(yy) + 14 * S;
    }
    // ---- updates ----
    {
        std::string latest;
        int state = 0;
        bridge::update_info(latest, state);
        if (state == 6 && !(bridge::config_int("offline", 0) > 0)) state = 0;   // Offline mode was turned off since
        const ImVec2 a(o.x, y), b(o.x + W, y + 68 * S);
        Card(a, b);
        Label(a + ImVec2(18 * S, 13 * S), "UPDATES");
        const float ty = a.y + 36 * S;   // centered in the space under the label
        ImU32 col = P.text;
        std::string line, sub;
        switch (state) {
        case 1: line = "Checking for updates..."; col = P.text2; break;
        case 2: line = "You're up to date"; col = P.accent; sub = "Newest is v" + latest; break;
        case 3: line = "Version " + latest + " is available"; col = P.warn; sub = "You have " + ver; break;
        case 4: line = "Couldn't check right now"; col = P.text2; sub = "No connection, or GitHub didn't answer"; break;
        case 6: line = "Offline mode is on"; col = P.text2; sub = "Turn it off in Settings > Behavior to check"; break;
        case 5: line = "You're past the latest release"; col = P.accent; sub = "Do you have early access? Newest public is v" + latest; break;
        default: line = "Not checked yet"; col = P.text2; break;
        }
#ifdef OPTIMIZER_DEV
        if (state == 2 || state == 5) { line = "You're in the Dev build"; sub = "Of course you're on the latest update"; }
#endif
        float lx = a.x + 18 * S;
        const float mid = ty + TextSize(Semi(), 12.5f, "Ag").y * 0.5f;   // line up with the middle of the text
        if (state == 2) { DrawIcon(I_Check, ImVec2(lx + 6 * S, mid), 13, P.accent); lx += 17 * S; }
        else if (state == 5) { DrawIcon(I_Zap, ImVec2(lx + 6 * S, mid), 13, P.accent); lx += 17 * S; }
        else if (state == 3) { DL()->AddCircleFilled(ImVec2(lx + 4 * S, mid), 4 * S, P.warn); lx += 15 * S; }
        else if (state == 1) {   // small spinner while it asks
            const float spin = (float)ATime() * 5.f;
            DL()->PathArcTo(ImVec2(lx + 6 * S, mid), 6 * S, spin, spin + 4.2f, 16);
            DL()->PathStroke(P.text2, 0, 2 * S);
            WantFrames(0.15);
            lx += 18 * S;
        }
        Txt(Semi(), 12.5f, ImVec2(lx, ty), col, line.c_str());
        if (!sub.empty())
            Txt(Body(), 11.5f, ImVec2(lx + TextSize(Semi(), 12.5f, line.c_str()).x + 10 * S, ty + 1 * S), P.text3, sub.c_str());

        const char* label = state == 3 ? "Update now" : state == 1 ? "Checking" : "Check for updates";
        const float bw = BtnWidth(label, I_Download, nullptr, 12.5f);
        if (Btn("##upd", ImVec2(b.x - 16 * S - bw, a.y + 16 * S), 36 * S, label,
                state == 3 ? B_Accent : B_Secondary, I_Download, nullptr, bw, 12.5f) && state != 1) {
            if (state == 3) { bridge::submit_input("update"); g_page = PG_Output; }
            else bridge::check_updates();
        }
        Tip(state == 3 ? "Downloads the new version and restarts Optimizer"
                       : "Asks GitHub for the newest released version");
        y = b.y + 14 * S;
    }
    // ---- what's new ----
    if (g_about_notes) {   // bring the release notes into view
        g_about_notes = false;
        ImGui::SetCursorScreenPos(ImVec2(o.x, y - 12 * S));
        ImGui::SetScrollHereY(0.f);
    }
    {
        static std::set<std::string> open_rel;   // expanded releases
        static bool first = true;
        std::vector<UiRelease> rels;
        int cstate = 0;
        bridge::changelog(rels, cstate);
        if (first) { first = false; bridge::load_changelog(false); for (auto& r : rels) if (r.installed || r.newer) open_rel.insert(r.version); }

        const float rowh = 38 * S;
        // Notes are laid out like the GitHub page: section titles, then bullets that
        // wrap onto more lines when they're long.
        const float bullet_x = 40 * S, wrap_w = W - bullet_x - 28 * S;
        auto line_h = [&](const UiNoteLine& l, bool first) {
            if (l.heading) return (first ? 2 * S : 12 * S) + TextSize(Semi(), 12, "Ag").y + 6 * S;
            return Body()->CalcTextSizeA(12.f * FS(), FLT_MAX, wrap_w, l.text.c_str()).y + 5 * S;
        };
        auto note_h = [&](const UiRelease& r) {
            float h2 = 8 * S;
            for (size_t k = 0; k < r.lines.size(); ++k) h2 += line_h(r.lines[k], k == 0);
            return h2 + 12 * S;
        };
        // heights first, so the card can be drawn behind the rows
        std::vector<float> ext(rels.size());
        float h = 44 * S + 8 * S;
        for (size_t i = 0; i < rels.size(); ++i) {
            ImGui::PushID(rels[i].version.c_str());
            ext[i] = Ease(ImGui::GetID("##rel"), open_rel.count(rels[i].version) ? note_h(rels[i]) : 0.f, 16.f);
            ImGui::PopID();
            h += rowh + ext[i];
        }
        if (rels.empty()) h = 44 * S + 34 * S;
        const ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        Label(a + ImVec2(18 * S, 14 * S), "WHAT'S NEW");
        {
            const float bw = BtnWidth("Refresh", I_None, nullptr, 11.5f);
            if (Btn("##clr", ImVec2(b.x - 14 * S - bw, a.y + 8 * S), 28 * S, cstate == 1 ? "Loading" : "Refresh", B_Ghost, I_None, nullptr, bw, 11.5f)
                && cstate != 1) bridge::load_changelog(true);
            Tip("Fetches the release notes from GitHub");
        }
        if (rels.empty()) {
            const char* msg = cstate == 1 ? "Loading release notes..." : (bridge::config_int("offline", 0) > 0) ? "Offline mode is on, so the release notes aren't loaded"
                            : cstate == 3 ? "Couldn't load the release notes" : "No releases yet";
            Txt(Body(), 12, a + ImVec2(18 * S, 44 * S), P.text3, msg);
            if (cstate == 1) WantFrames(0.15);
        }
        float ry = a.y + 40 * S;
        for (size_t i = 0; i < rels.size(); ++i) {
            const UiRelease& r = rels[i];
            ImGui::PushID(r.version.c_str());
            const bool open = open_rel.count(r.version) > 0;
            bool hov;
            const ImVec2 ra(a.x + 8 * S, ry + 2 * S), rb(b.x - 8 * S, ry + rowh - 2 * S);
            if (Hit("##rr", ra, rb - ra, &hov)) { if (open) open_rel.erase(r.version); else open_rel.insert(r.version); }
            const float ht = HoverT("##h", hov);
            if (ht > 0.01f) DL()->AddRectFilled(ra, rb, Alpha(P.surf2, 0.6f * ht), Rad(9));
            const float cy = ry + rowh * 0.5f;
            const std::string vs = "v" + r.version;
            const ImU32 vcol = r.newer ? P.warn : r.installed ? P.accent : P.text;
            Txt(Semi(), 13, ImVec2(a.x + 18 * S, cy - TextSize(Semi(), 13, vs.c_str()).y * 0.5f), vcol, vs.c_str());
            float tx = a.x + 18 * S + TextSize(Semi(), 13, vs.c_str()).x + 10 * S;
            if (r.installed || r.newer) {   // little tag next to the version
                const char* t = r.installed ? "Installed" : "New";
                const ImU32 col = r.installed ? P.accent : P.warn;
                const ImVec2 ts = TextSize(Body(), 10.5f, t);
                const ImVec2 ta(tx, cy - ts.y * 0.5f - 2 * S);
                DL()->AddRectFilled(ta, ta + ts + ImVec2(12 * S, 4 * S), Alpha(col, 0.14f), 6 * S);
                Txt(Body(), 10.5f, ta + ImVec2(6 * S, 2 * S), col, t);
                tx += ts.x + 18 * S;
            }
            if (!r.date.empty()) {
                const ImVec2 ds = TextSize(Body(), 11, r.date.c_str());
                Txt(Body(), 11, ImVec2(b.x - 40 * S - ds.x, cy - ds.y * 0.5f), P.text3, r.date.c_str());
            }
            DrawIcon(open ? I_ChevronUp : I_ChevronDown, ImVec2(b.x - 24 * S, cy), 12, LerpCol(P.text3, P.text2, ht));
            if (ext[i] > 0.5f) {
                const float alpha = std::clamp(ext[i] / std::max(note_h(r), 1.f), 0.f, 1.f);
                DL()->PushClipRect(ImVec2(a.x, ry + rowh), ImVec2(b.x, ry + rowh + ext[i]), true);
                float ly = ry + rowh + 8 * S;
                const float body_h = TextSize(Body(), 12, "Ag").y;
                for (size_t k = 0; k < r.lines.size(); ++k) {
                    const UiNoteLine& line = r.lines[k];
                    if (line.heading) {
                        ly += k == 0 ? 2 * S : 12 * S;
                        Txt(Semi(), 12, ImVec2(a.x + 22 * S, ly), Alpha(P.text, alpha), line.text.c_str());
                        ly += TextSize(Semi(), 12, "Ag").y + 6 * S;
                    }
                    else {
                        DL()->AddCircleFilled(ImVec2(a.x + 30 * S, ly + body_h * 0.5f), 2.5f * S, Alpha(P.text3, alpha));
                        DL()->AddText(Body(), 12.f * FS(), ImVec2(a.x + bullet_x, ly), Alpha(P.text2, alpha), line.text.c_str(), nullptr, wrap_w);
                        ly += line_h(line, k == 0);
                    }
                }
                DL()->PopClipRect();
            }
            if (i + 1 < rels.size()) DL()->AddLine(ImVec2(a.x + 16 * S, ry + rowh + ext[i]), ImVec2(b.x - 16 * S, ry + rowh + ext[i]), P.line_soft, 1.f);
            ImGui::PopID();
            ry += rowh + ext[i];
        }
        y = b.y + 14 * S;
    }
    // ---- build info ----
    {
        static const std::string dir = bridge::config_dir();
        char msvc[64];   // _MSC_VER 1944 means compiler 19.44 (Visual Studio 2022)
        snprintf(msvc, sizeof(msvc), "MSVC %d.%02d (Visual Studio 2022), C++17, x64", _MSC_VER / 100, _MSC_VER % 100);
        const std::pair<const char*, std::string> rows[] = {
            { "Version",    g_st.version },
            { "Build",      msvc },
            { "Config",     dir },
            { "Requires",   "Windows 10 or 11 (x64), run as administrator" },
            { "Built with", "Dear ImGui, DirectX 11, nlohmann/json" },
            { "Fonts",      "Sora, Inter, Geist, Manrope, Outfit, JetBrains Mono (SIL Open Font License)" },
            { "License",    "Free and open source: GNU GPL v3" },
        };
        float label_w = 0;   // one column for the labels, one for the values
        for (auto& r : rows) label_w = std::max(label_w, TextSize(Body(), 11.5f, r.first).x);
        label_w += 26 * S;
        const float lh = 20 * S;
        const ImVec2 a(o.x, y), b(o.x + W, y + 40 * S + IM_ARRAYSIZE(rows) * lh + 10 * S);
        Card(a, b);
        Label(a + ImVec2(18 * S, 14 * S), "BUILD INFO");
        for (int i = 0; i < IM_ARRAYSIZE(rows); ++i) {
            const float ry = a.y + 40 * S + i * lh;
            Txt(Body(), 11.5f, ImVec2(a.x + 18 * S, ry), P.text3, rows[i].first);
            TxtClip(Body(), 11.5f, ImVec2(a.x + 18 * S + label_w, ry), P.text2, rows[i].second, W - 36 * S - label_w);
        }
        y = b.y;
    }
    HowItWorksModal();
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 8 * S));
}

// Config files changed underneath us (profile load, restore, reset, raw edit): reload everything.
void CheckConfigEpoch()
{
    static unsigned epoch = bridge::config_epoch();
    if (bridge::config_epoch() == epoch) return;
    epoch = bridge::config_epoch();
    LoadSettings(); ApplyStyle(); g_rescale = true;
    g_raw_loaded = -1; g_lists_at = -100; g_profs_at = -100;
    const double t = ImGui::GetTime();
    bridge::status(g_st); bridge::presets(g_presets); bridge::games(g_games);
    g_st_at = g_presets_at = g_games_at = t;
}
