// seasons.cpp: Seasons: which one is on (CurrentSeason, Accent) and their drawing: Halloween (embers, bats,
// cobwebs, ghost, bat bursts) and Christmas (string lights, snow, sleigh, snow bursts).
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// SEASONS  (holiday looks: by the date, or picked in Settings > Appearance)
// ============================================================
// The date the window goes by. The Dev build can pretend another (`dev date`): 0 = today.
int g_dev_year = 0, g_dev_month = 0, g_dev_day = 0;
void UiLocalTime(SYSTEMTIME& t)
{
    GetLocalTime(&t);
    if (g_dev_month) { t.wMonth = (WORD)g_dev_month; t.wDay = (WORD)g_dev_day; if (g_dev_year) t.wYear = (WORD)g_dev_year; }
}

Season g_season_secret = SEASON_NONE;   // clicks on the ring (13 Halloween, 25 Christmas) or `dev season`: for this session
bool g_season_block = false;             // `dev season off`: no season this session

// Which season a date falls in: Halloween Oct 24 - Nov 1, Christmas Dec 1 - Jan 1 (it sees the new year in).
static Season SeasonOn(const SYSTEMTIME& t)
{
    if ((t.wMonth == 10 && t.wDay >= 24) || (t.wMonth == 11 && t.wDay == 1)) return SEASON_HALLOWEEN;
    if (t.wMonth == 12 || (t.wMonth == 1 && t.wDay == 1)) return SEASON_CHRISTMAS;
    return SEASON_NONE;
}

// ui.seasons off means no season at all; with it on, ui.season_force keeps a season on
// any time of year (offered once it has been, see SeasonHappened). The click secrets and
// `dev season` win over both.
Season CurrentSeason()
{
    if (g_season_secret != SEASON_NONE) return g_season_secret;
    if (g_season_block || !g_set.seasons) return SEASON_NONE;
    if (g_set.season_force == "halloween") return SEASON_HALLOWEEN;
    if (g_set.season_force == "christmas") return SEASON_CHRISTMAS;
    static double checked = -1;
    static int checked_dev = -1;   // re-read at once when `dev date` changes
    static Season by_date = SEASON_NONE;
    if (checked < 0 || Now() - checked > 60 || checked_dev != g_dev_month * 100 + g_dev_day) {   // not every frame
        checked = Now();
        checked_dev = g_dev_month * 100 + g_dev_day;
        SYSTEMTIME t; UiLocalTime(t);
        by_date = SeasonOn(t);
    }
    return by_date;
}
bool Halloween() { return CurrentSeason() == SEASON_HALLOWEEN; }
bool Christmas() { return CurrentSeason() == SEASON_CHRISTMAS; }
const char* SeasonName(Season se) { return se == SEASON_HALLOWEEN ? "Halloween" : se == SEASON_CHRISTMAS ? "Christmas" : "none"; }

// A season can be put back on once its first run is over (Halloween 2026 ends Nov 1,
// Christmas 2026 on Jan 1 2027), so it's a surprise the first time and a keepsake after.
bool SeasonHappened(Season se)
{
    SYSTEMTIME t; UiLocalTime(t);
    const int d = t.wYear * 10000 + t.wMonth * 100 + t.wDay;
    return (se == SEASON_HALLOWEEN && d >= 20261102) || (se == SEASON_CHRISTMAS && d >= 20270102);
}
bool SeasonByDate(Season se)
{
    SYSTEMTIME t; UiLocalTime(t);
    return se != SEASON_NONE && SeasonOn(t) == se;
}

// The accent everything draws with: the season's while one is on, otherwise the user's
// own, which stays saved and comes back untouched afterwards.
ImVec4 Accent()
{
    const Season se = CurrentSeason();
    return se == SEASON_HALLOWEEN ? HW_ORANGE : se == SEASON_CHRISTMAS ? XM_RED : g_set.accent;
}

