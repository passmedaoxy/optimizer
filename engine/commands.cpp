// commands.cpp: The command loop (commands typed on the Output page), dev commands, audit and diagnostics.
#include "pch.h"
#include "engine.h"
#include "../shared/tweak_defs.h"

// ============================================================
// DIAGNOSTICS
// ============================================================

void self_audit_report()
{
    // Kept in step with the tweak table (shared/tweak_defs.h) and Keep on: when a tweak is added or
    // removed, change it here too
    static const char* const LINES[] = {
        "What Optimizer does, only while a listed game runs (each one optional, set by your preset;",
        "everything is put back when the last game closes, or at the next start after a crash):",
        "- Power: Ultimate Performance (or High performance) plan, PCIe link power saving off, power throttling off for the game",
        "- CPU: game and I/O priority, 0.5 ms timer, core unparking, C-states / boost / idle thresholds, CPU-set isolation,",
        "  CCD pinning, P-core preference, background apps kept off the game's cores and lowered under load, explorer priority lowered",
        "- Memory: background apps at low memory priority, standby / working-set cleaning, prefetch paused",
        "- Network: network services' priority, ECN off, RSS on, QoS reserve, DSCP tagging for the game, Wi-Fi background scan paused",
        "- System: services paused (SysMain, Search, telemetry, update downloads), Game Bar capture off, window animations off,",
        "  disk write cache, USB and audio power saving off, DWM and GPU helper priority, Defender skipping the game folder",
        "- Closes the apps on your close list, and reopens the ones you chose afterwards",
        "While Optimizer runs, for the games you listed (put back when it quits):",
        "- Launch settings Windows reads when a game starts: fullscreen optimizations, windowed flip model, which GPU, NVIDIA low latency",
        "Only when you turn them on yourself, kept until you turn them off (each has an undo; uninstall undoes them all):",
        "- Keep on settings (Tweaks > Keep on) and System checks fixes (Overview)",
        "What Optimizer does NOT do:",
        "- No drivers, services or scheduled tasks of its own (starting with Windows is a shortcut), no PowerShell",
        "- Never injects into a game or touches its files; no overclocking, no BIOS changes",
        "- No registry change without saving the exact original first, and no change it can't put back",
        "- Connects only to what Settings > Behavior > Internet lists (updates, release notes, news, reports you send); Offline mode stops all of it",
    };
    for (const char* l : LINES) log_msg(std::string("[AUDIT] ") + l);
}

void diagnostics_snapshot()
{
    double cpu = get_cpu_percent();
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    double mem = get_mem_percent();
    log_msg("[DIAG] ----- Snapshot -----");
    char buf[128];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "[DIAG] Running: %s, Paused: %s",
        g_running.load() ? "true" : "false",
        g_paused.load() ? "true" : "false");
    log_msg(buf);
    {
        std::lock_guard<std::mutex> lk(g_game_name_mutex);
        log_msg("[DIAG] Current game: " +
            (g_current_game_name.empty() ? "None" : g_current_game_name));
    }
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        "[DIAG] CPU: %.1f%% | RAM: %.1f%%", cpu, mem);
    log_msg(buf);
    log_msg("[DIAG] ---------------------");
}

// ============================================================
// SIMULATE / AUDIT
// ============================================================

static void simulate_for_game(const std::string& game_exe)
{
    std::string gexe = to_lower(trim(game_exe));
    if (gexe.empty()) { log_msg("Usage: audit <game.exe>"); return; }
    ensure_files();
    auto games = load_proc_map(GAMES_FILE);
    auto it = games.find(gexe);
    if (it == games.end()) {
        log_msg("[AUDIT] '" + gexe + "' not found in games.json");
        return;
    }
    auto close_apps = load_list(CLOSE_APPS_FILE);
    auto reopen_raw = load_list(REOPEN_APPS_FILE);
    auto groups = load_groups(PROCESS_GROUPS_FILE);
    std::set<std::string> reopen_apps;
    for (auto& x : reopen_raw) reopen_apps.insert(to_lower(x));

    auto runtime = get_runtime_config();
    std::string global_mode = runtime.value("mode", "balanced");
    json        config_features = runtime.value("features", DEFAULT_CONFIG["features"]);
    json presets;
    {
        std::lock_guard<std::mutex> lk(g_config_lock);
        presets = g_presets_cache.is_null() ? load_presets() : g_presets_cache;
    }

    auto ef_pair = get_effective_features(global_mode, config_features,
        it->second, presets);
    json effective = ef_pair.first;
    std::string mode_key = ef_pair.second;
    auto preserved = compute_preserved_processes(it->second, groups);

    std::vector<std::string> kill_list;
    for (auto& x : close_apps) {
        std::string xl = to_lower(x);
        if (!preserved.count(xl)) kill_list.push_back(xl);
    }

    log_msg("[AUDIT] Game: " + gexe + " | Mode: " + mode_key);

    std::string pres_str;
    for (auto& p : preserved) pres_str += p + " ";
    log_msg("[AUDIT] Preserve: " + (pres_str.empty() ? "None" : pres_str));

    std::string kill_str;
    for (auto& k : kill_list) kill_str += k + " ";
    log_msg("[AUDIT] Would close: " + (kill_str.empty() ? "None" : kill_str));

    auto ram = resolve_ram_cleaner_settings(it->second, effective, runtime);
    log_msg(std::string("[AUDIT] RAM cleaner: ") + (ram.enabled ? "enabled" : "disabled") +
        " | interval: " + std::to_string(ram.interval_sec) + "s");
}

// ============================================================
// DOCS / OPEN HELPERS
// ============================================================

static void docs()
{
    log_msg("Config files are in the folder opened by: openfolder");
    log_msg("games.json: { \"game.exe\": {timer, mode, preserve_groups, preserve_processes} }");
    log_msg("close_apps.json: [\"discord.exe\", ...] process names to close");
    log_msg("reopen_apps.json: [\"app.exe\", ...] apps to reopen after game closes");
    log_msg("process_groups.json: { \"steam\": [..], \"riot\": [..] }");
    log_msg("config.json: mode/features/background_apps + dry_run + verbose_init");
    log_msg("config.json ram_cleaner block: { interval_sec, empty_working_sets, flush_file_cache }");
    log_msg("games.json per-game ram_cleaner: same keys as above, overrides global setting");
    log_msg("presets.json: defines available modes + custom presets");
}

void open_config_folder()
{
    open_as_user(APPDATA_DIR.wstring());
    log_msg("Opened config folder");
}

void open_log()
{
    open_as_user(LOG_PATH.wstring());
}

static void edit_file(const std::string& which)
{
    std::string w = to_lower(trim(which));
    std::map<std::string, fs::path> mapping = {
        { "games",     GAMES_FILE          },
        { "close",     CLOSE_APPS_FILE     },
        { "closeapps", CLOSE_APPS_FILE     },
        { "reopen",    REOPEN_APPS_FILE    },
        { "reopenapps",REOPEN_APPS_FILE    },
        { "groups",    PROCESS_GROUPS_FILE },
        { "config",    CONFIG_FILE         },
        { "presets",   PRESETS_FILE        },
    };
    auto it = mapping.find(w);
    if (it == mapping.end()) {
        log_msg("Usage: edit games|closeapps|reopenapps|groups|config|presets");
        return;
    }
    open_as_user(it->second.wstring());
    log_msg("Opened: " + it->second.filename().string());
}

