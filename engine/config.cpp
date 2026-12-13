// config.cpp: Default config and presets, loading and repairing the files, presets, feature gating and hardware blocks.
#include "pch.h"
#include "engine.h"
#include "../shared/tweak_defs.h"

// ============================================================
// DEFAULT CONFIG / PRESETS  (plain string - no raw literals)
// ============================================================

json make_default_config()
{
    json j;
    j["mode"] = "recommended";   // new installs: the preset made for this PC
    j["dry_run"] = false;
    j["verbose_init"] = false;

    // Tweak flags live in the presets (presets.json): "mode" picks the active one.
    // Only app-level switches that apply under every preset stay here.
    j["features"]["auto_discovery"] = true;
    j["features"]["fps_tracking"] = true;   // app-level: read frame times during sessions (History's FPS)

    j["view_mode"] = 0;  // 0 = ask on first launch, 1 = clean, 2 = debug

    j["ram_cleaner"]["interval_sec"] = RAM_CLEAN_DEFAULT_INTERVAL_SEC;
    j["ram_cleaner"]["empty_working_sets"] = false;  // off by default - causes page faults in games
    j["ram_cleaner"]["flush_file_cache"] = true;

    j["feedback"]["include_specs"] = true;  // attach system specs to feedback reports
    j["notifications"] = true;              // tray toast on optimize / restore
    j["panic_hotkey"] = true;               // Ctrl+Alt+R instantly reverts all tweaks
    j["news"] = true;                       // News: read announcements.json from the repo (web.cpp)
    j["offline"] = 0;                       // Offline mode: 0 off, 1 basic (no connections), 2 strict (+ firewall rule)
    j["timer_resolution_ms"] = 0.5;         // what the timer_resolution tweak asks Windows for
    j["ui"] = json::object();               // window look + behavior, owned by ui.cpp

    j["background_apps"] = json::array({
        "Discord.exe","chrome.exe","msedge.exe",
        "firefox.exe","Spotify.exe","steamwebhelper.exe"
        });
    return j;
}

// The built-in presets, from the tweak table (shared/tweak_defs.h: each row says which of Safe,
// Balanced and Aggressive turn it on). Every key a preset carries is a row there; app settings
// listed with the tweaks (How::Setting, like auto-detection) aren't part of any preset.
// TWEAKS is constexpr, so reading it here, while globals are still being set up, is safe.
json make_default_presets()
{
    json j;
    j["safe"]["description"] = "Low-risk tweaks only";
    j["balanced"]["description"] = "Recommended default";
    j["aggressive"]["description"] = "More aggressive (use carefully)";
    for (const fw::TweakDef& t : TWEAKS) {
        if (t.how == fw::How::Setting) continue;
        j["safe"]["features"][t.key] = t.presets.safe;
        j["balanced"]["features"][t.key] = t.presets.balanced;
        j["aggressive"]["features"][t.key] = t.presets.aggressive;
    }
    for (const char* k : { "safe", "balanced", "aggressive" }) j[k]["locked"] = json::array();
    return j;
}

json DEFAULT_CONFIG = make_default_config();
json DEFAULT_PRESETS = make_default_presets();

// ============================================================
// VALIDATE & REPAIR
// ============================================================

void validate_and_repair_files(const std::map<fs::path, json>& defaults_map)
{
    for (auto& kv : defaults_map) {
        const fs::path& path = kv.first;
        const json& def = kv.second;
        if (!fs::exists(path)) continue;

        bool ok = true;
        try {
            std::ifstream f(path);
            (void)json::parse(f);
        }
        catch (...) { ok = false; }
        if (ok) continue;

        fs::path broken(path.string() + ".broken");
        try {
            if (fs::exists(broken)) (void)fs::remove(broken);
            (void)fs::rename(path, broken);
            log_msg("[REPAIR] Moved bad file -> " + broken.filename().string());
        }
        catch (...) {}

        if (save_json_file(path, def))
            log_msg("[REPAIR] Recreated default -> " + path.filename().string());
        else
            log_msg("[REPAIR] Failed to recreate " + path.string());
    }
}

