// widgets.cpp: Drawing building blocks: text and shape helpers, animation (Ease / Spring / Progress), icons,
// widgets (buttons, toggles, sliders, dropdowns...), glow, tooltips, frosted glass.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// DRAW HELPERS
// ============================================================

ImDrawList* DL() { return ImGui::GetWindowDrawList(); }

ImVec2 TextSize(ImFont* f, float px, const char* s, const char* e)
{
    return f->CalcTextSizeA(px * FS(), FLT_MAX, 0.f, s, e);
}

void Txt(ImFont* f, float px, ImVec2 pos, ImU32 col, const char* s, const char* e)
{
    DL()->AddText(f, px * FS(), pos, col, s, e);
}

// Text clipped to a width with a trailing "..."
void TxtClip(ImFont* f, float px, ImVec2 pos, ImU32 col, const std::string& s, float max_w)
{
    if (TextSize(f, px, s.c_str()).x <= max_w) { Txt(f, px, pos, col, s.c_str()); return; }
    std::string t = s;
    while (!t.empty() && TextSize(f, px, (t + "...").c_str()).x > max_w) t.pop_back();
    t += "...";
    Txt(f, px, pos, col, t.c_str());
}

// Live numbers (the ring's clock, stat tiles, slider values) in the user's font with
// every digit in a slot as wide as the widest one (tabular figures), so a ticking clock
// or a changing percentage doesn't wobble sideways. Every UI font but Segoe UI has
// proportional digits. Numbers that don't change on screen use plain Txt: equal slots
// leave gaps around narrow digits ("1h 12m"). Mono is only for code-like text (the log,
// raw JSON, exe and process names, paths, hex colors, key hints).
static float DigitW(ImFont* f, float px)
{
    struct Slot { ImFont* f; float size, w; };
    static Slot cache[16];
    static int next = 0;
    const float size = px * FS();
    for (const Slot& c : cache) if (c.f == f && c.size == size) return c.w;
    float w = 0;
    for (char d = '0'; d <= '9'; ++d) w = std::max(w, f->CalcTextSizeA(size, FLT_MAX, 0.f, &d, &d + 1).x);
    cache[next] = { f, size, w };
    next = (next + 1) % IM_ARRAYSIZE(cache);
    return w;
}

// Walks s: runs of other characters as they are, each digit centered in its slot.
template <class Fn>
static float NumWalk(ImFont* f, float px, const char* s, Fn&& draw)
{
    const float dw = DigitW(f, px);
    float x = 0;
    const char* run = s;
    for (const char* q = s; ; ++q) {
        const bool end = !*q;
        if (!end && (*q < '0' || *q > '9')) continue;
        if (q > run) { draw(x, run, q); x += TextSize(f, px, run, q).x; }
        if (end) break;
        draw(x + (dw - TextSize(f, px, q, q + 1).x) * 0.5f, q, q + 1);
        x += dw;
        run = q + 1;
    }
    return x;
}
ImVec2 NumSize(ImFont* f, float px, const char* s)
{
    return ImVec2(NumWalk(f, px, s, [](float, const char*, const char*) {}), TextSize(f, px, "0").y);
}
void NumTxt(ImFont* f, float px, ImVec2 pos, ImU32 col, const char* s)
{
    NumWalk(f, px, s, [&](float x, const char* a, const char* b) { Txt(f, px, ImVec2(pos.x + x, pos.y), col, a, b); });
}
void NumCenter(ImFont* f, float px, float cx, float y, ImU32 col, const char* s)
{
    NumTxt(f, px, ImVec2(cx - NumSize(f, px, s).x * 0.5f, y), col, s);
}

void Card(ImVec2 a, ImVec2 b, ImU32 fill, ImU32 border)
{
    DL()->AddRectFilled(a, b, fill ? fill : P.surf, Rad(14));
    DL()->AddRect(a, b, border ? border : P.line_soft, Rad(14), 0, 1.0f);
}

bool Hit(const char* id, ImVec2 p, ImVec2 size, bool* hov, bool* held)
{
    ImGui::SetCursorScreenPos(p);
    bool c = ImGui::InvisibleButton(id, ImVec2(std::max(size.x, 1.f), std::max(size.y, 1.f)));
    if (hov) *hov = ImGui::IsItemHovered();
    if (held) *held = ImGui::IsItemActive();
    if (c) WantFrames(0.4);
    return c;
}

// Tooltip for the item just submitted (usually a Hit). Appears after ~1 s of resting
// the mouse on it (style.HoverDelayNormal). It isn't ImGui's tooltip window: the text
// is kept here and DrawTip draws it last, as a small card in the app's own style.
std::string g_tip_text;
float       g_tip_alpha = 0;
bool        g_dev_tip = false;   // preview harness: show one without hovering

void Tip(const char* text)
{
    const ImGuiHoveredFlags delayed = ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay;
    if (!ImGui::IsItemHovered(delayed)) return;
    ImGuiContext& g = *ImGui::GetCurrentContext();
    const float since = g.HoverItemDelayTimer - g.Style.HoverDelayNormal;
    const float a = g_set.animations ? std::clamp(since / 0.14f, 0.f, 1.f) : 1.f;
    if (a < 1.f) WantFrames(0.05);
    g_tip_text = text;
    g_tip_alpha = a;
}

// ---- ANIMATION ----
// Everything animates off one clamped, speed-scaled delta so motion is identical
// at 60 or 240 Hz, and the first frame after an idle sleep doesn't jump.

bool  Anim() { return g_set.animations; }
float Dt() { return std::min(ImGui::GetIO().DeltaTime, 1.f / 30.f) * g_set.anim_speed; }
float EaseOutCubic(float t) { t = 1.f - std::clamp(t, 0.f, 1.f); return 1.f - t * t * t; }
float EaseOutBack(float t) { t = std::clamp(t, 0.f, 1.f) - 1.f; return 1.f + 2.2f * t * t * t + 1.2f * t * t; }

// Exponential approach: `rate` is how quickly it closes the gap (higher = snappier).
// `eps` is when it counts as arrived and stops asking for frames: keep it coarse for
// values shown rounded, or a reading that changes twice a second never settles.
float Ease(ImGuiID id, float target, float rate, float eps, bool slow)
{
    float* t = ImGui::GetStateStorage()->GetFloatRef(id, target);
    if (!Anim()) { *t = target; return target; }
    const float d = target - *t;
    if (std::fabs(d) < eps) { *t = target; return target; }
    *t += d * (1.f - std::exp(-rate * Dt()));
    if (slow) WantSlowFrames(0.1);
    else WantFrames(0.05);
    return *t;
}

// Damped spring with velocity: used where a little overshoot reads as "physical"
// (toggle knobs, the nav pill). damping ~2*sqrt(stiffness) is critically damped.
float Spring(ImGuiID id, float target, float stiffness, float damping, float* vel_out)
{
    ImGuiStorage* st = ImGui::GetStateStorage();
    // Both values must exist before taking pointers: adding one can move the storage and
    // leave a pointer taken earlier dangling (before 3.2 the first spring of a new widget
    // wrote into freed memory, which could crash the app at some later, random point).
    st->GetFloatRef(id, target);
    float* v = st->GetFloatRef(id ^ 0x9E3779B9u, 0.f);
    float* x = st->GetFloatRef(id, target);
    if (!Anim()) { *x = target; *v = 0; if (vel_out) *vel_out = 0; return target; }
    float dt = Dt();
    for (int i = 0; i < 4; ++i) {   // substeps keep it stable on slow frames
        const float h = dt / 4.f;
        *v += (stiffness * (target - *x) - damping * *v) * h;
        *x += *v * h;
    }
    if (std::fabs(target - *x) < 0.0005f && std::fabs(*v) < 0.01f) { *x = target; *v = 0; }
    else WantFrames(0.05);
    if (vel_out) *vel_out = *v;
    return *x;
}

// 0..1 hover/press fade for an item id
float HoverT(const char* key, bool on, float rate)
{
    return Ease(ImGui::GetID(key), on ? 1.f : 0.f, rate);
}

// 0..1 progress of a timed animation that started at `start` (Now() seconds)
// Timed animations use ImGui's clock (seconds since the window was created).
double ATime() { return ImGui::GetTime(); }

float Progress(double start, float dur)
{
    if (!Anim()) return 1.f;
    const float t = (float)((ATime() - start) * g_set.anim_speed / dur);
    if (t < 1.f) WantFrames(0.05);
    return std::clamp(t, 0.f, 1.f);
}

ImU32 LerpCol(ImU32 a, ImU32 b, float t)
{
    ImVec4 x = ImGui::ColorConvertU32ToFloat4(a), y = ImGui::ColorConvertU32ToFloat4(b);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t,
        x.z + (y.z - x.z) * t, x.w + (y.w - x.w) * t));
}

