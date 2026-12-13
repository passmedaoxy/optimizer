#pragma once
#include "../framework/fw.h"   // reversible changes and the store of originals
// engine.h: what the engine's modules (engine/*.cpp) share. Types and constants used by more
// than one file, then each module's functions and globals that other files use. Anything
// only one file uses stays `static` in that file, so it isn't listed here.
//
// Adding something another file needs: declare it in that module's section below (no
// `static` on its definition). Default arguments go here, not on the definition.

// ============================================================
// SHARED TYPES AND CONSTANTS
// ============================================================
// SetProcessInformation (kernel32, Win8+)
typedef BOOL(WINAPI* PSetProcessInformation_t)(
    HANDLE, PROCESS_INFORMATION_CLASS, LPVOID, DWORD);

// CPU Set APIs (kernel32, Win10+)
typedef BOOL(WINAPI* PGetSystemCpuSetInformation_t)(
    PSYSTEM_CPU_SET_INFORMATION, ULONG, PULONG, HANDLE, ULONG);

typedef BOOL(WINAPI* PSetProcessDefaultCpuSets_t)(
    HANDLE, const ULONG*, ULONG);

struct ProcessInfo {
    DWORD        pid = 0;
    std::string  name;
    std::wstring exe_path;
};

// Auto-discovery
struct DiscoveryItem {
    DWORD        pid;
    std::string  name;
    std::wstring exe_path;
};

// NtDll timer
typedef LONG(NTAPI* PNtSetTimerResolution)(ULONG, BOOLEAN, PULONG);

// Recent output lines for the UI: every log_msg, plus anything printed to std::cout.
struct RingLine { uint64_t seq; std::string time; std::string text; };

struct GpuVendors { bool nvidia = false, amd = false; int count = 0; };

std::string timestamp();
struct SessionRecord {
    std::string timestamp;
    std::string game;
    int duration_sec = 0;
    std::string mode;                  // preset key the session ran with ("" in pre-3.0 lines)
    std::vector<std::string> tweaks;   // feature keys that were applied
    int verify_issues = -1;            // settings the post-restore check flagged, -1 = not checked
    double fps_avg = 0, fps_low = 0;   // measured frame rate (0 = not measured)
};

// ---- lifetime totals ----
// session_history.txt is trimmed to the last 50 sessions, so anything counted over all
// time (milestones, "time optimized") comes from stats.json, which only ever grows.
struct LifetimeStats {
    int sessions = 0;
    double seconds = 0;
    std::string first;                                    // timestamp of the first session
    std::map<std::string, std::pair<int, double>> games;  // exe -> sessions, seconds
};

struct FpsResult { double avg = 0, low = 0; uint64_t frames = 0; };

extern const int     RAM_CLEAN_DEFAULT_INTERVAL_SEC;
struct RamCleanerSettings {
    bool enabled = false;
    int  interval_sec = RAM_CLEAN_DEFAULT_INTERVAL_SEC;
    bool empty_working_sets = true;
    bool flush_file_cache = true;
};

// - Launcher enum ---------------------------------------------
enum class Launcher { Unknown, Steam, Epic, EA, Ubisoft, Battlenet, GOG };

// -Handle discovery response (called from console thread) ----
// Multi-step wizard: Add? -> Mode -> Group -> Preserve -> RAM cleaner -> Interval

enum class DiscoveryStep {
    AskAdd, AskMode, AskGroup, AskPreserve, AskRamCleaner, AskRamInterval, Done
};

struct DiscoveryWizardState {
    DiscoveryItem        item;
    DiscoveryStep        step = DiscoveryStep::AskAdd;
    std::string          mode = "balanced";
    std::string          group = "steam";
    std::vector<std::string> preserve_procs;
    bool                 ram_cleaner = false;
    int                  ram_interval = 60;
};

struct GameDetectResult {
    std::string  game_name;
    DWORD        pid = 0;
    json         game_cfg;
    bool         found = false;
    std::wstring exe_path;
};

