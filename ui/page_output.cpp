// page_output.cpp: Output page: log view, command box, and the window-side dev commands.
#include "ui_pch.h"
#include "ui_shared.h"

// ============================================================
// PAGE: OUTPUT
// ============================================================

static int  g_out_filter = 0;   // 0 all, 1 actions, 2 warnings, 3 errors
static bool g_out_autoscroll = true;
static char g_cmd[256] = {};
static std::vector<std::string> g_cmd_hist;
static int  g_cmd_hist_pos = -1;
static bool g_cmd_refocus = false;
static bool g_cmd_focused = false;   // last frame's focus, for the input border

enum LineKind { LK_Info, LK_Action, LK_Warn, LK_Error, LK_Input };

static LineKind Classify(const std::string& t)
{
    if (t.rfind("> ", 0) == 0) return LK_Input;
    if (t.find("[ERROR]") != std::string::npos || t.find("[FATAL]") != std::string::npos ||
        t.find("[CONFIG-ERROR]") != std::string::npos) return LK_Error;
    if (t.find("[WARN") != std::string::npos) return LK_Warn;
    if (t.empty() || t[0] != '[') return LK_Info;
    static const char* quiet[] = { "[INIT]", "[STATE]", "[TRAY]", "[DIAG]", "[AUDIT]", "[CONFIG]", "[VIEW]" };
    for (const char* q : quiet) if (t.rfind(q, 0) == 0) return LK_Info;
    return LK_Action;
}

static bool OutFilter(LineKind k)
{
    switch (g_out_filter) {
    case 1: return k == LK_Action || k == LK_Input;
    case 2: return k == LK_Warn || k == LK_Error;
    case 3: return k == LK_Error;
    default: return true;
    }
}

static int CmdHistoryCallback(ImGuiInputTextCallbackData* d)
{
    if (d->EventFlag != ImGuiInputTextFlags_CallbackHistory || g_cmd_hist.empty()) return 0;
    if (d->EventKey == ImGuiKey_UpArrow)
        g_cmd_hist_pos = g_cmd_hist_pos < 0 ? (int)g_cmd_hist.size() - 1 : std::max(0, g_cmd_hist_pos - 1);
    else if (d->EventKey == ImGuiKey_DownArrow && g_cmd_hist_pos >= 0)
        g_cmd_hist_pos = g_cmd_hist_pos + 1 >= (int)g_cmd_hist.size() ? -1 : g_cmd_hist_pos + 1;
    d->DeleteChars(0, d->BufTextLen);
    if (g_cmd_hist_pos >= 0) d->InsertChars(0, g_cmd_hist[g_cmd_hist_pos].c_str());
    return 0;
}