// Post-transforms the vertices a block of drawing emitted: fade, slide and scale
// around a pivot. This is how whole pages / modals animate without every draw
// call knowing about it.
void TransformVerts(ImDrawList* dl, int v0, float alpha, ImVec2 off, float scale, ImVec2 pivot)
{
    for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
        ImDrawVert& v = dl->VtxBuffer[i];
        if (scale != 1.f) v.pos = ImVec2(pivot.x + (v.pos.x - pivot.x) * scale, pivot.y + (v.pos.y - pivot.y) * scale);
        v.pos.x += off.x; v.pos.y += off.y;
        const ImU32 a = (ImU32)(((v.col >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
        v.col = (v.col & ~IM_COL32_A_MASK) | (a << IM_COL32_A_SHIFT);
    }
}

// ============================================================
// ICONS  (Lucide-style, drawn from lines/arcs in a 24-unit box)
// ============================================================
static float DegToRad(float d) { return d * 3.14159265f / 180.f; }

bool g_dev_icon_sheet = false;   // preview: --show icons
void DrawIcon(Icon ic, ImVec2 center, float size_px, ImU32 col) { DrawIconOn(DL(), ic, center, size_px, col); }
// Each icon is a Phosphor Icons glyph (MIT; embedded, only the ones used). Fonts are hinted
// and laid on the pixel grid by the rasterizer, so they stay crisp at sidebar size, where
// shapes drawn from lines never quite did. They grow with Text size, like the labels next
// to them. The drawn shapes below are kept as the fallback if the font can't load.
static unsigned IconCode(Icon ic)
{
    switch (ic) {
    case I_Gauge: return 0xe628;       case I_Gamepad: return 0xe26e;     case I_Sliders: return 0xe434;
    case I_Radar: return 0xe1d8;       case I_History: return 0xe1a0;     case I_Output: return 0xeae8;
    case I_Settings: return 0xe272;    case I_Pause: return 0xe39e;       case I_Play: return 0xe3d0;
    case I_Revert: return 0xe038;      case I_Minus: return 0xe32a;       case I_Close: return 0xe4f6;
    case I_Shield: return 0xe40c;      case I_Search: return 0xe30c;      case I_Cpu: return 0xe610;
    case I_Memory: return 0xe9c4;      case I_Network: return 0xe4ea;     case I_Monitor: return 0xe32e;
    case I_Zap: return 0xe2de;         case I_Plug: return 0xe946;        case I_Check: return 0xe182;
    case I_ChevronDown: return 0xe136; case I_ChevronUp: return 0xe13c;   case I_Tray: return 0xe136;
    case I_Layers: return 0xe466;      case I_File: return 0xe23a;        case I_Info: return 0xe2ce;
    case I_Download: return 0xe20c;    case I_Upload: return 0xe4c0;      case I_Message: return 0xe160;
    case I_Bug: return 0xe5f4;         case I_Bulb: return 0xe2dc;        case I_Heart: return 0xe2a8;
    case I_Send: return 0xe398;        case I_Discord: return 0xe61a;     case I_Plus: return 0xe3d4;
    case I_Bell: return 0xe0d0;
    case I_Trash: return 0xe4a6;       case I_Folder: return 0xe24a;      case I_Box: return 0xe1da;
    case I_Lock: return 0xe308;        case I_Copy: return 0xe1ca;        case I_Pencil: return 0xe3b4;
    default: return 0;
    }
}

void DrawIconOn(ImDrawList* dl, Icon ic, ImVec2 center, float size_px, ImU32 col)
{
    if (ImFont* f = ic == I_Discord && F_icons_fill ? F_icons_fill : F_icons) {
        if (const unsigned code = IconCode(ic)) {
            char utf8[5] = {};
            ImTextCharToUtf8(utf8, code);
            // the glyph's em box is the icon's 24-unit grid; Text size scales it a little less
            // than the text itself, so a big setting doesn't crowd the label beside it
            const float px = std::round(size_px * 0.9f * S * std::sqrt(g_set.text_scale));
            const float w = f->CalcTextSizeA(px, FLT_MAX, 0.f, utf8).x;
            dl->AddText(f, px, ImVec2(std::round(center.x - w * 0.5f), std::round(center.y - px * 0.5f)), col, utf8);
            return;
        }
    }
    // A 24-unit grid with rounded corners. The centre sits on a whole pixel and the line is a
    // touch under 2 units, so small icons (the sidebar's ~15 px) stay crisp; round line ends
    // are only drawn when the line is thick enough to show them; below that a cap is a dark
    // blob where its soft edge overlaps the line's.
    const float k = size_px * S / 24.f;
    center = ImVec2(std::floor(center.x) + 0.5f, std::floor(center.y) + 0.5f);
    const ImVec2 o(center.x - 12 * k, center.y - 12 * k);
    const float th = std::max(1.25f, 1.7f * k);
    auto P2 = [&](float x, float y) { return ImVec2(o.x + x * k, o.y + y * k); };
    auto Cap = [&](ImVec2 p) { if (th >= 2.4f) dl->AddCircleFilled(p, th * 0.5f, col, 12); };
    auto L = [&](float x1, float y1, float x2, float y2) {
        dl->AddLine(P2(x1, y1), P2(x2, y2), col, th);
        Cap(P2(x1, y1)); Cap(P2(x2, y2));
    };
    auto Arc = [&](float cx, float cy, float r, float a0, float a1) {
        const float b0 = DegToRad(a0), b1 = DegToRad(a1);
        dl->PathArcTo(P2(cx, cy), r * k, b0, b1, 0);
        dl->PathStroke(col, 0, th);
        Cap(P2(cx + std::cos(b0) * r, cy + std::sin(b0) * r));
        Cap(P2(cx + std::cos(b1) * r, cy + std::sin(b1) * r));
    };
    auto Circ = [&](float cx, float cy, float r) { dl->AddCircle(P2(cx, cy), r * k, col, 0, th); };
    auto Dot = [&](float cx, float cy, float r) { dl->AddCircleFilled(P2(cx, cy), r * k, col); };
    auto Rect = [&](float x1, float y1, float x2, float y2, float r) { dl->AddRect(P2(x1, y1), P2(x2, y2), col, r * k, 0, th); };
    // A polyline whose corners are rounded off (radius r, in grid units), with round ends when open
    auto Shape = [&](std::initializer_list<ImVec2> pts, bool closed, float r = 2.f) {
        std::vector<ImVec2> v;
        for (auto& p : pts) v.push_back(P2(p.x, p.y));
        const int n = (int)v.size();
        for (int i = 0; i < n; ++i) {
            if (!closed && (i == 0 || i == n - 1)) { dl->PathLineTo(v[i]); continue; }
            const ImVec2 a = v[(i + n - 1) % n], b = v[i], c = v[(i + 1) % n];
            const ImVec2 u = a - b, w = c - b;
            const float lu = std::sqrt(u.x * u.x + u.y * u.y), lw = std::sqrt(w.x * w.x + w.y * w.y);
            if (lu < 0.01f || lw < 0.01f) { dl->PathLineTo(b); continue; }
            const float d = std::min(r * k, std::min(lu, lw) * 0.5f);
            dl->PathLineTo(b + u * (d / lu));
            dl->PathBezierQuadraticCurveTo(b, b + w * (d / lw), 6);
        }
        dl->PathStroke(col, closed ? ImDrawFlags_Closed : 0, th);
        if (!closed) { Cap(v.front()); Cap(v.back()); }
    };

    switch (ic) {
    case I_Gauge:   Arc(12, 13.5f, 8.5f, 150, 390); L(12, 13.5f, 15.5f, 10); break;
    case I_Gamepad: Rect(2.5f, 6.5f, 21.5f, 17.5f, 5.5f); L(6.5f, 12, 10.5f, 12); L(8.5f, 10, 8.5f, 14); Dot(16.5f, 12, 1.5f); break;
    case I_Sliders: L(4, 6.5f, 20, 6.5f); L(4, 12, 20, 12); L(4, 17.5f, 20, 17.5f); L(9, 4, 9, 9); L(15, 9.5f, 15, 14.5f); L(8, 15, 8, 20); break;
    case I_Radar:   Circ(12, 12, 8.5f); Dot(12, 12, 2.3f); break;
    case I_History: Arc(12, 12, 8.5f, -150, 180); Shape({ { 3.5f, 4.5f }, { 3.5f, 8.5f }, { 7.5f, 8.5f } }, false, 1.f); Shape({ { 12, 8 }, { 12, 12 }, { 14.5f, 14 } }, false, 1.f); break;
    case I_Output:  Rect(3, 4, 21, 20, 4); Shape({ { 7.5f, 9.5f }, { 10, 12 }, { 7.5f, 14.5f } }, false, 1.f); L(12.5f, 14.5f, 16.5f, 14.5f); break;
    case I_Settings:   // a simple gear: a ring with eight short teeth around a hole
        Circ(12, 12, 6.5f); Circ(12, 12, 2.5f);
        for (int t = 0; t < 8; ++t) {
            const float a = t * IM_PI / 4.f;
            L(12 + std::cos(a) * 6.5f, 12 + std::sin(a) * 6.5f, 12 + std::cos(a) * 9.f, 12 + std::sin(a) * 9.f);
        }
        break;
    case I_Pause:   Rect(6.5f, 5, 10, 19, 1.75f); Rect(14, 5, 17.5f, 19, 1.75f); break;
    case I_Play:    Shape({ { 8, 5 }, { 19, 12 }, { 8, 19 } }, true, 2.5f); break;
    case I_Revert:  Arc(12, 12, 8.5f, -150, 180); Shape({ { 3.5f, 4.5f }, { 3.5f, 8.5f }, { 7.5f, 8.5f } }, false, 1.f); break;
    case I_Minus:   L(6, 12, 18, 12); break;
    case I_Close:   L(7, 7, 17, 17); L(17, 7, 7, 17); break;
    case I_Shield:  Shape({ { 12, 3 }, { 19.5f, 6 }, { 19, 13 }, { 12, 21 }, { 5, 13 }, { 4.5f, 6 } }, true, 3.f); Shape({ { 9, 12 }, { 11, 14 }, { 15, 10 } }, false, 1.f); break;
    case I_Search:  Circ(10.5f, 10.5f, 6.5f); L(15.5f, 15.5f, 20, 20); break;
    case I_Cpu:     Rect(5, 5, 19, 19, 4); Rect(9.5f, 9.5f, 14.5f, 14.5f, 1.5f);
        L(9.5f, 2.5f, 9.5f, 5); L(14.5f, 2.5f, 14.5f, 5); L(9.5f, 19, 9.5f, 21.5f); L(14.5f, 19, 14.5f, 21.5f); break;
    case I_Memory:  Rect(3, 7, 21, 16.5f, 3); L(7.5f, 16.5f, 7.5f, 19.5f); L(12, 16.5f, 12, 19.5f); L(16.5f, 16.5f, 16.5f, 19.5f); break;
    case I_Network: Arc(12, 18.5f, 13, -135, -45); Arc(12, 18.5f, 8.5f, -135, -45); Arc(12, 18.5f, 4, -135, -45); Dot(12, 18.5f, 1.5f); break;
    case I_Monitor: Rect(3, 4, 21, 16, 3); L(12, 16, 12, 20); L(8.5f, 20, 15.5f, 20); break;
    case I_Zap:     Shape({ { 13, 3 }, { 5, 13.5f }, { 11.5f, 13.5f }, { 11, 21 }, { 19, 10.5f }, { 12.5f, 10.5f } }, true, 1.5f); break;
    case I_Plug:    L(9, 3, 9, 7); L(15, 3, 15, 7); Shape({ { 6, 7 }, { 18, 7 }, { 18, 11 }, { 12, 17 }, { 6, 11 } }, true, 3.f); L(12, 17, 12, 21); break;
    case I_Check:   Shape({ { 5, 12.5f }, { 9.5f, 17 }, { 19, 7 } }, false, 1.5f); break;
    case I_ChevronDown: Shape({ { 7, 9.5f }, { 12, 14.5f }, { 17, 9.5f } }, false, 1.5f); break;
    case I_ChevronUp:   Shape({ { 7, 14.5f }, { 12, 9.5f }, { 17, 14.5f } }, false, 1.5f); break;
    case I_Layers:  Shape({ { 12, 4 }, { 20, 8.5f }, { 12, 13 }, { 4, 8.5f } }, true, 2.f); Shape({ { 4, 13 }, { 12, 17.5f }, { 20, 13 } }, false, 2.f); break;
    case I_File:    Shape({ { 6, 3 }, { 13.5f, 3 }, { 18, 7.5f }, { 18, 21 }, { 6, 21 } }, true, 2.5f); L(9.5f, 14.5f, 14.5f, 14.5f); break;
    case I_Info:    Circ(12, 12, 9); L(12, 11, 12, 16); Dot(12, 7.8f, 1.4f); break;
    case I_Download: L(12, 4, 12, 15); Shape({ { 7.5f, 10.5f }, { 12, 15 }, { 16.5f, 10.5f } }, false, 1.5f); L(5, 19.5f, 19, 19.5f); break;
    case I_Upload:  L(12, 15, 12, 4); Shape({ { 7.5f, 8.5f }, { 12, 4 }, { 16.5f, 8.5f } }, false, 1.5f); L(5, 19.5f, 19, 19.5f); break;
    case I_Message: Shape({ { 4, 5 }, { 20, 5 }, { 20, 16 }, { 11, 16 }, { 6.5f, 20 }, { 6.5f, 16 }, { 4, 16 } }, true, 3.f); break;
    case I_Bug:     Rect(7.5f, 8, 16.5f, 20, 4.5f); L(9.5f, 8, 8.5f, 5); L(14.5f, 8, 15.5f, 5); L(4, 12.5f, 7.5f, 12.5f); L(16.5f, 12.5f, 20, 12.5f); L(4.5f, 18, 7.5f, 16.5f); L(19.5f, 18, 16.5f, 16.5f); break;
    case I_Bulb:    Arc(12, 10, 6, 140, 400); L(9.5f, 15, 9.5f, 17); L(14.5f, 15, 14.5f, 17); L(9.5f, 17, 14.5f, 17); L(10.5f, 20.5f, 13.5f, 20.5f); break;
    case I_Heart:
        dl->PathLineTo(P2(12, 19.5f));
        dl->PathBezierCubicCurveTo(P2(7, 16.5f), P2(3.5f, 13.5f), P2(3.5f, 9.5f), 12);
        dl->PathBezierCubicCurveTo(P2(3.5f, 4.5f), P2(9.5f, 3.5f), P2(12, 7.5f), 12);
        dl->PathBezierCubicCurveTo(P2(14.5f, 3.5f), P2(20.5f, 4.5f), P2(20.5f, 9.5f), 12);
        dl->PathBezierCubicCurveTo(P2(20.5f, 13.5f), P2(17, 16.5f), P2(12, 19.5f), 12);
        dl->PathStroke(col, ImDrawFlags_Closed, th); break;
    case I_Send:    Shape({ { 20.5f, 3.5f }, { 3.5f, 10.5f }, { 10.5f, 13.5f }, { 13.5f, 20.5f } }, true, 1.5f); L(10.5f, 13.5f, 20.5f, 3.5f); break;
    case I_Discord:   // Discord's mascot, outlined like the other icons (for links to the Discord server)
        Shape({ { 7.5f, 5.5f }, { 10, 7 }, { 14, 7 }, { 16.5f, 5.5f }, { 19.5f, 7 }, { 21.5f, 12 }, { 22, 16.5f }, { 18.5f, 19 },
                { 17, 17 }, { 7, 17 }, { 5.5f, 19 }, { 2, 16.5f }, { 2.5f, 12 }, { 4.5f, 7 } }, true, 1.5f);
        Dot(9, 12.5f, 1.7f); Dot(15, 12.5f, 1.7f); break;
    case I_Plus:    L(12, 6, 12, 18); L(6, 12, 18, 12); break;
    case I_Trash:   L(4, 6.5f, 20, 6.5f); Shape({ { 6, 6.5f }, { 7, 20 }, { 17, 20 }, { 18, 6.5f } }, false, 2.f); Shape({ { 9.5f, 6.5f }, { 9.5f, 4 }, { 14.5f, 4 }, { 14.5f, 6.5f } }, false, 1.f); break;
    case I_Folder:  Shape({ { 3, 5 }, { 9.5f, 5 }, { 11.5f, 7.5f }, { 21, 7.5f }, { 21, 19 }, { 3, 19 } }, true, 2.5f); break;
    case I_Box:     Shape({ { 12, 3 }, { 20, 7.5f }, { 20, 16.5f }, { 12, 21 }, { 4, 16.5f }, { 4, 7.5f } }, true, 2.f); Shape({ { 4, 7.5f }, { 12, 12 }, { 20, 7.5f } }, false, 1.5f); L(12, 12, 12, 21); break;
    case I_Tray:    Shape({ { 6, 9.5f }, { 12, 15.5f }, { 18, 9.5f } }, false, 1.5f); break;   // plain chevron: "hide", not a download
    case I_Lock:    Rect(5, 11, 19, 20.5f, 3); Arc(12, 11, 4.5f, 180, 360); break;
    case I_Copy:    Rect(9, 9, 20, 20, 3); Shape({ { 15, 5.5f }, { 15, 4 }, { 4, 4 }, { 4, 15 }, { 5.5f, 15 } }, false, 2.5f); break;
    case I_Pencil:  Shape({ { 16, 4 }, { 20, 8 }, { 8.5f, 19.5f }, { 4, 20 }, { 4.5f, 15.5f } }, true, 1.5f); L(13.5f, 6.5f, 17.5f, 10.5f); break;
    default: break;
    }
}

// Brand mark: three speed lines and a thick ring
void DrawLogo(ImVec2 c, float size_px, ImU32 col)
{
    const float k = size_px * S / 32.f;
    const ImVec2 o(c.x - 16 * k, c.y - 16 * k);
    ImDrawList* dl = DL();
    dl->AddLine(o + ImVec2(3 * k, 11.5f * k), o + ImVec2(9 * k, 11.5f * k), col, 2.4f * k);
    dl->AddLine(o + ImVec2(2 * k, 16 * k), o + ImVec2(8 * k, 16 * k), col, 2.4f * k);
    dl->AddLine(o + ImVec2(3 * k, 20.5f * k), o + ImVec2(9 * k, 20.5f * k), col, 2.4f * k);
    dl->AddCircle(o + ImVec2(20 * k, 16 * k), 8 * k, col, 0, 4 * k);
}

// ============================================================
// GLOW
// ============================================================
// Real falloff rather than a flat translucent band: one mesh whose vertex alpha runs
// from full at the shape's edge down to nothing along a gaussian-like curve, so it
// reads as light bleeding off the shape. Arcs get rounded glow caps so the ends glow too.
// Settings: ui.glow 0 off, 1 accents (the ring, spinner, slider knob), 2 everywhere
// (GlowAll: toggles, accent buttons, the sidebar, graphs, status dots ...), and
// ui.glow_strength scales brightness (and a little of the reach).
static const int GLOW_STEPS = 10;

bool GlowAll() { return g_set.glow >= 2; }

static float GlowFalloff(float u)   // 1 at the edge (u = 0) -> 0 at the rim (u = 1), flat at both ends
{
    u = std::clamp(u, 0.f, 1.f);
    const float k = 3.2f, lo = std::exp(-k);
    return (std::exp(-k * u * u) - lo) / (1.f - lo);
}

ImU32 GlowCol(ImU32 col, float a)
{
    const float ca = ((col >> IM_COL32_A_SHIFT) & 0xFF) / 255.f;
    return (col & ~IM_COL32_A_MASK) | ((ImU32)(std::clamp(ca * a, 0.f, 1.f) * 255.f + 0.5f) << IM_COL32_A_SHIFT);
}

// Applies the glow settings; false when there is nothing to draw.
static bool GlowPrep(float& spread, ImU32& col)
{
    if (g_set.glow <= 0 || spread <= 0.f || !(col & IM_COL32_A_MASK)) return false;
    col = GlowCol(col, g_set.glow_strength);
    spread *= std::sqrt(g_set.glow_strength);
    return (col & IM_COL32_A_MASK) != 0;
}

// Fan of glow around point e, over angles p0..p1 in the (tx, ny) frame: solid out to
// `core`, then fading to zero at core + spread. (No settings applied: callers did that.)
static void GlowFan(ImDrawList* dl, ImVec2 e, ImVec2 tx, ImVec2 ny, float p0, float p1, int segs,
                    float core, float spread, ImU32 col)
{
    const int K = GLOW_STEPS, R = K + 1;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(segs * 3 + segs * K * 6, 1 + (segs + 1) * R);
    const unsigned base = dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(e, uv, col);
    for (int i = 0; i <= segs; ++i) {
        const float p = p0 + (p1 - p0) * i / segs;
        const ImVec2 d = tx * std::cos(p) + ny * std::sin(p);
        for (int j = 0; j < R; ++j)
            dl->PrimWriteVtx(e + d * (core + spread * j / K), uv, GlowCol(col, GlowFalloff((float)j / K)));
    }
    for (int i = 0; i < segs; ++i) {
        const unsigned v = base + 1 + i * R;
        dl->PrimWriteIdx((ImDrawIdx)base); dl->PrimWriteIdx((ImDrawIdx)v); dl->PrimWriteIdx((ImDrawIdx)(v + R));
        for (int j = 0; j < K; ++j) {
            const unsigned q = v + j;
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + 1)); dl->PrimWriteIdx((ImDrawIdx)(q + R + 1));
            dl->PrimWriteIdx((ImDrawIdx)q); dl->PrimWriteIdx((ImDrawIdx)(q + R + 1)); dl->PrimWriteIdx((ImDrawIdx)(q + R));
        }
    }
}

