// ============================================================
// dev/ui_preview.cpp -- runs the real ui.cpp against fake data.
//
// No admin, no system changes: every bridge:: call below is a stub
// that only edits in-memory sample state. Used to iterate on the
// UI and to render screenshots:
//
//   ui_preview.exe                       interactive window
//   ui_preview.exe --shot out.bmp --page 2 [--tab 1] [--idle] [--dpi 1.0] [--mode streaming]
//                  [--quitting] [--anim] [--frames N] [--open <tweak key>] [--hello] [--tour N] [--show gameset:<exe>|hist:<n>|fonts] [--sent]   (quit overlay / keep animations, N frames)
//
// Pages: 0 Overview, 1 Games, 2 Tweaks, 3 Detection, 4 History, 5 Output, 6 Settings
// Build: dev\build_preview.cmd
// ============================================================
#include "../ui/ui.h"
#include "../engine/version.h"
#include <shellapi.h>
#include <psapi.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "psapi.lib")

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <map>
#include <string>
#include <thread>
#include <vector>

void ui_dev_set_page(int page);
void ui_dev_set_settings_tab(int tab);
void ui_dev_force_visible();
void ui_dev_set_animations(bool on);
void ui_dev_hello();
void ui_dev_fill_graphs();
void ui_dev_tour(int step);
void ui_dev_open(const char* what);
void ui_dev_command(const char* line);
void ui_dev_stats(unsigned& fast, unsigned& occluded, double& present_ms);
void ui_dev_atlas(int& w, int& h, int& textures);
void ui_dev_open_tweak(const char* key);
void ui_dev_scroll_log(const wchar_t* path);
void ui_dev_mouse(float x, float y, float wheel);

// ---- fake engine state ----
static bool g_idle = false;
static bool g_long_history = false;   // --longhistory
static bool g_paused = false;
static std::string g_mode = "aggressive";
static bool g_quitting = false;
static DWORD g_quit_tick = 0;
static std::string g_ui_json = "{}";
static std::map<std::string, bool> g_cfg_bools = { {"notifications", true}, {"panic_hotkey", true} };
static bool g_detect = true;
static bool g_startup = false;
static std::vector<UiLogLine> g_lines;
static uint64_t g_seq = 0;
static std::vector<UiGame> g_games_list = {
    { "cs2.exe", "balanced", "steam", "C:\\Windows\\explorer.exe", true, 0, "", 1, 3, 4 },   // any exe works for the icon preview
    { "rustclient.exe", "aggressive", "steam", "C:\\Windows\\System32\\notepad.exe", true, 2 },
    { "fortniteclient-win64-shipping.exe", "aggressive", "epic", "", true, 0 }, { "gta5.exe", "", "steam", "", true, 0, "Grand Theft Auto V" },
    { "valorant.exe", "", "none", "", false, 0 },
};
static std::map<std::string, UiFlags> g_game_over = { { "rustclient.exe", { {"ram_cleaner", true}, {"wifi_scan_disable", false} } } };
static std::vector<std::pair<std::string, bool>> g_features = {
    {"priority_boost", true}, {"timer_resolution", true}, {"cpu_unpark", true}, {"performance_plan", true},
    {"cstate_disable", true}, {"force_boost", true}, {"smt_optimize", true}, {"cpu_set_isolation", false},
    {"numa_affinity", false}, {"background_affinity_isolation", false},
    {"explorer_priority_tweak", true}, {"io_priority", true}, {"standby_cleaner", true},
    {"working_set_trim", true}, {"ram_cleaner", false},
    {"prefetch_disable", true}, {"network_optimizations", true}, {"net_advanced", true},
    {"service_suspend", true}, {"gamebar_disable", true}, {"visual_effects_disable", true},
    {"fso_disable", false}, {"usb_power_disable", true}, {"audio_latency", true}, {"disk_write_cache", true},
    {"defender_exclusion", false}, {"close_apps", true}, {"gpu_priority", true},
    {"dwm_priority", true}, {"power_throttle_disable", true},
    {"perf_monitor", true}, {"wifi_scan_disable", true}, {"pcie_power_disable", true}, {"memory_priority", true},
    {"hybrid_pcores", true}, {"windowed_flip", true}, {"gpu_preference", true}, {"gpu_low_latency", true},
};

static void add_line(const char* t, const std::string& s) { g_lines.push_back({ ++g_seq, t, s }); }

static void seed_log()
{
    add_line("20:01:02", "[INIT] Starting Optimizer...");
    add_line("20:01:02", "[INIT] Power source: ac");
    add_line("20:01:02", "[INIT] Mode: aggressive");
    add_line("20:03:14", "[DETECTED] cs2.exe");
    add_line("20:03:15", "[APPLY] Optimizing cs2.exe with mode 'aggressive'");
    add_line("20:03:15", "[PRIORITY] cs2.exe and 2 children set to High");
    add_line("20:03:15", "[TIMER] Resolution set to 0.5 ms");
    add_line("20:03:15", "[NET] Nagle disabled on 1 adapter");
    add_line("20:03:16", "[SVC] Stopped: SysMain");
    add_line("20:03:16", "[SVC] Stopped: WSearch");
    add_line("20:03:16", "[WARN] [CPU] CPU-set isolation skipped: 6 cores");
    add_line("20:03:23", "[MEM] Standby list flushed, 1842 MB freed");
    add_line("20:03:31", "[STATE] Waiting for game to close...");
    add_line("21:45:32", "> status");
    add_line("21:45:32", "Session: active -- 31 optimizations applied, 102m 18s elapsed");
    add_line("21:46:02", "[ERROR] [FEEDBACK] Could not send (no internet)");
}

