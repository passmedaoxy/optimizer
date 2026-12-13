// overlays.cpp: Things drawn over the page: new-game discovery modal, quit overlay, welcome ring, first-run tour,
// notice card.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// DISCOVERY MODAL ("new game detected, add it?")
// ============================================================

static bool g_disc_open_req = false;
static int  g_disc_mode = 0;   // MODE_KEYS: Recommended
static std::string g_disc_dismissed;   // exe the user closed the popup for (without answering)

void OpenDiscovery() { g_disc_open_req = true; g_disc_dismissed.clear(); }

void DrawDiscovery()
{
    if (g_disc_pending && g_disc_exe != g_disc_dismissed && !ImGui::IsPopupOpen("##disc")) g_disc_open_req = true;
    if (g_disc_open_req && g_disc_pending) { ImGui::OpenPopup("##disc"); g_disc_mode = 0; }
    g_disc_open_req = false;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(440 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22 * S, 20 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##disc", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        if (!g_disc_pending) ImGui::CloseCurrentPopup();
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        DrawIcon(I_Gamepad, p + ImVec2(14 * S, 14 * S), 22, P.accent);
        Txt(Semi(), 15, p + ImVec2(40 * S, 0), P.text, "New game detected");
        Txt(F_mono, 12, p + ImVec2(40 * S, 22 * S), P.text2, g_disc_exe.c_str());
        p.y += 56 * S;
        Txt(Body(), 12.5f, p, P.text2, "Add it so Optimizer tunes your PC every time it runs?");
        p.y += 30 * S;
        Label(p, "Mode"); p.y += 18 * S;
        Segmented("##dm", p, w, 42 * S, MODE_LABELS, 4, &g_disc_mode, nullptr, 12.f);
        p.y += 60 * S;
        float aw = BtnWidth("Add game", I_None, nullptr);
        float nw = BtnWidth("Not now", I_None, nullptr);
        if (Btn("##da", ImVec2(p.x + w - aw, p.y), 38 * S, "Add game", B_Accent)) {
            bridge::answer_discovery(0, MODE_KEYS[g_disc_mode]); g_disc_pending = false; g_disc_at = ImGui::GetTime();
            ImGui::CloseCurrentPopup();
        }
        if (Btn("##dn", ImVec2(p.x + w - aw - 8 * S - nw, p.y), 38 * S, "Not now", B_Secondary)) {
            bridge::answer_discovery(1, ""); g_disc_pending = false; g_disc_at = ImGui::GetTime();
            ImGui::CloseCurrentPopup();
        }
        if (Btn("##dv", ImVec2(p.x, p.y), 38 * S, "Never ask", B_Ghost)) {
            bridge::answer_discovery(2, ""); g_disc_pending = false; g_disc_at = ImGui::GetTime();
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) { g_disc_dismissed = g_disc_exe; ImGui::CloseCurrentPopup(); }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// ============================================================
// QUIT OVERLAY  (X was pressed: the engine is ending the session and
// reverting; the process exits by itself when that's done)
// ============================================================

void DrawQuitOverlay(float W, float H)
{
    if (g_st.quitting && !g_quit_req) { g_quit_req = true; g_quit_at = ATime(); }   // quit came from the tray / a command
    if (!g_quit_req) return;
    // A window on top of everything: swallows clicks, blocks the page underneath.
    ImGui::SetNextWindowPos(ImVec2(0, TITLE_H * S));
    ImGui::SetNextWindowSize(ImVec2(W, H - TITLE_H * S));
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##quitting", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float t = EaseOutCubic(Progress(g_quit_at, 0.35f));
    dl->AddRectFilled(ImVec2(0, TITLE_H * S), ImVec2(W, H), Alpha(P.bg, 0.93f * t));
    const ImVec2 c(W * 0.5f, TITLE_H * S + (H - TITLE_H * S) * 0.46f + (1.f - t) * 14 * S);
    // spinner: an accent arc chasing around a faint track
    const float r = 26 * S, th = 5 * S;
    const float spin = (float)ATime() * 5.2f;
    const float len = 1.1f + 0.7f * std::sin((float)ATime() * 2.3f);
    dl->AddCircle(c, r, Alpha(P.track_off, t), 64, th);
    GlowArc(dl, c, r, spin, spin + len, th * 0.5f, 9 * S, Alpha(P.accent, 0.28f * t));
    dl->PathArcTo(c, r, spin, spin + len, 32);
    dl->PathStroke(Alpha(P.accent, t), 0, th);
    WantFrames(0.1);
    const char* title = "Restoring your PC";
    std::string sub;
    if (g_st.session_active && !g_st.game.empty())
        sub = "Ending the " + GameName(g_st.game) + " session and reverting " +
            std::to_string(g_st.active_features.size()) + " tweaks";
    else sub = "Reverting anything still applied";
    const ImU32 tc = Alpha(P.text, t), sc = Alpha(P.text2, t), fc = Alpha(P.text3, t);
    ImVec2 ts = TextSize(Semi(), 17, title);
    dl->AddText(Semi(), 17 * FS(), ImVec2(c.x - ts.x * 0.5f, c.y + r + 22 * S), tc, title);
    ImVec2 ss = TextSize(Body(), 12.5f, sub.c_str());
    dl->AddText(Body(), 12.5f * FS(), ImVec2(c.x - ss.x * 0.5f, c.y + r + 50 * S), sc, sub.c_str());
    const char* foot = "Optimizer closes by itself when it's done";
    ImVec2 fs = TextSize(Body(), 11, foot);
    dl->AddText(Body(), 11 * FS(), ImVec2(c.x - fs.x * 0.5f, c.y + r + 74 * S), fc, foot);
    ImGui::End();
}

// ============================================================
// HELLO  (a short welcome the first time the window opens, the
// counterpart of the quit overlay; click or press a key to skip)
// ============================================================

bool   g_hello_pending = false;   // set by the window's first show
static double g_hello_at = -1;           // when it started (-1: not running)
static double g_hello_out_at = -1;       // when it started leaving
static std::string g_hello_title, g_hello_sub;
static const float HELLO_FILL = 1.25f, HELLO_FULL = 0.3f, HELLO_OPEN = 0.75f;

static float EaseInOutCubic(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    return t < 0.5f ? 4.f * t * t * t : 1.f - std::pow(-2.f * t + 2.f, 3.f) * 0.5f;
}

static void PickHello()
{
    std::mt19937 rng((unsigned)GetTickCount64() ^ (unsigned)GetCurrentProcessId());
    auto pick = [&](const std::vector<std::string>& v) { return v[std::uniform_int_distribution<size_t>(0, v.size() - 1)(rng)]; };
    SYSTEMTIME t; UiLocalTime(t);
    const int h = t.wHour;
    if (Halloween()) {
        g_hello_title = t.wMonth == 10 && t.wDay == 31 ? "Happy Halloween" : pick({ "Happy Halloween", "Boo!", "Trick or treat" });
        g_hello_sub = pick({ "No tricks, just frames", "Treats for your frame rate", "Something wicked fast this way comes",
                             "Spooky season, smooth frames", "The frames are coming from inside the PC" });
        return;
    }
    if (Christmas() && ((t.wMonth == 12 && t.wDay == 31) || (t.wMonth == 1 && t.wDay == 1))) {   // the season sees the year out
        g_hello_title = "Happy New Year";
        g_hello_sub = pick({ "New year, new frames", "Here's to a smooth year", "Fresh year, same low latency",
                             "Out with the old frames, in with the new" });
        return;
    }
    if (Christmas()) {
        g_hello_title = t.wMonth == 12 && t.wDay == 25 ? "Merry Christmas" : t.wMonth == 12 && t.wDay == 24 ? "Merry Christmas Eve"
                      : pick({ "Merry Christmas", "Happy holidays", "Season's greetings" });
        g_hello_sub = pick({ "Frames by the fireside", "Smooth frames, cozy nights", "Snowed in? Perfect gaming weather",
                             "Unwrapping a few extra frames", "Warm drinks, cold nights, high frames" });
        return;
    }
    std::string by_time = h >= 5 && h < 12 ? "Good morning" : h >= 12 && h < 17 ? "Good afternoon" : h >= 17 && h < 22 ? "Good evening" : "Up late?";
    g_hello_title = std::uniform_int_distribution<int>(0, 2)(rng) == 0 ? pick({ "Hello", "Welcome back", "Hey there" }) : by_time;

    std::vector<std::string> subs = {
        "Your games get tuned the moment they launch",
        "Everything goes back to normal when the game closes",
        "Ctrl + Alt + R undoes every tweak, any time",
        "Ready when you are",
        "Let's find you some frames",
    };
    if (g_st.games_configured > 0) subs.push_back("Watching " + std::to_string(g_st.games_configured) + (g_st.games_configured == 1 ? " game" : " games") + " for you");
    if (!g_st.last_game.empty()) subs.push_back("Last time: " + GameName(g_st.last_game) + " for " + Duration(g_st.last_duration_sec));
    if (const UiPreset* p = ActivePreset()) subs.push_back("Running the " + p->name + " preset");
    if (h >= 0 && h < 5) subs.push_back("One more match, right?");
    g_hello_sub = pick(subs);
}

// Welcome: the same ring as the quit spinner fills up, then opens outward, and the
// app shows through the growing hole. Click or press a key to skip to the opening.
void DrawHello(float W, float H)
{
    if (g_hello_pending) {
        g_hello_pending = false;
        g_hello_at = ATime(); g_hello_out_at = -1;
        PickHello();
    }
    if (g_hello_at < 0) return;
    if (g_quit_req) { g_hello_at = -1; return; }
    const double now = ATime();
    const bool anim = Anim();
    const float speed = anim ? g_set.anim_speed : 1.f;
    const float t = (float)(now - g_hello_at) * speed;
    if (g_hello_out_at < 0) {
        bool skip = ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1);
        for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_MouseLeft && !skip; ++k)
            if (ImGui::IsKeyPressed((ImGuiKey)k, false)) skip = true;
        if (skip || t > (anim ? HELLO_FILL + HELLO_FULL : 1.3f)) {
            g_hello_out_at = now;
            g_page_at = now;   // the page plays its entrance as the ring opens
            if (CurrentSeason() != SEASON_NONE && anim)   // bats (or snow) fly out of the ring
                StartSeasonBurst(ImVec2(W * 0.5f, TITLE_H * S + (H - TITLE_H * S) * 0.42f));
            if (!anim) { g_hello_at = -1; return; }
        }
    }
    const float fill = anim ? EaseInOutCubic(t / HELLO_FILL) : 1.f;
    const float open = g_hello_out_at >= 0 ? std::clamp((float)(now - g_hello_out_at) * speed / HELLO_OPEN, 0.f, 1.f) : 0.f;
    if (open >= 1.f) { g_hello_at = -1; return; }
    const float oe = EaseInOutCubic(open);
    WantFrames(0.1);

    const float top = TITLE_H * S;
    ImGui::SetNextWindowPos(ImVec2(0, top));
    ImGui::SetNextWindowSize(ImVec2(W, H - top));
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##hello", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 c(W * 0.5f, top + (H - top) * 0.42f);
    const float r0 = 30 * S, th = 5 * S;
    const float reach = std::sqrt(std::pow(std::max(c.x, W - c.x), 2.f) + std::pow(std::max(c.y - top, H - c.y), 2.f)) + 30 * S;
    const float r = r0 + (reach - r0) * oe;

    // background: solid, then a ring of background whose hole is the opening circle
    if (open <= 0.f) dl->AddRectFilled(ImVec2(0, top), ImVec2(W, H), P.bg);
    else {
        const float thick = reach + 40 * S - r;
        dl->AddCircle(c, r + thick * 0.5f, P.bg, 192, thick);
    }
    // the ring: track, then the accent filling clockwise from the top
    const float track_in = anim ? EaseOutCubic(t / 0.25f) : 1.f;
    dl->AddCircle(c, r, Alpha(P.track_off, track_in * (1.f - oe)), 128, th);
    if (open <= 0.f) {
        if (fill >= 0.999f) {
            const float pulse = anim ? 0.5f + 0.5f * std::sin((t - HELLO_FILL) * 9.f) : 0.f;   // brief "full" glow
            GlowArc(dl, c, r, 0.f, IM_PI * 2.f, th * 0.5f, 14 * S, Alpha(P.accent, 0.30f + 0.20f * pulse));
            dl->AddCircle(c, r, P.accent, 128, th);
        }
        else if (fill > 0.002f) {
            const float a0 = -IM_PI * 0.5f, a1 = a0 + fill * IM_PI * 2.f;
            GlowArc(dl, c, r, a0, a1, th * 0.5f, 14 * S, Alpha(P.accent, 0.30f));
            dl->PathArcTo(c, r, a0, a1, 96);
            dl->PathStroke(P.accent, 0, th);
            dl->AddCircleFilled(ImVec2(c.x + std::cos(a0) * r, c.y + std::sin(a0) * r), th * 0.5f, P.accent, 16);
            dl->AddCircleFilled(ImVec2(c.x + std::cos(a1) * r, c.y + std::sin(a1) * r), th * 0.5f, P.accent, 16);
        }
    }
    else dl->AddCircle(c, r, Alpha(P.accent, 1.f - oe), 160, th * (1.f + 1.5f * oe));

    // greeting under the ring; it leaves quickly once the ring starts opening
    const float gone = 1.f - std::clamp(open * 3.f, 0.f, 1.f);
    const float tt = (anim ? EaseOutCubic(Progress(g_hello_at + 0.2, 0.45f)) : 1.f) * gone;
    const float st = (anim ? EaseOutCubic(Progress(g_hello_at + 0.38, 0.45f)) : 1.f) * gone;
    const ImVec2 ts = TextSize(Semi(), 28, g_hello_title.c_str());
    const float ty = c.y + r0 + 30 * S;
    dl->AddText(Semi(), 28 * FS(), ImVec2(c.x - ts.x * 0.5f, ty + (1.f - tt) * 10 * S), Alpha(P.text, tt), g_hello_title.c_str());
    const ImVec2 ss = TextSize(Body(), 13.5f, g_hello_sub.c_str());
    dl->AddText(Body(), 13.5f * FS(), ImVec2(c.x - ss.x * 0.5f, ty + ts.y + 10 * S + (1.f - st) * 10 * S), Alpha(P.text2, st), g_hello_sub.c_str());
    ImGui::End();
}

