// session.cpp: Sessions: the optimizer loop (apply and restore), history and lifetime stats, restore verification,
// global cleanup, crash recovery, safe exit, panic revert.
#include "pch.h"
#include "engine.h"
#include "../shared/tweak_defs.h"

// ============================================================
// SESSION HISTORY
// ============================================================
std::vector<SessionRecord> g_session_history;
std::mutex g_history_mutex;
SessionRecord g_last_session;  // most recent completed session

// Session history is stored as a plain text file - one line per session
// Format: [TIMESTAMP] | GAME | Xm Ys
void load_session_history()
{
    if (HISTORY_FILE.empty()) return;
    std::ifstream f(HISTORY_FILE);
    if (!f.is_open()) return;
    std::lock_guard<std::mutex> lk(g_history_mutex);
    g_session_history.clear();
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty() || line[0] == '#') continue;
        // Parse: [TIMESTAMP] | GAME | Xm Ys
        SessionRecord r;
        // timestamp between first [ and ]
        size_t ts_start = line.find('[');
        size_t ts_end = line.find(']');
        if (ts_start != std::string::npos && ts_end != std::string::npos)
            r.timestamp = line.substr(ts_start + 1, ts_end - ts_start - 1);
        // fields after the timestamp, split on '|': GAME | DURATION [| PRESET | VERIFY_ISSUES | TWEAKS]
        std::vector<std::string> parts;
        std::string rest = (ts_end != std::string::npos) ? line.substr(ts_end + 1) : line;
        size_t pos = 0;
        while ((pos = rest.find('|')) != std::string::npos) {
            parts.push_back(trim(rest.substr(0, pos)));
            rest = rest.substr(pos + 1);
        }
        parts.push_back(trim(rest));
        // the piece before the first '|' is whatever followed the timestamp: empty
        while (!parts.empty() && parts.front().empty()) parts.erase(parts.begin());
        if (!parts.empty()) r.game = parts[0];
        if (parts.size() >= 2) {   // "5m 12s"
            int m = 0, sec = 0;
            (void)sscanf_s(parts[1].c_str(), "%dm %ds", &m, &sec);
            r.duration_sec = m * 60 + sec;
        }
        // 3.0 fields (older lines stop at the duration)
        if (parts.size() >= 3 && parts[2] != "-") r.mode = parts[2];
        if (parts.size() >= 4) { try { r.verify_issues = std::stoi(parts[3]); } catch (...) {} }
        if (parts.size() >= 5 && parts[4] != "-") r.tweaks = str_split(parts[4], ',');
        if (parts.size() >= 6 && parts[5] != "-") (void)sscanf_s(parts[5].c_str(), "%lf/%lf", &r.fps_avg, &r.fps_low);   // 3.1: "avg/1% low"
        if (r.game.empty()) continue;
        g_session_history.push_back(r);
    }
}
LifetimeStats g_lifetime;   // guarded by g_history_mutex
std::atomic<int> g_sessions_recorded{ 0 };   // history lines written this run (UiStatus)

static void save_lifetime_locked()
{
    if (STATS_FILE.empty()) return;
    json j;
    j["sessions"] = g_lifetime.sessions;
    j["seconds"] = g_lifetime.seconds;
    j["first_session"] = g_lifetime.first;
    json g = json::object();
    for (auto& kv : g_lifetime.games) g[kv.first] = { { "sessions", kv.second.first }, { "seconds", kv.second.second } };
    j["games"] = g;
    save_json_file(STATS_FILE, j);
}

static void count_lifetime_locked(const SessionRecord& r)
{
    ++g_lifetime.sessions;
    g_lifetime.seconds += r.duration_sec;
    if (g_lifetime.first.empty()) g_lifetime.first = r.timestamp;
    auto& g = g_lifetime.games[to_lower(r.game)];
    ++g.first; g.second += r.duration_sec;
}

// Reads stats.json; the first time (no file yet) it starts from whatever history exists.
void load_lifetime_stats()
{
    std::lock_guard<std::mutex> lk(g_history_mutex);
    g_lifetime = LifetimeStats();
    const json j = STATS_FILE.empty() ? json() : load_json_file(STATS_FILE, json());
    if (j.is_object() && j.contains("sessions")) {
        g_lifetime.sessions = j.value("sessions", 0);
        g_lifetime.seconds = j.value("seconds", 0.0);
        g_lifetime.first = j.value("first_session", std::string());
        if (j.contains("games") && j["games"].is_object())
            for (auto it = j["games"].begin(); it != j["games"].end(); ++it)
                if (it.value().is_object())
                    g_lifetime.games[it.key()] = { it.value().value("sessions", 0), it.value().value("seconds", 0.0) };
        return;
    }
    for (const auto& r : g_session_history) count_lifetime_locked(r);
    save_lifetime_locked();
}

static void save_session_record(const SessionRecord& rec)
{
    { std::lock_guard<std::mutex> lk(g_history_mutex); g_last_session = rec; }
    if (HISTORY_FILE.empty()) return;

    // Read existing lines to enforce 50-session limit
    std::vector<std::string> lines;
    {
        std::ifstream fin(HISTORY_FILE);
        std::string line;
        while (std::getline(fin, line))
            if (!line.empty()) lines.push_back(line);
    }

    // Build new line
    int mins = rec.duration_sec / 60;
    int secs = rec.duration_sec % 60;
    char buf[512];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        "[%s] | %s | %dm %ds",
        rec.timestamp.c_str(), rec.game.c_str(), mins, secs);
    std::string line = buf;
    std::string tw;
    for (auto& t : rec.tweaks) tw += (tw.empty() ? "" : ",") + t;
    line += " | " + (rec.mode.empty() ? std::string("-") : rec.mode) + " | " + std::to_string(rec.verify_issues) + " | " + (tw.empty() ? "-" : tw);
    char fps[48] = "-";
    if (rec.fps_avg > 0) _snprintf_s(fps, sizeof(fps), _TRUNCATE, "%.1f/%.1f", rec.fps_avg, rec.fps_low);
    line += std::string(" | ") + fps;
    lines.push_back(line);

    // Keep last 50
    while (lines.size() > 50) lines.erase(lines.begin());

    std::ofstream fout(HISTORY_FILE, std::ios::out | std::ios::trunc);
    fout << "# Optimizer Session History - one line per session\n";
    fout << "# Format: [TIMESTAMP] | GAME | DURATION | PRESET | VERIFY_ISSUES | TWEAKS | FPS avg/1% low\n";
    fout << "#\n";
    for (auto& l : lines) fout << l << "\n";
}