// ============================================================
// ENSURE FILES
// ============================================================

void ensure_files()
{
    (void)fs::create_directories(APPDATA_DIR);
    std::map<fs::path, json> defaults = {
        { GAMES_FILE,          json::object() },
        { CLOSE_APPS_FILE,     json::array()  },
        { REOPEN_APPS_FILE,    json::array()  },
        { PROCESS_GROUPS_FILE, json::object() },
        { PRESETS_FILE,        DEFAULT_PRESETS },
        { CONFIG_FILE,         DEFAULT_CONFIG  },
    };
    for (auto& kv : defaults)
        if (!fs::exists(kv.first))
            save_json_file(kv.first, kv.second);
    validate_and_repair_files(defaults);
}

// ============================================================
// LOAD HELPERS
// ============================================================

// games.json keys are meant to be lowercase exe names, but older versions and hand
// edits left some with capitals ("RainbowSix.exe"). Detection never cared (it lowercases),
// but anything that edited one entry looked up the lowercase name and silently missed.
// This finds the real key for an exe in any case; "" -> lowercase when it isn't there.
std::string games_key(const json& g, const std::string& exe)
{
    const std::string want = to_lower(trim(exe));
    if (!g.is_object() || g.contains(want)) return want;
    for (auto it = g.begin(); it != g.end(); ++it)
        if (to_lower(trim(it.key())) == want) return it.key();
    return want;
}

// Once at startup: rename keys like "RainbowSix.exe" to "rainbowsix.exe". If both
// spellings exist, the lowercase entry wins and only fills in what it's missing.
void normalize_game_keys()
{
    json g = load_json_file(GAMES_FILE, json::object());
    if (!g.is_object()) return;
    json out = json::object();
    bool changed = false;
    for (auto it = g.begin(); it != g.end(); ++it) {
        const std::string low = to_lower(trim(it.key()));
        if (low != it.key()) changed = true;
        if (!out.contains(low)) { out[low] = it.value(); continue; }
        if (out[low].is_object() && it.value().is_object())
            for (auto f = it.value().begin(); f != it.value().end(); ++f)
                if (!out[low].contains(f.key())) out[low][f.key()] = f.value();
    }
    if (!changed) return;
    save_json_file(GAMES_FILE, out);
    log_msg("[GAMES] Tidied games.json: game names are stored in lowercase now");
}

std::map<std::string, json> load_proc_map(const fs::path& path)
{
    json data = load_json_file(path, json::object());
    std::map<std::string, json> out;
    if (!data.is_object()) return out;
    for (auto it = data.begin(); it != data.end(); ++it)
        if (it.value().is_object())
            out[to_lower(trim(it.key()))] = it.value();
    return out;
}

std::vector<std::string> load_list(const fs::path& path)
{
    json data = load_json_file(path, json::array());
    std::vector<std::string> out;
    if (!data.is_array()) return out;
    for (auto& x : data) {
        if (x.is_string()) {
            std::string s = trim(x.get<std::string>());
            if (!s.empty()) out.push_back(s);
        }
        else if (x.is_object() && x.contains("name") && x["name"].is_string()) {
            std::string s = trim(x["name"].get<std::string>());
            if (!s.empty()) out.push_back(s);
        }
    }
    return out;
}

std::map<std::string, std::vector<std::string>> load_groups(const fs::path& path)
{
    json data = load_json_file(path, json::object());
    std::map<std::string, std::vector<std::string>> out;
    if (!data.is_object()) return out;
    for (auto it = data.begin(); it != data.end(); ++it) {
        if (!it.value().is_array()) continue;
        std::vector<std::string> cleaned;
        for (auto& p : it.value())
            if (p.is_string()) {
                std::string s = trim(p.get<std::string>());
                if (!s.empty()) cleaned.push_back(to_lower(s));
            }
        out[to_lower(trim(it.key()))] = cleaned;
    }
    return out;
}