// Reads what each launcher says it installed (Steam manifests, Epic manifests, GOG's
// registry keys, the Xbox app's XboxGames folders, and Windows' uninstall list for
// Riot, Blizzard, EA, Ubisoft and Rockstar), then picks the exe each game really runs
// as. Nothing is added until the user ticks it in the window.
struct FoundGame { std::string name, exe, launcher; std::wstring path; };

// ---- release notes (GitHub releases, cached on disk) ----
// Everything here is text downloaded from the internet: it is only ever displayed,
// never executed, and is trimmed to sane lengths before it reaches the UI.
struct ReleaseNote {
    std::string version;                // "3.1.0"
    std::string date;                   // "2026-09-22"
    std::vector<std::pair<std::string, bool>> lines;   // text, is_heading (section title vs bullet)
};

// GitHub's releases JSON (or one release object) -> release notes
// Every web request goes through here: the update check and download, release notes
// and feedback. Before 3.1 they ran hidden PowerShell commands, which is exactly what
// antivirus heuristics look for. Redirects are followed (GitHub's release downloads
// hop to a CDN), the system proxy is used, and a download can stream to a file.
struct HttpResult {
    int status = 0;          // 0: never got an answer
    std::string body;        // empty when saved to a file
    bool ok() const { return status >= 200 && status < 300; }
};

struct NetSetting { std::wstring subkey, keyword, value; bool present; };

// ---- RAM speed (SMBIOS type 17) ----
// XMP / EXPO off is common and costs real FPS. SMBIOS gives each stick's configured
// speed; its rated speed is only there when the BIOS reports it, so the part number
// is read too (most kits spell their speed in it: CMK32GX4M2E3200C16, F4-3600C16...).
struct RamInfo { int configured = 0, rated = 0, ddr = 0; bool laptop = false; };

// A bool or string-list parameter of a WMI method (wmi_call in core.cpp)
struct WmiArg {
    std::wstring name;
    bool is_list = false;
    bool flag = false;
    std::vector<std::wstring> list;
    WmiArg(const wchar_t* n, bool b) : name(n), flag(b) {}
    WmiArg(const wchar_t* n, std::vector<std::wstring> l) : name(n), is_list(true), list(std::move(l)) {}
};
inline const wchar_t* MMAGENT_NS = L"ROOT\\Microsoft\\Windows\\PS_MMAgent";
inline const wchar_t* DEFENDER_NS = L"ROOT\\Microsoft\\Windows\\Defender";