namespace bridge {
static UiPreset* find_preset(const std::string& k);
void g_fb_state_set(int v);
void log_line(const std::string& text) { add_line("00:00:00", text); }
void status(UiStatus& s)
{
    s.version = std::to_string(OPT_VER_MAJOR) + "." + std::to_string(OPT_VER_MINOR);   // engine/version.h, like the real app shows it
    s.quitting = g_quitting;
    if (g_quitting && g_quit_tick && GetTickCount() - g_quit_tick > 3000) PostQuitMessage(0);
    s.session_active = !g_idle;
    s.paused = g_paused;
    s.detection_on = g_detect;
    s.game = g_idle ? "" : "cs2.exe";
    s.games_running.clear();
    if (!g_idle) s.games_running = { "cs2.exe", "rustclient.exe" };
    s.mode = g_mode;
    s.elapsed_sec = 6138;
    s.active_features.clear();
    if (!g_idle) if (UiPreset* p = find_preset(g_mode)) for (auto& f : p->features) if (f.second) s.active_features.push_back(f.first);
    s.total_features = (int)g_features.size();
    s.games_configured = (int)g_games_list.size();
    { static int t = 0; ++t;   // wobble a bit so the graphs have something to draw
      s.cpu = 30 + 12 * std::sin(t * 0.21) + 6 * std::sin(t * 0.67); s.mem = 41 + 2 * std::sin(t * 0.05);
      s.gpu = g_idle ? 4 : 62 + 18 * std::sin(t * 0.33); } s.mem_used_gb = 13.1; s.mem_total_gb = 31.9;
    s.cpu_name = "AMD Ryzen 5 5600X 6-Core Processor";
    s.gpu_name = "NVIDIA GeForce RTX 3070";
    s.cpu_cores = 6; s.cpu_threads = 12; s.numa_nodes = 1;
    s.fps = g_idle ? -1 : 187;
    s.last_game = "fortniteclient-win64-shipping.exe"; s.last_duration_sec = 11100;
}
static std::vector<UiPreset> g_preset_list;
static void seed_presets()
{
    UiFlags safe = g_features, bal = g_features, agg = g_features;
    for (auto& f : safe) if (f.first != "priority_boost" && f.first != "timer_resolution" &&
        f.first != "io_priority" && f.first != "gamebar_disable" && f.first != "dwm_priority") f.second = false;
    for (auto& f : agg) if (f.first != "defender_exclusion") f.second = true;
    UiFlags rec = bal;
    for (auto& f : rec) if (f.first == "background_affinity_isolation") f.second = true;
    g_preset_list = { { "recommended", "Recommended", "Picked for this PC's hardware", true, rec },
                      { "safe", "Safe", "Low-risk tweaks only", true, safe },
                      { "balanced", "Balanced", "The middle ground", true, bal },
                      { "aggressive", "Aggressive", "More aggressive (use carefully)", true, agg } };
    UiFlags st = bal;
    for (auto& f : st) if (f.first == "service_suspend" || f.first == "close_apps") f.second = false;
    g_preset_list.push_back({ "streaming", "Streaming", "Custom preset", false, st });
}
static UiPreset* find_preset(const std::string& k) { for (auto& p : g_preset_list) if (p.key == k) return &p; return nullptr; }
void presets(std::vector<UiPreset>& out) { out = g_preset_list; }
std::string save_preset(const std::string& key, const std::string& name, const UiFlags& f)
{
    if (name.empty()) return "";
    if (UiPreset* p = find_preset(key)) { p->name = name; p->features = f; return key; }
    std::string k;
    for (char c : name) k += (char)(isalnum((unsigned char)c) ? tolower((unsigned char)c) : '-');
    while (find_preset(k)) k += "-2";
    g_preset_list.push_back({ k, name, "Custom preset", false, f });
    return k;
}
void delete_preset(const std::string& key)
{
    for (size_t i = 3; i < g_preset_list.size(); ++i) if (g_preset_list[i].key == key) { g_preset_list.erase(g_preset_list.begin() + i); break; }
    if (g_mode == key) g_mode = "balanced";
}
void set_feature(const std::string& k, bool on)
{
    UiPreset* p = find_preset(g_mode);
    if (p && !p->builtin) for (auto& f : p->features) if (f.first == k) f.second = on;
}
void set_mode(const std::string& m) { g_mode = m; }
void set_detection(bool on) { g_detect = on; }
bool config_bool(const char* k, bool def) { auto it = g_cfg_bools.find(k); return it == g_cfg_bools.end() ? def : it->second; }
void set_config_bool(const char* k, bool v) { g_cfg_bools[k] = v; }
static int g_upd_state = 3;   // --update N picks another (5: a test build newer than any release)
void update_info(std::string& latest, int& state) { latest = "3.1"; state = g_upd_state; }
std::vector<std::string> restore_notes()
{
    return { "plan:active (performance_plan)",
             "reg:HKCU\\System\\GameConfigStore|GameDVR_Enabled (always:gamebar, gamebar_disable)",
             "prio:dwm.exe|1312|133745012345678901 (dwm_priority)",
             "svc:SysMain|running (service_suspend)" };
}
void check_updates() { g_upd_state = 2; }
void changelog(std::vector<UiRelease>& out, int& state)
{
    state = 2;
    out = {
        { "3.1", "2026-10-02", { { "New: Something", true }, { "Games can now be optimized two at a time, and this line is long enough to wrap onto a second line in the card", false },
                                    { "Preset files can be shared", false }, { "Fixes", true }, { "Fixed a leftover network rule after a crash", false } }, false, true },
        { "3.0", "2026-09-22", { { "Brand new window: presets, profiles, config editor and history", false }, { "Every tweak explains what it does for performance", false } }, true, false },
        { "2.9.1", "2026-07-07", { { "Crash recovery now restores every tweak", false } }, false, false },
    };
}
void load_changelog(bool) {}
static int g_fb_state = 0;
static DWORD g_fb_tick = 0;
bool feedback_available() { return true; }
int  feedback_state()
{
    if (g_fb_state == 1 && GetTickCount() - g_fb_tick > 1200) g_fb_state = 2;   // fake a send
    return g_fb_state;
}
void clear_feedback_state() { g_fb_state = 0; }
void g_fb_state_set(int v) { g_fb_state = v; }
void send_feedback(const std::string&, const std::string&, const std::string&, bool) { g_fb_state = 1; g_fb_tick = GetTickCount(); }
bool startup_enabled() { return g_startup; }
void set_startup(bool on) { g_startup = on; }
std::string ui_settings() { return g_ui_json; }
void save_ui_settings(const std::string& j) { g_ui_json = j; }
void log_since(uint64_t after, std::vector<UiLogLine>& out) { for (auto& l : g_lines) if (l.seq > after) out.push_back(l); }
void clear_log() { g_lines.clear(); }
void submit_input(const std::string& line) { add_line("21:50:00", "> " + line); add_line("21:50:00", "(preview: commands are not executed)"); }
void set_paused(bool p) { g_paused = p; }
void panic() { add_line("21:50:00", "[PANIC] Reverting every tweak now."); g_paused = true; }
void exit_app() { g_quitting = true; g_quit_tick = GetTickCount(); }   // fake a 3 s restore, then quit
void open_log_file() {}
void open_url(const char* url) { printf("open_url %s\n", url); }
void open_config_folder() {}
void games(std::vector<UiGame>& out) { out = g_games_list; }
void add_game(const std::string& exe, const std::string& mode, const std::string& l) { g_games_list.push_back({ exe, mode, l }); }
void set_game_mode(const std::string& exe, const std::string& mode) { for (auto& g : g_games_list) if (g.exe == exe) g.mode = mode; }
void remove_game(const std::string& exe) { for (size_t i = 0; i < g_games_list.size(); ++i) if (g_games_list[i].exe == exe) { g_games_list.erase(g_games_list.begin() + i); break; } }
void history(std::vector<UiSession>& out)
{
    const std::vector<std::string> tw = { "priority_boost", "timer_resolution", "cpu_unpark", "io_priority",
        "network_optimizations", "net_advanced", "gamebar_disable", "power_throttle_disable", "standby_cleaner" };
    out = { { "Wed Sep 10 20:10:00 2026", "cs2.exe", 3900, "balanced", tw, 0, 236.4, 139.8 },
            { "Fri Sep 12 21:40:00 2026", "cs2.exe", 5100, "balanced", tw, 0, 244.9, 151.3 },
            { "Sun Sep 14 18:20:00 2026", "cs2.exe", 2700, "balanced", tw, 0, 229.7, 133.6 },
            { "Tue Sep 16 20:55:00 2026", "cs2.exe", 4600, "aggressive", tw, 0, 258.1, 166.4 },
            { "Wed Sep 17 22:05:00 2026", "cs2.exe", 3300, "aggressive", tw, 0, 265.0, 174.8 },
            { "Thu Sep 18 19:30:00 2026", "fortniteclient-win64-shipping.exe", 11100 },
            { "Fri Sep 19 22:15:00 2026", "rustclient.exe", 3480, "aggressive", { "priority_boost", "io_priority", "power_throttle_disable" }, -1 },
            { "Sat Sep 20 18:00:00 2026", "cs2.exe", 4320, "balanced", tw, 1, 241.6, 148.2 },
            { "Sun Sep 21 20:03:00 2026", "cs2.exe", 6138, "aggressive", tw, 0, 262.3, 171.9 } };
    if (g_long_history)   // a year of play: enough for the milestone notices
        for (int i = 0; i < 120; ++i) out.insert(out.begin(), { "Mon Sep 01 20:00:00 2025", "cs2.exe", 3600, "balanced", {}, 0 });
}
void lifetime(UiLifetime& out)
{
    std::vector<UiSession> h;
    history(h);
    out = UiLifetime();
    out.sessions = (int)h.size() + 60;   // pretend older sessions were trimmed from the list
    for (auto& s : h) out.seconds += s.duration_sec;
    out.seconds += 60 * 3600.0;
    out.first_session = h.empty() ? "" : h.front().timestamp;
    out.games = { { "cs2.exe", 40, 55 * 3600.0 }, { "rustclient.exe", 12, 11 * 3600.0 } };
}
void blocked_tweaks(std::vector<std::pair<std::string, std::string>>& out)
{
    out = { { "cpu_set_isolation", "Needs 8+ cores, you have 6" }, { "numa_affinity", "Needs a CPU with two CCDs" },
            { "hybrid_pcores", "Needs P-cores and E-cores" },
            { "gpu_low_latency", "NVIDIA only. AMD: use Anti-Lag" },   // an AMD PC with one card
            { "gpu_preference", "Only one graphics card" } };
}
void find_game_paths() {}
static int g_scan_state = 0;
void scan_games() { g_scan_state = 2; }
void scan_results(std::vector<UiFoundGame>& out, int& state)
{
    state = g_scan_state;
    out.clear();
    if (state != 2) return;
    out = { { "Apex Legends", "r5apex_dx12.exe", "D:\\Games\\Apex\\r5apex_dx12.exe", "steam", false },
            { "Counter-Strike 2", "cs2.exe", "D:\\Steam\\cs2.exe", "steam", true },
            { "Fortnite", "fortniteclient-win64-shipping.exe", "C:\\Epic\\Fortnite.exe", "epic", true },
            { "Forza Horizon 5", "forzahorizon5.exe", "C:\\XboxGames\\FH5\\ForzaHorizon5.exe", "xbox", false },
            { "Overwatch", "overwatch.exe", "C:\\Overwatch\\Overwatch.exe", "battlenet", false },
            { "The Witcher 3", "witcher3.exe", "C:\\GOG\\witcher3.exe", "gog", false },
            { "VALORANT", "valorant-win64-shipping.exe", "C:\\Riot\\VALORANT-Win64-Shipping.exe", "riot", false } };
}
void import_games(const std::vector<UiFoundGame>& picked)
{
    for (auto& f : picked) g_games_list.push_back({ f.exe, "", f.launcher, f.path, true, 0, f.name });
}
bool launch_game(const std::string&) { return true; }
void system_checks(std::vector<UiCheck>& out)
{
    out = { { "Windows Game Mode", "On", 0, "Windows gives the game priority for CPU and GPU time while it runs." },
            { "GPU scheduling", "Off", 1, "Hardware-accelerated GPU scheduling is off." },
            { "Power plan", "Balanced", 0, "Optimizer switches to a performance plan while a game runs." },
            { "RAM speed", "2133 of 3200 MT/s", 2, "Your RAM is rated for 3200 MT/s but runs at 2133." },
            { "Memory integrity", "On", 1, "Core isolation's Memory integrity costs a few percent in many games.", "Open", "vbs:open" },
            { "Timer requests", "Per app", 1, "Turning this on makes the timer tweak system-wide again.", "Turn on", "timer:on" },
            { "Multimedia scheduler", "Tuned", 0, "Network packets aren't throttled while games play.", "Undo", "mmcss:off" },
            { "Network speed", "Slowed down", 2, "TCP receive auto-tuning is disabled and RSS is disabled. Auto-tuning that isn't normal can cut your download speed a lot.", "Fix", "netspeed:fix" },
            { "System timer", "HPET forced", 2, "A boot setting forces Windows to use the HPET timer (useplatformclock), which tweak tools and guides set.", "Fix", "boottimer:fix" },
            { "CPU priority", "Not favoring games", 2, "Windows is set to give background programs as much CPU time as the window you're using (Win32PrioritySeparation is 0x28).", "Fix", "priosep:fix" },
            { "System files", "Scanning 45%", 1, "System File Checker is checking Windows' own files and repairing what it can. You can keep using your PC.", "", "" },
            { "Network adapter", "Not tuned", 1, "Your wired adapter has Energy-Efficient Ethernet and interrupt moderation on.", "Tune", "net:tune" },
            { "Restart", "Not needed", 0, "Nothing is waiting on a restart." } };
}
void check_action(const std::string& id) { printf("check_action %s\n", id.c_str()); }
void set_game_enabled(const std::string& exe, bool on) { for (auto& g : g_games_list) if (g.exe == exe) g.enabled = on; }
void set_game_name(const std::string& exe, const std::string& name) { for (auto& g : g_games_list) if (g.exe == exe) g.name = name; }
void game_overrides(const std::string& exe, UiFlags& out) { out = g_game_over[exe]; }
static std::map<std::string, UiTune> g_tunes = { { "cs2.exe", { 1, 2, "", { { "balanced", 2, 241.6, 148.2 }, { "aggressive", 1, 262.3, 171.9 } } } } };
void tune_status(const std::string& exe, UiTune& out) { out = g_tunes.count(exe) ? g_tunes[exe] : UiTune(); }
static bool g_fake_crash = false;   // --crash
bool last_crash(std::string& id, std::string& when) { if (!g_fake_crash) return false; id = "crash-20260923-191204"; when = "2026-09-23 19:12"; return true; }
void send_crash_report(const std::string&) {}
static bool g_fake_freeze = false;   // --freeze
bool last_freeze(bool& during, std::string& game, std::string& when)
{
    if (!g_fake_freeze) return false;
    during = false; game = "FortniteClient-Win64-Shipping.exe"; when = "2026-10-19 17:16";
    return true;
}
void send_freeze_report() {}
static std::vector<UiAlways> g_always = {
    { "power_plan", "High performance power plan", "Keeps Windows on Ultimate Performance (or High performance), so the CPU never drops to power-saving clocks.", "More power use at idle, and less battery life on a laptop.", true, true, 0 },
    { "nagle", "Nagle's algorithm off", "Small packets, like your inputs, are sent right away instead of being batched together.", "Takes effect after a restart.", false, true, 0 },
    { "nic_power", "Network adapter power saving off", "Windows stops putting your network adapter to sleep to save power.", "Takes effect after a restart.", false, true, 0 },
    { "usb_power", "USB power saving off", "USB ports and devices like your mouse and keyboard stop going to sleep.", "Takes effect when you replug them, or after a restart.", true, true, 0 },
    { "mem_compression", "Memory compression off", "Windows stops compressing memory, which saves CPU time. Best with 16 GB of RAM or more.", "Takes effect after a restart.", false, true, 0 },
    { "animations", "Window animations off", "Windows open, close and minimize instantly.", "", false, true, 0 },
    { "transparency", "Transparency effects off", "The taskbar, Start and windows stop blurring what's behind them, which saves a little GPU time.", "", false, true, 0 },
    { "fast_startup", "Fast startup off", "Shutting down really shuts down, so drivers start fresh each time. Fixes some driver and update problems.", "Startup takes a few seconds longer.", true, true, 0 },
    { "gamebar", "Game Bar capture off", "Turns off Xbox Game Bar's background recording, which costs FPS in some games.", "", true, true, 1 },
    { "mouse_accel", "Enhance pointer precision off", "Turns off Windows' mouse acceleration, so the same hand movement always moves the pointer the same distance.", "", true, true, 1 },
    { "sticky_keys", "Sticky Keys shortcut off", "Pressing Shift five times no longer pops up the Sticky Keys window in the middle of a game.", "", false, true, 1 },
    { "end_task", "End task on the taskbar", "Right-click a frozen game on the taskbar and pick End task to close it.", "Windows 11 23H2 or newer.", false, true, 1 },
    { "no_auto_reboot", "No restarts after updates while you're signed in", "Windows waits for you to restart instead of restarting on its own after an update.", "", false, true, 1 },
    { "delivery_opt", "Update sharing off", "Windows stops uploading updates to other PCs in the background (Delivery Optimization).", "", false, true, 1 },
    { "amd_antilag", "Radeon Anti-Lag on", "Turns on AMD's Anti-Lag in the Radeon driver, so what you do shows up on screen sooner. It only works inside games, so it can stay on.",
      "Left off on a card where Radeon Chill is on: the two can't run together.", true, true, 1 },
    { "telemetry", "Telemetry service off", "Turns off the Connected User Experiences and Telemetry service (DiagTrack), which sends usage data to Microsoft in the background.", "", false, true, 2 },
    { "tracking", "Telemetry, tracking and targeted ads off", "Diagnostic data to the minimum, and no advertising ID, app-launch tracking, activity history or feedback requests.", "", true, true, 2 },
    { "tips", "Tips, suggestions and ads off", "No tips, suggested apps, \"finish setting up\" prompts or ads in Windows, Start, Settings or on the lock screen.", "", true, true, 2 },
    { "edge_ads", "Edge ads and news feed off", "No news feed, shopping assistant, sponsored tiles or recommendations in Microsoft Edge.", "", false, true, 2 },
    { "copilot", "Copilot off", "Turns off Microsoft Copilot and removes its taskbar button.", "Takes effect after you sign out.", true, true, 2 },
    { "recall", "Recall and Click to Do off", "Stops Recall from taking and analyzing screenshots, and turns off Click to Do.", "Takes effect after you sign out.", true, true, 2 },
    { "ai_service", "AI service on demand", "Windows' AI service (WSAIFabricSvc) only starts when something needs it, instead of with Windows.", "Takes effect after a restart.", false, false, 2 },
    { "web_search", "Bing and highlights in search off", "Start search only searches your PC: no Bing results, Copilot or search highlights.", "Takes effect after you sign out.", true, true, 2 },
    { "widgets", "Widgets off", "Turns off the widgets board on the taskbar and lock screen, and the news it loads in the background.", "Takes effect after you sign out.", true, true, 2 },
    { "drag_tray", "Drag Tray off", "The share panel stops popping up at the top of the screen when you drag a file.", "", true, true, 2 },
    { "file_ext", "Show file extensions", "File Explorer shows the end of each file name, like .exe or .pdf, so you can tell what a file really is.", "", true, true, 2 },
};
void always_on(std::vector<UiAlways>& out) { out = g_always; }
void recommended(std::string& summary, std::vector<std::string>& reasons)
{
    summary = "6 cores / 12 threads, 32 GB of RAM, a desktop, an SSD";
    reasons = { "32 GB of RAM: memory compression goes off while you play, saving CPU time.",
                "Memory cleaners stay off: they make the game load its files again, which causes stutter.",
                "12 threads: background apps move off the cores the game uses.",
                "Ryzen boosts higher when idle cores can sleep, so C-states stay on.",
                "Wi-Fi: background network scans pause while you play, which removes ping spikes." };
}
bool always_on_locked() { return false; }
void set_always_on(const std::string& key, bool on)
{
    for (auto& a : g_always) if (a.key == key) {
        const bool refused = on && key == "widgets";   // what newer Windows 11 does with this one
        a.on = on && !refused;
        a.problem = refused ? "Windows didn't allow this change, so it isn't set. You can still turn widgets off yourself: Windows Settings, Personalization, Taskbar." : "";
    }
}
void start_tune(const std::string& exe) { g_tunes[exe] = { 1, 2, "", { { "balanced" }, { "aggressive" } } }; }
void cancel_tune(const std::string& exe) { g_tunes.erase(exe); }
void set_game_override(const std::string& exe, const std::string& key, int state)
{
    UiFlags& f = g_game_over[exe];
    for (size_t i = 0; i < f.size(); ++i) if (f[i].first == key) { f.erase(f.begin() + i); break; }
    if (state >= 0) f.emplace_back(key, state == 1);
    for (auto& g : g_games_list) if (g.exe == exe) g.overrides = (int)f.size();
}
bool export_preset(const std::string&, const std::wstring&, std::string&) { return true; }
std::string import_preset(const std::wstring&, std::string& err) { err = "Preview: import is not wired up"; return ""; }

// ---- config files / profiles (in-memory) ----
static std::map<std::string, int> g_cfg_ints = { {"ram_cleaner.interval_sec", 300} };
static std::vector<std::string> g_close = { "Discord.exe", "chrome.exe", "Spotify.exe", "EpicWebHelper.exe", "EADesktop.exe", "XboxPcAppFT.exe", "XboxApp.exe", "XboxGameOverlay.exe", "Xbox.TCUI.exe", "EABackgroundService.exe", "helperservice.exe", "XboxIdentityProvider.exe", "wallpaper64.exe", "AnyDesk.exe", "CurseForge.exe", "RiotClientServices.exe", "RiotClientUx.exe", "Client.exe", "gamingservices.exe", "RiotClientCrashHandler.exe" }, g_reopen = { "Discord.exe" };
static UiGroups g_groups = { {"ea", {"eadesktop.exe"}}, {"epic", {"epicgameslauncher.exe"}},
                             {"riot", {"riotclientservices.exe"}}, {"steam", {"steam.exe", "steamwebhelper.exe"}} };
static std::vector<UiProfile> g_profiles = { { "gaming_setup", "May 13 2026", 18432 }, { "work_setup", "Mar 28 2026", 17210 } };
static std::map<std::string, std::string> g_files = {
    { "config.json", "{\n  \"mode\": \"aggressive\",\n  \"dry_run\": false,\n  \"verbose_init\": false,\n  \"features\": {\n    \"auto_discovery\": true\n  },\n  \"ram_cleaner\": {\n    \"interval_sec\": 300,\n    \"flush_file_cache\": true,\n    \"empty_working_sets\": false\n  },\n  \"notifications\": true,\n  \"panic_hotkey\": true,\n  \"background_apps\": [\"Discord.exe\", \"chrome.exe\"]\n}\n" },
    { "games.json", "{\n  \"cs2.exe\": { \"mode\": \"balanced\", \"timer\": true, \"preserve_groups\": [\"steam\"] }\n}\n" },
    { "close_apps.json", "[\n  \"Discord.exe\",\n  \"chrome.exe\"\n]\n" },
    { "reopen_apps.json", "[\n  \"Discord.exe\"\n]\n" },
    { "process_groups.json", "{\n  \"steam\": [\"steam.exe\", \"steamwebhelper.exe\"]\n}\n" },
    { "presets.json", "{\n  \"streaming\": { \"name\": \"Streaming\", \"features\": { \"close_apps\": false } }\n}\n" },
};
static std::map<std::string, double> g_cfg_doubles = { {"timer_resolution_ms", 0.5} };
double config_double(const char* k, double def) { auto it = g_cfg_doubles.find(k); return it == g_cfg_doubles.end() ? def : it->second; }
void set_config_double(const char* k, double v) { g_cfg_doubles[k] = v; }
int  config_int(const char* k, int def) { auto it = g_cfg_ints.find(k); return it == g_cfg_ints.end() ? def : it->second; }
void set_config_int(const char* k, int v) { g_cfg_ints[k] = v; }
void news(std::vector<UiNews>& out)
{
    out.clear();
    if (!config_bool("news", true)) return;
    out.push_back({ "open-source", "Optimizer goes open source on January 1st",
                    "3.4 brings the full source code, Game and PC tweaks, and docs for anyone who wants to build on it. Come hang out in the Discord.", "2026-12-20", true });
    out.push_back({ "holidays", "Happy holidays", "Thanks for using Optimizer this year. Christmas is on until January 1st.", "2026-12-01", false });
}
void news_poke() {}
void set_offline(int level) { g_cfg_ints["offline"] = level; }
int  offline_firewall() { return config_int("offline", 0) == 2 ? 1 : 0; }
std::string config_dir() { return "C:\\Users\\you\\AppData\\Local\\Optimizer"; }
bool read_config_file(const std::string& f, std::string& out) { auto it = g_files.find(f); if (it == g_files.end()) return false; out = it->second; return true; }
bool write_config_file(const std::string& f, const std::string& text, std::string& err)
{
    size_t i = text.find_first_not_of(" \t\r\n");
    if (i == std::string::npos || (text[i] != '{' && text[i] != '[')) { err = "Not valid JSON: at line 1, column 1: expected { or ["; return false; }
    g_files[f] = text; return true;
}
void string_list(const std::string& f, std::vector<std::string>& out) { out = f == "close_apps.json" ? g_close : g_reopen; }
void set_string_list(const std::string& f, const std::vector<std::string>& v) { (f == "close_apps.json" ? g_close : g_reopen) = v; }
void process_groups(UiGroups& out) { out = g_groups; }
void set_process_group(const std::string& g, const std::vector<std::string>& v) { for (auto& x : g_groups) if (x.first == g) x.second = v; }
void profiles(std::vector<UiProfile>& out) { out = g_profiles; }
void save_profile(const std::string& n) { g_profiles.push_back({ n, "Sep 22 2026", 18000 }); }
void load_profile(const std::string&) {}
void delete_profile(const std::string& n) { for (size_t i = 0; i < g_profiles.size(); ++i) if (g_profiles[i].name == n) { g_profiles.erase(g_profiles.begin() + i); break; } }
void backup_configs() {}
void restore_backup() {}
void reset_configs() {}
bool busy() { return false; }
unsigned config_epoch() { return 0; }
bool pending_discovery(std::string&) { return false; }
void answer_discovery(int, const std::string&) {}
}