// ============================================================
// CONFIG
// ============================================================

static json load_config()
{
    json data = load_json_file(CONFIG_FILE, json::object());
    json cfg = DEFAULT_CONFIG;
    if (!data.is_object()) return cfg;

    if (data.contains("mode") && data["mode"].is_string())
        cfg["mode"] = trim(data["mode"].get<std::string>());
    if (data.contains("dry_run") && data["dry_run"].is_boolean())
        cfg["dry_run"] = data["dry_run"].get<bool>();
    if (data.contains("verbose_init") && data["verbose_init"].is_boolean())
        cfg["verbose_init"] = data["verbose_init"].get<bool>();

    if (data.contains("features") && data["features"].is_object())
        for (auto it = data["features"].begin(); it != data["features"].end(); ++it)
            if (it.value().is_boolean())
                cfg["features"][it.key()] = it.value();

    if (data.contains("background_apps") && data["background_apps"].is_array()) {
        json apps = json::array();
        for (auto& x : data["background_apps"])
            if (x.is_string()) apps.push_back(x);
        cfg["background_apps"] = apps;
    }

    if (data.contains("ram_cleaner") && data["ram_cleaner"].is_object()) {
        const auto& rc = data["ram_cleaner"];
        if (rc.contains("interval_sec") && rc["interval_sec"].is_number_integer())
            cfg["ram_cleaner"]["interval_sec"] = rc["interval_sec"].get<int>();
        if (rc.contains("empty_working_sets") && rc["empty_working_sets"].is_boolean())
            cfg["ram_cleaner"]["empty_working_sets"] = rc["empty_working_sets"].get<bool>();
        if (rc.contains("flush_file_cache") && rc["flush_file_cache"].is_boolean())
            cfg["ram_cleaner"]["flush_file_cache"] = rc["flush_file_cache"].get<bool>();
    }

    if (data.contains("feedback") && data["feedback"].is_object()) {
        const auto& fb = data["feedback"];
        if (fb.contains("include_specs") && fb["include_specs"].is_boolean())
            cfg["feedback"]["include_specs"] = fb["include_specs"].get<bool>();
    }

    if (data.contains("notifications") && data["notifications"].is_boolean())
        cfg["notifications"] = data["notifications"].get<bool>();

    if (data.contains("panic_hotkey") && data["panic_hotkey"].is_boolean())
        cfg["panic_hotkey"] = data["panic_hotkey"].get<bool>();

    if (data.contains("news") && data["news"].is_boolean())
        cfg["news"] = data["news"].get<bool>();

    if (data.contains("offline") && data["offline"].is_number_integer())
        cfg["offline"] = std::clamp(data["offline"].get<int>(), 0, 2);
    else if (data.contains("offline") && data["offline"].is_boolean())   // a 3.2 test build saved it as a switch
        cfg["offline"] = data["offline"].get<bool>() ? 1 : 0;

    if (data.contains("timer_resolution_ms") && data["timer_resolution_ms"].is_number())
        cfg["timer_resolution_ms"] = std::max(0.5, std::min(15.6, data["timer_resolution_ms"].get<double>()));

    // ui.cpp validates its own fields (types and ranges) when it reads them
    if (data.contains("ui") && data["ui"].is_object())
        cfg["ui"] = data["ui"];

    return cfg;
}

std::atomic<unsigned> g_presets_version{ 0 };

void refresh_runtime_config()
{
    std::lock_guard<std::mutex> lk(g_config_lock);
    g_runtime_config = load_config();
    g_presets_cache = load_presets();
    ++g_presets_version;   // the window's preset list is rebuilt only when this moves
}

json get_runtime_config()
{
    std::lock_guard<std::mutex> lk(g_config_lock);
    return g_runtime_config.is_null() ? DEFAULT_CONFIG : g_runtime_config;
}

