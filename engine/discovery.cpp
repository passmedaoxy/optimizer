// discovery.cpp: Auto-discovery: spotting unknown games by CPU / GPU / fullscreen use, and the "add this game?" wizard.
#include "pch.h"
#include "engine.h"

// ============================================================
// AUTO GAME DISCOVERY (CPU/GPU/Fullscreen detection)
// ============================================================

// - Per-process CPU usage -------------------------------------
struct ProcCpuEntry {
    ULONGLONG last_time = 0;
    ULONGLONG last_sys = 0;
};
static std::map<DWORD, ProcCpuEntry> g_cpu_history;

// Pass sys_total=0 to let the function fetch it itself (legacy callers)
static double get_process_cpu_percent(DWORD pid, ULONGLONG sys_total = 0)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!h) return 0.0;

    FILETIME ct{}, et{}, kt{}, ut{};
    if (!GetProcessTimes(h, &ct, &et, &kt, &ut)) {
        CloseHandle(h); return 0.0;
    }
    CloseHandle(h);

    auto ft64 = [](FILETIME f) -> ULONGLONG {
        return (static_cast<ULONGLONG>(f.dwHighDateTime) << 32ULL) |
            static_cast<ULONGLONG>(f.dwLowDateTime);
        };

    ULONGLONG proc_time = ft64(kt) + ft64(ut);

    if (sys_total == 0) {
        FILETIME sys_idle{}, sys_kernel{}, sys_user{};
        GetSystemTimes(&sys_idle, &sys_kernel, &sys_user);
        sys_total = ft64(sys_kernel) + ft64(sys_user);
    }

    auto& entry = g_cpu_history[pid];
    if (entry.last_time == 0) {
        entry.last_time = proc_time;
        entry.last_sys = sys_total;
        return 0.0;
    }

    ULONGLONG delta_proc = proc_time - entry.last_time;
    ULONGLONG delta_sys = sys_total - entry.last_sys;
    entry.last_time = proc_time;
    entry.last_sys = sys_total;

    if (delta_sys == 0) return 0.0;

    static double s_cpu_cores = 0.0;
    if (s_cpu_cores == 0.0) {
        SYSTEM_INFO _si{}; GetSystemInfo(&_si);
        s_cpu_cores = static_cast<double>(_si.dwNumberOfProcessors);
    }
    const double cores = s_cpu_cores;
    return (static_cast<double>(delta_proc) /
        static_cast<double>(delta_sys)) * 100.0 * cores;
}

// - Fullscreen check ------------------------------------------
static bool window_is_fullscreen(HWND hwnd)
{
    if (!hwnd || !IsWindowVisible(hwnd)) return false;
    RECT wr{};
    GetWindowRect(hwnd, &wr);
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{ sizeof(mi) };
    if (!GetMonitorInfoW(mon, &mi)) return false;
    return wr.left == mi.rcMonitor.left &&
        wr.top == mi.rcMonitor.top &&
        wr.right == mi.rcMonitor.right &&
        wr.bottom == mi.rcMonitor.bottom;
}

static DWORD get_foreground_pid()
{
    HWND fg = GetForegroundWindow();
    if (!fg) return 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid;
}

// - Blacklist of known non-game processes ---------------------
static const std::set<std::string> DISCOVERY_BLACKLIST = {
    "explorer.exe", "chrome.exe", "firefox.exe", "msedge.exe",
    "opera.exe", "brave.exe", "discord.exe", "discordptb.exe",
    "discordcanary.exe", "steam.exe", "steamwebhelper.exe",
    "epicgameslauncher.exe", "eadesktop.exe", "upc.exe",
    "galaxyclient.exe", "battlenet.exe", "agent.exe",
    "nvcontainer.exe", "nvdisplay.container.exe", "nvcplui.exe",
    "dwm.exe", "csrss.exe", "svchost.exe", "lsass.exe",
    "taskhostw.exe", "taskmgr.exe", "searchhost.exe",
    "shellexperiencehost.exe", "startmenuexperiencehost.exe",
    "sihost.exe", "ctfmon.exe", "conhost.exe", "cmd.exe",
    "powershell.exe", "pwsh.exe", "windowsterminal.exe", "msiexec.exe",
    "msmpeng.exe", "nissrv.exe", "antimalware service executable",
    "regedit.exe", "notepad.exe", "notepad++.exe", "calc.exe",
    "mspaint.exe", "snippingtool.exe", "snagit32.exe",
    "code.exe", "devenv.exe", "rider64.exe", "idea64.exe",
    "slack.exe", "teams.exe", "zoom.exe", "skype.exe",
    "spotify.exe", "vlc.exe", "wmplayer.exe", "mpc-hc64.exe",
    "obs64.exe", "obs32.exe", "streamlabs obs.exe",
    "afterburner.exe", "msiafterburner.exe", "rtss.exe",
    "hwinfo64.exe", "hwmonitor.exe", "cpuid.exe",
    "amd software.exe", "radeon software.exe", "cncmd.exe",
    "optimizer.exe", "apex.exe",
};