// ---- core.cpp: Paths, global state, constants, string, json and registry helpers, run state, admin check, WMI.
extern PSetProcessInformation_t g_SetProcessInformation_fn;
extern PGetSystemCpuSetInformation_t  g_GetSystemCpuSetInformation_fn;
extern PSetProcessDefaultCpuSets_t    g_SetProcessDefaultCpuSets_fn;
void init_win10_apis();
std::string to_lower(std::string s);
std::string trim(const std::string& s);
std::vector<std::string> str_split(const std::string& s, char delim);
std::wstring to_wide(const std::string& s);
std::string to_narrow(const std::wstring& w);
bool save_json_file(const fs::path& path, const json& data);
extern const std::string VERSION;
extern const std::string FEEDBACK_WEBHOOK_URL;
extern const double  UI_DELAY_MS;
extern const int     WORKER_EXIT_RELOAD;
extern const double  HIGH_CPU_THRESHOLD;
extern const double  HIGH_MEM_THRESHOLD;
extern const double  LOW_CPU_THRESHOLD;
extern const double  LOW_MEM_THRESHOLD;
extern fs::path APPDATA_DIR;
extern fs::path GAMES_FILE;
extern fs::path CLOSE_APPS_FILE;
extern fs::path REOPEN_APPS_FILE;
extern fs::path PROCESS_GROUPS_FILE;
extern fs::path CONFIG_FILE;
extern fs::path PRESETS_FILE;
extern fs::path LOG_PATH;
extern fs::path RUN_STATE_FILE;
extern fs::path NOTES_FILE;
extern fs::path FIXES_FILE;
extern fs::path SAFE_DIR;         // %ProgramData%\Optimizer-<publisher>\<SID>: only administrators can change what's in it (prepare_safe_dir)
extern fs::path ORIGINALS_FILE;
extern fs::path HISTORY_FILE;
extern fs::path NEVER_ASK_FILE;
extern fs::path PROFILES_DIR;
extern fs::path THEMES_FILE;
extern fs::path STATS_FILE;
void init_paths();
std::string prepare_safe_dir();   // at startup, before anything in SAFE_DIR is read: what's wrong with it, or ""
extern std::atomic<bool> g_paused;
extern std::atomic<bool> g_running;
extern std::atomic<bool> g_relaunch_pending;
extern std::atomic<int>  g_exit_code;
extern std::atomic<bool> g_console_muted;
extern std::atomic<int>  g_view_mode;
extern const int         VIEW_CLEAN;
extern const int         VIEW_DEBUG;
bool is_clean();
extern std::string g_current_game_name;
extern std::vector<std::string> g_companion_games;
extern std::mutex  g_game_name_mutex;
extern std::mutex               g_session_mutex;
extern std::vector<std::string> g_active_features;
extern std::chrono::steady_clock::time_point g_session_start_tp;
extern std::atomic<bool>        g_session_active;
extern std::atomic<double>      g_last_cpu;
extern std::atomic<double>      g_last_mem;
extern HWND            g_tray_hwnd;
extern NOTIFYICONDATAW g_nid;
extern const UINT      TRAY_ICON_MSG;
extern const int       HOTKEY_PANIC;
extern const UINT      WM_PANIC_ENABLE;
extern const UINT      WM_PANIC_DISABLE;
extern const UINT      WM_SHOW_UI;
extern std::vector<std::wstring> g_closed_reopen_paths;
extern std::mutex g_reopen_mutex;
extern std::ofstream g_log_file;
extern std::mutex    g_log_mutex;
extern json       g_runtime_config;
extern json       g_presets_cache;
extern std::atomic<unsigned> g_presets_version;   // bumped whenever g_presets_cache is reloaded
extern std::mutex g_config_lock;
extern HWND g_console_hwnd;
extern std::vector<DiscoveryItem> g_pending_discovery;
extern std::mutex                 g_console_mutex;
extern std::atomic<bool>          g_discovery_enabled;   // read it freely; change it only with set_discovery_enabled
extern PNtSetTimerResolution g_NtSetTimerResolution;
extern ULONG g_timer_current_res;
void write_run_state(bool clean_exit);
void run_state_session(bool active, const std::string& game);
json load_json_file(const fs::path& path, const json& fallback = json{});
json reg_snapshot(HKEY root, const std::wstring& key, const std::wstring& name);
bool reg_restore_snapshot(HKEY root, const std::wstring& key, const std::wstring& name, const json& snap);
bool reg_path_parse(const std::string& id, HKEY& root, std::wstring& key, std::wstring& name);
fw::Value snapshot_value(const json& s);   // a reg_snapshot as a framework value
bool is_admin();

bool wmi_call(const wchar_t* ns, const wchar_t* cls, const wchar_t* method, const std::vector<WmiArg>& args);
bool mm_compression_enabled(bool& on);
bool defender_status(bool& active, std::vector<std::wstring>& exclusions);
// ---- config.cpp: Default config and presets, loading and repairing the files, presets, feature gating and hardware blocks.
bool feature_enabled(const std::string& name, const json& effective, const json& game_cfg);
json get_runtime_config();
void refresh_runtime_config();
json make_default_config();
json make_default_presets();
extern json DEFAULT_CONFIG;
extern json DEFAULT_PRESETS;
void validate_and_repair_files(const std::map<fs::path, json>& defaults_map);
void ensure_files();
std::string games_key(const json& g, const std::string& exe);
void normalize_game_keys();
std::map<std::string, json> load_proc_map(const fs::path& path);
std::vector<std::string> load_list(const fs::path& path);
std::map<std::string, std::vector<std::string>> load_groups(const fs::path& path);
std::string resolve_mode(const std::string& mode, const json& presets);
std::pair<json, std::string> get_effective_features(
    const std::string& global_mode,
    const json& config_features,
    const json& game_cfg,
    const json& presets);
