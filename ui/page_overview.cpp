// page_overview.cpp: Overview page: ring, stat cards, your games, this week, system checks.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: OVERVIEW
// ============================================================

void PageHeader(ImVec2 o, const char* title, const char* sub)
{
    Txt(Semi(), 20, o, P.text, title);
    if (sub) Txt(Body(), 12, o + ImVec2(0, 30 * S), P.text3, sub);
}

static void DrawRing(ImVec2 box, float frac, bool speed_lines)
{
    const ImVec2 c(box.x + 176 * S, box.y + 140 * S);
    const float r = 112 * S, th = g_set.ring_thickness * S;
    ImDrawList* dl = DL();
    if (speed_lines) {
        // Each line is one pill (a rounded rect), snapped to whole pixels, so all three
        // are perfectly straight and identical. Thick lines + separate round caps at
        // fractional positions came out slightly lumpy.
        const ImU32 sl = P.track_off;
        const float th = std::max(3.f, std::round(5 * S));
        for (float yy : { 118.f, 140.f, 162.f }) {
            const float x0 = std::round(box.x + (yy == 140.f ? 4.f : 12.f) * S);
            const float x1 = x0 + std::round(36 * S);
            const float y0 = std::round(box.y + yy * S - th * 0.5f);
            dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y0 + th), sl, th * 0.5f);
        }
    }
    dl->AddCircle(c, r, P.ring_track, 128, th);
    frac = std::clamp(frac, 0.f, 1.f);
    if (frac > 0.002f) {
        const float a0 = -IM_PI * 0.5f, a1 = a0 + frac * IM_PI * 2;
        const int segs = std::max(12, (int)(128 * frac));
        // soft glow under the arc (round at the ends too), then the arc itself with round caps
        GlowArc(dl, c, r, a0, a1, th * 0.5f, th * 0.5f + 10 * S, Alpha(P.accent, 0.30f));
        dl->PathArcTo(c, r, a0, a1, segs);
        dl->PathStroke(P.accent, 0, th);
        dl->AddCircleFilled(ImVec2(c.x + cosf(a0) * r, c.y + sinf(a0) * r), th * 0.5f, P.accent, 24);
        dl->AddCircleFilled(ImVec2(c.x + cosf(a1) * r, c.y + sinf(a1) * r), th * 0.5f, P.accent, 24);
    }
}

void CenterText(ImFont* f, float px, float cx, float y, ImU32 col, const char* s)
{
    ImVec2 ts = TextSize(f, px, s);
    Txt(f, px, ImVec2(cx - ts.x * 0.5f, y), col, s);
}

// "Tue Sep 22 14:39:59 2026" (history timestamps) -> time_t, 0 if it doesn't parse
time_t ParseCtime(const std::string& ts)
{
    char wd[4] = {}, mon[4] = {};
    int day = 0, hh = 0, mm = 0, ss = 0, year = 0;
    if (sscanf_s(ts.c_str(), "%3s %3s %d %d:%d:%d %d", wd, (unsigned)sizeof(wd), mon, (unsigned)sizeof(mon),
            &day, &hh, &mm, &ss, &year) != 7) return 0;
    static const char* months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int m = -1;
    for (int i = 0; i < 12; ++i) if (_stricmp(mon, months[i]) == 0) m = i;
    if (m < 0) return 0;
    tm t{}; t.tm_year = year - 1900; t.tm_mon = m; t.tm_mday = day; t.tm_hour = hh; t.tm_min = mm; t.tm_sec = ss; t.tm_isdst = -1;
    return mktime(&t);
}

// "just now", "3h ago", "yesterday", "4 days ago", "Sep 5"
static std::string Ago(time_t when)
{
    if (!when) return "";
    const double d = difftime(time(nullptr), when);
    if (d < 3600) return "just now";
    if (d < 24 * 3600) return std::to_string((int)(d / 3600)) + "h ago";
    if (d < 48 * 3600) return "yesterday";
    if (d < 7 * 24 * 3600) return std::to_string((int)(d / 86400)) + " days ago";
    tm t{}; localtime_s(&t, &when);
    char b[16]; strftime(b, sizeof(b), "%b %d", &t);
    return b;
}