// ============================================================
// SEASONS: DRAWING  (Halloween)
// ============================================================
// The ambient bits run on their own clock, which only moves while the window has focus
// and animations are on; otherwise everything holds still. They ask for ~30 fps
// (g_amb_until), not the full refresh rate: drifting embers don't need more.

static float  g_amb_t = 0;                // seasonal ambient clock, seconds
bool   g_dev_season_pose = false;  // preview: a bat and the ghost mid-flight, for screenshots
static double g_burst_at = -1;            // bats bursting out of a point (welcome screen, ring secret)
static ImVec2 g_burst_c;

static float Hash01(uint32_t n)
{
    n = (n << 13) ^ n;
    n = n * (n * n * 15731u + 789221u) + 1376312589u;
    return (float)(n & 0x7fffffffu) / 2147483647.f;
}
static bool LightBase() { return Lum(g_set.bg) > 0.5f; }
static ImU32 BatCol(float a)
{
    const ImVec4 c = LightBase() ? Mix(g_set.bg, ImVec4(0.16f, 0.11f, 0.24f, 1), 0.85f) : Mix(g_set.bg, HW_PURPLE, 0.58f);
    return Alpha(U32(c), a);
}

// A tiny radial gradient (full color in the middle, clear at r): cheap enough for dozens of embers.
static void SoftDot(ImDrawList* dl, ImVec2 c, float r, ImU32 col)
{
    const int n = 12;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(n * 3, n + 1);
    const unsigned base = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv, col);
    const ImU32 clear = col & ~IM_COL32_A_MASK;
    for (int i = 0; i < n; ++i) {
        const float a = IM_PI * 2.f * i / n;
        dl->PrimWriteVtx(c + ImVec2(std::cos(a), std::sin(a)) * r, uv, clear);
    }
    for (int i = 0; i < n; ++i) {
        dl->PrimWriteIdx((ImDrawIdx)base); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + i)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (i + 1) % n));
    }
}

// A bat seen from the front: scalloped wings that flap (flap -1 up .. 1 down), a round
// body with ears, and two ember eyes when it's big enough to see them.
static void DrawBat(ImDrawList* dl, ImVec2 c, float s, float flap, ImU32 col)
{
    static const ImVec2 wing[] = {   // the right wing, clockwise: top edge out to the tip, scallops back
        { 0.10f, -0.10f }, { 0.40f, -0.30f }, { 0.75f, -0.34f }, { 1.00f, -0.20f }, { 0.84f, 0.02f },
        { 0.71f, -0.05f }, { 0.56f, 0.11f }, { 0.43f, 0.01f }, { 0.27f, 0.14f }, { 0.10f, 0.08f },
    };
    const int n = IM_ARRAYSIZE(wing);
    ImVec2 pts[IM_ARRAYSIZE(wing)];
    const float fold = 1.f - 0.18f * std::fabs(flap);   // wings pull in a little at the ends of a beat
    for (int side = -1; side <= 1; side += 2) {
        for (int i = 0; i < n; ++i) {
            const ImVec2 w = wing[side < 0 ? n - 1 - i : i];   // mirrored and reversed: still clockwise
            pts[i] = ImVec2(c.x + side * w.x * fold * s, c.y + (w.y + flap * 0.55f * w.x) * s);
        }
        dl->AddConcavePolyFilled(pts, n, col);
    }
    dl->AddEllipseFilled(c + ImVec2(0, 0.03f * s), ImVec2(0.13f * s, 0.20f * s), col);
    dl->AddCircleFilled(c + ImVec2(0, -0.16f * s), 0.10f * s, col, 12);
    for (int side = -1; side <= 1; side += 2) {
        ImVec2 e0 = c + ImVec2(side * 0.03f * s, -0.22f * s), e1 = c + ImVec2(side * 0.10f * s, -0.20f * s), e2 = c + ImVec2(side * 0.08f * s, -0.34f * s);
        if (side > 0) std::swap(e1, e2);
        dl->AddTriangleFilled(e0, e1, e2, col);
    }
    if (s > 11 * S) {
        const ImU32 eye = Alpha(U32(HW_ORANGE), ImGui::ColorConvertU32ToFloat4(col).w);
        const float er = std::max(0.8f * S, 0.022f * s);
        dl->AddCircleFilled(c + ImVec2(-0.045f * s, -0.17f * s), er, eye, 6);
        dl->AddCircleFilled(c + ImVec2(0.045f * s, -0.17f * s), er, eye, 6);
    }
}