std::string hardware_block_reason(const std::string& name);
#ifdef OPTIMIZER_DEV
struct DevHw { int cores = 0; bool no_gpu = false; int build = 0; };   // 0 / false = the real thing
extern DevHw g_dev_hw;   // Dev build: `dev hw ...` pretends this PC is weaker
#endif
bool is_builtin_preset(const std::string& key);
// The Recommended preset: Balanced adjusted for this PC's hardware, with a reason per change
struct RecommendedInfo { json features; std::string summary; std::vector<std::string> reasons; };
json recommended_features();
const RecommendedInfo& recommended_info();
std::vector<std::string> preset_feature_keys();
json preset_features_full(const json& presets, const std::string& key);
std::string preset_display_name(const json& presets, const std::string& key);
std::string make_preset_key(const std::string& name, const json& presets);
void migrate_config_features_to_preset();
bool upgrade_tweak_flags(json& flags);   // 3.4: an older version's tweak flags, same behavior (no cpu_advanced, performance_plan added)
void migrate_tweak_flags();              // once at startup: user presets and games.json
void whitelist_cmd(const std::vector<std::string>& args);

// ---- output.cpp: Logging, the Output page's line ring and input queue, console colors, toasts.
void log_msg(const std::string& msg);
extern HANDLE g_con_handle;
void print_dashboard(const std::string& mode,
    int game_count,
    bool detection_on,
    bool dry_run);
void print_game_start_banner(const std::string& game,
    const std::string& mode);
void print_game_end_banner(const std::string& game, int duration_secs);
void prompt_view_mode();
bool console_visible();
extern std::mutex           g_ring_mutex;
extern std::deque<RingLine> g_ring;
void ring_push(const std::string& text);
void install_output_tee();
void input_push(const std::string& line);
bool input_getline(std::string& out);
void close_log();
void hide_console();
void apply_console_color(const std::string& theme_name);
void save_theme(const std::string&);
void list_themes();
void tail_log(int n_lines = 30);
void show_toast(const std::string& title, const std::string& body);
void init_log();

// ---- power.cpp: The power settings tweaks change, which performance plan to use, power source, loading the presets.
json load_presets();
extern const GUID PWR_SUB_PROCESSOR;
extern const GUID PWR_CPMINCORES;
extern const GUID PWR_PROCTHROTTLEMIN;
extern const GUID PWR_IDLEDISABLE;
extern const GUID PWR_PERFBOOSTMODE;
extern const GUID PWR_PERFBOOSTPOL;
extern const GUID PWR_PERFEPP;
extern const GUID PWR_IDLEDEMOTE;
extern const GUID PWR_IDLEPROMOTE;
extern const GUID PWR_SUB_PCIEXPRESS;
extern const GUID PWR_SCHEME_ULTIMATE;
extern const GUID PWR_SCHEME_HIGH;
bool power_plan_exists(const GUID& plan);
GUID performance_plan_target();   // Ultimate if installed, else High performance (also hidden), else GUID{}
extern const GUID PWR_ASPM;
std::string get_power_source();
extern bool g_restart_pending;

// ---- cpu.cpp: The tweaks that act on the game's own process, the timer resolution.
void init_ntdll();
void boost_priority(DWORD pid);
void set_io_priority_high(DWORD pid);
void set_io_priority_normal(DWORD pid);
void apply_numa_affinity(DWORD pid);
void restore_numa_affinity(DWORD pid);
extern std::vector<ULONG> g_isolated_cpu_sets;
void isolate_game_cpu_sets(DWORD pid);
void restore_cpu_sets(DWORD pid);
void prefer_pcores(DWORD game_pid);
void restore_pcore_preference();
void set_ideal_processor(DWORD pid);
void disable_power_throttling(DWORD pid);
void restore_power_throttling(DWORD pid);
void enable_timer();
void disable_timer();
int  ccd_count();           // CCDs (separate L3 caches), see CCD PINNING
bool cpu_is_hybrid();       // P-cores + E-cores, see P-CORE PREFERENCE
const std::vector<ULONG>& hybrid_e_cores();   // the E-cores' CPU set IDs (empty: not hybrid)
uint64_t background_affinity_mask();          // the last one or two logical processors

