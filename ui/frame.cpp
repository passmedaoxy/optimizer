// frame.cpp: Each frame's outer parts: title bar, sidebar rail, the root that lays out the page, tooltip card,
// dev frame-time readout.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// FRAME: TITLE BAR + RAIL
// ============================================================

float g_title_hot_w = 0;   // set each frame by the title bar; the window proc keeps it out of the drag area

static void DrawTitlebar(float W)
{
    const float h = TITLE_H * S;
    DL()->AddLine(ImVec2(0, h - 0.5f), ImVec2(W, h - 0.5f), P.line_soft, 1.f);
    DrawLogo(ImVec2(24 * S, h * 0.5f), 20, P.text);
    ImVec2 ts = TextSize(Semi(), 13, "Optimizer");
    Txt(Semi(), 13, ImVec2(42 * S, (h - ts.y) * 0.5f), P.text, "Optimizer");
    ImVec2 vs = TextSize(Body(), 11, g_st.version.c_str());
    Txt(Body(), 11, ImVec2(42 * S + ts.x + 9 * S, (h - vs.y) * 0.5f + 1 * S), P.text3, g_st.version.c_str());
#ifdef OPTIMIZER_DEV
    {   // never mistake the Dev build for the real one
        const ImVec2 bs = TextSize(Semi(), 10, "DEV");
        const ImVec2 a(42 * S + ts.x + 9 * S + vs.x + 10 * S, (h - bs.y) * 0.5f - 2 * S);
        DL()->AddRectFilled(a, a + bs + ImVec2(12 * S, 4 * S), Alpha(P.warn, 0.18f), 5 * S);
        Txt(Semi(), 10, a + ImVec2(6 * S, 2 * S), P.warn, "DEV");
    }
#endif

    // [ minimize ] [ hide to tray ] [ quit ]
    const float bw = 46 * S;
    const float news_w = DrawNewsButton(W - bw * 3);
    DrawLetterButton(W - bw * 3 - news_w - 4 * S);
    g_title_hot_w = bw * 3 + news_w + 4 * S + 40 * S;   // window buttons, the bell, room for the envelope
    auto button = [&](const char* id, int slot, Icon ic, bool danger, const char* tip) {
        ImVec2 a(W - bw * (3 - slot), 0);
        bool hov;
        bool c = Hit(id, a, ImVec2(bw, h), &hov);
        ImGui::PushID(id);
        const float ht = HoverT("##h", hov, 26.f);
        ImGui::PopID();
        const ImU32 fill = danger ? IM_COL32(196, 43, 28, 255) : P.surf2;
        if (ht > 0.01f) DL()->AddRectFilled(a, a + ImVec2(bw, h), Alpha(fill, ht));
        DrawIcon(ic, a + ImVec2(bw * 0.5f, h * 0.5f), 15, LerpCol(P.text2, danger ? IM_COL32_WHITE : P.text, ht));
        Tip(tip);
        return c;
    };
    g_rect_title = ImVec4(W - bw * 2, 0, W, h);   // tray + quit
    if (button("##min", 0, I_Minus, false, "Minimize")) ShowWindow(g_hwnd, SW_MINIMIZE);
    if (button("##tray", 1, I_Tray, false, "Hide to tray (keeps optimizing)")) ui_hide();
    if (button("##quit", 2, I_Close, true, "Quit: ends any session and reverts every tweak")) RequestQuit();
}

float RailWidth() { return (g_set.rail_labels ? 184.f : 64.f) * S; }

