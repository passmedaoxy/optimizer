// page_tweaks.cpp: Tweaks page: presets strip and editor, categories, tweak rows.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: TWEAKS
// ============================================================

static char g_tw_search[64] = {};
int g_tw_view = 0;   // 0 While playing (the presets), 1 Always on
static int  g_tw_cat = -1;   // -1 all
void UiDevTweaksCat(int c) { g_tw_cat = c; }   // preview harness: --show twcat:<n>
std::string g_dev_keepmenu;   // preview harness: --show keepmenu:<key> opens that row's right-click menu
static double g_nudge_at = -10;   // a locked toggle was clicked: pulse the Duplicate button

// preset editor modal
enum PresetEdit { PE_None, PE_New, PE_Rename, PE_Duplicate };
static int  g_pe_kind = PE_None;
static bool g_pe_open_req = false;
static char g_pe_name[48] = {};
static int  g_pe_from = 1;          // "start from" index into g_presets (new)
static std::string g_pe_key;        // preset being renamed / duplicated
static std::string g_del_armed;     // two-click delete
static double g_del_armed_at = 0;

// App settings listed with the tweaks (auto-detection, on the Detection page) aren't part of a preset
bool IsTweak(const FeatInfo& f) { return f.how != fw::How::Setting; }

static bool FeatMatches(const FeatInfo& f)
{
    if (!IsTweak(f)) return false;
    if (g_tw_cat >= 0 && f.cat != g_tw_cat) return false;
    if (!g_tw_search[0]) return true;
    std::string q = Lower(g_tw_search);
    return Lower(f.name).find(q) != std::string::npos || Lower(f.desc).find(q) != std::string::npos ||
        std::string(f.key).find(q) != std::string::npos;
}

// Tweaks this PC can't use (the engine decides: too few cores, single-die CPU ...).
// They show locked and off everywhere, with the reason, and the engine never applies them.
const char* BlockedWhy(const std::string& key)
{
    static std::map<std::string, std::string> blocked;
    static bool loaded = false;
    static unsigned epoch = 0;
    if (!loaded || epoch != bridge::config_epoch()) {   // `dev hw` (Dev build) changes them
        loaded = true;
        epoch = bridge::config_epoch();
        blocked.clear();
        std::vector<std::pair<std::string, std::string>> v;
        bridge::blocked_tweaks(v);
        for (auto& kv : v) blocked[kv.first] = kv.second;
    }
    auto it = blocked.find(key);
    return it == blocked.end() ? nullptr : it->second.c_str();
}

// Always on's items, shared by the Always on view and the While playing tweaks that can be kept on
// (3.4: a tweak's "Keep on" switch is its Always on item, so the two pages can't disagree). Read
// from the bridge every 2 s (not while it's busy changing one), or when the files change.
static std::vector<UiAlways> g_always;

// A Keep on change is made in the background: what to say once it's known how it went
struct AlwaysWait { std::string key, done; bool on = false; double at = 0; };
static AlwaysWait g_always_wait;

static void SetAlways(UiAlways& a, bool on, const std::string& done)
{
    a.on = on;
    a.problem.clear();
    bridge::set_always_on(a.key, on);
    g_always_wait = { a.key, done, on, Now() };
}

static void RefreshAlways()
{
    if (!g_always_wait.key.empty()) {
        if (bridge::busy()) WantSlowFrames(0.2);
        else {
            const AlwaysWait w = g_always_wait;
            g_always_wait = {};
            bridge::always_on(g_always);
            for (const UiAlways& a : g_always)
                if (a.key == w.key && Now() - w.at < 20.0) {
                    if (a.on == w.on) Notice(w.done);
                    else Notice(a.name + " couldn't be turned " + (w.on ? "on" : "off"), true);
                }
        }
    }
    static unsigned epoch = ~0u;
    static double at = -10;
    if (epoch != bridge::config_epoch() || (Now() - at > 2.0 && !bridge::busy())) {
        epoch = bridge::config_epoch();
        at = Now();
        bridge::always_on(g_always);
    }
}

static UiAlways* AlwaysItem(const char* key)
{
    if (!key) return nullptr;
    for (UiAlways& a : g_always) if (a.key == key) return &a;
    return nullptr;
}

static void HardwareNote(const FeatInfo& f, std::string& note, ImU32& col)
{
    std::string k = f.key;
    if (const char* why = BlockedWhy(k)) { note = why; col = P.text3; }
    else if (const UiAlways* a = AlwaysItem(f.keep); a && a->on) { note = "Kept on"; col = P.accent; }
    else if (k == "ram_cleaner") { note = "Can cause stutter"; col = P.warn; }
}

std::set<std::string> g_tw_open;   // tweak rows opened to show what they do

