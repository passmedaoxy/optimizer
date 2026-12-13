// page_files.cpp: Profiles and Config pages, plus the card and chip helpers they share.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// SHARED BITS FOR THE FILE PAGES
// ============================================================
// Text centered line by line inside `width`, wrapping on spaces. Returns the height used.
float CenterWrap(ImFont* f, float px, const std::string& text, float cx, float y, float width, ImU32 col)
{
    std::vector<std::string> lines;
    std::string line, word;
    auto flush_word = [&]() {
        if (word.empty()) return;
        std::string trial = line.empty() ? word : line + " " + word;
        if (!line.empty() && TextSize(f, px, trial.c_str()).x > width) { lines.push_back(line); line = word; }
        else line = trial;
        word.clear();
    };
    for (char c : text) { if (c == ' ') flush_word(); else word += c; }
    flush_word();
    if (!line.empty()) lines.push_back(line);
    const float lh = TextSize(f, px, "Ag").y + 3 * S;
    for (size_t i = 0; i < lines.size(); ++i) CenterText(f, px, cx, y + i * lh, col, lines[i].c_str());
    return lines.size() * lh;
}

std::string Trimmed(const char* s)
{
    std::string t = s;
    while (!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
    while (!t.empty() && isspace((unsigned char)t.front())) t.erase(t.begin());
    return t;
}

// ---- exe chip lists ----
// Chips are packed widest-first into the first row with room (so rows fill up
// instead of leaving ragged gaps), then each row reads alphabetically. Long lists
// show CHIP_ROWS rows plus a "Show all" chip.
static std::set<std::string> g_chips_expanded;   // chip lists showing every item
static const int CHIP_ROWS = 3;

struct ChipLayout {
    std::vector<int>    idx;     // item index for each placed chip
    std::vector<ImVec4> rects;   // x0, y0, x1, y1 (relative to the list origin)
    bool   toggle = false;       // a "Show all" / "Show less" chip is shown
    ImVec4 toggle_rect;
    int    hidden = 0;
    float  h = 0;                // chip area height
};

static float ChipW(const std::string& t) { return TextSize(F_mono, 11.5f, t.c_str()).x + 36 * S; }

static ChipLayout LayoutChips(const std::string& key, const std::vector<std::string>& items, float w)
{
    ChipLayout L;
    const float ch = 28 * S, gap = 6 * S;
    if (items.empty()) { L.h = ch; return L; }
    std::vector<int> order(items.size());
    for (int i = 0; i < (int)items.size(); ++i) order[i] = i;
    std::vector<float> cw(items.size());
    for (int i = 0; i < (int)items.size(); ++i) cw[i] = std::min(ChipW(items[i]), w);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return cw[a] > cw[b]; });
    std::vector<std::vector<int>> rows;
    std::vector<float> used;
    for (int i : order) {
        size_t r = 0;
        while (r < rows.size() && used[r] + gap + cw[i] > w) ++r;
        if (r == rows.size()) { rows.push_back({}); used.push_back(-gap); }
        rows[r].push_back(i);
        used[r] += gap + cw[i];
    }
    for (auto& row : rows)
        std::sort(row.begin(), row.end(), [&](int a, int b) { return Lower(items[a]) < Lower(items[b]); });

    const bool expanded = g_chips_expanded.count(key) > 0;
    const bool collapsible = rows.size() > (size_t)CHIP_ROWS;
    const size_t show = collapsible && !expanded ? CHIP_ROWS : rows.size();
    int shown = 0;
    for (size_t r = 0; r < show; ++r) shown += (int)rows[r].size();
    L.hidden = (int)items.size() - shown;
    std::string label;
    if (collapsible) label = expanded ? "Show less" : "Show all " + std::to_string(items.size());
    const float tw = collapsible ? TextSize(Body(), 11.5f, label.c_str()).x + 26 * S : 0;

    float y = 0;
    for (size_t r = 0; r < show; ++r) {
        std::vector<int> row = rows[r];
        const bool last = r + 1 == show;
        if (last && collapsible && !expanded) {   // collapsed: make room for "Show all" on the last row
            float u = used[r];
            while (!row.empty() && u + gap + tw > w) { u -= gap + cw[row.back()]; row.pop_back(); ++L.hidden; }
        }
        float x = 0;
        for (int i : row) {
            L.idx.push_back(i);
            L.rects.push_back(ImVec4(x, y, x + cw[i], y + ch));
            x += cw[i] + gap;
        }
        if (last && collapsible) {
            if (x + tw > w) { x = 0; y += ch + gap; }   // expanded and the row is full: "Show less" gets its own line
            L.toggle = true;
            L.toggle_rect = ImVec4(x, y, x + tw, y + ch);
        }
        y += ch + gap;
    }
    L.h = y - gap;
    return L;
}

static float ChipListHeight(const std::string& key, const std::vector<std::string>& items, float w)
{
    return LayoutChips(key, items, w).h + 10 * S + 30 * S;
}

