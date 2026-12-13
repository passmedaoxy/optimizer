// page_history.cpp: History page: tiles, by game (with the FPS trend), sessions.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: HISTORY
// ============================================================

std::set<int> g_hist_open;   // sessions (index into g_hist) showing their details

// The panel under an opened session: preset, the restore check and the tweaks that ran.
// Returns its height; draws only when `draw`.
// This session against the same game on the preset it was otherwise played with most
// (averages weighted by play time). False when there's nothing to compare with.
bool PresetDelta(const UiSession& s, std::string& other, int& n, double& d_avg, double& d_low)
{
    if (s.fps_avg <= 0 || s.mode.empty()) return false;
    struct Agg { double avg = 0, low = 0, secs = 0; int n = 0; };
    std::map<std::string, Agg> by;
    for (const UiSession& o : g_hist) {
        if (o.fps_avg <= 0 || o.mode.empty() || o.mode == s.mode || Lower(o.game) != Lower(s.game)) continue;
        Agg& g = by[o.mode];
        const double w = std::max(1, o.duration_sec);
        g.avg += o.fps_avg * w; g.low += o.fps_low * w; g.secs += w; ++g.n;
    }
    const std::pair<const std::string, Agg>* best = nullptr;
    for (auto& kv : by) if (!best || kv.second.n > best->second.n) best = &kv;
    if (!best || best->second.secs <= 0) return false;
    const double oa = best->second.avg / best->second.secs, ol = best->second.low / best->second.secs;
    other = best->first;
    n = best->second.n;
    d_avg = oa > 0 ? (s.fps_avg / oa - 1.0) * 100.0 : 0;
    d_low = ol > 0 ? (s.fps_low / ol - 1.0) * 100.0 : 0;
    return true;
}

static float SessionDetail(const UiSession& s, ImVec2 p, float w, bool draw, float alpha = 1.f)
{
    ImDrawList* dl = DL();
    float y = p.y + 10 * S;
    auto text = [&](ImFont* f, float px, ImU32 col, const std::string& t, float x) {
        if (draw) dl->AddText(f, px * FS(), ImVec2(x, y), Alpha(col, alpha), t.c_str());
        return TextSize(f, px, t.c_str());
    };
    if (s.mode.empty() && s.tweaks.empty()) {
        // One line, centered in the panel the caller draws. That rect runs from 6px
        // above this origin to (height - 10px) below it, so center against that, not
        // against the height we return.
        const std::string msg = "Played before 3.0, so there are no details for this one.";
        const float h = 48 * S;
        const float top = p.y - 6 * S, bottom = p.y + h - 10 * S;
        y = (top + bottom) * 0.5f - TextSize(Body(), 12, msg.c_str()).y * 0.5f;
        text(Body(), 12, P.text3, msg, p.x);
        return h;
    }
    // preset + restore check on one line
    float x = p.x;
    x += text(Body(), 11.5f, P.text3, "Preset  ", x).x;
    x += text(Semi(), 11.5f, P.text, s.mode.empty() ? std::string("-") : PresetName(s.mode), x).x + 22 * S;
    x += text(Body(), 11.5f, P.text3, "Restore check  ", x).x;
    if (s.verify_issues == 0) text(Semi(), 11.5f, P.accent, "Everything was put back", x);
    else if (s.verify_issues > 0) text(Semi(), 11.5f, P.warn, std::to_string(s.verify_issues) + " setting(s) may not have been put back", x);
    else text(Body(), 11.5f, P.text3, "Not checked (ran alongside another game)", x);
    y += 30 * S;
    if (s.fps_avg > 0) {
        char a[32], l[32];
        snprintf(a, sizeof(a), "%.0f fps", s.fps_avg);
        snprintf(l, sizeof(l), "%.0f fps", s.fps_low);
        float fx = p.x;
        fx += text(Body(), 11.5f, P.text3, "Average  ", fx).x;
        fx += text(Semi(), 11.5f, P.text, a, fx).x + 22 * S;
        fx += text(Body(), 11.5f, P.text3, "1% low  ", fx).x;
        text(Semi(), 11.5f, P.text, l, fx);
        y += 30 * S;
        // what switching presets actually did for this game
        std::string other; int on = 0; double da = 0, dl = 0;
        if (PresetDelta(s, other, on, da, dl)) {
            char b1[32], b2[32];
            snprintf(b1, sizeof(b1), "%+.0f%% average", da);
            snprintf(b2, sizeof(b2), "%+.0f%% 1%% low", dl);
            const std::string vs = "vs " + PresetName(other) + " (" + std::to_string(on) + (on == 1 ? " session)  " : " sessions)  ");
            float cx2 = p.x;
            cx2 += text(Body(), 11.5f, P.text3, vs, cx2).x;
            cx2 += text(Semi(), 11.5f, da >= 0 ? P.accent : P.warn, b1, cx2).x + 14 * S;
            text(Semi(), 11.5f, dl >= 0 ? P.accent : P.warn, b2, cx2);
            y += 30 * S;
        }
    }
    const std::string head = "Tweaks applied (" + std::to_string(s.tweaks.size()) + ")";
    y += text(Body(), 11, P.text3, head, p.x).y + 12 * S;
    // tweak chips, wrapped
    const float ch = 27 * S, gap = 7 * S;
    float cx = p.x;
    for (auto& k : s.tweaks) {
        const std::string nm = FeatName(k);
        const float cw = TextSize(Body(), 11, nm.c_str()).x + 20 * S;
        if (cx + cw > p.x + w && cx > p.x) { cx = p.x; y += ch + gap; }
        if (draw) {
            dl->AddRectFilled(ImVec2(cx, y), ImVec2(cx + cw, y + ch), Alpha(P.surf2, alpha), 7 * S);
            dl->AddText(Body(), 11 * FS(), ImVec2(cx + 10 * S, y + (ch - TextSize(Body(), 11, "A").y) * 0.5f), Alpha(P.text2, alpha), nm.c_str());
        }
        cx += cw + gap;
    }
    if (!s.tweaks.empty()) y += ch;
    return y - p.y + 22 * S;
}