// The panel under an opened tweak row: the full description (when the row had to
// cut it off), what it does for performance, and the trade-off. Returns its height;
// draws only when `draw` (alpha fades it in while the row expands).
static float TweakDetail(const FeatInfo& f, ImVec2 p, float wrap, bool clipped, bool draw, float alpha = 1.f)
{
    ImDrawList* dl = DL();
    float y = p.y + 4 * S;
    auto para = [&](ImFont* font, float px, ImU32 col, const char* text) {
        const ImVec2 sz = font->CalcTextSizeA(px * FS(), FLT_MAX, wrap, text);
        if (draw) dl->AddText(font, px * FS(), ImVec2(p.x, y), Alpha(col, alpha), text, nullptr, wrap);
        y += sz.y;
    };
    if (clipped) { para(Body(), 11.5f, P.text2, f.desc); y += 10 * S; }
    para(Semi(), 11, P.accent, "What it does for performance");
    y += 5 * S;
    para(Body(), 12, P.text2, f.perf);
    if (f.cost && f.cost[0]) {
        y += 9 * S;
        para(Semi(), 11, P.text3, "Trade-off");
        y += 4 * S;
        para(Body(), 11.5f, P.text3, f.cost);
    }
    if (f.keep) {   // a PC tweak that can be kept on, game or not: done with a right-click on the row
        const UiAlways* a = AlwaysItem(f.keep);
        const std::string twin = a ? "\"" + a->name + "\"" : std::string("its setting");
        const std::string body = a && a->on
            ? "Kept on: it stays on all the time, game or not, until you turn it off. Right-click the tweak to stop, or use " + twin + " under Keep on."
            : "Right-click the tweak to keep it on all the time, game or not. It's the same as " + twin + " under Keep on.";
        y += 9 * S;
        para(Semi(), 11, P.accent, "Keep on");
        y += 4 * S;
        para(Body(), 11.5f, P.text3, body.c_str());
    }
    return y - p.y + 22 * S;
}

// Keeps a tweak on, game or not, or stops: its Keep on item, exactly as the Keep on view does
static void SetKept(const FeatInfo& f, UiAlways& a, bool on)
{
    SetAlways(a, on, on ? std::string(f.name) + " is kept on, game or not" : std::string(f.name) + " isn't kept on any more: your original settings are back");
}

// A keepable tweak's right-click menu (opened by CategoryCard, inside the row's ID)
static void KeepMenu(const FeatInfo& f)
{
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6 * S, 6 * S));
    if (ImGui::BeginPopup("##keepmenu")) {
        PopIn pop(0.16f);
        UiAlways* a = AlwaysItem(f.keep);
        const bool kept = a && a->on;
        const bool can = a && a->available && !bridge::busy();
        ImGui::PushFont(Body(), 11);   // which tweak this is about
        ImGui::PushStyleColor(ImGuiCol_Text, P.v_text3);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 8 * S);
        ImGui::TextUnformatted(f.name);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::PushFont(Body(), 12.5f);
        if (ImGui::Selectable(kept ? "Stop keeping it on" : "Keep on, game or not", false,
                              can ? 0 : ImGuiSelectableFlags_Disabled, ImVec2(200 * S, 26 * S)) && a)
            SetKept(f, *a, !kept);
        ImGui::PopFont();
        if (a && !a->available) Txt(Body(), 11, ImGui::GetCursorScreenPos() + ImVec2(8 * S, 2 * S), P.text3, "Not available on this PC");
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar();
}