// Removable exe chips plus an add box underneath. Returns true when `items` changed;
// *out_h gets the height used. `key` identifies the list (for Show all).
static bool ChipList(const char* id, ImVec2 p, float w, std::vector<std::string>& items, char* buf, int buf_size,
    float* out_h, const char* hint = "app.exe")
{
    ImGui::PushID(id);
    const std::string key = std::string(id) + "#" + std::to_string(ImGui::GetID("##key"));
    const ChipLayout L = LayoutChips(key, items, w);
    const float ch = 28 * S;
    int remove = -1;
    for (size_t k = 0; k < L.idx.size(); ++k) {
        const int i = L.idx[k];
        const ImVec4 r = L.rects[k];
        const ImVec2 a(p.x + r.x, p.y + r.y), b(p.x + r.z, p.y + r.w);
        ImGui::PushID(i);
        bool hov;
        const ImVec2 xb(b.x - 24 * S, a.y);
        if (Hit("##x", xb, ImVec2(24 * S, ch), &hov)) remove = i;
        Tip("Remove");
        const float ht = HoverT("##h", hov);
        ImGui::PopID();
        DL()->AddRectFilled(a, b, P.surf2, 7 * S);
        DL()->AddRect(a, b, LerpCol(P.line_soft, P.danger_line, ht), 7 * S, 0, 1.f);
        TxtClip(F_mono, 11.5f, ImVec2(a.x + 10 * S, a.y + (ch - TextSize(F_mono, 11.5f, "A").y) * 0.5f), P.text2, items[i], b.x - a.x - 34 * S);   // chip width = text + 36: leave slack so it never clips itself
        DrawIcon(I_Close, xb + ImVec2(11 * S, ch * 0.5f), 10, LerpCol(P.text3, P.danger, ht));
    }
    if (L.toggle) {
        const bool expanded = g_chips_expanded.count(key) > 0;
        const ImVec2 a(p.x + L.toggle_rect.x, p.y + L.toggle_rect.y), b(p.x + L.toggle_rect.z, p.y + L.toggle_rect.w);
        bool hov;
        if (Hit("##more", a, b - a, &hov)) { if (expanded) g_chips_expanded.erase(key); else g_chips_expanded.insert(key); }
        const float ht = HoverT("##mh", hov);
        const std::string label = expanded ? std::string("Show less") : "Show all " + std::to_string(items.size());
        DL()->AddRect(a, b, LerpCol(P.line_soft, P.accent, ht), 7 * S, 0, 1.f);
        Txt(Body(), 11.5f, ImVec2(a.x + 13 * S, a.y + (ch - TextSize(Body(), 11.5f, "A").y) * 0.5f), LerpCol(P.text2, P.accent, ht), label.c_str());
    }
    if (items.empty()) Txt(Body(), 11.5f, ImVec2(p.x, p.y + (ch - TextSize(Body(), 11.5f, "A").y) * 0.5f), P.text3, "Nothing here yet");
    float y = p.y + L.h + 10 * S;

    const float bw = 62 * S, ih = 30 * S;
    ImGui::SetCursorScreenPos(ImVec2(p.x, y));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10 * S, (ih - 12 * FS()) * 0.5f));
    ImGui::PushFont(F_mono, 12);
    ImGui::SetNextItemWidth(w - bw - 8 * S);
    const bool enter = ImGui::InputTextWithHint("##add", hint, buf, buf_size, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::PopFont();
    ImGui::PopStyleVar();
    const bool add = Btn("##addb", ImVec2(p.x + w - bw, y), ih, "Add", B_Secondary, I_None, nullptr, bw, 12.5f);
    bool changed = false;
    std::string v = Trimmed(buf);
    if ((add || enter) && !v.empty()) {
        if (Lower(v).find(".exe") == std::string::npos) v += ".exe";
        bool dup = false;
        for (auto& it : items) dup |= Lower(it) == Lower(v);
        if (!dup) { items.push_back(v); changed = true; }
        buf[0] = 0;
        if (enter) ImGui::SetKeyboardFocusHere(-1);   // keep typing the next one
    }
    if (remove >= 0) { items.erase(items.begin() + remove); changed = true; }
    *out_h = y + ih - p.y;
    ImGui::PopID();
    return changed;
}

// ============================================================
// PAGE: PROFILES
// ============================================================

static std::vector<UiProfile> g_profs;
double g_profs_at = -100;
static char   g_prof_name[48] = {};
static std::string g_prof_del;
static double g_prof_del_at = 0;
static std::string g_prof_load;   // load confirm modal

