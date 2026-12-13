// tweaks.cpp: The app's store of originals, and what each tweak that changes settings changes.
#include "pch.h"
#include "engine.h"

// ============================================================
// FINDING WHAT TO CHANGE
// ============================================================
// A tweak's row (text, presets, hardware) is in shared/tweak_defs.h; the changes it makes are in
// tweak_changes() at the end of this file, under the same key. The store notes what each change
// replaces and puts it back, so a tweak never has restore code of its own.

static const wchar_t* GAMEDVR_KEY = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\GameDVR";
static const wchar_t* GAMECONFIG_KEY = L"System\\GameConfigStore";
static const wchar_t* USB_PARAMS_KEY = L"SYSTEM\\CurrentControlSet\\Services\\USB\\Parameters";
static const wchar_t* HID_CLASS_KEY = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4D36E96B-E325-11CE-BFC1-08002BE10318}";
static const wchar_t* PREFETCH_KEY = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Memory Management\\PrefetchParameters";
static const wchar_t* AUDIO_KEY = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Audio";
static const wchar_t* GAMES_TASK_KEY = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile\\Tasks\\Games";

// Priority classes in order, lowest first (their numeric values aren't ordered)
static int prio_rank(DWORD cls)
{
    switch (cls) {
    case IDLE_PRIORITY_CLASS: return 0;
    case BELOW_NORMAL_PRIORITY_CLASS: return 1;
    case ABOVE_NORMAL_PRIORITY_CLASS: return 3;
    case HIGH_PRIORITY_CLASS: return 4;
    case REALTIME_PRIORITY_CLASS: return 5;
    default: return 2;   // NORMAL
    }
}

// Can Optimizer change this process at all? (protected processes can be read but not changed)
static bool changeable(DWORD pid, DWORD access = PROCESS_SET_INFORMATION)
{
    HANDLE h = OpenProcess(access, FALSE, pid);
    if (!h) return false;
    CloseHandle(h);
    return true;
}

static std::set<std::string> lower_set(const std::vector<std::string>& names)
{
    std::set<std::string> s;
    for (const auto& n : names) s.insert(to_lower(n));
    return s;
}

// Every running process with one of these (lowercase) names whose priority would move the
// intended way: raised to `cls` only if it's below it, lowered only if it's above. (Before 3.4
// the GPU boost set dwm.exe to Above normal, which lowered it.) Processes Optimizer can't
// change (protected ones, the System process) are left alone.
static std::vector<fw::Change> priority_changes(const std::set<std::string>& names, DWORD cls, bool raise,
                                                const std::set<DWORD>* only = nullptr)   // only these PIDs, when given
{
    std::vector<fw::Change> out;
    for (const ProcessInfo& p : enumerate_processes()) {
        if (!names.count(to_lower(p.name))) continue;
        if (only && !only->count(p.pid)) continue;
        fw::Change c = fw::Change::priority(p.pid, to_wide(p.name), cls);
        fw::Value now;
        DWORD cur = 0;
        if (!fw::resolve(c) || !fw::read(c, now) || now.data.size() != sizeof(cur) || !changeable(p.pid)) continue;
        memcpy(&cur, now.data.data(), sizeof(cur));
        if (raise ? prio_rank(cur) < prio_rank(cls) : prio_rank(cur) > prio_rank(cls)) out.push_back(c);
    }
    return out;
}

// The svchost.exe processes running Windows' network services, by asking the service manager
// which process each one is in: DNS, DHCP, network status and profiles, the network store, Wi-Fi
// and the connection manager. (Before 3.4 the network tweak raised every svchost.exe, 80 to 90 of
// them, so Windows Update, Search and telemetry got ahead of your other apps during a game.) On
// PCs with little RAM Windows groups several services into one svchost; that process is raised
// whole, as before.
static std::set<DWORD> network_service_pids()
{
    static const wchar_t* const NET_SERVICES[] = { L"Dnscache", L"Dhcp", L"NlaSvc", L"netprofm", L"nsi", L"WlanSvc", L"Wcmsvc" };
    std::set<DWORD> out;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return out;
    for (const wchar_t* name : NET_SERVICES)
        if (SC_HANDLE s = OpenServiceW(scm, name, SERVICE_QUERY_STATUS)) {
            SERVICE_STATUS_PROCESS sp{};
            DWORD need = 0;
            if (QueryServiceStatusEx(s, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&sp), sizeof(sp), &need) &&
                sp.dwCurrentState == SERVICE_RUNNING && sp.dwProcessId)
                out.insert(sp.dwProcessId);
            CloseServiceHandle(s);
        }
    CloseServiceHandle(scm);
    return out;
}