// Draws one category card at (x, y) with width w. Returns its height.
// Clicking a row toggles it (unless the preset is built in); clicking its
// description opens the row to explain what the tweak does.
static float CategoryCard(int cat, float x, float y, float w, bool locked)
{
    std::vector<const FeatInfo*> rows;
    for (auto& f : FEATS) if (f.cat == cat && FeatMatches(f)) rows.push_back(&f);
    if (rows.empty()) return 0;
    const float rh = 50 * S * D(), hh = 42 * S;
    const float cap_w = w - 32 * S - 60 * S;          // caption width before it gets cut off
    const float wrap = w - 44 * S;                    // detail text width (panel inset + padding)
    // row heights first (the card is drawn behind them): each opened row eases open
    std::vector<float> full(rows.size()), ext(rows.size());
    float h = hh + 4 * S;
    for (size_t i = 0; i < rows.size(); ++i) {
        const FeatInfo& f = *rows[i];
        ImGui::PushID(f.key);
        const bool clipped = TextSize(Body(), 11, f.desc).x > cap_w;
        full[i] = TweakDetail(f, ImVec2(), wrap, clipped, false);
        ext[i] = Ease(ImGui::GetID("##exp"), g_tw_open.count(f.key) ? full[i] : 0.f, 16.f);
        ImGui::PopID();
        h += rh + ext[i];
    }
    Card(ImVec2(x, y), ImVec2(x + w, y + h));
    int on = 0;
    for (auto* f : rows) on += FeatOn(f->key) && !BlockedWhy(f->key) ? 1 : 0;
    DrawIcon(CAT_ICONS[cat], ImVec2(x + 24 * S, y + hh * 0.5f), 15, P.text2);
    Txt(Semi(), 12.5f, ImVec2(x + 38 * S, y + (hh - TextSize(Semi(), 12.5f, "A").y) * 0.5f), P.text, CAT_NAMES[cat]);
    std::string cnt = std::to_string(on) + " / " + std::to_string(rows.size());
    ImVec2 cs = TextSize(Body(), 11, cnt.c_str());
    Txt(Body(), 11, ImVec2(x + w - 16 * S - cs.x, y + (hh - cs.y) * 0.5f), P.text3, cnt.c_str());
    DL()->AddLine(ImVec2(x + 16 * S, y + hh), ImVec2(x + w - 16 * S, y + hh), P.line_soft, 1.f);
    float ry = y + hh;
    RowTextW = cap_w;
    for (size_t i = 0; i < rows.size(); ++i) {
        const FeatInfo& f = *rows[i];
        const bool last = i + 1 == rows.size();
        const char* why = BlockedWhy(f.key);   // not for this PC: shown off and locked
        bool v = FeatOn(f.key) && !why;
        ImGui::PushID(f.key);
        const bool open = g_tw_open.count(f.key) > 0;
        const bool clipped = TextSize(Body(), 11, f.desc).x > cap_w;

        // whole row toggles; the description (drawn on top, submitted later) opens details
        bool hov;
        const ImVec2 ra(x + 6 * S, ry + 3 * S), rb(x + w - 6 * S, ry + rh - 3 * S);
        ImGui::SetNextItemAllowOverlap();
        const bool clicked = Hit("##row", ra, rb - ra, &hov);
        const ImVec2 ls = TextSize(Body(), 12.5f, f.name), ds = TextSize(Body(), 11, f.desc);
        const float ty = ry + rh * 0.5f - (ls.y + 3 * S + ds.y) * 0.5f;
        const ImVec2 cap(x + 16 * S, ty + ls.y + 3 * S);
        const float cap_vis = std::min(ds.x, cap_w);
        bool dhov;
        const bool dclick = Hit("##desc", cap - ImVec2(4 * S, 3 * S), ImVec2(cap_vis + 26 * S, ds.y + 6 * S), &dhov);
        if (dhov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        Tip(open ? "Click to hide the details"
                 : f.keep ? "Click to see what this does for performance. Right-click to keep it on, game or not"
                          : "Click to see what this does for performance");
        if (dclick) { if (open) g_tw_open.erase(f.key); else g_tw_open.insert(f.key); }

        const float ht = HoverT("##h", hov && !dhov);
        const float dt = HoverT("##dh", dhov || open);
        const ImGuiID tid = ImGui::GetID("##t");
        if (clicked) {
            if (why) { g_shake_id = tid; g_shake_at = ATime(); Notice(std::string("Not available on this PC: ") + why); }
            else if (locked) { g_shake_id = tid; g_shake_at = ATime(); g_nudge_at = ATime(); }
            else { v = !v; SetFeat(f.key, v); }
        }
        // right-click: keep it on, game or not (the tweaks that can be: the same as their Keep on item)
        if (f.keep && (((hov || dhov) && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) || g_dev_keepmenu == f.key)) {
            ImGui::OpenPopup("##keepmenu");
            g_dev_keepmenu.clear();
        }
        if (f.keep) KeepMenu(f);
        if (ht > 0.01f) DL()->AddRectFilled(ra, rb, Alpha(P.surf2, (locked || why ? 0.35f : 0.7f) * ht), Rad(9));
        std::string note; ImU32 ncol = 0;
        HardwareNote(f, note, ncol);
        const float lt = HoverT("##on", v, 16.f);   // label brightens as the tweak turns on
        RowCapCol = LerpCol(P.text3, P.text2, dt);
        ImVec2 edge = Row(ImVec2(x + 16 * S, ry), w - 32 * S, rh, f.name, f.desc, true,
            LerpCol(P.text2, P.text, lt), note.empty() ? nullptr : note.c_str(), ncol);
        RowCapCol = 0;
        if (dt > 0.01f)   // chevron: "there's more here"
            DrawIcon(open ? I_ChevronUp : I_ChevronDown, ImVec2(cap.x + cap_vis + 10 * S, cap.y + ds.y * 0.5f + 0.5f * S),
                11, Alpha(P.text2, dt));
        ToggleVisual(tid, ImVec2(edge.x - 38 * S, edge.y - 11 * S), v, ht, locked || why);

        // details panel, clipped to the part that has opened so far
        if (ext[i] > 0.5f) {
            const ImVec2 da(x + 10 * S, ry + rh - 2 * S), db(x + w - 10 * S, ry + rh + ext[i] - 8 * S);
            if (Hit("##detail", da, db - da)) g_tw_open.erase(f.key);   // click it again to fold it away
            DL()->PushClipRect(ImVec2(x, ry + rh - 3 * S), ImVec2(x + w, ry + rh + ext[i]), true);
            DL()->AddRectFilled(da, ImVec2(db.x, ry + rh + full[i] - 8 * S), Alpha(P.bg, 0.45f), Rad(10));
            TweakDetail(f, ImVec2(x + 22 * S, ry + rh + 8 * S), wrap, clipped, true,
                std::clamp(ext[i] / std::max(full[i], 1.f), 0.f, 1.f));
            DL()->PopClipRect();
        }
        if (!last) DL()->AddLine(ImVec2(x + 16 * S, ry + rh + ext[i]), ImVec2(x + w - 16 * S, ry + rh + ext[i]), P.line_soft, 1.f);
        ImGui::PopID();
        ry += rh + ext[i];
    }
    RowTextW = 0;
    return h;
}

static int PresetIndex(const std::string& key)
{
    for (int i = 0; i < (int)g_presets.size(); ++i) if (g_presets[i].key == key) return i;
    return 1;
}

static void OpenPresetEditor(int kind, const UiPreset* src)
{
    g_pe_kind = kind;
    g_pe_open_req = true;
    g_pe_key = src ? src->key : "";
    g_pe_from = src ? PresetIndex(src->key) : 1;
    std::string nm = kind == PE_Rename && src ? src->name : kind == PE_Duplicate && src ? src->name + " copy" : "";
    snprintf(g_pe_name, sizeof(g_pe_name), "%s", nm.c_str());
}

// Preset cards: Safe / Balanced / Aggressive, your own presets, then "New preset".
static float PresetStrip(ImVec2 o, float W)
{
    const UiPreset* act = ActivePreset();
    const int n = (int)g_presets.size() + 1;
    const float gap = 10 * S, ch = 62 * S * D();
    const int total = std::max(1, g_st.total_features);
    // One row when it fits (the "New preset" card is narrower), otherwise a wrapping grid.
    const float new_w = 128 * S;
    const float row_w = (W - new_w - gap * (n - 1)) / (n - 1);
    const bool one_row = row_w >= 124 * S;
    const int cols = one_row ? n : std::clamp((int)((W + gap) / (150 * S + gap)), 1, n);
    const float grid_w = (W - gap * (cols - 1)) / cols;
    for (int i = 0; i < n; ++i) {
        const float cw = one_row ? (i == n - 1 ? new_w : row_w) : grid_w;
        const float ax = one_row ? o.x + i * (row_w + gap) : o.x + (i % cols) * (grid_w + gap);
        const ImVec2 a(ax, o.y + (one_row ? 0 : (i / cols) * (ch + gap))), b(a.x + cw, a.y + ch);
        ImGui::PushID(i);
        bool hov;
        const bool clicked = Hit("##pc", a, b - a, &hov);
        const float ht = HoverT("##h", hov);
        if (i == n - 1) {   // new preset
            ImGui::PopID();
            Tip("Make your own preset, starting from any existing one");
            if (clicked) OpenPresetEditor(PE_New, act);
            DL()->AddRectFilled(a, b, LerpCol(Alpha(P.surf, 0.f), P.surf, ht), Rad(14));
            DL()->AddRect(a, b, LerpCol(P.line_soft, P.line, ht), Rad(14), 0, 1.f);
            const char* t = cw < 150 * S ? "New" : "New preset";
            ImVec2 ts = TextSize(Body(), 12.5f, t);
            const float tx = a.x + (cw - ts.x - 22 * S) * 0.5f;
            DrawIcon(I_Plus, ImVec2(tx + 7 * S, (a.y + b.y) * 0.5f), 14, LerpCol(P.text3, P.accent, ht));
            Txt(Body(), 12.5f, ImVec2(tx + 22 * S, (a.y + b.y - ts.y) * 0.5f), LerpCol(P.text2, P.text, ht), t);
            continue;
        }
        const UiPreset& p = g_presets[i];
        const bool on = act && act->key == p.key;
        const float ot = HoverT("##o", on, 16.f);
        ImGui::PopID();
        Tip(p.builtin ? (p.description + ". Built in, so it can't be edited; duplicate it to change tweaks.").c_str()
                      : "Your preset. Select it, then flip tweaks below; changes save instantly.");
        if (clicked && !on) SelectPreset(p.key);
        DL()->AddRectFilled(a, b, LerpCol(LerpCol(P.surf, P.surf2, ht * 0.7f), P.surf2, ot), Rad(14));
        DL()->AddRect(a, b, LerpCol(P.line_soft, P.accent, ot), Rad(14), 0, 1.f + 0.5f * ot);
        const int mi = ModeIndex(p.key);
        const ImU32 dot = mi >= 0 ? MODE_DOTS[mi] : P.accent;
        DL()->AddCircleFilled(ImVec2(a.x + 18 * S, a.y + 22 * S * D()), 3.5f * S, dot);
        TxtClip(Semi(), 13, ImVec2(a.x + 30 * S, a.y + 14 * S * D()), P.text, p.name, cw - 58 * S);
        std::string sub = std::to_string(PresetOnCount(p)) + " of " + std::to_string(total) + " on";
        Txt(Body(), 11, ImVec2(a.x + 18 * S, b.y - 24 * S * D()), P.text3, sub.c_str());
        if (p.builtin) DrawIcon(I_Lock, ImVec2(b.x - 18 * S, a.y + 22 * S * D()), 12, P.text3);
        else DrawIcon(I_Pencil, ImVec2(b.x - 18 * S, a.y + 22 * S * D()), 12, P.text3);
    }
    const int rows = (n + cols - 1) / cols;
    return rows * ch + (rows - 1) * gap;
}

static void ExportPreset(const UiPreset* p)
{
    if (!p) return;
    // The suggested file name: characters Windows doesn't allow in a name (a preset called
    // "CS2: comp", or a shared one with slashes in it) become _, so it's always just a file name
    std::wstring file = Wide(p->name);
    for (wchar_t& c : file) if (c < 32 || wcschr(L"\\/:*?\"<>|", c)) c = L'_';
    const std::wstring path = PresetFileDialog(true, file + L".optpreset");
    if (path.empty()) return;
    std::string err;
    if (bridge::export_preset(p->key, path, err)) Notice("Saved " + FileNameOf(path));
    else Notice(err, true);
}

// The bar under the cards: what you can do with the selected preset.
bool g_rec_why = false;   // the Recommended preset's reasons are showing

// Under the preset bar while Recommended is selected: what it found, and why each change
static float RecommendedWhy(ImVec2 o, float W)
{
    static std::string summary;
    static std::vector<std::string> reasons;
    if (reasons.empty()) bridge::recommended(summary, reasons);
    const float pad = 18 * S, lh = 6 * S, wrap = W - 2 * pad - 14 * S;
    float h = 14 * S + TextSize(Semi(), 12, "A").y + 10 * S;
    for (auto& r : reasons) h += Body()->CalcTextSizeA(11.5f * FS(), FLT_MAX, wrap, r.c_str()).y + lh;
    h += 8 * S;
    Card(o, o + ImVec2(W, h), Alpha(P.surf, 0.6f));
    float y = o.y + 14 * S;
    Txt(Semi(), 12, ImVec2(o.x + pad, y), P.text, ("Made for this PC: " + summary).c_str());
    y += TextSize(Semi(), 12, "A").y + 10 * S;
    for (auto& r : reasons) {
        DL()->AddCircleFilled(ImVec2(o.x + pad + 3 * S, y + TextSize(Body(), 11.5f, "A").y * 0.5f), 2.5f * S, MODE_DOTS[0]);
        DL()->AddText(Body(), 11.5f * FS(), ImVec2(o.x + pad + 14 * S, y), P.text2, r.c_str(), nullptr, wrap);
        y += Body()->CalcTextSizeA(11.5f * FS(), FLT_MAX, wrap, r.c_str()).y + lh;
    }
    return h;
}

static float PresetBar(ImVec2 o, float W)
{
    const UiPreset* act = ActivePreset();
    if (!act) return 0;
    const float h = 50 * S;
    const ImVec2 a(o.x, o.y), b(o.x + W, o.y + h);
    Card(a, b, Alpha(P.surf, 0.6f));
    const float cy = a.y + h * 0.5f;
    const float bh = 34 * S;
    float x = b.x - 8 * S;
    const bool rec = act->key == "recommended";
    if (act->builtin) {
        DrawIcon(rec ? I_Zap : I_Lock, ImVec2(a.x + 22 * S, cy), 15, rec ? MODE_DOTS[0] : P.text3);
        std::string msg = rec ? std::string("Picked for your PC's hardware. Duplicate it to change anything.")
                              : act->name + " is built in and can't be edited. Duplicate it to make your own.";
        const float dw = BtnWidth("Duplicate", I_Copy, nullptr, 12.5f);
        const float ww = rec ? BtnWidth(g_rec_why ? "Hide why" : "Why?", I_None, nullptr, 12.5f) + 8 * S : 0;
        TxtClip(Body(), 12, ImVec2(a.x + 40 * S, cy - TextSize(Body(), 12, "A").y * 0.5f), P.text2, msg,
            W - dw - BtnWidth("Export", I_Download, nullptr, 12.5f) - ww - 80 * S);
        x -= dw;
        const ImVec2 bp(x, cy - bh * 0.5f);
        // nudge: someone tried to flip a locked toggle; point them at the way out
        const float nt = (float)(ATime() - g_nudge_at);
        if (nt < 0.9f && Anim()) {
            const float e = EaseOutCubic(nt / 0.9f);
            const float grow = e * 10 * S;
            DL()->AddRect(bp - ImVec2(grow, grow), bp + ImVec2(dw, bh) + ImVec2(grow, grow),
                Alpha(P.accent, 0.6f * (1.f - e)), Rad(10) + grow, 0, 2.f * S);
            WantFrames(0.05);
        }
        if (Btn("##dup", bp, bh, "Duplicate", B_Accent, I_Copy, nullptr, dw, 12.5f)) OpenPresetEditor(PE_Duplicate, act);
        Tip("Copies this preset into a new one you can edit, and selects it");
        const float ew = BtnWidth("Export", I_Download, nullptr, 12.5f);
        if (Btn("##exp", ImVec2(x - 8 * S - ew, cy - bh * 0.5f), bh, "Export", B_Ghost, I_Download, nullptr, ew, 12.5f)) ExportPreset(act);
        Tip("Save this preset as a file to share");
        if (rec) {
            const char* wl = g_rec_why ? "Hide why" : "Why?";
            const float wbw = BtnWidth(wl, I_None, nullptr, 12.5f);
            if (Btn("##why", ImVec2(x - 16 * S - ew - wbw, cy - bh * 0.5f), bh, wl, B_Secondary, I_None, nullptr, wbw, 12.5f))
                g_rec_why = !g_rec_why;
            Tip("What Optimizer found on this PC, and why each tweak is on or off");
            if (g_rec_why) return h + 10 * S + RecommendedWhy(ImVec2(o.x, o.y + h + 10 * S), W);
        }
    }
    else {
        DrawIcon(I_Pencil, ImVec2(a.x + 22 * S, cy), 14, P.accent);
        const float nx = a.x + 40 * S;
        ImVec2 ns = TextSize(Semi(), 12.5f, act->name.c_str());
        Txt(Semi(), 12.5f, ImVec2(nx, cy - ns.y * 0.5f), P.text, act->name.c_str());
        Txt(Body(), 11.5f, ImVec2(nx + ns.x + 10 * S, cy - TextSize(Body(), 11.5f, "A").y * 0.5f), P.text3,
            "Your preset. Changes save as you make them.");
        if (Now() - g_del_armed_at > 4) g_del_armed.clear();
        const bool armed = g_del_armed == act->key;
        const char* dl = armed ? "Really delete?" : "Delete";
        float w = BtnWidth(dl, armed ? I_None : I_Trash, nullptr, 12.5f); x -= w;
        if (Btn("##del", ImVec2(x, cy - bh * 0.5f), bh, dl, armed ? B_Danger : B_Ghost, armed ? I_None : I_Trash, nullptr, w, 12.5f)) {
            if (armed) {
                bridge::delete_preset(act->key);
                g_del_armed.clear();
                bridge::presets(g_presets); g_presets_at = ImGui::GetTime();
                bridge::status(g_st); g_st_at = ImGui::GetTime();
                return h;
            }
            g_del_armed = act->key; g_del_armed_at = Now();
        }
        w = BtnWidth("Export", I_Download, nullptr, 12.5f); x -= w + 8 * S;
        if (Btn("##exp", ImVec2(x, cy - bh * 0.5f), bh, "Export", B_Secondary, I_Download, nullptr, w, 12.5f)) ExportPreset(act);
        Tip("Save this preset as a file to share");
        w = BtnWidth("Duplicate", I_Copy, nullptr, 12.5f); x -= w + 8 * S;
        if (Btn("##dup", ImVec2(x, cy - bh * 0.5f), bh, "Duplicate", B_Secondary, I_Copy, nullptr, w, 12.5f)) OpenPresetEditor(PE_Duplicate, act);
        Tip("Copies this preset into a new one and selects it");
        w = BtnWidth("Rename", I_None, nullptr, 12.5f); x -= w + 8 * S;
        if (Btn("##ren", ImVec2(x, cy - bh * 0.5f), bh, "Rename", B_Secondary, I_None, nullptr, w, 12.5f)) OpenPresetEditor(PE_Rename, act);
    }
    return h;
}

static void PresetEditorModal()
{
    if (g_pe_open_req) { ImGui::OpenPopup("##preset"); g_pe_open_req = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(420 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##preset", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        const char* title = g_pe_kind == PE_Rename ? "Rename preset" : g_pe_kind == PE_Duplicate ? "Duplicate preset" : "New preset";
        Txt(Semi(), 15, p, P.text, title);
        p.y += 34 * S;
        Label(p, "Name"); p.y += 18 * S;
        ImGui::SetCursorScreenPos(p);
        ImGui::PushFont(Body(), 12.5f);
        ImGui::SetNextItemWidth(w);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        bool enter = ImGui::InputTextWithHint("##pn", "Like Streaming or Competitive", g_pe_name, sizeof(g_pe_name),
            ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopFont();
        p.y += 40 * S;
        if (g_pe_kind == PE_New) {
            Label(p, "Start from"); p.y += 18 * S;
            std::vector<const char*> names;
            for (auto& ps : g_presets) names.push_back(ps.name.c_str());
            Dropdown("##pf", p, w, 34 * S, names.data(), (int)names.size(), &g_pe_from);
            p.y += 44 * S;
            Txt(Body(), 11.5f, p, P.text3, "Your new preset becomes the active one.");
            p.y += 26 * S;
        }
        else if (g_pe_kind == PE_Duplicate) {
            std::string s = "Copies every tweak from " + PresetName(g_pe_key) + " and selects the copy.";
            Txt(Body(), 11.5f, p, P.text3, s.c_str());
            p.y += 26 * S;
        }
        std::string nm = g_pe_name;
        while (!nm.empty() && isspace((unsigned char)nm.back())) nm.pop_back();
        while (!nm.empty() && isspace((unsigned char)nm.front())) nm.erase(nm.begin());
        const bool ok = !nm.empty();
        const char* go = g_pe_kind == PE_Rename ? "Save" : "Create";
        float gw = BtnWidth(go, I_None, nullptr);
        if ((Btn("##go", ImVec2(p.x + w - gw, p.y), 38 * S, go, ok ? B_Accent : B_Ghost) || enter) && ok) {
            if (g_pe_kind == PE_Rename) {
                if (const UiPreset* src = FindPreset(g_pe_key)) bridge::save_preset(src->key, nm, src->features);
            }
            else {
                const UiPreset* src = g_pe_kind == PE_New
                    ? (g_pe_from >= 0 && g_pe_from < (int)g_presets.size() ? &g_presets[g_pe_from] : nullptr)
                    : FindPreset(g_pe_key);
                const std::string key = bridge::save_preset("", nm, src ? src->features : UiFlags{});
                if (!key.empty()) SelectPreset(key);
            }
            bridge::presets(g_presets);
            g_presets_at = ImGui::GetTime();
            ImGui::CloseCurrentPopup();
        }
        float cw = BtnWidth("Cancel", I_None, nullptr);
        if (Btn("##cn", ImVec2(p.x + w - gw - 10 * S - cw, p.y), 38 * S, "Cancel", B_Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape))
            ImGui::CloseCurrentPopup();
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

// ---- Always on: settings that stay on, game or not, until turned off ----
// Wrapped text helper: draws (or just measures) and returns the height
static float WrapText(ImFont* font, float px, ImVec2 p, float wrap, ImU32 col, const std::string& s, bool draw)
{
    const ImVec2 sz = font->CalcTextSizeA(px * FS(), FLT_MAX, wrap, s.c_str());
    if (draw) DL()->AddText(font, px * FS(), p, col, s.c_str(), nullptr, wrap);
    return sz.y;
}

// One group's card: its rows, each a whole-row toggle. Returns its height.
static float AlwaysCard(std::vector<UiAlways>& list, int group, const char* title, Icon icon, ImVec2 o, float W,
                        bool session, bool busy)
{
    std::vector<int> rows;
    for (int i = 0; i < (int)list.size(); ++i) if (list[i].group == group) rows.push_back(i);
    if (rows.empty()) return 0;
    const float pad = 16 * S, hh = 42 * S, tog_w = 60 * S, text_w = W - 2 * pad - tog_w;
    std::vector<float> rh(rows.size());
    float h = hh;
    for (size_t r = 0; r < rows.size(); ++r) {
        const UiAlways& a = list[rows[r]];
        float th = TextSize(Semi(), 12.5f, a.name.c_str()).y + 4 * S + WrapText(Body(), 11, ImVec2(), text_w, 0, a.desc, false);
        const std::string& note = a.problem.empty() ? a.note : a.problem;
        if (!note.empty()) th += 4 * S + WrapText(Body(), 10.5f, ImVec2(), text_w, 0, note, false);
        if (!a.available) th += 4 * S + TextSize(Body(), 10.5f, "A").y;
        rh[r] = std::max(56 * S, th + 22 * S);
        h += rh[r];
    }
    Card(o, o + ImVec2(W, h));
    int on = 0;
    for (int i : rows) on += list[i].on ? 1 : 0;
    DrawIcon(icon, ImVec2(o.x + 24 * S, o.y + hh * 0.5f), 15, P.text2);
    Txt(Semi(), 12.5f, ImVec2(o.x + 38 * S, o.y + (hh - TextSize(Semi(), 12.5f, "A").y) * 0.5f), P.text, title);
    const std::string cnt = std::to_string(on) + " / " + std::to_string(rows.size());
    const ImVec2 cs = TextSize(Body(), 11, cnt.c_str());
    Txt(Body(), 11, ImVec2(o.x + W - pad - cs.x, o.y + (hh - cs.y) * 0.5f), P.text3, cnt.c_str());
    DL()->AddLine(ImVec2(o.x + pad, o.y + hh), ImVec2(o.x + W - pad, o.y + hh), P.line_soft, 1.f);

    float ry = o.y + hh;
    for (size_t r = 0; r < rows.size(); ++r) {
        UiAlways& a = list[rows[r]];
        ImGui::PushID(a.key.c_str());
        const bool locked = session || busy || !a.available;
        bool hov;
        const ImVec2 ra(o.x + 6 * S, ry + 3 * S), rb(o.x + W - 6 * S, ry + rh[r] - 3 * S);
        const bool clicked = Hit("##row", ra, rb - ra, &hov);
        const float ht = HoverT("##h", hov);
        const ImGuiID tid = ImGui::GetID("##t");
        if (clicked) {
            if (locked) {
                g_shake_id = tid; g_shake_at = ATime();
                if (session) Notice("Keep on can change once your game closes");
                else if (!a.available) Notice("Not available on this PC");
            }
            else SetAlways(a, !a.on, a.name + (a.on ? " is off: your original settings are back" : " is on, and stays on"));
        }
        if (ht > 0.01f) DL()->AddRectFilled(ra, rb, Alpha(P.surf2, (locked ? 0.35f : 0.7f) * ht), Rad(9));
        const float lt = HoverT("##on", a.on, 16.f);
        float ty = ry + 11 * S;
        Txt(Semi(), 12.5f, ImVec2(o.x + pad, ty), LerpCol(P.text2, P.text, lt), a.name.c_str());
        ty += TextSize(Semi(), 12.5f, a.name.c_str()).y + 4 * S;
        ty += WrapText(Body(), 11, ImVec2(o.x + pad, ty), text_w, P.text3, a.desc, true);
        const std::string& note = a.problem.empty() ? a.note : a.problem;
        if (!note.empty()) { ty += 4 * S; ty += WrapText(Body(), 10.5f, ImVec2(o.x + pad, ty), text_w, a.problem.empty() ? P.warn : P.danger, note, true); }
        if (!a.available) { ty += 4 * S; Txt(Body(), 10.5f, ImVec2(o.x + pad, ty), P.text3, "Not available on this PC"); }
        ToggleVisual(tid, ImVec2(o.x + W - pad - 38 * S, ry + rh[r] * 0.5f - 11 * S), a.on, ht, locked);
        if (r + 1 < rows.size()) DL()->AddLine(ImVec2(o.x + pad, ry + rh[r]), ImVec2(o.x + W - pad, ry + rh[r]), P.line_soft, 1.f);
        ImGui::PopID();
        ry += rh[r];
    }
    return h;
}

static float AlwaysOnView(ImVec2 o, float W)
{
    RefreshAlways();
    std::vector<UiAlways>& list = g_always;
    const bool session = bridge::always_on_locked();
    const bool busy = bridge::busy();
    const float y0 = o.y;
    float y = o.y;

    // what this is, in two sentences
    y += WrapText(Body(), 12, ImVec2(o.x, y), W, P.text2,
        "Unlike the presets, these don't wait for a game, and a few In game tweaks can be kept on too: right-click them there. Optimizer saves what each one changes first, so turning it off, "
        "or uninstalling, puts your PC back exactly.", true) + 14 * S;
    if (session)
        y += WrapText(Body(), 12, ImVec2(o.x, y), W, P.warn,
            "A game is being optimized right now. Keep on can change again once it closes.", true) + 12 * S;

    // Performance and Gaming on the left, Windows clean-up on the right; one column when narrow
    const float gap = 14 * S;
    float end_y;
    if (W >= 760 * S) {
        const float colw = (W - gap) * 0.5f;
        float ly = y, ry = y;
        float h = AlwaysCard(list, 0, "Performance", I_Zap, ImVec2(o.x, ly), colw, session, busy);
        if (h > 0) ly += h + gap;
        h = AlwaysCard(list, 1, "Gaming", I_Gamepad, ImVec2(o.x, ly), colw, session, busy);
        if (h > 0) ly += h + gap;
        h = AlwaysCard(list, 2, "Windows clean-up", I_Shield, ImVec2(o.x + colw + gap, ry), colw, session, busy);
        if (h > 0) ry += h + gap;
        end_y = std::max(ly, ry) - gap;
    }
    else {
        float cy = y;
        const char* titles[] = { "Performance", "Gaming", "Windows clean-up" };
        const Icon icons[] = { I_Zap, I_Gamepad, I_Shield };
        for (int g = 0; g < 3; ++g) {
            const float h = AlwaysCard(list, g, titles[g], icons[g], ImVec2(o.x, cy), W, session, busy);
            if (h > 0) cy += h + gap;
        }
        end_y = cy - gap;
    }
    return end_y - y0;
}

void PageTweaks(ImVec2 o, float W)
{
    RefreshAlways();   // both views: the While playing rows show and change their Keep on switch
    static const char* const views[] = { "In game", "Keep on" };
    if (g_tw_view == 1) {
        PageHeader(o, "Tweaks", "Changes for your whole PC that stay until you turn them off, game or not.");
        float y = o.y + 60 * S * D();
        Segmented("##twview", ImVec2(o.x, y), 300 * S, 36 * S, views, 2, &g_tw_view);
        y += 36 * S + 16 * S * D();
        const float h = AlwaysOnView(ImVec2(o.x, y), W);
        ImGui::SetCursorScreenPos(ImVec2(o.x, y + h));
        ImGui::Dummy(ImVec2(1, 8 * S));
        return;
    }
    const UiPreset* act = ActivePreset();
    const bool locked = !act || act->builtin;
    int total = 0, on = 0;
    for (auto& f : FEATS) if (IsTweak(f)) { ++total; on += FeatOn(f.key) ? 1 : 0; }
    std::string sub = std::to_string(on) + " of " + std::to_string(total) + " tweaks on in " +
        (act ? act->name : std::string("Balanced")) + ". Changes apply to the next game.";
    PageHeader(o, "Tweaks", sub.c_str());

    // import a preset file (next to the search box)
    {
        const float iw = BtnWidth("Import", I_Upload, nullptr, 12);
        if (Btn("##imp", ImVec2(o.x + W - 230 * S - 8 * S - iw, o.y + 2 * S), 38 * S, "Import", B_Ghost, I_Upload, nullptr, iw, 12)) {
            const std::wstring path = PresetFileDialog(false);
            if (!path.empty()) {
                std::string err;
                const std::string key = bridge::import_preset(path, err);
                if (!key.empty()) {
                    bridge::presets(g_presets); g_presets_at = ImGui::GetTime();
                    SelectPreset(key);
                    Notice("Imported " + PresetName(key));
                }
                else Notice(err, true);
            }
        }
        Tip("Add a preset someone shared with you (.optpreset file)");
    }
    // search box
    {
        const float sw = 230 * S, sh = 38 * S;
        ImVec2 a(o.x + W - sw, o.y + 2 * S);
        DL()->AddRectFilled(a, a + ImVec2(sw, sh), P.surf, Rad(10));
        DL()->AddRect(a, a + ImVec2(sw, sh), P.line, Rad(10), 0, 1.f);
        DrawIcon(I_Search, a + ImVec2(20 * S, sh * 0.5f), 15, P.text3);
        ImGui::SetCursorScreenPos(a + ImVec2(34 * S, (sh - 12.5f * FS()) * 0.5f - 5 * S));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2 * S, 5 * S));
        ImGui::PushFont(Body(), 12.5f);
        ImGui::SetNextItemWidth(sw - 44 * S);
        if (g_tw_focus) { ImGui::SetKeyboardFocusHere(); g_tw_focus = false; }
        ImGui::InputTextWithHint("##tws", "Search tweaks  (Ctrl+F)", g_tw_search, sizeof(g_tw_search));
        ImGui::PopFont();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }

    float y = o.y + 60 * S * D();
    Segmented("##twview", ImVec2(o.x, y), 300 * S, 36 * S, views, 2, &g_tw_view);
    y += 36 * S + 14 * S * D();
    y += PresetStrip(ImVec2(o.x, y), W) + 10 * S;
    y += PresetBar(ImVec2(o.x, y), W) + 18 * S * D();

    // category chips
    float x = o.x;
    float cw;
    {
        std::string c = std::to_string(total);
        if (Chip("##all", ImVec2(x, y), "All", c.c_str(), g_tw_cat == -1, &cw)) g_tw_cat = -1;
        x += cw + 6 * S;
    }
    for (int c = 0; c < C_COUNT; ++c) {
        int n = 0;
        for (auto& f : FEATS) n += f.cat == c && IsTweak(f);
        std::string cnt = std::to_string(n);
        ImGui::PushID(c);
        if (Chip("##c", ImVec2(x, y), CAT_NAMES[c], cnt.c_str(), g_tw_cat == c, &cw)) g_tw_cat = c;
        ImGui::PopID();
        x += cw + 6 * S;
    }
    y += 32 * S + 16 * S * D();

    // cards: two balanced columns (All), one wide column (a single category)
    const float gap = 14 * S;
    float end_y = y;
    if (g_tw_cat >= 0 || W < 560 * S) {
        for (int c = 0; c < C_COUNT; ++c) {
            float h = CategoryCard(c, o.x, end_y, W, locked);
            if (h > 0) end_y += h + gap;
        }
    }
    else {
        const float colw = (W - gap) * 0.5f;
        float ly = y, ry = y;
        const int left[] = { C_CPU, C_Power, C_App };
        const int right[] = { C_Memory, C_Network, C_System, C_GPU };
        for (int c : left) { float h = CategoryCard(c, o.x, ly, colw, locked); if (h > 0) ly += h + gap; }
        for (int c : right) { float h = CategoryCard(c, o.x + colw + gap, ry, colw, locked); if (h > 0) ry += h + gap; }
        end_y = std::max(ly, ry);
    }
    PresetEditorModal();
    ImGui::SetCursorScreenPos(ImVec2(o.x, end_y));
    ImGui::Dummy(ImVec2(1, 8 * S));
}