// ============================================================
// FEATURE / MODE HELPERS
// ============================================================

std::string resolve_mode(const std::string& mode, const json& presets)
{
    std::string m = to_lower(trim(mode.empty() ? "balanced" : mode));
    if (presets.contains(m)) return m;
    return "balanced";
}

std::pair<json, std::string> get_effective_features(
    const std::string& global_mode,
    const json& config_features,
    const json& game_cfg,
    const json& presets)
{
    std::string requested = game_cfg.value("mode", global_mode);
    std::string mode_key = resolve_mode(requested, presets);

    json base = DEFAULT_PRESETS["balanced"]["features"];

    if (presets.contains(mode_key) && presets[mode_key].contains("features"))
        for (auto it = presets[mode_key]["features"].begin();
            it != presets[mode_key]["features"].end(); ++it)
            if (it.value().is_boolean()) base[it.key()] = it.value();

    // config.json "features" only carries app-level switches (auto_discovery).
    // Tweak flags come from the preset, so a stale pre-3.0 key can't override it.
    for (auto it = config_features.begin(); it != config_features.end(); ++it)
        if (it.value().is_boolean() && !base.contains(it.key())) base[it.key()] = it.value();

    for (auto it = game_cfg.begin(); it != game_cfg.end(); ++it)
        if (it.value().is_boolean() && base.contains(it.key()))
            base[it.key()] = it.value();

    return { base, mode_key };
}

// ---- tweaks this PC can't use ----
// A few tweaks only make sense on certain CPUs. Elsewhere they're blocked outright:
// feature_enabled() says no whatever the preset or the game says, and the window
// shows the switch locked with this reason (bridge::blocked_tweaks).
struct HwInfo { int cores = 0, threads = 0, numa = 1; };