// Band of glow along a path: `pos(i, off)` gives sample i pushed `off` px sideways.
// Rows run across the band (both sides), columns along it; `closed` joins the ends.
template <class Pos>
static void GlowBand(ImDrawList* dl, int n, bool closed, float core, float spread, ImU32 col, Pos pos)
{
    const int K = GLOW_STEPS, M = 2 * (K + 1);
    float off[M], al[M];
    int m = 0;
    for (int j = K; j >= 0; --j) { off[m] = -(core + spread * j / K); al[m++] = GlowFalloff((float)j / K); }
    for (int j = 0; j <= K; ++j) { off[m] = core + spread * j / K; al[m++] = GlowFalloff((float)j / K); }
    const int cols = closed ? n + 1 : n;   // a closed band repeats its first column at the end
    if (cols < 2) return;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve((cols - 1) * (M - 1) * 6, cols * M);
    const unsigned base = dl->_VtxCurrentIdx;
    for (int i = 0; i < cols; ++i)
        for (int k = 0; k < M; ++k) dl->PrimWriteVtx(pos(i % n, off[k]), uv, GlowCol(col, al[k]));
    for (int i = 0; i < cols - 1; ++i)
        for (int k = 0; k < M - 1; ++k) {
            const unsigned v = base + i * M + k;
            dl->PrimWriteIdx((ImDrawIdx)v); dl->PrimWriteIdx((ImDrawIdx)(v + 1)); dl->PrimWriteIdx((ImDrawIdx)(v + M + 1));
            dl->PrimWriteIdx((ImDrawIdx)v); dl->PrimWriteIdx((ImDrawIdx)(v + M + 1)); dl->PrimWriteIdx((ImDrawIdx)(v + M));
        }
}