// ============================================================
// FIRST-RUN TOUR
// ============================================================

double g_tour_at = 0;
bool g_tour_full = false;   // the full tour is running, not the quick one

int TourCount() { return g_tour_full ? IM_ARRAYSIZE(TOUR_FULL) : IM_ARRAYSIZE(TOUR_QUICK); }
const TourStep& TourStepAt(int i) { return g_tour_full ? TOUR_FULL[i] : TOUR_QUICK[i]; }

void StartTour(bool full) { g_tour_full = full; g_tour = 0; g_tour_at = ATime(); g_page = TourStepAt(0).page; }

static void EndTour()
{
    g_tour = -1;
    g_set.tour_done = true;
    MarkDirty();
}

void DrawTour(float W, float H)
{
    if (g_tour < 0) {
        const bool can_start = !g_set.tour_done && !g_dev_no_tour && g_hello_at < 0 && !g_hello_pending &&
            !g_quit_req && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        if (!can_start) return;
        StartTour();
    }
    const int count = TourCount();
    g_tour = std::clamp(g_tour, 0, count - 1);
    const TourStep& st = TourStepAt(g_tour);
    if (g_page != st.page) g_page = st.page;   // show the page this step is about
    g_modal = true;
    WantFrames(0.1);

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(ImVec2(W, H));
    ImGui::SetNextWindowFocus();
    ImGui::Begin("##tour", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float a = EaseOutCubic(Progress(g_tour_at, 0.35f));
    const ImVec4 tr = st.target == TT_Rail ? g_rail_rects[std::clamp(st.rail, 0, (int)PG_COUNT - 1)]
        : st.target == TT_Preset ? g_rect_preset
        : st.target == TT_Actions ? g_rect_actions : st.target == TT_Import ? g_rect_import : g_rect_title;
    // the spotlight glides from one target to the next
    const float pad = 6 * S;
    const float x0 = Ease(ImGui::GetID("##x0"), tr.x - pad, 12.f), y0 = Ease(ImGui::GetID("##y0"), tr.y - pad, 12.f);
    const float x1 = Ease(ImGui::GetID("##x1"), tr.z + pad, 12.f), y1 = Ease(ImGui::GetID("##y1"), tr.w + pad, 12.f);
    const ImU32 dim = IM_COL32(0, 0, 0, (int)(150 * a));
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, y0), dim);
    dl->AddRectFilled(ImVec2(0, y1), ImVec2(W, H), dim);
    dl->AddRectFilled(ImVec2(0, y0), ImVec2(x0, y1), dim);
    dl->AddRectFilled(ImVec2(x1, y0), ImVec2(W, y1), dim);
    const float pulse = Anim() && g_active ? 0.5f + 0.5f * std::sin((float)ATime() * 3.f) : 1.f;
    if (GlowAll()) GlowRect(dl, ImVec2(x0, y0), ImVec2(x1, y1), Rad(12), 12 * S, Alpha(P.accent, a * (0.18f + 0.14f * pulse)));
    dl->AddRect(ImVec2(x0, y0), ImVec2(x1, y1), Alpha(P.accent, a * (0.55f + 0.45f * pulse)), Rad(12), 0, 2 * S);

    // the card: beside the sidebar for rail steps, otherwise under (or over) the target
    const float cw = 330 * S;
    const float body_w = cw - 36 * S;
    const ImVec2 bsz = Body()->CalcTextSizeA(12.f * FS(), FLT_MAX, body_w, st.body);
    const float ch = 18 * S + 18 * S + 26 * S + bsz.y + 18 * S + 34 * S + 18 * S;
    float cx, cy;
    if (st.target == TT_Rail) {
        cx = x1 + 16 * S;
        cy = std::clamp((y0 + y1) * 0.5f - ch * 0.5f, TITLE_H * S + 12 * S, H - ch - 12 * S);
    }
    else {
        cy = y1 + 14 * S;
        if (cy + ch > H - 10 * S) cy = y0 - 14 * S - ch;
        cx = std::clamp((x0 + x1) * 0.5f - cw * 0.5f, 12 * S, W - cw - 12 * S);
    }
    cx = Ease(ImGui::GetID("##cx"), cx, 12.f);
    cy = Ease(ImGui::GetID("##cy"), cy, 12.f);
    const ImVec2 ca(cx, cy + (1.f - a) * 10 * S), cb(ca.x + cw, ca.y + ch);
    dl->AddRectFilled(ca, cb, Alpha(P.surf, a), Rad(14));
    dl->AddRect(ca, cb, Alpha(P.line, a), Rad(14), 0, 1.f);
    float ty = ca.y + 18 * S;
    char stepn[24]; snprintf(stepn, sizeof(stepn), "Step %d of %d", g_tour + 1, count);
    dl->AddText(Body(), 11 * FS(), ImVec2(ca.x + 18 * S, ty), Alpha(P.text3, a), stepn);
    {   // progress dots
        const float dx = cb.x - 18 * S - (count - 1) * 7 * S;
        for (int i = 0; i < count; ++i)
            dl->AddCircleFilled(ImVec2(dx + i * 7 * S, ty + 5 * S), i == g_tour ? 3 * S : 2 * S,
                Alpha(i == g_tour ? P.accent : P.text3, a * (i == g_tour ? 1.f : 0.5f)));
    }
    ty += 18 * S;
    dl->AddText(Semi(), 15 * FS(), ImVec2(ca.x + 18 * S, ty), Alpha(P.text, a), st.title); ty += 26 * S;
    dl->AddText(Body(), 12 * FS(), ImVec2(ca.x + 18 * S, ty), Alpha(P.text2, a), st.body, nullptr, body_w); ty += bsz.y + 18 * S;

    const bool last = g_tour == count - 1;
    const char* next = last ? "Finish" : "Next";
    const float nw = BtnWidth(next, I_None, nullptr, 12.5f);
    bool go_next = Btn("##tn", ImVec2(cb.x - 18 * S - nw, ty), 34 * S, next, B_Accent, I_None, nullptr, nw, 12.5f);
    bool go_back = false;
    if (g_tour > 0) {
        const float bw = BtnWidth("Back", I_None, nullptr, 12.5f);
        go_back = Btn("##tb", ImVec2(cb.x - 18 * S - nw - 8 * S - bw, ty), 34 * S, "Back", B_Ghost, I_None, nullptr, bw, 12.5f);
    }
    // the quick tour's last step offers the full one where "Skip tour" was (skipping is moot there)
    const bool offer_full = last && !g_tour_full;
    const bool left = Btn("##ts", ImVec2(ca.x + 12 * S, ty), 34 * S, offer_full ? "Full tour" : "Skip tour", B_Ghost, I_None, nullptr, 0, 12.5f);
    const bool to_full = offer_full && left;
    const bool skip = (left && !offer_full) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_RightArrow)) go_next = true;
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && g_tour > 0) go_back = true;
    ImGui::End();

    if (to_full) StartTour(true);
    else if (skip) EndTour();
    else if (go_next) { if (last) EndTour(); else ++g_tour; }
    else if (go_back) --g_tour;
}
// ============================================================
// NOTICE CARD  (bottom-right: update available, milestones, what's new)
// ============================================================
// One card at a time, most important first. Each notice is remembered by key in
// ui.notices_seen once it's closed or its button is used, so it never comes back.
// a game that just ended first, then a crash report, a finished tuning run, then the rest
// news sits with the update notice, ahead of milestones and what's new
static int IbRank(int kind) { return kind == 3 ? 0 : kind == 5 || kind == 6 ? 1 : kind == 4 ? 2 : kind == 7 ? 3 : kind + 3; }