// A little ghost: a dome, a wavy hem that ripples as it drifts, two eyes and an "o".
static void DrawGhost(ImDrawList* dl, ImVec2 c, float r, float t, float a)
{
    ImVec2 pts[48]; int n = 0;
    for (int i = 0; i <= 16; ++i) {   // dome, left over the top to the right
        const float ang = IM_PI + IM_PI * i / 16.f;
        pts[n++] = c + ImVec2(std::cos(ang), std::sin(ang)) * r;
    }
    for (int i = 0; i <= 24; ++i) {   // hem, right to left
        const float u = 1.f - 2.f * i / 24.f;
        pts[n++] = c + ImVec2(u * r, 1.05f * r + std::sin(u * 3.f * IM_PI + t * 5.f) * 0.13f * r);
    }
    const ImU32 body = LightBase() ? U32(Mix(g_set.bg, HW_PURPLE, 0.30f)) : U32(Mix(g_set.text, HW_PURPLE, 0.12f));
    GlowDot(dl, c + ImVec2(0, 0.25f * r), r * 0.9f, r * 1.1f, Alpha(U32(HW_PURPLE), 0.22f * a));
    dl->AddConcavePolyFilled(pts, n, Alpha(body, a));
    const ImU32 ink = Alpha(U32(g_set.bg), a);
    dl->AddEllipseFilled(c + ImVec2(-0.33f * r, -0.08f * r), ImVec2(0.11f * r, 0.17f * r), ink);
    dl->AddEllipseFilled(c + ImVec2(0.33f * r, -0.08f * r), ImVec2(0.11f * r, 0.17f * r), ink);
    dl->AddEllipseFilled(c + ImVec2(0, 0.36f * r), ImVec2(0.09f * r, 0.12f * r), ink);
}

// A cobweb in a corner: threads fanning out from it, joined by sagging strands.
// sx / sy say which way is into the window from the corner (+1 right / down, -1 left / up).
static void DrawWeb(ImDrawList* dl, ImVec2 k, float sx, float sy, float R, ImU32 col)
{
    static const float ang[] = { 0.05f, 0.40f, 0.78f, 1.15f, 1.50f };   // radians off the horizontal edge
    static const float len[] = { 1.00f, 0.86f, 0.95f, 0.84f, 1.00f };
    const int n = IM_ARRAYSIZE(ang);
    auto at = [&](int i, float f) { return k + ImVec2(sx * std::cos(ang[i]), sy * std::sin(ang[i])) * (R * len[i] * f); };
    for (int i = 0; i < n; ++i) dl->AddLine(k, at(i, 1.f), col, 1.f);
    for (float f : { 0.3f, 0.56f, 0.82f })
        for (int i = 0; i + 1 < n; ++i) {
            const ImVec2 p0 = at(i, f), p1 = at(i + 1, f), mid = (p0 + p1) * 0.5f;
            dl->AddBezierQuadratic(p0, mid + (k - mid) * 0.16f, p1, col, 1.f, 8);
        }
}

// A spider hanging on its thread from `top`, `len` below it.
static void DrawSpider(ImDrawList* dl, ImVec2 top, float len, float s, ImU32 thread, ImU32 col)
{
    const ImVec2 b = top + ImVec2(0, len);
    dl->AddLine(top, b, thread, 1.f);
    const float y0 = b.y + 1.6f * s;
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < 4; ++i) {
            const ImVec2 hip(b.x, y0 + (i - 1.5f) * 0.5f * s);
            const ImVec2 knee(b.x + side * (1.8f + 0.2f * i) * s, y0 + (i - 2.f) * 0.9f * s - 0.6f * s);
            const ImVec2 foot(b.x + side * (2.4f + 0.3f * i) * s, y0 + (i - 1.5f) * 1.3f * s + 0.8f * s);
            dl->AddLine(hip, knee, col, 1.f);
            dl->AddLine(knee, foot, col, 1.f);
        }
    dl->AddCircleFilled(b + ImVec2(0, 0.9f * s), 0.9f * s, col, 10);
    dl->AddCircleFilled(b + ImVec2(0, 2.6f * s), 1.5f * s, col, 12);
}

