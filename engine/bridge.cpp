// bridge.cpp: The bridge:: functions ui.cpp calls (declared in ui.h, faked in dev/ui_preview.cpp).
#include "pch.h"
#include "engine.h"

// ============================================================
// UI BRIDGE  (see ui.h) -- the only way ui.cpp touches the engine.
// Called on the tray thread; anything slow is pushed to a worker thread.
// Names that collide with engine functions (open_config_folder,
// set_game_mode) call the engine version with an explicit ::
// ============================================================

namespace bridge {

static void save_cfg(json& cfg)
{
    save_json_file(CONFIG_FILE, cfg);
    refresh_runtime_config();
}

void status(UiStatus& s)
{
    s.version = display_version(VERSION);   // the UI only ever shows it
    s.paused = g_paused.load();
    s.detection_on = g_discovery_enabled.load();
    {
        std::lock_guard<std::mutex> lk(g_session_mutex);
        s.session_active = g_session_active.load();
        s.active_features.clear();
        if (s.session_active)   // tweaks only; app switches like auto_discovery aren't "applied"
            for (const auto& k : g_active_features)
                if (DEFAULT_PRESETS["balanced"]["features"].contains(k)) s.active_features.push_back(k);
        s.elapsed_sec = s.session_active ? (int)std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - g_session_start_tp).count() : 0;
    }
    {
        std::lock_guard<std::mutex> lk(g_game_name_mutex);
        s.game = s.session_active ? g_current_game_name : std::string();
        s.games_running.clear();
        if (s.session_active) {
            if (!g_current_game_name.empty()) s.games_running.push_back(g_current_game_name);
            for (auto& c : g_companion_games) if (c != g_current_game_name) s.games_running.push_back(c);
        }
    }
    // Read in place under the lock: this runs twice a second while the window is open, and
    // used to copy the whole config and every preset each time
    std::string mode;
    bool resolved = false;
    {
        std::lock_guard<std::mutex> lk(g_config_lock);
        const json& cfg = g_runtime_config.is_null() ? DEFAULT_CONFIG : g_runtime_config;
        mode = cfg.value("mode", "balanced");
        s.dry_run = cfg.value("dry_run", false);
        if (!g_presets_cache.is_null()) { s.mode = resolve_mode(mode, g_presets_cache); resolved = true; }
    }
    if (!resolved) s.mode = resolve_mode(mode, load_presets());
    s.quitting = g_exit_started.load() && !g_relaunch_pending.load();
    static const int feature_count = (int)preset_feature_keys().size();   // fixed for the life of the exe
    s.total_features = feature_count;

    static int games_n = 0;
    static long long games_stamp = -1;   // games.json is only parsed again when it changes
    {
        std::error_code ec;
        const auto t = fs::last_write_time(GAMES_FILE, ec);
        const long long stamp = ec ? 0 : (long long)t.time_since_epoch().count();
        if (stamp != games_stamp) { games_stamp = stamp; games_n = (int)load_proc_map(GAMES_FILE).size(); }
    }
    s.games_configured = games_n;

    s.cpu = g_last_cpu.load();
    s.fps = live_fps();
    s.sessions_recorded = g_sessions_recorded.load();
    live_stats_poke();   // keep the CPU / RAM / GPU sampler awake while the UI polls
    s.gpu = g_last_gpu.load();
    s.mem = g_last_mem.load();
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        s.mem_total_gb = ms.ullTotalPhys / 1073741824.0;
        s.mem_used_gb = (ms.ullTotalPhys - ms.ullAvailPhys) / 1073741824.0;
        if (s.mem <= 0) s.mem = ms.dwMemoryLoad;
    }

    static std::string cpu_name, gpu_name;
    static int cores = 0, threads = 0, nodes = 1;
    static bool hw_read = false;
    if (!hw_read) {
        hw_read = true;
        cpu_name = get_cpu_name();
        gpu_name = get_gpu_name();
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        threads = (int)si.dwNumberOfProcessors;
        DWORD len = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
        std::vector<char> buf(len);
        if (len && GetLogicalProcessorInformationEx(RelationProcessorCore,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) {
            for (DWORD off = 0; off < len;) {
                auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
                if (p->Relationship == RelationProcessorCore) ++cores;
                off += p->Size;
            }
        }
        ULONG hn = 0;
        if (GetNumaHighestNodeNumber(&hn)) nodes = (int)hn + 1;
    }
    s.cpu_name = cpu_name;
    s.gpu_name = gpu_name;
    s.cpu_cores = cores;
    s.cpu_threads = threads;
    s.numa_nodes = nodes;

    std::lock_guard<std::mutex> lk(g_history_mutex);
    if (!g_last_session.game.empty()) {
        s.last_game = g_last_session.game;
        s.last_duration_sec = g_last_session.duration_sec;
    }
    else if (!g_session_history.empty()) {
        s.last_game = g_session_history.back().game;
        s.last_duration_sec = g_session_history.back().duration_sec;
    }
}

void presets(std::vector<UiPreset>& out)
{
    // The window asks every 2 seconds; the list only changes when the presets are reloaded
    static std::vector<UiPreset> cache;
    static unsigned cache_version = ~0u;
    const unsigned version = g_presets_version.load();
    if (version == cache_version && !cache.empty()) { out = cache; return; }
    out.clear();
    json p;
    {
        std::lock_guard<std::mutex> lk(g_config_lock);
        p = g_presets_cache.is_null() ? load_presets() : g_presets_cache;
    }
    auto add = [&](const std::string& key) {
        UiPreset u;
        u.key = key;
        u.name = preset_display_name(p, key);
        u.description = p.contains(key) ? p[key].value("description", "") : "";
        u.builtin = is_builtin_preset(key);
        json f = preset_features_full(p, key);
        for (auto it = f.begin(); it != f.end(); ++it) u.features.emplace_back(it.key(), it.value().get<bool>());
        out.push_back(std::move(u));
    };
    for (const char* b : { "recommended", "safe", "balanced", "aggressive" }) add(b);
    std::vector<std::pair<std::string, std::string>> custom;   // (lower name, key)
    for (auto it = p.begin(); it != p.end(); ++it)
        if (!is_builtin_preset(it.key())) custom.emplace_back(to_lower(preset_display_name(p, it.key())), it.key());
    std::sort(custom.begin(), custom.end());
    for (auto& c : custom) add(c.second);
    if (!g_presets_cache.is_null()) { cache = out; cache_version = version; }
}

std::string save_preset(const std::string& key, const std::string& name, const UiFlags& features)
{
    const std::string nm = trim(name);
    if (nm.empty() || is_builtin_preset(key)) return "";
    json file = load_json_file(PRESETS_FILE, DEFAULT_PRESETS);
    if (!file.is_object()) file = DEFAULT_PRESETS;
    const bool create = key.empty() || !file.contains(key);
    const std::string k = key.empty() ? make_preset_key(nm, load_presets()) : key;
    json f = DEFAULT_PRESETS["balanced"]["features"];
    for (auto& kv : features) if (f.contains(kv.first)) f[kv.first] = kv.second;
    json entry = create ? json{ {"description", "Custom preset"}, {"locked", json::array()} } : file[k];
    entry["name"] = nm;
    entry["features"] = f;
    file[k] = entry;
    save_json_file(PRESETS_FILE, file);
    refresh_runtime_config();
    log_msg(std::string("[PRESETS] ") + (create ? "Created " : "Saved ") + nm);
    return k;
}