// Glow around a stroked arc of radius r (core = half the stroke width). a1 - a0 >= 2pi is a full ring.
void GlowArc(ImDrawList* dl, ImVec2 c, float r, float a0, float a1, float core, float spread, ImU32 col)
{
    if (!GlowPrep(spread, col)) return;
    const bool full = a1 - a0 >= IM_PI * 2.f - 1e-3f;
    const float span = full ? IM_PI * 2.f : a1 - a0;
    const int n = std::max(8, (int)(span / (IM_PI * 2.f) * 144.f));
    if (full)
        GlowBand(dl, n, true, core, spread, col, [&](int i, float off) {
            const float a = a0 + span * i / n;
            return c + ImVec2(std::cos(a), std::sin(a)) * (r + off);
        });
    else
        GlowBand(dl, n + 1, false, core, spread, col, [&](int i, float off) {
            const float a = a0 + span * i / n;
            return c + ImVec2(std::cos(a), std::sin(a)) * (r + off);
        });
    if (full) return;
    // rounded ends: a half-disc of glow past each end, matching the band exactly at the seam
    for (int end = 0; end < 2; ++end) {
        const float a = end ? a1 : a0;
        const ImVec2 dir(std::cos(a), std::sin(a)), fwd(-std::sin(a), std::cos(a));
        GlowFan(dl, c + dir * r, end ? fwd : fwd * -1.f, dir, -IM_PI * 0.5f, IM_PI * 0.5f, 16, core, spread, col);
    }
}

// Round glow: solid out to `core`, fading to nothing by core + spread.
void GlowDot(ImDrawList* dl, ImVec2 c, float core, float spread, ImU32 col)
{
    if (!GlowPrep(spread, col)) return;
    GlowFan(dl, c, ImVec2(1, 0), ImVec2(0, 1), 0.f, IM_PI * 2.f, 40, core, spread, col);
}

// Soft falloff outside a (rounded) rectangle, no settings applied (GlowRect / ShadowRect).
static void RectFalloff(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float spread, ImU32 col)
{
    const float rr = std::clamp(rounding, 0.f, std::min(b.x - a.x, b.y - a.y) * 0.5f);
    const ImVec2 ctr[4] = { ImVec2(a.x + rr, a.y + rr), ImVec2(b.x - rr, a.y + rr), ImVec2(b.x - rr, b.y - rr), ImVec2(a.x + rr, b.y - rr) };
    const int cs = 8, per = cs + 1;
    const int K = GLOW_STEPS, R = K + 1, N = 4 * per;
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    dl->PrimReserve(N * K * 6, N * R);
    const unsigned base = dl->_VtxCurrentIdx;
    for (int k = 0; k < 4; ++k)   // corners clockwise from top-left, each a quarter turn
        for (int i = 0; i < per; ++i) {
            const float ang = IM_PI * (1.f + 0.5f * k) + IM_PI * 0.5f * i / cs;
            const ImVec2 d(std::cos(ang), std::sin(ang));
            for (int j = 0; j < R; ++j)   // starts a hair inside the edge so no seam shows
                dl->PrimWriteVtx(ctr[k] + d * (rr - 0.5f + spread * j / K), uv, GlowCol(col, GlowFalloff((float)j / K)));
        }
    for (int i = 0; i < N; ++i) {
        const unsigned v = base + i * R, w = base + ((i + 1) % N) * R;
        for (int j = 0; j < K; ++j) {
            dl->PrimWriteIdx((ImDrawIdx)(v + j)); dl->PrimWriteIdx((ImDrawIdx)(v + j + 1)); dl->PrimWriteIdx((ImDrawIdx)(w + j + 1));
            dl->PrimWriteIdx((ImDrawIdx)(v + j)); dl->PrimWriteIdx((ImDrawIdx)(w + j + 1)); dl->PrimWriteIdx((ImDrawIdx)(w + j));
        }
    }
}