// Halloween, behind the pages: small cobwebs in two corners, a spider bobbing on its
// thread, embers rising from the bottom, and now and then a bat. The webs and the spider
// stay inside the page padding (30 px at the sides, 20+ at the top), so no header button,
// most of which have no fill, ever sits on them.
static void HalloweenAmbient(ImDrawList* dl, float t, float x0, float y0, float x1, float y1)
{
    const ImU32 orange = U32(HW_ORANGE), purple = U32(HW_PURPLE);
    const ImU32 web = U32(Mix(g_set.bg, g_set.text, LightBase() ? 0.22f : 0.13f));
    DrawWeb(dl, ImVec2(x1, y0), -1, 1, 34 * S, web);
    DrawWeb(dl, ImVec2(x0, y1), 1, -1, 34 * S, web);
    // between the header buttons (which end 30 px from the edge) and the scrollbar
    DrawSpider(dl, ImVec2(x1 - 19 * S, y0), (38 + 7 * std::sin(t * 0.55f)) * S, 2.3f * S, web, BatCol(1.f));

    // embers drifting up from the bottom
    const float span = y1 - y0;
    for (int i = 0; i < 22; ++i) {
        const uint32_t h = (uint32_t)i * 97u + 11u;
        const float speed = (14 + 16 * Hash01(h)) * S;
        const float rise = (0.35f + 0.45f * Hash01(h + 1)) * span;
        const float life = rise / speed, period = life + 1.5f + 3.f * Hash01(h + 2);
        const float local = std::fmod(t + Hash01(h + 3) * period, period);
        if (local > life) continue;
        const float p = local / life;
        const float x = x0 + 12 * S + Hash01(h + 4) * (x1 - x0 - 24 * S) + std::sin(t * (0.5f + 0.6f * Hash01(h + 5)) + i) * (6 + 10 * p) * S;
        const float y = y1 - 6 * S - local * speed;
        const float flick = 0.7f + 0.3f * std::sin(t * (5.f + 4.f * Hash01(h + 6)) + i * 1.7f);
        const float a = std::sin(p * IM_PI) * (0.35f + 0.4f * Hash01(h + 7)) * flick;
        const ImU32 col = i % 4 == 3 ? purple : orange;
        const float r = (1.0f + 1.2f * Hash01(h + 8)) * S * (1.f - 0.4f * p);
        if (g_set.glow > 0) SoftDot(dl, ImVec2(x, y), r * 4.5f, GlowCol(Alpha(col, a * 0.35f), g_set.glow_strength));
        dl->AddCircleFilled(ImVec2(x, y), r, Alpha(col, a), 8);
    }

    // now and then a bat crosses the page, sometimes with a smaller one behind it
    const float period = 13.f, dur = 5.f;
    const int k = (int)std::floor(t / period);
    const uint32_t hk = (uint32_t)k * 31u;
    const float local = g_dev_season_pose ? dur * 0.42f : t - k * period;
    if ((Hash01(hk + 5) < 0.7f || g_dev_season_pose) && local < dur) {
        const float p = local / dur;
        const float dir = Hash01(hk + 9) < 0.5f ? 1.f : -1.f;
        const float s = (15 + 7 * Hash01(hk + 17)) * S;
        // from fully hidden past one edge of the page to fully past the other (the pair
        // needs room for the follower too)
        const float out = s * 1.2f + 60 * S;
        const float xa = dir > 0 ? x0 - out : x1 + out, xb = dir > 0 ? x1 + out : x0 - out;
        const float base = y0 + (0.18f + 0.45f * Hash01(hk + 13)) * span;
        const ImVec2 c(xa + (xb - xa) * p, base - p * 50 * S + std::sin(p * 9.f) * 14 * S);
        DrawBat(dl, c, s, g_dev_season_pose ? -0.25f : std::sin(t * 16.f), BatCol(0.9f));
        if (Hash01(hk + 21) < 0.4f)
            DrawBat(dl, c - ImVec2(dir * 46 * S, -18 * S + std::sin(p * 7.f) * 8 * S), s * 0.7f, std::sin(t * 18.f + 1.f), BatCol(0.75f));
    }
}