static const HwInfo& hw_info()
{
    static const HwInfo info = [] {
        HwInfo h;
        h.threads = (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
        DWORD len = 0;
        GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
        std::vector<char> buf(len);
        if (len && GetLogicalProcessorInformationEx(RelationProcessorCore,
                reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len))
            for (DWORD off = 0; off < len;) {
                auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
                if (p->Relationship == RelationProcessorCore) ++h.cores;
                off += p->Size;
            }
        if (h.cores <= 0) h.cores = h.threads;
        ULONG hn = 0;
        if (GetNumaHighestNodeNumber(&hn)) h.numa = (int)hn + 1;
        return h;
    }();
    return info;
}

// The tweak table's row for a key; nullptr when it isn't a tweak
static const fw::TweakDef* find_tweak(const std::string& key)
{
    for (const fw::TweakDef& t : TWEAKS)
        if (key == t.key) return &t;
    return nullptr;
}

static std::string windows_name(int build)
{
    switch (build) {
    case 22000: return "Windows 11";
    case 22621: return "Windows 11 22H2";
    case 22631: return "Windows 11 23H2";
    case 26100: return "Windows 11 24H2";
    }
    return "Windows build " + std::to_string(build);
}

#ifdef OPTIMIZER_DEV
DevHw g_dev_hw;
#endif

// "" when the tweak can run here, otherwise a short reason for the UI. The rules are each row's
// `needs` in the tweak table; the wording is here. (Before 3.4 this was an `if` per tweak, and the
// Dev build's pretend rules were a second copy of them.)
std::string hardware_block_reason(const std::string& name)
{
    const fw::TweakDef* t = find_tweak(name);
    if (!t) return "";
    const fw::Needs& n = t->needs;
    int cores = hw_info().cores;
    int build = (int)windows_build();
    bool no_gpu = false;
#ifdef OPTIMIZER_DEV
    // Dev build: `dev hw ...` pretends this PC is weaker, to see tweaks locked and why. It can only
    // take things away, so a real session never gets a tweak the hardware can't take.
    const bool fake_cores = g_dev_hw.cores > 0 && g_dev_hw.cores < cores;
    const bool fake_build = g_dev_hw.build > 0 && g_dev_hw.build < build;
    if (fake_cores) cores = g_dev_hw.cores;
    if (fake_build) build = g_dev_hw.build;
    no_gpu = g_dev_hw.no_gpu;
#else
    const bool fake_cores = false, fake_build = false;
#endif
    auto tag = [](bool fake) { return std::string(fake ? " (pretend)" : ""); };
    if (n.cores && cores < n.cores)   // e.g. reserving cores for the game starves everything else below 8
        return "Needs " + std::to_string(n.cores) + "+ cores, you have " + std::to_string(cores) + tag(fake_cores);
    if (n.ccds && ccd_count() < n.ccds)
        return n.ccds == 2 ? std::string("Needs a CPU with two CCDs") : "Needs a CPU with " + std::to_string(n.ccds) + " CCDs";
    if (n.hybrid && !cpu_is_hybrid())
        return "Needs P-cores and E-cores";
    if (n.wifi && wifi_adapter_count() == 0)
        return "No Wi-Fi adapter";
    if (n.build && build < n.build)
        return "Needs " + windows_name(n.build) + " or newer" + tag(fake_build);
    if (n.gpus && (no_gpu || gpu_vendors().count < n.gpus))
        return (n.gpus == 2 ? std::string("Only one graphics card")
                            : "Needs " + std::to_string(n.gpus) + " graphics cards") + tag(no_gpu);
    if (n.nvidia) {
        static const bool ok = gpu_vendors().nvidia && system_dll(L"nvapi64.dll");
        if (no_gpu) return "Needs an NVIDIA graphics card" + tag(true);
        if (!ok) return gpu_vendors().amd ? "NVIDIA only. AMD: use Anti-Lag" : "Needs an NVIDIA graphics card";
    }
    return "";
}

// ============================================================
// RECOMMENDED PRESET  (built from this PC's hardware)
// ============================================================
// A read-only built-in preset made for the PC it runs on: Balanced, adjusted for the CPU,
// RAM, laptop or desktop, graphics cards, Windows build and system drive. Each change has a
// one-line reason the Tweaks page shows, so people can see why instead of turning
// everything on. New installs start on it. Hardware blocks still apply on top.
static bool system_drive_is_ssd(bool& ssd)
{
    wchar_t win[MAX_PATH]{};
    if (!GetWindowsDirectoryW(win, MAX_PATH)) return false;
    const std::wstring vol = std::wstring(L"\\\\.\\") + win[0] + L":";
    HANDLE h = CreateFileW(vol.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    STORAGE_PROPERTY_QUERY q{};
    q.PropertyId = StorageDeviceSeekPenaltyProperty;
    q.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR d{};
    DWORD bytes = 0;
    const bool ok = DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof(q), &d, sizeof(d), &bytes, nullptr) && bytes >= sizeof(d);
    CloseHandle(h);
    if (ok) ssd = !d.IncursSeekPenalty;
    return ok;
}

static bool has_battery()
{
    SYSTEM_POWER_STATUS s{};
    return GetSystemPowerStatus(&s) && s.BatteryFlag != 128 && s.BatteryFlag != 255;   // 128: no battery, 255: unknown
}

static const RecommendedInfo& recommended_compute()
{
    static const RecommendedInfo info = [] {
        RecommendedInfo r;
        json f = DEFAULT_PRESETS["balanced"]["features"];
        auto set = [&](const char* key, bool on, const std::string& why) {
            if (!f.contains(key)) return;
            f[key] = on;
            if (!why.empty()) r.reasons.push_back(why);
        };
        const HwInfo& h = hw_info();
        MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms); GlobalMemoryStatusEx(&ms);
        const int ram_gb = (int)((ms.ullTotalPhys + (512ull << 20)) >> 30);   // rounded: 15.9 reads as 16
        const std::string cpu = to_lower(get_cpu_name());
        const bool amd = cpu.find("amd") != std::string::npos || cpu.find("ryzen") != std::string::npos;
        const bool hybrid = cpu_is_hybrid();
        const bool laptop = has_battery();
        const GpuVendors& g = gpu_vendors();
        bool ssd = true;
        const bool drive_known = system_drive_is_ssd(ssd);

        r.summary = std::to_string(h.cores) + " cores / " + std::to_string(h.threads) + " threads, " + std::to_string(ram_gb) +
                    " GB of RAM" + (laptop ? ", a laptop" : ", a desktop") + (drive_known ? (ssd ? ", an SSD" : ", a hard drive") : "");

        // ---- memory ----
        set("ram_cleaner", false, "");
        set("standby_cleaner", false, "");
        if (ram_gb >= 16) {
            set("working_set_trim", false, "");
        }
        else {
            set("working_set_trim", true, "With " + std::to_string(ram_gb) + " GB, background apps give memory back once the game has loaded.");
            set("memory_priority", true, "");
            set("close_apps", true, "");
        }
        r.reasons.push_back("Memory cleaners stay off: they make the game load its files again, which causes stutter.");

        // ---- CPU ----
        if (h.threads >= 12)
            set("background_affinity_isolation", true, std::to_string(h.threads) + " threads: background apps move off the cores the game uses.");
        else
            set("background_affinity_isolation", false, std::to_string(h.threads) + " threads: background apps keep every core, so they don't crowd the game.");
        set("cpu_set_isolation", false, "");
        if (amd) {
            set("cstate_disable", false, "Ryzen boosts higher when idle cores can sleep, so C-states stay on.");
            if (ccd_count() >= 2) set("numa_affinity", true, "Two CCDs: the game stays on the faster one (the 3D V-Cache one when there is one).");
        }
        else set("cstate_disable", false, "");
        if (hybrid) set("hybrid_pcores", true, "P-cores and E-cores: the game gets the P-cores, background apps the E-cores.");

        // ---- laptop or desktop ----
        if (laptop) {
            set("force_boost", false, "A laptop: max boost stays off, so it doesn't heat up and throttle.");
            set("pcie_power_disable", false, "");
            set("usb_power_disable", false, "");
        }
        else set("pcie_power_disable", true, "");
        if (wifi_adapter_count() > 0) set("wifi_scan_disable", true, "Wi-Fi: background network scans pause while you play, which removes ping spikes.");

        // ---- graphics and Windows ----
        set("gpu_low_latency", g.nvidia, g.nvidia ? "NVIDIA card: Low Latency mode is on for your games." : "");
        if (g.count >= 2) set("gpu_preference", true, "Two graphics cards: games run on the faster one.");
        if (windows_build() >= 22621) set("windowed_flip", true, "");

        // ---- system drive ----
        if (drive_known && !ssd)
            set("prefetch_disable", false, "Windows is on a hard drive: prefetching stays on, so games load faster.");

        r.features = f;
        return r;
    }();
    return info;
}