// ============================================================
// DEV COMMANDS  ("dev ..." in the Output page's command box)
// ============================================================
// Diagnostics for tracking down bugs, meant to be safe for anyone to run: they only
// read and print, except `dev report` (copies to the clipboard) and the refresh ones.
// The window handles its own dev commands (notices, tour, fps ...) before they reach
// here; see UiDevCommand in ui.cpp. Both halves are listed by `dev help`.

std::string windows_version_string()
{
    auto str = [](const wchar_t* name) {
        wchar_t buf[128]{}; DWORD size = sizeof(buf);
        return RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name,
            RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS ? to_narrow(buf) : std::string();
    };
    DWORD ubr = 0, size = sizeof(ubr);
    RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", L"UBR", RRF_RT_REG_DWORD, nullptr, &ubr, &size);
    std::string product = str(L"ProductName");
    const std::string build = str(L"CurrentBuild");
    int b = 0;
    try { b = std::stoi(build); } catch (...) {}
    if (b >= 22000) {   // Windows 11 still calls itself "Windows 10" in ProductName
        const size_t p = product.find("Windows 10");
        if (p != std::string::npos) product.replace(p, 10, "Windows 11");
    }
    const std::string disp = str(L"DisplayVersion");
    return product + (disp.empty() ? "" : " " + disp) + " (build " + build + (ubr ? "." + std::to_string(ubr) : "") + ")";
}