// - Load / save never-ask list --------------------------------
static std::set<std::string> load_never_ask()
{
    std::set<std::string> result;
    json j = load_json_file(NEVER_ASK_FILE, json::array());
    if (j.is_array())
        for (auto& v : j)
            if (v.is_string()) result.insert(v.get<std::string>());
    return result;
}

void save_never_ask(const std::set<std::string>& list)
{
    json j = json::array();
    for (auto& s : list) j.push_back(s);
    save_json_file(NEVER_ASK_FILE, j);
}

std::set<std::string> g_never_ask;
std::set<std::string> g_discovery_declined;
static bool                  g_never_ask_loaded = false;

// - DXGI check - cached, only re-checks every 10 polls ------
// Once a process is confirmed as having GPU modules we never re-check.
// avoids EnumProcessModules hammering every 2s
static std::unordered_map<DWORD, bool> g_dxgi_cache;

static bool process_has_dxgi(DWORD pid)
{
    // Return cached result if already confirmed positive
    auto it = g_dxgi_cache.find(pid);
    if (it != g_dxgi_cache.end() && it->second) return true;

    HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ,
        FALSE, pid);
    if (!h) return false;

    // Only grab first 128 modules -3D apps load dxgi/d3d early
    HMODULE mods[128]{};
    DWORD needed = 0;
    bool found = false;
    if (EnumProcessModules(h, mods, sizeof(mods), &needed)) {
        DWORD count = std::min(needed / static_cast<DWORD>(sizeof(HMODULE)),
            static_cast<DWORD>(128));
        for (DWORD i = 0; i < count; i++) {
            wchar_t name[48]{};
            GetModuleBaseNameW(h, mods[i], name, 48);
            // Manual lowercase compare - avoids string alloc
            wchar_t low[48]{};
            for (int j = 0; j < 48 && name[j]; j++)
                low[j] = static_cast<wchar_t>(towlower(name[j]));
            if (wcscmp(low, L"dxgi.dll") == 0 ||
                wcscmp(low, L"d3d11.dll") == 0 ||
                wcscmp(low, L"d3d12.dll") == 0 ||
                wcscmp(low, L"d3d9.dll") == 0 ||
                wcscmp(low, L"opengl32.dll") == 0 ||
                wcscmp(low, L"vulkan-1.dll") == 0) {
                found = true;
                break;
            }
        }
    }
    CloseHandle(h);
    g_dxgi_cache[pid] = found;
    return found;
}

// - Sustained signal tracker ----------------------------------
struct DiscoveryCandidate {
    std::string  name;
    std::wstring exe_path;
    int          high_cpu_polls = 0;
    int          gpu_polls = 0;   // polls where DXGI/d3d confirmed
    bool         was_fullscreen = false;
    bool         prompted = false;
};
static std::map<DWORD, DiscoveryCandidate> g_discovery_candidates;

// - Prompt user to add discovered game -----------------------
static void prompt_add_game(DWORD pid, DiscoveryCandidate& cand)
{
    if (cand.prompted) return;
    cand.prompted = true;

    std::string exe_lower = to_lower(cand.name);
    json games_check = load_json_file(GAMES_FILE, json::object());
    if (games_check.contains(exe_lower)) return;
    if (g_never_ask.count(exe_lower)) return;
    if (g_discovery_declined.count(exe_lower)) return;

    // Just queue the item - wizard in command_loop handles all prompting
    {
        std::lock_guard<std::mutex> lk(g_console_mutex);
        g_pending_discovery.push_back({ pid, cand.name, cand.exe_path });
    }
}