void show_history(int count)
{
    std::lock_guard<std::mutex> lk(g_history_mutex);
    if (g_session_history.empty()) {
        log_msg("[HISTORY] No session history yet.");
        return;
    }
    int start = static_cast<int>(g_session_history.size()) - count;
    if (start < 0) start = 0;
    log_msg("[HISTORY] Last " +
        std::to_string(static_cast<int>(g_session_history.size()) - start) +
        " sessions:");
    for (int i = start; i < static_cast<int>(g_session_history.size()); ++i) {
        auto& r = g_session_history[i];
        int mins = r.duration_sec / 60;
        int secs = r.duration_sec % 60;
        char buf[256];
        _snprintf_s(buf, sizeof(buf), _TRUNCATE,
            "  [%s]  %-30s  %dm %ds",
            r.timestamp.c_str(), r.game.c_str(), mins, secs);
        log_msg(buf);
    }
}

// ============================================================
// BENCHMARK (before/after responsiveness)
// ============================================================

void run_benchmark()
{
    log_msg("[BENCH] Running responsiveness benchmark...");

    // Measure context switch latency via high-res timer
    LARGE_INTEGER freq{}, t1{}, t2{};
    QueryPerformanceFrequency(&freq);
    double total = 0;
    const int samples = 1000;
    for (int i = 0; i < samples; ++i) {
        QueryPerformanceCounter(&t1);
        Sleep(0);
        QueryPerformanceCounter(&t2);
        total += static_cast<double>(t2.QuadPart - t1.QuadPart) /
            static_cast<double>(freq.QuadPart) * 1000.0;
    }
    double latency_ms = total / samples;

    // Measure memory bandwidth (simple)
    const size_t buf_size = 64ULL * 1024ULL * 1024ULL; // 64MB
    std::vector<char> bench_buf(buf_size, 0);
    LARGE_INTEGER freq2{}, t3{}, t4{};
    QueryPerformanceFrequency(&freq2);
    QueryPerformanceCounter(&t3);
    memset(bench_buf.data(), 1, buf_size);
    QueryPerformanceCounter(&t4);
    double mem_bw_gbs = (static_cast<double>(buf_size) /
        (static_cast<double>(t4.QuadPart - t3.QuadPart) /
            static_cast<double>(freq2.QuadPart))) / (1024.0 * 1024.0 * 1024.0);

    char result[256];
    _snprintf_s(result, sizeof(result), _TRUNCATE,
        "[BENCH] Scheduler latency: %.3f ms avg | Memory BW: %.2f GB/s",
        latency_ms, mem_bw_gbs);
    log_msg(result);

    if (latency_ms < 0.1)
        log_msg("[BENCH] Scheduler: EXCELLENT (optimizations active)");
    else if (latency_ms < 0.5)
        log_msg("[BENCH] Scheduler: GOOD");
    else
        log_msg("[BENCH] Scheduler: POOR (C-states may still be active or system under load)");
}

// ============================================================
// PERFORMANCE MONITOR
// ============================================================

double get_cpu_percent()
{
    // per thread: the tray sampler and the in-game load monitor each measure their own
    // interval (shared statics let them scramble each other's readings, and raced)
    static thread_local FILETIME prev_idle{}, prev_kernel{}, prev_user{};
    FILETIME idle{}, kernel{}, user{};
    if (!GetSystemTimes(&idle, &kernel, &user)) return 0.0;

    auto ft64 = [](FILETIME f) -> ULONGLONG {
        return (static_cast<ULONGLONG>(f.dwHighDateTime) << 32ULL) | static_cast<ULONGLONG>(f.dwLowDateTime);
        };

    ULONGLONG d_idle = ft64(idle) - ft64(prev_idle);
    ULONGLONG d_kernel = ft64(kernel) - ft64(prev_kernel);
    ULONGLONG d_user = ft64(user) - ft64(prev_user);
    prev_idle = idle; prev_kernel = kernel; prev_user = user;

    ULONGLONG total = d_kernel + d_user;
    if (total == 0) return 0.0;
    double u = 100.0 * (1.0 - static_cast<double>(d_idle) /
        static_cast<double>(total));
    return (u < 0.0) ? 0.0 : (u > 100.0) ? 100.0 : u;
}

double get_mem_percent()
{
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (!GlobalMemoryStatusEx(&mem)) return 0.0;
    return static_cast<double>(mem.dwMemoryLoad);
}