// ---- memory.cpp: Memory tweaks: standby list, working sets, RAM cleaner, memory compression, pagefile, memory priority.
void init_standby_api();
void clean_standby_list();
void trim_all_working_sets(DWORD game_pid);
std::vector<std::pair<DWORD, std::string>> background_memory_targets(DWORD game_pid);   // pid, exe: lowerable now
void register_mmagent_kind();   // memory compression, through WMI
RamCleanerSettings resolve_ram_cleaner_settings(
    const json& game_cfg,
    const json& effective_features,
    const json& global_config);
double run_ram_clean(const RamCleanerSettings& settings, DWORD game_pid = 0);
void ram_cleaner_loop(DWORD game_pid, RamCleanerSettings settings);

// ---- network.cpp: Network tweaks: Nagle, NIC power saving, TCP auto-tuning / ECN / RSS, QoS and DSCP, Wi-Fi scan pause.
inline const wchar_t* DSCP_POLICY_KEY = L"SOFTWARE\\Policies\\Microsoft\\Windows\\QoS";
inline const wchar_t* DSCP_POLICY_PREFIX = L"OptimizerGameBoost_";   // + the game's exe: a policy of ours
void tcp_speed_settings(std::string& autotuning, std::string& rss);
bool set_tcp_speed_settings(const std::string& autotuning, const std::string& rss);
int  wifi_adapter_count();  // see WI-FI BACKGROUND SCANNING
std::vector<std::wstring> nagle_interface_keys();
std::vector<std::wstring> nic_adapter_keys();
std::vector<fw::Change> net_advanced_changes(const std::string& game_exe);   // ECN, RSS, QoS reserve, the game's DSCP policy
void register_netsh_kind();   // netsh's global TCP settings
void flush_dns_cache();
void pause_wifi_scanning();
void restore_wifi_scanning(bool force = false);

// ---- gpu.cpp: GPU tweaks: process priority, power, DWM priority, game launch settings (DirectX preferences...
// Per exe path, read by Windows when the game starts
inline const wchar_t* DXPREF_KEY = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
inline const wchar_t* LAYERS_KEY = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers";
void sync_launch_prefs(bool force = false);   // GAME LAUNCH SETTINGS
void restore_launch_prefs();
void register_radeon_kind();   // Radeon Anti-Lag, per card
void register_nvidia_kind();   // NVIDIA low latency, per game profile
void nvdrs_close();            // save and close the NVIDIA driver session a sync opened
#ifdef OPTIMIZER_DEV
int dev_launch_test();         // `dev fwtest launch`: problems found
int dev_nvidia_test();         // `dev fwtest nvidia`
#endif
struct RadeonGpu { int id = -1; bool antilag = false; bool chill = false; };
bool radeon_gpus(std::vector<RadeonGpu>& out);   // GPUs with Radeon Anti-Lag; false: the driver can't be reached
bool radeon_set_antilag(int id, bool on);
const GpuVendors& gpu_vendors();   // see GAME LAUNCH SETTINGS
DWORD windows_build();
bool system_dll(const wchar_t* name);
extern const std::vector<std::string> GPU_PROCESS_NAMES;
int hags_state();
void set_mpo(bool disable);
void mpo_status();
void clear_shader_caches();
extern std::atomic<double>    g_last_gpu;
extern std::atomic<ULONGLONG> g_gpu_wanted_until;
void live_stats_loop();
void live_stats_poke();
void set_discovery_enabled(bool on);   // the window is asking for CPU / RAM / GPU load