// Each HID device's key (mice, keyboards, controllers), as Windows lists them right now
static std::vector<std::wstring> hid_device_keys()
{
    std::vector<std::wstring> out;
    HKEY key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, HID_CLASS_KEY, 0, KEY_READ, &key) != ERROR_SUCCESS) return out;
    wchar_t sub[256];
    for (DWORD i = 0;; ++i) {
        DWORD n = 256;
        if (RegEnumKeyExW(key, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (wcsncmp(sub, L"Properties", 10) != 0) out.push_back(std::wstring(HID_CLASS_KEY) + L"\\" + sub);
    }
    RegCloseKey(key);
    return out;
}

// Every fixed drive whose write cache can be read (the others are left alone)
static std::vector<std::wstring> cache_drives()
{
    std::vector<std::wstring> out;
    const DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        wchar_t dev[8];
        _snwprintf_s(dev, 8, _TRUNCATE, L"\\\\.\\%c:", L'A' + i);
        fw::Value v;
        if (fw::read(fw::Change::disk_write_cache(dev, true), v)) out.push_back(dev);
    }
    return out;
}

// ============================================================
// THE STORE
// ============================================================

// The engine's own kinds of change (the ones only Windows' WMI, netsh or a graphics driver can
// make): registered before the store is first read, so originals a crashed run left are put back too
void engine_kinds_init()
{
    static std::once_flag once;
    std::call_once(once, [] {
        register_mmagent_kind();
        register_defender_kind();
        register_netsh_kind();
        register_radeon_kind();
        register_nvidia_kind();
    });
}

// The app's one store of originals (only one may exist per file), in the folder only administrators
// can change (prepare_safe_dir): what it holds is written into Windows as it is.
// Made on first use, after init_paths.
fw::Store& originals()
{
    static fw::Store& store = []() -> fw::Store& {
        engine_kinds_init();
        static fw::Store s(ORIGINALS_FILE);
        return s;
    }();
    return store;
}

std::wstring value_text(const fw::Value& v)
{
    if (!v.exists || (v.type != REG_SZ && v.type != REG_EXPAND_SZ) || v.data.size() < sizeof(wchar_t)) return L"";
    std::wstring s(reinterpret_cast<const wchar_t*>(v.data.data()), v.data.size() / sizeof(wchar_t));
    while (!s.empty() && s.back() == L'\0') s.pop_back();
    return s;
}

static void log_taken(const std::string& key, const fw::Result& r)
{
    const int changed = r.done - r.already;
    log_msg("[TWEAK] " + key + ": " +
            (changed || r.failed ? std::to_string(changed) + " setting(s) changed" : std::string("nothing needed changing")) +
            (r.already ? " (" + std::to_string(r.already) + " already set)" : std::string()) +
            (r.failed ? ", " + std::to_string(r.failed) + " couldn't be (left as they were)" : std::string()));
    for (size_t i = 0; i < r.problems.size() && i < 5; ++i) log_msg("[TWEAK]   " + r.problems[i]);
}

// Makes these tweaks' changes, with one write to disk for all of them. Some can have nothing to
// change on this PC (no matching processes, no USB devices).
void take_tweaks(const std::vector<std::string>& keys, fw::Lifetime life, const TweakCtx& ctx)
{
    std::vector<fw::Store::Request> requests;
    for (const std::string& key : keys) {
        std::vector<fw::Change> ch = tweak_changes(key, ctx);
        if (ch.empty()) log_msg("[TWEAK] " + key + ": nothing to change on this PC right now");
        else requests.push_back({ key, std::move(ch) });
    }
    if (requests.empty()) return;
    std::vector<std::string> took;
    for (const auto& r : requests) took.push_back(r.who);
    const std::vector<fw::Result> results = originals().take(life, std::move(requests));
    for (size_t i = 0; i < took.size(); ++i) log_taken(took[i], results[i]);
}

// Lets go of every tweak with a lifetime in `mask`; settings nobody holds any more go back.
void release_tweaks(unsigned mask)
{
    const fw::Result r = originals().release(mask);
    if (r.done || r.failed)
        log_msg("[RESTORE] " + std::to_string(r.done) + " setting(s) put back" +
                (r.failed ? ", " + std::to_string(r.failed) + " didn't go back yet (tried again later)" : std::string()));
}