void delete_preset(const std::string& key)
{
    if (key.empty() || is_builtin_preset(key)) return;
    json file = load_json_file(PRESETS_FILE, DEFAULT_PRESETS);
    if (!file.is_object() || !file.contains(key)) return;
    const std::string nm = preset_display_name(load_presets(), key);
    file.erase(key);
    save_json_file(PRESETS_FILE, file);
    json cfg = get_runtime_config();
    if (to_lower(cfg.value("mode", "")) == key) { cfg["mode"] = "balanced"; save_json_file(CONFIG_FILE, cfg); }
    json g = load_json_file(GAMES_FILE, json::object());
    bool games_changed = false;
    if (g.is_object())
        for (auto it = g.begin(); it != g.end(); ++it)
            if (it.value().is_object() && to_lower(it.value().value("mode", "")) == key) {
                it.value().erase("mode");
                games_changed = true;
            }
    if (games_changed) save_json_file(GAMES_FILE, g);
    refresh_runtime_config();
    log_msg("[PRESETS] Deleted " + nm);
}

void set_feature(const std::string& key, bool on)
{
    if (key == "auto_discovery") { set_detection(on); return; }
    json cfg = get_runtime_config();
    json p = load_presets();
    const std::string mode = resolve_mode(cfg.value("mode", "balanced"), p);
    if (is_builtin_preset(mode)) return;   // the UI offers "Duplicate" instead
    json file = load_json_file(PRESETS_FILE, DEFAULT_PRESETS);
    json f = preset_features_full(p, mode);
    if (!f.contains(key)) return;
    f[key] = on;
    file[mode]["features"] = f;
    save_json_file(PRESETS_FILE, file);
    refresh_runtime_config();
    log_msg("[CONFIG] " + key + (on ? " on" : " off") + " in " + preset_display_name(p, mode) + " (applies to the next game)");
}

void set_mode(const std::string& mode)
{
    json p = load_presets();
    if (!p.contains(mode)) return;
    json cfg = get_runtime_config();
    cfg["mode"] = mode;
    save_cfg(cfg);
    log_msg("[CONFIG] Preset set to " + preset_display_name(p, mode) + " (applies to the next game)");
}

void set_detection(bool on)
{
    set_discovery_enabled(on);
    json cfg = get_runtime_config();
    cfg["features"]["auto_discovery"] = on;
    save_cfg(cfg);
    log_msg(on ? "[DETECTION] Auto game detection enabled" : "[DETECTION] Auto game detection disabled");
}

static json& cfg_at_mut(json& root, const std::string& path)
{
    json* cur = &root;
    for (auto& part : str_split(path, '.')) {
        if (!cur->is_object()) *cur = json::object();
        cur = &(*cur)[part];
    }
    return *cur;
}

// Reads one value where it is, under the config lock: no copy of the whole config and no
// split key. Some pages ask for several of these every frame (before 3.4 each one copied
// config.json's whole tree and split "a.b" into a vector of strings).
template <class F> static auto config_peek(const char* path, F&& read)
{
    std::lock_guard<std::mutex> lk(g_config_lock);
    const json* cur = g_runtime_config.is_null() ? &DEFAULT_CONFIG : &g_runtime_config;
    std::string_view rest(path);
    while (cur) {
        const size_t dot = rest.find('.');
        const std::string_view part = rest.substr(0, dot);
        if (!cur->is_object()) { cur = nullptr; break; }
        const auto it = cur->find(part);
        cur = it == cur->end() ? nullptr : &*it;
        if (dot == std::string_view::npos) break;
        rest.remove_prefix(dot + 1);
    }
    return read(cur);
}

bool config_bool(const char* key, bool def)
{
    return config_peek(key, [&](const json* v) { return v && v->is_boolean() ? v->get<bool>() : def; });
}

double config_double(const char* key, double def)
{
    return config_peek(key, [&](const json* v) { return v && v->is_number() ? v->get<double>() : def; });
}

void set_config_double(const char* key, double value)
{
    json cfg = get_runtime_config();
    cfg_at_mut(cfg, key) = value;
    save_cfg(cfg);
    char buf[96];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "[CONFIG] %s = %.2f", key, value);
    log_msg(buf);
}

int config_int(const char* key, int def)
{
    return config_peek(key, [&](const json* v) { return v && v->is_number_integer() ? v->get<int>() : def; });
}

void set_config_int(const char* key, int value)
{
    json cfg = get_runtime_config();
    cfg_at_mut(cfg, key) = value;
    save_cfg(cfg);
    log_msg(std::string("[CONFIG] ") + key + " = " + std::to_string(value));
}

void set_config_bool(const char* key, bool value)
{
    json cfg = get_runtime_config();
    cfg_at_mut(cfg, key) = value;
    save_cfg(cfg);
    if (std::string(key) == "panic_hotkey" && g_tray_hwnd)
        PostMessageW(g_tray_hwnd, value ? WM_PANIC_ENABLE : WM_PANIC_DISABLE, 0, 0);
    log_msg(std::string("[CONFIG] ") + key + (value ? " on" : " off"));
}

// What a restore would put back right now (the Dev page's live view), one line per setting
std::vector<std::string> restore_notes() { return originals_lines(fw::AnyLifetime); }

void update_info(std::string& latest_out, int& state_out)
{
    state_out = g_update_state.load();
    std::lock_guard<std::mutex> lk(g_update_mutex);
    latest_out = display_version(g_update_latest);
}

void check_updates() { check_latest_version(); }

// 0 idle, 1 sending, 2 sent, 3 failed
static std::atomic<int> g_feedback_state{ 0 };

bool feedback_available() { return feedback_configured(); }

void set_offline(int level)
{
    level = std::clamp(level, 0, 2);
    set_config_int("offline", level);
    std::thread([level]() { try { firewall_block_self(level == 2); } catch (...) {} }).detach();
}
int offline_firewall() { return firewall_self_state(); }

bool last_crash(std::string& id_out, std::string& when_out)
{
    const fs::path dir = APPDATA_DIR / L"crashes";
    std::error_code ec;
    std::string newest;
    if (fs::exists(dir, ec))
        for (auto& e : fs::directory_iterator(dir, ec))
            if (e.path().extension() == L".txt") newest = std::max(newest, to_narrow(e.path().stem().wstring()));
    if (newest.size() < 21) return false;   // crash-YYYYMMDD-HHMMSS
    id_out = newest;
    when_out = newest.substr(6, 4) + "-" + newest.substr(10, 2) + "-" + newest.substr(12, 2) + " " + newest.substr(15, 2) + ":" + newest.substr(17, 2);
    return true;
}

static void run_file_task(std::function<void()> fn);   // below, with the other file tasks

void recommended(std::string& summary_out, std::vector<std::string>& reasons_out)
{
    const RecommendedInfo& r = recommended_info();
    summary_out = r.summary;
    reasons_out = r.reasons;
}

void always_on(std::vector<UiAlways>& out)
{
    out.clear();
    for (const AlwaysState& s : always_list()) out.push_back({ s.key, s.name, s.desc, s.note, s.on, s.available, s.group, s.problem });
}

bool always_on_locked() { return false; }   // 3.4: Always on and sessions share the store, so it can change during a game

void set_always_on(const std::string& key, bool on)
{
    run_file_task([key, on]() { always_set(key, on); });
}

bool last_freeze(bool& during_out, std::string& game_out, std::string& when_out)
{
    if (!g_freeze.happened) return false;
    during_out = g_freeze.during;
    game_out = g_freeze.game;
    when_out = g_freeze.when;
    return true;
}

