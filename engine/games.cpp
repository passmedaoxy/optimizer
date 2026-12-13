// games.cpp: Games: which launcher a game belongs to, game detection, the quick per-game mode switch, addgame.
#include "pch.h"
#include "engine.h"

// ============================================================
// LAUNCHER DETECTION
// ============================================================

// - Registry helpers -----------------------------------------
std::wstring reg_read_wstr(HKEY root, const std::wstring& path,
    const std::wstring& name)
{
    HKEY key;
    if (RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return L"";
    wchar_t buf[2048]{};
    DWORD sz = sizeof(buf) - sizeof(wchar_t);   // a value may come without its terminating null
    DWORD type = 0;
    const bool ok = RegQueryValueExW(key, name.c_str(), nullptr, &type,
        reinterpret_cast<BYTE*>(buf), &sz) == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ);
    RegCloseKey(key);
    return ok ? std::wstring(buf) : L"";
}

// - Find Steam install path (registry, any drive) -------------
static std::wstring find_steam_path()
{
    std::wstring p = reg_read_wstr(HKEY_CURRENT_USER,
        L"Software\\Valve\\Steam", L"SteamPath");
    if (!p.empty()) {
        std::replace(p.begin(), p.end(), L'/', L'\\');
        return p;
    }
    // fallback
    p = reg_read_wstr(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath");
    return p;
}

// - Get all Steam library folders ----------------------------
static std::vector<std::wstring> get_steam_libraries()
{
    std::vector<std::wstring> libs;
    std::wstring steam = find_steam_path();
    if (steam.empty()) return libs;
    libs.push_back(steam + L"\\steamapps\\common");

    // Parse libraryfolders.vdf
    fs::path vdf = fs::path(steam) / "steamapps" / "libraryfolders.vdf";
    if (!fs::exists(vdf)) return libs;
    std::ifstream f(vdf);
    std::string line;
    while (std::getline(f, line)) {
        // Look for "path" entries
        auto pos = line.find("\"path\"");
        if (pos == std::string::npos) continue;
        auto q1 = line.find('"', pos + 6);
        if (q1 == std::string::npos) continue;
        auto q2 = line.find('"', q1 + 1);
        if (q2 == std::string::npos) continue;
        std::string path = line.substr(q1 + 1, q2 - q1 - 1);
        // unescape forward slashes
        std::replace(path.begin(), path.end(), '/', '\\');
        std::wstring wpath = to_wide(path) + L"\\steamapps\\common";
        if (fs::exists(wpath) && std::find(libs.begin(), libs.end(), wpath) == libs.end())
            libs.push_back(wpath);
    }
    return libs;
}

// - Detect which launcher owns a game exe path ----------------
Launcher detect_launcher(const std::wstring& exe_path)
{
    std::wstring low = exe_path;
    std::transform(low.begin(), low.end(), low.begin(), ::towlower);

    // Steam - check if path is under any Steam library
    auto steam_libs = get_steam_libraries();
    for (auto& lib : steam_libs) {
        std::wstring lib_low = lib;
        std::transform(lib_low.begin(), lib_low.end(), lib_low.begin(), ::towlower);
        if (low.find(lib_low) != std::wstring::npos)
            return Launcher::Steam;
    }
    // Also check steamapps in path
    if (low.find(L"steamapps") != std::wstring::npos)
        return Launcher::Steam;

    // Epic
    if (low.find(L"epic games") != std::wstring::npos)
        return Launcher::Epic;

    // EA
    if (low.find(L"ea games") != std::wstring::npos ||
        low.find(L"electronic arts") != std::wstring::npos ||
        low.find(L"ea desktop") != std::wstring::npos)
        return Launcher::EA;

    // Ubisoft
    if (low.find(L"ubisoft") != std::wstring::npos)
        return Launcher::Ubisoft;

    // Battle.net
    if (low.find(L"battle.net") != std::wstring::npos ||
        low.find(L"battlenet") != std::wstring::npos ||
        low.find(L"blizzard") != std::wstring::npos)
        return Launcher::Battlenet;

    // GOG
    if (low.find(L"gog galaxy") != std::wstring::npos ||
        low.find(L"gogcom") != std::wstring::npos)
        return Launcher::GOG;

    return Launcher::Unknown;
}

// ============================================================
// GAME DETECTION
// ============================================================
#ifdef OPTIMIZER_DEV
std::atomic<DWORD> g_dev_fake_pid{ 0 };
#endif

GameDetectResult wait_for_game(
    std::map<std::string, json>& games)
{
    if (!is_clean()) log_msg("[STATE] Waiting for supported game...");
    // games.json can change while we wait (UI, discovery, addgame): pick it up
    // without a restart instead of only watching the list loaded at startup.
    std::error_code mt_ec;
    auto games_mtime = fs::last_write_time(GAMES_FILE, mt_ec);
    auto last_mtime_check = std::chrono::steady_clock::now();
    const auto wait_start = std::chrono::steady_clock::now();   // each wait starts quick again (after a game, too)
    // the exe names to look for, lowercase and sorted: rebuilt only when games.json changes
    std::vector<std::wstring> watch;
    auto rebuild_watch = [&]() {
        watch.clear();
        for (const auto& kv : games)
            if (kv.second.value("enabled", true)) watch.push_back(to_wide(to_lower(kv.first)));   // "enabled": false = listed but left alone
        std::sort(watch.begin(), watch.end());
    };
    rebuild_watch();
    sync_launch_prefs();
    while (g_running.load()) {
        tray_tip_refresh();
        if (std::chrono::steady_clock::now() - last_mtime_check > std::chrono::seconds(2)) {
            last_mtime_check = std::chrono::steady_clock::now();
            sync_launch_prefs();   // cheap unless games / presets / config / pause changed
            auto mt = fs::last_write_time(GAMES_FILE, mt_ec);
            if (!mt_ec && mt != games_mtime) {
                games_mtime = mt;
                games = load_proc_map(GAMES_FILE);
                rebuild_watch();
                log_msg("[GAMES] games.json changed, now watching " + std::to_string(games.size()) + " games");
            }
        }
        if (g_paused.load()) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            continue;
        }
#ifdef OPTIMIZER_DEV
        if (const DWORD fake = g_dev_fake_pid.load(); fake && pid_exists(fake)) {   // `dev fakegame`
            log_msg("[DETECTED] fakegame.exe (the Dev build's stand-in game, PID " + std::to_string(fake) + ")");
            return { "fakegame.exe", fake, json::object(), true, L"" };
        }
#endif
        // light scan: nothing is allocated unless a listed game is running
        DWORD pid = 0;
        std::wstring exe;
        if (find_process_named(watch, pid, exe)) {
            const std::string name = to_narrow(exe);
            auto it = games.find(to_lower(name));
            if (it != games.end()) {
                std::wstring path;
                if (HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
                    wchar_t buf[MAX_PATH]{};
                    DWORD len = MAX_PATH;
                    if (QueryFullProcessImageNameW(hProc, 0, buf, &len)) path = buf;
                    CloseHandle(hProc);
                }
                log_msg("[DETECTED] " + name);
                return { name, pid, it->second, true, path };
            }
        }
        // back off as the wait goes on: twice a second at first, then once a second, then every
        // 2 s after two minutes. A game takes seconds to load and is then stabilized for a few
        // more, so a 2 s check costs nothing you'd notice; the scan is most of what Optimizer
        // does while it sits in the tray.
        auto idle_secs = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - wait_start).count();
        auto poll_ms = idle_secs < 30 ? 500 : idle_secs < 120 ? 1000 : 2000;
        std::this_thread::sleep_for(std::chrono::milliseconds(poll_ms));
    }
    return {};
}