// "Best preset found for cs2" once per finished tuning run
static void IbTuning()
{
    for (const UiGame& g : g_games)
        if (g.tune == 2 && !g.tune_done_at.empty()) {
            const std::string nm = GameName(g.exe);
            IbAdd({ "tune:" + g.exe + ":" + g.tune_done_at, 4, "Best preset found for " + nm,
                    PresetName(g.tune_winner) + " gave " + nm + " the best 1% lows, so it's that game's preset now.", "See results", -1, g.exe });
        }
}
std::vector<InboxItem> g_ib;
int    g_ib_cur = 0;
double g_ib_ready_at = -1;     // when the card was first allowed to show
double g_ib_at = -1;           // current card's entrance
float  g_ib_dist = 28.f;       // how far it slides in (smaller when paging)
double g_ib_out_at = -1;       // current card leaving
bool   g_ib_built = false;
bool   g_ib_dev = false;       // preview harness / dev notice: show right away
bool   g_ib_replay = false;    // dev notices reset: count as an update for "what's new"

static int VerCmp(const std::string& a, const std::string& b)   // "3.1" vs "3.0.2", missing parts are 0
{
    int x[4] = {}, y[4] = {};
    sscanf_s(a.c_str(), "%d.%d.%d.%d", &x[0], &x[1], &x[2], &x[3]);
    sscanf_s(b.c_str(), "%d.%d.%d.%d", &y[0], &y[1], &y[2], &y[3]);
    for (int i = 0; i < 4; ++i) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

static bool IbSeen(const std::string& key)
{
    return std::find(g_set.notices_seen.begin(), g_set.notices_seen.end(), key) != g_set.notices_seen.end();
}

void IbAdd(InboxItem it)
{
    if (IbSeen(it.key)) return;
    for (auto& x : g_ib) if (x.key == it.key) return;
    size_t at = 0;
    while (at < g_ib.size() && IbRank(g_ib[at].kind) <= IbRank(it.kind)) ++at;
    if (g_ib_at >= 0 && !g_ib.empty() && (int)at <= g_ib_cur) ++g_ib_cur;   // the card on screen stays put
    g_ib.insert(g_ib.begin() + at, std::move(it));
}

// The highest milestone reached in each kind; lower ones are simply never shown.
static void IbMilestones()
{
    bridge::lifetime(g_life);
    const double secs = g_life.seconds;
    const int sessions = g_life.sessions;
    const time_t first = ParseCtime(g_life.first_session);
    auto best = [](double v, std::initializer_list<int> steps) { int b = 0; for (int st : steps) if (v >= st) b = st; return b; };
    if (int hrs = best(secs / 3600.0, { 10, 25, 50, 100, 250, 500, 1000, 2500, 5000 })) {
        IbAdd({ "ms:hours:" + std::to_string(hrs), 1, std::to_string(hrs) + " hours optimized",
                "That's how long Optimizer has kept your games tuned, and cleaned up after every one of them.", "See history" });
    }
    if (int n = best(sessions, { 25, 50, 100, 250, 500, 1000, 2500, 5000 })) {
        IbAdd({ "ms:sessions:" + std::to_string(n), 1, "Your " + std::to_string(n) + "th session",
                "Your PC has been tuned for a game and put back afterwards " + std::to_string(n) + " times now.", "See history" });
    }
    // per game: "50 hours in cs2"
    for (const UiGameTotal& g : g_life.games)
        if (int hrs = best(g.seconds / 3600.0, { 10, 25, 50, 100, 250, 500, 1000, 2500 })) {
            const std::string nm = GameName(g.exe);
            IbAdd({ "ms:game:" + Lower(g.exe) + ":" + std::to_string(hrs), 1, std::to_string(hrs) + " hours in " + nm,
                    "That's how long you've played " + nm + " with Optimizer tuning it.", "See history" });
        }
    if (first) {
        const int years = (int)(difftime(time(nullptr), first) / (365.25 * 86400.0));
        if (years >= 1) {
            tm d{}; localtime_s(&d, &first);
            char date[64]; strftime(date, sizeof(date), "%B %d, %Y", &d);
            std::string ds = date;
            if (ds.size() > 4 && ds[ds.find(' ') + 1] == '0') ds.erase(ds.find(' ') + 1, 1);   // "September 02" -> "September 2"
            IbAdd({ "ms:years:" + std::to_string(years), 1,
                    years == 1 ? "One year with Optimizer" : std::to_string(years) + " years with Optimizer",
                    "Your first optimized session was on " + ds + ". Thanks for sticking around.", "See history" });
        }
    }
    // seasonal: a game on Halloween night or Christmas Day (the recent history keeps the dates)
    if (g_set.seasons) {
        bridge::history(g_hist);
        for (const UiSession& s : g_hist) {
            const time_t w = ParseCtime(s.timestamp);
            if (!w) continue;
            tm d{}; localtime_s(&d, &w);
            const std::string yr = std::to_string(d.tm_year + 1900);
            if (d.tm_mon == 11 && d.tm_mday == 25)
                IbAdd({ "ms:christmas:" + yr, 1, "Played on Christmas Day",
                        "You spent a bit of Christmas " + yr + " gaming. Hope it was a good one.", "See history" });
            if (!((d.tm_mon == 9 && d.tm_mday == 31 && d.tm_hour >= 18) || (d.tm_mon == 10 && d.tm_mday == 1 && d.tm_hour < 4))) continue;
            IbAdd({ "ms:halloween:" + yr, 1, "Played on Halloween night",
                    "You spent Halloween " + yr + " gaming, and Optimizer kept the frames scary smooth.", "See history" });
        }
    }
}

// "What's new" once after an update. A fresh install just remembers its version.
static void IbWhatsNew(bool existing_user)
{
    const std::string cur = g_st.version;
    const std::string& last = g_set.last_version;
    const bool updated = last.empty() ? (existing_user || g_ib_replay) : VerCmp(last, cur) < 0;
    if (updated)
        IbAdd({ "new:" + cur, 2, "What's new in v" + cur,
                "Optimizer was updated" + (last.empty() ? std::string() : " from v" + last) + ". The release notes cover everything that changed.",
                "See what's new" });
    else if (last != cur) { g_set.last_version = cur; MarkDirty(); }   // first run, or went back a version
}

// The card for a game that just ended: how long, how it ran, and whether everything
// was put back. Not remembered once closed; it's only ever made right after a session.
InboxItem IbSessionCard(const UiSession& s, int index)
{
    InboxItem it;
    it.key = "sum:" + s.timestamp + "|" + s.game;
    it.kind = 3;
    it.ref = index;
    it.title = GameName(s.game) + "  -  " + Duration(s.duration_sec);
    std::string body;
    char b[160];
    if (s.fps_avg > 0) {
        snprintf(b, sizeof(b), "%.0f fps average, %.0f fps 1%% low", s.fps_avg, s.fps_low);
        body = Halloween() ? std::string("Spooky frames: ") + b : Christmas() ? std::string("Cozy frames: ") + b : std::string(b);
        std::string other; int on = 0; double da = 0, dl = 0;
        if (PresetDelta(s, other, on, da, dl)) {
            snprintf(b, sizeof(b), " (%+.0f%% vs %s)", dl, PresetName(other).c_str());
            body += b;
        }
        // a new best 1% low for this game, once there's something to beat
        int prior = 0; double best_low = 0;
        for (int i = 0; i < index && i < (int)g_hist.size(); ++i)
            if (Lower(g_hist[i].game) == Lower(s.game) && g_hist[i].fps_low > 0) { ++prior; best_low = std::max(best_low, g_hist[i].fps_low); }
        body += prior >= 3 && s.fps_low > best_low ? ". Your best 1% low yet. " : ". ";
    }
    else body = "Played on " + (s.mode.empty() ? std::string("your preset") : PresetName(s.mode)) + ". ";
    if (s.verify_issues == 0) body += "Every tweak was put back.";
    else if (s.verify_issues > 0) body += std::to_string(s.verify_issues) + " setting(s) may not have been put back; the session in History has details.";
    it.body = body;
    it.button = "See session";
    return it;
}

static int g_ib_sessions_seen = -1;   // sessions recorded when the card last looked

static bool g_ib_out_all = false;   // the leaving card takes the whole queue with it

static void IbRemember(const InboxItem& it)
{
    if (it.key.rfind("test:", 0) == 0 || it.key.rfind("sum:", 0) == 0) return;   // test cards and session summaries aren't remembered
    if (!IbSeen(it.key)) g_set.notices_seen.push_back(it.key);
    if (g_set.notices_seen.size() > 200) g_set.notices_seen.erase(g_set.notices_seen.begin());
    if (it.kind == 2) g_set.last_version = g_st.version;
    MarkDirty();
}

static void IbCloseAll()
{
    if (g_ib.empty() || g_ib_out_at >= 0) return;
    for (const InboxItem& it : g_ib) IbRemember(it);
    g_ib_out_all = true;
    g_ib_out_at = ATime();
}

static void IbClose(bool act)
{
    if (g_ib_cur < 0 || g_ib_cur >= (int)g_ib.size() || g_ib_out_at >= 0) return;
    const InboxItem& it = g_ib[g_ib_cur];
    IbRemember(it);
    if (act) {
        if (it.kind == 0) { bridge::submit_input("update"); g_page = PG_Output; }
        else if (it.kind == 1) g_page = PG_History;
        else if (it.kind == 3) { g_page = PG_History; if (it.ref >= 0) g_hist_open.insert(it.ref); }
        else if (it.kind == 4) { g_page = PG_Games; for (auto& x : g_games) if (x.exe == it.exe) OpenGameSettings(x); }
        else if (it.kind == 5) {
            if (bridge::feedback_available()) { bridge::send_crash_report(it.exe); Notice("Sending the crash report..."); }
            else bridge::open_config_folder();
        }
        else if (it.kind == 6) {
            if (bridge::feedback_available()) { bridge::send_freeze_report(); Notice("Sending the report..."); }
            else bridge::open_config_folder();
        }
        else if (it.kind == 7) { if (it.exe == "discord" && *DISCORD_INVITE) bridge::open_url(DISCORD_INVITE); }
        else { g_page = PG_About; g_about_notes = true; }
    }
    g_ib_out_at = ATime();
}

void DrawInbox(float W, float H)
{
    static const bool existing_user = g_set.tour_done;   // decided before this run could finish the tour
    const bool ready = g_set.notices && g_set.tour_done && !g_st.version.empty() && g_hello_at < 0 && g_tour < 0 &&
                       !g_quit_req && !g_st.quitting;
    if (!ready) return;
    const double now = ATime();
    if (g_ib_ready_at < 0) g_ib_ready_at = now;
    if (!g_ib_dev && now - g_ib_ready_at < 1.2) return;   // let the page settle first
    if (!g_ib_built) {
        g_ib_built = true;
        IbMilestones(); IbWhatsNew(existing_user); bridge::games(g_games); IbTuning();
        std::string id, when;
        if (bridge::last_crash(id, when)) {
            const bool can_send = bridge::feedback_available();
            IbAdd({ "crash:" + id, 5, "Optimizer crashed",
                    "On " + when + ". It restarted by itself and put your settings back. " +
                    (can_send ? std::string("Sending the report helps get it fixed: it has the app's memory at the moment it crashed (which can include file paths) and its log.")
                              : std::string("The report is in the crashes folder next to your settings.")),
                    can_send ? "Send report" : "Open folder", -1, id });
        }
        bool during = false;
        std::string game;
        if (bridge::last_freeze(during, game, when)) {
            const bool can_send = bridge::feedback_available();
            const std::string nm = game.empty() ? std::string("your game") : GameName(Lower(game));
            IbAdd({ "freeze:" + when, 6, during ? "Your PC stopped during a game" : "Your PC stopped after a game",
                    "Windows went down without shutting down " + std::string(during ? "while " + nm + " was running" : "right after " + nm + " closed") +
                    ", on " + when + ". Optimizer put your settings back when it started again. This is often the graphics driver; "
                    "if it happens again, try the Safe preset." +
                    (can_send ? std::string(" Sending the report (your PC's specs and the log) helps find out if Optimizer had a part in it.") : std::string()),
                    can_send ? "Send report" : "Open folder", -1, game });
        }
    }
    // a game ended since we last looked: its summary, plus any milestone it just crossed
    if (g_ib_sessions_seen < 0) g_ib_sessions_seen = g_st.sessions_recorded;
    else if (g_st.sessions_recorded > g_ib_sessions_seen) {
        const int fresh = g_st.sessions_recorded - g_ib_sessions_seen;
        g_ib_sessions_seen = g_st.sessions_recorded;
        bridge::history(g_hist);
        for (int i = std::max(0, (int)g_hist.size() - fresh); i < (int)g_hist.size(); ++i) IbAdd(IbSessionCard(g_hist[i], i));
        IbMilestones();
        bridge::games(g_games);   // the session may have finished a tuning run
        IbTuning();
    }
    {   // news arrives whenever it arrives: a card for each item not closed before
        static double news_at = -100;
        if (now - news_at > 2.0) {
            news_at = now;
            std::vector<UiNews> news;
            bridge::news(news);
            for (const UiNews& n : news) {
                const bool discord = n.discord && *DISCORD_INVITE;
                IbAdd({ "news:" + n.id, 7, n.title, n.body, discord ? "Open Discord" : "Got it", -1, discord ? "discord" : "" });
            }
        }
    }
    {   // the update check finishes whenever it finishes
        std::string latest; int state = 0;
        bridge::update_info(latest, state);
        if (state == 3 && !latest.empty())
            IbAdd({ "upd:" + latest, 0, "Version " + latest + " is available",
                    "You have v" + g_st.version + ". Updating takes a few seconds and restarts Optimizer; your settings stay.", "Update now" });
    }
    // a closed card slides out, then the next one slides in
    if (g_ib_out_at >= 0 && Progress(g_ib_out_at, 0.22f) >= 1.f) {
        if (g_ib_out_all) { g_ib.clear(); g_ib_out_all = false; }
        else if (g_ib_cur < (int)g_ib.size()) g_ib.erase(g_ib.begin() + g_ib_cur);
        g_ib_cur = std::min(g_ib_cur, std::max(0, (int)g_ib.size() - 1));
        g_ib_out_at = -1; g_ib_at = now; g_ib_dist = 28.f;
    }
    if (g_ib.empty()) return;
    g_ib_cur = std::clamp(g_ib_cur, 0, (int)g_ib.size() - 1);
    if (g_ib_at < 0) g_ib_at = now;
    const InboxItem& it = g_ib[g_ib_cur];

    // ---- layout ----
    const float cw = 324 * S, pad = 16 * S;
    const float tw = cw - pad * 2;
    const ImVec2 bs = Body()->CalcTextSizeA(12.f * FS(), FLT_MAX, tw, it.body.c_str());
    const float ch = 46 * S + 20 * S + bs.y + 14 * S + 30 * S + pad;
    const float bottom = g_page == PG_Overview ? H - 24 * S * D() - 40 * S - 14 * S : H - 22 * S;   // clear of Pause / Revert
    const ImVec2 a(W - 24 * S - cw, bottom - ch), b(a.x + cw, bottom);
    const ImU32 kc = it.kind == 0 || it.kind == 6 ? P.warn : it.kind == 5 ? P.danger : P.accent;
    const Icon  ki = it.kind == 0 ? I_Download : it.kind == 1 ? I_Heart : it.kind == 3 ? I_Gamepad : it.kind == 4 ? I_Sliders : it.kind == 5 ? I_Bug : it.kind == 6 ? I_Monitor : it.kind == 7 ? I_Message : I_Bulb;
    const char* kn = it.kind == 0 ? "UPDATE" : it.kind == 1 ? "MILESTONE" : it.kind == 3 ? "SESSION" : it.kind == 4 ? "TUNING" : it.kind == 5 ? "CRASH REPORT" : it.kind == 6 ? "PC FREEZE" : it.kind == 7 ? "NEWS" : "WHAT'S NEW";

    ImGui::SetNextWindowPos(a);
    ImGui::SetNextWindowSize(b - a);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("##inbox", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar();
    ImDrawList* dl = DL();
    const int v0 = dl->VtxBuffer.Size;
    dl->PushClipRectFullScreen();   // the shadow reaches past the card
    ShadowRect(dl, a, b, Rad(14), 22 * S, IM_COL32(0, 0, 0, 90));
    dl->AddRectFilled(a, b, P.surf, Rad(14));
    dl->AddRect(a, b, P.line, Rad(14), 0, 1.f);
    dl->PopClipRect();

    // header: icon, kind, pager, close
    const ImVec2 ic(a.x + pad + 11 * S, a.y + pad + 11 * S);
    if (GlowAll()) GlowDot(dl, ic, 11 * S, 7 * S, Alpha(kc, 0.25f));
    dl->AddCircleFilled(ic, 11 * S, Alpha(kc, 0.15f), 32);
    DrawIcon(ki, ic, 12, kc);
    const ImVec2 ks = TextSize(Body(), 10.5f, kn);
    Txt(Body(), 10.5f, ImVec2(ic.x + 20 * S, ic.y - ks.y * 0.5f), P.text3, kn);
    float rx = b.x - pad + 4 * S;
    {   // close
        const float xs = 22 * S;
        bool hov;
        if (Hit("##ibx", ImVec2(rx - xs, ic.y - xs * 0.5f), ImVec2(xs, xs), &hov)) IbClose(false);
        const float ht = HoverT("##ibxh", hov);
        if (ht > 0.01f) dl->AddRectFilled(ImVec2(rx - xs, ic.y - xs * 0.5f), ImVec2(rx, ic.y + xs * 0.5f), Alpha(P.surf2, ht), 6 * S);
        DrawIcon(I_Close, ImVec2(rx - xs * 0.5f, ic.y), 12, LerpCol(P.text3, P.text, ht));
        Tip("Dismiss");
        rx -= xs + 6 * S;
    }
    if (g_ib.size() > 1) {   // 1 of 3, with arrows
        auto arrow = [&](const char* id, float x, int dir) {
            const float s = 20 * S;
            bool hov;
            const bool can = dir < 0 ? g_ib_cur > 0 : g_ib_cur + 1 < (int)g_ib.size();
            const bool c = Hit(id, ImVec2(x - s, ic.y - s * 0.5f), ImVec2(s, s), &hov) && can;
            const ImU32 col = !can ? Alpha(P.text3, 0.4f) : hov ? P.text : P.text2;
            const ImVec2 m(x - s * 0.5f, ic.y);
            const float k = 3.5f * S;
            const ImVec2 pts[3] = { ImVec2(m.x + k * 0.5f * dir * -1, m.y - k), ImVec2(m.x + k * 0.5f * dir, m.y), ImVec2(m.x + k * 0.5f * dir * -1, m.y + k) };
            dl->AddPolyline(pts, 3, col, 0, 1.6f * S);
            if (c) { g_ib_cur += dir; g_ib_at = ATime(); g_ib_dist = 10.f; }
            return s;
        };
        rx -= arrow("##ibn", rx, 1);
        char pg[16]; snprintf(pg, sizeof(pg), "%d of %d", g_ib_cur + 1, (int)g_ib.size());
        const ImVec2 ps = TextSize(Body(), 10.5f, pg);
        Txt(Body(), 10.5f, ImVec2(rx - ps.x - 2 * S, ic.y - ps.y * 0.5f), P.text3, pg);
        rx -= ps.x + 4 * S;
        arrow("##ibp", rx, -1);
    }

    // title, body, button
    float y = a.y + 46 * S;
    TxtClip(Semi(), 13.5f, ImVec2(a.x + pad, y), P.text, it.title, tw);
    y += 20 * S;
    dl->AddText(Body(), 12.f * FS(), ImVec2(a.x + pad, y), P.text2, it.body.c_str(), nullptr, tw);
    y += bs.y + 14 * S;
    const float bw = BtnWidth(it.button.c_str(), I_None, nullptr, 12);
    if (Btn("##iba", ImVec2(a.x + pad, y), 30 * S, it.button.c_str(), it.kind == 0 ? B_Accent : B_Secondary, I_None, nullptr, bw, 12))
        IbClose(true);
    if (g_ib.size() > 1) {   // several waiting: close them all in one go
        const char* lab = "Dismiss all";   // the pager already says how many
        const ImVec2 ls = TextSize(Body(), 11.5f, lab);
        const ImVec2 la(b.x - pad - ls.x, y + (30 * S - ls.y) * 0.5f);
        bool hov;
        if (Hit("##iball", la - ImVec2(6 * S, 6 * S), ls + ImVec2(12 * S, 12 * S), &hov)) IbCloseAll();
        const float ht = HoverT("##iballh", hov);
        Txt(Body(), 11.5f, la, LerpCol(P.text3, P.text, ht), lab);
        if (ht > 0.01f) dl->AddLine(ImVec2(la.x, la.y + ls.y + 1 * S), ImVec2(la.x + ls.x, la.y + ls.y + 1 * S), Alpha(P.text, 0.5f * ht), 1.f);
    }

    // slide in from the right; slide back out when closed
    const float in = EaseOutCubic(Progress(g_ib_at, 0.34f));
    const float out = g_ib_out_at >= 0 ? EaseOutCubic(Progress(g_ib_out_at, 0.22f)) : 0.f;
    const float alpha = in * (1.f - out);
    const float dx = (1.f - in) * g_ib_dist * S + out * 28 * S;
    if (alpha < 1.f || dx != 0.f) TransformVerts(dl, v0, alpha, ImVec2(dx, 0));
    ImGui::End();
}

// ============================================================
// CHRISTMAS LETTER  (Christmas Day: an envelope in the title bar, a note from the developer)
// ============================================================
// Not a notice card: a small envelope next to the window buttons, only on Dec 25 with
// seasonal looks on. It wiggles now and then until it's read; read is remembered for the
// year (ui.notices_seen "letter:christmas:<year>"), after which it stays as an opened
// envelope that day, so the letter can be read again.
static const char* LETTER[] = {
    "Thanks for using Optimizer this year. What started as a little script I made for myself turned into something people all over use, and that still blows my mind.",
    "But today, the games can wait. Go spend time with your family and the people you care about. Eat too much, play something together, call someone you haven't talked to in a while. Those are the moments that matter, more than any FPS number.",
    "Your PC will be right here when you get back.",
    "Merry Christmas, and see you in the new year.",
};
bool g_dev_letter = false;   // preview / Dev: the envelope any day
static bool g_letter_open_req = false;

static std::string LetterKey()
{
    SYSTEMTIME t; UiLocalTime(t);
    return "letter:christmas:" + std::to_string(t.wYear);
}

static bool LetterDay()
{
    if (g_dev_letter) return true;
    if (!g_set.seasons) return false;
    SYSTEMTIME t; UiLocalTime(t);
    return t.wMonth == 12 && t.wDay == 25;
}

void OpenLetter() { g_letter_open_req = true; }

// The envelope, its right edge at x_right, in the middle of the title bar.
void DrawLetterButton(float x_right)
{
    if (!LetterDay()) return;
    const float h = TITLE_H * S;
    const ImVec2 sz(24 * S, 16 * S);
    bool hov = false;
    if (Hit("##letter", ImVec2(x_right - sz.x - 16 * S, 0), ImVec2(sz.x + 16 * S, h), &hov)) g_letter_open_req = true;
    const bool unread = !IbSeen(LetterKey());
    Tip(unread ? "A letter for you" : "Read the letter again");
    const float ht = HoverT("##letterh", hov, 20.f);
    float rot = 0;   // a little wiggle every few seconds until it's opened, only while the window has focus
    if (unread && g_active && Anim()) {
        const float ph = (float)std::fmod(ATime(), 4.0);
        if (ph < 0.6f) rot = std::sin(ph * 28.f) * 0.12f * (1.f - ph / 0.6f);
        g_amb_until = std::max(g_amb_until, Now() + 0.25);
    }
    const ImVec2 c(x_right - 8 * S - sz.x * 0.5f, h * 0.5f + 1 * S - ht * 1.5f * S);
    const float cs = std::cos(rot), sn = std::sin(rot);
    auto R = [&](float x, float y) { x *= sz.x * 0.5f; y *= sz.y * 0.5f; return c + ImVec2(x * cs - y * sn, x * sn + y * cs); };
    const float a = unread ? 1.f : 0.7f + 0.3f * ht;
    const ImVec4 paper(0.96f, 0.93f, 0.87f, 1), brown(0.35f, 0.28f, 0.22f, 1);
    const ImU32 fill = Alpha(U32(paper), a), edge = Alpha(U32(Mix(paper, brown, 0.45f)), a);
    ImDrawList* dl = DL();
    if (!unread) {   // opened: the flap folded back up, the letter peeking out
        dl->AddTriangleFilled(R(-1, -1), R(1, -1), R(0, -1.9f), Alpha(U32(Mix(paper, brown, 0.15f)), a));
        dl->AddQuadFilled(R(-0.72f, -1.45f), R(0.72f, -1.45f), R(0.72f, 0.2f), R(-0.72f, 0.2f), Alpha(IM_COL32_WHITE, a));
        for (float y : { -1.15f, -0.85f }) dl->AddLine(R(-0.5f, y), R(0.5f, y), Alpha(edge, 0.6f), 1.f);
    }
    dl->AddQuadFilled(R(-1, -1), R(1, -1), R(1, 1), R(-1, 1), fill);
    dl->AddQuad(R(-1, -1), R(1, -1), R(1, 1), R(-1, 1), edge, 1.f);
    dl->AddLine(R(-1, 1), R(-0.15f, 0.15f), edge, 1.f);
    dl->AddLine(R(1, 1), R(0.15f, 0.15f), edge, 1.f);
    if (unread) {   // the flap closed, with a red wax seal on its point
        dl->AddLine(R(-1, -1), R(0, 0.25f), edge, 1.f);
        dl->AddLine(R(1, -1), R(0, 0.25f), edge, 1.f);
        dl->AddCircleFilled(R(0, 0.25f), 3.4f * S, U32(XM_RED), 14);
        dl->AddCircleFilled(R(-0.08f, 0.12f), 1.1f * S, Alpha(IM_COL32_WHITE, 0.45f), 8);
    }
}

// The letter itself, opened from the envelope.
void DrawLetter()
{
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    if (g_letter_open_req) {
        g_letter_open_req = false;
        ImGui::OpenPopup("##letter");
        const std::string key = LetterKey();
        if (!IbSeen(key)) { g_set.notices_seen.push_back(key); MarkDirty(); }
        if (Christmas() && Anim()) StartSeasonBurst(center);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(440 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28 * S, 24 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##letter", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        {   // a ribbon across the top: red, gold, green
            ImDrawList* wl = ImGui::GetWindowDrawList();
            const ImVec2 wa = ImGui::GetWindowPos();
            const float ww = ImGui::GetWindowSize().x, th = 4 * S;
            const ImU32 cols[] = { U32(XM_RED), U32(XM_GOLD), U32(XM_GREEN) };
            for (int i = 0; i < 3; ++i)
                wl->AddRectFilled(ImVec2(wa.x + ww * i / 3.f, wa.y), ImVec2(wa.x + ww * (i + 1) / 3.f, wa.y + th), cols[i], Rad(14),
                                  i == 0 ? ImDrawFlags_RoundCornersTopLeft : i == 2 ? ImDrawFlags_RoundCornersTopRight : ImDrawFlags_RoundCornersNone);
        }
        Txt(Semi(), 18, p, U32(XM_RED), "Merry Christmas!");
        p.y += TextSize(Semi(), 18, "Merry Christmas!").y + 14 * S;
        for (const char* para : LETTER) {
            DL()->AddText(Body(), 12.5f * FS(), p, P.text2, para, nullptr, w);
            p.y += Body()->CalcTextSizeA(12.5f * FS(), FLT_MAX, w, para).y + 10 * S;
        }
        const char* sig = "- " OPT_PUBLISHER;
        Txt(Semi(), 12.5f, ImVec2(p.x + w - TextSize(Semi(), 12.5f, sig).x, p.y + 2 * S), P.text, sig);
        p.y += TextSize(Semi(), 12.5f, sig).y + 22 * S;
        const char* bl = "Merry Christmas";
        const float bw = BtnWidth(bl, I_Heart, nullptr);
        if (Btn("##lok", ImVec2(p.x + w - bw, p.y), 38 * S, bl, B_Accent, I_Heart) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// ============================================================
// NEWS MENU  (the bell in the title bar: news from announcements.json, and the Discord button)
// ============================================================
// The bell gets a dot while there's news not seen yet; opening the menu counts it as seen
// (the same "news:<id>" keys the notice card uses, so neither shows it again).
static bool g_news_open_req = false;
static std::vector<UiNews> g_news_list;
static double g_news_list_at = -100;
static float g_news_btn_right = 0;
static bool g_news_menu_open = false;    // last frame
static bool g_news_press_open = false;   // the menu was open when the bell was pressed: that click only closes it

void OpenNewsMenu() { g_news_open_req = true; }

static void NewsRefresh()
{
    const double now = ATime();
    if (now - g_news_list_at < 2.0) return;
    g_news_list_at = now;
    bridge::news(g_news_list);
}

// The bell, its right edge at x_right; returns its width.
float DrawNewsButton(float x_right)
{
    NewsRefresh();
    const float h = TITLE_H * S, w = 40 * S;
    const ImVec2 a(x_right - w, 0);
    g_news_btn_right = x_right;
    bool hov = false;
    if (ImGui::IsMouseClicked(0) && ImGui::IsMouseHoveringRect(a, a + ImVec2(w, h), false)) g_news_press_open = g_news_menu_open;
    if (Hit("##news", a, ImVec2(w, h), &hov) && !g_news_press_open) g_news_open_req = true;
    Tip("News");
    const float ht = HoverT("##newsh", hov, 26.f);
    if (ht > 0.01f) DL()->AddRectFilled(a, a + ImVec2(w, h), Alpha(P.surf2, ht));
    const ImVec2 c(a.x + w * 0.5f, h * 0.5f);
    DrawIcon(I_Bell, c, 15, LerpCol(P.text2, P.text, ht));
    bool unread = false;
    for (const UiNews& n : g_news_list) if (!IbSeen("news:" + n.id)) unread = true;
    if (unread) {
        const ImVec2 d = c + ImVec2(5.5f * S, -5.5f * S);
        DL()->AddCircleFilled(d, 4.2f * S, P.bg, 16);
        DL()->AddCircleFilled(d, 3.f * S, P.accent, 16);
    }
    return w;
}

// The News window the bell opens: the items in a scrolling box, an X, and at the bottom a switch
// for news and the Discord button.
void DrawNewsMenu(float W)
{
    (void)W;
    static std::set<std::string> fresh;   // unseen when the window opened: they get a dot
    if (g_news_open_req) {
        g_news_open_req = false;
        g_news_list_at = -100; NewsRefresh();
        ImGui::OpenPopup("##newsmenu");
        fresh.clear();
        for (const UiNews& n : g_news_list)
            if (!IbSeen("news:" + n.id)) { fresh.insert(n.id); g_set.notices_seen.push_back("news:" + n.id); }
        if (!fresh.empty()) MarkDirty();
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(540 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22 * S, 20 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    g_news_menu_open = false;
    if (ImGui::BeginPopupModal("##newsmenu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        g_news_menu_open = true;
        PopIn pop;
        NewsRefresh();
        const bool on = bridge::config_bool("news", true);
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        bool close = ImGui::IsKeyPressed(ImGuiKey_Escape);

        // header: bell, title, close
        const ImVec2 ic(p.x + 16 * S, p.y + 16 * S);
        if (GlowAll()) GlowDot(DL(), ic, 16 * S, 8 * S, Alpha(P.accent, 0.25f));
        DL()->AddCircleFilled(ic, 16 * S, Alpha(P.accent, 0.15f), 32);
        DrawIcon(I_Bell, ic, 15, P.accent);
        const float th = TextSize(Semi(), 16, "News").y, sh = TextSize(Body(), 11.5f, "A").y;
        Txt(Semi(), 16, ImVec2(p.x + 44 * S, ic.y - (th + 2 * S + sh) * 0.5f), P.text, "News");
        Txt(Body(), 11.5f, ImVec2(p.x + 44 * S, ic.y - (th + 2 * S + sh) * 0.5f + th + 2 * S), P.text3, "Announcements about Optimizer");
        {
            const float xs = 26 * S;
            const ImVec2 xa(p.x + w - xs + 4 * S, ic.y - xs * 0.5f);
            bool hov;
            if (Hit("##nmx", xa, ImVec2(xs, xs), &hov)) close = true;
            const float ht = HoverT("##nmxh", hov);
            if (ht > 0.01f) DL()->AddRectFilled(xa, xa + ImVec2(xs, xs), Alpha(P.surf2, ht), 6 * S);
            DrawIcon(I_Close, xa + ImVec2(xs, xs) * 0.5f, 13, LerpCol(P.text3, P.text, ht));
            Tip("Close");
        }
        p.y += 32 * S + 18 * S;

        // the items: one card each, newest first, in a scrolling box when they don't all fit
        auto nice_date = [](const std::string& d) -> std::string {   // "2026-11-13" -> "Nov 13" (plus the year if it isn't this one)
            static const char* M[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
            int y = 0, m = 0, dd = 0;
            if (sscanf_s(d.c_str(), "%d-%d-%d", &y, &m, &dd) != 3 || m < 1 || m > 12) return d;
            SYSTEMTIME now; UiLocalTime(now);
            char b[32];
            if (y == now.wYear) snprintf(b, sizeof b, "%s %d", M[m - 1], dd);
            else snprintf(b, sizeof b, "%s %d, %d", M[m - 1], dd, y);
            return b;
        };
        const float cp = 16 * S, gap = 10 * S;
        auto card_h = [&](const UiNews& n, float cw) {
            const float iw = cw - cp * 2;
            float h = cp + TextSize(Body(), 11, "A").y + 6 * S + Semi()->CalcTextSizeA(14 * FS(), FLT_MAX, iw, n.title.c_str()).y;
            if (!n.body.empty()) h += 6 * S + Body()->CalcTextSizeA(12.5f * FS(), FLT_MAX, iw, n.body.c_str()).y;
            return h + cp;
        };
        const float vh = ImGui::GetMainViewport()->Size.y;
        const float maxh = std::max(160 * S, vh - 280 * S);
        float cw = w, content = 0;
        for (int pass = 0; pass < 2; ++pass) {   // again without the scrollbar's width if it needs one
            content = 0;
            for (size_t i = 0; i < g_news_list.size(); ++i) content += card_h(g_news_list[i], cw) + (i ? gap : 0);
            if (content <= maxh) break;
            cw = w - ImGui::GetStyle().ScrollbarSize - 6 * S;
        }
        const float bh = g_news_list.empty() ? 170 * S : std::min(content, maxh);
        if (g_news_list.empty()) {
            const char* t1 = on ? "You're all caught up" : "News is off";
            const char* t2 = on ? "Announcements about Optimizer show up here." : "Turn it back on to see announcements about Optimizer.";
            DL()->AddRect(p, p + ImVec2(w, bh), P.line_soft, Rad(12), 0, 1.f);
            const ImVec2 c(p.x + w * 0.5f, p.y + bh * 0.5f - 22 * S);
            DL()->AddCircleFilled(c, 20 * S, P.surf2, 32);
            DrawIcon(I_Bell, c, 17, P.text3);
            const ImVec2 s1 = TextSize(Semi(), 13.5f, t1), s2 = TextSize(Body(), 11.5f, t2);
            Txt(Semi(), 13.5f, ImVec2(c.x - s1.x * 0.5f, c.y + 30 * S), P.text, t1);
            Txt(Body(), 11.5f, ImVec2(c.x - s2.x * 0.5f, c.y + 30 * S + s1.y + 4 * S), P.text3, t2);
        } else {
            ImGui::SetCursorScreenPos(p);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
            if (ImGui::BeginChild("##newslist", ImVec2(w, bh), ImGuiChildFlags_None)) {
                for (size_t i = 0; i < g_news_list.size(); ++i) {
                    const UiNews& n = g_news_list[i];
                    const bool is_new = fresh.count(n.id) > 0;
                    if (i) ImGui::Dummy(ImVec2(cw, gap));
                    const ImVec2 a = ImGui::GetCursorScreenPos();
                    const float h = card_h(n, cw), iw = cw - cp * 2;
                    ImDrawList* dl = DL();
                    dl->AddRectFilled(a, a + ImVec2(cw, h), is_new ? LerpCol(P.surf2, P.accent, 0.06f) : P.surf2, Rad(12));
                    dl->AddRect(a, a + ImVec2(cw, h), is_new ? Alpha(P.accent, 0.35f) : P.line_soft, Rad(12), 0, 1.f);
                    ImVec2 q(a.x + cp, a.y + cp);
                    // meta row: NEW, the date
                    const float mh = TextSize(Body(), 11, "A").y;
                    float mx = q.x;
                    if (is_new) {
                        const ImVec2 ts = TextSize(Semi(), 9.5f, "NEW");
                        const ImVec2 pa(mx, q.y + mh * 0.5f - (ts.y + 4 * S) * 0.5f), pb(pa.x + ts.x + 12 * S, pa.y + ts.y + 4 * S);
                        dl->AddRectFilled(pa, pb, Alpha(P.accent, 0.18f), (pb.y - pa.y) * 0.5f);
                        Txt(Semi(), 9.5f, ImVec2(pa.x + 6 * S, pa.y + 2 * S), P.accent, "NEW");
                        mx = pb.x + 8 * S;
                    }
                    const std::string d = n.date.empty() ? std::string("Announcement") : nice_date(n.date);
                    Txt(Body(), 11, ImVec2(mx, q.y), P.text3, d.c_str());
                    q.y += mh + 6 * S;
                    dl->AddText(Semi(), 14 * FS(), q, P.text, n.title.c_str(), nullptr, iw);
                    q.y += Semi()->CalcTextSizeA(14 * FS(), FLT_MAX, iw, n.title.c_str()).y;
                    if (!n.body.empty()) {
                        q.y += 6 * S;
                        dl->AddText(Body(), 12.5f * FS(), q, P.text2, n.body.c_str(), nullptr, iw);
                    }
                    ImGui::Dummy(ImVec2(cw, h));
                }
            }
            pop.Child();   // the list pops in with the window
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
        }
        p.y += bh + 18 * S;

        // bottom: news on / off, and the Discord button, under a hairline across the window
        {
            const float wx = ImGui::GetWindowPos().x, ww = ImGui::GetWindowSize().x;
            DL()->AddLine(ImVec2(wx, p.y), ImVec2(wx + ww, p.y), P.line_soft, 1.f);
            p.y += 16 * S;
        }
        const float bhh = 38 * S;
        const char* tl = on ? "Turn off news" : "Turn on news";
        if (Btn("##nmoff", p, bhh, tl, B_Ghost)) {
            bridge::set_config_bool("news", !on);
            if (!on) bridge::news_poke();
            g_news_list_at = -100;
        }
        Tip(on ? "Stops reading announcements from Optimizer's GitHub page. Settings > Behavior turns it back on too."
               : "Reads announcements from Optimizer's GitHub page every 30 minutes");
        if (*DISCORD_INVITE) {
            const char* dl = "Join the Discord";
            const float dw = BtnWidth(dl, I_Discord, nullptr);
            if (Btn("##nmdc", ImVec2(p.x + w - dw, p.y), bhh, dl, B_Accent, I_Discord)) { bridge::open_url(DISCORD_INVITE); close = true; }
            Tip("Help, ideas and news with other players (opens in your browser)");
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + bhh));
        ImGui::Dummy(ImVec2(w, 1));
        if (close) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}