void PageProfiles(ImVec2 o, float W)
{
    if (ImGui::GetTime() - g_profs_at > 1.0) { bridge::profiles(g_profs); g_profs_at = ImGui::GetTime(); }
    const bool busy = bridge::busy();
    PageHeader(o, "Profiles", "Snapshots of your settings, games and presets. Save one before you experiment.");

    // name + save
    {
        const float bw = BtnWidth("Save current", I_Download, nullptr, 12.5f), iw = 190 * S, h = 38 * S;
        const ImVec2 bp(o.x + W - bw, o.y + 2 * S);
        const std::string nm = Trimmed(g_prof_name);
        ImGui::SetCursorScreenPos(ImVec2(bp.x - iw - 8 * S, bp.y));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12 * S, (h - 12.5f * FS()) * 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Rad(10));
        ImGui::PushFont(Body(), 12.5f);
        ImGui::SetNextItemWidth(iw);
        const bool enter = ImGui::InputTextWithHint("##pname", "Profile name", g_prof_name, sizeof(g_prof_name), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::PopFont();
        ImGui::PopStyleVar(2);
        const bool ok = !nm.empty() && !busy;
        if ((Btn("##psave", bp, h, "Save current", ok ? B_Accent : B_Ghost, I_Download, nullptr, bw, 12.5f) || enter) && ok) {
            bridge::save_profile(nm);
            g_prof_name[0] = 0;
            g_profs_at = -100;
        }
        Tip("Zips config, games, presets and app lists into a profile you can load later or copy to another PC");
    }

    float y = o.y + 62 * S * D();
    if (busy) {
        const ImVec2 c(o.x + 9 * S, y + 9 * S);
        const float spin = (float)ATime() * 6.f;
        DL()->PathArcTo(c, 7 * S, spin, spin + 4.2f, 16);
        DL()->PathStroke(P.accent, 0, 2 * S);
        Txt(Body(), 12, ImVec2(o.x + 24 * S, y + 2 * S), P.text2, "Working...");
        WantFrames(0.1);
        y += 30 * S;
    }
    if (g_profs.empty()) {
        ImVec2 a(o.x, y), b(o.x + W, y + 110 * S);
        Card(a, b);
        Txt(Semi(), 13, a + ImVec2(20 * S, 22 * S), P.text, "No profiles yet");
        Txt(Body(), 12, a + ImVec2(20 * S, 46 * S), P.text2, "Name your current setup above and save it. You can switch back to it any time.");
        y = b.y;
    }
    else {
        const float rh = 60 * S * D(), hh = 40 * S;
        const float h = hh + g_profs.size() * rh + 6 * S;
        Card(ImVec2(o.x, y), ImVec2(o.x + W, y + h));
        Label(ImVec2(o.x + 18 * S, y + 14 * S), "SAVED PROFILES");
        float ry = y + hh;
        if (Now() - g_prof_del_at > 4) g_prof_del.clear();
        for (size_t i = 0; i < g_profs.size(); ++i) {
            const UiProfile& pf = g_profs[i];
            ImGui::PushID(pf.name.c_str());
            const float cy = ry + rh * 0.5f;
            const ImVec2 ia(o.x + 18 * S, cy - 16 * S);
            DL()->AddRectFilled(ia, ia + ImVec2(32 * S, 32 * S), P.surf2, 8 * S);
            DrawIcon(I_Layers, ia + ImVec2(16 * S, 16 * S), 16, P.text2);
            Txt(Semi(), 13, ImVec2(o.x + 62 * S, cy - 17 * S), P.text, pf.name.c_str());
            char kb[24]; snprintf(kb, sizeof(kb), "%.0f KB", pf.bytes / 1024.0);
            std::string cap = "profiles\\" + pf.name + ".zip  -  " + pf.date + "  -  " + kb;
            Txt(F_mono, 11, ImVec2(o.x + 62 * S, cy + 3 * S), P.text3, cap.c_str());

            const bool armed = g_prof_del == pf.name;
            const char* dl = armed ? "Really delete?" : "Delete";
            float x = o.x + W - 18 * S;
            float w = BtnWidth(dl, I_None, nullptr, 12); x -= w;
            if (Btn("##del", ImVec2(x, cy - 16 * S), 32 * S, dl, armed ? B_Danger : B_Ghost, I_None, nullptr, w, 12)) {
                if (armed) { bridge::delete_profile(pf.name); g_prof_del.clear(); g_profs_at = -100; }
                else { g_prof_del = pf.name; g_prof_del_at = Now(); }
            }
            w = BtnWidth("Load", I_Upload, nullptr, 12); x -= w + 8 * S;
            if (Btn("##load", ImVec2(x, cy - 16 * S), 32 * S, "Load", B_Secondary, I_Upload, nullptr, w, 12) && !busy)
                g_prof_load = pf.name;
            Tip("Replaces your current settings, games and presets with this profile");
            if (i + 1 < g_profs.size())
                DL()->AddLine(ImVec2(o.x + 18 * S, ry + rh), ImVec2(o.x + W - 18 * S, ry + rh), P.line_soft, 1.f);
            ImGui::PopID();
            ry += rh;
        }
        y += h;
    }
    y += 14 * S;
    Txt(Body(), 11.5f, ImVec2(o.x, y), P.text3, "Profiles are .zip files in AppData\\Local\\Optimizer\\profiles. Copy one into another PC's folder to move your setup.");
    y += 24 * S;
    if (Btn("##pof", ImVec2(o.x, y), 34 * S, "Open config folder", B_Ghost, I_Folder, nullptr, 0, 12.5f)) bridge::open_config_folder();
    y += 34 * S;

    // load confirm
    if (!g_prof_load.empty()) ImGui::OpenPopup("##pload");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(420 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##pload", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        Txt(Semi(), 15, p, P.text, ("Load " + g_prof_load + "?").c_str());
        p.y += 30 * S;
        ImGui::SetCursorScreenPos(p);
        ImGui::PushFont(Body(), 12.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, P.v_text2);
        ImGui::PushTextWrapPos(p.x + w);
        ImGui::TextUnformatted("Your settings, games, presets and app lists get replaced with the ones in this profile. "
            "Your current files are backed up first, so Config > Restore latest backup brings them back.");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        p.y = ImGui::GetCursorScreenPos().y + 18 * S;
        float lw = BtnWidth("Load profile", I_None, nullptr);
        if (Btn("##lok", ImVec2(p.x + w - lw, p.y), 38 * S, "Load profile", B_Accent)) {
            bridge::load_profile(g_prof_load);
            g_prof_load.clear();
            ImGui::CloseCurrentPopup();
        }
        float cw = BtnWidth("Cancel", I_None, nullptr);
        if (Btn("##lcn", ImVec2(p.x + w - lw - 10 * S - cw, p.y), 38 * S, "Cancel", B_Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            g_prof_load.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 8 * S));
}

// ============================================================
// PAGE: CONFIG  (simplified settings, or the raw JSON files)
// ============================================================

static const char* RAW_FILES[] = { "config.json", "games.json", "close_apps.json", "reopen_apps.json", "process_groups.json", "presets.json" };
int  g_cfg_view = 0;        // 0 simplified, 1 raw JSON
static int  g_raw_file = 0;
int  g_raw_loaded = -1;     // which file g_raw_text holds
static std::string g_raw_text, g_raw_edit, g_raw_err;
static bool g_raw_editing = false;
static double g_raw_saved_at = -10;
static std::vector<std::string> g_close_l, g_reopen_l;
static UiGroups g_groups_l;
double g_lists_at = -100;
static char g_close_buf[64] = {}, g_reopen_buf[64] = {};
static std::vector<std::array<char, 64>> g_group_bufs;
static bool g_confirm_reset = false;

static const char* GroupName(const std::string& key)
{
    static const std::pair<const char*, const char*> names[] = {
        { "steam", "Steam" }, { "epic", "Epic Games" }, { "ea", "EA app" }, { "ubisoft", "Ubisoft Connect" },
        { "battlenet", "Battle.net" }, { "gog", "GOG Galaxy" }, { "riot", "Riot / Valorant" },
    };
    for (auto& n : names) if (key == n.first) return n.second;
    return key.c_str();
}

// One line of JSON with simple syntax colors (keys, strings, numbers, true/false/null).
static void JsonLine(ImDrawList* dl, ImVec2 pos, const std::string& line, float px)
{
    const float cw = TextSize(F_mono, px, "0").x;
    const ImU32 c_key = P.accent, c_str = IM_COL32(126, 214, 166, 255), c_num = P.warn,
        c_true = P.warn, c_false = P.danger, c_null = P.text3, c_punct = P.text3;
    size_t i = 0;
    auto put = [&](size_t a, size_t b, ImU32 col) {
        dl->AddText(F_mono, px * FS(), ImVec2(pos.x + a * cw, pos.y), col, line.c_str() + a, line.c_str() + b);
    };
    while (i < line.size()) {
        const char c = line[i];
        if (c == '"') {
            size_t j = i + 1;
            while (j < line.size() && line[j] != '"') j += line[j] == '\\' ? 2 : 1;
            j = std::min(j + 1, line.size());
            size_t k = j;
            while (k < line.size() && line[k] == ' ') ++k;
            put(i, j, k < line.size() && line[k] == ':' ? c_key : c_str);
            i = j;
        }
        else if (c == '-' || isdigit((unsigned char)c)) {
            size_t j = i + 1;
            while (j < line.size() && (isdigit((unsigned char)line[j]) || strchr(".eE+-", line[j]))) ++j;
            put(i, j, c_num); i = j;
        }
        else if (isalpha((unsigned char)c)) {
            size_t j = i;
            while (j < line.size() && isalpha((unsigned char)line[j])) ++j;
            const std::string w = line.substr(i, j - i);
            put(i, j, w == "true" ? c_true : w == "false" ? c_false : w == "null" ? c_null : P.text2); i = j;
        }
        else if (c == ' ') ++i;
        else { put(i, i + 1, c_punct); ++i; }
    }
}

static int RawEditResize(ImGuiInputTextCallbackData* d)
{
    if (d->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* s = (std::string*)d->UserData;
        s->resize((size_t)d->BufTextLen);
        d->Buf = s->data();
    }
    return 0;
}

static float ConfigRaw(ImVec2 o, float W)
{
    float y = o.y;
    // file tabs
    {
        float x = o.x, cw;
        for (int i = 0; i < IM_ARRAYSIZE(RAW_FILES); ++i) {
            ImGui::PushID(i);
            if (Chip("##rf", ImVec2(x, y), RAW_FILES[i], nullptr, g_raw_file == i, &cw) && g_raw_file != i) {
                if (!g_raw_editing) g_raw_file = i;   // an unsaved edit stays put until saved or cancelled
            }
            if (g_raw_editing && g_raw_file != i) Tip("Save or cancel your edit first");
            ImGui::PopID();
            x += cw + 6 * S;
        }
        y += 32 * S + 12 * S;
    }
    if (g_raw_loaded != g_raw_file && !g_raw_editing) {
        bridge::read_config_file(RAW_FILES[g_raw_file], g_raw_text);
        for (auto& ch : g_raw_text) if (ch == '\t') ch = ' ';
        g_raw_text.erase(std::remove(g_raw_text.begin(), g_raw_text.end(), '\r'), g_raw_text.end());
        g_raw_loaded = g_raw_file;
        g_raw_err.clear();
    }

    const float eh = 400 * S;
    const ImVec2 a(o.x, y), b(o.x + W, y + 52 * S + eh + 14 * S);
    Card(a, b);
    // toolbar
    {
        Txt(F_mono, 12, a + ImVec2(18 * S, 18 * S), P.text, RAW_FILES[g_raw_file]);
        float x = b.x - 14 * S;
        const float bh = 32 * S, by = a.y + 10 * S;
        if (!g_raw_editing) {
            float w = BtnWidth("Edit", I_Pencil, nullptr, 12); x -= w;
            if (Btn("##redit", ImVec2(x, by), bh, "Edit", B_Secondary, I_Pencil, nullptr, w, 12)) {
                g_raw_edit = g_raw_text; g_raw_editing = true; g_raw_err.clear();
            }
            w = BtnWidth("Reload", I_None, nullptr, 12); x -= w + 8 * S;
            if (Btn("##rrel", ImVec2(x, by), bh, "Reload", B_Ghost, I_None, nullptr, w, 12)) g_raw_loaded = -1;
            Tip("Read the file again from disk");
            if (ATime() - g_raw_saved_at < 2.5) {
                const char* s = "Saved";
                const float t = 1.f - std::clamp((float)(ATime() - g_raw_saved_at - 1.5f), 0.f, 1.f);
                Txt(Body(), 12, ImVec2(x - 12 * S - TextSize(Body(), 12, s).x, by + 8 * S), Alpha(P.accent, t), s);
                WantFrames(0.1);
            }
        }
        else {
            float w = BtnWidth("Save", I_None, nullptr, 12); x -= w;
            if (Btn("##rsave", ImVec2(x, by), bh, "Save", B_Accent, I_None, nullptr, w, 12)) {
                std::string err;
                if (bridge::write_config_file(RAW_FILES[g_raw_file], g_raw_edit.c_str(), err)) {
                    g_raw_editing = false; g_raw_loaded = -1; g_raw_err.clear(); g_raw_saved_at = ATime();
                    g_presets_at = g_lists_at = g_games_at = -100;
                }
                else g_raw_err = err;
            }
            Tip("Checks the JSON first. Nothing is written if it isn't valid.");
            w = BtnWidth("Cancel", I_None, nullptr, 12); x -= w + 8 * S;
            if (Btn("##rcan", ImVec2(x, by), bh, "Cancel", B_Ghost, I_None, nullptr, w, 12)) {
                g_raw_editing = false; g_raw_err.clear();
            }
            if (!g_raw_err.empty())
                TxtClip(Body(), 11.5f, ImVec2(a.x + 18 * S + TextSize(F_mono, 12, RAW_FILES[g_raw_file]).x + 16 * S, by + 9 * S),
                    P.danger, g_raw_err, x - a.x - 200 * S);
        }
    }
    // body
    const ImVec2 ba(a.x + 12 * S, a.y + 52 * S), bsz(W - 24 * S, eh);
    DL()->AddRectFilled(ba, ba + bsz, P.log_bg, Rad(10));
    DL()->AddRect(ba, ba + bsz, g_raw_editing ? Alpha(P.accent, 0.6f) : P.line_soft, Rad(10), 0, 1.f);
    const float px = 12.f;
    if (g_raw_editing) {
        ImGui::SetCursorScreenPos(ba + ImVec2(1, 1));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14 * S, 10 * S));
        ImGui::PushFont(F_mono, px);
        ImGui::InputTextMultiline("##raw", g_raw_edit.data(), g_raw_edit.capacity() + 1, bsz - ImVec2(2, 2),
            ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackResize, RawEditResize, &g_raw_edit);
        ImGui::PopFont();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    }
    else {
        ImGui::SetCursorScreenPos(ba + ImVec2(1, 1));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * S, 10 * S));
        if (ImGui::BeginChild("##rawview", bsz - ImVec2(2, 2), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar)) {
            std::vector<std::string> lines;
            { std::string l; for (char c : g_raw_text) { if (c == '\n') { lines.push_back(l); l.clear(); } else l += c; } if (!l.empty()) lines.push_back(l); }
            const float lh = 19 * S;
            const float gutter = TextSize(F_mono, 11, "0000").x + 14 * S;
            ImGuiListClipper clip;
            clip.Begin((int)lines.size(), lh);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float maxw = 0;
            while (clip.Step())
                for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
                    const ImVec2 p = ImGui::GetCursorScreenPos();
                    char n[8]; snprintf(n, sizeof(n), "%d", r + 1);
                    dl->AddText(F_mono, 11 * FS(), ImVec2(p.x + gutter - 14 * S - TextSize(F_mono, 11, n).x, p.y + 2 * S), P.text3, n);
                    JsonLine(dl, ImVec2(p.x + gutter, p.y + 1 * S), lines[r], px);
                    const float lw = gutter + TextSize(F_mono, px, lines[r].c_str()).x;
                    maxw = std::max(maxw, lw);
                    ImGui::Dummy(ImVec2(lw, lh));
                }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }
    return b.y - o.y;
}