// The freeze report: what the PC is, what the session changed, and the log of the run that
// went down. Only ever sent when the user presses "Send report".
void send_freeze_report()
{
    if (!feedback_configured()) return;
    std::thread([]() {
        fs::path prev = LOG_PATH;
        prev.replace_filename(L"optimizer.prev.log");
        std::ifstream lf(prev, std::ios::binary);
        std::string log((std::istreambuf_iterator<char>(lf)), std::istreambuf_iterator<char>());
        if (log.size() > 400 * 1024) log = log.substr(log.size() - 400 * 1024);
        log = scrub_user_text(log);   // no Windows account names in what's sent
        std::string last_session;
        {
            std::lock_guard<std::mutex> lk(g_history_mutex);
            if (!g_session_history.empty()) {
                const auto& r = g_session_history.back();
                last_session = r.game + ", " + std::to_string(r.duration_sec / 60) + " min, preset " + r.mode;
            }
        }
        MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms); GlobalMemoryStatusEx(&ms);
        char ram[32]; snprintf(ram, sizeof(ram), "%.0f GB", ms.ullTotalPhys / 1073741824.0);
        std::string what = std::string("Windows went down ") + (g_freeze.during ? "during" : "within 15 minutes after") +
                           " a game session (" + (g_freeze.game.empty() ? "unknown game" : g_freeze.game) + ") around " + g_freeze.when + ".\n" +
                           "Last session in history: " + (last_session.empty() ? "none" : last_session) + "\n" +
                           "CPU: " + get_cpu_name() + "\nGPU: " + get_gpu_name() + "\nRAM: " + ram + "\nWindows: " + windows_version_string();
        json embed;
        embed["title"] = "PC stopped responding";
        embed["description"] = what;
        embed["color"] = 0xF2A65A;
        embed["timestamp"] = iso8601_utc_now();
        json payload;
        payload["username"] = "Optimizer - Freeze";
        payload["content"] = "**Freeze report** from v" + display_version(VERSION);
        payload["embeds"] = json::array({ embed });
        const std::string b = "----OptimizerFreeze" + std::to_string(GetTickCount64());
        const std::string crlf = "\r\n";
        std::string body = "--" + b + crlf + "Content-Disposition: form-data; name=\"payload_json\"" + crlf +
                           "Content-Type: application/json" + crlf + crlf + payload.dump() + crlf;
        if (!log.empty())
            body += "--" + b + crlf + "Content-Disposition: form-data; name=\"files[0]\"; filename=\"optimizer.prev.log\"" + crlf +
                    "Content-Type: application/octet-stream" + crlf + crlf + log + crlf;
        body += "--" + b + "--" + crlf;
        const HttpResult r = http_request(L"POST", to_wide(FEEDBACK_WEBHOOK_URL), feedback_headers(L"multipart/form-data; boundary=" + to_wide(b)), body, fs::path(), 60000);
        if (r.ok()) { log_msg("[FREEZE] Report sent - thank you"); show_toast("Optimizer", "Report sent. Thanks for helping track it down."); }
        else log_msg("[WARN] [FREEZE] Couldn't send the report (status " + std::to_string(r.status) + ")");
    }).detach();
}

// Uploads one crash report (the dump, what happened, and the log) through the feedback
// webhook as file attachments. Only ever called when the user presses "Send report".
void send_crash_report(const std::string& id)
{
    if (!feedback_configured()) return;
    std::thread([id]() {
        const fs::path dir = APPDATA_DIR / L"crashes";
        auto read = [](const fs::path& p, size_t cap) {
            std::ifstream f(p, std::ios::binary);
            std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (s.size() > cap) s = s.substr(s.size() - cap);   // logs: keep the end
            return s;
        };
        // no Windows account names in what's sent (the files on disk stay as they are)
        const std::string what = scrub_user_text(read(dir / (to_wide(id) + L".txt"), 4000));
        const std::string dump = scrub_user_dump(read(dir / (to_wide(id) + L".dmp"), 7 * 1024 * 1024));
        const std::string log = scrub_user_text(read(dir / (to_wide(id) + L".log"), 400 * 1024));
        json embed;
        embed["title"] = "Crash report";
        embed["description"] = what.empty() ? std::string("(no details)") : what;
        embed["color"] = 0xF2706B;
        embed["timestamp"] = iso8601_utc_now();
        json payload;
        payload["username"] = "Optimizer - Crash";
        payload["content"] = "**Crash report** from v" + display_version(VERSION);
        payload["embeds"] = json::array({ embed });
        const std::string b = "----OptimizerCrash" + std::to_string(GetTickCount64());
        const std::string crlf = "\r\n";
        std::string body = "--" + b + crlf + "Content-Disposition: form-data; name=\"payload_json\"" + crlf +
                           "Content-Type: application/json" + crlf + crlf + payload.dump() + crlf;
        int n = 0;
        auto file = [&](const std::string& name, const std::string& data) {
            if (data.empty()) return;
            body += "--" + b + crlf + "Content-Disposition: form-data; name=\"files[" + std::to_string(n++) + "]\"; filename=\"" + name + "\"" + crlf +
                    "Content-Type: application/octet-stream" + crlf + crlf + data + crlf;
        };
        file(id + ".dmp", dump);
        file(id + ".log", log);
        body += "--" + b + "--" + crlf;
        const HttpResult r = http_request(L"POST", to_wide(FEEDBACK_WEBHOOK_URL), feedback_headers(L"multipart/form-data; boundary=" + to_wide(b)), body, fs::path(), 60000);
        if (r.ok()) { log_msg("[CRASH] Report sent - thank you"); show_toast("Optimizer", "Crash report sent. Thanks for helping fix it."); }
        else log_msg("[WARN] [CRASH] Couldn't send the crash report (status " + std::to_string(r.status) + "). It's still in the crashes folder.");
    }).detach();
}
int  feedback_state() { return g_feedback_state.load(); }
void clear_feedback_state() { g_feedback_state.store(0); }

void send_feedback(const std::string& kind, const std::string& message,
    const std::string& contact, bool attach_log)
{
    if (trim(message).empty() || g_feedback_state.load() == 1) return;
    g_feedback_state.store(1);
    std::thread([kind, message, contact, attach_log]() {
        const bool ok = send_feedback_ex(kind, message, contact, attach_log);
        g_feedback_state.store(ok ? 2 : 3);
        }).detach();
}

void changelog(std::vector<UiRelease>& out, int& state_out)
{
    out.clear();
    state_out = g_changelog_state.load();
    std::lock_guard<std::mutex> lk(g_changelog_mutex);
    for (const auto& n : g_changelog) {
        UiRelease r;
        r.version = display_version(n.version);
        r.date = n.date;
        for (const auto& l : n.lines) r.lines.push_back({ l.first, l.second });
        r.installed = compare_versions(n.version, VERSION) == 0;
        r.newer = compare_versions(VERSION, n.version) < 0;
        out.push_back(std::move(r));
    }
}

void load_changelog(bool force) { fetch_changelog(force); }
void news(std::vector<UiNews>& out)
{
    out.clear();
    for (const NewsItem& n : news_items()) out.push_back({ n.id, n.title, n.body, n.date, n.discord });
}
void news_poke() { ::news_poke(); }

bool startup_enabled() { return is_startup_enabled(); }

void set_startup(bool on)
{
    bool ok = on ? enable_startup() : disable_startup();
    log_msg(std::string("[STARTUP] ") + (on ? "Start with Windows " : "Removed from startup ") + (ok ? "done" : "failed"));
}

std::string ui_settings()
{
    return get_runtime_config().value("ui", json::object()).dump();
}

void save_ui_settings(const std::string& json_text)
{
    json j = json::parse(json_text, nullptr, false);
    if (!j.is_object()) return;
    json cfg = get_runtime_config();
    cfg["ui"] = j;
    save_cfg(cfg);
}

void log_since(uint64_t after_seq, std::vector<UiLogLine>& out)
{
    std::lock_guard<std::mutex> lk(g_ring_mutex);
    for (const auto& l : g_ring)
        if (l.seq > after_seq) out.push_back({ l.seq, l.time, l.text });
}

void clear_log()
{
    std::lock_guard<std::mutex> lk(g_ring_mutex);
    g_ring.clear();
}

void submit_input(const std::string& line)
{
    ring_push("> " + line);
    input_push(line);
}

void log_line(const std::string& text) { log_msg(text); }

void set_paused(bool paused)
{
    g_paused.store(paused);
    log_msg(paused ? "[STATE] Paused" : "[STATE] Resumed");
}

void panic() { std::thread(panic_revert).detach(); }