// ---- system.cpp: The services a session pauses, and Defender's folder exclusions.
extern const std::vector<std::wstring> SUSPENDABLE_SERVICES;
bool is_service_running(const std::wstring& name);
void register_defender_kind();   // a folder in Defender's exclusions

// ---- fps.cpp: FPS measurement: ETW frame tracing, average and 1% low.
void stop_frame_trace_session();
FpsResult stop_frame_trace();
void start_frame_trace(DWORD pid);
double live_fps();

// ---- processes.cpp: Process listing and control: enumerate, close and reopen apps, preserved processes.
std::vector<ProcessInfo> enumerate_processes();
bool pid_exists(DWORD pid);
std::vector<ProcessInfo> enumerate_processes_light();
bool find_process_named(const std::vector<std::wstring>& names, DWORD& pid, std::wstring& exe);
void kill_processes(
    const std::vector<std::string>& names,
    const std::set<std::string>& store_paths_for = {});
void restart_paths(const std::vector<std::wstring>& paths);
bool open_as_user(const std::wstring& what);   // a program, file, folder or link, opened by Explorer: without our administrator rights
void begin_process_snapshot();
void end_process_snapshot();
std::set<std::string> compute_preserved_processes(
    const json& game_cfg,
    const std::map<std::string, std::vector<std::string>>& groups);

// ---- games.cpp: Games: which launcher a game belongs to, game detection, the quick per-game mode switch, addgame.
std::wstring reg_read_wstr(HKEY root, const std::wstring& path,
    const std::wstring& name);
Launcher detect_launcher(const std::wstring& exe_path);
GameDetectResult wait_for_game(
    std::map<std::string, json>& games);
#ifdef OPTIMIZER_DEV
extern std::atomic<DWORD> g_dev_fake_pid;   // Dev build: `dev fakegame`'s stand-in process
#endif
bool stabilize_game_process(DWORD pid, int window_seconds = 3);
void set_game_mode(const std::string& game, const std::string& mode);
void addgame();

// ---- discovery.cpp: Auto-discovery: spotting unknown games by CPU / GPU / fullscreen use, and the "add this game?" wizard.
void save_never_ask(const std::set<std::string>& list);
extern std::set<std::string> g_never_ask;
extern std::set<std::string> g_discovery_declined;
void auto_discovery_loop(const json& /*presets*/);
extern DiscoveryWizardState g_wizard_state;
extern bool                 g_wizard_active;
void discovery_wizard_prompt(DiscoveryStep step, const std::string& name);
void discovery_wizard_finish(DiscoveryWizardState& ws);
void handle_discovery_response(const std::string& response);
void wizard();

// ---- import.cpp: Finding where games live (games.json "path", for icons) and Import games (Steam, Epic, GOG, Xbox, others).
void resolve_game_paths(bool force = false);
std::vector<FoundGame> scan_installed_games();
extern std::mutex             g_found_mutex;
extern std::vector<FoundGame> g_found_games;
extern std::atomic<int>       g_found_state;

// ---- tuner.cpp: The preset auto-tuner ("Find my best preset"): plays sessions on each candidate preset and keeps the best.
std::string tune_next_preset(const std::string& game, const json& presets);
void tune_record(const std::string& game, const std::string& preset, long long secs, double avg, double low);

// ---- session.cpp: Sessions: the optimizer loop (apply and restore), history and lifetime stats, restore verification...
extern std::vector<SessionRecord> g_session_history;
extern std::mutex g_history_mutex;
extern SessionRecord g_last_session;
void load_session_history();
extern LifetimeStats g_lifetime;
extern std::atomic<int> g_sessions_recorded;
void load_lifetime_stats();
void show_history(int count = 10);
void run_benchmark();
double get_cpu_percent();
double get_mem_percent();
void global_cleanup(bool silent = false);
extern std::atomic<bool> g_exit_started;
void safe_exit(const std::string& reason = "Exit requested");
void schedule_relaunch();
void recover_if_unclean_exit();
// Set at startup when Windows went down (froze, lost power, was reset) during a game
// session or within 15 minutes after one: the notice card offers a report (bridge::last_freeze).
struct FreezeInfo { bool happened = false; bool during = false; std::string game, when; };
extern FreezeInfo g_freeze;
void show_last_session();
bool reg_read_dword(HKEY root, const wchar_t* path, const wchar_t* name, DWORD& out);
void panic_revert();
void optimizer_loop();