static bool copy_to_clipboard(const std::string& text)
{
    const std::wstring w = to_wide(text);
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t));
    bool ok = false;
    if (h) {
        if (void* p = GlobalLock(h)) {
            memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
            GlobalUnlock(h);
            ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
        }
        if (!ok) GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

static void dev_help()
{
    const char* lines[] = {
        "",
        "  [ Dev commands ]  safe to run; they read and print, nothing gets tweaked",
        "  dev report              everything useful for a bug report, copied to your clipboard",
        "  dev paths               where Optimizer keeps its files",
        "  dev config              print config.json",
        "  dev game <exe>          print one game's games.json entry",
        "  dev state               what a crash right now would restore on the next launch",
        "  dev update              check GitHub for a new version now",
        "  dev notes               reload the release notes from GitHub now",
        "  dev fpstest             check FPS measuring works (times this window for 5 seconds)",
        "  dev scan                list the installed games Import would find, and the exe it picked",
        "  dev wmi                 check the WMI settings Optimizer reads (memory compression)",
#ifdef OPTIMIZER_DEV
        "  dev fakeupdate on|off   Dev build: pretend a newer version is out (Update now only pretends)",
        "  dev fakegame            Dev build: a real session on a stand-in window (no apps closed, not in History)",
        "  dev crash               Dev build: crash now (tests the crash report, the restart and crash recovery)",
        "  dev shutdown            Dev build: act as if Windows were shutting down (restores, then quits)",
        "  dev hw <what>           Dev build: pretend weaker hardware: cores <n> | nogpu | build <n> | off",
        "  dev date <when>         Dev build: pretend another date for seasons: MM-DD | YYYY-MM-DD | off",
        "  dev fwtest              Dev build: make every session tweak's changes on this PC, put them back, and check both",
        "  dev fwtest <tweak>      Dev build: just one tweak, e.g. dev fwtest performance_plan",
        "  dev fwtest always       Dev build: the same for every Keep on item",
        "  dev fwtest launch       Dev build: the same for the game launch settings (on a made-up game)",
        "  dev fwtest nvidia       Dev build: the same for NVIDIA low latency (needs the NVIDIA driver and a listed game it has a profile for)",
#endif
        "",
        "  [ Window ]",
        "  dev notices             list the notice cards waiting and the ones already closed",
        "  dev notices reset       bring back every closed notice (and what's new)",
        "  dev notice <kind>       test card: update, milestone, new, session",
        "  dev milestones          progress toward the next milestones",
        "  dev tour [full] [step]  replay the quick tour, or the full one (every page)",
        "  dev hello               replay the welcome screen",
        "  dev toast <text>        show a toast",
        "  dev fps                 frame time overlay on/off",
        "  dev page <name>         jump to a page (overview, games, ... settings)",
        "  dev ui                  print the window settings",
        "  dev season <what>       halloween, christmas, off or auto for this session; burst: bats or snow",
        "",
    };
    for (const char* l : lines) log_msg(l);
}

#ifdef OPTIMIZER_DEV
// ---- `dev fwtest`: real settings, changed and put back ----

static std::string fwtest_label(const fw::Change& c)
{
    const std::string last = to_narrow(c.key.substr(c.key.rfind(L'\\') + 1));
    switch (c.kind) {
    case fw::Kind::Reg: return (c.name.empty() ? std::string("(default)") : to_narrow(c.name)) + " in " + last;
    case fw::Kind::RegKey: return "key " + last;
    case fw::Kind::DiskCache: return "drive " + last + " write cache";
    case fw::Kind::Service: return "service " + last;
    case fw::Kind::ServiceStart: return "service " + last + " start type";
    case fw::Kind::PowerPlan: return "active power plan";
    case fw::Kind::Priority: return to_narrow(c.name) + " " + std::to_string(c.pid) + " priority";
    case fw::Kind::Affinity: return to_narrow(c.name) + " " + std::to_string(c.pid) + " affinity";
    case fw::Kind::CpuSets: return to_narrow(c.name) + " " + std::to_string(c.pid) + " CPU sets";
    case fw::Kind::MemPriority: return to_narrow(c.name) + " " + std::to_string(c.pid) + " memory priority";
    case fw::Kind::Custom: return c.type + " " + last;
    default: return c.id();   // power values, SystemParametersInfo
    }
}

static std::string fwtest_show(const fw::Change& c, const fw::Value& v)
{
    if (!v.exists) return "none";
    if (v.data.size() == sizeof(DWORD) && v.type == REG_DWORD) {
        DWORD d;
        memcpy(&d, v.data.data(), sizeof(d));
        if (c.kind == fw::Kind::Priority)
            switch (d) {
            case IDLE_PRIORITY_CLASS: return "idle";
            case BELOW_NORMAL_PRIORITY_CLASS: return "below normal";
            case NORMAL_PRIORITY_CLASS: return "normal";
            case ABOVE_NORMAL_PRIORITY_CLASS: return "above normal";
            case HIGH_PRIORITY_CLASS: return "high";
            }
        return std::to_string(d);
    }
    if (v.data.size() == sizeof(uint64_t) && v.type == REG_QWORD) {
        uint64_t q;
        memcpy(&q, v.data.data(), sizeof(q));
        char b[24];
        snprintf(b, sizeof(b), "0x%llx", (unsigned long long)q);
        return b;
    }
    if (v.type == REG_SZ) return "\"" + to_narrow(value_text(v)) + "\"";
    if (c.kind == fw::Kind::PowerPlan && v.data.size() == sizeof(GUID)) {
        GUID g;
        memcpy(&g, v.data.data(), sizeof(g));
        return g == PWR_SCHEME_ULTIMATE ? "Ultimate" : g == PWR_SCHEME_HIGH ? "High performance" : "another plan";
    }
    return std::to_string(v.data.size()) + " bytes";
}

// Makes the changes and puts them back the way a session and Keep on do, through a store file of its
// own, and checks that:
//   - every setting really holds the new value;
//   - the originals survive a "crash" (the store is dropped after taking, and a fresh one puts back);
//   - a Kept owner keeps them changed when the Session owner lets go;
//   - everything is exactly as it was once the Kept owner lets go too.
// Returns the number of problems. Your own values are back at the end whatever happens in between.
int dev_test_changes(const std::string& what, std::vector<fw::Change> ch)
{
    engine_kinds_init();
    for (auto& c : ch) fw::resolve(c);
    if (ch.empty()) { log_msg("[FWTEST] " + what + ": nothing to change on this PC"); return 0; }
    const fs::path file = SAFE_DIR / "fwtest_originals.json";
    std::error_code ec;
    fs::remove(file, ec);

    // A process that ends during the test isn't a problem: it's left out
    std::vector<bool> gone(ch.size(), false);
    auto snap = [&] {
        std::vector<fw::Value> v;
        for (size_t i = 0; i < ch.size(); ++i) {
            fw::Value x;
            if (!fw::read(ch[i], x)) { x = fw::Value::none(); if (ch[i].pid) gone[i] = true; }
            v.push_back(x);
        }
        return v;
    };
    auto same = [&](const std::vector<fw::Value>& a, const std::vector<fw::Value>& b) {
        for (size_t i = 0; i < ch.size(); ++i) if (!gone[i] && a[i] != b[i]) return false;
        return true;
    };
    auto write = [&](size_t i, const fw::Value& v) { fw::Change c = ch[i]; c.want = v; return fw::apply(c); };

    // A change saves NVIDIA's profiles when the driver session closes, and a service can still be on
    // its way: wait until each has settled, up to 90 s (Windows Update can take over a minute to stop
    // while it's busy, longer than a session's own 20 s). One still moving after that is named: Windows
    // decides when it gets there, not Optimizer.
    std::set<std::wstring> slow;
    auto settle = [&] {
        nvdrs_close();
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
        if (!scm) return;
        for (const fw::Change& c : ch) {
            if (c.kind != fw::Kind::Service) continue;
            if (SC_HANDLE s = OpenServiceW(scm, c.key.c_str(), SERVICE_QUERY_STATUS)) {
                SERVICE_STATUS ss{};
                auto moving = [&] { return QueryServiceStatus(s, &ss) &&
                                           (ss.dwCurrentState == SERVICE_STOP_PENDING || ss.dwCurrentState == SERVICE_START_PENDING); };
                for (int w = 0; w < 900 && moving(); ++w) Sleep(100);
                if (moving()) slow.insert(c.key);
                CloseServiceHandle(s);
            }
        }
        CloseServiceHandle(scm);
    };

    // A setting that already holds the new value proves nothing, so the test starts it from another
    // one. Only plain numbers are moved, and never a registry key itself (moving one means deleting it).
    const auto yours = snap();
    for (size_t i = 0; i < ch.size(); ++i) {
        if (yours[i] != ch[i].want || ch[i].want.type != REG_DWORD || ch[i].want.data.size() != sizeof(DWORD) ||
            ch[i].kind == fw::Kind::RegKey || ch[i].pid) continue;
        DWORD w;
        memcpy(&w, ch[i].want.data.data(), sizeof(w));
        write(i, fw::Value::dword(w == 0 ? 1 : w - 1));
    }
    settle();
    const auto before = snap();

    fw::Result took;
    { fw::Store s(file); took = s.take("fwtest", fw::Session, ch); }   // dropped without putting back: a "crash"
    settle();
    const auto on = snap();
    { fw::Store s(file); s.take("fwtest_kept", fw::Kept, ch); s.release(fw::Session); }   // recovery, with a Kept owner left
    settle();
    const auto kept = snap();
    { fw::Store s(file); s.release(fw::Kept); }
    settle();
    const auto back = snap();
    const bool store_empty = fw::Store(file).empty();

    const auto end = snap();
    for (size_t i = 0; i < ch.size(); ++i) if (!gone[i] && end[i] != yours[i]) write(i, yours[i]);
    settle();
    const bool yours_back = same(snap(), yours);
    fs::remove(file, ec);

    int changed = 0, missed = 0;
    for (size_t i = 0; i < ch.size(); ++i) {
        if (gone[i]) continue;
        if (on[i] == ch[i].want) ++changed; else ++missed;
    }
    log_msg("[FWTEST] " + what + " (" + std::to_string(changed) + " of " + std::to_string(ch.size()) + " changed)");
    for (const auto& why : took.problems) log_msg("[FWTEST]   why: " + why);
    for (const auto& s : slow)
        log_msg("[FWTEST]   note: Windows was still starting or stopping " + to_narrow(s) +
                " after 90 s, so its line below may be off for a reason outside Optimizer (try again later)");
    // One line per setting; a long list (the network services' processes) shows the first few and any that's off
    size_t shown = 0;
    for (size_t i = 0; i < ch.size(); ++i) {
        const bool odd = !gone[i] && (on[i] != ch[i].want || kept[i] != on[i] || back[i] != before[i]);
        if (shown >= 6 && !odd) continue;
        ++shown;
        log_msg("[FWTEST]   " + fwtest_label(ch[i]) + ": yours " + fwtest_show(ch[i], yours[i]) +
                (before[i] != yours[i] ? ", test starts at " + fwtest_show(ch[i], before[i]) : std::string()) +
                " | on " + fwtest_show(ch[i], on[i]) + " | back " + fwtest_show(ch[i], back[i]) + (gone[i] ? " (ended during the test)"
                 : !ch[i].pid && before[i] == ch[i].want ? " (already set, and it can't be moved for the test: this line proves nothing)" : ""));
    }
    if (shown < ch.size()) log_msg("[FWTEST]   ...and " + std::to_string(ch.size() - shown) + " more, all good");

    int bad = 0;
    auto check = [&](bool ok, const char* problem) { if (!ok) { ++bad; log_msg(std::string("[FWTEST]   PROBLEM: ") + problem); } };
    check(missed <= took.failed, "a setting doesn't hold the new value, and the store didn't notice");
    check(changed > 0 || took.done == 0 || missed == 0, "nothing was changed");
    check(took.failed == 0 || took.done > 0, "every change failed (the reasons are above)");
    check(same(kept, on), "a Kept owner didn't keep the settings changed when the session let go");
    check(same(back, before), "not everything was put back");
    check(store_empty, "the store isn't empty after everything was put back");
    check(yours_back, "your own value isn't back after the test (look at the values above)");
    return bad;
}

// Every session tweak that goes through the store (or just `only`). The ones that need a game see
// Optimizer itself as the game, and the background apps from config.json.
static int dev_tweaks_test(const std::string& only)
{
    TweakCtx ctx;
    ctx.game_pid = GetCurrentProcessId();
    ctx.game_exe = "fwtest.exe";   // the DSCP policy is for a made-up game
    for (auto& x : get_runtime_config().value("background_apps", DEFAULT_CONFIG["background_apps"]))
        if (x.is_string()) ctx.background_apps.push_back(x.get<std::string>());
    static const GUID BALANCED = { 0x381b4222, 0xf694, 0x41f0, { 0x96, 0x85, 0xff, 0x5b, 0xb2, 0x60, 0xdf, 0x2e } };
    int bad = 0;
    bool found = false;
    for (const fw::TweakDef& t : TWEAKS) {
        if (t.how != fw::How::Store || (!only.empty() && only != t.key)) continue;
        found = true;
        // The power plan starts from Balanced, so there's a switch to check; yours comes back at the end
        GUID yours{};
        const bool plan = std::string(t.key) == "performance_plan";
        if (plan) {
            GUID* cur = nullptr;
            if (PowerGetActiveScheme(nullptr, &cur) == ERROR_SUCCESS && cur) { yours = *cur; LocalFree(cur); }
            if (power_plan_exists(BALANCED)) PowerSetActiveScheme(nullptr, &BALANCED);
        }
        bad += dev_test_changes(t.key, tweak_changes(t.key, ctx));
        if (plan && yours != GUID{}) PowerSetActiveScheme(nullptr, &yours);
    }
    if (!found) log_msg("[FWTEST] " + only + " isn't a tweak that goes through the store");
    return bad;
}

static void dev_fwtest(const std::string& what)
{
    if (g_session_active.load()) { log_msg("[FWTEST] A game session is running: try again after it ends"); return; }
    const int bad = what == "always" ? dev_always_test() : what == "launch" ? dev_launch_test()
                  : what == "nvidia" ? dev_nvidia_test() : dev_tweaks_test(what);
    log_msg(bad ? "[FWTEST] " + std::to_string(bad) + " problem(s), see above" : std::string("[FWTEST] All good: everything changed and went back exactly"));
}
#endif

static void dev_report()
{
    auto cfg = get_runtime_config();
    json presets = load_presets();
    const std::string mode = cfg.value("mode", "balanced");
    std::vector<std::string> out;
    auto add = [&](const std::string& k, const std::string& v) {
        std::string pad = k; pad.resize(std::max<size_t>(pad.size(), 14), ' ');
        out.push_back(pad + v);
    };
    out.push_back("Optimizer report  " + timestamp());
    add("Version", display_version(VERSION) + " (" + VERSION + "), built " + std::string(__DATE__) + " " + __TIME__);
    add("Windows", windows_version_string());
    MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms); GlobalMemoryStatusEx(&ms);
    SYSTEM_INFO si{}; GetSystemInfo(&si);
    add("CPU", get_cpu_name() + ", " + std::to_string(si.dwNumberOfProcessors) + " threads");
    add("GPU", get_gpu_name());
    char ram[64]; snprintf(ram, sizeof(ram), "%.1f GB, %lu%% in use", ms.ullTotalPhys / 1073741824.0, (unsigned long)ms.dwMemoryLoad);
    add("RAM", ram);
    add("Admin", is_admin() ? "yes" : "NO");
    add("Preset", preset_display_name(presets, mode) + " (" + mode + ")");
    add("Dry run", cfg.value("dry_run", false) ? "on" : "off");
    add("Paused", g_paused.load() ? "yes" : "no");
    {
        std::lock_guard<std::mutex> lk(g_game_name_mutex);
        add("Game", g_current_game_name.empty() ? "none running" : g_current_game_name);
    }
    {
        std::lock_guard<std::mutex> lk(g_session_mutex);
        add("Session", g_session_active.load() ? std::to_string(g_active_features.size()) + " tweaks applied" : "idle");
    }
    const json games = load_json_file(GAMES_FILE, json::object());
    add("Games", std::to_string(games.is_object() ? games.size() : 0) + " listed");
    {
        std::lock_guard<std::mutex> lk(g_update_mutex);
        static const char* us[] = { "not checked", "checking", "up to date", "update available", "check failed" };
        const int st = std::clamp(g_update_state.load(), 0, 4);
        add("Updates", std::string(us[st]) + (g_update_latest.empty() ? "" : ", newest " + display_version(g_update_latest)));
    }
    {
        std::lock_guard<std::mutex> lk(g_changelog_mutex);
        static const char* cs[] = { "not loaded", "loading", "loaded", "failed" };
        add("Notes", std::string(cs[std::clamp(g_changelog_state.load(), 0, 3)]) + ", " + std::to_string(g_changelog.size()) + " releases");
    }
    {
        std::string blocked;
        for (auto it = DEFAULT_PRESETS["balanced"]["features"].begin(); it != DEFAULT_PRESETS["balanced"]["features"].end(); ++it)
            if (!hardware_block_reason(it.key()).empty()) blocked += (blocked.empty() ? "" : ", ") + it.key();
        add("Blocked here", blocked.empty() ? "none" : blocked);
    }
    std::error_code ec;
    add("Crash state", fs::exists(RUN_STATE_FILE, ec) ? "run_state.json present (restored on next launch if this run crashes)" : "none");
    add("Data folder", APPDATA_DIR.string());
    std::string text;
    for (auto& l : out) { log_msg("  " + l); text += l + "\r\n"; }
    log_msg(copy_to_clipboard(text) ? "[DEV] Report copied to your clipboard. Paste it into the Feedback page or a message."
                                    : "[DEV] Couldn't copy to the clipboard; select the lines above instead.");
}

