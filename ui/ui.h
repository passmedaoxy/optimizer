#pragma once
// ============================================================
// ui.h -- boundary between the optimizer engine (optimizer.cpp)
// and the ImGui window (ui.cpp).
//
// ui.cpp never touches optimizer internals. It reads snapshots and
// triggers actions through the bridge:: functions, all implemented
// at the bottom of optimizer.cpp (and faked in ui_preview.cpp).
// Bridge calls are made from the UI thread; anything slow
// (reverting, commands) is pushed onto a worker thread inside
// the bridge so the window never freezes.
// ============================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct UiStatus {
    std::string version;
    bool        session_active = false;   // a game is being optimized right now
    bool        paused = false;
    bool        dry_run = false;
    bool        detection_on = true;
    std::string game;                     // exe of the optimized game, "" when idle
    std::vector<std::string> games_running;   // every game in the session (first one first)
    bool        quitting = false;         // quit requested: restoring, then the process exits
    std::string mode;                     // active preset key: safe / balanced / aggressive / a custom key
    int         elapsed_sec = 0;          // current session length
    std::vector<std::string> active_features;  // feature keys applied this session
    int         total_features = 0;       // tweak flags a preset controls
    int         games_configured = 0;
    double      cpu = 0, mem = 0;         // percent
    double      gpu = -1;                 // percent, -1 when this PC can't report it
    double      fps = -1;                 // the game's frames in the last second, -1 when not measured
    int         sessions_recorded = 0;    // history lines written since launch (a game just ended when it goes up)
    double      mem_used_gb = 0, mem_total_gb = 0;
    std::string cpu_name;
    std::string gpu_name;                 // main graphics card, "" if unknown
    int         cpu_cores = 0;            // physical cores
    int         cpu_threads = 0;
    int         numa_nodes = 1;
    std::string last_game;                // most recent finished session
    int         last_duration_sec = 0;
};

struct UiLogLine {
    uint64_t    seq = 0;
    std::string time;   // HH:MM:SS
    std::string text;
};

struct UiSession {
    std::string timestamp;
    std::string game;
    int         duration_sec = 0;
    std::string mode;                  // preset key, "" for sessions from before 3.0
    std::vector<std::string> tweaks;   // tweak keys that were applied
    int         verify_issues = -1;    // -1 not checked, 0 clean, >0 settings that may still be applied
    double      fps_avg = 0, fps_low = 0;   // measured frame rate (3.1+), 0 = not measured
};

struct UiGame {
    std::string exe;        // key in games.json (lowercase)
    std::string mode;       // preset key, "" = follow the global mode
    std::string launcher;   // first preserve group, "" = none
    std::string path;       // full exe path once the game has been seen running ("" until then)
    bool        enabled = true;   // false: listed, but left alone when it runs
    int         overrides = 0;    // tweaks this game forces on/off regardless of its preset
    std::string name;             // display name the user picked, "" = from the exe
    int         tune = 0;         // finding its best preset: 0 no, 1 running, 2 done
    int         tune_done = 0, tune_total = 0;   // counted sessions so far / needed
    std::string tune_winner, tune_done_at;
};

struct UiTunePreset {
    std::string key;
    int         sessions = 0;           // counted (measured, 5+ minutes)
    double      avg = 0, low = 0;       // play-time weighted FPS
};

struct UiTune {
    int         state = 0;              // 0 not tuning, 1 running, 2 done
    int         need = 2;               // sessions each candidate needs
    std::string winner;
    std::vector<UiTunePreset> presets;  // candidates, in the order they're played
};

using UiFlags = std::vector<std::pair<std::string, bool>>;   // tweak key -> on
using UiGroups = std::vector<std::pair<std::string, std::vector<std::string>>>;   // group -> exes

struct UiNoteLine {
    std::string text;                   // plain text, markdown markers already removed
    bool        heading = false;        // a section title ("Fixes") rather than a bullet
};

struct UiNews {
    std::string id, title, body, date;  // date "2026-12-20", may be empty
    bool discord = false;               // show the Discord button (always the invite in fork.h)
};

struct UiRelease {
    std::string version;                // "3.1.0"
    std::string date;                   // "2026-09-22", may be empty
    std::vector<UiNoteLine> lines;      // what changed, in order
    bool installed = false;             // this is the version you are running
    bool newer = false;                 // newer than the one you are running
};

struct UiGameTotal {
    std::string exe;
    int         sessions = 0;
    double      seconds = 0;
};

struct UiLifetime {                     // all-time totals; the history list itself keeps only the last 50
    int         sessions = 0;
    double      seconds = 0;
    std::string first_session;          // timestamp of the very first session, "" if none yet
    std::vector<UiGameTotal> games;     // per game, all time
};