void exit_app()
{
    // The window stays up with a "restoring" overlay (status.quitting) until
    // safe_exit has reverted everything and closes the tray window.
    std::thread([]() { safe_exit("Quit from window"); }).detach();
}

void open_log_file() { open_log(); }
void open_url(const char* url)
{
    if (url && strncmp(url, "https://", 8) == 0) open_as_user(to_wide(url));
}
void open_config_folder() { ::open_config_folder(); }

void games(std::vector<UiGame>& out)
{
    // The window asks every 2 seconds on Overview and Games: games.json is only read again
    // when it changed on disk
    static std::vector<UiGame> cache;
    static long long cache_stamp = -1;
    std::error_code ec;
    const auto t = fs::last_write_time(GAMES_FILE, ec);
    const long long stamp = ec ? 0 : (long long)t.time_since_epoch().count();
    if (stamp == cache_stamp) { out = cache; return; }
    out.clear();
    json g = load_json_file(GAMES_FILE, json::object());
    if (!g.is_object()) return;
    for (auto it = g.begin(); it != g.end(); ++it) {
        UiGame x;
        x.exe = it.key();
        if (it.value().is_object()) {
            const json& e = it.value();
            if (e.contains("mode") && e["mode"].is_string()) x.mode = e["mode"].get<std::string>();
            if (e.contains("path") && e["path"].is_string()) x.path = e["path"].get<std::string>();
            if (e.contains("name") && e["name"].is_string()) x.name = e["name"].get<std::string>();
            x.enabled = e.value("enabled", true);
            if (e.contains("tune") && e["tune"].is_object()) {
                const json& t = e["tune"];
                const std::string st = t.value("state", "");
                x.tune = st == "running" ? 1 : st == "done" ? 2 : 0;
                x.tune_winner = t.value("winner", "");
                x.tune_done_at = t.value("done_at", "");
                const int need = t.value("need", 2);
                if (t.contains("presets") && t["presets"].is_array())
                    for (auto& p : t["presets"]) {
                        if (!p.is_string()) continue;
                        x.tune_total += need;
                        const std::string k = p.get<std::string>();
                        if (t.contains("results") && t["results"].is_object() && t["results"].contains(k) && t["results"][k].is_object())
                            x.tune_done += std::min(need, t["results"][k].value("n", 0));
                    }
            }
            for (auto f = e.begin(); f != e.end(); ++f)
                if (f.value().is_boolean() && DEFAULT_PRESETS["balanced"]["features"].contains(f.key())) ++x.overrides;
            if (e.contains("preserve_groups") && e["preserve_groups"].is_array() &&
                !e["preserve_groups"].empty() && e["preserve_groups"][0].is_string())
                x.launcher = e["preserve_groups"][0].get<std::string>();
        }
        out.push_back(x);
    }
    cache = out;
    cache_stamp = stamp;
}

void add_game(const std::string& exe, const std::string& mode, const std::string& launcher)
{
    if (trim(exe).empty()) return;
    json g = load_json_file(GAMES_FILE, json::object());
    if (!g.is_object()) g = json::object();
    const std::string key = games_key(g, exe);   // re-adding a game updates it, whatever its case
    json entry = (g.contains(key) && g[key].is_object()) ? g[key] : json::object();
    entry["mode"] = mode;
    if (!entry.contains("timer")) entry["timer"] = true;
    json groups = json::array();
    if (!launcher.empty() && launcher != "none") groups.push_back(launcher);
    entry["preserve_groups"] = groups;
    if (!entry.contains("preserve_processes")) entry["preserve_processes"] = json::array();
    g[key] = entry;
    save_json_file(GAMES_FILE, g);
    log_msg("[GAMES] Added " + key + " (" + mode + ")");
}

void set_game_mode(const std::string& exe, const std::string& mode)
{
    if (!mode.empty()) { ::set_game_mode(exe, mode); return; }
    json g = load_json_file(GAMES_FILE, json::object());   // "" = follow the global mode
    const std::string key = games_key(g, exe);
    if (g.contains(key) && g[key].is_object()) {
        g[key].erase("mode");
        save_json_file(GAMES_FILE, g);
        log_msg("[GAMEMODE] " + key + " now follows the global mode");
    }
}

void remove_game(const std::string& exe)
{
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (g.is_object() && g.erase(key)) {
        save_json_file(GAMES_FILE, g);
        log_msg("[GAMES] Removed " + key);
    }
}

// ---- config files ----

static std::atomic<bool>     g_ui_busy{ false };
static std::atomic<unsigned> g_ui_epoch{ 0 };

// Only these files, and each must keep its top-level shape (object or array).
static bool known_config_file(const std::string& file, fs::path& path, bool& is_array)
{
    static const std::pair<const char*, bool> files[] = {
        { "config.json", false }, { "games.json", false }, { "close_apps.json", true },
        { "reopen_apps.json", true }, { "process_groups.json", false }, { "presets.json", false },
    };
    for (auto& f : files)
        if (file == f.first) { path = APPDATA_DIR / f.first; is_array = f.second; return true; }
    return false;
}

// After a file changed underneath the engine: reload and re-sync the live switches
static void config_changed()
{
    refresh_runtime_config();
    json cfg = get_runtime_config();
    set_discovery_enabled(cfg.value("features", json::object()).value("auto_discovery", true));
    if (g_tray_hwnd)
        PostMessageW(g_tray_hwnd, cfg.value("panic_hotkey", true) ? WM_PANIC_ENABLE : WM_PANIC_DISABLE, 0, 0);
    ++g_ui_epoch;
}

std::string config_dir() { return to_narrow(APPDATA_DIR.wstring()); }

bool read_config_file(const std::string& file, std::string& text_out)
{
    fs::path p; bool arr;
    if (!known_config_file(file, p, arr)) return false;
    std::ifstream f(p, std::ios::binary);
    if (!f) { text_out = arr ? "[]" : "{}"; return true; }
    std::ostringstream ss; ss << f.rdbuf();
    text_out = ss.str();
    return true;
}

bool write_config_file(const std::string& file, const std::string& text, std::string& error_out)
{
    fs::path p; bool arr;
    if (!known_config_file(file, p, arr)) { error_out = "Unknown file"; return false; }
    json j;
    try { j = json::parse(text); }
    catch (const json::parse_error& e) {
        // "[json.exception.parse_error.101] parse error at line 3, column 5: ..." -> keep the useful tail
        std::string m = e.what();
        size_t at = m.find("at line");
        error_out = "Not valid JSON: " + (at != std::string::npos ? m.substr(at) : m);
        return false;
    }
    if (arr ? !j.is_array() : !j.is_object()) {
        error_out = std::string("The file must be a JSON ") + (arr ? "list [ ... ]" : "object { ... }");
        return false;
    }
    if (!save_json_file(p, j)) { error_out = "Could not write the file"; return false; }
    config_changed();
    log_msg("[CONFIG] Saved " + file + " from the editor");
    return true;
}

void string_list(const std::string& file, std::vector<std::string>& out)
{
    fs::path p; bool arr;
    out.clear();
    if (known_config_file(file, p, arr) && arr) out = load_list(p);
}

void set_string_list(const std::string& file, const std::vector<std::string>& items)
{
    fs::path p; bool arr;
    if (!known_config_file(file, p, arr) || !arr) return;
    json a = json::array();
    for (auto& s : items) if (!trim(s).empty()) a.push_back(trim(s));
    save_json_file(p, a);
    log_msg("[CONFIG] " + file + " now has " + std::to_string(a.size()) + " apps");
}

void process_groups(UiGroups& out)
{
    out.clear();
    for (auto& kv : load_groups(PROCESS_GROUPS_FILE)) out.emplace_back(kv.first, kv.second);
}