void release_tweak(const std::string& who, unsigned mask)
{
    const fw::Result r = originals().release(mask, who);
    if (r.failed) log_msg("[RESTORE] " + who + ": " + std::to_string(r.failed) + " setting(s) didn't go back yet (tried again later)");
}

// Does Windows hold every one of this tweak's values right now? (reads Windows, not the store)
bool tweak_applied(const std::string& key)
{
    std::vector<fw::Change> ch = tweak_changes(key);
    if (ch.empty()) return false;
    for (fw::Change& c : ch)
        if (!fw::resolve(c) || !fw::is_applied(c)) return false;
    return true;
}

// What's still changed and why, one line each ("dev state", the Dev page, verification)
std::vector<std::string> originals_lines(unsigned mask)
{
    std::vector<std::string> out;
    for (const fw::Entry& e : originals().entries()) {
        std::string who;
        bool wanted = e.owners.empty();   // owner-less: a put-back that failed
        for (const fw::Owner& o : e.owners) {
            if (o.life & mask) wanted = true;
            who += (who.empty() ? "" : ", ") + o.who;
        }
        if (wanted) out.push_back(e.id + (who.empty() ? " (didn't go back)" : " (" + who + ")"));
    }
    return out;
}

// ============================================================
// ORIGINALS FROM BEFORE 3.4
// ============================================================
// Until 3.4 a session kept its originals in restore_notes.json, one note per setting. If 3.3 (or
// older) crashed, they're still there: once, at the first start, they move into the store, and then
// go back the way everything else does.

// Those versions' files sat in AppData, where any program could write them, so they aren't trusted to
// name just any setting: only the ones those versions changed, with the kind of value that goes there.
bool old_reg_ok(HKEY root, const std::wstring& key, const std::wstring& name, const fw::Value& v)
{
    struct Known { HKEY root; const wchar_t* key; bool sub; const wchar_t* name; };   // sub: in any key right under this one
    static const wchar_t* NIC = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}";
    static const wchar_t* GPU = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e968-e325-11ce-bfc1-08002be10318}";
    static const wchar_t* TCP = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces";
    static const Known KNOWN[] = {
        { HKEY_CURRENT_USER,  GAMEDVR_KEY, false, L"AppCaptureEnabled" },
        { HKEY_CURRENT_USER,  GAMECONFIG_KEY, false, L"GameDVR_Enabled" },
        { HKEY_CURRENT_USER,  AUDIO_KEY, false, L"DisableSpatialAudioWithCommsMode" },
        { HKEY_LOCAL_MACHINE, GAMES_TASK_KEY, false, L"GPU Priority" },
        { HKEY_LOCAL_MACHINE, GAMES_TASK_KEY, false, L"Priority" },
        { HKEY_LOCAL_MACHINE, PREFETCH_KEY, false, L"EnablePrefetcher" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Psched", false, L"NonBestEffortLimit" },
        { HKEY_LOCAL_MACHINE, USB_PARAMS_KEY, false, L"DisableSelectiveSuspend" },
        { HKEY_LOCAL_MACHINE, HID_CLASS_KEY, true, L"EnhancedPowerManagementEnabled" },
        { HKEY_LOCAL_MACHINE, TCP, true, L"TcpAckFrequency" },
        { HKEY_LOCAL_MACHINE, TCP, true, L"TCPNoDelay" },
        { HKEY_LOCAL_MACHINE, NIC, true, L"PnPCapabilities" },
        { HKEY_LOCAL_MACHINE, GPU, true, L"PerfLevelSrc" },   // 3.1's GPU power mode
        { HKEY_LOCAL_MACHINE, GPU, true, L"PowerMizerLevel" },
        { HKEY_LOCAL_MACHINE, GPU, true, L"EnableUlps" },
    };
    if (v.exists && (v.type != REG_DWORD || v.data.size() != sizeof(DWORD))) return false;
    for (const Known& k : KNOWN) {
        if (root != k.root || _wcsicmp(name.c_str(), k.name) != 0) continue;
        const size_t n = wcslen(k.key);
        if (_wcsnicmp(key.c_str(), k.key, n) != 0) continue;
        if (k.sub ? key.size() > n + 1 && key[n] == L'\\' && key.find(L'\\', n + 1) == std::wstring::npos : key.size() == n) return true;
    }
    return false;
}