// Glow outside a (rounded) rectangle; draw the shape itself on top.
void GlowRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float spread, ImU32 col)
{
    if (GlowPrep(spread, col)) RectFalloff(dl, a, b, rounding, spread, col);
}

// Drop shadow for a floating card (always on, unlike glow).
void ShadowRect(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, float spread, ImU32 col)
{
    RectFalloff(dl, a + ImVec2(0, 4 * S), b + ImVec2(0, 4 * S), rounding, spread, col);
}

// Glow along an open polyline (graphs), core = half the line width.
void GlowLine(ImDrawList* dl, const ImVec2* pts, int n, float core, float spread, ImU32 col)
{
    if (n < 2 || !GlowPrep(spread, col)) return;
    std::vector<ImVec2> nrm(n);
    for (int i = 0; i < n; ++i) {   // averaged normal of the neighbouring segments
        const ImVec2 d = pts[std::min(i + 1, n - 1)] - pts[std::max(i - 1, 0)];
        const float l = std::sqrt(d.x * d.x + d.y * d.y);
        nrm[i] = l > 0 ? ImVec2(-d.y / l, d.x / l) : ImVec2(0, 1);
    }
    GlowBand(dl, n, false, core, spread, col, [&](int i, float off) { return pts[i] + nrm[i] * off; });
}

float BtnWidth(const char* label, Icon ic, const char* kbd, float px)
{
    float w = TextSize(Body(), px, label).x + 32 * S;
    if (ic != I_None) w += 23 * S;
    if (kbd) w += TextSize(F_mono, 10.5f, kbd).x + 22 * S;
    return w;
}

bool Btn(const char* id, ImVec2 p, float h, const char* label, BtnKind k,
    Icon ic, const char* kbd, float w, float px)
{
    if (w <= 0) w = BtnWidth(label, ic, kbd, px);
    bool hov, held;
    bool clicked = Hit(id, p, ImVec2(w, h), &hov, &held);
    ImGui::PushID(id);
    const float ht = HoverT("##h", hov);
    const float pt = HoverT("##p", held, 30.f);
    ImGui::PopID();
    ImU32 fill = 0, border = 0, fg = P.text;
    const ImU32 clear = Alpha(P.surf, 0.f);
    switch (k) {
    case B_Secondary: fill = LerpCol(P.surf, P.surf2, ht); border = P.line; fg = P.text; break;
    case B_Ghost:     fill = LerpCol(clear, P.surf, ht); border = P.line_soft; fg = LerpCol(P.text2, P.text, ht); break;
    case B_Danger:    fill = LerpCol(Alpha(P.danger_soft, 0.f), P.danger_soft, ht); border = P.danger_line; fg = P.danger; break;
    case B_Accent:    fill = LerpCol(P.accent, U32(Mix(P.v_accent, ImVec4(1, 1, 1, 1), 0.14f)), ht); border = 0; fg = P.on_accent; break;
    }
    if (k == B_Accent && GlowAll()) {   // primary buttons glow, a little more under the cursor
        const ImVec2 gc = p + ImVec2(w, h) * 0.5f, gh = ImVec2(w, h) * 0.5f * (1.f - 0.025f * pt);
        GlowRect(DL(), gc - gh, gc + gh, Rad(10), 10 * S, Alpha(P.accent, 0.20f + 0.16f * ht));
    }
    if (k != B_Accent) fill = LerpCol(fill, P.surf2, pt);
    else fill = LerpCol(fill, U32(Mix(P.v_accent, g_set.bg, 0.12f)), pt);
    const float r = Rad(10);
    // a pressed button sinks by ~2%, released it springs back
    const float sq = 1.f - 0.025f * pt;
    const ImVec2 c = p + ImVec2(w, h) * 0.5f, half = ImVec2(w, h) * 0.5f * sq;
    if ((fill >> IM_COL32_A_SHIFT) & 0xFF) DL()->AddRectFilled(c - half, c + half, fill, r);
    if (border) DL()->AddRect(c - half, c + half, border, r, 0, 1.f);
    // The icon, label and shortcut centered in the button. A button given a fixed width wider than
    // its content (Run on the Output page, Export, Duplicate) used to hug its left edge; at its own
    // width the content starts 16 px in either way.
    const float content = BtnWidth(label, ic, kbd, px) - 32 * S;
    float x = p.x + std::max(16 * S, (w - content) * 0.5f);
    const float cy = p.y + h * 0.5f;
    if (ic != I_None) { DrawIcon(ic, ImVec2(x + 7.5f * S, cy), 15, fg); x += 23 * S; }
    ImVec2 ts = TextSize(Body(), px, label);
    Txt(Body(), px, ImVec2(x, cy - ts.y * 0.5f), fg, label);
    if (kbd) {
        x += ts.x + 10 * S;
        ImVec2 ks = TextSize(F_mono, 10.5f, kbd);
        ImVec2 a(x, cy - ks.y * 0.5f - 3 * S), b(x + ks.x + 12 * S, cy + ks.y * 0.5f + 3 * S);
        DL()->AddRect(a, b, Alpha(fg, 0.35f), 5 * S, 0, 1.f);
        Txt(F_mono, 10.5f, ImVec2(a.x + 6 * S, cy - ks.y * 0.5f), Alpha(fg, 0.85f), kbd);
    }
    return clicked;
}

// A locked toggle refuses the click and shakes; this remembers which one and when.
ImGuiID g_shake_id = 0;
double  g_shake_at = -10;

// Draws a toggle for state `on` at p. The knob rides a spring (a hair of overshoot)
// and stretches in the direction it travels. Clicks are handled by the caller.
void ToggleVisual(ImGuiID id, ImVec2 p, bool on, float hover_t, bool locked)
{
    const ImVec2 sz(38 * S, 22 * S);
    if (id == g_shake_id) {   // "no": a quick decaying side-to-side shake
        const float t = (float)(ATime() - g_shake_at);
        if (t < 0.45f) { p.x += std::sin(t * 48.f) * 4.f * S * (1.f - t / 0.45f); WantFrames(0.05); }
    }
    float vel = 0;
    const float x = Spring(id, on ? 1.f : 0.f, 700.f, 38.f, &vel);
    const float t = std::clamp(x, 0.f, 1.f);
    ImDrawList* dl = DL();
    const float dim = locked ? 0.45f : 1.f;
    ImU32 track = LerpCol(P.track_off, P.accent, t);
    if (GlowAll() && !locked && t > 0.01f) GlowRect(dl, p, p + sz, sz.y * 0.5f, 8 * S, Alpha(P.accent, 0.30f * t));
    dl->AddRectFilled(p, p + sz, Alpha(track, locked ? 0.55f : 1.f), sz.y * 0.5f);
    if (hover_t > 0.01f) dl->AddRect(p, p + sz, Alpha(P.text, 0.16f * hover_t * dim), sz.y * 0.5f, 0, 1.f);
    const ImU32 knob = Alpha(LerpCol(P.knob_off, P.on_accent, t), locked ? 0.8f : 1.f);
    const float stretch = std::min(std::fabs(vel) * 0.9f, 6.f) * S;   // px of squash while moving
    const float kx = p.x + 11 * S + x * 16 * S, ky = p.y + sz.y * 0.5f;
    const float rw = 8 * S + stretch * 0.5f, rh = 8 * S - stretch * 0.12f;
    dl->AddRectFilled(ImVec2(kx - rw, ky - rh), ImVec2(kx + rw, ky + rh), knob, rh);
    if (locked) {   // tiny padlock on the knob
        const ImU32 lc = Alpha(on ? P.accent : P.text3, 0.9f);
        dl->AddRectFilled(ImVec2(kx - 3 * S, ky - 0.5f * S), ImVec2(kx + 3 * S, ky + 3.5f * S), lc, 1 * S);
        dl->PathArcTo(ImVec2(kx, ky - 0.5f * S), 2.2f * S, IM_PI, IM_PI * 2, 8);
        dl->PathStroke(lc, 0, 1.2f * S);
    }
}

bool Toggle(const char* id, ImVec2 p, bool* v, bool locked)
{
    const ImVec2 sz(38 * S, 22 * S);
    bool hov;
    bool clicked = Hit(id, p, sz, &hov);
    const ImGuiID gid = ImGui::GetID(id);
    if (clicked) {
        if (locked) { g_shake_id = gid; g_shake_at = ATime(); clicked = false; }
        else *v = !*v;
    }
    ImGui::PushID(id);
    const float ht = HoverT("##h", hov);
    ImGui::PopID();
    ToggleVisual(gid, p, *v, ht, locked);
    return clicked;
}