static void performance_monitor_loop(const TweakCtx& ctx)
{
    const DWORD game_pid = ctx.game_pid;
    log_msg("[PERF] Performance monitor started");
    bool lowered = false;
    get_cpu_percent(); // prime the delta
    HANDLE hPerfGame = OpenProcess(SYNCHRONIZE, FALSE, game_pid);
    // Wait 3s for game to settle before monitoring
    if (hPerfGame) WaitForSingleObject(hPerfGame, 3000);
    else std::this_thread::sleep_for(std::chrono::seconds(3));

    while (g_running.load()) {
        if (hPerfGame && WaitForSingleObject(hPerfGame, 0) == WAIT_OBJECT_0) break;
        if (!hPerfGame && !pid_exists(game_pid)) break;
        double cpu = get_cpu_percent();
        double mem = get_mem_percent();

        // Only log when state changes - no constant spam
        if ((cpu >= HIGH_CPU_THRESHOLD || mem >= HIGH_MEM_THRESHOLD) && !lowered && !g_paused.load()) {
            char buf[64];
            _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "[PERF] High load (CPU:%.1f%% RAM:%.1f%%) - lowering bg priority",
                cpu, mem);
            log_msg(buf);
            take_tweaks({ "perf_monitor" }, fw::Session, ctx);
            lowered = true;
        }
        else if ((cpu <= LOW_CPU_THRESHOLD && mem <= LOW_MEM_THRESHOLD) && lowered) {
            log_msg("[PERF] Load normalized, restoring bg priority");
            release_tweak("perf_monitor", fw::Session);
            lowered = false;
        }
        // Wait 3s using game handle - wakes instantly if game exits
        if (hPerfGame) WaitForSingleObject(hPerfGame, 3000);
        else std::this_thread::sleep_for(std::chrono::seconds(3));
    }
    if (hPerfGame) CloseHandle(hPerfGame);
    if (lowered) release_tweak("perf_monitor", fw::Session);
    log_msg("[PERF] Performance monitor stopped");
}

// ============================================================
// APPLYING AND PUTTING BACK
// ============================================================
// A session walks the tweak table (shared/tweak_defs.h). A row that says How::Store is a set of
// Windows settings: tweak_changes() (tweaks.cpp) lists them, and the store notes the originals,
// makes the changes and puts them back. The other rows are code in start_tweak below: they act on
// the game's own process, or run while the session does.

// Riot's Vanguard protects these: the game's I/O priority is left alone, to be safe
static bool vanguard_game(const std::string& exe)
{
    const std::string e = to_lower(exe);
    return e == "valorant.exe" || e == "valorant-win64-shipping.exe";
}

// Starts a tweak that isn't a set of Windows settings (How::Game, Action and Once rows).
static void start_tweak(const std::string& key, const TweakCtx& ctx)
{
    const DWORD pid = ctx.game_pid;
    // Runs fn after a delay, at idle priority, so the game loads first
    auto later = [](int seconds, auto fn) {
        std::thread([seconds, fn]() {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            fn();
            }).detach();
    };

    // ---- the game's own process: these end with it ----
    if (key == "priority_boost") std::thread([pid]() { boost_priority(pid); }).detach();
    else if (key == "io_priority") {
        if (vanguard_game(ctx.game_exe)) log_msg("[IO] Skipping I/O priority for Vanguard-protected game");
        else set_io_priority_high(pid);
    }
    else if (key == "power_throttle_disable") disable_power_throttling(pid);
    else if (key == "cpu_set_isolation") isolate_game_cpu_sets(pid);
    else if (key == "numa_affinity") apply_numa_affinity(pid);
    // ---- running while the session does (put_back_session and end_game_tweaks stop them) ----
    else if (key == "timer_resolution") enable_timer();
    else if (key == "wifi_scan_disable") pause_wifi_scanning();
    else if (key == "perf_monitor") std::thread([ctx]() { performance_monitor_loop(ctx); }).detach();   // ends with the game
    // ---- one-offs, nothing to undo ----
    else if (key == "standby_cleaner") later(5, [] { clean_standby_list(); });
    else if (key == "working_set_trim") later(8, [pid] { if (pid_exists(pid)) trim_all_working_sets(pid); });
}

// Applies every tweak this game's preset turns on. (close_apps comes before this, in optimizer_loop,
// so the apps it closes aren't changed first.)
static void apply_tweaks(const TweakCtx& ctx, const json& features, const json& game_cfg, const json& config, bool dry_run)
{
    auto on = [&](const char* key) { return feature_enabled(key, features, game_cfg); };
    std::vector<std::string> settings;   // the rows that go through the store: one take, one write to disk

    for (const fw::TweakDef& t : TWEAKS) {
        const std::string key = t.key;
        if (!on(t.key) || key == "close_apps") continue;
        if (t.how == fw::How::Launch || t.how == fw::How::Setting) continue;   // sync_launch_prefs; not a tweak
        if (key == "timer_resolution" && !game_cfg.value("timer", false)) continue;   // per game, off unless it asks
        if (key == "hybrid_pcores" && on("cpu_set_isolation")) {
            log_msg("[HYBRID] Skipped: CPU-set isolation already picks the game's cores");
            continue;
        }
        if (dry_run) {
            log_msg(std::string("[DRY-RUN] Would apply ") + t.name +
                    (t.how == fw::How::Store ? ": " + std::to_string(tweak_changes(key, ctx).size()) + " setting(s)" : std::string()));
            continue;
        }
        if (key == "ram_cleaner") {
            const RamCleanerSettings rs = resolve_ram_cleaner_settings(game_cfg, features, config);
            const DWORD pid = ctx.game_pid;
            std::thread([pid, rs]() { ram_cleaner_loop(pid, rs); }).detach();
            continue;
        }
        if (t.how != fw::How::Store) { start_tweak(key, ctx); continue; }

        if (key == "performance_plan") continue;   // on its own, below
        settings.push_back(key);
        if (key == "hybrid_pcores") prefer_pcores(ctx.game_pid);   // the game's side; the store has the background apps'
        if (key == "net_advanced") flush_dns_cache();              // nothing to put back
    }
    if (dry_run) return;

    // The game's main thread prefers the CPU's fastest core whenever one of the CPU tweaks below is
    // on (until 3.4 they shared one switch, "Advanced CPU tuning", which did this)
    if (on("cstate_disable") || on("force_boost") || on("cpu_set_isolation") || on("smt_optimize") || on("prefetch_disable"))
        set_ideal_processor(ctx.game_pid);

    // The plan first, in a take of its own: the CPU and PCIe values go into the plan that's active
    if (on("performance_plan")) take_tweaks({ "performance_plan" }, fw::Session, ctx);
    take_tweaks(settings, fw::Session, ctx);
}