static void DrawRail(float H)
{
    const float y0 = TITLE_H * S, w = RailWidth();
    if (P.rail_fill) DL()->AddRectFilled(ImVec2(0, y0), ImVec2(w, H), P.rail_fill);
    DL()->AddLine(ImVec2(w - 0.5f, y0), ImVec2(w - 0.5f, H), P.line_soft, 1.f);
    const bool labels = g_set.rail_labels;
    const float item_h = 44 * S, gap = 6 * S;
    const ImVec2 sz = labels ? ImVec2(w - 20 * S, item_h * 0.86f) : ImVec2(item_h, item_h);
    const float x0 = labels ? 10 * S : (w - item_h) * 0.5f;
    const float bstep = labels ? item_h * 0.86f + 2 * S : item_h + gap;
    // Top group from the top, bottom group from the bottom, with the slack between them.
    // When the window is too short for that slack to stay at least one normal gap, the two
    // groups become one evenly spaced list, so the gap between them always matches the
    // gap between icons (and everything tightens together).
    const float first = y0 + 14 * S;
    const float last = H - 14 * S - sz.y;   // top of the bottom-most item
    const float bottom_first = last - (PG_COUNT - 1 - PG_RAIL_TOP) * bstep;
    const bool tight = bottom_first - first < PG_RAIL_TOP * bstep;
    const float step = tight ? std::max((last - first) / (PG_COUNT - 1), sz.y + 2 * S) : bstep;
    auto item_y = [&](int pg) {
        if (tight) return first + pg * step;
        return pg < PG_RAIL_TOP ? first + pg * bstep : bottom_first + (pg - PG_RAIL_TOP) * bstep;
    };
    // The selection pill glides to the active page; an accent tick rides its left edge.
    {
        ImGuiStorage* st = ImGui::GetStateStorage();
        const ImGuiID layout_id = ImGui::GetID("##raillayout");
        const float layout = labels ? 1.f : 0.f;
        const ImGuiID pill_id = ImGui::GetID("##railpill");
        if (st->GetFloat(layout_id, -1.f) != layout) {   // sidebar style changed: snap, don't fly
            st->SetFloat(layout_id, layout);
            st->SetFloat(pill_id, item_y(g_page));
        }
        float vel = 0;
        const float py = Spring(pill_id, item_y(g_page), 380.f, 36.f, &vel);
        const float stretch = std::min(std::fabs(vel) * 0.012f, 10.f * S);   // elongates mid-flight
        ImVec2 a(x0, py - stretch * 0.5f), b(x0 + sz.x, py + sz.y + stretch * 0.5f);
        DL()->AddRectFilled(a, b, P.rail_pill, Rad(12));
        const ImVec2 ta(a.x - (labels ? 6 : 4) * S, a.y + 12 * S), tb(a.x - (labels ? 3 : 1.5f) * S, b.y - 12 * S);
        if (GlowAll()) GlowRect(DL(), ta, tb, 2 * S, 8 * S, Alpha(P.accent, 0.45f));
        DL()->AddRectFilled(ta, tb, P.accent, 2 * S);
    }
    auto item = [&](int pg, float yy) {
        ImVec2 a(x0, yy);
        g_rail_rects[pg] = ImVec4(a.x, a.y, a.x + sz.x, a.y + sz.y);
        ImGui::PushID(pg);
        bool hov;
        if (Hit("##nav", a, sz, &hov) && g_page != pg) { g_page = pg; RefreshData(true); }
        const bool on = g_page == pg;
        const float ht = HoverT("##h", hov && !on);
        const float ot = HoverT("##o", on, 16.f);
        ImGui::PopID();
        if (ht > 0.01f) DL()->AddRectFilled(a, a + sz, Alpha(P.rail_pill, 0.55f * ht), Rad(12));
        ImU32 col = LerpCol(LerpCol(P.rail_icon, P.rail_label_on, ht), P.accent, ot);
        if (labels) {
            DrawIcon(PAGE_ICONS[pg], ImVec2(a.x + 20 * S, a.y + sz.y * 0.5f), 18, col);
            ImVec2 ts = TextSize(on ? Semi() : Body(), 13, PAGE_NAMES[pg]);
            Txt(on ? Semi() : Body(), 13, ImVec2(a.x + 40 * S, a.y + (sz.y - ts.y) * 0.5f), on ? P.rail_label_on : LerpCol(P.rail_label, P.rail_label_on, ht), PAGE_NAMES[pg]);
            if (pg == PG_Games && g_st.games_configured > 0) {
                std::string n = std::to_string(g_st.games_configured);
                ImVec2 ns = TextSize(Body(), 11, n.c_str());
                ImVec2 ba(a.x + sz.x - ns.x - 20 * S, a.y + (sz.y - ns.y) * 0.5f - 2 * S);
                DL()->AddRectFilled(ba, ba + ns + ImVec2(12 * S, 4 * S), P.rail_pill, 6 * S);
                Txt(Body(), 11, ba + ImVec2(6 * S, 2 * S), P.rail_label, n.c_str());
            }
        }
        else {
            DrawIcon(PAGE_ICONS[pg], a + sz * 0.5f, 20, col);
            char tip[48];   // Ctrl+1..9 open the first nine pages, Ctrl+0 is Settings
            if (pg < 9) snprintf(tip, sizeof(tip), "%s   Ctrl+%d", PAGE_NAMES[pg], pg + 1);
            else if (pg == PG_Settings) snprintf(tip, sizeof(tip), "%s   Ctrl+0", PAGE_NAMES[pg]);
            else snprintf(tip, sizeof(tip), "%s", PAGE_NAMES[pg]);
            Tip(tip);
        }
        if (pg == PG_Detection && g_disc_pending) {   // unanswered "new game" prompt
            ImVec2 dot = labels ? ImVec2(a.x + sz.x - 14 * S, a.y + sz.y * 0.5f) : ImVec2(a.x + sz.x - 10 * S, a.y + 10 * S);
            if (GlowAll()) GlowDot(DL(), dot, 4 * S, 6 * S, Alpha(P.warn, 0.5f));
            DL()->AddCircleFilled(dot, 4 * S, P.warn);
        }
    };
    for (int pg = PG_Overview; pg < PG_COUNT; ++pg) item(pg, item_y(pg));
}