// ---- profiles.cpp: Startup shortcut, backup / restore / reset, profiles (export / import), uninstall.
bool is_startup_enabled();
bool enable_startup();
bool disable_startup();
void toggle_startup();
fs::path backup_dir_path();
bool export_config(const std::string& name);
bool import_config(const std::string& name);
void list_exports();
void copy_profile(const std::string& src, const std::string& dst);
void uninstall_app(bool del_exe, bool del_config);

// ---- web.cpp: Web: WinHTTP, update check and updater, release notes, feedback, crash reports.
std::string display_version(const std::string& v);
std::wstring tar_exe();                                              // HTTPS section
int run_hidden(std::wstring cmdline, DWORD timeout_ms = 120000);
int run_system_tool(const std::wstring& cmdline);
void bump_ui_epoch();
std::string run_system_tool_output(const std::wstring& cmdline);
extern std::vector<ReleaseNote> g_changelog;
extern std::mutex               g_changelog_mutex;
extern std::atomic<int>         g_changelog_state;
HttpResult http_request(const wchar_t* method, const std::wstring& url, const std::vector<std::wstring>& headers = {},
                               const std::string& body = std::string(), const fs::path& save_to = fs::path(), DWORD timeout_ms = 15000);
int compare_versions(const std::string& a, const std::string& b);
void fetch_changelog(bool force);
extern std::atomic<int> g_update_state;
#ifdef OPTIMIZER_DEV
void set_fake_update(bool on);   // Dev build only
#endif
extern std::string      g_update_latest;
extern std::mutex       g_update_mutex;
void check_latest_version();
void check_for_updates();
bool backup_configs();
bool restore_latest_backup();
void reset_configs();
int offline_level();   // 0 off, 1 basic, 2 strict
bool offline_mode();
bool feedback_configured();
struct NewsItem { std::string id, title, body, date; bool discord = false; };
void news_loop();                    // its own thread: reads announcements.json now and then
void news_poke();                    // the window opened: read again if it's been 10+ minutes
std::vector<NewsItem> news_items();  // current news (empty when turned off in Settings)
std::string scrub_user_text(const std::string& s);   // "\Users\<name>" -> "\Users\<user>" in a report
std::string scrub_user_dump(std::string d);           // the same in a crash dump, by masking (same length)
std::vector<std::wstring> feedback_headers(const std::wstring& content_type);
std::string get_gpu_name();
std::string get_cpu_name();
std::string iso8601_utc_now();
bool send_feedback_ex(const std::string& kind, const std::string& raw_message,
    const std::string& contact, bool attach_log);
void send_feedback(const std::string& raw_message);
void run_worker();
void run_launcher();
void tray_tip_refresh();   // the tray tooltip follows the game / pause (cheap: only on change)