void PageOutput(ImVec2 o, float W, float H)
{
    PageHeader(o, "Output", "Live log, also saved to optimizer.log");
    {
        float x = o.x + W;
        float w;
        w = BtnWidth("Clear", I_None, nullptr, 12.5f); x -= w;
        if (Btn("##clr", ImVec2(x, o.y + 2 * S), 36 * S, "Clear", B_Ghost, I_None, nullptr, w, 12.5f)) {
            bridge::clear_log(); g_log.clear();
        }
        w = BtnWidth("Open log file", I_None, nullptr, 12.5f); x -= w + 8 * S;
        if (Btn("##olf", ImVec2(x, o.y + 2 * S), 36 * S, "Open log file", B_Secondary, I_None, nullptr, w, 12.5f))
            bridge::open_log_file();
        w = BtnWidth("Copy", I_None, nullptr, 12.5f); x -= w + 8 * S;
        if (Btn("##cpy", ImVec2(x, o.y + 2 * S), 36 * S, "Copy", B_Secondary, I_None, nullptr, w, 12.5f)) {
            std::string all;
            for (auto& l : g_log) if (OutFilter(Classify(l.text))) all += l.time + "  " + l.text + "\n";
            ImGui::SetClipboardText(all.c_str());
        }
    }
    float y = o.y + 56 * S * D();
    {
        const char* names[] = { "All", "Actions", "Warnings", "Errors" };
        float x = o.x, cw;
        for (int i = 0; i < 4; ++i) {
            ImGui::PushID(i);
            if (Chip("##f", ImVec2(x, y), names[i], nullptr, g_out_filter == i, &cw)) g_out_filter = i;
            ImGui::PopID();
            x += cw + 6 * S;
        }
        const char* al = "Auto-scroll";
        ImVec2 as = TextSize(Body(), 12, al);
        float tx = o.x + W - 38 * S;
        Toggle("##as", ImVec2(tx, y + 5 * S), &g_out_autoscroll);
        Txt(Body(), 12, ImVec2(tx - 10 * S - as.x, y + (32 * S - as.y) * 0.5f), P.text2, al);
    }
    y += 32 * S + 12 * S * D();

    const float cmd_h = 44 * S;
    const float log_h = o.y + H - cmd_h - 12 * S - y;

    // log panel
    ImVec2 la(o.x, y), lb(o.x + W, y + log_h);
    DL()->AddRectFilled(la, lb, P.log_bg, Rad(14));
    DL()->AddRect(la, lb, P.line_soft, Rad(14), 0, 1.f);
    ImGui::SetCursorScreenPos(la + ImVec2(1, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14 * S, 10 * S));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    if (ImGui::BeginChild("##log", lb - la - ImVec2(2, 2), ImGuiChildFlags_AlwaysUseWindowPadding,
        ImGuiWindowFlags_HorizontalScrollbar)) {
        FadeIn log_fade(g_page_at, 0.32f, 12.f);   // own draw list, so it needs its own copy of the page fade
        std::vector<int> idx;
        idx.reserve(g_log.size());
        for (int i = 0; i < (int)g_log.size(); ++i) if (OutFilter(Classify(g_log[i].text))) idx.push_back(i);
        ImGui::PushFont(F_mono, 11.5f);
        const float line_h = 21 * S;
        ImGuiListClipper clip;
        clip.Begin((int)idx.size(), line_h);
        while (clip.Step()) {
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
                const UiLogLine& l = g_log[idx[r]];
                LineKind k = Classify(l.text);
                ImVec2 p = ImGui::GetCursorScreenPos();
                ImU32 col = k == LK_Error ? P.danger : k == LK_Warn ? P.warn : k == LK_Input ? P.accent :
                    k == LK_Action ? P.text : P.text2;
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddText(ImVec2(p.x, p.y + 3 * S), P.text3, l.time.c_str());
                float tx = TextSize(F_mono, 11.5f, "00:00:00").x + 14 * S;
                dl->AddText(ImVec2(p.x + tx, p.y + 3 * S), col, l.text.c_str());
                float full = tx + TextSize(F_mono, 11.5f, l.text.c_str()).x;
                ImGui::Dummy(ImVec2(full, line_h));
            }
        }
        ImGui::PopFont();
        if (g_out_autoscroll && g_log_new) ImGui::SetScrollHereY(1.0f);
        if (idx.empty()) {
            ImVec2 p = ImGui::GetWindowPos();
            Txt(Body(), 12, p + ImVec2(14 * S, 12 * S), P.text3, g_log.empty() ? "Nothing logged yet." : "No lines match this filter.");
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    g_log_new = false;

    // command box
    const float cy = o.y + H - cmd_h;
    ImVec2 ca(o.x, cy), cb(o.x + W, cy + cmd_h);
    DL()->AddRectFilled(ca, cb, P.surf, Rad(12));
    DL()->AddRect(ca, cb, g_cmd_focused ? P.accent : P.line, Rad(12), 0, 1.f);
    Txt(F_mono, 13, ImVec2(ca.x + 14 * S, cy + (cmd_h - TextSize(F_mono, 13, ">").y) * 0.5f), P.accent, ">");
    const float runw = 64 * S;
    const char* hint = "help lists every command";
    ImVec2 hs = TextSize(Body(), 11, hint);
    Txt(Body(), 11, ImVec2(cb.x - runw - 14 * S - hs.x, cy + (cmd_h - hs.y) * 0.5f), P.text3, hint);
    ImGui::SetCursorScreenPos(ImVec2(ca.x + 32 * S, cy + (cmd_h - 12.5f * FS()) * 0.5f - 5 * S));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, 5 * S));
    ImGui::PushFont(F_mono, 12.5f);
    ImGui::SetNextItemWidth(W - 32 * S - runw - 30 * S - hs.x);
    if (g_cmd_refocus) { ImGui::SetKeyboardFocusHere(); g_cmd_refocus = false; }
    bool submit = ImGui::InputTextWithHint("##cmd", "Type a command, like status, panic now or mpo off", g_cmd, sizeof(g_cmd),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory, CmdHistoryCallback);
    g_cmd_focused = ImGui::IsItemActive();
    ImGui::PopFont();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    if (Btn("##run", ImVec2(cb.x - runw - 6 * S, cy + 6 * S), cmd_h - 12 * S, "Run", B_Secondary, I_None, nullptr, runw, 12.5f))
        submit = true;
    if (submit) {
        std::string line = g_cmd;
        if (!line.empty()) {
            if (!UiDevCommand(line)) bridge::submit_input(line);
            if (g_cmd_hist.empty() || g_cmd_hist.back() != line) g_cmd_hist.push_back(line);
            if (g_cmd_hist.size() > 50) g_cmd_hist.erase(g_cmd_hist.begin());
            g_out_autoscroll = true;
        }
        g_cmd[0] = 0;
        g_cmd_hist_pos = -1;
        g_cmd_refocus = true;
    }
}