// Hands a game's own process back: only matters when Optimizer quits while the game still runs.
// `tweaks`: the ones it got.
static void end_game_tweaks(DWORD pid, const std::string& exe, const std::vector<std::string>& tweaks)
{
    auto had = [&](const char* key) { return std::find(tweaks.begin(), tweaks.end(), key) != tweaks.end(); };
    if (had("numa_affinity")) restore_numa_affinity(pid);
    if (had("cpu_set_isolation")) restore_cpu_sets(pid);
    if (had("io_priority") && !vanguard_game(exe)) set_io_priority_normal(pid);
    if (had("power_throttle_disable")) restore_power_throttling(pid);
}

// Puts back everything a session changed outside the game's process. The end of a session, quitting,
// panic and crash recovery all use this one; each step does nothing when there's nothing to undo.
static void put_back_session()
{
    auto step = [](const char* what, void (*fn)()) {
        try { fn(); }
        catch (...) { log_msg(std::string("[WARN] [RESTORE] Putting back ") + what + " failed"); }
    };
    step("the timer resolution", [] { disable_timer(); });
    step("Wi-Fi scanning", [] { restore_wifi_scanning(); });
    step("the P-core preference", [] { restore_pcore_preference(); });
    step("settings", [] { release_tweaks(fw::Session); });   // newest first: the power values, then the plan they belong to
}

// ============================================================
// GLOBAL CLEANUP
// ============================================================

void global_cleanup(bool silent)
{
    if (!silent) log_msg("[CLEANUP] Running global cleanup...");
    put_back_session();
    try { restore_launch_prefs(); }   // app closing (or panic): the per-game launch settings go too
    catch (...) {}
    try { stop_frame_trace(); }
    catch (...) {}
}

// ============================================================
// SAFE EXIT
// ============================================================

std::atomic<bool> g_exit_started{ false };     // safe_exit runs once
static std::atomic<bool> g_exit_restored{ false };
static std::atomic<bool> g_optimizer_loop_done{ false };