static HANDLE g_discovery_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);

// Every switch of auto-detection goes through here, so its loop can sleep while it's off.
void set_discovery_enabled(bool on)
{
    g_discovery_enabled.store(on);
    if (on) SetEvent(g_discovery_wake);
}

// - Auto-discovery scan loop (runs in its own thread) ---------
void auto_discovery_loop(const json& /*presets*/)
{
    // Lazy-load never_ask now that NEVER_ASK_FILE path is initialized
    if (!g_never_ask_loaded) {
        g_never_ask = load_never_ask();
        g_never_ask_loaded = true;
    }

    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    if (g_discovery_enabled.load()) {
        log_msg("[DETECTION] Auto-detection started");
        log_msg("[DETECTION] Requires 2 of 3 signals: fullscreen / CPU>30% / GPU (DXGI)");
    }

    // Timings:
    //   Fast poll (fullscreen + CPU): every 3 seconds
    //   GPU check (expensive):        every 15 seconds, only on CPU/FS candidates
    //   games.json reload:            every 30 seconds
    const int POLLS_NEEDED = 5;   // 5 x 3s = 15s sustained
    const int POLL_MS = 3000;
    const int GPU_CHECK_EVERY = 5;   // every 5 fast polls = ~15s
    const int GAMES_RELOAD_EVERY = 10; // every 10 polls = ~30s

    int poll_count = 0;
    int games_countdown = 0;
    json current_games = load_json_file(GAMES_FILE, json::object());

    while (g_running.load()) {
        if (!g_discovery_enabled.load()) {   // off (the default): sleep until it's turned on
            WaitForSingleObject(g_discovery_wake, INFINITE);
            continue;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(POLL_MS));
        if (g_paused.load()) continue;
        if (!g_discovery_enabled.load()) continue;

        // Don't run while a known game is active
        {
            std::lock_guard<std::mutex> lk(g_game_name_mutex);
            if (!g_current_game_name.empty()) {
                // Clear candidates and dxgi cache when game ends
                g_discovery_candidates.clear();
                g_dxgi_cache.clear();
                continue;
            }
        }

        poll_count++;
        bool do_gpu_check = (poll_count % GPU_CHECK_EVERY == 0);

        // Reload games.json periodically - not every poll
        if (games_countdown <= 0) {
            current_games = load_json_file(GAMES_FILE, json::object());
            games_countdown = GAMES_RELOAD_EVERY;
        }
        games_countdown--;

        // Only check the foreground process + processes with a visible window
        // This cuts the candidate pool from ~100 to ~5-10 typically
        DWORD fg_pid = get_foreground_pid();
        HWND  fg_wnd = GetForegroundWindow();
        bool  fg_fs = window_is_fullscreen(fg_wnd);

        // Build set of PIDs that have visible windows (cheaper than scanning all)
        static std::unordered_set<DWORD> s_win_pids;
        s_win_pids.clear();
        EnumWindows([](HWND hwnd, LPARAM) -> BOOL {
            if (!IsWindowVisible(hwnd)) return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(hwnd, &pid);
            if (pid) s_win_pids.insert(pid);
            return TRUE;
            }, 0);

        // Clean stale candidates (only keep window-visible pids)
        for (auto it = g_discovery_candidates.begin();
            it != g_discovery_candidates.end(); ) {
            if (!s_win_pids.count(it->first))
                it = g_discovery_candidates.erase(it);
            else ++it;
        }
        // Clean dxgi cache of dead pids
        for (auto it = g_dxgi_cache.begin(); it != g_dxgi_cache.end(); ) {
            if (!s_win_pids.count(it->first))
                it = g_dxgi_cache.erase(it);
            else ++it;
        }

        // Lightweight scan - no handle opens, name only
        auto all_procs = enumerate_processes_light();

        // Fetch system times ONCE for the whole poll cycle
        FILETIME _idle{}, _kernel{}, _user{};
        GetSystemTimes(&_idle, &_kernel, &_user);
        ULONGLONG poll_sys_total =
            ((static_cast<ULONGLONG>(_kernel.dwHighDateTime) << 32ULL) | _kernel.dwLowDateTime) +
            ((static_cast<ULONGLONG>(_user.dwHighDateTime) << 32ULL) | _user.dwLowDateTime);

        for (auto& proc : all_procs) {
            // Must have a visible window - skip background services entirely
            if (!s_win_pids.count(proc.pid)) continue;

            std::string nl = to_lower(proc.name);
            if (DISCOVERY_BLACKLIST.count(nl))   continue;
            if (current_games.contains(nl))       continue;
            if (g_never_ask.count(nl))            continue;
            if (g_discovery_declined.count(nl))   continue;

            auto& cand = g_discovery_candidates[proc.pid];
            cand.name = proc.name;
            // exe_path not fetched yet - only looked up if candidate triggers

            // - Signal 1: Fullscreen (free) --------------------
            if (proc.pid == fg_pid && fg_fs)
                cand.was_fullscreen = true;

            // - Signal 2: CPU - shared sys_total, one syscall total
            double cpu = get_process_cpu_percent(proc.pid, poll_sys_total);
            bool hi_cpu = (cpu >= 30.0);
            if (hi_cpu) cand.high_cpu_polls = std::min(cand.high_cpu_polls + 1, POLLS_NEEDED + 1);
            else        cand.high_cpu_polls = std::max(0, cand.high_cpu_polls - 1);

            // - Signal 3: GPU - only if CPU or FS seen, every N polls
            bool cpu_or_fs = cand.was_fullscreen || (cand.high_cpu_polls >= 2);
            if (do_gpu_check && cpu_or_fs) {
                bool has_gpu = process_has_dxgi(proc.pid);
                if (has_gpu) cand.gpu_polls = std::min(cand.gpu_polls + 1, POLLS_NEEDED + 1);
                else         cand.gpu_polls = std::max(0, cand.gpu_polls - 1);
            }

            // Need 2 of 3 signals
            int signals = (cand.was_fullscreen ? 1 : 0)
                + (cand.high_cpu_polls >= POLLS_NEEDED ? 1 : 0)
                + (cand.gpu_polls >= POLLS_NEEDED ? 1 : 0);

            if (signals >= 2 && !cand.prompted) {
                // Now fetch exe path - only happens once per candidate ever
                if (cand.exe_path.empty()) {
                    HANDLE hx = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,
                        FALSE, proc.pid);
                    if (hx) {
                        wchar_t buf[MAX_PATH]{};
                        DWORD len = MAX_PATH;
                        if (QueryFullProcessImageNameW(hx, 0, buf, &len))
                            cand.exe_path = buf;
                        CloseHandle(hx);
                    }
                }
                prompt_add_game(proc.pid, cand);
            }
        }
    }
}