void set_process_group(const std::string& group, const std::vector<std::string>& exes)
{
    json g = load_json_file(PROCESS_GROUPS_FILE, json::object());
    if (!g.is_object()) g = json::object();
    json a = json::array();
    for (auto& s : exes) if (!trim(s).empty()) a.push_back(to_lower(trim(s)));
    g[to_lower(trim(group))] = a;
    save_json_file(PROCESS_GROUPS_FILE, g);
    log_msg("[CONFIG] Process group " + group + " updated");
}

// ---- profiles + backups ----

// Profile names end up in a file name and a command line, so keep them to a safe alphabet.
static std::string safe_profile_name(const std::string& name)
{
    std::string out;
    for (char c : trim(name))
        if (isalnum((unsigned char)c) || c == '-' || c == '_') out += c;
        else if (c == ' ' && !out.empty() && out.back() != '_') out += '_';
    if (out.size() > 40) out.resize(40);
    return out;
}

// Runs a slow file task off the UI thread; busy() reports it, the epoch tells the UI to reload.
static void run_file_task(std::function<void()> fn)
{
    if (g_ui_busy.exchange(true)) return;
    std::thread([fn]() {
        try { fn(); } catch (...) {}
        ++g_ui_epoch;
        g_ui_busy.store(false);
        }).detach();
}

void profiles(std::vector<UiProfile>& out)
{
    out.clear();
    std::error_code ec;
    if (!fs::exists(PROFILES_DIR, ec)) return;
    for (auto& e : fs::directory_iterator(PROFILES_DIR, ec)) {
        if (e.path().extension() != ".zip") continue;
        UiProfile p;
        p.name = to_narrow(e.path().stem().wstring());
        p.bytes = (uint64_t)e.file_size(ec);
        // file_time -> wall clock (C++17 has no clock_cast)
        auto ft = e.last_write_time(ec);
        auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
        std::time_t t = std::chrono::system_clock::to_time_t(sys);
        tm tmv{}; localtime_s(&tmv, &t);
        char b[32]; strftime(b, sizeof(b), "%b %d %Y", &tmv);
        p.date = b;
        out.push_back(p);
    }
    std::sort(out.begin(), out.end(), [](const UiProfile& a, const UiProfile& b) { return to_lower(a.name) < to_lower(b.name); });
}

void save_profile(const std::string& name)
{
    const std::string n = safe_profile_name(name);
    if (n.empty()) return;
    run_file_task([n]() { export_config(n); });
}

void load_profile(const std::string& name)
{
    const std::string n = safe_profile_name(name);
    if (n.empty()) return;
    run_file_task([n]() {
        ::backup_configs();   // the files are about to be replaced: keep a way back
        if (import_config(n)) config_changed();
        });
}

void delete_profile(const std::string& name)
{
    const std::string n = safe_profile_name(name);
    if (n.empty()) return;
    std::error_code ec;
    if (fs::remove(PROFILES_DIR / (n + ".zip"), ec)) log_msg("[PROFILE] Deleted " + n);
}

void find_game_paths() { run_file_task([]() { resolve_game_paths(true); }); }

void scan_games()
{
    int expected = g_found_state.load();
    if (expected == 1 || !g_found_state.compare_exchange_strong(expected, 1)) return;
    std::thread([]() {
        std::vector<FoundGame> found;
        try { found = scan_installed_games(); } catch (...) {}
        { std::lock_guard<std::mutex> lk(g_found_mutex); g_found_games = std::move(found); }
        log_msg("[IMPORT] Found " + std::to_string(g_found_games.size()) + " installed games");
        g_found_state.store(2);
    }).detach();
}

void scan_results(std::vector<UiFoundGame>& out, int& state)
{
    state = g_found_state.load();
    out.clear();
    if (state != 2) return;
    const json g = load_json_file(GAMES_FILE, json::object());
    std::lock_guard<std::mutex> lk(g_found_mutex);
    for (auto& f : g_found_games) {
        UiFoundGame u;
        u.name = f.name; u.exe = f.exe; u.launcher = f.launcher; u.path = to_narrow(f.path);
        u.listed = g.is_object() && g.contains(games_key(g, f.exe));
        out.push_back(u);
    }
}

// Adds the picked games in one write. They follow the global preset, keep their store
// name as the display name, and already know their exe path (so they get icons).
void import_games(const std::vector<UiFoundGame>& picked)
{
    json g = load_json_file(GAMES_FILE, json::object());
    if (!g.is_object()) g = json::object();
    int added = 0;
    for (auto& f : picked) {
        const std::string key = games_key(g, f.exe);
        if (g.contains(key) && g[key].is_object()) {   // already listed: only fill in what's missing
            if (!g[key].contains("path")) g[key]["path"] = f.path;
            continue;
        }
        json e = json::object();
        e["timer"] = true;
        e["preserve_groups"] = f.launcher.empty() ? json::array() : json::array({ f.launcher });
        e["preserve_processes"] = json::array();
        e["path"] = f.path;
        if (!f.name.empty() && to_lower(f.name) + ".exe" != key) e["name"] = f.name;
        g[key] = e;
        ++added;
    }
    save_json_file(GAMES_FILE, g);
    log_msg("[IMPORT] Added " + std::to_string(added) + " game" + (added == 1 ? "" : "s"));
}
void backup_configs() { run_file_task([]() { ::backup_configs(); }); }
void restore_backup() { run_file_task([]() { if (restore_latest_backup()) config_changed(); }); }
void reset_configs() { run_file_task([]() { ::reset_configs(); config_changed(); }); }
bool busy() { return g_ui_busy.load(); }
unsigned config_epoch() { return g_ui_epoch.load(); }
}   // namespace bridge

// The window reloads its settings and caches when this changes (`dev hw`, for the locked tweaks)
void bump_ui_epoch() { ++bridge::g_ui_epoch; }

namespace bridge {

void set_game_enabled(const std::string& exe, bool enabled)
{
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return;
    if (enabled) g[key].erase("enabled"); else g[key]["enabled"] = false;
    save_json_file(GAMES_FILE, g);
    log_msg("[GAMES] " + key + (enabled ? " will be optimized again" : " is listed but won't be optimized"));
}

// Display name for the UI only; the exe stays the key everything else goes by.
void set_game_name(const std::string& exe, const std::string& name)
{
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return;
    std::string nm = trim(name);
    if (nm.size() > 48) nm.resize(48);
    if (nm.empty()) g[key].erase("name"); else g[key]["name"] = nm;
    save_json_file(GAMES_FILE, g);
    log_msg("[GAMES] " + key + (nm.empty() ? " uses its exe name again" : " is now shown as " + nm));
}

void tune_status(const std::string& exe, UiTune& out)
{
    out = UiTune();
    const json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object() || !g[key].contains("tune") || !g[key]["tune"].is_object()) return;
    const json& t = g[key]["tune"];
    const std::string st = t.value("state", "");
    out.state = st == "running" ? 1 : st == "done" ? 2 : 0;
    out.need = t.value("need", 2);
    out.winner = t.value("winner", "");
    const json results = t.contains("results") && t["results"].is_object() ? t["results"] : json::object();
    if (t.contains("presets") && t["presets"].is_array())
        for (auto& p : t["presets"]) {
            if (!p.is_string()) continue;
            UiTunePreset tp;
            tp.key = p.get<std::string>();
            if (results.contains(tp.key) && results[tp.key].is_object()) {
                const json& r = results[tp.key];
                tp.sessions = r.value("n", 0);
                const double secs = r.value("secs", 0.0);
                if (secs > 0) { tp.avg = r.value("avg", 0.0) / secs; tp.low = r.value("low", 0.0) / secs; }
            }
            out.presets.push_back(tp);
        }
}