// ============================================================
// SEASONS: DRAWING  (Christmas)
// ============================================================
static ImU32 SnowCol(float a)
{
    const ImVec4 c = LightBase() ? Mix(g_set.bg, ImVec4(0.50f, 0.64f, 0.82f, 1), 0.75f) : ImVec4(0.94f, 0.96f, 1.f, 1);
    return Alpha(U32(c), a);
}
static ImU32 InkCol(float a) { return Alpha(U32(Mix(g_set.bg, g_set.text, LightBase() ? 0.55f : 0.40f)), a); }

// A snowflake: three bars through the middle with a little fork near each end.
static void DrawFlake(ImDrawList* dl, ImVec2 c, float r, float rot, ImU32 col)
{
    for (int i = 0; i < 6; ++i) {
        const float a = rot + IM_PI / 3.f * i;
        const ImVec2 d(std::cos(a), std::sin(a));
        const ImVec2 tip = c + d * r, fork = c + d * (r * 0.6f);
        dl->AddLine(c, tip, col, 1.f);
        for (int s = -1; s <= 1; s += 2) {
            const float b = a + s * 0.7f;
            dl->AddLine(fork, fork + ImVec2(std::cos(b), std::sin(b)) * (r * 0.35f), col, 1.f);
        }
    }
}

// Santa's sleigh in silhouette, pulled right by two reindeer (the lead one with a red
// nose), legs galloping on the clock `t`. `s` is the size of the sleigh.
static void DrawSleigh(ImDrawList* dl, ImVec2 c, float s, float t, float a)
{
    const ImU32 ink = InkCol(a);
    auto P2 = [&](float x, float y) { return c + ImVec2(x * s, y * s); };
    // sleigh: a high back, a seat, a curled-up runner underneath, and Santa with his sack
    const ImVec2 body[] = { P2(-1.05f, -0.50f), P2(-0.80f, -0.52f), P2(-0.70f, -0.10f), P2(0.45f, -0.10f), P2(0.72f, 0.30f), P2(-0.95f, 0.34f) };
    dl->AddConcavePolyFilled(body, IM_ARRAYSIZE(body), ink);
    dl->AddCircleFilled(P2(-0.42f, -0.36f), 0.17f * s, ink, 12);   // Santa
    dl->AddCircleFilled(P2(-0.42f, -0.62f), 0.11f * s, ink, 10);
    dl->AddCircleFilled(P2(-0.86f, -0.66f), 0.24f * s, ink, 12);   // the sack
    dl->AddBezierCubic(P2(-1.15f, 0.58f), P2(0.30f, 0.66f), P2(1.05f, 0.62f), P2(0.95f, 0.22f), ink, std::max(1.f, 0.07f * s), 16);
    for (float x : { -0.65f, 0.30f }) dl->AddLine(P2(x, 0.32f), P2(x, 0.58f), ink, std::max(1.f, 0.06f * s));
    // two reindeer ahead, on one pair of reins
    ImVec2 chest[2];
    for (int k = 0; k < 2; ++k) {
        const ImVec2 b = P2(1.75f + 1.25f * k, -0.25f + 0.10f * std::sin(t * 9.f + k));
        auto R = [&](float x, float y) { return b + ImVec2(x * s, y * s); };
        dl->AddEllipseFilled(b, ImVec2(0.42f * s, 0.17f * s), ink);
        dl->AddLine(R(0.30f, -0.05f), R(0.48f, -0.38f), ink, std::max(1.f, 0.10f * s));   // neck
        dl->AddEllipseFilled(R(0.56f, -0.42f), ImVec2(0.14f * s, 0.09f * s), ink);   // head
        for (float x : { 0.46f, 0.58f }) {   // antlers
            dl->AddLine(R(x, -0.48f), R(x - 0.10f, -0.72f), ink, 1.f);
            dl->AddLine(R(x - 0.06f, -0.62f), R(x + 0.04f, -0.70f), ink, 1.f);
        }
        const float g = std::sin(t * 14.f + k * 1.3f);   // gallop
        for (int l = 0; l < 4; ++l) {
            const float x = (l < 2 ? -0.28f : 0.22f) + (l % 2) * 0.08f;
            const float swing = (l < 2 ? 1.f : -1.f) * g * 0.18f;
            dl->AddLine(R(x, 0.10f), R(x + swing, 0.46f), ink, std::max(1.f, 0.06f * s));
        }
        if (k == 1) dl->AddCircleFilled(R(0.70f, -0.42f), std::max(1.2f * S, 0.06f * s), Alpha(U32(XM_RED), a), 8);   // the red nose
        chest[k] = R(0.30f, -0.05f);
    }
    dl->AddLine(P2(0.62f, -0.05f), chest[0], ink, 1.f);
    dl->AddLine(chest[0], chest[1], ink, 1.f);
}