// Small area graph of the last SPARK_N samples of series k, inside [a, b]
static void Sparkline(int k, ImVec2 a, ImVec2 b, ImU32 col)
{
    const int n = g_spark_count;
    if (n < 2) return;
    ImDrawList* dl = DL();
    const float w = b.x - a.x, h = b.y - a.y;
    auto pt = [&](int i) {   // newest sample sits at the right edge, older ones scroll left
        const float x = b.x - (float)(n - 1 - i) / (SPARK_N - 1) * w;
        const float v = std::clamp(g_spark[k][i], 0.f, 100.f) / 100.f;
        return ImVec2(x, b.y - v * h);
    };
    for (int i = 1; i < n; ++i) {   // soft fill under the line, one convex quad per step
        const ImVec2 p0 = pt(i - 1), p1 = pt(i);
        dl->AddQuadFilled(p0, p1, ImVec2(p1.x, b.y), ImVec2(p0.x, b.y), Alpha(col, 0.13f));
    }
    std::vector<ImVec2> line;
    line.reserve(n);
    for (int i = 0; i < n; ++i) line.push_back(pt(i));
    if (GlowAll()) {
        GlowLine(dl, line.data(), n, 0.8f * S, 5 * S, Alpha(col, 0.30f));
        GlowDot(dl, line.back(), 2.6f * S, 6 * S, Alpha(col, 0.5f));
    }
    dl->AddPolyline(line.data(), n, col, 0, 1.6f * S);
    dl->AddCircleFilled(line.back(), 2.6f * S, col);
}

// Smooth wheel scrolling for the current child window (same feel as the page scroll)
struct Glide { float target = 0, pos = 0; };
static void GlideScroll(Glide& g)
{
    ImGuiIO& io = ImGui::GetIO();
    const float cur = ImGui::GetScrollY(), max = ImGui::GetScrollMaxY();
    if (std::fabs(cur - std::round(g.pos)) > 1.f) g.pos = g.target = cur;
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && io.MouseWheel != 0.f && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId))
        g.target -= io.MouseWheel * 110.f * S;
    g.target = std::clamp(g.target, 0.f, max);
    g.pos = std::clamp(g.pos, 0.f, max);
    const float gap = g.target - g.pos;
    if (std::fabs(gap) > 0.25f) {
        g.pos = Anim() ? g.pos + gap * (1.f - std::exp(-18.f * Dt())) : g.target;
        if (std::fabs(g.target - g.pos) < 0.25f) g.pos = g.target;
        WantFrames(0.05);
    }
    else g.pos = g.target;
    const float px = std::round(g.pos);
    if (px != cur) ImGui::SetScrollY(px);
}

// ---- the sections under the ring ----

static const float OV_GAMES_H = 104.f, OV_CARDS_H = 184.f;   // unscaled heights, used for layout up front

// Your games: most recently played first, click to launch
static void OverviewGames(ImVec2 a, float w)
{
    Label(a, "YOUR GAMES");
    {
        const char* all = "All games";
        const ImVec2 ls = TextSize(Body(), 11.5f, all);
        bool hov;
        if (Hit("##allg", ImVec2(a.x + w - ls.x, a.y - 2 * S), ls + ImVec2(0, 4 * S), &hov)) g_page = PG_Games;
        Txt(Body(), 11.5f, ImVec2(a.x + w - ls.x, a.y - 1 * S), hov ? P.text : P.accent, all);
    }
    // last time each game was played
    std::map<std::string, time_t> last;
    for (auto& h : g_hist) { const time_t t = ParseCtime(h.timestamp); auto& v = last[Lower(h.game)]; v = std::max(v, t); }
    std::vector<const UiGame*> list;
    for (auto& g : g_games) if (g.enabled) list.push_back(&g);
    std::stable_sort(list.begin(), list.end(), [&](const UiGame* x, const UiGame* y2) { return last[x->exe] > last[y2->exe]; });

    const float ty = a.y + 24 * S, th = 66 * S, gap = 10 * S;
    // as many tiles as fit; with only a couple of games they widen a little instead of leaving a gap
    const int fit = std::max(1, (int)((w + gap) / (170 * S + gap)));
    const int cols = std::clamp((int)list.size(), std::min(3, fit), fit);
    const float tw = (w - gap * (cols - 1)) / cols;
    if (list.empty()) {
        const ImVec2 ca(a.x, ty), cb(a.x + w, ty + th);
        Card(ca, cb);
        // an Import button right here: the quickest way to get going (3.4)
        const float bw = BtnWidth("Import games", I_Download, nullptr, 12.5f);
        TxtClip(Body(), 12, ImVec2(ca.x + 16 * S, ca.y + (th - TextSize(Body(), 12, "A").y) * 0.5f), P.text3,
            "No games yet. Import the ones you have, or launch one with auto-detection on.", cb.x - 14 * S - bw - 12 * S - (ca.x + 16 * S));
        if (Btn("##ovimp", ImVec2(cb.x - 14 * S - bw, ca.y + (th - 34 * S) * 0.5f), 34 * S, "Import games", B_Accent, I_Download, nullptr, bw, 12.5f)) {
            g_page = PG_Games;
            g_imp_open_req = true;
        }
        return;
    }
    for (int i = 0; i < cols && i < (int)list.size(); ++i) {
        const UiGame& g = *list[i];
        const ImVec2 ta(a.x + i * (tw + gap), ty), tb(ta.x + tw, ty + th);
        ImGui::PushID(g.exe.c_str());
        bool hov;
        const bool clicked = Hit("##gt", ta, tb - ta, &hov);
        const float ht = HoverT("##h", hov);
        ImGui::PopID();
        DL()->AddRectFilled(ta, tb, LerpCol(P.surf, P.surf2, ht), Rad(12));
        DL()->AddRect(ta, tb, LerpCol(P.line_soft, P.line, ht), Rad(12), 0, 1.f);
        GameIcon(g, ImVec2(ta.x + 12 * S, ta.y + (th - 38 * S) * 0.5f), 38 * S, false);
        const float tx = ta.x + 60 * S, tmax = tw - 72 * S;
        TxtClip(Semi(), 12.5f, ImVec2(tx, ta.y + 15 * S), P.text, GameName(g.exe), tmax);
        const time_t t = last[g.exe];
        const std::string sub = t ? "Played " + Ago(t) : "Not played yet";
        TxtClip(Body(), 11, ImVec2(tx, ta.y + 36 * S), P.text3, sub, tmax);
        if (!g.path.empty()) {
            if (ht > 0.01f) DrawIcon(I_Play, ImVec2(tb.x - 16 * S, ta.y + th * 0.5f), 12, Alpha(P.accent, ht));
            Tip(("Launch " + GameName(g.exe)).c_str());
            if (clicked) {
                if (bridge::launch_game(g.exe)) Notice("Launching " + GameName(g.exe));
                else Notice("Couldn't find " + g.exe + " on disk", true);
            }
        }
        else {
            Tip("Optimizer doesn't know where this game lives yet. Play it once, or use Find icons on the Games page.");
            if (clicked) g_page = PG_Games;
        }
    }
}