// ---- checks.cpp: System checks' one-time fixes (timer requests, multimedia scheduler, network adapter) and the RAM...
void undo_all_system_fixes();
void adopt_old_fixes();                               // at startup: system_fixes.json from before 3.4
// Always on (Tweaks > Always on): settings the user keeps on for good, game or not. Since 3.4
// their originals are in the store (owner "always:<key>", lifetime Kept), so crash recovery
// never undoes them and a game session can share a setting with them; system_fixes.json only
// lists which are on ("always_on"). Turning one off, or uninstalling, puts back exactly what was there.
struct AlwaysState { std::string key, name, desc, note; bool on = false; bool available = true; int group = 0; std::string problem; };   // group: 0 Performance, 1 Gaming, 2 Windows clean-up; problem: why it couldn't be set, or ""
std::vector<AlwaysState> always_list();
bool always_set(const std::string& key, bool on);   // false: no such item, or Windows let nothing of it change
void always_sync();                                  // at startup: keep them on (new devices, plan changed)
void always_undo_all();                              // uninstall
#ifdef OPTIMIZER_DEV
int dev_always_test();                               // `dev fwtest always`
#endif
json fixes_read();
extern const wchar_t* KERNEL_KEY;
extern const wchar_t* MMCSS_KEY;
bool fixes_need_restart();
std::vector<NetSetting> net_settings_on();
void fix_net_tune();
void fix_net_undo();
void fix_timer(bool on);
void fix_mmcss(bool on);
RamInfo ram_info();
bool memory_integrity_on();
void undo_defender_self();
int net_speed_state(std::string& autotuning, std::string& rss);   // -1 not read yet, 0 unreadable, 1 slowed, 2 normal
void fix_net_speed(bool on);
int boot_timer_state();                    // -1 not read yet, 0 unreadable, 1 dynamic tick off, 2 HPET forced, 3 fine
void fix_boot_timer(bool on);
int priority_split_state(DWORD& value);    // -1 can't read, 0 the program in front gets no boost, 1 fine
void fix_priority_split(bool on);
enum SfcState { SFC_NONE, SFC_SCANNING, SFC_REPAIRING, SFC_CLEAN, SFC_REPAIRED, SFC_DAMAGED, SFC_FAILED, SFC_DONE };
int sfc_state(int& percent, long long& when);   // an SfcState; percent while it runs, when the last one finished
void sfc_start(bool repair);               // in the background; repair = DISM /RestoreHealth first
void firewall_block_self(bool on);   // Strict offline mode's firewall rules
int firewall_self_state();           // 0 no rule, 1 blocking, 2 rule but the firewall is off, 3 failed
void firewall_sync();

// ---- commands.cpp: The command loop (commands typed on the Output page), dev commands, audit and diagnostics.
std::string windows_version_string();
void self_audit_report();
#ifdef OPTIMIZER_DEV
int dev_test_changes(const std::string& what, std::vector<fw::Change> changes);   // makes them, puts them back, checks both: problems found
#endif
void diagnostics_snapshot();
void open_config_folder();
void open_log();
void command_loop();

// ---- app.cpp: Entry point, launcher / worker processes, system tray, console control handler.
void tray_loop();

// ============================================================
// tweaks.cpp  (the app's store of originals, and what each tweak changes)
// ============================================================
// What a tweak's changes can depend on: the game (tweaks that skip its process tree or need its
// folder or name) and the background apps from config.json
struct TweakCtx {
    DWORD game_pid = 0;
    std::string game_exe;
    std::wstring game_path;
    std::vector<std::string> background_apps;
};
std::vector<fw::Change> tweak_changes(const std::string& key, const TweakCtx& ctx = {});   // worked out now (devices, processes)
fw::Store& originals();                                          // the app's one store (originals.json)
void engine_kinds_init();                                        // the engine's own kinds of change (WMI, netsh, Radeon), once
void take_tweaks(const std::vector<std::string>& keys, fw::Lifetime life, const TweakCtx& ctx = {});   // all in one write to disk
void release_tweaks(unsigned mask);                              // let go of these lifetimes; unowned settings go back
void release_tweak(const std::string& who, unsigned mask = fw::AnyLifetime);   // one owner lets go
bool tweak_applied(const std::string& key);                      // every value of it in place right now (reads Windows)
std::vector<std::string> originals_lines(unsigned mask);         // still changed (by owners in mask) or failed to go back
bool old_reg_ok(HKEY root, const std::wstring& key, const std::wstring& name, const fw::Value& v);   // a registry value 3.1 to 3.3 changed?
void adopt_old_notes();                                          // at startup: what a version before 3.4 left changed
std::wstring value_text(const fw::Value& v);                     // a REG_SZ value's text ("" when it isn't one)