json recommended_features() { return recommended_compute().features; }
const RecommendedInfo& recommended_info() { return recommended_compute(); }

bool feature_enabled(const std::string& name,
    const json& effective,
    const json& game_cfg)
{
    if (!hardware_block_reason(name).empty()) return false;   // not for this PC, whatever the settings say
    if (game_cfg.contains(name) && game_cfg[name].is_boolean())
        return game_cfg[name].get<bool>();
    if (effective.contains(name) && effective[name].is_boolean())
        return effective[name].get<bool>();
    return true;
}

// ---- Custom presets ----
// safe / balanced / aggressive are built in and never edited by the app.
// Anything else in presets.json is a user preset: {"name", "description",
// "features"}; its key is what config "mode" and games.json "mode" point at.

bool is_builtin_preset(const std::string& key)
{
    return key == "recommended" || key == "safe" || key == "balanced" || key == "aggressive";
}

// Every tweak a preset controls (the built-in balanced preset lists them all)
std::vector<std::string> preset_feature_keys()
{
    std::vector<std::string> keys;
    for (auto it = DEFAULT_PRESETS["balanced"]["features"].begin();
        it != DEFAULT_PRESETS["balanced"]["features"].end(); ++it)
        keys.push_back(it.key());
    return keys;
}

// A preset's full flag set: balanced defaults, overlaid with what the preset sets
json preset_features_full(const json& presets, const std::string& key)
{
    json f = DEFAULT_PRESETS["balanced"]["features"];
    if (presets.contains(key) && presets[key].contains("features") && presets[key]["features"].is_object())
        for (auto it = presets[key]["features"].begin(); it != presets[key]["features"].end(); ++it)
            if (it.value().is_boolean() && f.contains(it.key())) f[it.key()] = it.value();
    return f;
}