// Segmented control. Returns true when the selection changes.
bool Segmented(const char* id, ImVec2 p, float w, float h, const char* const* items, int n,
    int* sel, const ImU32* dots, float px)
{
    ImGui::PushID(id);
    const float pad = 4 * S;
    DL()->AddRectFilled(p, p + ImVec2(w, h), P.surf, Rad(12));
    DL()->AddRect(p, p + ImVec2(w, h), P.line_soft, Rad(12), 0, 1.f);
    const float sw = (w - pad * 2 - (n - 1) * 4 * S) / n;
    bool changed = false;
    // hit-test first so the pill can start moving on the click frame
    std::vector<float> hov_t(n);
    for (int i = 0; i < n; ++i) {
        ImVec2 a(p.x + pad + i * (sw + 4 * S), p.y + pad);
        ImVec2 b(a.x + sw, p.y + h - pad);
        ImGui::PushID(i);
        bool hov;
        if (Hit("##seg", a, b - a, &hov) && *sel != i) { *sel = i; changed = true; }
        hov_t[i] = HoverT("##hv", hov && *sel != i);
        ImGui::PopID();
    }
    // the selected pill slides between segments (position kept relative to the control)
    if (*sel >= 0 && *sel < n) {
        const float slot = Spring(ImGui::GetID("##pill"), (float)*sel, 420.f, 40.f);
        const float x0 = p.x + pad + slot * (sw + 4 * S);
        DL()->AddRectFilled(ImVec2(x0, p.y + pad), ImVec2(x0 + sw, p.y + h - pad), P.surf2, Rad(9));
    }
    for (int i = 0; i < n; ++i) {
        ImVec2 a(p.x + pad + i * (sw + 4 * S), p.y + pad);
        ImVec2 b(a.x + sw, p.y + h - pad);
        const bool on = (*sel == i);
        if (hov_t[i] > 0.01f) DL()->AddRectFilled(a, b, Alpha(P.surf2, 0.5f * hov_t[i]), Rad(9));
        ImFont* f = on ? Semi() : Body();
        ImVec2 ts = TextSize(f, px, items[i]);
        float extra = dots ? 13 * S : 0;
        float x = a.x + (sw - ts.x - extra) * 0.5f;
        float cy = (a.y + b.y) * 0.5f;
        if (dots) {
            if (on && GlowAll()) GlowDot(DL(), ImVec2(x + 3 * S, cy), 3 * S, 6 * S, Alpha(dots[i], 0.55f));
            DL()->AddCircleFilled(ImVec2(x + 3 * S, cy), 3 * S, dots[i]); x += extra;
        }
        Txt(f, px, ImVec2(x, cy - ts.y * 0.5f), on ? P.text : P.text2, items[i]);
    }
    ImGui::PopID();
    return changed;
}

bool Chip(const char* id, ImVec2 p, const char* label, const char* count, bool on, float* out_w)
{
    const float h = 32 * S;
    float w = TextSize(Body(), 12, label).x + 24 * S;
    if (count) w += TextSize(Body(), 11, count).x + 7 * S;
    if (out_w) *out_w = w;
    bool hov;
    bool c = Hit(id, p, ImVec2(w, h), &hov);
    ImGui::PushID(id);
    const float ht = HoverT("##h", hov), ot = HoverT("##o", on, 18.f);
    ImGui::PopID();
    const ImU32 fill = LerpCol(LerpCol(Alpha(P.surf, 0.f), P.surf, ht), P.surf2, ot);
    DL()->AddRectFilled(p, p + ImVec2(w, h), fill, h * 0.5f);
    DL()->AddRect(p, p + ImVec2(w, h), LerpCol(P.line_soft, P.line, ot), h * 0.5f, 0, 1.f);
    ImVec2 ts = TextSize(Body(), 12, label);
    float x = p.x + 12 * S, cy = p.y + h * 0.5f;
    Txt(Body(), 12, ImVec2(x, cy - ts.y * 0.5f), on ? P.text : P.text2, label);
    if (count) {
        ImVec2 cs = TextSize(Body(), 11, count);
        Txt(Body(), 11, ImVec2(x + ts.x + 7 * S, cy - cs.y * 0.5f), P.text3, count);
    }
    return c;
}

// Horizontal slider drawn to match the design. Returns true on change.
bool Slider(const char* id, ImVec2 p, float w, float* v, float lo, float hi, float step, bool* released)
{
    const float h = 22 * S;
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton(id, ImVec2(w, h));
    bool active = ImGui::IsItemActive();
    bool hov = ImGui::IsItemHovered();
    bool changed = false;
    if (active) {
        float t = std::clamp((ImGui::GetIO().MousePos.x - p.x) / w, 0.f, 1.f);
        float nv = lo + t * (hi - lo);
        if (step > 0) nv = std::round(nv / step) * step;
        nv = std::clamp(nv, lo, hi);
        if (nv != *v) { *v = nv; changed = true; }
        WantFrames(0.2);
    }
    if (released) *released = ImGui::IsItemDeactivated();
    float t = (*v - lo) / (hi - lo);
    float cy = p.y + h * 0.5f;
    DL()->AddRectFilled(ImVec2(p.x, cy - 2 * S), ImVec2(p.x + w, cy + 2 * S), P.track_off, 2 * S);
    if (GlowAll() && t > 0.005f)
        GlowRect(DL(), ImVec2(p.x, cy - 2 * S), ImVec2(p.x + w * t, cy + 2 * S), 2 * S, 6 * S, Alpha(P.accent, 0.28f));
    DL()->AddRectFilled(ImVec2(p.x, cy - 2 * S), ImVec2(p.x + w * t, cy + 2 * S), P.accent, 2 * S);
    ImGui::PushID(id);
    const float at = HoverT("##a", active);
    const float kr = 7.f + HoverT("##k", active || hov) * 1.5f + at * 1.f;
    ImGui::PopID();
    if (at > 0.01f) GlowDot(DL(), ImVec2(p.x + w * t, cy), kr * S, 9 * S, Alpha(P.accent, 0.42f * at));
    DL()->AddCircleFilled(ImVec2(p.x + w * t, cy), kr * S, P.text);
    return changed;
}

// Dropdown button with a popup list. Returns true on change.
// A dropdown list that would hang off the bottom of the window asks the page for room:
// the page grows by just enough to scroll the list into view, and shrinks back once it closes.
ImGuiWindow* g_page_win = nullptr;   // the scrolling page this frame (null on fixed pages)
float        g_popup_need = 0;       // popup bottom + margin, relative to the page's content top

static void NotePopupBottom(ImGuiWindow* host, float bottom)
{
    if (!g_page_win || !host || (host != g_page_win && !ImGui::IsWindowChildOf(host, g_page_win, false))) return;
    g_popup_need = std::max(g_popup_need, bottom - g_page_win->Pos.y + g_page_win->Scroll.y + 12 * S);
}

std::string g_dev_dd;           // preview harness: open this game's preset dropdown
bool        g_dev_dd_now = false;

bool Dropdown(const char* id, ImVec2 p, float w, float h, const char* const* items, int n, int* sel)
{
    ImGuiWindow* host = ImGui::GetCurrentWindow();
    ImGui::PushID(id);
    bool hov;
    if (Hit("##dd", p, ImVec2(w, h), &hov) || g_dev_dd_now) { ImGui::OpenPopup("##ddpop"); g_dev_dd_now = false; }
    DL()->AddRectFilled(p, p + ImVec2(w, h), LerpCol(Alpha(P.bg, 0.6f), P.surf2, HoverT("##h", hov)), Rad(8));
    DL()->AddRect(p, p + ImVec2(w, h), P.line, Rad(8), 0, 1.f);
    const char* cur = (*sel >= 0 && *sel < n) ? items[*sel] : "";
    ImVec2 ts = TextSize(Body(), 12, cur);
    Txt(Body(), 12, ImVec2(p.x + 10 * S, p.y + (h - ts.y) * 0.5f), P.text, cur);
    DrawIcon(I_ChevronDown, ImVec2(p.x + w - 14 * S, p.y + h * 0.5f), 13, P.text2);
    bool changed = false;
    ImGui::SetNextWindowPos(ImVec2(p.x, p.y + h + 4 * S));
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0), ImVec2(w * 1.5f, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6 * S, 6 * S));
    if (ImGui::BeginPopup("##ddpop")) {
        PopIn pop(0.16f);
        for (int i = 0; i < n; ++i) {
            ImGui::PushFont(Body(), 12.5f);
            if (ImGui::Selectable(items[i], *sel == i, 0, ImVec2(0, 26 * S))) { *sel = i; changed = true; }
            ImGui::PopFont();
        }
        NotePopupBottom(host, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y);
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return changed;
}

// Font picker: the button shows the chosen font in that font; the list shows every
// font rendered in its own face, with a line about what it looks like.
bool g_dev_open_fonts = false;   // preview harness: open the font list for a screenshot