// The power settings those versions changed
static bool old_power_ok(const GUID& sub, const GUID& setting)
{
    if (sub == PWR_SUB_PCIEXPRESS) return setting == PWR_ASPM;
    if (sub != PWR_SUB_PROCESSOR) return false;
    for (const GUID* g : { &PWR_CPMINCORES, &PWR_PROCTHROTTLEMIN, &PWR_IDLEDISABLE, &PWR_PERFBOOSTMODE, &PWR_PERFBOOSTPOL,
                           &PWR_PERFEPP, &PWR_IDLEDEMOTE, &PWR_IDLEPROMOTE })
        if (setting == *g) return true;
    return false;
}

static std::vector<std::pair<fw::Change, fw::Value>> read_old_notes(const json& notes)
{
    using fw::Change;
    using fw::Value;
    std::vector<std::pair<Change, Value>> out;
    auto add = [&](Change c, Value original) { out.push_back({ std::move(c), std::move(original) }); };
    auto guid = [](const std::string& s) { GUID g{}; return SUCCEEDED(IIDFromString(to_wide(s).c_str(), &g)) ? g : GUID{}; };
    auto text_or_none = [](const json& j) { return j.is_string() ? Value::text(to_wide(j.get<std::string>())) : Value::none(); };
    auto after = [](const std::string& k, const char* prefix) { return k.rfind(prefix, 0) == 0 ? k.substr(strlen(prefix)) : std::string(); };

    // The plan first: the store puts back newest first, so it goes back last, after the values in it
    if (notes.contains("power_plan") && notes["power_plan"].is_string())
        if (const GUID g = guid(notes["power_plan"].get<std::string>()); g != GUID{})
            add(Change::power_plan(g), Value::bytes(REG_BINARY, &g, sizeof(g)));

    for (auto it = notes.begin(); it != notes.end(); ++it) {
        const std::string& k = it.key();
        const json& v = it.value();
        try {
            if (const std::string id = after(k, "reg:"); !id.empty()) {   // reg:<tag>:HKLM\<key>|<name>
                HKEY root = nullptr;
                std::wstring key, name;
                const size_t colon = id.find(':');
                if (colon == std::string::npos || !reg_path_parse(id.substr(colon + 1), root, key, name)) continue;
                if (old_reg_ok(root, key, name, snapshot_value(v))) add(Change::reg_delete(root, key, name), snapshot_value(v));
                else log_msg("[RECOVER] Skipped a note about a setting Optimizer never changed: " + k);
            }
            else if (k.rfind("power|", 0) == 0) {   // power|<plan>|<group>|<setting>
                const std::vector<std::string> p = str_split(k, '|');
                if (p.size() != 4) continue;
                Change c = Change::power_ac(guid(p[2]), guid(p[3]), 0);
                c.plan = guid(p[1]);
                if (c.plan != GUID{} && old_power_ok(guid(p[2]), guid(p[3]))) add(c, Value::dword(v.get<DWORD>()));
            }
            else if (const std::string id = after(k, "prio:"); !id.empty()) {   // prio:<tag>:<pid> = [started, class]
                Change c = Change::priority((DWORD)std::stoul(id.substr(id.find(':') + 1)), L"", 0);
                c.started = v.at(0).get<uint64_t>();
                if (c.started) add(c, Value::dword(v.at(1).get<DWORD>()));
            }
            else if (k == "memory_priority") {   // [[pid, started, priority], ...]
                for (const json& e : v) {
                    Change c = Change::mem_priority(e.at(0).get<DWORD>(), L"", 0);
                    c.started = e.at(1).get<uint64_t>();
                    if (c.started) add(c, Value::dword(e.at(2).get<DWORD>()));
                }
            }
            else if (k == "services") {   // the ones that were running; only services a session ever paused
                for (const json& e : v) {
                    const std::wstring name = to_wide(e.get<std::string>());
                    if (name == L"Spooler" ||   // on the list until 3.3
                        std::find(SUSPENDABLE_SERVICES.begin(), SUSPENDABLE_SERVICES.end(), name) != SUSPENDABLE_SERVICES.end())
                        add(Change::service_running(name, false), Value::dword(1));
                }
            }
            else if (k == "visual_effects") {   // [window animations, animations inside windows]
                add(Change::spi_setting(fw::Spi::MinAnimate, 0, false), Value::dword(v.at(0).get<DWORD>()));
                add(Change::spi_setting(fw::Spi::ClientAreaAnimation, 0, false), Value::dword(v.at(1).get<bool>() ? 1 : 0));
            }
            else if (k == "disk_cache") for (const json& d : v) add(Change::disk_write_cache(to_wide(d.get<std::string>()), true), Value::dword(0));
            else if (k == "net_ecn") add(Change::custom("netsh", L"ecncapability", L"", Value::none()), Value::text(to_wide(v.get<std::string>())));
            else if (k == "net_rss") add(Change::custom("netsh", L"rss", L"", Value::none()), Value::text(to_wide(v.get<std::string>())));
            else if (k == "net_autotuning") add(Change::custom("netsh", L"autotuninglevel", L"", Value::none()), Value::text(to_wide(v.get<std::string>())));
            else if (k == "defender_exclusion") add(Change::custom("defender", to_wide(v.get<std::string>()), L"", Value::none()), Value::dword(0));
            else if (k == "memory_compression") add(Change::custom("mmagent", L"compression", L"", Value::none()), Value::dword(1));
            else if (k == "amd_antilag") for (const json& id : v) add(Change::custom("radeon_antilag", std::to_wstring(id.get<int>()), L"", Value::none()), Value::dword(0));
            // game launch settings
            else if (const std::string path = after(k, "dxpref:"); !path.empty()) add(Change::reg_delete(HKEY_CURRENT_USER, DXPREF_KEY, to_wide(path)), text_or_none(v.value("orig", json())));
            else if (const std::string path = after(k, "fso:"); !path.empty()) add(Change::reg_delete(HKEY_CURRENT_USER, LAYERS_KEY, to_wide(path)), text_or_none(v.value("orig", json())));
            else if (const std::string exe = after(k, "nvllm:"); !exe.empty())
                add(Change::custom("nvdrs_llm", to_wide(exe), L"", Value::none()), v.is_number() ? Value::dword(v.get<DWORD>()) : Value::none());
        }
        catch (...) { log_msg("[RECOVER] An older version's note can't be read, skipped: " + k); }
    }

    // A session's QoS policies had no note: any still there is a crashed one's
    HKEY qos;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, DSCP_POLICY_KEY, 0, KEY_READ, &qos) == ERROR_SUCCESS) {
        wchar_t name[256];
        for (DWORD i = 0, n = 256; RegEnumKeyExW(qos, i, name, &n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, n = 256)
            if (std::wstring(name).rfind(DSCP_POLICY_PREFIX, 0) == 0)
                add(Change::reg_key(HKEY_LOCAL_MACHINE, std::wstring(DSCP_POLICY_KEY) + L"\\" + name, true), Value::dword(0));
        RegCloseKey(qos);
    }
    return out;
}