// ---- FPS trend for one game (History > By game: click a game) ----
// Average FPS and 1% lows over the game's recent sessions, oldest to newest, each point
// colored by the preset it ran on, and below it each preset's typical 1% low: the
// quickest way to see whether a preset change helped.
std::set<std::string> g_hist_game_open;   // By game rows opened (display name)

static ImU32 PresetDot(const std::string& mode) { const int mi = ModeIndex(mode); return mi >= 0 ? MODE_DOTS[mi] : P.accent; }
static float FpsTrendHeight(int n) { return (n < 2 ? 34.f : 206.f) * S; }

static void FpsTrend(const std::vector<const UiSession*>& ss, ImVec2 p, float w, float alpha)
{
    const int n = (int)ss.size();
    if (n < 2) {
        Txt(Body(), 12, p + ImVec2(0, 8 * S), Alpha(P.text3, alpha),
            n == 0 ? "No FPS measured for this game yet." : "One session with FPS so far. Play it again to see a trend.");
        return;
    }
    const float top = p.y + 30 * S, ch = 118 * S, left = p.x + 34 * S, right = p.x + w;
    double lo = 1e9, hi = 0;
    for (auto* s : ss) { lo = std::min({ lo, s->fps_low, s->fps_avg }); hi = std::max(hi, s->fps_avg); }
    const double pad = std::max(5.0, (hi - lo) * 0.12);
    lo = std::max(0.0, lo - pad); hi += pad;
    auto X = [&](int i) { return left + (right - left) * (float)i / (float)(n - 1); };
    auto Y = [&](double v) { return top + ch - (float)((v - lo) / (hi - lo)) * ch; };

    // the point under the mouse (the newest one otherwise)
    bool hov = false;
    Hit("##trend", ImVec2(left - 8 * S, top - 8 * S), ImVec2(right - left + 16 * S, ch + 16 * S), &hov);
    int sel = n - 1;
    if (hov) sel = std::clamp((int)std::lround((ImGui::GetIO().MousePos.x - left) / (right - left) * (n - 1)), 0, n - 1);

    // readout: date, preset, the two numbers; legend on the right
    {
        const UiSession& s = *ss[sel];
        std::string when = s.timestamp;
        if (const time_t t = ParseCtime(s.timestamp)) { tm d{}; localtime_s(&d, &t); char b[32]; strftime(b, sizeof(b), "%b %d", &d); when = b; }
        char nums[64]; snprintf(nums, sizeof(nums), "%.0f avg  -  %.0f 1%% low", s.fps_avg, s.fps_low);
        const std::string mode = s.mode.empty() ? std::string("-") : PresetName(s.mode);
        float x = p.x;
        Txt(Semi(), 12, ImVec2(x, p.y), Alpha(P.text, alpha), when.c_str()); x += TextSize(Semi(), 12, when.c_str()).x + 12 * S;
        DL()->AddCircleFilled(ImVec2(x + 3 * S, p.y + TextSize(Body(), 12, "A").y * 0.5f), 3.5f * S, Alpha(PresetDot(s.mode), alpha));
        x += 12 * S;
        Txt(Body(), 12, ImVec2(x, p.y), Alpha(P.text2, alpha), mode.c_str()); x += TextSize(Body(), 12, mode.c_str()).x + 12 * S;
        Txt(Body(), 12, ImVec2(x, p.y), Alpha(P.text2, alpha), nums);
        const char* l1 = "Average", * l2 = "1% low";
        const float w2 = TextSize(Body(), 11, l2).x, w1 = TextSize(Body(), 11, l1).x;
        const float ly = p.y + TextSize(Body(), 12, "A").y * 0.5f;
        float lx = right - w2;
        Txt(Body(), 11, ImVec2(lx, ly - TextSize(Body(), 11, "A").y * 0.5f), Alpha(P.text3, alpha), l2);
        DL()->AddLine(ImVec2(lx - 22 * S, ly), ImVec2(lx - 6 * S, ly), Alpha(P.accent, 0.5f * alpha), 1.5f * S);
        lx -= 22 * S + 14 * S + w1;
        Txt(Body(), 11, ImVec2(lx, ly - TextSize(Body(), 11, "A").y * 0.5f), Alpha(P.text3, alpha), l1);
        DL()->AddLine(ImVec2(lx - 22 * S, ly), ImVec2(lx - 6 * S, ly), Alpha(P.accent, alpha), 2.f * S);
    }

    // grid with values
    for (int k = 0; k <= 2; ++k) {
        const double v = lo + (hi - lo) * k / 2.0;
        const float yy = Y(v);
        DL()->AddLine(ImVec2(left, yy), ImVec2(right, yy), Alpha(P.line_soft, alpha), 1.f);
        char b[16]; snprintf(b, sizeof(b), "%.0f", v);
        const ImVec2 ts = TextSize(Body(), 10.5f, b);
        Txt(Body(), 10.5f, ImVec2(left - 8 * S - ts.x, yy - ts.y * 0.5f), Alpha(P.text3, alpha), b);
    }
    if (hov) DL()->AddLine(ImVec2(X(sel), top), ImVec2(X(sel), top + ch), Alpha(P.line, alpha), 1.f);
    // the band between the 1% low and the average, then both lines
    for (int i = 0; i + 1 < n; ++i) {
        const ImVec2 q[4] = { ImVec2(X(i), Y(ss[i]->fps_avg)), ImVec2(X(i + 1), Y(ss[i + 1]->fps_avg)),
                              ImVec2(X(i + 1), Y(ss[i + 1]->fps_low)), ImVec2(X(i), Y(ss[i]->fps_low)) };
        DL()->AddConvexPolyFilled(q, 4, Alpha(P.accent, 0.09f * alpha));
    }
    std::vector<ImVec2> pa(n), pl(n);
    for (int i = 0; i < n; ++i) { pa[i] = ImVec2(X(i), Y(ss[i]->fps_avg)); pl[i] = ImVec2(X(i), Y(ss[i]->fps_low)); }
    DL()->AddPolyline(pl.data(), n, Alpha(P.accent, 0.5f * alpha), 0, 1.5f * S);
    DL()->AddPolyline(pa.data(), n, Alpha(P.accent, alpha), 0, 2.f * S);
    for (int i = 0; i < n; ++i) {   // average points in the preset's color
        const float r = (i == sel ? 4.5f : 3.f) * S;
        DL()->AddCircleFilled(pa[i], r + 1.5f * S, Alpha(P.surf, alpha), 16);
        DL()->AddCircleFilled(pa[i], r, Alpha(PresetDot(ss[i]->mode), alpha), 16);
        DL()->AddCircleFilled(pl[i], (i == sel ? 3.f : 2.f) * S, Alpha(P.accent, 0.6f * alpha), 12);
    }

    // each preset's typical 1% low, best first
    std::map<std::string, std::pair<double, int>> by;   // mode -> sum of lows, sessions
    for (auto* s : ss) { auto& e = by[s->mode]; e.first += s->fps_low; ++e.second; }
    float x = p.x;
    const float yy = top + ch + 18 * S;
    if (by.size() < 2) {
        const std::string only = ss[0]->mode.empty() ? std::string("one preset") : PresetName(ss[0]->mode);
        TxtClip(Body(), 11.5f, ImVec2(x, yy), Alpha(P.text3, alpha),
            "Every session here ran on " + only + ". Play some on another preset (or use Find my best preset in the game's settings) to compare.",
            right - x);
        return;
    }
    std::vector<std::pair<std::string, std::pair<double, int>>> rows(by.begin(), by.end());
    std::sort(rows.begin(), rows.end(), [](auto& a, auto& b) { return a.second.first / a.second.second > b.second.first / b.second.second; });
    Txt(Body(), 11.5f, ImVec2(x, yy), Alpha(P.text3, alpha), "Typical 1% low:");
    x += TextSize(Body(), 11.5f, "Typical 1% low:").x + 14 * S;
    for (auto& r : rows) {
        char b[96];
        snprintf(b, sizeof(b), "%s %.0f (%d)", (r.first.empty() ? std::string("-") : PresetName(r.first)).c_str(),
            r.second.first / r.second.second, r.second.second);
        const float bw = TextSize(Body(), 11.5f, b).x;
        if (x + 12 * S + bw > right) break;
        DL()->AddCircleFilled(ImVec2(x + 3.5f * S, yy + TextSize(Body(), 11.5f, "A").y * 0.5f), 3.5f * S, Alpha(PresetDot(r.first), alpha));
        Txt(Body(), 11.5f, ImVec2(x + 12 * S, yy), Alpha(P.text2, alpha), b);
        x += 12 * S + bw + 18 * S;
    }
}