// Christmas, behind the pages: string lights along the top of the page, snow falling,
// and a soft drift along the bottom. The lights hang inside the top padding.
static void ChristmasAmbient(ImDrawList* dl, float t, float x0, float y0, float x1, float y1)
{
    // the lights: a wire sagging between hooks, three bulbs per span, each twinkling on its own
    static const ImVec4 bulbs[] = { XM_RED, XM_GOLD, XM_GREEN, XM_BLUE };
    const ImU32 wire = U32(Mix(g_set.bg, g_set.text, LightBase() ? 0.30f : 0.18f));
    const float span = 116 * S, sag = 7 * S, top = y0 + 1 * S;
    const int spans = (int)std::ceil((x1 - x0) / span);
    for (int i = 0; i < spans; ++i) {
        const ImVec2 A(x0 + i * span, top), B(A.x + span, top), C((A.x + B.x) * 0.5f, top + sag * 2.f);
        dl->AddBezierQuadratic(A, C, B, wire, 1.f, 14);
        for (int k = 1; k <= 3; ++k) {
            const float u = k / 4.f, v = 1.f - u;
            const ImVec2 at = A * (v * v) + C * (2.f * v * u) + B * (u * u);
            const int idx = i * 3 + k;
            const ImU32 col = U32(bulbs[idx % IM_ARRAYSIZE(bulbs)]);
            const float tw = 0.55f + 0.45f * std::sin(t * (1.1f + 1.2f * Hash01(idx * 13u)) + idx * 2.3f);
            const ImVec2 bc = at + ImVec2(0, 4.2f * S);
            dl->AddRectFilled(at + ImVec2(-1.3f * S, 0), at + ImVec2(1.3f * S, 1.8f * S), wire);
            if (g_set.glow > 0) SoftDot(dl, bc, 9 * S, GlowCol(Alpha(col, 0.35f * tw), g_set.glow_strength));
            dl->AddEllipseFilled(bc, ImVec2(2.3f * S, 3.2f * S), Alpha(col, 0.45f + 0.55f * tw));
        }
    }

    // snow: bigger flakes fall faster, so it reads as depth
    const float H = y1 - y0;
    for (int i = 0; i < 46; ++i) {
        const uint32_t h = (uint32_t)i * 131u + 7u;
        const float depth = Hash01(h);
        const float speed = (12 + 22 * depth) * S;
        const float y = y0 - 8 * S + std::fmod(t * speed + Hash01(h + 1) * (H + 16 * S), H + 16 * S);
        const float x = x0 + Hash01(h + 2) * (x1 - x0) + std::sin(t * (0.4f + 0.5f * Hash01(h + 3)) + i) * (8 + 10 * depth) * S;
        const float r = (0.9f + 1.5f * depth) * S;
        const float a = 0.30f + 0.45f * depth;
        if (r > 2.f * S) DrawFlake(dl, ImVec2(x, y), r * 1.6f, t * 0.3f + i, SnowCol(a * 0.8f));
        else dl->AddCircleFilled(ImVec2(x, y), r, SnowCol(a), 8);
    }

    // a low drift of snow along the bottom edge
    ImVec2 pts[66]; int n = 0;
    for (int i = 0; i <= 63; ++i) {
        const float x = x0 + (x1 - x0) * i / 63.f;
        pts[n++] = ImVec2(x, y1 - (5.f + 2.5f * std::sin(x / S * 0.021f) + 1.5f * std::sin(x / S * 0.053f + 1.f)) * S);
    }
    pts[n++] = ImVec2(x1, y1);
    pts[n++] = ImVec2(x0, y1);
    dl->AddConcavePolyFilled(pts, n, SnowCol(LightBase() ? 0.35f : 0.10f));
}