// ============================================================
// DEV COMMANDS (window side)
// ============================================================
// "dev ..." lines typed on the Output page land here first. The ones about the window
// itself are handled right here; everything else goes on to the engine (dev_command in
// optimizer.cpp), which also prints the full list for "dev help".
bool g_dev_fps = false;   // frame time readout in the title bar

bool UiDevCommand(const std::string& line)
{
    std::vector<std::string> a;
    { std::string w; for (char c : line) { if (c == ' ') { if (!w.empty()) a.push_back(w); w.clear(); } else w += c; } if (!w.empty()) a.push_back(w); }
    if (a.size() < 2 || Lower(a[0]) != "dev") return false;
    const std::string sub = Lower(a[1]);
    const std::string arg = a.size() > 2 ? Lower(a[2]) : "";
    auto say = [](const std::string& s) { bridge::log_line(s); };
    auto echo = [&]() { say("> " + line); };

    if (sub == "notices") {
        echo();
        if (arg == "reset") {
            g_set.notices_seen.clear(); g_set.last_version.clear(); g_set.notices = true; MarkDirty();
            g_ib.clear(); g_ib_cur = 0; g_ib_at = -1; g_ib_out_at = -1; g_ib_built = false; g_ib_ready_at = -1; g_ib_replay = true;
            say("[DEV] Every notice will show again in a second (what's new included)");
            return true;
        }
        say(std::string("[DEV] Notice card is ") + (g_set.notices ? "on" : "off (Settings > Behavior)") +
            ", last what's new seen for v" + (g_set.last_version.empty() ? std::string("(none)") : g_set.last_version));
        if (g_ib.empty()) say("  Waiting: nothing");
        for (size_t i = 0; i < g_ib.size(); ++i)
            say(std::string("  Waiting: ") + ((int)i == g_ib_cur ? "> " : "  ") + g_ib[i].title + "   [" + g_ib[i].key + "]");
        if (g_set.notices_seen.empty()) say("  Closed: nothing yet");
        for (auto& k : g_set.notices_seen) say("  Closed: " + k);
        return true;
    }
    if (sub == "notice") {
        echo();
        InboxItem it;
        const std::string tag = "test:" + std::to_string((long long)(ATime() * 1000));
        if (arg == "update") it = { tag, 0, "Version 9.9 is available", "A test card. Updating takes a few seconds and restarts Optimizer; your settings stay.", "Update now" };
        else if (arg == "milestone") it = { tag, 1, "100 hours optimized", "A test card. That's how long Optimizer has kept your games tuned.", "See history" };
        else if (arg == "new") it = { tag, 2, "What's new in v" + g_st.version, "A test card. The release notes cover everything that changed.", "See what's new" };
        else if (arg == "session") {
            bridge::history(g_hist);
            if (g_hist.empty()) { say("[DEV] No sessions in History yet"); return true; }
            it = IbSessionCard(g_hist.back(), (int)g_hist.size() - 1);
            it.key = tag;
        }
        else { say("Usage: dev notice update | milestone | new | session"); return true; }
        if (!g_set.notices || !g_set.tour_done) say("[DEV] Note: the card only shows with notices on and the tour finished");
        g_ib.insert(g_ib.begin(), it);   // front of the queue, on screen now
        g_ib_cur = 0; g_ib_at = ATime(); g_ib_dist = 28.f; g_ib_out_at = -1; g_ib_dev = true;
        say("[DEV] Test card shown (buttons work; closing it isn't remembered)");
        return true;
    }
    if (sub == "milestones") {
        echo();
        bridge::lifetime(g_life);
        const double secs = g_life.seconds;
        const time_t first = ParseCtime(g_life.first_session);
        const int n = g_life.sessions;
        auto next = [](double v, std::initializer_list<int> steps) { for (int st : steps) if (v < st) return st; return 0; };
        const int nh = next(secs / 3600.0, { 10, 25, 50, 100, 250, 500, 1000, 2500, 5000 });
        const int ns = next(n, { 25, 50, 100, 250, 500, 1000, 2500, 5000 });
        char b[160];
        snprintf(b, sizeof(b), "  Hours optimized: %.1f%s", secs / 3600.0, nh ? (" (next: " + std::to_string(nh) + ")").c_str() : "");
        say(b);
        say("  Sessions: " + std::to_string(n) + (ns ? " (next: " + std::to_string(ns) + ")" : ""));
        if (first) {
            tm d{}; localtime_s(&d, &first);
            char ds[64]; strftime(ds, sizeof(ds), "%Y-%m-%d", &d);
            say(std::string("  First session: ") + ds + ", " + std::to_string((int)(difftime(time(nullptr), first) / 86400.0)) + " days ago");
        }
        else say("  First session: none yet");
        return true;
    }
    if (sub == "tour") {
        echo();
        // dev tour [full] [step]: the quick tour, or the full one, optionally from a step
        const bool full = arg == "full";
        const std::string step = full ? (a.size() > 3 ? a[3] : std::string()) : arg;
        StartTour(full);
        if (!step.empty()) g_tour = std::clamp(atoi(step.c_str()) - 1, 0, TourCount() - 1), g_page = TourStepAt(g_tour).page;
        return true;
    }
    if (sub == "hello") { echo(); g_hello_pending = true; return true; }
    if (sub == "toast") {
        echo();
        std::string t;
        for (size_t i = 2; i < a.size(); ++i) t += (i > 2 ? " " : "") + a[i];
        Notice(t.empty() ? "This is a toast" : t);
        return true;
    }
    if (sub == "season") {
        echo();
        if (arg == "halloween") { g_season_secret = SEASON_HALLOWEEN; g_season_block = false; say("[DEV] Halloween on for this session"); }
        else if (arg == "christmas") { g_season_secret = SEASON_CHRISTMAS; g_season_block = false; say("[DEV] Christmas on for this session"); }
        else if (arg == "off") { g_season_secret = SEASON_NONE; g_season_block = true; say("[DEV] No season for this session"); }
        else if (arg == "auto") { g_season_secret = SEASON_NONE; g_season_block = false; say("[DEV] Seasons follow the date again"); }
        else if (arg == "burst" || arg == "bats") {
            if (!Anim()) say("[DEV] Animations are off, so nothing flies");
            else if (CurrentSeason() == SEASON_NONE) say("[DEV] No season is on, so there's nothing to burst");
            StartSeasonBurst(ImVec2(-1, -1));
        }
        else {
            say(std::string("[DEV] Season now: ") + SeasonName(CurrentSeason()) + ", seasonal looks " + (g_set.seasons ? "on" : "off") +
                (g_set.season_force.empty() ? std::string() : ", picked in Settings: " + g_set.season_force));
            say("Usage: dev season halloween | christmas | off | auto | burst");
        }
        return true;
    }
#ifdef OPTIMIZER_DEV
    if (sub == "date") {   // Dev build only: pretend another date (seasons, greetings)
        echo();
        int y = 0, m = 0, d = 0;
        if (arg == "off") { g_dev_year = g_dev_month = g_dev_day = 0; say("[DEV] Back to today's date"); return true; }
        if (sscanf_s(arg.c_str(), "%d-%d-%d", &y, &m, &d) == 3 && y > 2000) {}
        else if (sscanf_s(arg.c_str(), "%d-%d", &m, &d) == 2) y = 0;
        else { say("Usage: dev date MM-DD | YYYY-MM-DD | off   (e.g. dev date 10-31)"); return true; }
        if (m < 1 || m > 12 || d < 1 || d > 31) { say("[DEV] That's not a date"); return true; }
        g_dev_year = y; g_dev_month = m; g_dev_day = d;
        say("[DEV] Pretending it's " + (y ? std::to_string(y) + "-" : std::string()) + std::to_string(m) + "-" + std::to_string(d) +
            ": seasons now go by that. Season: " + SeasonName(CurrentSeason()));
        return true;
    }
#endif
    if (sub == "fps") { echo(); g_dev_fps = !g_dev_fps; say(std::string("[DEV] Frame time readout ") + (g_dev_fps ? "on (title bar)" : "off")); return true; }
    if (sub == "page") {
        echo();
        for (int i = 0; i < PG_COUNT; ++i)
            if (Lower(PAGE_NAMES[i]) == arg || std::to_string(i) == arg) { g_page = i; return true; }
        std::string names;
        for (int i = 0; i < PG_COUNT; ++i) names += (i ? ", " : "") + Lower(PAGE_NAMES[i]);
        say("Usage: dev page <" + names + ">");
        return true;
    }
    if (sub == "ui") {
        echo();
        json j = json::parse(bridge::ui_settings(), nullptr, false);
        if (j.is_discarded()) { say("[DEV] Couldn't read the window settings"); return true; }
        for (auto& l : [&] { std::vector<std::string> v; std::string cur; for (char c : j.dump(2)) { if (c == '\n') { v.push_back(cur); cur.clear(); } else cur += c; } v.push_back(cur); return v; }())
            say("  " + l);
        return true;
    }
    return false;   // the engine's (report, paths, config, ...) or unknown: let it answer
}