struct UiFoundGame {                    // an installed game the importer found
    std::string name;                   // "Counter-Strike 2"
    std::string exe;                    // "cs2.exe"
    std::string path;                   // full exe path
    std::string launcher;               // steam / epic / gog / xbox / riot / battlenet / ea / ubisoft / rockstar
    bool        listed = false;         // already in games.json
};

// One Always on setting (Tweaks > Always on): stays on, game or not, until turned off
struct UiAlways {
    std::string key, name, desc, note;   // note: "Takes effect after a restart." or ""
    bool on = false;
    bool available = true;               // false: nothing on this PC to apply it to
    int  group = 0;                      // 0 Performance, 1 Gaming, 2 Windows clean-up
    std::string problem;                 // why it couldn't be set the last time, or ""
};

struct UiCheck {
    std::string name;       // "Windows Game Mode"
    std::string value;      // "On"
    int         level = 0;  // 0 good, 1 neutral, 2 worth a look
    std::string tip;        // one or two sentences on what it means
    std::string action;     // button label ("Turn off", "Undo"), "" for none
    std::string action_id;  // passed to bridge::check_action
};

struct UiProfile {
    std::string name;       // file stem in profiles\ (name.zip)
    std::string date;       // "May 13 2026"
    uint64_t    bytes = 0;
};

struct UiPreset {
    std::string key;         // what config "mode" / games.json "mode" store
    std::string name;        // display name
    std::string description;
    bool        builtin = false;   // safe / balanced / aggressive: read-only
    UiFlags     features;          // every tweak the preset controls
};

namespace bridge {
    // -- state --
    void status(UiStatus& out);
    void presets(std::vector<UiPreset>& out);   // built-ins first (safe, balanced, aggressive), then custom by name
    // Creates (key "") or updates a custom preset. Returns its key, "" if the name is empty.
    std::string save_preset(const std::string& key, const std::string& name, const UiFlags& features);
    void delete_preset(const std::string& key);  // games using it fall back to the global mode
    void set_feature(const std::string& key, bool on);   // in the active custom preset; auto_discovery is app-wide
    void set_mode(const std::string& preset_key);
    void set_detection(bool on);
    bool config_bool(const char* key, bool def);                    // config.json bool; dotted paths ok ("ram_cleaner.flush_file_cache")
    void set_config_bool(const char* key, bool value);              // notifications, panic_hotkey, dry_run, ...
    int  config_int(const char* key, int def);                      // e.g. "ram_cleaner.interval_sec"
    void set_config_int(const char* key, int value);
    double config_double(const char* key, double def);              // e.g. "timer_resolution_ms"
    void set_config_double(const char* key, double value);
    // Newest released version: state 0 not checked, 1 checking, 2 up to date, 3 update available, 4 failed,
    // 5 newer than any release (a test build), 6 not asked because Offline mode is on (config_int "offline" > 0)
    void update_info(std::string& latest_out, int& state_out);
    std::vector<std::string> restore_notes();   // what a restore would put back now, one line per setting and who holds it (Dev page)
    void check_updates();     // starts a background check
    // Release notes from GitHub, cached on disk. state: 0 none, 1 loading, 2 loaded, 3 failed
    void changelog(std::vector<UiRelease>& out, int& state_out);
    void news(std::vector<UiNews>& out);   // announcements from the repo, newest first as posted
    void news_poke();                      // the window opened: check again if it's been a while
    void load_changelog(bool force);
    // -- feedback (Discord webhook in the official build) --
    void set_offline(int level);        // Offline mode: 0 off, 1 basic, 2 strict (also a Windows Firewall rule)
    int  offline_firewall();            // Strict's rule: 0 none, 1 blocking, 2 rule but the firewall is off, 3 failed
    bool feedback_available();          // false in a self-compiled build: no webhook baked in
    bool last_crash(std::string& id_out, std::string& when_out);    // newest crash report on disk
    void send_crash_report(const std::string& id);                  // only when the user asks
    // Windows went down (froze, lost power, was reset) during a game session or right after one
    bool last_freeze(bool& during_out, std::string& game_out, std::string& when_out);
    void send_freeze_report();                                       // only when the user asks
    // The Recommended preset: what it found ("6 cores / 12 threads, 32 GB of RAM, a desktop") and why each change
    void recommended(std::string& summary_out, std::vector<std::string>& reasons_out);
    void always_on(std::vector<UiAlways>& out);
    bool always_on_locked();                                         // a game session is running
    void set_always_on(const std::string& key, bool on);             // a file task: busy() while it works
    int  feedback_state();              // 0 idle, 1 sending, 2 sent, 3 failed
    void clear_feedback_state();
    // kind: "bug" | "idea" | "change" | "praise" | "other"
    void send_feedback(const std::string& kind, const std::string& message,
                       const std::string& contact, bool attach_log);
    bool startup_enabled();
    void set_startup(bool on);