DiscoveryWizardState g_wizard_state;
bool                 g_wizard_active = false;

void discovery_wizard_prompt(DiscoveryStep step, const std::string& name)
{
    switch (step) {
    case DiscoveryStep::AskAdd:
        log_msg("");
        log_msg("==========================================================");
        log_msg("[DISCOVERY] New game detected: " + name);
        log_msg("  Add it to Optimizer?");
        log_msg("  yes   - add it");
        log_msg("  no    - skip this session");
        log_msg("  never - never ask about this again");
        log_msg("==========================================================");
        break;
    case DiscoveryStep::AskMode:
        log_msg("[DISCOVERY] Choose a mode:");
        log_msg("  balanced   - recommended for most games (default)");
        log_msg("  safe       - minimal changes, most compatible");
        log_msg("  aggressive - maximum performance");
        break;
    case DiscoveryStep::AskGroup:
        log_msg("[DISCOVERY] Which launcher? (preserves it when closing background apps)");
        log_msg("  steam / epic / ea / ubisoft / battlenet / gog / none");
        log_msg("  Press Enter to default to steam");
        break;
    case DiscoveryStep::AskPreserve:
        log_msg("[DISCOVERY] Any extra processes to keep open?");
        log_msg("  Enter names separated by spaces (e.g. discord.exe obs64.exe)");
        log_msg("  Press Enter to skip");
        break;
    case DiscoveryStep::AskRamCleaner:
        log_msg("[DISCOVERY] Enable RAM cleaner for this game? (yes / no)");
        log_msg("  Periodically clears standby memory while the game is running");
        break;
    case DiscoveryStep::AskRamInterval:
        log_msg("[DISCOVERY] RAM clean interval in seconds? (10-3600, default 60)");
        log_msg("  Press Enter for 60s");
        break;
    default: break;
    }
}