// Behind the pages (root draw list, right after the background), clipped to the page
// area so nothing crosses the sidebar or the title bar.
void DrawSeasonAmbient(float W, float H)
{
    const Season se = CurrentSeason();
    if (se == SEASON_NONE) return;
    const bool moving = g_active && Anim() && !g_dev_season_pose;
    if (moving) { g_amb_t += Dt(); g_amb_until = Now() + 0.25; }
    if (g_dev_season_pose) g_amb_t = 37.f;
    ImDrawList* dl = DL();
    const float x0 = RailWidth(), y0 = TITLE_H * S, x1 = W, y1 = H;
    dl->PushClipRect(ImVec2(x0, y0), ImVec2(x1, y1), true);
    if (se == SEASON_HALLOWEEN) HalloweenAmbient(dl, g_amb_t, x0, y0, x1, y1);
    else ChristmasAmbient(dl, g_amb_t, x0, y0, x1, y1);
    dl->PopClipRect();
}

// When nothing is running, something crosses behind the top of the ring now and then:
// a ghost at Halloween, Santa's sleigh (with a trail of gold sparkles) at Christmas.
void OverviewSeason(ImVec2 c)
{
    const Season se = CurrentSeason();
    if (se == SEASON_NONE) return;
    const float period = 26.f, dur = se == SEASON_CHRISTMAS ? 9.f : 8.f;
    const float local = g_dev_season_pose ? dur * 0.3f : std::fmod(g_amb_t + 18.f, period);   // the first one ~8 s in
    if (local >= dur) return;
    const float p = local / dur;
    const float a = std::clamp(std::min(p, 1.f - p) * 6.f, 0.f, 1.f) * 0.75f;
    if (se == SEASON_HALLOWEEN) {
        const ImVec2 g(c.x - 150 * S + 300 * S * p, c.y - 104 * S + std::sin(p * IM_PI * 4.f) * 5 * S);
        DrawGhost(DL(), g, 15 * S, g_amb_t, a);
        return;
    }
    const ImVec2 g(c.x - 230 * S + 380 * S * p, c.y - 98 * S - p * 18 * S + std::sin(p * IM_PI * 3.f) * 4 * S);
    for (int i = 1; i <= 6; ++i) {   // sparkles left behind
        const float q = p - i * 0.022f;
        if (q < 0) break;
        const ImVec2 sp(c.x - 230 * S + 380 * S * q - 12 * S, c.y - 98 * S - q * 18 * S + std::sin(q * IM_PI * 3.f) * 4 * S + 5 * S + std::sin(i * 2.1f) * 3 * S);
        const float sa = a * (1.f - i / 7.f);
        if (g_set.glow > 0) SoftDot(DL(), sp, 5 * S, GlowCol(Alpha(U32(XM_GOLD), 0.4f * sa), g_set.glow_strength));
        DL()->AddCircleFilled(sp, 1.2f * S, Alpha(U32(XM_GOLD), sa), 6);
    }
    DrawSleigh(DL(), g, 13 * S, g_amb_t, a);
}