static float ConfigSimplified(ImVec2 o, float W)
{
    if (ImGui::GetTime() - g_lists_at > 3.0) {
        bridge::string_list("close_apps.json", g_close_l);
        bridge::string_list("reopen_apps.json", g_reopen_l);
        bridge::process_groups(g_groups_l);
        g_group_bufs.resize(g_groups_l.size());
        g_lists_at = ImGui::GetTime();
    }
    const float gap = 14 * S;
    const float cw = (W - gap) * 0.5f;
    // Every card knows its height before it's placed, so each can go into whichever
    // column is shorter (masonry). Launcher groups are small cards of their own.
    struct Block { float h; std::function<void(ImVec2)> draw; };
    std::vector<Block> blocks;
    const float rh = 56 * S * D();
    auto chip_key = [&](const char* id) {   // the key ChipList will compute for this id (same ID stack)
        ImGui::PushID(id);
        std::string k = std::string(id) + "#" + std::to_string(ImGui::GetID("##key"));
        ImGui::PopID();
        return k;
    };

    // ---- general ----
    blocks.push_back({ 40 * S + 6 * rh + 6 * S, [&, rh](ImVec2 at) {
        const ImVec2 a = at, b(at.x + cw, at.y + 40 * S + 6 * rh + 6 * S);
        Card(a, b);
        Label(a + ImVec2(16 * S, 14 * S), "GENERAL  -  CONFIG.JSON");
        float ry = a.y + 40 * S;
        const float iw = cw - 32 * S;
        RowTextW = iw - 150 * S;
        auto toggle_row = [&](const char* id, const char* name, const char* cap, bool v, bool last) {
            ImVec2 e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, name, cap, last);
            bool nv = v;
            bool c = Toggle(id, ImVec2(e.x - 38 * S, e.y - 11 * S), &nv);
            ry += rh;
            return c;
        };
        {
            ImVec2 e = Row(ImVec2(a.x + 16 * S, ry), iw, rh, "Default preset", "Used by every game without its own", false);
            std::vector<const char*> names;
            int sel = 0;
            for (size_t i = 0; i < g_presets.size(); ++i) { names.push_back(g_presets[i].name.c_str()); if (g_presets[i].key == g_st.mode) sel = (int)i; }
            if (!names.empty() && Dropdown("##dp", ImVec2(e.x - 140 * S, e.y - 16 * S), 140 * S, 32 * S, names.data(), (int)names.size(), &sel))
                SelectPreset(g_presets[sel].key);
            ry += rh;
        }
        bool v = bridge::config_bool("dry_run", false);
        if (toggle_row("##dry", "Dry run", "Logs what it would do, changes nothing", v, false)) bridge::set_config_bool("dry_run", !v);
        v = g_st.detection_on;
        if (toggle_row("##det", "Auto game detection", "Offers to add new games it spots", v, false)) { bridge::set_detection(!v); g_st.detection_on = !v; }
        v = bridge::config_bool("verbose_init", false);
        if (toggle_row("##vi", "Detailed startup log", "Extra lines on the Output page at launch", v, false)) bridge::set_config_bool("verbose_init", !v);
        v = bridge::config_bool("ram_cleaner.flush_file_cache", true);
        if (toggle_row("##ffc", "Flush file cache", "Part of each RAM clean", v, false)) bridge::set_config_bool("ram_cleaner.flush_file_cache", !v);
        v = bridge::config_bool("ram_cleaner.empty_working_sets", false);
        if (toggle_row("##ews", "Empty working sets", "Harder trim, can cause brief stutters", v, true)) bridge::set_config_bool("ram_cleaner.empty_working_sets", !v);
        RowTextW = 0;
    } });

    // ---- tuning (sliders) ----
    {
        // Each row is laid out first, so the card knows how tall it is and the
        // warnings can wrap onto as many lines as they need.
        struct SliderRow {
            const char* id; const char* name; const char* cap;
            float v, lo, hi, step;
            std::string value, note;
            ImU32 note_col;
            float note_h = 0, h = 0;
            std::function<void(float)> save;
        };
        std::vector<SliderRow> rows;
        const float iw = cw - 32 * S;
        {   // RAM cleaner interval
            SliderRow r{ "##ramiv", "RAM cleaner interval", "How often memory gets cleaned during a game",
                         (float)bridge::config_int("ram_cleaner.interval_sec", 300), 30, 1800, 30 };
            char t[24];
            if (r.v >= 60 && std::fmod(r.v, 60.f) == 0) snprintf(t, sizeof(t), "%d min", (int)(r.v / 60));
            else snprintf(t, sizeof(t), "%d sec", (int)r.v);
            r.value = t;
            r.note = r.v < 120 ? "Cleaning this often can cause small stutters while you play"
                               : "Only runs while the RAM cleaner tweak is on";
            r.note_col = r.v < 120 ? P.warn : P.text3;
            r.save = [](float v) { bridge::set_config_int("ram_cleaner.interval_sec", (int)v); };
            rows.push_back(r);
        }
        {   // timer resolution
            SliderRow r{ "##timerms", "Timer resolution", "What the timer tweak asks Windows for",
                         (float)bridge::config_double("timer_resolution_ms", 0.5), 0.5f, 15.5f, 0.5f };
            const int cores = std::max(g_st.cpu_cores, 1);
            const float rec = cores >= 8 ? 0.5f : cores >= 6 ? 1.0f : 2.0f;   // more cores absorb the extra wake-ups
            char t[24]; snprintf(t, sizeof(t), "%.1f ms", r.v);
            r.value = t;
            char n[220];
            if (r.v < rec) {
                snprintf(n, sizeof(n), "Lower than the %.1f ms suggested for your %d cores. The system clock ticks more often, "
                    "which steadies frame pacing but costs CPU time; on fewer cores that can cost more than it gains.", rec, cores);
                r.note_col = P.warn;
            }
            else if (r.v >= 10.f) {
                snprintf(n, sizeof(n), "Close to the Windows default of 15.6 ms, so this tweak barely changes anything. "
                    "Lower it if frame pacing feels uneven.");
                r.note_col = P.text3;
            }
            else {
                snprintf(n, sizeof(n), "Suggested for your %d cores: %.1f ms. Lower means the clock ticks more often, "
                    "which usually smooths frame pacing at the cost of a little CPU.", cores, rec);
                r.note_col = P.text3;
            }
            r.note = n;
            r.save = [](float v) { bridge::set_config_double("timer_resolution_ms", std::lround(v * 10.0) / 10.0); };
            rows.push_back(r);
        }
        float body = 0;
        for (auto& r : rows) {
            r.note_h = Body()->CalcTextSizeA(11.f * FS(), FLT_MAX, iw, r.note.c_str()).y;
            r.h = 60 * S + r.note_h + 22 * S;   // name + caption + slider + note + gap
            body += r.h;
        }
        const float h = 40 * S + body + 8 * S;
        blocks.push_back({ h, [&, rows, iw, h](ImVec2 at) mutable {
            const ImVec2 a = at, b(at.x + cw, at.y + h);
            Card(a, b);
            Label(a + ImVec2(16 * S, 14 * S), "TUNING  -  CONFIG.JSON");
            float ry = a.y + 40 * S;
            for (auto& r : rows) {
                Txt(Body(), 12.5f, ImVec2(a.x + 16 * S, ry), P.text, r.name);
                const ImVec2 vs = NumSize(Body(), 12, r.value.c_str());
                NumTxt(Body(), 12, ImVec2(a.x + 16 * S + iw - vs.x, ry + 1 * S), P.text, r.value.c_str());
                TxtClip(Body(), 11, ImVec2(a.x + 16 * S, ry + 19 * S), P.text3, r.cap, iw - vs.x - 20 * S);
                if (Slider(r.id, ImVec2(a.x + 16 * S, ry + 40 * S), iw, &r.v, r.lo, r.hi, r.step)) r.save(r.v);
                DL()->AddText(Body(), 11 * FS(), ImVec2(a.x + 16 * S, ry + 62 * S), r.note_col, r.note.c_str(), nullptr, iw);
                ry += r.h;
            }
        } });
    }

    // ---- a card with a chip list: title, caption, chips, add box ----
    auto list_block = [&](std::string id, std::string title, std::string cap, std::vector<std::string>* items, char* buf,
                          std::function<void()> save) {
        const float h = 60 * S + ChipListHeight(chip_key(id.c_str()), *items, cw - 32 * S) + 16 * S;
        blocks.push_back({ h, [&, id, title, cap, items, buf, save, h](ImVec2 at) {
            Card(at, ImVec2(at.x + cw, at.y + h));
            Label(ImVec2(at.x + 16 * S, at.y + 14 * S), title.c_str());
            TxtClip(Body(), 11.5f, ImVec2(at.x + 16 * S, at.y + 34 * S), P.text2, cap, cw - 32 * S);
            float lh;
            if (ChipList(id.c_str(), ImVec2(at.x + 16 * S, at.y + 60 * S), cw - 32 * S, *items, buf, 64, &lh)) {
                save();
                g_lists_at = ImGui::GetTime();
            }
        } });
    };
    list_block("close_apps.json", "CLOSE APPS  -  CLOSE_APPS.JSON", "Closed when a game starts (the Close apps tweak)",
        &g_close_l, g_close_buf, [&]() { bridge::set_string_list("close_apps.json", g_close_l); });
    list_block("reopen_apps.json", "REOPEN APPS  -  REOPEN_APPS.JSON", "Started again after the game closes",
        &g_reopen_l, g_reopen_buf, [&]() { bridge::set_string_list("reopen_apps.json", g_reopen_l); });
    // launcher groups, biggest first so the columns even out
    {
        std::vector<size_t> gi(g_groups_l.size());
        for (size_t i = 0; i < gi.size(); ++i) gi[i] = i;
        std::stable_sort(gi.begin(), gi.end(), [&](size_t a, size_t b) { return g_groups_l[a].second.size() > g_groups_l[b].second.size(); });
        for (size_t i : gi) {
            list_block("group:" + g_groups_l[i].first, std::string("KEEP OPEN FOR  ") + GroupName(g_groups_l[i].first),
                "Never closed while a " + std::string(GroupName(g_groups_l[i].first)) + " game runs",
                &g_groups_l[i].second, g_group_bufs[i].data(),
                [i]() { bridge::set_process_group(g_groups_l[i].first, g_groups_l[i].second); });
        }
    }
    // ---- presets (managed on Tweaks) ----
    {
        const float prh = 40 * S * D();
        const float h = 44 * S + g_presets.size() * prh + 58 * S;
        blocks.push_back({ h, [&, prh, h](ImVec2 at) {
            const ImVec2 a = at, b(at.x + cw, at.y + h);
            Card(a, b);
            Label(a + ImVec2(16 * S, 14 * S), "PRESETS  -  PRESETS.JSON");
            float ry = a.y + 40 * S;
            const int total = std::max(1, g_st.total_features);
            for (size_t i = 0; i < g_presets.size(); ++i) {
                const UiPreset& pr = g_presets[i];
                const int mi = ModeIndex(pr.key);
                if (GlowAll()) GlowDot(DL(), ImVec2(a.x + 22 * S, ry + prh * 0.5f), 3.5f * S, 5 * S, Alpha(mi >= 0 ? MODE_DOTS[mi] : P.accent, 0.45f));
                DL()->AddCircleFilled(ImVec2(a.x + 22 * S, ry + prh * 0.5f), 3.5f * S, mi >= 0 ? MODE_DOTS[mi] : P.accent);
                TxtClip(Semi(), 12.5f, ImVec2(a.x + 36 * S, ry + (prh - TextSize(Semi(), 12.5f, "A").y) * 0.5f), P.text, pr.name, cw * 0.45f);
                std::string cap = (pr.builtin ? "Built in  -  " : "Yours  -  ") + std::to_string(PresetOnCount(pr)) + "/" + std::to_string(total);
                ImVec2 cs = TextSize(Body(), 11, cap.c_str());
                Txt(Body(), 11, ImVec2(b.x - 16 * S - cs.x, ry + (prh - cs.y) * 0.5f), P.text3, cap.c_str());
                if (i + 1 < g_presets.size()) DL()->AddLine(ImVec2(a.x + 16 * S, ry + prh), ImVec2(b.x - 16 * S, ry + prh), P.line_soft, 1.f);
                ry += prh;
            }
            if (Btn("##mp", ImVec2(a.x + 16 * S, b.y - 48 * S), 34 * S, "Manage on Tweaks", B_Secondary, I_Sliders, nullptr, 0, 12.5f))
                g_page = PG_Tweaks;
        } });
    }

    // place: general first on the left, then each card into the shorter column
    float col[2] = { o.y, o.y };
    for (size_t i = 0; i < blocks.size(); ++i) {
        const int c = i == 0 ? 0 : (col[0] <= col[1] ? 0 : 1);
        blocks[i].draw(ImVec2(o.x + c * (cw + gap), col[c]));   // no extra PushID: chip lists measured under this same ID stack
        col[c] += blocks[i].h + gap;
    }
    float y = std::max(col[0], col[1]);

    // ---- danger zone ----
    {
        const ImVec2 a(o.x, y), b(o.x + W, y + 100 * S);
        Card(a, b, 0, Alpha(P.danger, 0.35f));
        Label(a + ImVec2(16 * S, 14 * S), "BACKUPS AND RESET");
        const bool busy = bridge::busy();
        float x = a.x + 16 * S;
        const float by = b.y - 50 * S, bh = 34 * S;
        float w = BtnWidth("Back up all configs", I_None, nullptr, 12.5f);
        if (Btn("##bk", ImVec2(x, by), bh, "Back up all configs", B_Secondary, I_None, nullptr, w, 12.5f) && !busy) bridge::backup_configs();
        Tip("Copies every config file into a dated backup folder in AppData\\Local\\Optimizer");
        x += w + 8 * S;
        w = BtnWidth("Restore latest backup", I_None, nullptr, 12.5f);
        if (Btn("##rb", ImVec2(x, by), bh, "Restore latest backup", B_Secondary, I_None, nullptr, w, 12.5f) && !busy) bridge::restore_backup();
        Tip("Puts back the files from the newest backup folder");
        x += w + 8 * S;
        w = BtnWidth("Reset to defaults", I_None, nullptr, 12.5f);
        if (Btn("##rs", ImVec2(x, by), bh, "Reset to defaults", B_Danger, I_None, nullptr, w, 12.5f) && !busy) g_confirm_reset = true;
        if (busy) Txt(Body(), 12, ImVec2(x + w + 14 * S, by + 9 * S), P.text2, "Working...");
        y = b.y;
    }

    if (g_confirm_reset) ImGui::OpenPopup("##reset");
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(420 * S, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20 * S, 18 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Rad(14));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(P.surf));
    if (ImGui::BeginPopupModal("##reset", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove)) {
        PopIn pop;
        g_modal = true;
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x;
        Txt(Semi(), 15, p, P.text, "Reset every config file?");
        ImGui::SetCursorScreenPos(p + ImVec2(0, 32 * S));
        ImGui::PushFont(Body(), 12.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, P.v_text2);
        ImGui::PushTextWrapPos(p.x + w);
        ImGui::TextUnformatted("Your games list, app lists, process groups and custom presets are cleared, and settings go back to "
            "their defaults. A backup is made first, so Restore latest backup undoes this.");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        p.y = ImGui::GetCursorScreenPos().y + 18 * S;
        float rw2 = BtnWidth("Reset", I_None, nullptr);
        if (Btn("##rok", ImVec2(p.x + w - rw2, p.y), 38 * S, "Reset", B_Danger)) {
            bridge::reset_configs(); g_confirm_reset = false; ImGui::CloseCurrentPopup();
        }
        float cw = BtnWidth("Cancel", I_None, nullptr);
        if (Btn("##rcn", ImVec2(p.x + w - rw2 - 10 * S - cw, p.y), 38 * S, "Cancel", B_Ghost) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            g_confirm_reset = false; ImGui::CloseCurrentPopup();
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 38 * S));
        ImGui::Dummy(ImVec2(w, 1));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    return y - o.y;
}