void discovery_wizard_finish(DiscoveryWizardState& ws)
{
    std::string exe_lower = to_lower(ws.item.name);

    json entry;
    entry["mode"] = ws.mode;
    entry["timer"] = true;

    json grp_arr = json::array();
    if (ws.group != "none" && !ws.group.empty())
        grp_arr.push_back(ws.group);
    entry["preserve_groups"] = grp_arr;

    json proc_arr = json::array();
    for (auto& p : ws.preserve_procs)
        if (!p.empty()) proc_arr.push_back(p);
    entry["preserve_processes"] = proc_arr;

    if (ws.ram_cleaner) {
        entry["ram_cleaner"]["enabled"] = true;
        entry["ram_cleaner"]["interval_sec"] = ws.ram_interval;
        entry["ram_cleaner"]["empty_working_sets"] = true;
        entry["ram_cleaner"]["flush_file_cache"] = true;
    }

    json games_json = load_json_file(GAMES_FILE, json::object());
    games_json[exe_lower] = entry;
    save_json_file(GAMES_FILE, games_json);

    log_msg("[DISCOVERY] Added " + ws.item.name + " with mode '" + ws.mode + "'");
    if (!grp_arr.empty())
        log_msg("[DISCOVERY] Preserve group: " + ws.group);
    if (!proc_arr.empty()) {
        std::string pl;
        for (auto& p : ws.preserve_procs) pl += p + " ";
        log_msg("[DISCOVERY] Preserve processes: " + pl);
    }
    if (ws.ram_cleaner)
        log_msg("[DISCOVERY] RAM cleaner: every " + std::to_string(ws.ram_interval) + "s");
    log_msg("[DISCOVERY] Saved to games.json, it will be optimized from its next detection");
}

void handle_discovery_response(const std::string& response)
{
    std::unique_lock<std::mutex> lk(g_console_mutex);

    // Start wizard if none active
    if (!g_wizard_active) {
        if (g_pending_discovery.empty()) return;
        g_wizard_state = DiscoveryWizardState{};
        g_wizard_state.item = g_pending_discovery.front();
        g_pending_discovery.erase(g_pending_discovery.begin());
        g_wizard_active = true;
        lk.unlock();
        discovery_wizard_prompt(DiscoveryStep::AskAdd, g_wizard_state.item.name);
        return;
    }
    lk.unlock();

    std::string r = to_lower(trim(response));
    std::string exe_lower = to_lower(g_wizard_state.item.name);
    auto& ws = g_wizard_state;

    switch (ws.step) {
    case DiscoveryStep::AskAdd:
        if (r == "never") {
            g_never_ask.insert(exe_lower);
            save_never_ask(g_never_ask);
            log_msg("[DISCOVERY] " + ws.item.name + " added to never-ask list");
            g_wizard_active = false;
            return;
        }
        if (r == "no" || r == "n") {
            g_discovery_declined.insert(exe_lower);
            log_msg("[DISCOVERY] Skipped " + ws.item.name + " (this session only)");
            g_wizard_active = false;
            return;
        }
        if (r == "yes" || r == "y") {
            ws.step = DiscoveryStep::AskMode;
            discovery_wizard_prompt(DiscoveryStep::AskMode, ws.item.name);
            return;
        }
        log_msg("[DISCOVERY] Type yes, no, or never");
        discovery_wizard_prompt(DiscoveryStep::AskAdd, ws.item.name);
        break;

    case DiscoveryStep::AskMode:
        if (r == "safe")            ws.mode = "safe";
        else if (r == "aggressive") ws.mode = "aggressive";
        else                        ws.mode = "balanced";
        ws.step = DiscoveryStep::AskGroup;
        discovery_wizard_prompt(DiscoveryStep::AskGroup, ws.item.name);
        break;

    case DiscoveryStep::AskGroup: {
        static const std::set<std::string> valid_groups = {
            "steam","epic","ea","ubisoft","battlenet","gog","none",""
        };
        ws.group = (valid_groups.count(r)) ? r : (r.empty() ? "steam" : "steam");
        ws.step = DiscoveryStep::AskPreserve;
        discovery_wizard_prompt(DiscoveryStep::AskPreserve, ws.item.name);
        break;
    }
    case DiscoveryStep::AskPreserve:
        if (!r.empty()) {
            std::istringstream ss(r);
            std::string tok;
            while (ss >> tok) ws.preserve_procs.push_back(tok);
        }
        ws.step = DiscoveryStep::AskRamCleaner;
        discovery_wizard_prompt(DiscoveryStep::AskRamCleaner, ws.item.name);
        break;

    case DiscoveryStep::AskRamCleaner:
        ws.ram_cleaner = (r == "yes" || r == "y");
        if (ws.ram_cleaner) {
            ws.step = DiscoveryStep::AskRamInterval;
            discovery_wizard_prompt(DiscoveryStep::AskRamInterval, ws.item.name);
        }
        else {
            discovery_wizard_finish(ws);
            g_wizard_active = false;
        }
        break;

    case DiscoveryStep::AskRamInterval:
        try {
            int v = std::stoi(r);
            ws.ram_interval = (v >= 10 && v <= 3600) ? v : 60;
        }
        catch (...) { ws.ram_interval = 60; }
        discovery_wizard_finish(ws);
        g_wizard_active = false;
        break;

    default:
        g_wizard_active = false;
        break;
    }
}