// Candidates: the game's current preset, then Balanced and Aggressive. Needs FPS
// measuring, so that gets switched on if it was off.
void start_tune(const std::string& exe)
{
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return;
    const json presets = load_presets();
    std::string current = g[key].value("mode", "");
    if (current.empty()) current = get_runtime_config().value("mode", "balanced");
    current = resolve_mode(current, presets);
    json list = json::array();
    auto add = [&](const std::string& k) {
        if (!presets.contains(k)) return;
        for (auto& x : list) if (x == k) return;
        list.push_back(k);
    };
    add(current); add("recommended"); add("balanced"); add("aggressive");
    json t;
    t["state"] = "running";
    t["presets"] = list;
    t["need"] = 2;
    t["results"] = json::object();
    t["was"] = g[key].value("mode", "");
    g[key]["tune"] = t;
    save_json_file(GAMES_FILE, g);
    if (!config_bool("features.fps_tracking", true)) set_config_bool("features.fps_tracking", true);
    log_msg("[TUNE] Finding the best preset for " + key + " over its next " + std::to_string(list.size() * 2) + " sessions");
}

// Stops a run (the preset it had comes back) or clears a finished result.
void cancel_tune(const std::string& exe)
{
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object() || !g[key].contains("tune")) return;
    const json t = g[key]["tune"];
    if (t.is_object() && t.value("state", "") == "running") {
        const std::string was = t.value("was", "");
        if (was.empty()) g[key].erase("mode"); else g[key]["mode"] = was;
        log_msg("[TUNE] Stopped finding " + key + "'s best preset");
    }
    g[key].erase("tune");
    save_json_file(GAMES_FILE, g);
}

void game_overrides(const std::string& exe, UiFlags& out)
{
    out.clear();
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return;
    for (auto f = g[key].begin(); f != g[key].end(); ++f)
        if (f.value().is_boolean() && DEFAULT_PRESETS["balanced"]["features"].contains(f.key()))
            out.emplace_back(f.key(), f.value().get<bool>());
}

void set_game_override(const std::string& exe, const std::string& feature, int state)
{
    if (!DEFAULT_PRESETS["balanced"]["features"].contains(feature)) return;
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return;
    if (state < 0) g[key].erase(feature); else g[key][feature] = state == 1;
    save_json_file(GAMES_FILE, g);
    log_msg("[GAMES] " + key + ": " + feature + (state < 0 ? " follows its preset" : state ? " always on" : " always off"));
}

bool export_preset(const std::string& key, const std::wstring& path, std::string& error_out)
{
    json p = load_presets();
    if (!p.contains(key)) { error_out = "That preset no longer exists"; return false; }
    json out;
    out["optimizer_preset"] = 1;
    out["name"] = preset_display_name(p, key);
    out["description"] = p[key].value("description", "");
    out["features"] = preset_features_full(p, key);
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) { error_out = "Could not write the file"; return false; }
    f << out.dump(2);
    log_msg("[PRESETS] Exported " + preset_display_name(p, key) + " to " + to_narrow(path));
    return true;
}

// A file anyone can share: read as plain data, and anything that isn't a small JSON object with a
// features table is refused rather than thrown on. (Before 3.3 a "name" that wasn't text threw out
// of here and closed the app.) Only on/off switches for Optimizer's own tweaks are taken from it.
std::string import_preset(const std::wstring& path, std::string& error_out)
{
    std::error_code ec;
    const auto size = fs::file_size(path, ec);
    if (ec || size > 64 * 1024) { error_out = "That isn't an Optimizer preset file"; return ""; }   // a real one is ~1.5 KB
    std::ifstream f(path, std::ios::binary);
    if (!f) { error_out = "Could not open the file"; return ""; }
    json j = json::parse(f, nullptr, false);
    if (!j.is_object() || !j.contains("features") || !j["features"].is_object()) {
        error_out = "That isn't an Optimizer preset file"; return "";
    }
    std::string name = j.contains("name") && j["name"].is_string() ? j["name"].get<std::string>() : std::string();
    name.erase(std::remove_if(name.begin(), name.end(), [](char c) { return (unsigned char)c < 0x20 || c == 0x7f; }), name.end());
    name = trim(name);
    if (name.empty() || name.size() > 40) name = "Imported preset";
    upgrade_tweak_flags(j["features"]);   // a preset saved by an older version: same tweaks, 3.4's keys
    UiFlags flags;
    for (auto it = j["features"].begin(); it != j["features"].end(); ++it)   // unknown keys are ignored
        if (it.value().is_boolean() && DEFAULT_PRESETS["balanced"]["features"].contains(it.key()))
            flags.emplace_back(it.key(), it.value().get<bool>());
    const std::string k = save_preset("", name, flags);
    if (k.empty()) error_out = "Could not save the preset";
    return k;
}

void blocked_tweaks(std::vector<std::pair<std::string, std::string>>& out)
{
    out.clear();
    for (auto it = DEFAULT_PRESETS["balanced"]["features"].begin(); it != DEFAULT_PRESETS["balanced"]["features"].end(); ++it) {
        const std::string why = hardware_block_reason(it.key());
        if (!why.empty()) out.emplace_back(it.key(), why);
    }
}