void PageConfig(ImVec2 o, float W)
{
    PageHeader(o, "Config", "The files behind everything. Changes apply to the next game.");
    {
        const float bw = BtnWidth("Open folder", I_Folder, nullptr, 12.5f);
        if (Btn("##cof", ImVec2(o.x + W - bw, o.y + 2 * S), 36 * S, "Open folder", B_Secondary, I_Folder, nullptr, bw, 12.5f))
            bridge::open_config_folder();
    }
    float y = o.y + 62 * S * D();
    // location
    {
        const ImVec2 a(o.x, y), b(o.x + W, y + 50 * S);
        Card(a, b);
        DrawIcon(I_Folder, ImVec2(a.x + 24 * S, a.y + 25 * S), 15, P.text3);
        static std::string dir = bridge::config_dir();
        TxtClip(F_mono, 12, ImVec2(a.x + 44 * S, a.y + (50 * S - TextSize(F_mono, 12, "A").y) * 0.5f), P.text2, dir, W - 80 * S);
        y = b.y + 16 * S * D();
    }
    const char* views[] = { "Simplified", "Raw JSON" };
    static int shown_view = g_cfg_view;
    static double view_at = 0;
    if (Segmented("##cv", ImVec2(o.x, y), 280 * S, 40 * S, views, 2, &g_cfg_view) || shown_view != g_cfg_view) {
        shown_view = g_cfg_view; view_at = ATime();
    }
    if (g_cfg_view == 0 && g_raw_editing) Txt(Body(), 11.5f, ImVec2(o.x + 296 * S, y + 13 * S), P.warn, "You have an unsaved Raw JSON edit");
    y += 40 * S + 16 * S * D();
    float h;
    {
        FadeIn fade(view_at, 0.26f, 8.f);
        h = g_cfg_view == 0 ? ConfigSimplified(ImVec2(o.x, y), W) : ConfigRaw(ImVec2(o.x, y), W);
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y + h));
    ImGui::Dummy(ImVec2(1, 8 * S));
}