void PageHistory(ImVec2 o, float W)
{
    PageHeader(o, "History", "Your last 50 games. Click one to see what was changed.");
    float y = o.y + 62 * S * D();
    int total_sec = 0;
    struct GameStat { std::string name; int secs = 0, sessions = 0; std::string last_mode; std::vector<const UiSession*> fps; };
    std::map<std::string, GameStat> per_game;
    for (auto& s : g_hist) {   // oldest first
        total_sec += s.duration_sec;
        GameStat& g = per_game[GameName(s.game)];
        g.name = GameName(s.game); g.secs += s.duration_sec; ++g.sessions;
        if (!s.mode.empty()) g.last_mode = s.mode;
        if (s.fps_avg > 0 && s.fps_low > 0) g.fps.push_back(&s);
    }
    std::vector<GameStat> stats;
    for (auto& kv : per_game) stats.push_back(kv.second);
    std::sort(stats.begin(), stats.end(), [](const GameStat& a, const GameStat& b) { return a.secs > b.secs; });

    const float tw = (W - 24 * S) / 3.f, th = 78 * S * D();
    auto tile = [&](int i, const char* name, const std::string& val, bool mono) {
        ImVec2 a(o.x + i * (tw + 12 * S), y), b(a.x + tw, y + th);
        Card(a, b);
        Txt(Body(), 11, a + ImVec2(16 * S, 13 * S), P.text3, name);
        if (mono) Txt(Semi(), 20.f, a + ImVec2(16 * S, 33 * S), P.text, val.c_str());
        else TxtClip(Semi(), 17.f, a + ImVec2(16 * S, 35 * S), P.text, val, tw - 32 * S);
    };
    tile(0, "Sessions, all time", std::to_string(std::max<int>(g_life.sessions, (int)g_hist.size())), true);
    tile(1, "Time optimized, all time", Duration((int)std::max<double>(g_life.seconds, total_sec)), true);
    tile(2, "Most played", stats.empty() ? std::string("None yet") : stats[0].name, false);
    y += th + 14 * S;

    // ---- by game (click one for its FPS trend) ----
    if (!stats.empty()) {
        const int n = std::min<int>((int)stats.size(), 5);
        const float rh = 40 * S * D();
        const float chart_w = W - 72 * S;
        std::vector<float> gext(n), gfull(n);
        float h = 40 * S + 8 * S;
        for (int i = 0; i < n; ++i) {
            ImGui::PushID(i);
            gfull[i] = FpsTrendHeight((int)stats[i].fps.size()) + 16 * S;
            gext[i] = Ease(ImGui::GetID("##gexp"), g_hist_game_open.count(stats[i].name) ? gfull[i] : 0.f, 16.f);
            ImGui::PopID();
            h += rh + gext[i];
        }
        const ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        Label(a + ImVec2(18 * S, 14 * S), "BY GAME");
        {
            const char* hint = "Click a game for its FPS over time";
            const ImVec2 hs = TextSize(Body(), 11, hint);
            Txt(Body(), 11, ImVec2(b.x - 18 * S - hs.x, a.y + 14 * S), P.text3, hint);
        }
        float ry = a.y + 38 * S;
        const float name_w = W * 0.26f, bar_x = a.x + 18 * S + name_w, bar_w = W * 0.34f;
        for (int i = 0; i < n; ++i) {
            const GameStat& g = stats[i];
            const float cy = ry + rh * 0.5f;
            const bool open = g_hist_game_open.count(g.name) > 0;
            {
                ImGui::PushID(i);
                bool hov;
                const ImVec2 ra(a.x + 6 * S, ry + 2 * S), rb(b.x - 6 * S, ry + rh - 2 * S);
                if (Hit("##grow", ra, rb - ra, &hov)) { if (open) g_hist_game_open.erase(g.name); else g_hist_game_open.insert(g.name); }
                const float ht = HoverT("##gh", hov);
                ImGui::PopID();
                if (ht > 0.01f) DL()->AddRectFilled(ra, rb, Alpha(P.surf2, 0.6f * ht), Rad(9));
                DrawIcon(open ? I_ChevronUp : I_ChevronDown, ImVec2(b.x - 24 * S, cy), 12, LerpCol(P.text3, P.text2, ht));
            }
            TxtClip(Semi(), 12.5f, ImVec2(a.x + 18 * S, cy - TextSize(Semi(), 12.5f, "A").y * 0.5f), P.text, g.name, name_w - 12 * S);
            const float f = (float)g.secs / std::max(1, stats[0].secs);
            ImGui::PushID(i);
            const float fe = Ease(ImGui::GetID("##bar"), f, 8.f);
            ImGui::PopID();
            DL()->AddRectFilled(ImVec2(bar_x, cy - 3 * S), ImVec2(bar_x + bar_w, cy + 3 * S), P.track_off, 3 * S);
            DL()->AddRectFilled(ImVec2(bar_x, cy - 3 * S), ImVec2(bar_x + bar_w * fe, cy + 3 * S), P.accent, 3 * S);
            std::string right = Duration(g.secs) + "  -  " + std::to_string(g.sessions) + (g.sessions == 1 ? " session" : " sessions");
            if (!g.last_mode.empty()) right += "  -  " + PresetName(g.last_mode);
            ImVec2 rs = TextSize(Body(), 11, right.c_str());
            TxtClip(Body(), 11, ImVec2(std::max(b.x - 44 * S - rs.x, bar_x + bar_w + 16 * S), cy - rs.y * 0.5f), P.text3, right,
                b.x - 44 * S - (bar_x + bar_w + 16 * S));
            if (gext[i] > 0.5f) {
                ImGui::PushID(i);
                DL()->PushClipRect(ImVec2(a.x, ry + rh), ImVec2(b.x, ry + rh + gext[i]), true);
                DL()->AddRectFilled(ImVec2(a.x + 10 * S, ry + rh - 2 * S), ImVec2(b.x - 10 * S, ry + rh + gfull[i] - 6 * S), Alpha(P.bg, 0.45f), Rad(10));
                FpsTrend(g.fps, ImVec2(a.x + 28 * S, ry + rh + 10 * S), chart_w, std::clamp(gext[i] / std::max(gfull[i], 1.f), 0.f, 1.f));
                DL()->PopClipRect();
                ImGui::PopID();
            }
            ry += rh + gext[i];
        }
        y = b.y + 14 * S;
    }

    // ---- sessions ----
    if (g_hist.empty()) {
        ImVec2 a(o.x, y), b(o.x + W, y + 90 * S);
        Card(a, b);
        Txt(Body(), 12.5f, a + ImVec2(18 * S, 22 * S), P.text2, "Sessions show up here after a game closes.");
        y = b.y;
    }
    else {
        const float rh = 42 * S * D();
        const float detail_w = W - 58 * S;   // panel inset + padding on both sides
        // heights first (rows ease open)
        std::vector<float> ext(g_hist.size()), full(g_hist.size());
        float h = 36 * S + 4 * S;
        for (int i = 0; i < (int)g_hist.size(); ++i) {
            ImGui::PushID(i);
            full[i] = SessionDetail(g_hist[i], ImVec2(), detail_w, false);
            ext[i] = Ease(ImGui::GetID("##exp"), g_hist_open.count(i) ? full[i] : 0.f, 16.f);
            ImGui::PopID();
            h += rh + ext[i];
        }
        ImVec2 a(o.x, y), b(o.x + W, y + h);
        Card(a, b);
        const float c1 = a.x + 18 * S, c2 = a.x + W * 0.36f, cf = a.x + W * 0.47f, c3 = a.x + W * 0.58f, c4 = a.x + W * 0.72f;
        Txt(Body(), 11, ImVec2(c1, a.y + 12 * S), P.text3, "Game");
        Txt(Body(), 11, ImVec2(c2, a.y + 12 * S), P.text3, "Duration");
        Txt(Body(), 11, ImVec2(cf, a.y + 12 * S), P.text3, "Avg FPS");
        Txt(Body(), 11, ImVec2(c3, a.y + 12 * S), P.text3, "Preset");
        Txt(Body(), 11, ImVec2(c4, a.y + 12 * S), P.text3, "When");
        float ry = a.y + 36 * S;
        for (int i = (int)g_hist.size() - 1; i >= 0; --i) {
            const UiSession& s = g_hist[i];
            ImGui::PushID(i);
            DL()->AddLine(ImVec2(a.x + 16 * S, ry), ImVec2(b.x - 16 * S, ry), P.line_soft, 1.f);
            bool hov;
            const ImVec2 ra(a.x + 6 * S, ry + 2 * S), rb(b.x - 6 * S, ry + rh - 2 * S);
            if (Hit("##row", ra, rb - ra, &hov)) { if (g_hist_open.count(i)) g_hist_open.erase(i); else g_hist_open.insert(i); }
            const float ht = HoverT("##h", hov);
            if (ht > 0.01f) DL()->AddRectFilled(ra, rb, Alpha(P.surf2, 0.6f * ht), Rad(9));
            const bool open = g_hist_open.count(i) > 0;
            float ty = ry + (rh - TextSize(Body(), 12.5f, "A").y) * 0.5f;
            DrawIcon(open ? I_ChevronUp : I_ChevronDown, ImVec2(b.x - 24 * S, ry + rh * 0.5f), 12, LerpCol(P.text3, P.text2, ht));
            TxtClip(Semi(), 12.5f, ImVec2(c1, ty), P.text, GameName(s.game), c2 - c1 - 12 * S);
            Txt(Body(), 12, ImVec2(c2, ty + 1 * S), P.text2, Duration(s.duration_sec).c_str());
            {
                char fb[16] = "-";
                if (s.fps_avg > 0) snprintf(fb, sizeof(fb), "%.0f", s.fps_avg);
                Txt(Body(), 12, ImVec2(cf, ty + 1 * S), s.fps_avg > 0 ? P.text2 : P.text3, fb);
            }
            TxtClip(Body(), 12, ImVec2(c3, ty), P.text2, s.mode.empty() ? std::string("-") : PresetName(s.mode), c4 - c3 - 10 * S);
            if (s.verify_issues > 0) DL()->AddCircleFilled(ImVec2(c3 - 10 * S, ry + rh * 0.5f), 3 * S, P.warn);
            TxtClip(Body(), 12, ImVec2(c4, ty), P.text3, s.timestamp, b.x - c4 - 40 * S);
            if (ext[i] > 0.5f) {
                DL()->PushClipRect(ImVec2(a.x, ry + rh), ImVec2(b.x, ry + rh + ext[i]), true);
                DL()->AddRectFilled(ImVec2(a.x + 10 * S, ry + rh - 2 * S), ImVec2(b.x - 10 * S, ry + rh + full[i] - 6 * S), Alpha(P.bg, 0.45f), Rad(10));
                SessionDetail(s, ImVec2(a.x + 28 * S, ry + rh + 4 * S), detail_w, true, std::clamp(ext[i] / std::max(full[i], 1.f), 0.f, 1.f));
                DL()->PopClipRect();
            }
            ImGui::PopID();
            ry += rh + ext[i];
        }
        y = b.y;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 8 * S));
}