// Handles "dev ..." lines. Returns false for anything that isn't a dev command.
static bool dev_command(const std::vector<std::string>& args)
{
    const std::string sub = args.empty() ? "help" : to_lower(args[0]);
    std::error_code ec;
    if (sub == "help" || sub == "?") { dev_help(); return true; }
    if (sub == "report") { dev_report(); return true; }
    if (sub == "paths") {
        for (const fs::path& p : { APPDATA_DIR, SAFE_DIR, CONFIG_FILE, GAMES_FILE, PRESETS_FILE, HISTORY_FILE, STATS_FILE, RUN_STATE_FILE, LOG_PATH, PROFILES_DIR })
            log_msg("  " + p.string() + (fs::exists(p, ec) ? "" : "   (not there yet)"));
        return true;
    }
    if (sub == "config") {
        for (auto& l : str_split(get_runtime_config().dump(2), '\n')) log_msg("  " + l);
        return true;
    }
    if (sub == "game") {
        if (args.size() < 2) { log_msg("Usage: dev game <exe>, e.g. dev game cs2.exe"); return true; }
        std::string exe = args[1];
        if (exe.find('.') == std::string::npos) exe += ".exe";
        const json g = load_json_file(GAMES_FILE, json::object());
        const std::string key = games_key(g, exe);
        if (!g.is_object() || !g.contains(key)) { log_msg("[DEV] " + key + " isn't in games.json"); return true; }
        log_msg("  " + key + ":");
        for (auto& l : str_split(g[key].dump(2), '\n')) log_msg("  " + l);
        return true;
    }
    if (sub == "state") {
        if (!fs::exists(RUN_STATE_FILE, ec)) { log_msg("[DEV] No run_state.json: nothing would need restoring after a crash"); return true; }
        const json st = load_json_file(RUN_STATE_FILE, json::object());
        for (auto& l : str_split(st.dump(2), '\n')) log_msg("  " + l);
        return true;
    }
    if (sub == "update") { log_msg("[DEV] Checking for updates..."); bridge::check_updates(); return true; }
#ifdef OPTIMIZER_DEV
    if (sub == "fwtest") {
        dev_fwtest(args.size() > 1 ? to_lower(args[1]) : "");
        return true;
    }
    if (sub == "fakegame") {   // Dev build only: a real session on a stand-in process
        if (g_session_active.load() || g_dev_fake_pid.load()) { log_msg("[DEV] A session is already running"); return true; }
        if (g_paused.load()) { log_msg("[DEV] Optimizing is paused: resume first"); return true; }
        wchar_t self[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(self) + L"\" --dev-standin";
        STARTUPINFOW si{}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            log_msg("[DEV] Couldn't start the stand-in game (error " + std::to_string(GetLastError()) + ")");
            return true;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        g_dev_fake_pid.store(pi.dwProcessId);
        log_msg("[DEV] Stand-in game started. The session starts in a few seconds; close its window to end it.");
        return true;
    }
    if (sub == "crash") {   // Dev build only
        log_msg("[DEV] Crashing on purpose. The launcher starts Optimizer again, crash recovery puts back what a "
                "session changed, and the notice card offers the crash report.");
        std::this_thread::sleep_for(std::chrono::milliseconds(400));   // let the log line reach the file
        RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr);
        return true;
    }
    if (sub == "shutdown") {   // Dev build only: the same messages Windows sends
        if (!g_tray_hwnd) { log_msg("[DEV] No tray window yet"); return true; }
        log_msg("[DEV] Pretending Windows is shutting down: everything is put back, then Optimizer quits");
        PostMessageW(g_tray_hwnd, WM_QUERYENDSESSION, 0, 0);
        PostMessageW(g_tray_hwnd, WM_ENDSESSION, TRUE, 0);
        return true;
    }
    if (sub == "hw") {   // Dev build only
        const std::string what = args.size() > 1 ? to_lower(args[1]) : "";
        const int n = args.size() > 2 ? atoi(args[2].c_str()) : 0;
        if (what == "cores" && n > 0) g_dev_hw.cores = n;
        else if (what == "nogpu") g_dev_hw.no_gpu = true;
        else if (what == "build" && n > 0) g_dev_hw.build = n;
        else if (what == "off") g_dev_hw = DevHw{};
        else { log_msg("Usage: dev hw cores <n> | nogpu | build <n> | off   (it can only pretend weaker)"); return true; }
        bump_ui_epoch();
        log_msg(std::string("[DEV] Pretend hardware: ") +
                (g_dev_hw.cores ? std::to_string(g_dev_hw.cores) + " cores" : "real cores") + ", " +
                (g_dev_hw.no_gpu ? "no NVIDIA/AMD" : "real GPU") + ", " +
                (g_dev_hw.build ? "build " + std::to_string(g_dev_hw.build) : "real Windows build") +
                ". Tweaks page shows what's locked; sessions follow it too.");
        return true;
    }
    if (sub == "fakeupdate") {   // Dev build only
        const std::string arg = args.size() > 1 ? to_lower(args[1]) : "";
        if (arg == "on") set_fake_update(true);
        else if (arg == "off") set_fake_update(false);
        else log_msg("Usage: dev fakeupdate on | off");
        return true;
    }
#endif
    if (sub == "notes" || sub == "changelog") { log_msg("[DEV] Reloading release notes..."); bridge::load_changelog(true); return true; }
    if (sub == "wmi") {   // read-only: is WMI reachable, and what does it say about memory compression
        bool on = false;
        if (mm_compression_enabled(on)) log_msg(std::string("[DEV] WMI works. Memory compression is ") + (on ? "on" : "off"));
        else log_msg("[DEV] Couldn't read memory compression through WMI (needs admin; the app normally has it)");
        return true;
    }
    if (sub == "scan") {   // what Import games would find, with the exe it picked for each
        log_msg("[DEV] Scanning for installed games...");
        std::thread([] {
            const std::vector<FoundGame> found = scan_installed_games();
            for (auto& f : found) log_msg("  " + f.name + "  [" + f.launcher + "]  " + to_narrow(f.path));
            log_msg("[DEV] " + std::to_string(found.size()) + " found");
        }).detach();
        return true;
    }
    if (sub == "fpstest") {
        // Points the frame tracer at this window (it presents through DXGI like a game)
        // for five seconds. Needs no game, so it can't run during a session.
        if (g_session_active.load()) { log_msg("[DEV] A game is being optimized; run this when none is"); return true; }
        log_msg("[DEV] Timing this window for 5 seconds. Move the mouse over it or scroll so it draws.");
        std::thread([] {
            start_frame_trace(GetCurrentProcessId());
            std::this_thread::sleep_for(std::chrono::seconds(5));
            const FpsResult r = stop_frame_trace();
            if (r.frames == 0) log_msg("[DEV] No frames seen: frame time tracing isn't working on this PC");
            else {
                char b[160];
                _snprintf_s(b, sizeof(b), _TRUNCATE, "[DEV] Frame tracing works: %llu frames seen%s", (unsigned long long)r.frames,
                    r.avg > 0 ? "" : " (too few for an average; the window only draws while something moves)");
                log_msg(b);
                if (r.avg > 0) {
                    _snprintf_s(b, sizeof(b), _TRUNCATE, "[DEV] This window: %.0f fps average, %.0f fps 1%% low", r.avg, r.low);
                    log_msg(b);
                }
            }
        }).detach();
        return true;
    }
    log_msg("[DEV] Unknown dev command '" + sub + "'. Type dev help for the list.");
    return true;
}