// The tooltip card: near the cursor, kept inside the window (above the cursor when
// there's no room below), a soft shadow, fading and rising a few pixels as it appears.
static void DrawTip(float W, float H)
{
    ImVec2 m = ImGui::GetIO().MousePos;
    if (g_dev_tip && g_tip_text.empty()) { g_tip_text = "Hide to tray (keeps optimizing)"; g_tip_alpha = 1.f; m = ImVec2(W - 70 * S, 30 * S); }
    if (g_tip_text.empty()) return;
    const float a = g_tip_alpha;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float px = 12.f, padx = 11 * S, pady = 7 * S, wrap = 280 * S;
    const ImVec2 ts = Body()->CalcTextSizeA(px * FS(), FLT_MAX, wrap, g_tip_text.c_str());
    const ImVec2 sz(ts.x + padx * 2, ts.y + pady * 2);
    ImVec2 p(m.x + 12 * S, m.y + 22 * S);
    if (p.y + sz.y > H - 8 * S) p.y = m.y - 10 * S - sz.y;   // no room below: above the cursor
    p.x = std::clamp(p.x, 8 * S, std::max(8 * S, W - 8 * S - sz.x));
    p.y = std::max(p.y, 8 * S) + (1.f - a) * 4 * S;
    const ImVec2 q = p + sz;
    ShadowRect(dl, p, q, Rad(9), 16 * S, IM_COL32(0, 0, 0, (int)(70 * a)));
    dl->AddRectFilled(p, q, Alpha(P.surf2, a), Rad(9));
    dl->AddRect(p, q, Alpha(P.line, a), Rad(9), 0, 1.f);
    dl->AddText(Body(), px * FS(), p + ImVec2(padx, pady), Alpha(P.text, a), g_tip_text.c_str(), nullptr, wrap);
    g_tip_text.clear();
}

static void DrawDevFps(float W)
{
    if (!g_dev_fps) return;
    const ImGuiIO& io = ImGui::GetIO();
    char b[64]; snprintf(b, sizeof(b), "%.0f fps  %.1f ms", io.Framerate, io.DeltaTime * 1000.f);
    const ImVec2 ts = TextSize(F_mono, 11, b);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 p(W - 150 * S - ts.x, (TITLE_H * S - ts.y) * 0.5f);
    dl->AddText(F_mono, 11 * FS(), p, P.warn, b);
}