// This week: time, sessions, top game, and a bar per day
static void OverviewWeek(ImVec2 a, ImVec2 b)
{
    Card(a, b);
    Label(a + ImVec2(16 * S, 14 * S), "THIS WEEK");
    const time_t now = time(nullptr);
    tm today{}; localtime_s(&today, &now);
    today.tm_hour = today.tm_min = today.tm_sec = 0;
    const time_t midnight = mktime(&today);
    float day_secs[7] = {};   // [6] is today
    int sessions = 0, secs = 0;
    std::map<std::string, int> per_game;
    for (auto& h : g_hist) {
        const time_t t = ParseCtime(h.timestamp);
        if (!t) continue;
        const int back = t >= midnight ? 0 : (int)std::ceil(difftime(midnight, t) / 86400.0);
        if (back > 6) continue;
        day_secs[6 - back] += (float)h.duration_sec;
        ++sessions; secs += h.duration_sec;
        per_game[GameName(h.game)] += h.duration_sec;
    }
    std::string top;
    int best = 0;
    for (auto& kv : per_game) if (kv.second > best) { best = kv.second; top = kv.first; }
    Txt(Semi(), 22, a + ImVec2(16 * S, 36 * S), P.text, secs ? Duration(secs).c_str() : "0m");
    std::string sub = sessions == 0 ? "Nothing played in the last 7 days"
        : std::to_string(sessions) + (sessions == 1 ? " session" : " sessions") + ", mostly " + top;
    TxtClip(Body(), 11.5f, a + ImVec2(16 * S, 66 * S), P.text3, sub, b.x - a.x - 32 * S);

    // bars: one per day, today on the right in the accent color
    const float cx0 = a.x + 16 * S, cx1 = b.x - 16 * S, cy1 = b.y - 30 * S, cy0 = a.y + 92 * S;
    const float slot = (cx1 - cx0) / 7.f, bw = std::min(slot * 0.55f, 28 * S);
    float mx = 1;
    for (float v : day_secs) mx = std::max(mx, v);
    for (int i = 0; i < 7; ++i) {
        const float x = cx0 + slot * i + (slot - bw) * 0.5f;
        const float f = day_secs[i] / mx;
        ImGui::PushID(i);
        const float ef = Ease(ImGui::GetID("##wk"), f, 8.f);
        ImGui::PopID();
        DL()->AddRectFilled(ImVec2(x, cy0), ImVec2(x + bw, cy1), Alpha(P.track_off, 0.5f), 4 * S);
        if (ef > 0.01f) DL()->AddRectFilled(ImVec2(x, cy1 - (cy1 - cy0) * ef), ImVec2(x + bw, cy1), i == 6 ? P.accent : Alpha(P.accent, 0.45f), 4 * S);
        const time_t dt2 = midnight - (time_t)(6 - i) * 86400;
        tm d{}; localtime_s(&d, &dt2);
        static const char* dn[] = { "S", "M", "T", "W", "T", "F", "S" };
        CenterText(Body(), 10.5f, x + bw * 0.5f, cy1 + 7 * S, i == 6 ? P.text2 : P.text3, dn[d.tm_wday]);
    }
}

// System checks: the Windows settings that matter for games
// Tall enough for every check (the This week card next to it matches).
static float ChecksH()
{
    return std::max(OV_CARDS_H, 38.f + (float)g_checks.size() * 34.f + 10.f) * S;
}