static void print_commands()
{
    const char* cmds[] = {
        "",
        "  ======================================================",
        "   Optimizer Commands",
        "  ======================================================",
        "",
        "  [ General ]",
  "  view                    show current console mode",
  "  view clean              switch to clean organized output",
  "  view debug              switch to raw debug output",
        "  help                    show this list",
        "  status                  show state + active optimizations this session",
        "  version                 show optimizer version",
        "  notify on/off           toggle tray toast notifications",
        "  pause / resume          stop / resume optimizing",
        "  panic                   show panic-hotkey status",
        "  panic on/off            toggle the Ctrl+Alt+R revert-everything hotkey",
        "  panic now               revert all tweaks right now",
        "  exit / quit / close     safely close optimizer",
        "  startup                 toggle run-on-startup",
        "  reload                  restart optimizer",
        "  mute / unmute           toggle console output",
        "  last                    show last 40 log lines",
        "  history [n]             show last N gaming sessions (default 10)",
        "  benchmark               measure scheduler latency + memory bandwidth",
        "",
        "  [ Game Detection ]",
  "  detection               show whether auto-detection is on or off",
  "  detection on/off        enable or disable auto game detection",
  "  whitelist               show apps excluded from detection",
  "  whitelist add <app>     never suggest this app",
  "  whitelist remove <app>  remove from whitelist",
        "  detection               show whether auto-detection is on or off",
        "  detection on/off        enable or disable auto game detection",
        "  addgame                 manually add or update a game entry",
        "  audit <game.exe>        preview what optimizer would do (no changes)",
        "  test <game.exe>         same as audit",
        "",
        "  [ Config ]",
        "  mode <name>             set global mode (safe/balanced/aggressive)",
        "  dryrun on/off           toggle dry-run mode",
        "  verbose on/off          toggle verbose startup logging",
        "  togglefeature <name>    toggle any feature on/off in config.json",
        "  presets                 list available presets",
        "  wizard                  interactive setup wizard",
        "  edit <name>             open a config file in notepad",
        "                          (games/close/reopen/groups/config/presets)",
        "",
        "  [ Profiles & Export ]",
  "  profile save <name>           save all configs to a named zip",
  "  profile load <name>           load configs from a named zip",
  "  exports                 list all saved config zips",
  "  copyprofile <src> <dst> copy one game profile to another",
  "  gamemode <game> <mode>  quickly change a game's mode",
  "  lastsession             show last gaming session summary",
  "  update                  check for a newer version",
  "",
  "  [ Files & Backup ]",
        "  openfolder              open config folder in Explorer",
        "  openlog                 open current log file",
        "  check                   validate + auto-repair all JSON files",
        "  backup                  backup all config files",
        "  restore                 restore latest backup",
        "  reset                   reset configs to defaults (backs up first)",
        "  uninstall app/config/all  revert tweaks + remove exe and/or config files",
        "  docs                    show config reference + examples",
        "",
        "  [ Network ]",
        "  netrestore              put back this session's network changes now",
        "  dnsflush                flush DNS cache",
        "",
        "  [ Hardware ]",
        "  cpucheck                show CPU optimization status",
        "  cpurestore              put back this session's CPU parking change now",
        "  hagscheck               check Hardware-Accelerated GPU Scheduling",
        "  mpo on/off              toggle Multi-Plane Overlay (reboot; stutter fix)",
        "",
        "  [ Memory ]",
        "  ramclean                trigger immediate RAM clean now",
        "  ramclean status         show RAM cleaner config",
        "  standby                 flush standby memory list",
        "  shadercache             clear GPU shader caches (rebuild next launch)",
        "",
        "  [ Services ]",
        "  svcrestore              start the paused services again now",
        "",
        "  [ Appearance ]",
        "  color <theme>           set console color theme",
        "  theme                   list all available themes",
        "",
        "  [ Dev ]",
        "  dev help                diagnostics and test commands (dev report for bug reports)",
        "",
        "  [ Feedback ]",
        "  feedback <message>      send feedback / bug report to the dev",
        "  feedback                (no message) prompts you to type it",
        "  feedback specs on/off   include or exclude your system specs (default on)",
        "",
        "  ======================================================",
        "",
        nullptr
    };
    for (int i = 0; cmds[i]; ++i) {
        std::cout << cmds[i] << "\n";
        if (console_visible())
            std::this_thread::sleep_for(
                std::chrono::milliseconds(static_cast<int>(UI_DELAY_MS)));
    }
}