static Season g_burst_kind = SEASON_NONE;
void StartSeasonBurst(ImVec2 c) { g_burst_at = ATime(); g_burst_c = c; g_burst_kind = CurrentSeason(); }

// Christmas: snowflakes and a few gold sparkles bursting out of a point, then drifting down.
static void DrawSnowBurst(ImDrawList* dl, float t, float dur)
{
    const int n = 18;
    for (int i = 0; i < n; ++i) {
        const uint32_t h = (uint32_t)i * 11u;
        const float ang = -IM_PI * 0.5f + ((i + 0.5f) / n - 0.5f) * IM_PI * 1.8f + (Hash01(h + 3) - 0.5f) * 0.3f;
        const float speed = (220 + 180 * Hash01(h + 5)) * S;
        const float tt = t - 0.10f * Hash01(h + 11);
        if (tt <= 0) continue;
        const float dist = speed * tt * (1.f - 0.35f * tt);
        const ImVec2 dir(std::cos(ang), std::sin(ang));
        const ImVec2 p = g_burst_c + dir * dist + ImVec2(std::sin(tt * 4.f + i) * 8 * S, 70 * S * tt * tt);
        const float a = 1.f - std::clamp((t - 0.8f) / (dur - 0.8f), 0.f, 1.f);
        const float r = (4 + 4 * Hash01(h + 13)) * S * EaseOutCubic(tt / 0.2f);
        if (i % 5 == 4) {
            if (g_set.glow > 0) SoftDot(dl, p, r * 2.f, GlowCol(Alpha(U32(XM_GOLD), 0.45f * a), g_set.glow_strength));
            dl->AddCircleFilled(p, r * 0.35f, Alpha(U32(XM_GOLD), a), 8);
        }
        else DrawFlake(dl, p, r, tt * 2.f + i, SnowCol(0.95f * a));
    }
}

// Bats (Halloween) or snow (Christmas) bursting out of a point. Drawn over everything, so
// it can outlive the welcome screen that started it.
void DrawSeasonBurst()
{
    if (g_burst_at < 0) return;
    if (g_burst_c.x < 0) g_burst_c = ImGui::GetIO().DisplaySize * 0.5f;   // "the middle of the window"
    const float t = (float)(ATime() - g_burst_at) * g_set.anim_speed;
    const float dur = 1.7f;
    if (t >= dur || !Anim()) { g_burst_at = -1; return; }
    WantFrames(0.05);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (g_burst_kind == SEASON_CHRISTMAS) { DrawSnowBurst(dl, t, dur); return; }
    // bats scattering in a fan, mostly upward, flapping hard and fading out
    const int n = 11;
    for (int i = 0; i < n; ++i) {
        const uint32_t h = (uint32_t)i * 7u;
        const float ang = -IM_PI * 0.5f + ((i + 0.5f) / n - 0.5f) * IM_PI * 1.5f + (Hash01(h + 3) - 0.5f) * 0.3f;
        const float speed = (260 + 200 * Hash01(h + 5)) * S;
        const float tt = t - 0.12f * Hash01(h + 11);
        if (tt <= 0) continue;
        const float dist = speed * tt * (1.f - 0.22f * tt);
        const ImVec2 dir(std::cos(ang), std::sin(ang)), side(-dir.y, dir.x);
        const ImVec2 p = g_burst_c + dir * dist + side * (std::sin(tt * 9.f + i) * 10 * S) + ImVec2(0, -30 * S * tt * tt);
        const float grow = EaseOutCubic(tt / 0.2f);
        const float a = 1.f - std::clamp((t - 0.9f) / (dur - 0.9f), 0.f, 1.f);
        DrawBat(dl, p, (13 + 9 * Hash01(h + 13)) * S * (0.4f + 0.6f * grow), std::sin(tt * 26.f + i), BatCol(0.95f * a));
    }
}