// Once, at the first start after updating from 3.3 or older (every one of those leaves the file, empty
// after a clean exit), and before anything else uses the store. The file goes last: if this is cut
// short, the next start does it again.
void adopt_old_notes()
{
    std::error_code ec;
#ifdef OPTIMIZER_DEV
    // Test builds of 3.4 kept the store in AppData. No release did, so a release never looks for one there.
    if (const fs::path was = APPDATA_DIR / "originals.json"; fs::exists(was, ec) && !fs::exists(ORIGINALS_FILE, ec)) {
        if (fs::copy_file(was, ORIGINALS_FILE, ec)) { fs::remove(was, ec); log_msg("[DEV] originals.json moved to " + to_narrow(SAFE_DIR.wstring())); }
    }
#endif
    if (!fs::exists(NOTES_FILE, ec)) return;
    const json notes = load_json_file(NOTES_FILE, json::object());
    if (notes.is_object()) {
        const auto old = read_old_notes(notes);
        if (!old.empty()) {
            log_msg("[RECOVER] An older version of Optimizer left " + std::to_string(old.size()) + " setting(s) changed. Putting them back...");
            const bool saved = originals().adopt("before_3.4", fw::Session, old).done > 0;
            release_tweaks(fw::Session);
            nvdrs_close();   // saves what went back into NVIDIA's profiles
            if (!saved && !originals().empty()) {   // the disk can't be written, and some didn't go back: only the old file has them
                log_msg("[WARN] [RECOVER] Some didn't go back yet (tried again at the next start)");
                return;
            }
        }
        if (notes.contains("wifi_scan")) restore_wifi_scanning(true);
        if (notes.contains("dynamic_tick")) {   // a boot setting 3.2 and older changed
            run_system_tool(L"bcdedit /set disabledynamictick no");
            g_restart_pending = true;
            log_msg("[RECOVER] Dynamic tick put back (takes effect after a restart)");
        }
    }
    fs::remove(NOTES_FILE, ec);
}