    // -- UI settings (config.json "ui" object, as JSON text) --
    std::string ui_settings();
    void save_ui_settings(const std::string& json_text);

    // -- output + commands --
    void log_since(uint64_t after_seq, std::vector<UiLogLine>& out);
    void clear_log();
    void submit_input(const std::string& line);   // same as typing into the old console
    void log_line(const std::string& text);       // print a line on the Output page (and into the log file)

    // -- actions (return immediately) --
    void set_paused(bool paused);
    void panic();                 // revert every tweak now, pause optimizing
    void exit_app();              // end the session like the game closed, revert everything, quit
    void open_log_file();
    void open_url(const char* url);     // in the browser (https links only); not a connection Optimizer makes
    void open_config_folder();

    // -- games --
    void games(std::vector<UiGame>& out);
    void add_game(const std::string& exe, const std::string& mode, const std::string& launcher);
    void set_game_mode(const std::string& exe, const std::string& mode);
    void remove_game(const std::string& exe);
    void set_game_enabled(const std::string& exe, bool enabled);
    void set_game_name(const std::string& exe, const std::string& name);   // "" goes back to the exe name
    bool launch_game(const std::string& exe);   // as the user (not admin), via Explorer; false if the path isn't known
    void system_checks(std::vector<UiCheck>& out);
    void check_action(const std::string& id);   // a System checks button: one-time fix, its undo, or opening a settings page
    void blocked_tweaks(std::vector<std::pair<std::string, std::string>>& out);   // tweaks this PC can't use -> why
    void find_game_paths();
    void scan_games();                                                  // looks for installed games (background)
    void scan_results(std::vector<UiFoundGame>& out, int& state);      // state 0 not run, 1 scanning, 2 done
    void import_games(const std::vector<UiFoundGame>& picked);   // fills in missing exe paths (icons); runs on the worker thread, see busy()
    void game_overrides(const std::string& exe, UiFlags& out);      // only the tweaks it overrides
    void tune_status(const std::string& exe, UiTune& out);          // "Find my best preset"
    void start_tune(const std::string& exe);
    void cancel_tune(const std::string& exe);                       // stop a run, or clear a finished result
    void set_game_override(const std::string& exe, const std::string& key, int state);   // -1 follow preset, 0 off, 1 on
    // -- preset files (share one preset) --
    bool export_preset(const std::string& key, const std::wstring& path, std::string& error_out);
    std::string import_preset(const std::wstring& path, std::string& error_out);   // returns the new key, "" on failure

    // -- config files (Config page) --
    // `file` is one of: config.json games.json close_apps.json reopen_apps.json process_groups.json presets.json
    std::string config_dir();
    bool read_config_file(const std::string& file, std::string& text_out);
    bool write_config_file(const std::string& file, const std::string& text, std::string& error_out);  // validates first
    void string_list(const std::string& file, std::vector<std::string>& out);        // close_apps / reopen_apps
    void set_string_list(const std::string& file, const std::vector<std::string>& items);
    void process_groups(UiGroups& out);
    void set_process_group(const std::string& group, const std::vector<std::string>& exes);

    // -- profiles, backups (slow ones run on a worker thread; see busy / config_epoch) --
    void profiles(std::vector<UiProfile>& out);
    void save_profile(const std::string& name);    // zips every config file into profiles\name.zip
    void load_profile(const std::string& name);    // backs up the current files first, then loads
    void delete_profile(const std::string& name);
    void backup_configs();
    void restore_backup();                          // latest backup
    void reset_configs();                           // backs up first, then defaults
    bool busy();                                    // one of the above is still running
    unsigned config_epoch();                        // bumps whenever files change underneath the UI

    // -- history --
    void history(std::vector<UiSession>& out);   // oldest first
    void lifetime(UiLifetime& out);              // every session ever, not just the last 50

    // -- auto-discovery ("new game detected, add it?") --
    bool pending_discovery(std::string& exe_out);
    void answer_discovery(int choice, const std::string& mode);  // 0 add, 1 not now, 2 never ask
}

// -- implemented in ui.cpp, driven from the tray thread's message loop --
bool     ui_create(HINSTANCE inst, bool show_now);
void     ui_show();
void     ui_hide();
void     ui_toggle();
bool     ui_visible();
void     ui_frame();          // render one frame (only when visible)
void     ui_wait();           // sleep until the next frame is due, waking early for input
void     ui_destroy();
bool     ui_capture_bmp(const wchar_t* path);   // dev: save the last frame (preview harness)