static void OverviewChecks(ImVec2 a, ImVec2 b)
{
    Card(a, b);
    Label(a + ImVec2(16 * S, 14 * S), "SYSTEM CHECKS");
    const float rh = 34 * S;
    float ry = a.y + 38 * S;
    for (size_t i = 0; i < g_checks.size() && ry + rh <= b.y - 6 * S; ++i) {
        const UiCheck& c = g_checks[i];
        ImGui::PushID((int)i);
        const float cy = ry + rh * 0.5f;
        // a fix / undo / open button on the right; the row's hover (and tooltip) stops short of it
        float right = b.x - 18 * S;
        if (!c.action.empty()) {
            const float bw = BtnWidth(c.action.c_str(), I_None, nullptr, 11.5f);
            right = b.x - 14 * S - bw;
            if (Btn("##fix", ImVec2(right, cy - 12 * S), 24 * S, c.action.c_str(), B_Ghost, I_None, nullptr, bw, 11.5f)) {
                if (c.action_id.rfind("net:", 0) == 0) Notice("Restarting your network adapter...");
                bridge::check_action(c.action_id);
                g_checks_at = -100;   // look again soon
            }
            right -= 10 * S;
        }
        bool hov;
        Hit("##ck", ImVec2(a.x + 8 * S, ry), ImVec2(right - a.x - 8 * S, rh), &hov);
        Tip(c.tip.c_str());
        const float ht = HoverT("##h", hov);
        ImGui::PopID();
        if (ht > 0.01f) DL()->AddRectFilled(ImVec2(a.x + 8 * S, ry), ImVec2(b.x - 8 * S, ry + rh), Alpha(P.surf2, 0.7f * ht), Rad(8));
        const ImU32 dot = c.level == 0 ? P.accent : c.level == 2 ? P.warn : P.text3;
        DL()->AddCircleFilled(ImVec2(a.x + 22 * S, cy), 3.5f * S, dot);
        const ImVec2 vs = TextSize(Semi(), 12, c.value.c_str());
        TxtClip(Body(), 12.5f, ImVec2(a.x + 34 * S, cy - TextSize(Body(), 12.5f, "A").y * 0.5f), P.text, c.name, right - vs.x - 12 * S - (a.x + 34 * S));
        Txt(Semi(), 12, ImVec2(right - vs.x, cy - vs.y * 0.5f), c.level == 2 ? P.warn : P.text2, c.value.c_str());
        ry += rh;
    }
    if (g_checks.empty()) Txt(Body(), 12, a + ImVec2(16 * S, 44 * S), P.text3, "Checking...");
}