std::string preset_display_name(const json& presets, const std::string& key)
{
    if (key == "safe") return "Safe";
    if (key == "balanced") return "Balanced";
    if (key == "aggressive") return "Aggressive";
    if (key == "recommended") return "Recommended";
    if (presets.contains(key) && presets[key].contains("name") && presets[key]["name"].is_string())
        return presets[key]["name"].get<std::string>();
    return key;
}

// "My Streaming Setup!" -> "my-streaming-setup", made unique against presets
std::string make_preset_key(const std::string& name, const json& presets)
{
    std::string slug;
    for (char c : to_lower(trim(name))) {
        if (isalnum((unsigned char)c)) slug += c;
        else if ((c == ' ' || c == '-' || c == '_') && !slug.empty() && slug.back() != '-') slug += '-';
    }
    while (!slug.empty() && slug.back() == '-') slug.pop_back();
    if (slug.empty()) slug = "preset";
    std::string key = slug;
    for (int n = 2; is_builtin_preset(key) || presets.contains(key); ++n)
        key = slug + "-" + std::to_string(n);
    return key;
}

// Tweak flags saved by an older version (a user preset's features, a game's overrides in
// games.json, an imported .optpreset), brought up to 3.4 without changing what they do:
// - "cpu_advanced" (Advanced CPU tuning) is gone. It was a master switch over five tweaks, so
//   where it was off, those five are turned off.
// - "performance_plan" is new. Priority boost used to switch the plan too, so a set without it
//   gets Priority boost's value.
// - "memory_compression_disable" is gone from sessions (it never took effect before a restart):
//   dropped. Memory compression is still under Always on.
// Returns whether anything changed.
static const char* const CPU_ADVANCED_FIVE[] = { "cstate_disable", "force_boost", "cpu_set_isolation", "smt_optimize", "prefetch_disable" };

bool upgrade_tweak_flags(json& flags)
{
    if (!flags.is_object()) return false;
    bool changed = false;
    if (flags.contains("memory_compression_disable")) {
        flags.erase("memory_compression_disable");
        changed = true;
    }
    if (flags.contains("cpu_advanced")) {
        if (flags["cpu_advanced"].is_boolean() && !flags["cpu_advanced"].get<bool>())
            for (const char* k : CPU_ADVANCED_FIVE) flags[k] = false;
        flags.erase("cpu_advanced");
        changed = true;
    }
    if (!flags.contains("performance_plan") && flags.contains("priority_boost") && flags["priority_boost"].is_boolean()) {
        flags["performance_plan"] = flags["priority_boost"];
        changed = true;
    }
    return changed;
}