// Quick look at Windows settings that matter for games (cheap registry/power reads)
void system_checks(std::vector<UiCheck>& out)
{
    out.clear();
    auto dword = [](HKEY root, const wchar_t* key, const wchar_t* name, DWORD& v) {
        DWORD size = sizeof(v);
        return RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, &v, &size) == ERROR_SUCCESS;
    };
    {   // Game Mode (on unless the user turned it off)
        DWORD v = 1;
        const bool set = dword(HKEY_CURRENT_USER, L"Software\\Microsoft\\GameBar", L"AutoGameModeEnabled", v);
        const bool on = !set || v != 0;
        out.push_back({ "Windows Game Mode", on ? "On" : "Off", on ? 0 : 2,
            on ? "Windows gives the game priority for CPU and GPU time while it runs."
               : "Off. Turn it on in Windows Settings > Gaming > Game Mode; it helps alongside Optimizer." });
    }
    {   // Hardware-accelerated GPU scheduling
        DWORD v = 0;
        if (dword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", v))
            out.push_back({ "GPU scheduling", v == 2 ? "On" : "Off", 1,
                v == 2 ? "Hardware-accelerated GPU scheduling is on: the GPU manages its own memory, which can cut latency."
                       : "Hardware-accelerated GPU scheduling is off. Some games run smoother with it on (Windows Settings > Display > Graphics)." });
        else
            out.push_back({ "GPU scheduling", "Not available", 1, "Your GPU or driver doesn't offer hardware-accelerated scheduling." });
    }
    {   // Active power plan
        GUID* scheme = nullptr;
        std::string name = "Unknown";
        if (PowerGetActiveScheme(nullptr, &scheme) == ERROR_SUCCESS && scheme) {
            wchar_t buf[128]{};
            DWORD size = sizeof(buf);
            if (PowerReadFriendlyName(nullptr, scheme, nullptr, nullptr, (UCHAR*)buf, &size) == ERROR_SUCCESS) name = to_narrow(buf);
            LocalFree(scheme);
        }
        const bool saver = to_lower(name).find("saver") != std::string::npos;
        out.push_back({ "Power plan", name, saver ? 2 : 0,
            saver ? "Power saver holds the CPU back. Optimizer switches to a performance plan during games and switches back after."
                  : "Optimizer switches to a performance plan while a game runs, and back to this one after." });
    }
    const json fixes = fixes_read();
    {   // RAM speed: XMP / EXPO off is one of the most common and costly misses
        static const RamInfo r = ram_info();   // doesn't change without a reboot
        if (r.configured > 0) {
            const std::string c = std::to_string(r.configured);
            if (r.rated > r.configured + 100)
                out.push_back({ "RAM speed", c + " of " + std::to_string(r.rated) + " MT/s", 2,
                    "Your RAM is rated for " + std::to_string(r.rated) + " MT/s but runs at " + c + ". Turning on XMP (Intel) or EXPO / DOCP (AMD) in the BIOS "
                    "usually gives a real FPS boost, often more than any tweak." });
            else if (!r.laptop && ((r.ddr == 4 && r.configured <= 2666) || (r.ddr == 5 && r.configured <= 4800)))
                out.push_back({ "RAM speed", c + " MT/s", 1,
                    c + " MT/s is the standard default speed. If your kit is rated faster (it's on the sticker or the box), turn on XMP / EXPO in the BIOS." });
            else
                out.push_back({ "RAM speed", c + " MT/s", 0, "Your RAM runs at its rated speed." });
        }
    }
    {   // Memory integrity (core isolation)
        const bool on = memory_integrity_on();
        out.push_back({ "Memory integrity", on ? "On" : "Off", on ? 1 : 0,
            on ? "Core isolation's Memory integrity checks the kernel from inside a hypervisor, which costs a few percent in many games. "
                 "It's a security feature, so turning it off is your call (Windows Security > Device security > Core isolation)."
               : "Core isolation's Memory integrity is off, so it isn't costing any performance.",
            on ? "Open" : "", on ? "vbs:open" : "" });
    }
    if (windows_build() >= 22000) {   // global timer requests (Windows 11)
        DWORD v = 0;
        const bool on = reg_read_dword(HKEY_LOCAL_MACHINE, KERNEL_KEY, L"GlobalTimerResolutionRequests", v) && v == 1;
        const bool ours = fixes.contains("timer");
        out.push_back({ "Timer requests", on ? "Global" : "Per app", on ? 0 : 1,
            on ? "A finer timer asked for during games (the Timer resolution tweak) applies system-wide, the way it did before Windows 10 2004."
               : "Since Windows 10 2004 the Timer resolution tweak only speeds up Optimizer's own timers, not the game's. Turning this on makes it "
                 "system-wide again. Takes effect after a restart.",
            on ? (ours ? "Undo" : "") : "Turn on", on ? (ours ? "timer:off" : "") : "timer:on" });
    }
    {   // multimedia scheduler profile
        DWORD nti = 10, sr = 20;
        reg_read_dword(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"NetworkThrottlingIndex", nti);
        reg_read_dword(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"SystemResponsiveness", sr);
        const bool tuned = nti == 0xFFFFFFFF && sr <= 10;
        const bool ours = fixes.contains("mmcss");
        out.push_back({ "Multimedia scheduler", tuned ? "Tuned" : "Default", tuned ? 0 : 1,
            tuned ? "Network packets aren't throttled while games or media play, and background work gets the smallest CPU share Windows allows."
                  : "By default Windows throttles network packets while games or media play and keeps 20% of the CPU for background work. "
                    "Tuning it lifts the throttle and halves that share. Takes effect after a restart.",
            tuned ? (ours ? "Undo" : "") : "Tune", tuned ? (ours ? "mmcss:off" : "") : "mmcss:on" });
    }
    {   // network adapter latency (only shown with a wired adapter that has these settings)
        const auto on = net_settings_on();
        bool eee = false, im = false, fc = false;
        for (auto& e : on) {
            if (e.keyword == L"*InterruptModeration") im = true;
            else if (e.keyword == L"*FlowControl") fc = true;
            else eee = true;
        }
        const bool ours = fixes.contains("net") || fixes.contains("eee");
        if (!on.empty()) {
            std::vector<std::string> what;
            if (eee) what.push_back("Energy-Efficient Ethernet");
            if (im) what.push_back("interrupt moderation");
            if (fc) what.push_back("flow control");
            std::string list = what[0];
            for (size_t i = 1; i < what.size(); ++i) list += (i + 1 == what.size() ? " and " : ", ") + what[i];
            out.push_back({ "Network adapter", "Not tuned", 1,
                "Your wired adapter has " + list + " on. Each saves power or batches work at the cost of small latency spikes. "
                "Tuning turns them off and restarts the adapter, so your connection drops for a few seconds"
                + std::string(im ? ". With interrupt moderation off it uses a little more CPU." : "."),
                "Tune", "net:tune" });
        }
        else if (ours)
            out.push_back({ "Network adapter", "Tuned", 0,
                "Energy-saving and batching settings are off on your wired adapter, so packets go out and come in right away.",
                "Undo", "net:undo" });
    }
    if (!g_session_active.load()) {   // download speed (a session turns RSS on for a while, so not then)
        std::string at, rss;
        const int st = net_speed_state(at, rss);
        const bool ours = fixes.contains("netspeed");
        if (st == 1)
            out.push_back({ "Network speed", "Slowed down", 2,
                "TCP receive auto-tuning is " + at + " and RSS is " + rss + ". Auto-tuning that isn't normal can cut your download "
                "speed a lot, and RSS off puts all network work on one CPU core. Another tweak tool or a network script usually "
                "leaves them like this. Fix sets Windows' defaults (normal, enabled); Undo puts back what they were.",
                "Fix", "netspeed:fix" });
        else if (st == 2)
            out.push_back({ "Network speed", "Normal", 0,
                ours ? std::string("Auto-tuning is normal and RSS is on again. Undo puts back what they were.")
                     : std::string("TCP auto-tuning is normal and RSS is on, so downloads can use your full speed."),
                ours ? "Undo" : "", ours ? "netspeed:undo" : "" });
    }
    if (!g_session_active.load()) {   // boot timer settings other tweak tools leave behind (only shown when off, or fixed by us)
        const int st = boot_timer_state();
        const bool ours = fixes.contains("boottimer");
        if (st == 1 || st == 2)
            out.push_back({ "System timer", st == 2 ? "HPET forced" : "Dynamic tick off", st == 2 ? 2 : 1,
                st == 2 ? "A boot setting forces Windows to use the HPET timer (useplatformclock), which tweak tools and guides set. On most "
                          "modern PCs it lowers FPS and adds input lag. Fix removes it so Windows picks the best timer again; Undo puts it "
                          "back. Takes effect after a restart."
                        : "A boot setting turns off dynamic tick (disabledynamictick), which tweak guides recommend. On modern PCs it "
                          "mostly just uses more power. Fix removes it; Undo puts it back. Takes effect after a restart.",
                "Fix", "boottimer:fix" });
        else if (st == 3 && ours)
            out.push_back({ "System timer", "Windows default", 0,
                "Windows picks the best timer itself again. Undo puts back the boot settings that were there.", "Undo", "boottimer:undo" });
    }
    {   // how Windows splits CPU time between the window in front and the rest (only shown when off, or fixed by us)
        DWORD v = 0;
        const int st = priority_split_state(v);
        const bool ours = fixes.contains("priosep");
        char hex[16];
        snprintf(hex, sizeof(hex), "0x%X", (unsigned)v);
        if (st == 0)
            out.push_back({ "CPU priority", "Not favoring games", 2,
                std::string("Windows is set to give background programs as much CPU time as the window you're using (Win32PrioritySeparation is ") +
                hex + "). Tweak guides often set this. Fix puts back Windows' default, where the game in front gets more; Undo puts back "
                "the old value. Takes effect right away.", "Fix", "priosep:fix" });
        else if (st == 1 && ours)
            out.push_back({ "CPU priority", "Windows default", 0,
                "The program in front gets more CPU time again. Undo puts back the value that was there.", "Undo", "priosep:undo" });
    }
    if (fixes.contains("defender_self"))   // added by 3.3 or older: only there to be undone
        out.push_back({ "Defender exclusion", "Added", 0,
            "An older version added optimizer.exe to Windows Defender's exclusions. Undo takes it off again.", "Undo", "defender:remove" });
    if (const int h = hags_state(); h >= 0)   // hardware-accelerated GPU scheduling
        out.push_back({ "GPU scheduling", h ? "On" : "Off", h ? 0 : 1,
            h ? "Hardware-accelerated GPU scheduling is on: the graphics card manages its own work queue, "
                "which saves CPU time in many games (and frame generation needs it)."
              : "Hardware-accelerated GPU scheduling lets the graphics card manage its own work queue, which saves "
                "CPU time in many games and is needed for frame generation. Turn it on in Settings > Display > Graphics; "
                "it takes a restart.",
            h ? "" : "Open", h ? "" : "hags:open" });
    {   // System File Checker: Windows' own files, damaged or not
        int pct = -1;
        long long when = 0;
        const int st = sfc_state(pct, when);
        std::string day;
        if (when > 0) {
            tm d{};
            const time_t t = (time_t)when;
            localtime_s(&d, &t);
            char b[32];
            strftime(b, sizeof(b), "%b %d", &d);
            day = std::string(" (") + b + ")";
        }
        const bool idle = !g_session_active.load();
        const std::string again = idle ? "Scan again" : "";
        const std::string pcts = pct >= 0 ? " " + std::to_string(pct) + "%" : "";
        switch (st) {
        case SFC_SCANNING:
            out.push_back({ "System files", "Scanning" + pcts, 1,
                "System File Checker is checking Windows' own files and repairing what it can. You can keep using your PC.", "", "" });
            break;
        case SFC_REPAIRING:
            out.push_back({ "System files", "Repairing" + pcts, 1,
                "DISM is repairing Windows' repair source (it may download clean files from Windows Update). A scan runs right after.", "", "" });
            break;
        case SFC_CLEAN:
            out.push_back({ "System files", "No problems", 0, "Last scan" + day + ": no damaged Windows files.", again, idle ? "sfc:scan" : "" });
            break;
        case SFC_REPAIRED:
            out.push_back({ "System files", "Repaired", 0, "Last scan" + day + ": damaged Windows files were found and repaired. Restart to finish.",
                again, idle ? "sfc:scan" : "" });
            break;
        case SFC_DAMAGED:
            out.push_back({ "System files", "Damaged", 2,
                "Last scan" + day + ": some damaged Windows files couldn't be repaired. Repair first fixes Windows' repair source with "
                "DISM (it may download clean files from Windows Update), then scans again. Takes 10 to 30 minutes.",
                idle ? "Repair" : "", idle ? "sfc:repair" : "" });
            break;
        case SFC_FAILED:
            out.push_back({ "System files", "Couldn't run", 1,
                "System File Checker couldn't run, usually because a Windows update or repair is waiting for a restart. Restart, then scan again.",
                idle ? "Scan" : "", idle ? "sfc:scan" : "" });
            break;
        case SFC_DONE:
            out.push_back({ "System files", "Done", 1, "Last scan" + day + " finished. Its message is on the Output page.", again, idle ? "sfc:scan" : "" });
            break;
        default:
            out.push_back({ "System files", "Not checked", 1,
                "Checks Windows' own files for damage with System File Checker (sfc /scannow) and repairs what it can. "
                "Takes 5 to 15 minutes; you can keep using your PC.", idle ? "Scan" : "", idle ? "sfc:scan" : "" });
        }
    }
    {   // Restart needed?
        HKEY k;
        const bool wu = RegOpenKeyExW(HKEY_LOCAL_MACHINE,
            L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired", 0, KEY_READ, &k) == ERROR_SUCCESS;
        if (wu) RegCloseKey(k);
        const bool fix = fixes_need_restart();
        const bool pending = wu || g_restart_pending || fix;
        out.push_back({ "Restart", pending ? "Needed" : "Not needed", pending ? 2 : 0,
            g_restart_pending ? "A boot setting changed. It only takes effect after a restart."
            : fix ? "A fix from these checks takes effect after a restart."
            : wu ? "Windows Update is waiting for a restart to finish installing."
                 : "Nothing is waiting on a restart." });
    }
}

void check_action(const std::string& id)
{
    if (id == "vbs:open") {   // just a settings page; no need for the busy spinner
        open_as_user(L"windowsdefender://coreisolation");
        return;
    }
    if (id == "hags:open") {
        open_as_user(L"ms-settings:display-advancedgraphics");
        return;
    }
    if (id == "sfc:scan" || id == "sfc:repair") { sfc_start(id == "sfc:repair"); return; }   // long: its row shows the progress
    run_file_task([id]() {
        if (id == "net:tune") fix_net_tune();
        else if (id == "net:undo") fix_net_undo();
        else if (id == "timer:on") fix_timer(true);
        else if (id == "timer:off") fix_timer(false);
        else if (id == "mmcss:on") fix_mmcss(true);
        else if (id == "mmcss:off") fix_mmcss(false);
        else if (id == "defender:remove") undo_defender_self();
        else if (id == "netspeed:fix") fix_net_speed(true);
        else if (id == "netspeed:undo") fix_net_speed(false);
        else if (id == "boottimer:fix") fix_boot_timer(true);
        else if (id == "boottimer:undo") fix_boot_timer(false);
        else if (id == "priosep:fix") fix_priority_split(true);
        else if (id == "priosep:undo") fix_priority_split(false);
    });
}

// Starts a game the way double-clicking it would: through Explorer, so it runs as
// you rather than inheriting this process's admin rights (anti-cheat can object).
bool launch_game(const std::string& exe)
{
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, exe);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return false;
    const std::string path = g[key].value("path", "");
    std::error_code ec;
    if (path.empty() || !fs::exists(fs::path(to_wide(path)), ec)) return false;
    const bool ok = open_as_user(to_wide(path));
    log_msg(std::string(ok ? "[GAMES] Launching " : "[GAMES] Could not launch ") + key);
    return ok;
}