void PageOverview(ImVec2 o, float W, float H)
{
    const UiStatus& st = g_st;
    const bool live = st.session_active;
    PageHeader(o, "Overview", Halloween() ? "Tweaks haunt your PC while a game runs and vanish when it closes"
                            : Christmas() ? "Tweaks deck out your PC while a game runs and pack away when it closes"
                                          : "Tweaks apply while a game runs and revert when it closes");

    // status pill
    {
        const char* label = st.paused ? "Paused" : (live ? "Live" : "Ready");
        ImU32 dot = st.paused ? P.warn : (live ? P.accent : P.text3);
        ImVec2 ls = TextSize(Body(), 12, label);
        ImVec2 a(o.x + W - ls.x - 38 * S, o.y + 6 * S), b(o.x + W, o.y + 36 * S);
        DL()->AddRectFilled(a, b, P.surf, 15 * S);
        DL()->AddRect(a, b, P.line, 15 * S, 0, 1.f);
        const ImVec2 dc(a.x + 16 * S, (a.y + b.y) * 0.5f);
        // Live: a slow ripple off the dot. Only while this window has focus, so it
        // never keeps the GPU busy behind a game.
        if (live && !st.paused && g_active && Anim()) {
            const float ph = (float)std::fmod(ATime() * 0.7 * g_set.anim_speed, 1.0);
            DL()->AddCircleFilled(dc, (3.5f + ph * 7.f) * S, Alpha(dot, 0.45f * (1.f - ph) * (1.f - ph)), 24);
            WantSlowFrames(0.1);   // a slow ripple: 30 fps is plenty
        }
        DL()->AddCircleFilled(dc, 3.5f * S, dot);
        Txt(Body(), 12, ImVec2(a.x + 27 * S, (a.y + b.y - ls.y) * 0.5f), P.text, label);
    }

    const int total = std::max(1, st.total_features);
    const int applied = (int)st.active_features.size();

    // Lay the page out before drawing it: the ring and the right-hand column form one
    // block, with the buttons under it. In a tall window the whole thing is centered
    // instead of clinging to the top with the buttons pinned to the bottom.
    const float ring_w = 326 * S, ring_h = 292 * S;
    const float col_w = std::min(W - ring_w, 640 * S);          // don't let the cards stretch forever
    const float block_w = ring_w + col_w;
    const float ox = o.x + std::max(0.f, (W - block_w) * 0.5f);   // center the pair when there is spare width
    const int   live_rows = live ? std::clamp(applied, 1, 4) : 0;
    const float card_h = !g_set.home_active ? 0.f
        : live ? 40 * S + live_rows * 28 * S + (applied > live_rows ? 30 * S : 16 * S)
               : 124 * S;
    float col_h = 18 * S + 46 * S + 14 * S * D();                 // "Preset" label + segmented + gap
    if (g_set.home_stats) col_h += 92 * S * D() + 14 * S * D();
    col_h += card_h;
    const float block_h = std::max(ring_h, col_h);
    // The buttons keep their place at the bottom of the page; the ring and the cards
    // are centered in the room between the header and them.
    const float actions_h = 40 * S, actions_gap = 20 * S;
    const float head_h = 70 * S * D();
    // Under the ring: your games, then this week + system checks. The body scrolls
    // when it doesn't fit; the Pause / Revert row stays pinned at the bottom.
    const bool  has_games = true;
    const float ext_h = (has_games ? OV_GAMES_H * S + 18 * S : 0.f) + ChecksH();
    const float content_h = block_h + 26 * S + ext_h;
    const float body_top = o.y + head_h;
    const float body_h = H - head_h - actions_h - actions_gap;
    ImGui::SetCursorScreenPos(ImVec2(o.x - 6 * S, body_top));   // slack: card borders aren't clipped, the scroll marker sits clear of them
    ImGui::BeginChild("##ovbody", ImVec2(W + 22 * S, body_h), 0,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
    static Glide glide;
    static double glide_page_at = -1;
    if (glide_page_at != g_page_at) { glide_page_at = g_page_at; glide = Glide(); ImGui::SetScrollY(0); }
    else GlideScroll(glide);
    if (g_dev_ov_bottom) { glide.target = glide.pos = ImGui::GetScrollMaxY(); ImGui::SetScrollY(glide.pos); }   // preview: show the bottom
    else if (g_dev_ov_scroll >= 0) { glide.target = glide.pos = std::min(g_dev_ov_scroll * S, ImGui::GetScrollMaxY()); ImGui::SetScrollY(glide.pos); }
    FadeIn body_fade(g_page_at, 0.32f, 12.f);   // own draw list, so it needs its own copy of the page fade
    const float scroll_y = ImGui::GetScrollY();
    // everything fits: center it like before; otherwise start at the top and scroll
    const float top = body_top - scroll_y + std::max(0.f, (body_h - content_h) * 0.45f);

    // ring
    float target = 0;
    if (g_ring_reset) { ImGui::GetStateStorage()->SetFloat(ImGui::GetID("##ringfill"), 0.f); g_ring_reset = false; }
    if (g_set.ring_shows == 0) target = live ? (float)applied / total : 0.f;
    else if (g_set.ring_shows == 1) target = (float)(st.cpu / 100.0);
    else target = (float)(st.mem / 100.0);
    g_ring_t = Ease(ImGui::GetID("##ringfill"), target, 6.f, 0.002f);   // slow and smooth; restarts from 0 on page entry
    // Center the ring in its own column, so the gaps either side match. With the speed
    // lines on, the shape reaches 174 px left of center but only 112 px right, so the
    // whole group is centered rather than the circle alone.
    const float lead = g_set.speed_lines ? 174 * S : 112 * S;
    const float ring_cx = ox + ring_w * 0.5f + (lead - 112 * S) * 0.5f;
    if (!live) OverviewSeason(ImVec2(ring_cx, top + 140 * S));   // the ghost / sleigh, behind the ring
    BlurDisc(ImVec2(ring_cx, top + 140 * S), (112.f - g_set.ring_thickness * 0.5f) * S + 1.f, 7.f * S);   // frosted inside
    DrawRing(ImVec2(ring_cx - 176 * S, top), g_ring_t, g_set.speed_lines);

    const float cx = ring_cx;
    const float cy = top + 140 * S;
    {   // secrets: click the ring 13 times in a row for Halloween, 25 for Christmas (counted when the clicking stops)
        static int clicks = 0;
        static double last = 0;
        const ImVec2 m = ImGui::GetIO().MousePos;
        const double now = ATime();
        if (ImGui::IsMouseClicked(0) && ImGui::IsWindowHovered() && std::hypot(m.x - cx, m.y - cy) < 124 * S) {
            clicks = now - last < 0.8 ? clicks + 1 : 1;
            last = now;
            WantFrames(0.9);   // keep drawing until the pause that ends the count
        }
        else if (clicks > 0 && now - last >= 0.8) {
            const Season se = clicks == 13 ? SEASON_HALLOWEEN : clicks == 25 ? SEASON_CHRISTMAS : SEASON_NONE;
            clicks = 0;
            const bool hw = se == SEASON_HALLOWEEN;
            if (se != SEASON_NONE && g_season_secret == se) { g_season_secret = SEASON_NONE; Notice(hw ? "The bats went home" : "The snow stopped"); }
            else if (se != SEASON_NONE) {
                if (CurrentSeason() != se) { g_season_secret = se; Notice(hw ? "Boo! Halloween, just for this session" : "Ho ho ho! Christmas, just for this session"); }
                else Notice(hw ? "Happy Halloween!" : "Merry Christmas!");
                if (Anim()) StartSeasonBurst(ImVec2(cx, cy));
            }
        }
    }
    {
        const char* status = st.paused ? "Paused" : (live ? "Optimizing" : "Ready");
        ImU32 scol = st.paused ? P.warn : (live ? P.accent : P.text3);
        std::string big, mid, foot;
        if (g_set.ring_shows == 0) {
            big = live ? GameName(st.game) : "Idle";
            mid = live ? Clock(st.elapsed_sec) : "No game running";
            if (live && st.fps >= 0) mid += "   " + std::to_string((int)std::lround(st.fps)) + " fps";
            foot = live ? (std::to_string(applied) + " of " + std::to_string(st.total_features) + " tweaks on")
                : (std::to_string(st.games_configured) + " games watched");
            if (live && st.games_running.size() > 1) {   // more than one game in the session
                big += " +" + std::to_string(st.games_running.size() - 1);
                foot = "Also ";
                for (size_t i = 1; i < st.games_running.size(); ++i) foot += (i > 1 ? ", " : "") + GameName(st.games_running[i]);
                if (foot.size() > 34) foot = foot.substr(0, 32) + "..";
            }
        }
        else if (g_set.ring_shows == 1) {
            big = std::to_string((int)std::lround(st.cpu)) + "%";
            mid = "CPU load";
            foot = live ? GameName(st.game) + "  " + Clock(st.elapsed_sec) : "No game running";
        }
        else {
            big = std::to_string((int)std::lround(st.mem)) + "%";
            char b[48]; snprintf(b, sizeof(b), "%d / %d GB", (int)std::lround(st.mem_used_gb), (int)std::lround(st.mem_total_gb));
            mid = b;
            foot = live ? GameName(st.game) + "  " + Clock(st.elapsed_sec) : "No game running";
        }
        ImFont* bf = Semi();
        float bigpx = 36;
        while (bigpx > 18 && TextSize(bf, bigpx, big.c_str()).x > 190 * S) bigpx -= 2;
        const float bh = TextSize(bf, bigpx, big.c_str()).y;
        const float total_h = 16 * S + bh + 22 * S + 22 * S;
        float y = cy - total_h * 0.5f;
        CenterText(Semi(), 11, cx, y, scol, status); y += 16 * S;
        CenterText(bf, bigpx, cx, y, P.text, big.c_str()); y += bh + 2 * S;
        NumCenter(Body(), g_set.ring_shows == 0 && live ? 15.f : 13.f, cx, y, P.text2, mid.c_str()); y += 24 * S;
        CenterText(Body(), 11, cx, y, P.text3, foot.c_str());
    }

    // right column
    const float rx = ox + ring_w;
    const float rw = col_w;
    float y = top;
    Label(ImVec2(rx, y), "Preset"); y += 18 * S;
    {
        // Recommended / Safe / Balanced / Aggressive, plus a fifth slot for custom presets
        // when any exist: it shows the active custom one, or opens a picker.
        std::vector<const UiPreset*> customs;
        for (auto& p : g_presets) if (!p.builtin) customs.push_back(&p);
        const UiPreset* act = ActivePreset();
        const bool custom_active = act && !act->builtin;
        std::string slot4 = custom_active ? act->name : "Custom";
        const char* labels[5] = { MODE_LABELS[0], MODE_LABELS[1], MODE_LABELS[2], MODE_LABELS[3], nullptr };
        const ImU32 dots[5] = { MODE_DOTS[0], MODE_DOTS[1], MODE_DOTS[2], MODE_DOTS[3], P.accent };
        const int n = customs.empty() ? 4 : 5;
        const float px = n == 5 ? 11.f : 12.f;
        if (n == 5) {   // fit the custom name into its segment
            const float seg_w = (rw - 8 * S - 16 * S) / 5 - 22 * S;
            while (slot4.size() > 3 && TextSize(Semi(), px, slot4.c_str()).x > seg_w) slot4.pop_back();
            if (custom_active && slot4 != act->name) slot4 += "..";
            labels[4] = slot4.c_str();
        }
        int m = custom_active ? 4 : ModeIndex(st.mode);
        const int before = m;
        g_rect_preset = ImVec4(rx, y, rx + rw, y + 46 * S);
        if (Segmented("##mode", ImVec2(rx, y), rw, 46 * S, labels, n, &m, dots, px)) {
            if (m < 4) SelectPreset(MODE_KEYS[m]);
            else if (customs.size() == 1) SelectPreset(customs[0]->key);
            else { m = before; ImGui::OpenPopup("##custompick"); }
        }
        // several custom presets: pick one
        ImGui::SetNextWindowPos(ImVec2(rx + rw * 0.75f, y + 50 * S), ImGuiCond_Always, ImVec2(0.5f, 0));
        ImGui::SetNextWindowSizeConstraints(ImVec2(rw * 0.4f, 0), ImVec2(rw, FLT_MAX));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6 * S, 6 * S));
        if (ImGui::BeginPopup("##custompick")) {
            PopIn pop(0.16f);
            for (const UiPreset* c : customs) {
                ImGui::PushFont(Body(), 12.5f);
                if (ImGui::Selectable(c->name.c_str(), act == c, 0, ImVec2(0, 26 * S))) SelectPreset(c->key);
                ImGui::PopFont();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        y += 46 * S + 14 * S * D();
    }

    if (g_set.home_stats) {
        // CPU, memory and (when the PC reports it) GPU: the number plus a graph of the
        // last two minutes
        const bool gpu = st.gpu >= 0;
        const int n = gpu ? 3 : 2;
        const float gap = 10 * S, cw = (rw - gap * (n - 1)) / n, ch = 92 * S * D();
        auto stat = [&](int k, float x, const char* name, const std::string& right, double pct) {
            ImVec2 a(x, y), b(x + cw, y + ch);
            Card(a, b);
            Txt(Body(), 11, a + ImVec2(14 * S, 12 * S), P.text3, name);
            const float room = cw - 28 * S - TextSize(Body(), 11, name).x - 10 * S;
            ImVec2 rs = TextSize(Body(), 11, right.c_str());
            if (room > 30 * S) TxtClip(Body(), 11, ImVec2(b.x - 14 * S - std::min(rs.x, room), a.y + 12 * S), P.text3, right, room);
            const float ep = Ease(ImGui::GetID(name), (float)pct, 7.f, 0.5f, true);   // numbers glide between samples (at 30 fps), then rest
            std::string v = std::to_string((int)std::lround(ep)) + "%";
            NumTxt(Semi(), 22, a + ImVec2(14 * S, 28 * S * D()), P.text, v.c_str());
            Sparkline(k, ImVec2(a.x + 12 * S, b.y - 30 * S * D()), ImVec2(b.x - 12 * S, b.y - 10 * S), P.accent);
        };
        stat(0, rx, "CPU", ShortCpu(st.cpu_name), st.cpu);
        char mb[48]; snprintf(mb, sizeof(mb), "%d / %d GB", (int)std::lround(st.mem_used_gb), (int)std::lround(st.mem_total_gb));
        stat(1, rx + cw + gap, "Memory", mb, st.mem);
        if (gpu) stat(2, rx + (cw + gap) * 2, "GPU", ShortGpu(st.gpu_name), st.gpu);
        y += ch + 14 * S * D();
    }

    const float actions_y = o.y + H - actions_h;
    g_rect_actions = ImVec4(ox, actions_y, ox + 330 * S, actions_y + actions_h);
    if (g_set.home_active) {
        if (live) {
            const int rows = live_rows;
            ImVec2 a(rx, y), b(rx + rw, y + card_h);
            Card(a, b);
            Txt(Semi(), 12.5f, a + ImVec2(16 * S, 12 * S), P.text, "Active now");
            std::string n = std::to_string(applied);
            ImVec2 ns = TextSize(Body(), 12, n.c_str());
            Txt(Body(), 12, ImVec2(b.x - 16 * S - ns.x, a.y + 13 * S), P.text3, n.c_str());
            float ry = a.y + 38 * S;
            for (int i = 0; i < std::min(rows, applied); ++i) {
                const std::string& key = st.active_features[i];
                const FeatInfo* fi = FindFeat(key);
                if (GlowAll()) GlowDot(DL(), ImVec2(a.x + 19 * S, ry + 14 * S), 3 * S, 5 * S, Alpha(P.accent, 0.45f));
                DL()->AddCircleFilled(ImVec2(a.x + 19 * S, ry + 14 * S), 3 * S, P.accent);
                TxtClip(Body(), 12.5f, ImVec2(a.x + 32 * S, ry + 6 * S), P.text, FeatName(key), rw - 130 * S);
                const char* cat = fi ? CAT_NAMES[fi->cat] : "";
                ImVec2 cs = TextSize(Body(), 11, cat);
                Txt(Body(), 11, ImVec2(b.x - 16 * S - cs.x, ry + 8 * S), P.text3, cat);
                ry += 28 * S;
            }
            if (applied > rows) {
                std::string more = "+" + std::to_string(applied - rows) + " more";
                bool hov;
                ImVec2 ms = TextSize(Body(), 12, more.c_str());
                if (Hit("##more", ImVec2(a.x + 16 * S, ry + 2 * S), ms + ImVec2(0, 6 * S), &hov)) g_page = PG_Tweaks;
                Txt(Body(), 12, ImVec2(a.x + 16 * S, ry + 4 * S), hov ? P.text : P.accent, more.c_str());
            }
        }
        else {
            ImVec2 a(rx, y), b(rx + rw, y + card_h);
            Card(a, b);
            Txt(Semi(), 12.5f, a + ImVec2(16 * S, 14 * S), P.text, "Waiting for a game");
            std::string line = "Watching " + std::to_string(st.games_configured) +
                (st.games_configured == 1 ? " game." : " games.") +
                (st.detection_on ? " Auto-detection will offer to add new ones." : " Auto-detection is off.");
            ImGui::PushFont(Body(), 12);
            ImGui::PushStyleColor(ImGuiCol_Text, P.v_text2);
            ImGui::SetCursorScreenPos(a + ImVec2(16 * S, 38 * S));
            ImGui::PushTextWrapPos(b.x - 16 * S);
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            ImGui::PopFont();
            if (Btn("##mg", ImVec2(a.x + 16 * S, b.y - 50 * S), 36 * S, "Manage games", B_Secondary, I_Gamepad))
                g_page = PG_Games;
        }
    }

    // ---- under the ring ----
    {
        float sy = top + block_h + 26 * S;
        if (has_games) { OverviewGames(ImVec2(ox, sy), block_w); sy += OV_GAMES_H * S + 18 * S; }
        const float cgap = 14 * S, cw2 = (block_w - cgap) * 0.5f;
        OverviewWeek(ImVec2(ox, sy), ImVec2(ox + cw2, sy + ChecksH()));
        OverviewChecks(ImVec2(ox + cw2 + cgap, sy), ImVec2(ox + block_w, sy + ChecksH()));
        sy += ChecksH();   // the cards' real height: it grows with the checks (3.3's OV_CARDS_H here cut them off)
        ImGui::SetCursorScreenPos(ImVec2(o.x, sy + 8 * S));
        ImGui::Dummy(ImVec2(1, 1));
    }
    // a soft fade and a slim scroll marker say "there's more below"
    {
        const float max = ImGui::GetScrollMaxY(), cur = ImGui::GetScrollY();
        if (max > 1.f) {
            const ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (cur > 1.f) {   // scrolled down: content slides under a soft edge instead of a hard cut
                const float fh = 20 * S;
                dl->AddRectFilledMultiColor(ImVec2(wp.x, wp.y), ImVec2(wp.x + ws.x, wp.y + fh),
                    P.bg, P.bg, Alpha(P.bg, 0.f), Alpha(P.bg, 0.f));
            }
            if (cur < max - 1.f) {
                const float fh = 28 * S;
                dl->AddRectFilledMultiColor(ImVec2(wp.x, wp.y + ws.y - fh), ImVec2(wp.x + ws.x, wp.y + ws.y),
                    Alpha(P.bg, 0.f), Alpha(P.bg, 0.f), P.bg, P.bg);
            }
            const float track = ws.y - 8 * S, thumb = std::max(24 * S, track * ws.y / (ws.y + max));
            const float ty = wp.y + 4 * S + (track - thumb) * (cur / max);
            dl->AddRectFilled(ImVec2(wp.x + ws.x - 6 * S, ty), ImVec2(wp.x + ws.x - 3 * S, ty + thumb), Alpha(P.text3, 0.45f), 2 * S);
        }
    }
    ImGui::EndChild();

    // actions
    float ax = ox;
    if (Btn("##pause", ImVec2(ax, actions_y), 40 * S, st.paused ? "Resume" : "Pause", B_Secondary, st.paused ? I_Play : I_Pause)) {
        bridge::set_paused(!st.paused);
        g_st.paused = !st.paused;
    }
    Tip(st.paused ? "Start optimizing games again" : "Games still launch, but no tweaks get applied until you resume");
    ax += BtnWidth(st.paused ? "Resume" : "Pause", I_Pause, nullptr) + 10 * S;
    if (live) {
        if (Btn("##revert", ImVec2(ax, actions_y), 40 * S, "Revert all", B_Danger, I_Revert, "Ctrl Alt R")) bridge::panic();
        Tip("Undoes every tweak right now and pauses optimizing. Works from inside a game with Ctrl + Alt + R.");
    }
    if (!st.last_game.empty()) {
        std::string s = "Last: " + GameName(st.last_game) + ", " + Duration(st.last_duration_sec);
        ImVec2 ts = TextSize(Body(), 12, s.c_str());
        float x = ox + block_w - ts.x;
        Txt(Body(), 12, ImVec2(x, actions_y + (40 * S - ts.y) * 0.5f), P.text3, s.c_str());
        DrawIcon(I_Shield, ImVec2(x - 14 * S, actions_y + 20 * S), 15, P.accent);
    }
}