bool FontPicker(const char* id, ImVec2 p, float w, float h, int* sel)
{
    ImGui::PushID(id);
    bool hov;
    if (Hit("##fp", p, ImVec2(w, h), &hov) || g_dev_open_fonts) { ImGui::OpenPopup("##fontpop"); g_dev_open_fonts = false; }
    DL()->AddRectFilled(p, p + ImVec2(w, h), LerpCol(Alpha(P.bg, 0.6f), P.surf2, HoverT("##h", hov)), Rad(8));
    DL()->AddRect(p, p + ImVec2(w, h), P.line, Rad(8), 0, 1.f);
    const FontChoice& cur = g_fonts[std::clamp(*sel, 0, 6)];
    TxtClip(cur.body, 12.5f, ImVec2(p.x + 10 * S, p.y + (h - TextSize(cur.body, 12.5f, "Ag").y) * 0.5f), P.text, cur.name, w - 36 * S);
    DrawIcon(I_ChevronDown, ImVec2(p.x + w - 14 * S, p.y + h * 0.5f), 13, P.text2);
    bool changed = false;
    const float pw = 300 * S;
    // open downward, or upward when the list wouldn't fit under the button
    const float ph = IM_ARRAYSIZE(FONT_ORDER) * 52 * S + 14 * S;
    const float below = p.y + h + 4 * S;
    const float py = below + ph > ImGui::GetMainViewport()->Size.y - 8 * S ? p.y - 4 * S - ph : below;
    ImGui::SetNextWindowPos(ImVec2(p.x + w - pw, std::max(py, TITLE_H * S + 4 * S)));
    ImGui::SetNextWindowSize(ImVec2(pw, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6 * S, 6 * S));
    if (ImGui::BeginPopup("##fontpop")) {
        PopIn pop(0.16f);
        const float rh = 50 * S;
        for (int k = 0; k < IM_ARRAYSIZE(FONT_ORDER); ++k) {
            const int i = FONT_ORDER[k];
            const FontChoice& f = g_fonts[i];
            const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + pw - 12 * S, a.y + rh);
            ImGui::PushID(i);
            bool rh_hov;
            if (Hit("##fi", a, b - a, &rh_hov)) { *sel = i; changed = true; ImGui::CloseCurrentPopup(); }
            const float ht = HoverT("##h", rh_hov);
            ImGui::PopID();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const bool on = *sel == i;
            if (on || ht > 0.01f) dl->AddRectFilled(a, b, Alpha(P.surf2, on ? 1.f : 0.7f * ht), Rad(8));
            dl->AddText(f.semi, 20 * FS(), ImVec2(a.x + 12 * S, a.y + (rh - 20 * FS()) * 0.5f - 1 * S), on ? P.accent : P.text2, "Aa");
            dl->AddText(f.semi, 13 * FS(), ImVec2(a.x + 52 * S, a.y + 8 * S), P.text, f.name);
            dl->AddText(f.body, 11 * FS(), ImVec2(a.x + 52 * S, a.y + 27 * S), P.text3, f.note);
            if (on) DrawIcon(I_Check, ImVec2(b.x - 16 * S, a.y + rh * 0.5f), 13, P.accent);
            ImGui::SetCursorScreenPos(ImVec2(a.x, b.y + 2 * S));
        }
        ImGui::Dummy(ImVec2(pw - 12 * S, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return changed;
}

// Color swatch that opens a picker popup. Returns true on change.
bool Swatch(const char* id, ImVec2 p, ImVec4* col)
{
    ImGui::PushID(id);
    const float s = 24 * S;
    bool hov;
    if (Hit("##sw", p, ImVec2(s, s), &hov)) ImGui::OpenPopup("##pick");
    DL()->AddRectFilled(p, p + ImVec2(s, s), U32(*col), 7 * S);
    DL()->AddRect(p, p + ImVec2(s, s), hov ? P.text2 : P.line, 7 * S, 0, 1.f);
    bool changed = false;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10 * S, 10 * S));
    if (ImGui::BeginPopup("##pick")) {
        PopIn pop(0.16f);
        float c3[3] = { col->x, col->y, col->z };
        ImGui::SetNextItemWidth(200 * S);
        if (ImGui::ColorPicker3("##picker", c3, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview |
            ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_PickerHueBar)) {
            *col = ImVec4(c3[0], c3[1], c3[2], 1);
            changed = true;
            WantFrames(0.3);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return changed;
}

// One row inside a card: label + optional caption on the left, the control is drawn by the caller
// at the returned position. Draws the separator under the row unless `last`.
float RowTextW = 0;
ImU32 RowCapCol = 0;   // caption color override for the next Row (0 = default)
ImVec2 Row(ImVec2 p, float w, float h, const char* label, const char* caption, bool last,
    ImU32 label_col, const char* note, ImU32 note_col)
{
    const float cy = p.y + h * 0.5f;
    ImVec2 ls = TextSize(Body(), 12.5f, label);
    float ty = caption ? cy - (ls.y + 3 * S + TextSize(Body(), 11, caption).y) * 0.5f : cy - ls.y * 0.5f;
    Txt(Body(), 12.5f, ImVec2(p.x, ty), label_col ? label_col : P.text, label);
    if (note) {
        // the tag stays inside the room the caption gets, so a long one (a hardware reason) can't
        // run into the switch on the right; cut off, it ends in "..." (a locked row's click shows
        // the whole reason)
        const float room = (RowTextW > 0 ? RowTextW : w - 70 * S) - ls.x - 8 * S;
        ImVec2 ns = TextSize(Body(), 10.5f, note);
        ns.x = std::min(ns.x, std::max(0.f, room - 12 * S));
        ImVec2 a(p.x + ls.x + 8 * S, ty + (ls.y - ns.y) * 0.5f - 2 * S);
        DL()->AddRectFilled(a, a + ns + ImVec2(12 * S, 4 * S), Alpha(note_col, 0.14f), 6 * S);
        TxtClip(Body(), 10.5f, a + ImVec2(6 * S, 2 * S), note_col, note, ns.x);
    }
    if (caption) TxtClip(Body(), 11, ImVec2(p.x, ty + ls.y + 3 * S), RowCapCol ? RowCapCol : P.text3, caption, RowTextW > 0 ? RowTextW : w - 70 * S);
    if (!last) DL()->AddLine(ImVec2(p.x, p.y + h), ImVec2(p.x + w, p.y + h), P.line_soft, 1.f);
    return ImVec2(p.x + w, cy);   // right edge, vertical center
}

void Label(ImVec2 p, const char* s) { Txt(Body(), 11, p, P.text3, s); }

std::string Clock(int secs)
{
    char b[16];
    snprintf(b, sizeof(b), "%02d:%02d:%02d", secs / 3600, (secs / 60) % 60, secs % 60);
    return b;
}

std::string Duration(int secs)
{
    char b[24];
    if (secs >= 3600) snprintf(b, sizeof(b), "%dh %02dm", secs / 3600, (secs / 60) % 60);
    else if (secs >= 60) snprintf(b, sizeof(b), "%dm", secs / 60);
    else snprintf(b, sizeof(b), "%ds", secs);
    return b;
}

std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

std::string ExeStem(const std::string& exe)   // "cs2.exe" -> "cs2"
{
    std::string s = exe;
    if (s.size() > 4 && _stricmp(s.c_str() + s.size() - 4, ".exe") == 0) s.resize(s.size() - 4);
    return s;
}

std::vector<UiGame> g_games;

// What a game is called in the window: the name the user gave it, else the exe's name.
std::string GameName(const std::string& exe)
{
    const std::string k = Lower(exe);
    for (const UiGame& g : g_games) if (!g.name.empty() && Lower(g.exe) == k) return g.name;
    return ExeStem(exe);
}

// "NVIDIA GeForce RTX 3070" -> "RTX 3070", "AMD Radeon RX 6700 XT" -> "Radeon RX 6700 XT",
// "Intel(R) Arc(TM) A770 Graphics" -> "Arc A770 Graphics"
std::string ShortGpu(std::string s)
{
    for (const char* junk : { "(R)", "(TM)", "(tm)", "(r)", "NVIDIA ", "GeForce ", "AMD ", "Intel ", " Series" }) {
        size_t p; while ((p = s.find(junk)) != std::string::npos) s.erase(p, strlen(junk));
    }
    size_t p; while ((p = s.find("  ")) != std::string::npos) s.erase(p, 1);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    while (!s.empty() && s.front() == ' ') s.erase(s.begin());
    return s;
}

// "AMD Ryzen 5 5600X 6-Core Processor" -> "Ryzen 5 5600X", "Intel(R) Core(TM) i7-12700K CPU @ 3.6GHz" -> "Core i7-12700K"
std::string ShortCpu(std::string s)
{
    for (const char* junk : { "(R)", "(TM)", "(tm)", "(r)" }) {
        size_t p; while ((p = s.find(junk)) != std::string::npos) s.erase(p, strlen(junk));
    }
    size_t at = s.find(" @"); if (at != std::string::npos) s.resize(at);
    for (const char* cut : { " CPU", " Processor", " with Radeon" }) {
        size_t p = s.find(cut); if (p != std::string::npos) s.resize(p);
    }
    size_t core = s.find("-Core");            // drop a trailing "6-Core"
    if (core != std::string::npos) { size_t sp = s.rfind(' ', core); if (sp != std::string::npos) s.resize(sp); }
    for (const char* brand : { "AMD ", "Intel " }) if (s.rfind(brand, 0) == 0) s.erase(0, strlen(brand));
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}

// ============================================================
// FROSTED GLASS  (blur what's behind a disc, e.g. the inside of the Overview ring)
// ============================================================
// At the disc's place in the frame, a draw callback copies the backbuffer under it
// (everything drawn so far: background, a season's embers, the ghost), blurs that in
// two passes (horizontal, vertical Gaussian) into a small texture, and the disc is then
// drawn from that texture. On a flat background it looks the same as before; it's there
// for whatever a theme puts behind the ring. The textures are only as big as the disc
// plus the blur's reach, exist only while the window is shown (released in GpuDown), and
// the whole thing is skipped under WARP, where every blurred pixel would cost CPU.

struct BlurRes {
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11Buffer* cb = nullptr;
    ID3D11SamplerState* smp = nullptr;
    ID3D11Texture2D* tex[3] = {};            // 0: copy of the backbuffer, 1: horizontal pass, 2: result
    ID3D11ShaderResourceView* srv[3] = {};
    ID3D11RenderTargetView* rtv[3] = {};     // 1 and 2 only
    int w = 0, h = 0;
    bool failed = false;                     // shaders didn't compile: never try again this run
};
static BlurRes g_blur;
struct BlurJob { int x, y, w, h; float sigma; };   // backbuffer box, in pixels

static void BlurReleaseTextures()
{
    for (int i = 0; i < 3; ++i) {
        if (g_blur.rtv[i]) { g_blur.rtv[i]->Release(); g_blur.rtv[i] = nullptr; }
        if (g_blur.srv[i]) { g_blur.srv[i]->Release(); g_blur.srv[i] = nullptr; }
        if (g_blur.tex[i]) { g_blur.tex[i]->Release(); g_blur.tex[i] = nullptr; }
    }
    g_blur.w = g_blur.h = 0;
}
void BlurRelease()
{
    BlurReleaseTextures();
    if (g_blur.vs) { g_blur.vs->Release(); g_blur.vs = nullptr; }
    if (g_blur.ps) { g_blur.ps->Release(); g_blur.ps = nullptr; }
    if (g_blur.cb) { g_blur.cb->Release(); g_blur.cb = nullptr; }
    if (g_blur.smp) { g_blur.smp->Release(); g_blur.smp = nullptr; }
}

static bool BlurReady(int w, int h)
{
    if (!g_dev || g_warp || g_blur.failed) return false;
    if (!g_blur.ps) {
        static const char* vs_src =
            "struct O { float4 pos : SV_POSITION; float2 uv : TEXCOORD0; };\n"
            "O main(uint id : SV_VertexID) {\n"
            "  O o; float2 uv = float2((id << 1) & 2, id & 2);\n"   // one triangle covering the target
            "  o.uv = uv; o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n";
        static const char* ps_src =
            "cbuffer B : register(b0) { float2 stp; float sigma; float radius; };\n"
            "Texture2D t : register(t0); SamplerState s : register(s0);\n"
            "float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_Target {\n"
            "  float3 acc = 0; float sum = 0;\n"
            "  [loop] for (float i = -radius; i <= radius; i += 1.0) {\n"
            "    float w = exp(-0.5 * i * i / (sigma * sigma));\n"
            "    acc += t.Sample(s, uv + stp * i).rgb * w; sum += w; }\n"
            "  return float4(acc / sum, 1); }\n";
        ID3DBlob* vb = nullptr; ID3DBlob* pb = nullptr;
        bool ok = SUCCEEDED(D3DCompile(vs_src, strlen(vs_src), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, &vb, nullptr))
               && SUCCEEDED(D3DCompile(ps_src, strlen(ps_src), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, &pb, nullptr))
               && SUCCEEDED(g_dev->CreateVertexShader(vb->GetBufferPointer(), vb->GetBufferSize(), nullptr, &g_blur.vs))
               && SUCCEEDED(g_dev->CreatePixelShader(pb->GetBufferPointer(), pb->GetBufferSize(), nullptr, &g_blur.ps));
        if (vb) vb->Release();
        if (pb) pb->Release();
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = 16; bd.Usage = D3D11_USAGE_DYNAMIC; bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        ok = ok && SUCCEEDED(g_dev->CreateBuffer(&bd, nullptr, &g_blur.cb));
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc = D3D11_COMPARISON_ALWAYS;
        ok = ok && SUCCEEDED(g_dev->CreateSamplerState(&sd, &g_blur.smp));
        if (!ok) { BlurRelease(); g_blur.failed = true; return false; }
    }
    if (g_blur.w != w || g_blur.h != h) {
        BlurReleaseTextures();
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
        bool ok = true;
        for (int i = 0; i < 3 && ok; ++i) {
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (i ? D3D11_BIND_RENDER_TARGET : 0);
            ok = SUCCEEDED(g_dev->CreateTexture2D(&td, nullptr, &g_blur.tex[i]))
              && SUCCEEDED(g_dev->CreateShaderResourceView(g_blur.tex[i], nullptr, &g_blur.srv[i]))
              && (!i || SUCCEEDED(g_dev->CreateRenderTargetView(g_blur.tex[i], nullptr, &g_blur.rtv[i])));
        }
        if (!ok) { BlurReleaseTextures(); return false; }
        g_blur.w = w; g_blur.h = h;
    }
    return true;
}

// Runs inside ImGui_ImplDX11_RenderDrawData. It changes the pipeline freely; the
// ResetRenderState callback queued right after it puts ImGui's state back, and the
// render target (which ImGui doesn't set) is restored here.
static void BlurCallback(const ImDrawList*, const ImDrawCmd* cmd)
{
    const BlurJob& j = *(const BlurJob*)cmd->UserCallbackData;
    if (!g_blur.ps || g_blur.w != j.w || g_blur.h != j.h) return;
    ID3D11Texture2D* bb = nullptr;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&bb))) || !bb) return;
    D3D11_TEXTURE2D_DESC bd; bb->GetDesc(&bd);
    const int x0 = std::max(j.x, 0), y0 = std::max(j.y, 0);
    const int x1 = std::min(j.x + j.w, (int)bd.Width), y1 = std::min(j.y + j.h, (int)bd.Height);
    if (x1 > x0 && y1 > y0) {
        D3D11_BOX box{ (UINT)x0, (UINT)y0, 0, (UINT)x1, (UINT)y1, 1 };
        g_ctx->CopySubresourceRegion(g_blur.tex[0], 0, x0 - j.x, y0 - j.y, 0, bb, 0, &box);
    }
    bb->Release();

    D3D11_VIEWPORT vp{ 0, 0, (float)j.w, (float)j.h, 0, 1 };
    const D3D11_RECT all{ 0, 0, j.w, j.h };
    const float blend[4] = {};
    g_ctx->RSSetViewports(1, &vp);
    g_ctx->RSSetScissorRects(1, &all);
    g_ctx->RSSetState(nullptr);
    g_ctx->OMSetBlendState(nullptr, blend, 0xffffffff);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(g_blur.vs, nullptr, 0);
    g_ctx->PSSetShader(g_blur.ps, nullptr, 0);
    g_ctx->PSSetSamplers(0, 1, &g_blur.smp);
    g_ctx->PSSetConstantBuffers(0, 1, &g_blur.cb);
    ID3D11ShaderResourceView* none = nullptr;
    for (int pass = 0; pass < 2; ++pass) {
        D3D11_MAPPED_SUBRESOURCE m;
        if (SUCCEEDED(g_ctx->Map(g_blur.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            float* f = (float*)m.pData;
            f[0] = pass ? 0.f : 1.f / j.w; f[1] = pass ? 1.f / j.h : 0.f;
            f[2] = j.sigma; f[3] = std::ceil(j.sigma * 2.5f);
            g_ctx->Unmap(g_blur.cb, 0);
        }
        g_ctx->OMSetRenderTargets(1, &g_blur.rtv[pass + 1], nullptr);
        g_ctx->PSSetShaderResources(0, 1, &g_blur.srv[pass]);
        g_ctx->Draw(3, 0);
        g_ctx->PSSetShaderResources(0, 1, &none);   // it's the next pass's render target
    }
    g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
}

// Frosted glass inside a circle of radius r at c, for what's already been drawn behind it.
void BlurDisc(ImVec2 c, float r, float sigma)
{
    const int m = (int)std::ceil(sigma * 2.5f) + 2;   // the blur reaches this far past the disc
    BlurJob j;
    j.x = (int)std::floor(c.x - r) - m; j.y = (int)std::floor(c.y - r) - m;
    j.w = (int)std::ceil(2 * r) + 2 * m + 2; j.h = j.w;
    j.sigma = sigma;
    if (!BlurReady(j.w, j.h)) return;
    ImDrawList* dl = DL();
    dl->AddCallback(BlurCallback, &j, sizeof(j));
    dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
    const ImVec2 o((float)j.x, (float)j.y), sz((float)j.w, (float)j.h);
    dl->AddImageRounded((ImTextureID)(intptr_t)g_blur.srv[2], c - ImVec2(r, r), c + ImVec2(r, r),
        (c - ImVec2(r, r) - o) / sz, (c + ImVec2(r, r) - o) / sz, IM_COL32_WHITE, r);
}