void ui_dev_set_dpi(float dpi);

// A crash prints its stack to stderr (function names when built with "build_preview.cmd debug"),
// so layout bugs that crash the preview can be found without a debugger.
static LONG WINAPI PreviewCrash(EXCEPTION_POINTERS* ep)
{
    HANDLE proc = GetCurrentProcess(), thread = GetCurrentThread();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
    SymInitialize(proc, nullptr, TRUE);
    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 fr{};
    fr.AddrPC.Offset = ctx.Rip; fr.AddrPC.Mode = AddrModeFlat;
    fr.AddrFrame.Offset = ctx.Rbp; fr.AddrFrame.Mode = AddrModeFlat;
    fr.AddrStack.Offset = ctx.Rsp; fr.AddrStack.Mode = AddrModeFlat;
    fprintf(stderr, "CRASH 0x%08lx\n", ep->ExceptionRecord->ExceptionCode);
    for (int i = 0; i < 24 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &fr, &ctx, nullptr,
                                            SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++i) {
        char buf[sizeof(SYMBOL_INFO) + 256] = {};
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 disp = 0;
        IMAGEHLP_LINE64 line{ sizeof(line) };
        DWORD ldisp = 0;
        const bool named = SymFromAddr(proc, fr.AddrPC.Offset, &disp, sym);
        const bool lined = SymGetLineFromAddr64(proc, fr.AddrPC.Offset, &ldisp, &line);
        fprintf(stderr, "  %s", named ? sym->Name : "?");
        if (lined) fprintf(stderr, "  %s:%lu", line.FileName, line.LineNumber);
        fprintf(stderr, "\n");
    }
    fflush(stderr);
    return EXCEPTION_EXECUTE_HANDLER;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    SetUnhandledExceptionFilter(PreviewCrash);
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring shot;
    int page = 0, tab = 0;
    float dpi = 1.0f;
    bool anim = false, hello = false;
    int tour = -1;
    std::vector<std::string> opens;
    std::wstring memtest_out;
    int measure_sec = 0; std::wstring measure_out;
    std::vector<std::string> cmds;
    std::vector<std::string> open_rows;
    int frames = 8;
    std::wstring scroll_log;
    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--shot" && i + 1 < argc) shot = argv[++i];
        else if (a == L"--page" && i + 1 < argc) page = _wtoi(argv[++i]);
        else if (a == L"--tab" && i + 1 < argc) tab = _wtoi(argv[++i]);
        else if (a == L"--dpi" && i + 1 < argc) dpi = (float)_wtof(argv[++i]);
        else if (a == L"--idle") g_idle = true;
        else if (a == L"--crash") bridge::g_fake_crash = true;
        else if (a == L"--freeze") bridge::g_fake_freeze = true;
        else if (a == L"--update" && i + 1 < argc) bridge::g_upd_state = _wtoi(argv[++i]);
        else if (a == L"--offline" && i + 1 < argc) { bridge::g_cfg_ints["offline"] = _wtoi(argv[++i]); bridge::g_upd_state = 6; }   // 1 basic, 2 strict
        else if (a == L"--memtest" && i + 1 < argc) memtest_out = argv[++i];   // shown / hidden / shown again: memory
        else if (a == L"--measure" && i + 2 < argc) { measure_sec = _wtoi(argv[++i]); measure_out = argv[++i]; }   // run N s, write fps + cpu
        else if (a == L"--longhistory") g_long_history = true;
        else if (a == L"--nogames") g_games_list.clear();   // a fresh install: the empty states
        else if (a == L"--manygames")   // a long Games list (dropdowns near the window's bottom edge)
            for (const char* e : { "bonelab.exe", "blackopscoldwar.exe", "escapefromtarkov.exe", "robloxplayerbeta.exe",
                                   "rainbowsix.exe", "gmod.exe", "javaw.exe", "r5apex_dx12.exe", "tf_win64.exe" })
                g_games_list.push_back({ e, "aggressive", "steam", "", true, 0 });
        else if (a == L"--quitting") { g_quitting = true; g_quit_tick = 0; }   // screenshot the quit overlay
        else if (a == L"--anim") anim = true;
        else if (a == L"--hello") hello = true;   // screenshot the welcome screen
        else if (a == L"--sent") bridge::g_fb_state_set(2);   // feedback page: the "thanks" panel
        else if (a == L"--tour" && i + 1 < argc) tour = _wtoi(argv[++i]);   // screenshot a tour step (0-4)
        else if (a == L"--cmd" && i + 1 < argc) { std::wstring w = argv[++i]; cmds.push_back(std::string(w.begin(), w.end())); }   // type into Output
        else if (a == L"--show" && i + 1 < argc) { std::wstring w = argv[++i]; opens.push_back(std::string(w.begin(), w.end())); }   // gameset:<exe> / hist:<n>
        else if (a == L"--scrolltest" && i + 1 < argc) scroll_log = argv[++i];   // wheel the page, trace scroll per frame
        else if (a == L"--open" && i + 1 < argc) { std::wstring w = argv[++i]; open_rows.push_back(std::string(w.begin(), w.end())); }   // open a tweak row
        else if (a == L"--frames" && i + 1 < argc) frames = std::max(2, _wtoi(argv[++i]));   // let an animation play out                                  // keep animations in a screenshot
        else if (a == L"--mode" && i + 1 < argc) { std::wstring w = argv[++i]; g_mode.assign(w.begin(), w.end()); }
        else if (a == L"--ui" && i + 1 < argc) {   // UI settings JSON, e.g. {"rail_labels":true}
            std::wstring w = argv[++i];
            g_ui_json.assign(w.begin(), w.end());
        }
    }
    seed_log();
    bridge::seed_presets();

    if (!shot.empty() || !scroll_log.empty()) ui_dev_tour(tour);   // screenshots: no tour unless asked
    if (!ui_create(inst, shot.empty())) return 1;
    ui_dev_set_page(page);
    ui_dev_set_settings_tab(tab);
    for (auto& k : open_rows) ui_dev_open_tweak(k.c_str());
    for (auto& k : opens) ui_dev_open(k.c_str());
    for (auto& c : cmds) ui_dev_command(c.c_str());

    if (!scroll_log.empty()) {   // scripted wheel input over the page, one trace line per frame
        ui_dev_scroll_log(scroll_log.c_str());
        ui_dev_force_visible();
        for (int i = 0; i < 400; ++i) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            float wheel = 0;
            if (i >= 30 && i < 90 && i % 6 == 0) wheel = -1;     // ten notches down
            if (i >= 200 && i < 230 && i % 6 == 0) wheel = 1;    // five back up
            ui_dev_mouse(500, 400, wheel);
            ui_frame();
        }
        ui_destroy();
        return 0;
    }
    if (!shot.empty()) {   // render hidden, save one frame, quit
        ui_dev_set_dpi(dpi);
        if (!anim) ui_dev_set_animations(false);
        if (hello) ui_dev_hello();
        ui_dev_fill_graphs();
        ui_dev_force_visible();
        for (int i = 0; i < frames; ++i) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
            if (i == frames - 1) ui_capture_bmp(shot.c_str());
            ui_frame();
        }
        ui_destroy();
        return 0;
    }

    if (!memtest_out.empty()) {
        auto run = [](int ms, bool draw) {
            const ULONGLONG end = GetTickCount64() + ms;
            MSG m{};
            while (GetTickCount64() < end) {
                while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
                if (draw) ui_frame(); else Sleep(20);
            }
        };
        auto mem = [](const char* what, FILE* f) {
            PROCESS_MEMORY_COUNTERS_EX pm{}; pm.cb = sizeof(pm);
            GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&pm, sizeof(pm));
            fprintf(f, "%-14s working set %6.1f MB   private %6.1f MB\n", what, pm.WorkingSetSize / 1048576.0, pm.PrivateUsage / 1048576.0);
        };
        FILE* f = _wfopen(memtest_out.c_str(), L"w");
        if (f) {
            mem("no device yet", f);
            run(3000, true);  mem("shown", f);
            { int w, h, n; ui_dev_atlas(w, h, n); fprintf(f, "atlas %dx%d, %d textures\n", w, h, n); }
            ui_dev_open("hidenow"); run(300, true); run(2200, false); mem("hidden", f);   // the tray button, mid-frame
            ui_show();  run(2500, true);  mem("shown again", f);
            ShowWindow(GetForegroundWindow(), SW_MINIMIZE); run(2500, false); mem("minimized", f);
            ui_show();  run(1500, true);  mem("restored", f);
            ui_hide();  run(2500, false); mem("hidden again", f);
            fclose(f);
        }
        ui_destroy();
        return 0;
    }

    MSG msg{};
    bool quit = false;
    const ULONGLONG t0 = GetTickCount64();
    unsigned long long nframes = 0;
    std::vector<double> gaps;   // --measure: ms between frames, to spot hitches
    LARGE_INTEGER qf{}, qlast{}; QueryPerformanceFrequency(&qf);
    while (!quit) {
        if (measure_sec > 0 && GetTickCount64() - t0 > (ULONGLONG)measure_sec * 1000) {   // --measure: report and leave
            FILETIME c, e, k, u; GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
            const double cpu_ms = ((((ULONGLONG)k.dwHighDateTime << 32) | k.dwLowDateTime) + (((ULONGLONG)u.dwHighDateTime << 32) | u.dwLowDateTime)) / 10000.0;
            if (FILE* f = _wfopen(measure_out.c_str(), L"w")) {
                unsigned fast = 0, occ = 0; double pms = 0; ui_dev_stats(fast, occ, pms);
                fprintf(f, "frames/sec %.1f  cpu%% of one core %.1f  animating %u  occluded %u  present avg %.3f ms",
                    nframes / (double)measure_sec, cpu_ms / (measure_sec * 10.0), fast, occ, nframes ? pms / nframes : 0.0);
                double worst = 0; int slow = 0;
                for (double g : gaps) { worst = std::max(worst, g); slow += g > 25.0; }
                fprintf(f, "\nworst frame gap %.1f ms, %d gaps over 25 ms\nfirst 40 gaps:", worst, slow);
                for (size_t i = 0; i < gaps.size() && i < 40; ++i) fprintf(f, " %.0f", gaps[i]);
                fclose(f);
            }
            break;
        }
        if (ui_visible()) {
            ui_wait();
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { quit = true; break; }
                TranslateMessage(&msg); DispatchMessageW(&msg);
            }
            if (!quit) {
                ui_frame(); ++nframes;
                LARGE_INTEGER q; QueryPerformanceCounter(&q);
                if (qlast.QuadPart) gaps.push_back((q.QuadPart - qlast.QuadPart) * 1000.0 / qf.QuadPart);
                qlast = q;
            }
        }
        else {
            // The preview has no tray icon, so hiding would strand it. Quit instead.
            break;
        }
    }
    ui_destroy();
    return 0;
}