// Blocks until the session is restored, so call it off the tray/UI thread.
void safe_exit(const std::string& reason)
{
    if (g_exit_started.exchange(true)) {   // already quitting (then Windows shuts down, say): wait for that one
        for (int i = 0; i < 600 && !g_exit_restored.load(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        return;
    }
    try { log_msg("[EXIT] " + reason); }
    catch (...) {}
    g_paused.store(false);
    g_running.store(false);
    if (!g_relaunch_pending.load()) {
        // Quitting mid-game ends the session exactly as if the game had closed:
        // optimizer_loop leaves its wait and runs the normal restore (including the game's
        // own process, which global_cleanup can't do), verification and history. Give it
        // time: a service can take a while to start again.
        const bool had_session = g_session_active.load();
        if (had_session) log_msg("[EXIT] Ending the current session and restoring your settings...");
        for (int i = 0; i < 600 && !g_optimizer_loop_done.load(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        g_console_muted.store(true);
        // Safety net: anything still marked applied (no-op when the loop restored it)
        global_cleanup(true);
        // Noted here and not only at the very end of run_worker: when Windows shuts down it ends
        // Optimizer before it gets there, and the next start took that for a crash or a freeze
        if (g_optimizer_loop_done.load()) write_run_state(true);
    }
    g_exit_restored.store(true);
    if (g_tray_hwnd) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostMessage(g_tray_hwnd, WM_CLOSE, 0, 0);
    }
}

void schedule_relaunch()
{
    g_relaunch_pending.store(true);
}

// ============================================================
// CRASH RECOVERY
// ============================================================

FreezeInfo g_freeze;

void recover_if_unclean_exit()
{
    try {
        json data = fs::exists(RUN_STATE_FILE) ? load_json_file(RUN_STATE_FILE) : json();
        if (!data.is_object() || data.value("clean_exit", true)) {
            // Even a clean exit can leave a setting that wouldn't go back just then: try again now
            if (originals_lines(fw::Session | fw::App).empty()) return;
            log_msg("[RECOVER] Some settings didn't go back last time. Trying again...");
            put_back_session();
            restore_launch_prefs();
            return;
        }
        log_msg("[RECOVER] Previous run ended uncleanly. Putting your settings back...");

        // Did the whole PC go down (it booted after that run started), during a game session
        // or soon after one? That's a freeze, power cut or reset, not Optimizer crashing.
        {
            const double booted = (double)time(nullptr) - (double)(GetTickCount64() / 1000);
            const double started = data.value("timestamp", 0.0), ended = data.value("session_end", 0.0);
            const bool during = data.value("session_active", false);
            if (started > 0 && booted > started && (during || (ended > 0 && booted - ended < 15 * 60))) {
                g_freeze.happened = true;
                g_freeze.during = during;
                g_freeze.game = data.value("session_game", std::string());
                const time_t at = (time_t)(during ? booted : ended);
                tm t{}; localtime_s(&t, &at);
                char b[32]; strftime(b, sizeof(b), "%Y-%m-%d %H:%M", &t);
                g_freeze.when = b;
                log_msg("[RECOVER] Windows went down " + std::string(during ? "during" : "right after") + " a game session" +
                        (g_freeze.game.empty() ? "" : " (" + g_freeze.game + ")"));
            }
        }

        // The crashed process's memory is gone, but the store's file has every original it noted.
        put_back_session();
        restore_launch_prefs();   // set again by the next sync
        if (data.value("session_active", false)) restore_wifi_scanning(true);   // the pause isn't in the store
        write_run_state(true);
        log_msg("[RECOVER] Recovery complete.");
    }
    catch (...) {}
}

// ============================================================
// LAST SESSION SUMMARY
// ============================================================
void show_last_session()
{
    std::lock_guard<std::mutex> lk(g_history_mutex);
    if (g_last_session.game.empty()) {
        // Try loading from history file
        if (!g_session_history.empty()) {
            auto& r = g_session_history.back();
            int h = r.duration_sec / 3600;
            int m = (r.duration_sec % 3600) / 60;
            int s = r.duration_sec % 60;
            char buf[128];
            _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "[SESSION] Last: %s | %02d:%02d:%02d",
                r.game.c_str(), h, m, s);
            log_msg(buf);
        }
        else {
            log_msg("[SESSION] No session history yet");
        }
        return;
    }
    auto& r = g_last_session;
    int h = r.duration_sec / 3600;
    int m = (r.duration_sec % 3600) / 60;
    int s = r.duration_sec % 60;
    char buf[128];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        "[SESSION] Game: %s | Duration: %02d:%02d:%02d | %s",
        r.game.c_str(), h, m, s, r.timestamp.c_str());
    log_msg(buf);
}

// ============================================================
// RESTORE VERIFICATION
// ============================================================
bool reg_read_dword(HKEY root, const wchar_t* path, const wchar_t* name, DWORD& out)
{
    HKEY k;
    if (RegOpenKeyExW(root, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    DWORD v = 0, sz = sizeof(v), type = 0;
    bool ok = (RegQueryValueExW(k, name, nullptr, &type,
        reinterpret_cast<BYTE*>(&v), &sz) == ERROR_SUCCESS && type == REG_DWORD);
    RegCloseKey(k);
    if (ok) out = v;
    return ok;
}

// The store crosses an original off only once the setting is back (it reads the value again), so
// whatever a session still holds after a restore did not go back. Game launch settings stay noted
// on purpose while Optimizer runs (they belong to the app, not the session).
static int verify_restore(size_t applied, size_t noted)
{
    const std::vector<std::string> left = originals_lines(fw::Session);   // still held by a session, or failed to go back
    for (const auto& k : left) log_msg("[WARN] [VERIFY] Not back yet: " + k);
    if (left.empty())
        log_msg("[VERIFY] Restore verified: " + std::to_string(applied) + " optimizations reverted, " +
                std::to_string(noted) + " saved original(s) put back and checked.");
    else
        log_msg("[WARN] [VERIFY] " + std::to_string(left.size()) +
                " setting(s) didn't go back yet; Optimizer tries again when it closes.");
    return (int)left.size();
}

// ============================================================
// PANIC REVERT  (global hotkey / command -> undo everything now)
// ============================================================
void panic_revert()
{
    log_msg("[PANIC] Reverting every tweak now.");
    g_paused.store(true);
    try { global_cleanup(false); } catch (...) {}
    show_toast("Optimizer", "Panic revert: all tweaks undone, optimizing paused.");
    log_msg("[PANIC] Done. Optimizing is paused -- type 'resume' (or use the tray) to re-enable.");
}

// ============================================================
// OPTIMIZER LOOP
// ============================================================

// hot_plug_monitor_loop: re-applies usb tweak on device change,
// lowers priority of bg apps that launch after game start.
static void hot_plug_monitor_loop(const TweakCtx& ctx, bool usb)   // usb: is usb_power_disable on
{
    const DWORD game_pid = ctx.game_pid;
    const std::vector<std::string>& background_apps = ctx.background_apps;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
    log_msg("[HOTPLUG] started");

    // track existing bg pids so we only catch new launches
    std::set<DWORD> known_bg_pids;
    if (!background_apps.empty()) {
        std::set<std::string> targets;
        for (auto& n : background_apps) targets.insert(to_lower(n));
        auto procs = enumerate_processes_light();
        for (auto& p : procs)
            if (targets.count(to_lower(p.name)))
                known_bg_pids.insert(p.pid);
    }

    // baseline usb device count
    int last_usb_count = 0;
    {
        HDEVINFO di = SetupDiGetClassDevsW(nullptr, L"USB", nullptr,
            DIGCF_ALLCLASSES | DIGCF_PRESENT);
        if (di != INVALID_HANDLE_VALUE) {
            SP_DEVINFO_DATA dd{}; dd.cbSize = sizeof(dd);
            for (DWORD i = 0; SetupDiEnumDeviceInfo(di, i, &dd); i++) last_usb_count++;
            SetupDiDestroyDeviceInfoList(di);
        }
    }

    while (pid_exists(game_pid) && g_running.load()) {
        // Sleep in 5s chunks so we respond to game exit quickly
        for (int i = 0; i < 12 && pid_exists(game_pid) && g_running.load(); i++)
            std::this_thread::sleep_for(std::chrono::seconds(5));

        if (!pid_exists(game_pid) || !g_running.load()) break;
        if (g_paused.load()) continue;   // paused or panic: change nothing new

        // usb
        if (usb) {
            int cur_usb_count = 0;
            HDEVINFO di = SetupDiGetClassDevsW(nullptr, L"USB", nullptr,
                DIGCF_ALLCLASSES | DIGCF_PRESENT);
            if (di != INVALID_HANDLE_VALUE) {
                SP_DEVINFO_DATA dd{}; dd.cbSize = sizeof(dd);
                for (DWORD i = 0; SetupDiEnumDeviceInfo(di, i, &dd); i++) cur_usb_count++;
                SetupDiDestroyDeviceInfoList(di);
            }
            if (cur_usb_count != last_usb_count) {
                log_msg("[HOTPLUG] usb change ("
                    + std::to_string(last_usb_count) + " -> "
                    + std::to_string(cur_usb_count)
                    + ")");
                take_tweaks({ "usb_power_disable" }, fw::Session);   // a new device: noted and changed too
                last_usb_count = cur_usb_count;
            }
        }

        // bg apps
        if (!background_apps.empty()) {
            std::set<std::string> targets;
            for (auto& n : background_apps) targets.insert(to_lower(n));
            auto procs = enumerate_processes_light();
            for (auto& p : procs) {
                if (!targets.count(to_lower(p.name))) continue;
                if (known_bg_pids.count(p.pid))        continue; // already seen
                // New instance of a background app launched while game is running. Through the store
                // (3.4): before, its priority was lowered and never put back, so it stayed at Below
                // normal after the session until the app restarted.
                known_bg_pids.insert(p.pid);
                fw::Change c = fw::Change::priority(p.pid, to_wide(p.name), BELOW_NORMAL_PRIORITY_CLASS);
                fw::Value cur;
                if (!fw::resolve(c) || !fw::read(c, cur) || cur == c.want) continue;
                if (originals().take("hotplug_background", fw::Session, { c }).done)
                    log_msg("[HOTPLUG] " + p.name + " (PID " + std::to_string(p.pid) + ") lowered");
            }
        }
    }
    log_msg("[HOTPLUG] done");
}

// One history line per game played, with the preset, the tweaks and the restore check.
static void record_session(const std::string& game, std::chrono::steady_clock::time_point start,
    std::chrono::steady_clock::time_point end, const std::string& mode,
    const std::vector<std::string>& tweaks, int verify_issues, double fps_avg = 0, double fps_low = 0)
{
    SessionRecord rec;
    rec.game = game;
    rec.duration_sec = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(end - start).count());
    rec.mode = mode;
    for (auto& t : tweaks)
        if (DEFAULT_PRESETS["balanced"]["features"].contains(t)) rec.tweaks.push_back(t);
    rec.verify_issues = verify_issues;
    rec.fps_avg = fps_avg;
    rec.fps_low = fps_low;
    std::time_t t = std::time(nullptr);
    char tbuf[64]{};
    ctime_s(tbuf, sizeof(tbuf), &t);
    rec.timestamp = std::string(tbuf);
    if (!rec.timestamp.empty() && rec.timestamp.back() == '\n') rec.timestamp.pop_back();
    save_session_record(rec);
    std::lock_guard<std::mutex> lk(g_history_mutex);
    g_session_history.push_back(rec);
    count_lifetime_locked(rec);
    save_lifetime_locked();
    ++g_sessions_recorded;
}

// Stores where a game's exe lives (the UI shows its icon from it).
static void remember_game_path(const std::string& game, const std::wstring& exe_path)
{
    if (exe_path.empty()) return;
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, game), path = to_narrow(exe_path);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return;
    if (g[key].value("path", "") == path) return;
    g[key]["path"] = path;
    save_json_file(GAMES_FILE, g);
}

void optimizer_loop()
{
    struct DoneFlag { ~DoneFlag() { g_optimizer_loop_done.store(true); } } done_flag;   // safe_exit waits on this
    ensure_files();

    std::map<std::string, json> games = load_proc_map(GAMES_FILE);
    auto close_apps = load_list(CLOSE_APPS_FILE);
    auto reopen_raw = load_list(REOPEN_APPS_FILE);
    auto groups = load_groups(PROCESS_GROUPS_FILE);

    std::set<std::string> reopen_apps;
    for (auto& x : reopen_raw) reopen_apps.insert(to_lower(x));

    refresh_runtime_config();
    auto config = get_runtime_config();

    bool        verbose_init = config.value("verbose_init", false);
    bool        dry_run = config.value("dry_run", false);
    std::string global_mode = config.value("mode", "balanced");
    json        config_features = config.value("features", DEFAULT_CONFIG["features"]);
    json        presets;
    {
        std::lock_guard<std::mutex> lk(g_config_lock);
        presets = g_presets_cache.is_null() ? load_presets() : g_presets_cache;
    }

    std::vector<std::string> background_apps;
    for (auto& x : config.value("background_apps", DEFAULT_CONFIG["background_apps"]))
        if (x.is_string()) background_apps.push_back(x.get<std::string>());

    if (verbose_init) {
        log_msg("[INIT] Loaded games.json entries: " + std::to_string(games.size()));
        log_msg("[INIT] Loaded close_apps entries: " + std::to_string(close_apps.size()));
        log_msg("[INIT] Loaded reopen_apps entries: " + std::to_string(reopen_apps.size()));
        log_msg("[INIT] Loaded groups: " + std::to_string(groups.size()));
    }

    std::string power_source = get_power_source();
    if (!is_clean()) log_msg("[INIT] Power source: " + power_source);
    std::string resolved_mode = resolve_mode(global_mode, presets);
    if (power_source == "battery" && resolved_mode == "aggressive") {
        log_msg("[INIT] On battery + aggressive -> using balanced");
        resolved_mode = "balanced";
    }

    // Signal optimizer_loop that startup display is ready
    // (handled in run_worker before threads start)
    if (!is_clean()) {
        log_msg("[INIT] Optimizer running");
        if (dry_run) log_msg("[DRY-RUN] Enabled: no changes will be applied");
        log_msg("[INIT] Mode: " + global_mode);
        log_msg("Type 'help' to see commands.");
    }

    // Start auto-discovery thread (can be disabled via config)
    set_discovery_enabled(feature_enabled("auto_discovery", config_features, json{}));
    std::thread([&presets]() {
        auto_discovery_loop(presets);
        }).detach();
    if (!g_discovery_enabled.load())
        if (!is_clean()) log_msg("[DETECTION] Auto game detection disabled. Type 'detection on' to enable");

    while (g_running.load()) {
        {
            std::lock_guard<std::mutex> lk(g_game_name_mutex);
            g_current_game_name.clear();
        }

        auto result = wait_for_game(games);
        if (!result.found || !g_running.load()) break;
#ifdef OPTIMIZER_DEV
        const bool dev_fake = result.pid == g_dev_fake_pid.load();   // a real session, but not in history
#else
        const bool dev_fake = false;
#endif

        {
            std::lock_guard<std::mutex> lk(g_game_name_mutex);
            g_current_game_name = result.game_name;
        }

        remember_game_path(result.game_name, result.exe_path);

        if (!stabilize_game_process(result.pid)) {
            std::lock_guard<std::mutex> lk(g_game_name_mutex);
            g_current_game_name.clear();
            continue;
        }

        config = get_runtime_config();
        dry_run = config.value("dry_run", false);
        global_mode = config.value("mode", resolved_mode);
        config_features = config.value("features", DEFAULT_CONFIG["features"]);
        {
            std::lock_guard<std::mutex> lk(g_config_lock);
            presets = g_presets_cache.is_null() ? load_presets() : g_presets_cache;
        }
        background_apps.clear();
        for (auto& x : config.value("background_apps", DEFAULT_CONFIG["background_apps"]))
            if (x.is_string()) background_apps.push_back(x.get<std::string>());

        // finding this game's best preset: this session plays the next candidate
        if (const std::string pick = tune_next_preset(result.game_name, presets); !pick.empty())
            result.game_cfg["mode"] = pick;

        auto ef_pair = get_effective_features(
            global_mode, config_features, result.game_cfg, presets);
        json effective_features = ef_pair.first;
        std::string game_mode = ef_pair.second;

        log_msg("[APPLY] Optimizing " + result.game_name +
            " with mode '" + game_mode + "'");
        begin_process_snapshot();   // one process list for the whole apply (ended below)
        TweakCtx ctx;   // what the tweaks need to know about this game
        ctx.game_pid = result.pid;
        ctx.game_exe = result.game_name;
        ctx.game_path = result.exe_path;
        ctx.background_apps = background_apps;
        if (ctx.game_path.empty())
            for (const ProcessInfo& p : enumerate_processes())
                if (p.pid == result.pid) ctx.game_path = p.exe_path;
        run_state_session(true, result.game_name);
        if (is_clean())
            print_game_start_banner(result.game_name, game_mode);

        auto preserved = compute_preserved_processes(result.game_cfg, groups);
        if (!preserved.empty()) {
            std::string ps;
            for (auto& p : preserved) ps += p + " ";
            log_msg("[PRESERVE] Not closing: " + ps);
        }

        if (dev_fake) log_msg("[DEV] Fake session: no apps get closed");
        else if (feature_enabled("close_apps", effective_features, result.game_cfg)) {
            std::vector<std::string> kill_list;
            for (auto& x : close_apps) {
                std::string xl = to_lower(x);
                if (!preserved.count(xl)) kill_list.push_back(xl);
            }
            if (!kill_list.empty()) {
                std::string ks;
                for (auto& k : kill_list) ks += k + " ";
                log_msg("[CLOSE] Will close: " + ks);
                if (dry_run) log_msg("[DRY-RUN] Would terminate close_apps processes");
                else kill_processes(kill_list, reopen_apps);
            }
            else {
                log_msg("[CLOSE] Nothing to close");
            }
        }
        else {
            log_msg("[CLOSE] close_apps feature disabled");
        }

        apply_tweaks(ctx, effective_features, result.game_cfg, config, dry_run);

        // Record session start time
        auto session_start = std::chrono::steady_clock::now();
        if (!dry_run && feature_enabled("fps_tracking", effective_features, result.game_cfg)) start_frame_trace(result.pid);

        // Snapshot which optimizations are active this session (status/report/verify)
        if (!dry_run) {
            std::vector<std::string> active;
            for (auto it = effective_features.begin(); it != effective_features.end(); ++it)
                if (feature_enabled(it.key(), effective_features, result.game_cfg))
                    active.push_back(it.key());
            {
                std::lock_guard<std::mutex> lk(g_session_mutex);
                g_active_features = std::move(active);
                g_session_start_tp = session_start;
                g_session_active.store(true);
            }
            show_toast("Optimizer", "Optimizing " + result.game_name);
        }

        // monitor for new usb devices and newly launched bg apps
        if (!dry_run) {
            const bool usb = feature_enabled("usb_power_disable", effective_features, result.game_cfg);
            std::thread([ctx, usb]() { hot_plug_monitor_loop(ctx, usb); }).detach();
        }

        end_process_snapshot();
        log_msg("[STATE] Waiting for game to close...");
        // Other listed games that start during the session join it: each gets the
        // per-process tweaks its own preset allows (priority, I/O priority, power
        // throttling off; they end with the process). The system-wide tweaks stay
        // until the last game closes, then everything is restored once.
        struct Companion {
            std::string name; DWORD pid; std::chrono::steady_clock::time_point start;
            std::string mode; std::vector<std::string> tweaks;
        };
        std::vector<Companion> companions;
        bool primary_alive = true;
        auto primary_end = session_start;
        auto last_scan = std::chrono::steady_clock::now();
        auto sync_names = [&]() {
            std::lock_guard<std::mutex> lk(g_game_name_mutex);
            g_companion_games.clear();
            for (auto& c : companions) g_companion_games.push_back(c.name);
            if (!primary_alive && !companions.empty()) g_current_game_name = companions.front().name;
        };
        while (g_running.load()) {
            const auto now = std::chrono::steady_clock::now();
            if (primary_alive && !pid_exists(result.pid)) {
                primary_alive = false;
                primary_end = now;
                if (!companions.empty()) {
                    log_msg("[SESSION] " + result.game_name + " closed; still optimizing " + companions.front().name +
                        (companions.size() > 1 ? " and " + std::to_string(companions.size() - 1) + " more" : ""));
                    sync_names();
                }
            }
            for (size_t i = 0; i < companions.size();) {
                if (pid_exists(companions[i].pid)) { ++i; continue; }
                log_msg("[SESSION] " + companions[i].name + " closed" +
                    (primary_alive || companions.size() > 1 ? " (session continues)" : ""));
                record_session(companions[i].name, companions[i].start, now, companions[i].mode, companions[i].tweaks, -1);
                companions.erase(companions.begin() + i);
                sync_names();
            }
            if (!primary_alive && companions.empty()) break;

            if (!dry_run && !g_paused.load() && now - last_scan > std::chrono::seconds(3)) {
                last_scan = now;
                for (auto& pr : enumerate_processes_light()) {
                    const std::string nl = to_lower(pr.name);
                    auto git = games.find(nl);
                    if (git == games.end() || !git->second.value("enabled", true) || pr.pid == result.pid) continue;
                    bool tracked = false;
                    for (auto& c : companions) tracked |= c.pid == pr.pid;
                    if (tracked) continue;
                    Companion c{ pr.name, pr.pid, now, "", {} };
                    auto cef = get_effective_features(global_mode, config_features, git->second, presets);
                    c.mode = cef.second;
                    log_msg("[APPLY] " + pr.name + " started during the session; optimizing it too (" + c.mode + ")");
                    TweakCtx cctx;
                    cctx.game_pid = pr.pid;
                    cctx.game_exe = pr.name;
                    for (const char* key : { "priority_boost", "io_priority", "power_throttle_disable" }) {
                        if (!feature_enabled(key, cef.first, git->second)) continue;
                        if (vanguard_game(nl) && std::string(key) == "io_priority") continue;
                        start_tweak(key, cctx);
                        c.tweaks.push_back(key);
                    }
                    companions.push_back(c);
                    sync_names();
                    show_toast("Optimizer", "Also optimizing " + pr.name);
                }
            }
            tray_tip_refresh();
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        if (primary_alive) primary_end = std::chrono::steady_clock::now();   // quitting mid-game
        const FpsResult session_fps = stop_frame_trace();
        if (session_fps.avg > 0) {
            char fb[96];
            _snprintf_s(fb, sizeof(fb), _TRUNCATE, "[FPS] %s: %.0f fps average, %.0f fps 1%% low", result.game_name.c_str(), session_fps.avg, session_fps.low);
            log_msg(fb);
        }
        // Quitting while other games still run: hand their processes back, then log them.
        for (auto& c : companions) {
            end_game_tweaks(c.pid, c.name, c.tweaks);
            record_session(c.name, c.start, std::chrono::steady_clock::now(), c.mode, c.tweaks, -1);
        }
        companions.clear();
        sync_names();

        auto elapsed_sec = std::chrono::duration_cast<std::chrono::seconds>(primary_end - session_start).count();
        if (is_clean())
            print_game_end_banner(result.game_name, (int)elapsed_sec);
        {
            size_t napplied;
            { std::lock_guard<std::mutex> lk(g_session_mutex); napplied = g_active_features.size(); }
            char rc[192];
            _snprintf_s(rc, sizeof(rc), _TRUNCATE,
                "[SESSION] %s ran %lldm %llds with %zu optimizations applied, now reverting.",
                result.game_name.c_str(),
                (long long)(elapsed_sec / 60), (long long)(elapsed_sec % 60), napplied);
            log_msg(rc);
        }
        log_msg("[RESTORE] Game closed, restoring...");

        int verify_issues = -1;
        std::vector<std::string> history_tweaks;
        if (dry_run) {
            log_msg("[DRY-RUN] Nothing was changed, so nothing to put back");
        }
        else {
            std::vector<std::string> applied_copy;
            { std::lock_guard<std::mutex> lk(g_session_mutex); applied_copy = g_active_features; }
            const size_t noted = originals_lines(fw::Session).size();
            // On a thread of its own, at lower priority (the next game may be starting already), and
            // waited for, so that game's apply can't overlap it
            std::thread restore_thread([&]() {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                end_game_tweaks(result.pid, result.game_name, applied_copy);
                put_back_session();
                log_msg("[RESTORE] All settings restored");
                });
            restore_thread.join();
            verify_issues = verify_restore(applied_copy.size(), noted);
            history_tweaks = applied_copy;
            if (!g_exit_started.load())   // quitting: the tray icon is about to go, taking the toast with it
                show_toast("Optimizer", "Restored " + result.game_name + " - tweaks reverted");
        }

        // Save session history (the first game's own play time, not the whole session)
        if (dev_fake) {
#ifdef OPTIMIZER_DEV
            g_dev_fake_pid.store(0);
#endif
            log_msg("[DEV] Fake session over: not added to History");
        }
        else {
            record_session(result.game_name, session_start, primary_end, game_mode, history_tweaks, verify_issues, session_fps.avg, session_fps.low);
            if (!dry_run) tune_record(result.game_name, game_mode, elapsed_sec, session_fps.avg, session_fps.low);
        }

        std::vector<std::wstring> reopen_copy;
        {
            std::lock_guard<std::mutex> lk(g_reopen_mutex);
            reopen_copy = g_closed_reopen_paths;
            g_closed_reopen_paths.clear();
        }
        if (!reopen_copy.empty()) {
            if (dry_run) log_msg("[DRY-RUN] Would reopen closed apps");
            else restart_paths(reopen_copy);
        }

        {
            std::lock_guard<std::mutex> lk(g_game_name_mutex);
            g_current_game_name.clear();
            g_companion_games.clear();
        }
        {
            std::lock_guard<std::mutex> lk(g_session_mutex);
            g_active_features.clear();
            g_session_active.store(false);
            run_state_session(false, result.game_name);
        }
        log_msg("[STATE] Ready for next game");
    }

    log_msg("[EXIT] Optimizer loop stopped");
}