// ============================================================
// WHAT EACH TWEAK CHANGES
// ============================================================
// One block per tweak whose row says How::Store, worked out when it's called: the devices plugged
// in now, the processes running now, the power plan in use.

std::vector<fw::Change> tweak_changes(const std::string& key, const TweakCtx& ctx)
{
    using fw::Change;
    // ---- power plan and its values ----
    if (key == "performance_plan") {   // Ultimate Performance (High performance where Ultimate isn't installed)
        GUID* cur = nullptr;
        if (PowerGetActiveScheme(nullptr, &cur) != ERROR_SUCCESS || !cur) return {};
        const GUID active = *cur;
        LocalFree(cur);
        if (active == PWR_SCHEME_ULTIMATE || active == PWR_SCHEME_HIGH) return {};   // already on one
        const GUID want = performance_plan_target();
        if (want == GUID{}) return {};
        return { Change::power_plan(want) };
    }
    if (key == "cpu_unpark")        // minimum cores unparked and minimum processor state to 100% on the active plan
        return { Change::power_ac(PWR_SUB_PROCESSOR, PWR_CPMINCORES, 100),
                 Change::power_ac(PWR_SUB_PROCESSOR, PWR_PROCTHROTTLEMIN, 100) };
    if (key == "cstate_disable")    // "processor idle disable": no deep idle states
        return { Change::power_ac(PWR_SUB_PROCESSOR, PWR_IDLEDISABLE, 1) };
    if (key == "force_boost")       // boost mode aggressive, boost policy 100%, energy / performance preference 0
        return { Change::power_ac(PWR_SUB_PROCESSOR, PWR_PERFBOOSTMODE, 2),
                 Change::power_ac(PWR_SUB_PROCESSOR, PWR_PERFBOOSTPOL, 100),
                 Change::power_ac(PWR_SUB_PROCESSOR, PWR_PERFEPP, 0) };
    if (key == "smt_optimize")      // idle demote / promote thresholds to 0: cores don't drop into sleep as eagerly
        return { Change::power_ac(PWR_SUB_PROCESSOR, PWR_IDLEDEMOTE, 0),
                 Change::power_ac(PWR_SUB_PROCESSOR, PWR_IDLEPROMOTE, 0) };
    if (key == "pcie_power_disable")   // PCIe link state power management off
        return { Change::power_ac(PWR_SUB_PCIEXPRESS, PWR_ASPM, 0) };

    // ---- registry ----
    if (key == "gamebar_disable")   // Game DVR capture hooks off
        return { Change::reg_dword(HKEY_CURRENT_USER, GAMEDVR_KEY, L"AppCaptureEnabled", 0),
                 Change::reg_dword(HKEY_CURRENT_USER, GAMECONFIG_KEY, L"GameDVR_Enabled", 0) };
    if (key == "usb_power_disable") {  // USB selective suspend off, and power management off on every HID device there is now
        std::vector<Change> ch = { Change::reg_dword(HKEY_LOCAL_MACHINE, USB_PARAMS_KEY, L"DisableSelectiveSuspend", 1) };
        for (auto& k : hid_device_keys()) ch.push_back(Change::reg_dword(HKEY_LOCAL_MACHINE, k, L"EnhancedPowerManagementEnabled", 0));
        return ch;
    }
    if (key == "prefetch_disable")     // the prefetcher off for the session
        return { Change::reg_dword(HKEY_LOCAL_MACHINE, PREFETCH_KEY, L"EnablePrefetcher", 0) };
    if (key == "disk_write_cache") {   // write caching on, on every fixed drive
        std::vector<Change> ch;
        for (auto& d : cache_drives()) ch.push_back(Change::disk_write_cache(d, true));
        return ch;
    }
    if (key == "net_advanced") return net_advanced_changes(ctx.game_exe);   // ECN, RSS, QoS reserve, DSCP
    if (key == "audio_latency") {    // the Games multimedia profile, and the audio engine (audiodg) at High
        std::vector<Change> ch = { Change::reg_dword(HKEY_CURRENT_USER, AUDIO_KEY, L"DisableSpatialAudioWithCommsMode", 1) };
        HKEY k;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, GAMES_TASK_KEY, 0, KEY_READ, &k) == ERROR_SUCCESS) {   // only where Windows has the profile
            RegCloseKey(k);
            ch.push_back(Change::reg_dword(HKEY_LOCAL_MACHINE, GAMES_TASK_KEY, L"GPU Priority", 8));
            ch.push_back(Change::reg_dword(HKEY_LOCAL_MACHINE, GAMES_TASK_KEY, L"Priority", 6));
        }
        for (auto& c : priority_changes({ "audiodg.exe" }, HIGH_PRIORITY_CLASS, true)) ch.push_back(c);
        return ch;
    }

    // ---- Windows settings, services, WMI ----
    if (key == "visual_effects_disable")   // window and in-window animations off, for this sign-in only
        return { Change::spi_setting(fw::Spi::MinAnimate, 0, false),
                 Change::spi_setting(fw::Spi::ClientAreaAnimation, 0, false) };
    if (key == "service_suspend") {  // the ones running now are stopped (and only those are started again)
        std::vector<Change> ch;
        for (const auto& s : SUSPENDABLE_SERVICES)
            if (is_service_running(s)) ch.push_back(Change::service_running(s, false));
        return ch;
    }
    if (key == "defender_exclusion") {   // the game's folder skipped by Defender's scans while it runs
        const size_t slash = ctx.game_path.find_last_of(L'\\');
        if (slash == std::wstring::npos) return {};
        return { Change::custom("defender", ctx.game_path.substr(0, slash), L"", fw::Value::dword(1)) };
    }

    // ---- processes that outlive the session ----
    if (key == "explorer_priority_tweak") return priority_changes({ "explorer.exe" }, BELOW_NORMAL_PRIORITY_CLASS, false);
    if (key == "dwm_priority") return priority_changes({ "dwm.exe" }, HIGH_PRIORITY_CLASS, true);
    if (key == "gpu_priority")
        return priority_changes(std::set<std::string>(GPU_PROCESS_NAMES.begin(), GPU_PROCESS_NAMES.end()), ABOVE_NORMAL_PRIORITY_CLASS, true);
    if (key == "network_optimizations") {   // only the svchost processes that run network services
        const std::set<DWORD> pids = network_service_pids();
        return priority_changes({ "svchost.exe" }, ABOVE_NORMAL_PRIORITY_CLASS, true, &pids);
    }
    if (key == "perf_monitor")   // the load monitor's: background apps to Below normal while the PC is under load
        return priority_changes(lower_set(ctx.background_apps), BELOW_NORMAL_PRIORITY_CLASS, false);
    if (key == "background_affinity_isolation") {   // background apps onto the last one or two logical processors
        const uint64_t mask = background_affinity_mask();
        if (!mask) return {};
        const auto names = lower_set(ctx.background_apps);
        std::vector<Change> ch;
        for (const ProcessInfo& p : enumerate_processes())
            if (names.count(to_lower(p.name)) && p.pid != ctx.game_pid && changeable(p.pid))
                ch.push_back(Change::affinity(p.pid, to_wide(p.name), mask));
        return ch;
    }
    if (key == "hybrid_pcores") {   // the background apps' default CPU sets: the E-cores (the game's own P-cores are set directly)
        const auto& e = hybrid_e_cores();
        if (e.empty()) return {};
        const auto names = lower_set(ctx.background_apps);
        std::vector<Change> ch;
        for (const ProcessInfo& p : enumerate_processes())
            if (names.count(to_lower(p.name)) && p.pid != ctx.game_pid && changeable(p.pid, PROCESS_SET_LIMITED_INFORMATION))
                ch.push_back(Change::cpu_sets(p.pid, to_wide(p.name), e));
        return ch;
    }
    if (key == "memory_priority") {   // everything in the background to low memory priority (not the game's tree)
        std::vector<Change> ch;
        for (const auto& [pid, name] : background_memory_targets(ctx.game_pid))
            ch.push_back(Change::mem_priority(pid, to_wide(name), MEMORY_PRIORITY_LOW));
        return ch;
    }
    return {};
}