// ============================================================
// ROOT
// ============================================================

bool g_dev_hide_in_frame = false;   // preview: hide the way the title bar button does

void DrawRoot()
{
    ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    g_modal = false;
    CheckConfigEpoch();
    BuildPalette();
    {   // a season starting or ending recolors the ImGui-drawn bits too
        static Season shown = SEASON_NONE;
        if (CurrentSeason() != shown) { shown = CurrentSeason(); ApplyStyle(); }
    }

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar();
    DL()->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), P.bg);
    DrawSeasonAmbient(W, H);
    ImGui::PushFont(Body(), 13);

    // keyboard shortcuts: Ctrl+1..9 pages in sidebar order, Ctrl+0 Settings, Ctrl+F tweak search
    if (io.KeyCtrl && !io.WantTextInput && !g_quit_req && g_tour < 0 && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId)) {
        static const ImGuiKey nums[10] = { ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4, ImGuiKey_5,
                                           ImGuiKey_6, ImGuiKey_7, ImGuiKey_8, ImGuiKey_9, ImGuiKey_0 };
        for (int i = 0; i < 9 && i < PG_COUNT; ++i)
            if (ImGui::IsKeyPressed(nums[i], false)) g_page = i;
        if (ImGui::IsKeyPressed(nums[9], false)) g_page = PG_Settings;   // Ctrl+0
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) { g_page = PG_Tweaks; g_tw_focus = true; }
    }
    DrawTitlebar(W);
    if (g_dev_hide_in_frame) { g_dev_hide_in_frame = false; ui_hide(); }
    DrawRail(H);

    const float rail = RailWidth();
    const ImVec2 ca(rail, TITLE_H * S), csz(W - rail, H - TITLE_H * S);
    const ImVec2 pad(30 * S, 24 * S * D());
    ImGui::SetCursorScreenPos(ca);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
    // page switch: restart the entrance animation and the scroll position
    static int    shown_page = -1;
    // Smooth wheel scrolling: we glide our own fractional position and hand ImGui the
    // rounded pixel. (Reading ImGui's rounded value back each frame made the steps
    // uneven and let the glide stall a few pixels short.)
    static float  scroll_target = 0, scroll_pos = 0;
    const bool entered = shown_page != g_page;
    if (entered) {
        shown_page = g_page; g_page_at = ATime();
        scroll_target = scroll_pos = 0;
        if (g_page == PG_Overview) g_ring_reset = true;
    }
    const bool fixed = g_page == PG_Overview || g_page == PG_Output;
    // wheel scrolling is done by hand (below) so it can glide
    ImGui::BeginChild("##page", csz, ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_NoScrollWithMouse | (fixed ? ImGuiWindowFlags_NoScrollbar : 0));
    ImGui::PopStyleVar();
    const float popup_need = g_popup_need;   // from last frame's dropdowns
    g_popup_need = 0;
    g_page_win = fixed ? nullptr : ImGui::GetCurrentWindow();
    if (entered) ImGui::SetScrollY(0);
    else if (!fixed) {
        const float cur = ImGui::GetScrollY(), max = ImGui::GetScrollMaxY();
        // someone else moved it (scrollbar drag, keyboard nav, content shrank): adopt that
        if (std::fabs(cur - std::round(scroll_pos)) > 1.f) scroll_pos = scroll_target = cur;
        if (ImGui::IsWindowHovered() && io.MouseWheel != 0.f && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
            scroll_target -= io.MouseWheel * 110.f * S;
        if (popup_need > 0) scroll_target = std::max(scroll_target, popup_need - ImGui::GetWindowHeight());   // bring an open list into view
        if (g_dev_ov_bottom) scroll_target = scroll_pos = max;   // preview: show the bottom
        scroll_target = std::clamp(scroll_target, 0.f, max);
        scroll_pos = std::clamp(scroll_pos, 0.f, max);
        const float gap = scroll_target - scroll_pos;
        if (std::fabs(gap) > 0.25f) {
            scroll_pos = Anim() ? scroll_pos + gap * (1.f - std::exp(-18.f * Dt())) : scroll_target;
            if (std::fabs(scroll_target - scroll_pos) < 0.25f) scroll_pos = scroll_target;
            WantFrames(0.05);
        }
        else scroll_pos = scroll_target;
        const float px = std::round(scroll_pos);
        if (px != cur) ImGui::SetScrollY(px);
        if (g_dev_scroll_log) fprintf(g_dev_scroll_log, "%d cur=%.1f max=%.1f target=%.1f next=%.1f wheel=%.2f\n",
            ImGui::GetFrameCount(), cur, max, scroll_target, scroll_pos, io.MouseWheel);
    }
    {
        FadeIn page_fade(g_page_at, 0.32f, 12.f);
        ImGui::PushID(g_page);
        ImVec2 o = ImGui::GetCursorScreenPos();
        const float cw = ImGui::GetContentRegionAvail().x;
        const float ch = csz.y - pad.y * 2;
        switch (g_page) {
        case PG_Overview:  PageOverview(o, cw, ch); break;
        case PG_Games:     PageGames(o, cw); break;
        case PG_Tweaks:    PageTweaks(o, cw); break;
        case PG_Detection: PageDetection(o, cw); break;
        case PG_History:   PageHistory(o, cw); break;
        case PG_Profiles:  PageProfiles(o, cw); break;
        case PG_Config:    PageConfig(o, cw); break;
        case PG_Output:    PageOutput(o, cw, ch); break;
        case PG_Feedback:  PageFeedback(o, cw); break;
        case PG_About:     PageAbout(o, cw); break;
        case PG_Settings:  PageSettings(o, cw); break;
#ifdef OPTIMIZER_DEV
        case PG_Dev:       PageDev(o, cw); break;
#endif
        }
        ImGui::PopID();
    }
    if (!fixed) {   // room for a dropdown hanging past the end; eases away when it closes
        ImGuiWindow* win = ImGui::GetCurrentWindow();
        const float end = win->DC.CursorMaxPos.y - win->Pos.y + win->Scroll.y + pad.y;
        const float room = Ease(ImGui::GetID("##poproom"), popup_need > 0 ? std::max(0.f, popup_need - end) : 0.f, 16.f);
        if (room > 0.5f) {
            ImGui::SetCursorScreenPos(ImVec2(win->Pos.x + pad.x, win->DC.CursorMaxPos.y));
            ImGui::Dummy(ImVec2(1, room));
        }
    }
    ImGui::EndChild();

    DrawInbox(W, H);
    DrawLetter();
    DrawNewsMenu(W);
    if (!g_quit_req && !g_st.quitting) DrawDiscovery();
    DrawTour(W, H);
    DrawHello(W, H);
    DrawSeasonBurst();
    DrawQuitOverlay(W, H);
    DrawNotice(W, H);
    DrawTip(W, H);
    if (g_dev_icon_sheet) {   // preview: every icon at the sizes the app uses, to compare designs
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), P.bg);
        const int n = I_Bell + 1;
        const float cell = 66 * S;
        const int cols = std::max(1, (int)((W - 40 * S) / cell));
        for (int i = 1; i < n; ++i) {
            const float x = 20 * S + ((i - 1) % cols) * cell, y = 20 * S + ((i - 1) / cols) * cell * 1.15f;
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + cell - 8 * S, y + cell - 8 * S), P.surf, Rad(10));

            DrawIconOn(dl, (Icon)i, ImVec2(x + (cell - 8 * S) * 0.5f - 10 * S, y + (cell - 8 * S) * 0.5f), 22, P.text);
            DrawIconOn(dl, (Icon)i, ImVec2(x + (cell - 8 * S) * 0.5f + 16 * S, y + (cell - 8 * S) * 0.5f), 14, P.text2);
        }
    }
    DrawDevFps(W);
    ImGui::PopFont();
    ImGui::End();
}