bool stabilize_game_process(DWORD pid, int window_seconds)
{
    log_msg("[STARTUP] Stabilizing PID " + std::to_string(pid) +
        " for " + std::to_string(window_seconds) + "s...");
    auto start = std::chrono::steady_clock::now();
    while (std::chrono::steady_clock::now() - start <
        std::chrono::seconds(window_seconds) && g_running.load())
    {
        if (!pid_exists(pid)) {
            log_msg("[STARTUP] Process died during stabilization");
            return false;
        }
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
    log_msg("[STARTUP] Stabilization complete");
    return true;
}

// ============================================================
// GAMEMODE (quick per-game mode switch)
// ============================================================
void set_game_mode(const std::string& game, const std::string& mode)
{
    const json presets = load_presets();
    if (!presets.contains(mode)) {
        std::string names;
        for (auto it = presets.begin(); it != presets.end(); ++it) names += (names.empty() ? "" : " / ") + it.key();
        log_msg("[GAMEMODE] Invalid mode: " + mode);
        log_msg("[GAMEMODE] Use: " + names);
        return;
    }
    json games = load_json_file(GAMES_FILE, json::object());
    std::string gl = games_key(games, game);
    if (!games.contains(gl)) {
        log_msg("[GAMEMODE] Game not found: " + game);
        return;
    }
    games[gl]["mode"] = mode;
    save_json_file(GAMES_FILE, games);
    log_msg("[GAMEMODE] " + game + " set to " + mode);
}

// ============================================================
// ADDGAME
// ============================================================

void addgame()
{
    ensure_files();

    // ---- Read available modes from presets.json ----
    json presets = load_presets();
    std::vector<std::string> mode_names;
    for (auto it = presets.begin(); it != presets.end(); ++it)
        mode_names.push_back(it.key());
    std::sort(mode_names.begin(), mode_names.end());

    // ---- Read available groups from process_groups.json ----
    auto groups = load_groups(PROCESS_GROUPS_FILE);
    std::vector<std::string> group_names;
    for (auto& kv : groups)
        group_names.push_back(kv.first);
    std::sort(group_names.begin(), group_names.end());

    std::cout << "\n=== Add Game ===\n";

    // ---- Game exe ----
    std::string gexe;
    std::cout << "Game exe name (e.g. cs2.exe): ";
    input_getline(gexe);
    gexe = trim(gexe);
    if (gexe.empty()) { log_msg("[ADDGAME] Cancelled."); return; }

    // ---- Timer resolution ----
    std::string yn;
    std::cout << "Enable timer resolution? (y/n): ";
    input_getline(yn);
    bool timer = (to_lower(trim(yn)) == "y");

    // ---- Mode ----
    std::cout << "Available modes: ";
    for (size_t i = 0; i < mode_names.size(); ++i)
        std::cout << mode_names[i] << (i + 1 < mode_names.size() ? " / " : "");
    std::cout << "\nMode (blank for aggressive): ";
    std::string gmode;
    input_getline(gmode);
    gmode = trim(gmode);
    if (gmode.empty()) gmode = "aggressive";
    // validate - fall back to aggressive if unknown
    if (std::find(mode_names.begin(), mode_names.end(), to_lower(gmode)) == mode_names.end()) {
        std::cout << "Unknown mode '" << gmode << "', using aggressive.\n";
        gmode = "aggressive";
    }

    // ---- Preserve group ----
    json preserve_groups_arr = json::array();
    if (!group_names.empty()) {
        std::cout << "Available groups: ";
        for (size_t i = 0; i < group_names.size(); ++i)
            std::cout << group_names[i] << (i + 1 < group_names.size() ? " / " : "");
        std::cout << "\nPreserve group (blank for none, comma-separate multiple): ";
        std::string grp_input;
        input_getline(grp_input);
        for (auto& g : str_split(grp_input, ',')) {
            std::string gl = to_lower(g);
            if (groups.count(gl))
                preserve_groups_arr.push_back(gl);
            else if (!gl.empty())
                std::cout << "  Warning: group '" << gl << "' not found in process_groups.json, skipping.\n";
        }
    }
    else {
        std::cout << "No groups defined in process_groups.json, skipping.\n";
    }

    // ---- Extra preserve processes ----
    std::cout << "Extra processes to preserve (comma-separated, blank for none): ";
    std::string pprocs;
    input_getline(pprocs);
    json preserve_procs_arr = json::array();
    for (auto& p : str_split(pprocs, ','))
        if (!p.empty()) preserve_procs_arr.push_back(p);

    // ---- RAM cleaner ----
    std::cout << "Enable RAM cleaner for this game? (y/n): ";
    input_getline(yn);
    bool ram_enabled = (to_lower(trim(yn)) == "y");

    json ram_obj = json();
    if (ram_enabled) {
        std::cout << "RAM clean interval in seconds (blank for global default): ";
        std::string interval_str;
        input_getline(interval_str);
        interval_str = trim(interval_str);
        if (!interval_str.empty()) {
            try {
                int secs = std::stoi(interval_str);
                if (secs < 30)   secs = 30;
                if (secs > 3600) secs = 3600;
                ram_obj["interval_sec"] = secs;
            }
            catch (...) {
                std::cout << "  Invalid number, using global default.\n";
            }
        }
        // if no interval was set, ram_obj stays empty - that means use global default
    }

    // ---- Build entry ----
    json entry;
    entry["timer"] = timer;
    entry["mode"] = to_lower(gmode);
    entry["preserve_groups"] = preserve_groups_arr;
    entry["preserve_processes"] = preserve_procs_arr;

    if (ram_enabled) {
        // always write the ram_cleaner block so the feature flag is explicit
        if (!ram_obj.is_null() && ram_obj.contains("interval_sec"))
            entry["ram_cleaner"]["interval_sec"] = ram_obj["interval_sec"];
        // mark enabled via the feature flag at game level
        entry["ram_cleaner_enabled"] = true;
    }

    // ---- Save ----
    json games_json = load_json_file(GAMES_FILE, json::object());
    std::string key = to_lower(trim(gexe));

    bool overwrite = false;
    if (games_json.contains(key)) {
        std::cout << "'" << gexe << "' already exists. Overwrite? (y/n): ";
        input_getline(yn);
        if (to_lower(trim(yn)) != "y") { log_msg("[ADDGAME] Cancelled."); return; }
        overwrite = true;
    }

    games_json[key] = entry;
    if (save_json_file(GAMES_FILE, games_json)) {
        log_msg("[ADDGAME] " + std::string(overwrite ? "Updated" : "Added") +
            ": " + gexe +
            " | mode: " + gmode +
            " | timer: " + (timer ? "yes" : "no") +
            " | RAM cleaner: " + (ram_enabled ? "yes" : "no"));
        refresh_runtime_config();
    }
    else {
        log_msg("[ADDGAME] Failed to save games.json");
    }
}
