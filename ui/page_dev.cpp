// page_dev.cpp: the Dev page. Only in the Dev build (the Dev configuration, which defines
// OPTIMIZER_DEV; output x64\Dev\optimizer.exe): testing tools that change or fake things live
// here, so none of them ship. Read-only diagnostics for users belong in the `dev` commands instead.
#include "ui_pch.h"
#include "ui_shared.h"

#ifdef OPTIMIZER_DEV

// A card of buttons, each running a command as if typed on the Output page (window dev
// commands first, then the engine's). Buttons wrap onto new lines.
struct DevAction { const char* label; const char* command; };

static float DevCard(const char* title, const char* caption, const DevAction* acts, int n, ImVec2 p, float w)
{
    const float pad = 16 * S, bh = 30 * S, gap = 8 * S;
    // lay the buttons out first, to know the card's height
    float x = p.x + pad, y = p.y + 44 * S;
    std::vector<ImVec2> pos(n);
    for (int i = 0; i < n; ++i) {
        const float bw = BtnWidth(acts[i].label, I_None, nullptr, 12);
        if (x + bw > p.x + w - pad && x > p.x + pad) { x = p.x + pad; y += bh + gap; }
        pos[i] = ImVec2(x, y);
        x += bw + gap;
    }
    const float h = (y + bh + pad) - p.y;
    Card(p, p + ImVec2(w, h));
    Txt(Semi(), 12.5f, p + ImVec2(pad, 13 * S), P.text, title);
    if (caption) {
        const ImVec2 ts = TextSize(Semi(), 12.5f, title);
        Txt(Body(), 11, p + ImVec2(pad + ts.x + 10 * S, 15 * S), P.text3, caption);
    }
    for (int i = 0; i < n; ++i) {
        ImGui::PushID(i);
        ImGui::PushID(title);
        if (Btn("##dev", pos[i], bh, acts[i].label, B_Secondary, I_None, nullptr, 0, 12)) {
            const std::string line = acts[i].command;
            bridge::log_line("> " + line);
            if (!UiDevCommand(line)) bridge::submit_input(line);
        }
        ImGui::PopID();
        ImGui::PopID();
    }
    return h;
}

// Live view of the store: what a restore (or crash recovery) would put back right now (re-read once a
// second, whenever the window draws), and who holds each setting: a session's tweaks, the Keep on
// items (always:...), game launch settings (launch:...).
static float NotesCard(ImVec2 p, float w)
{
    static std::vector<std::string> notes;
    static double at = -10;
    if (Now() - at > 1.0) { at = Now(); notes = bridge::restore_notes(); }
    const float pad = 16 * S, lh = 17 * S;
    const int shown = std::min((int)notes.size(), 14);
    const float h = 44 * S + std::max(1, shown + (notes.size() > 14 ? 1 : 0)) * lh + pad - 4 * S;
    Card(p, p + ImVec2(w, h));
    Txt(Semi(), 12.5f, p + ImVec2(pad, 13 * S), P.text, "Saved originals");
    const ImVec2 ts = TextSize(Semi(), 12.5f, "Saved originals");
    Txt(Body(), 11, p + ImVec2(pad + ts.x + 10 * S, 15 * S), P.text3,
        (std::to_string(notes.size()) + " saved: what a restore would put back now").c_str());
    float y = p.y + 42 * S;
    if (notes.empty()) Txt(Body(), 11.5f, ImVec2(p.x + pad, y), P.text2, "Nothing saved. Start a session to see them appear.");
    for (int i = 0; i < shown; ++i, y += lh)
        TxtClip(F_mono, 11, ImVec2(p.x + pad, y), P.text2, notes[i], w - 2 * pad);
    if (notes.size() > 14)
        Txt(Body(), 11, ImVec2(p.x + pad, y), P.text3, ("and " + std::to_string(notes.size() - 14) + " more (dev state lists them all)").c_str());
    return h;
}

void PageDev(ImVec2 o, float W)
{
    PageHeader(o, "Dev", "Testing tools. Only in the Dev build: none of this is in the exe you ship.");
    float y = o.y + 62 * S * D();
    const float gap = 14 * S * D();

    static const DevAction screens[] = {
        { "Welcome screen", "dev hello" }, { "Tour", "dev tour" }, { "Toast", "dev toast Hello from the Dev page" },
        { "Frame-time readout", "dev fps" },
    };
    y += DevCard("Screens", "replay the window's one-time screens", screens, IM_ARRAYSIZE(screens), ImVec2(o.x, y), W) + gap;

    static const DevAction notices[] = {
        { "Update available", "dev notice update" }, { "Milestone", "dev notice milestone" },
        { "What's new", "dev notice new" }, { "Session summary", "dev notice session" },
        { "Reset closed notices", "dev notices reset" },
    };
    y += DevCard("Notice card", "show any card now", notices, IM_ARRAYSIZE(notices), ImVec2(o.x, y), W) + gap;

    static const DevAction sessions[] = {
        { "Fake game session", "dev fakegame" }, { "Crash now", "dev crash" }, { "Shutdown restore (quits)", "dev shutdown" },
    };
    y += DevCard("Sessions", "a real session on a stand-in window, or a crash / shutdown to test that everything goes back",
                 sessions, IM_ARRAYSIZE(sessions), ImVec2(o.x, y), W) + gap;
    y += NotesCard(ImVec2(o.x, y), W) + gap;

    static const DevAction pretend[] = {
        { "Halloween night", "dev date 10-31" }, { "After Halloween 2026", "dev date 2026-11-02" }, { "Real date", "dev date off" },
        { "4 cores", "dev hw cores 4" }, { "No NVIDIA / AMD", "dev hw nogpu" }, { "Windows 10", "dev hw build 19045" },
        { "Real hardware", "dev hw off" },
    };
    y += DevCard("Pretend", "another date for seasons, or weaker hardware to see tweaks locked (until you quit)",
                 pretend, IM_ARRAYSIZE(pretend), ImVec2(o.x, y), W) + gap;

    static const DevAction updates[] = {
        { "Fake update available", "dev fakeupdate on" }, { "Open About", "dev page about" },
        { "Stop faking", "dev fakeupdate off" },
    };
    y += DevCard("Updates", "pretends a newer version is out; Update now only walks through the steps",
                 updates, IM_ARRAYSIZE(updates), ImVec2(o.x, y), W) + gap;

    static const DevAction seasons[] = {
        { "Halloween on", "dev season halloween" }, { "Christmas on", "dev season christmas" }, { "No season", "dev season off" },
        { "Follow the date", "dev season auto" }, { "Burst", "dev season burst" },
        { "Christmas Day", "dev date 12-25" }, { "Today", "dev date off" },
    };
    y += DevCard("Seasons", "for this session only", seasons, IM_ARRAYSIZE(seasons), ImVec2(o.x, y), W) + gap;

    static const DevAction checks[] = {
        { "Report", "dev report" }, { "State", "dev state" }, { "Release notes", "dev notes" },
        { "WMI", "dev wmi" }, { "FPS test", "dev fpstest" }, { "Import scan", "dev scan" }, { "Paths", "dev paths" },
    };
    y += DevCard("Engine", "results print on the Output page", checks, IM_ARRAYSIZE(checks), ImVec2(o.x, y), W);

    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(1, 8 * S));
}

#endif