// Once at startup: every user preset and every game's overrides, through upgrade_tweak_flags.
// Built-in presets aren't touched (they always come from the tweak table).
void migrate_tweak_flags()
{
    json presets = load_json_file(PRESETS_FILE, json::object());
    bool changed = false;
    if (presets.is_object())
        for (auto it = presets.begin(); it != presets.end(); ++it)
            if (!is_builtin_preset(it.key()) && it.value().is_object() && it.value().contains("features"))
                changed |= upgrade_tweak_flags(it.value()["features"]);
    if (changed) {
        save_json_file(PRESETS_FILE, presets);
        log_msg("[PRESETS] Your presets were updated for 3.4 (Advanced CPU tuning is gone, the power plan is its own tweak)");
    }

    json games = load_json_file(GAMES_FILE, json::object());
    changed = false;
    if (games.is_object())
        for (auto it = games.begin(); it != games.end(); ++it)
            if (it.value().is_object()) changed |= upgrade_tweak_flags(it.value());
    if (changed) save_json_file(GAMES_FILE, games);
}

// Before 3.0 the tweak flags lived in config.json "features" and silently
// overrode the preset, so the mode switch didn't change anything. Move them
// out once: a customized set becomes a "My tweaks" preset (and stays active),
// an untouched default set is simply dropped so the chosen mode takes effect.
void migrate_config_features_to_preset()
{
    json raw = load_json_file(CONFIG_FILE, json::object());
    if (!raw.is_object() || !raw.contains("features") || !raw["features"].is_object()) return;
    const json defaults = DEFAULT_PRESETS["balanced"]["features"];
    json tweaks = json::object();
    for (auto it = raw["features"].begin(); it != raw["features"].end(); ++it)
        if (defaults.contains(it.key()) && it.value().is_boolean()) tweaks[it.key()] = it.value();
    if (tweaks.empty()) return;

    bool customized = false;
    for (auto it = tweaks.begin(); it != tweaks.end(); ++it)
        if (it.value() != defaults[it.key()]) { customized = true; break; }

    if (customized) {
        json file = load_json_file(PRESETS_FILE, DEFAULT_PRESETS);
        if (!file.is_object()) file = DEFAULT_PRESETS;
        json full = defaults;
        for (auto it = tweaks.begin(); it != tweaks.end(); ++it) full[it.key()] = it.value();
        const std::string key = make_preset_key("My tweaks", load_presets());
        file[key] = { {"name", "My tweaks"}, {"description", "Your tweak choices from before 3.0"},
                      {"features", full}, {"locked", json::array()} };
        save_json_file(PRESETS_FILE, file);
        raw["mode"] = key;
        log_msg("[PRESETS] Moved your customized tweaks into a new preset, \"My tweaks\"");
    }
    for (auto it = tweaks.begin(); it != tweaks.end(); ++it) raw["features"].erase(it.key());
    save_json_file(CONFIG_FILE, raw);
}

// ============================================================
// WHITELIST
// ============================================================
void whitelist_cmd(const std::vector<std::string>& args)
{
    if (args.empty()) {
        // Show current whitelist
        json nask = load_json_file(NEVER_ASK_FILE, json::array());
        if (!nask.is_array() || nask.empty()) {
            log_msg("[WHITELIST] Empty, no apps are whitelisted from detection");
            return;
        }
        log_msg("[WHITELIST] Apps excluded from auto-detection:");
        for (auto& v : nask)
            if (v.is_string()) log_msg("  " + v.get<std::string>());
        return;
    }
    std::string sub = to_lower(args[0]);
    if (args.size() < 2 && (sub == "add" || sub == "remove")) {
        log_msg("[WHITELIST] Usage: whitelist add <app.exe>");
        log_msg("[WHITELIST]        whitelist remove <app.exe>");
        return;
    }
    if (sub == "add") {
        std::string app = to_lower(args[1]);
        g_never_ask.insert(app);
        save_never_ask(g_never_ask);
        log_msg("[WHITELIST] Added: " + app + " (will never be suggested by detection)");
    }
    else if (sub == "remove") {
        std::string app = to_lower(args[1]);
        g_never_ask.erase(app);
        save_never_ask(g_never_ask);
        log_msg("[WHITELIST] Removed: " + app);
    }
    else {
        log_msg("[WHITELIST] Usage: whitelist / whitelist add <app.exe> / whitelist remove <app.exe>");
    }
}