// ============================================================
// WIZARD
// ============================================================

void wizard()
{
    log_msg("[WIZARD] Starting setup...");
    ensure_files();
    auto presets = load_presets();

    std::string preset_names;
    for (auto it = presets.begin(); it != presets.end(); ++it)
        preset_names += it.key() + " ";
    std::cout << "Available modes: " << preset_names << "\n";

    std::string new_mode;
    std::cout << "Default mode (blank to keep current): ";
    input_getline(new_mode);
    new_mode = trim(new_mode);
    if (!new_mode.empty()) {
        auto cfg = get_runtime_config();
        cfg["mode"] = new_mode;
        save_json_file(CONFIG_FILE, cfg);
        log_msg("[WIZARD] Set config mode -> " + new_mode);
    }

    std::string yn;
    std::cout << "Add a game exe now? (y/n): ";
    input_getline(yn);
    if (to_lower(trim(yn)) == "y") {
        std::string gexe, timer_str, gmode, pgrps, pprocs;
        std::cout << "Game process name (example: cs2.exe): ";  input_getline(gexe);
        std::cout << "Enable timer resolution? (y/n): ";        input_getline(timer_str);
        std::cout << "Game mode override (blank for default): "; input_getline(gmode);
        std::cout << "Preserve groups (comma, blank none): ";    input_getline(pgrps);
        std::cout << "Preserve processes (comma, blank none): "; input_getline(pprocs);

        bool timer = (to_lower(trim(timer_str)) == "y");
        json entry;
        entry["timer"] = timer;
        if (!trim(gmode).empty()) entry["mode"] = trim(gmode);
        if (!trim(pgrps).empty()) {
            json arr = json::array();
            for (auto& g : str_split(pgrps, ',')) arr.push_back(g);
            entry["preserve_groups"] = arr;
        }
        if (!trim(pprocs).empty()) {
            json arr = json::array();
            for (auto& p : str_split(pprocs, ',')) arr.push_back(p);
            entry["preserve_processes"] = arr;
        }
        json games_json = load_json_file(GAMES_FILE, json::object());
        games_json[to_lower(trim(gexe))] = entry;
        save_json_file(GAMES_FILE, games_json);
        log_msg("[WIZARD] Added game -> " + gexe);
    }

    std::cout << "Add apps to close list? (y/n): ";
    input_getline(yn);
    if (to_lower(trim(yn)) == "y") {
        auto close_list = load_list(CLOSE_APPS_FILE);
        std::string items;
        std::cout << "Process names comma-separated: ";
        input_getline(items);
        json arr = json::array();
        for (auto& x : close_list) arr.push_back(x);
        for (auto& x : str_split(items, ','))
            if (std::find(close_list.begin(), close_list.end(), x) == close_list.end())
                arr.push_back(x);
        save_json_file(CLOSE_APPS_FILE, arr);
        log_msg("[WIZARD] Updated close_apps.json");
    }

    refresh_runtime_config();
    log_msg("[WIZARD] Done. Type 'check' to validate configs.");
}