// ============================================================
// COMMAND LOOP
// ============================================================

void command_loop()
{
    while (g_running.load()) {
        std::string line;
        try {
            if (!input_getline(line)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                continue;
            }
        }
        catch (...) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }

        line = trim(line);
        if (line.empty()) continue;

        auto parts = str_split(line, ' ');
        if (parts.empty()) continue;

        std::string cmd = to_lower(parts[0]);
        if (!cmd.empty() && cmd[0] == '/') cmd = cmd.substr(1);
        std::vector<std::string> args(parts.begin() + 1, parts.end());

        // -Handle active wizard or pending discovery ----------------
        {
            bool handle = false;
            {
                std::lock_guard<std::mutex> lk(g_console_mutex);
                handle = g_wizard_active || !g_pending_discovery.empty();
            }
            if (handle) {
                handle_discovery_response(line);
                continue;
            }
        }

        if (cmd == "help" || cmd == "?") { print_commands(); continue; }
        if (cmd == "dev") { dev_command(args); continue; }
        if (cmd == "exit" || cmd == "quit" || cmd == "close")
        {
            safe_exit("Exit command"); return;
        }
        if (cmd == "mute") {
            g_console_muted.store(true);
            std::cout << "Console muted. Use: unmute\n"; continue;
        }
        if (cmd == "unmute") {
            g_console_muted.store(false);
            log_msg("Console unmuted"); continue;
        }
        if (cmd == "startup") { toggle_startup();       continue; }
        if (cmd == "openfolder") { open_config_folder();   continue; }
        if (cmd == "openlog") { open_log();             continue; }
        if (cmd == "edit") { edit_file(args.empty() ? "" : args[0]); continue; }
        if (cmd == "backup") { backup_configs();        continue; }
        if (cmd == "findicons") { resolve_game_paths(true);  continue; }
        if (cmd == "changelog") {
            fetch_changelog(true);
            std::lock_guard<std::mutex> lk(g_changelog_mutex);
            if (g_changelog.empty()) log_msg("[CHANGELOG] Nothing cached yet, fetching...");
            for (const auto& n : g_changelog) {
                log_msg("v" + n.version + (n.date.empty() ? "" : "  (" + n.date + ")"));
                for (const auto& l : n.lines) log_msg(l.second ? "  " + l.first : "   - " + l.first);
            }
            continue;
        }
        if (cmd == "restore") { restore_latest_backup(); continue; }
        if (cmd == "export") {
            if (args.empty()) { list_exports(); }
            else { export_config(args[0]); }
            continue;
        }
        if (cmd == "import") {
            if (args.empty()) { list_exports(); log_msg("[PROFILE] Usage: profile load <name>"); }
            else { import_config(args[0]); }
            continue;
        }
        if (cmd == "profiles" || cmd == "listexports") {
            list_exports(); continue;
        }
        if (cmd == "copyprofile") {
            if (args.size() < 2)
                log_msg("[PROFILE] Usage: copyprofile <source.exe> <dest.exe>");
            else
                copy_profile(args[0], args[1]);
            continue;
        }
        if (cmd == "gamemode") {
            if (args.size() < 2)
                log_msg("[GAMEMODE] Usage: gamemode <game.exe> <safe/balanced/aggressive>");
            else
                set_game_mode(args[0], args[1]);
            continue;
        }
        if (cmd == "lastsession") {
            show_last_session(); continue;
        }
        if (cmd == "whitelist") {
            whitelist_cmd(args); continue;
        }
        if (cmd == "update" || cmd == "checkupdate") {
            check_for_updates(); continue;
        }
        if (cmd == "feedback" || cmd == "bug" || cmd == "report") {
            if (!args.empty() && to_lower(args[0]) == "specs") {
                std::string val = args.size() > 1 ? to_lower(args[1]) : "";
                if (val == "on" || val == "off") {
                    json cfg = get_runtime_config();
                    cfg["feedback"]["include_specs"] = (val == "on");
                    save_json_file(CONFIG_FILE, cfg);
                    refresh_runtime_config();
                    log_msg(std::string("[FEEDBACK] System specs will ") +
                        (val == "on" ? "now be included in reports."
                                     : "no longer be included in reports."));
                }
                else {
                    bool cur = get_runtime_config()
                        .value("feedback", json::object()).value("include_specs", true);
                    log_msg(std::string("[FEEDBACK] System specs are currently ") +
                        (cur ? "ON." : "OFF.") +
                        "  Toggle with: feedback specs on  |  feedback specs off");
                }
                continue;
            }
            std::string msg;
            for (size_t i = 0; i < args.size(); ++i) {
                if (i) msg += " ";
                msg += args[i];
            }
            msg = trim(msg);
            if (msg.empty()) {
                log_msg("[FEEDBACK] Type your feedback / bug report on one line, then Enter:");
                std::string fb;
                if (!input_getline(fb)) continue;
                msg = trim(fb);
            }
            if (msg.empty()) { log_msg("[FEEDBACK] Cancelled (empty message)."); continue; }
            send_feedback(msg);
            continue;
        }
        if (cmd == "mpo") {
            std::string sub = args.empty() ? "" : to_lower(args[0]);
            if (sub == "off" || sub == "disable") set_mpo(true);
            else if (sub == "on" || sub == "enable") set_mpo(false);
            else mpo_status();
            continue;
        }
        if (cmd == "shadercache" || cmd == "clearshaders") {
            clear_shader_caches(); continue;
        }
        if (cmd == "notify" || cmd == "notifications") {
            std::string sub = args.empty() ? "" : to_lower(args[0]);
            if (sub == "on" || sub == "off") {
                json cfg = get_runtime_config();
                cfg["notifications"] = (sub == "on");
                save_json_file(CONFIG_FILE, cfg);
                refresh_runtime_config();
                log_msg(std::string("[NOTIFY] Toast notifications ") +
                    (sub == "on" ? "enabled." : "disabled."));
            }
            else {
                bool on = get_runtime_config().value("notifications", true);
                log_msg(std::string("[NOTIFY] Toast notifications are ") +
                    (on ? "ON." : "OFF.") + "  Use: notify on | notify off");
            }
            continue;
        }
        if (cmd == "pause") { g_paused.store(true);  log_msg("[STATE] Paused");  continue; }
        if (cmd == "resume") { g_paused.store(false); log_msg("[STATE] Resumed"); continue; }
        if (cmd == "panic") {
            std::string sub = args.empty() ? "" : to_lower(args[0]);
            if (sub == "now") { panic_revert(); }
            else if (sub == "on" || sub == "off") {
                json cfg = get_runtime_config();
                cfg["panic_hotkey"] = (sub == "on");
                save_json_file(CONFIG_FILE, cfg);
                refresh_runtime_config();
                if (g_tray_hwnd)
                    PostMessageW(g_tray_hwnd, sub == "on" ? WM_PANIC_ENABLE : WM_PANIC_DISABLE, 0, 0);
                log_msg(std::string("[PANIC] Panic hotkey (Ctrl+Alt+R) ") +
                    (sub == "on" ? "enabled." : "disabled."));
            }
            else {
                bool on = get_runtime_config().value("panic_hotkey", true);
                log_msg(std::string("[PANIC] Panic hotkey (Ctrl+Alt+R) is ") + (on ? "ON." : "OFF.") +
                    "  Use: panic on | panic off | panic now");
            }
            continue;
        }
        if (cmd == "uninstall") {
            std::string what = args.empty() ? "" : to_lower(args[0]);
            bool del_exe = false, del_cfg = false;
            if (what == "app") del_exe = true;
            else if (what == "config" || what == "configs") del_cfg = true;
            else if (what == "all" || what == "both") { del_exe = true; del_cfg = true; }
            else {
                log_msg("[UNINSTALL] Reverts all tweaks, then removes what you pick:");
                log_msg("  uninstall app      remove the optimizer.exe (keep your configs)");
                log_msg("  uninstall config   remove all config files, logs, profiles (keep the exe)");
                log_msg("  uninstall all      remove both the exe and the config folder");
                continue;
            }
            log_msg("[UNINSTALL] This reverts all tweaks and PERMANENTLY deletes the selected items.");
            log_msg("[UNINSTALL] Type YES (uppercase) to confirm:");
            std::string confirm;
            if (!input_getline(confirm) || trim(confirm) != "YES") {
                log_msg("[UNINSTALL] Cancelled."); continue;
            }
            uninstall_app(del_exe, del_cfg);
            continue;
        }
        if (cmd == "reset") { reset_configs();        continue; }
        if (cmd == "last") { tail_log(40);           continue; }
        if (cmd == "wizard") { wizard();               continue; }
        if (cmd == "addgame") { addgame();              continue; }
        if (cmd == "view") {
            if (args.empty()) {
                std::string cur = (g_view_mode.load() == VIEW_CLEAN) ? "clean" : "debug";
                log_msg("[VIEW] Current console mode: " + cur);
                log_msg("[VIEW] Use: view clean  or  view debug");
            }
            else {
                std::string sub = to_lower(args[0]);
                if (sub == "clean") {
                    g_view_mode.store(VIEW_CLEAN);
                    json cfg = get_runtime_config();
                    cfg["view_mode"] = VIEW_CLEAN;
                    save_json_file(CONFIG_FILE, cfg);
                    refresh_runtime_config();
                    log_msg("[VIEW] Switched to clean mode");
                    // Reprint dashboard
                    auto c2 = get_runtime_config();
                    print_dashboard(
                        c2.value("mode", "balanced"),
                        (int)load_proc_map(GAMES_FILE).size(),
                        g_discovery_enabled.load(),
                        c2.value("dry_run", false));
                }
                else if (sub == "debug") {
                    g_view_mode.store(VIEW_DEBUG);
                    json cfg = get_runtime_config();
                    cfg["view_mode"] = VIEW_DEBUG;
                    save_json_file(CONFIG_FILE, cfg);
                    refresh_runtime_config();
                    log_msg("[VIEW] Switched to debug mode");
                }
                else {
                    log_msg("[VIEW] Usage: view clean / view debug");
                }
            }
            continue;
        }
        if (cmd == "detection") {
            if (args.empty()) {
                log_msg(std::string("[DETECTION] Auto game detection is currently: ") +
                    (g_discovery_enabled.load() ? "ON" : "OFF"));
            }
            else {
                std::string sub = to_lower(args[0]);
                if (sub == "on" || sub == "1" || sub == "enable") {
                    set_discovery_enabled(true);
                    json cfg = get_runtime_config();
                    cfg["features"]["auto_discovery"] = true;
                    save_json_file(CONFIG_FILE, cfg);
                    refresh_runtime_config();
                    log_msg("[DETECTION] Auto game detection ENABLED");
                    log_msg("[DETECTION] Watching for: fullscreen / CPU>30% sustained / GPU (DXGI)");
                }
                else if (sub == "off" || sub == "0" || sub == "disable") {
                    set_discovery_enabled(false);
                    json cfg = get_runtime_config();
                    cfg["features"]["auto_discovery"] = false;
                    save_json_file(CONFIG_FILE, cfg);
                    refresh_runtime_config();
                    log_msg("[DISCOVERY] Auto game detection DISABLED");
                    log_msg("[DETECTION] Use 'detection on' to re-enable");
                }
                else {
                    log_msg("[DISCOVERY] Usage: detection on / detection off");
                }
            }
            continue;
        }
        if (cmd == "dnsflush") {
            flush_dns_cache(); continue;
        }
        if (cmd == "netrestore") {
            release_tweak("network_optimizations");
            release_tweak("net_advanced");
            restore_wifi_scanning();
            log_msg("[NET] This session's network changes put back"); continue;
        }
        if (cmd == "svcrestore") {
            release_tweak("service_suspend");
            log_msg("[SVC] Paused services started again"); continue;
        }
        if (cmd == "cpucheck") {
            log_msg("[CPU] C-states disabled: " + std::string(tweak_applied("cstate_disable") ? "yes" : "no"));
            log_msg("[CPU] Boost forced: " + std::string(tweak_applied("force_boost") ? "yes" : "no"));
            log_msg("[CPU] CPU sets isolated: " + std::string(!g_isolated_cpu_sets.empty() ? "yes (" + std::to_string(g_isolated_cpu_sets.size()) + " sets)" : "no"));
            log_msg("[CPU] Prefetch disabled: " + std::string(tweak_applied("prefetch_disable") ? "yes" : "no"));
            continue;
        }
        if (cmd == "cpurestore") {
            release_tweak("cpu_unpark");
            log_msg("[CPU] CPU parking put back"); continue;
        }
        if (cmd == "audit" || cmd == "test")
        {
            simulate_for_game(args.empty() ? "" : args[0]); continue;
        }
        if (cmd == "docs") { docs();                 continue; }
        if (cmd == "version") { log_msg("Optimizer version: " + display_version(VERSION)); continue; }

        if (cmd == "check") {
            std::map<fs::path, json> defaults = {
                { GAMES_FILE,          json::object()  },
                { CLOSE_APPS_FILE,     json::array()   },
                { REOPEN_APPS_FILE,    json::array()   },
                { PROCESS_GROUPS_FILE, json::object()  },
                { PRESETS_FILE,        DEFAULT_PRESETS },
                { CONFIG_FILE,         DEFAULT_CONFIG  },
            };
            validate_and_repair_files(defaults);
            log_msg("Config check complete");
            continue;
        }

        if (cmd == "verbose" && !args.empty()) {
            bool on = (args[0] == "1" || args[0] == "true" || args[0] == "on" ||
                args[0] == "yes" || args[0] == "y");
            auto cfg = get_runtime_config();
            cfg["verbose_init"] = on;
            save_json_file(CONFIG_FILE, cfg);
            refresh_runtime_config();
            log_msg("Verbose init set to: " + std::string(on ? "true" : "false"));
            continue;
        }

        if (cmd == "status") {
            auto cfg = get_runtime_config();
            json presets;
            {
                std::lock_guard<std::mutex> lk(g_config_lock);
                presets = g_presets_cache.is_null() ? load_presets() : g_presets_cache;
            }
            std::string resolved = resolve_mode(cfg.value("mode", "balanced"), presets);
            log_msg("Version: " + display_version(VERSION));
            log_msg(std::string("Running: ") +
                (g_running.load() ? "true" : "false") +
                " | Paused: " +
                (g_paused.load() ? "true" : "false"));
            {
                std::lock_guard<std::mutex> lk(g_game_name_mutex);
                log_msg("Current game: " +
                    (g_current_game_name.empty() ? "None" : g_current_game_name));
            }
            {
                std::lock_guard<std::mutex> lk(g_session_mutex);
                if (g_session_active.load()) {
                    auto es = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::steady_clock::now() - g_session_start_tp).count();
                    log_msg("Session: active -" +
                        std::to_string(g_active_features.size()) + " optimizations applied, " +
                        std::to_string(es / 60) + "m " + std::to_string(es % 60) + "s elapsed");
                    std::string list;
                    for (size_t i = 0; i < g_active_features.size(); ++i) {
                        if (i) list += ", ";
                        list += g_active_features[i];
                    }
                    if (!list.empty()) log_msg("Applied: " + list);
                }
                else {
                    log_msg("Session: idle - no optimizations currently applied");
                }
            }
            log_msg("Mode: " + cfg.value("mode", "balanced") +
                " | Resolved: " + resolved +
                " | Dry-run: " +
                (cfg.value("dry_run", false) ? "true" : "false"));
            continue;
        }

        if (cmd == "presets") {
            json presets = load_presets();
            std::string names;
            for (auto it = presets.begin(); it != presets.end(); ++it)
                names += it.key() + " ";
            log_msg("Presets: " + (names.empty() ? "None" : names));
            continue;
        }

        if (cmd == "mode" && !args.empty()) {
            if (!load_presets().contains(to_lower(args[0]))) {
                log_msg("Unknown mode: " + args[0] + " (type 'presets' to list them)");
                continue;
            }
            auto cfg = get_runtime_config();
            cfg["mode"] = to_lower(args[0]);
            save_json_file(CONFIG_FILE, cfg);
            refresh_runtime_config();
            log_msg("Mode set to: " + args[0]);
            continue;
        }

        if (cmd == "dryrun" && !args.empty()) {
            bool val = (args[0] == "1" || args[0] == "true" || args[0] == "on" ||
                args[0] == "yes" || args[0] == "y");
            auto cfg = get_runtime_config();
            cfg["dry_run"] = val;
            save_json_file(CONFIG_FILE, cfg);
            refresh_runtime_config();
            log_msg("Dry-run set to: " + std::string(val ? "true" : "false"));
            continue;
        }

        if (cmd == "color") {
            if (args.empty()) { list_themes(); }
            else { apply_console_color(args[0]); save_theme(args[0]); }
            continue;
        }
        if (cmd == "theme") { list_themes(); continue; }
        if (cmd == "history") {
            int n = 10;
            if (!args.empty()) { try { n = std::stoi(args[0]); } catch (...) {} }
            show_history(n); continue;
        }
        if (cmd == "benchmark") { run_benchmark(); continue; }
        if (cmd == "standby") { clean_standby_list(); continue; }
        if (cmd == "hagscheck") {
            const int h = hags_state();
            log_msg(std::string("[GPU] Hardware-accelerated GPU scheduling: ") + (h == 1 ? "on" : h == 0 ? "off" : "not supported"));
            continue;
        }
        if (cmd == "togglefeature") {
            if (args.empty()) { log_msg("[TOGGLE] Usage: togglefeature <feature_name>"); continue; }
            std::string feat = args[0];
            if (feat == "auto_discovery") {
                json cfg = load_json_file(CONFIG_FILE, json::object());
                bool cur = cfg.value("features", json::object()).value("auto_discovery", true);
                cfg["features"]["auto_discovery"] = !cur;
                save_json_file(CONFIG_FILE, cfg);
                set_discovery_enabled(!cur);
                log_msg("[TOGGLE] auto_discovery -> " + std::string(!cur ? "ON" : "OFF"));
                refresh_runtime_config();
                continue;
            }
            if (!DEFAULT_PRESETS["balanced"]["features"].contains(feat)) {
                log_msg("[TOGGLE] Unknown feature: " + feat);
                continue;
            }
            // Tweaks belong to the active preset; only custom presets are editable
            std::string mode = resolve_mode(get_runtime_config().value("mode", "balanced"), load_presets());
            if (is_builtin_preset(mode)) {
                log_msg("[TOGGLE] '" + mode + "' is a built-in preset and can't be changed. "
                    "Make your own on the Tweaks page, then select it.");
                continue;
            }
            json file = load_json_file(PRESETS_FILE, DEFAULT_PRESETS);
            json full = preset_features_full(load_presets(), mode);
            bool cur = full[feat].get<bool>();
            full[feat] = !cur;
            file[mode]["features"] = full;
            save_json_file(PRESETS_FILE, file);
            log_msg("[TOGGLE] " + feat + " -> " + (!cur ? "ON" : "OFF") + " in preset " + mode);
            refresh_runtime_config();
            continue;
        }
        if (cmd == "ramclean") {
            auto cfg = get_runtime_config();
            RamCleanerSettings s;
            s.enabled = true;
            if (cfg.contains("ram_cleaner") && cfg["ram_cleaner"].is_object()) {
                const auto& rc = cfg["ram_cleaner"];
                if (rc.contains("interval_sec") && rc["interval_sec"].is_number_integer())
                    s.interval_sec = rc["interval_sec"].get<int>();
                if (rc.contains("empty_working_sets") && rc["empty_working_sets"].is_boolean())
                    s.empty_working_sets = rc["empty_working_sets"].get<bool>();
                if (rc.contains("flush_file_cache") && rc["flush_file_cache"].is_boolean())
                    s.flush_file_cache = rc["flush_file_cache"].get<bool>();
            }
            if (!args.empty() && args[0] == "status") {
                char buf[128];
                _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                    "[RAM] Config: interval=%ds, working-sets=%s, file-cache=%s",
                    s.interval_sec,
                    s.empty_working_sets ? "on" : "off",
                    s.flush_file_cache ? "on" : "off");
                log_msg(buf);
            }
            else {
                log_msg("[RAM] Manual clean triggered...");
                double freed = run_ram_clean(s);
                char buf[96];
                if (freed >= 0.0)
                    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                        "[RAM] Done. ~%.0f MB freed", freed);
                else
                    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                        "[RAM] Done. (%.0f MB consumed by OS - normal)", - freed);
                log_msg(buf);
            }
            continue;
        }

        if (cmd == "reload") {
            log_msg("[RELOAD] Restarting Optimizer...");
            schedule_relaunch();
            g_exit_code.store(WORKER_EXIT_RELOAD);
            safe_exit("Reload requested");
            return;
        }

        log_msg("Unknown command. Type 'help'.");
    }
}