void history(std::vector<UiSession>& out)
{
    out.clear();
    std::lock_guard<std::mutex> lk(g_history_mutex);
    for (const auto& r : g_session_history) out.push_back({ r.timestamp, r.game, r.duration_sec, r.mode, r.tweaks, r.verify_issues, r.fps_avg, r.fps_low });
}

void lifetime(UiLifetime& out)
{
    std::lock_guard<std::mutex> lk(g_history_mutex);
    out.sessions = g_lifetime.sessions;
    out.seconds = g_lifetime.seconds;
    out.first_session = g_lifetime.first;
    out.games.clear();
    for (auto& kv : g_lifetime.games) out.games.push_back({ kv.first, kv.second.first, kv.second.second });
}

bool pending_discovery(std::string& exe_out)
{
    std::lock_guard<std::mutex> lk(g_console_mutex);
    if (g_wizard_active && g_wizard_state.step == DiscoveryStep::AskAdd) {
        exe_out = g_wizard_state.item.name;
        return true;
    }
    return false;
}

void answer_discovery(int choice, const std::string& mode)
{
    DiscoveryWizardState ws;
    {
        std::lock_guard<std::mutex> lk(g_console_mutex);
        if (!g_wizard_active || g_wizard_state.step != DiscoveryStep::AskAdd) return;
        ws = g_wizard_state;
        g_wizard_active = false;
    }
    const std::string exe_lower = to_lower(ws.item.name);
    if (choice == 2) {
        g_never_ask.insert(exe_lower);
        save_never_ask(g_never_ask);
        log_msg("[DISCOVERY] " + ws.item.name + " added to never-ask list");
    }
    else if (choice == 1) {
        g_discovery_declined.insert(exe_lower);
        log_msg("[DISCOVERY] Skipped " + ws.item.name + " (this session only)");
    }
    else {
        ws.mode = load_presets().contains(mode) ? mode : "balanced";
        switch (detect_launcher(ws.item.exe_path)) {   // keep the game's own launcher alive
        case Launcher::Steam:     ws.group = "steam"; break;
        case Launcher::Epic:      ws.group = "epic"; break;
        case Launcher::EA:        ws.group = "ea"; break;
        case Launcher::Ubisoft:   ws.group = "ubisoft"; break;
        case Launcher::Battlenet: ws.group = "battlenet"; break;
        case Launcher::GOG:       ws.group = "gog"; break;
        default:                  ws.group = "none"; break;
        }
        discovery_wizard_finish(ws);
    }
}

}   // namespace bridge
