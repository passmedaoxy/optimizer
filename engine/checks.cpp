// checks.cpp: System checks' one-time fixes (timer requests, multimedia scheduler, network adapter, settings other
// tweak tools leave behind), System File Checker, Strict offline mode's firewall rules, and the RAM speed and memory
// integrity checks.
#include "pch.h"
#include "engine.h"
#include <netfw.h>   // Strict offline mode's firewall rules

// ============================================================
// SYSTEM FIXES  (one-time fixes from Overview's System checks, each with an Undo)
// ============================================================
// Unlike session tweaks these stay until the user undoes them (or uninstalls): they
// either only take effect after a restart, or restart the network adapter. The value
// each one replaced is kept in system_fixes.json, not with the sessions' originals, so
// crash recovery never undoes them.

json fixes_read() { json j = load_json_file(FIXES_FILE, json::object()); return j.is_object() ? j : json::object(); }
static bool fixes_write(const json& j) { return save_json_file(FIXES_FILE, j); }

const wchar_t* KERNEL_KEY = L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel";
const wchar_t* MMCSS_KEY = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Multimedia\\SystemProfile";

static bool reg_set_dword(HKEY root, const wchar_t* key, const wchar_t* name, DWORD v)
{
    return RegSetKeyValueW(root, key, name, REG_DWORD, &v, sizeof(v)) == ERROR_SUCCESS;
}
// null when the value doesn't exist
static json reg_dword_json(HKEY root, const wchar_t* key, const wchar_t* name)
{
    DWORD v = 0;
    return reg_read_dword(root, key, name, v) ? json(v) : json();
}
static void reg_put_back(HKEY root, const wchar_t* key, const wchar_t* name, const json& orig)
{
    if (orig.is_number()) reg_set_dword(root, key, name, orig.get<DWORD>());
    else RegDeleteKeyValueW(root, key, name);
}

// True when a fix that needs a restart was applied (or undone) since the last boot.
bool fixes_need_restart()
{
    const json f = fixes_read();
    const long long booted = (long long)time(nullptr) - (long long)(GetTickCount64() / 1000);
    return f.value("restart_after", 0LL) > booted;
}
static void fixes_mark_restart(json& f) { f["restart_after"] = (long long)time(nullptr); }

// ---- Network adapter latency (wired adapters) ----
// Energy-Efficient / Green Ethernet (the link naps between packets), interrupt
// moderation (the adapter batches interrupts) and flow control (pause frames) each
// trade a little latency for power or throughput. The adapter only reads its advanced
// settings when it starts, so after changing them it's restarted: the connection drops
// for a few seconds (that's why this is a button, not something done as a game
// launches). Only keywords the driver already has are touched; each original is kept
// for Undo.
static const wchar_t* NET_CLASS = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}";
static const wchar_t* NET_KEYWORDS[] = { L"*EEE", L"EEE", L"AdvancedEEE", L"EnableGreenEthernet", L"EEELinkAdvertisement",
                                         L"*InterruptModeration", L"*FlowControl" };

// Those keywords that are on (not "0"), on wired (802.3) adapters. A setting with no
// value of its own runs at the driver's default, which the driver keeps under
// Ndi\params\<keyword>\default (older Optimizer builds deleted these values on
// restore, so that's common); `present` says which it was, so Undo puts back exactly that.
std::vector<NetSetting> net_settings_on()
{
    std::vector<NetSetting> out;
    HKEY cls;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, NET_CLASS, 0, KEY_READ, &cls) != ERROR_SUCCESS) return out;
    wchar_t sub[64];
    for (DWORD i = 0;; ++i) {
        DWORD n = 64;
        if (RegEnumKeyExW(cls, i, sub, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        const std::wstring key = std::wstring(NET_CLASS) + L"\\" + sub;
        wchar_t buf[64]{};
        DWORD size = sizeof(buf);
        DWORD media = 0, msize = sizeof(media);
        bool wired = false;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"*PhysicalMediaType", RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS)
            wired = wcscmp(buf, L"14") == 0;
        else if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), L"*PhysicalMediaType", RRF_RT_REG_DWORD, nullptr, &media, &msize) == ERROR_SUCCESS)
            wired = media == 14;   // NdisPhysicalMedium802_3
        if (!wired) continue;
        for (const wchar_t* kw : NET_KEYWORDS) {
            size = sizeof(buf);
            bool present = RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), kw, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS;
            if (!present) {
                const std::wstring ndi = key + L"\\Ndi\\params\\" + kw;
                size = sizeof(buf);
                if (RegGetValueW(HKEY_LOCAL_MACHINE, ndi.c_str(), L"default", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) continue;   // driver doesn't have it
            }
            if (wcscmp(buf, L"0") != 0) out.push_back({ sub, kw, buf, present });
        }
    }
    RegCloseKey(cls);
    return out;
}

// Restarts the network adapter behind a Class subkey ("0001"): disable + enable in one go.
static bool restart_net_adapter(const std::wstring& subkey)
{
    static const GUID NET_GUID = { 0x4d36e972, 0xe325, 0x11ce, { 0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18 } };
    HDEVINFO set = SetupDiGetClassDevsW(&NET_GUID, nullptr, nullptr, DIGCF_PRESENT);
    if (set == INVALID_HANDLE_VALUE) return false;
    const std::wstring want = L"{4d36e972-e325-11ce-bfc1-08002be10318}\\" + subkey;
    bool ok = false;
    SP_DEVINFO_DATA dev{ sizeof(dev) };
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &dev); ++i) {
        wchar_t drv[128]{};
        if (!SetupDiGetDeviceRegistryPropertyW(set, &dev, SPDRP_DRIVER, nullptr, (BYTE*)drv, sizeof(drv), nullptr)) continue;
        if (_wcsicmp(drv, want.c_str()) != 0) continue;
        SP_PROPCHANGE_PARAMS pc{};
        pc.ClassInstallHeader.cbSize = sizeof(SP_CLASSINSTALL_HEADER);
        pc.ClassInstallHeader.InstallFunction = DIF_PROPERTYCHANGE;
        pc.StateChange = DICS_PROPCHANGE;
        pc.Scope = DICS_FLAG_CONFIGSPECIFIC;
        ok = SetupDiSetClassInstallParamsW(set, &dev, &pc.ClassInstallHeader, sizeof(pc)) &&
             SetupDiCallClassInstaller(DIF_PROPERTYCHANGE, set, &dev);
        break;
    }
    SetupDiDestroyDeviceInfoList(set);
    return ok;
}

// Until 3.4 system_fixes.json was in AppData, where any program could write it. It moves to the
// protected folder once, at the first start, and only what those versions put in it: a network
// adapter's own settings, one of these fixes' values, the Keep on items (always_migrate checks theirs).
// Once the new file exists, even an empty one, an old one is never looked at again.
void adopt_old_fixes()
{
    std::error_code ec;
    if (fs::exists(FIXES_FILE, ec)) return;
    const fs::path was = APPDATA_DIR / "system_fixes.json";
    const json old = load_json_file(was, json::object());
    json f = json::object();
    auto number = [](const json& j) { return j.is_number_integer() || j.is_null(); };
    auto digits = [](const std::string& s) { return !s.empty() && s.size() <= 10 && s.find_first_not_of("0123456789") == std::string::npos; };
    if (old.is_object()) for (auto it = old.begin(); it != old.end(); ++it) {
        const std::string& k = it.key();
        const json& v = it.value();
        bool ok = false;
        if (k == "net" || k == "eee") {   // "0001|*EEE": "1", or null when the adapter had no value of its own
            json keep = json::object();
            if (v.is_object()) for (auto e = v.begin(); e != v.end(); ++e) {
                const size_t bar = e.key().find('|');
                const std::string sub = e.key().substr(0, bar), kw = bar == std::string::npos ? "" : e.key().substr(bar + 1);
                const bool known = std::any_of(std::begin(NET_KEYWORDS), std::end(NET_KEYWORDS), [&](const wchar_t* w) { return to_narrow(w) == kw; });
                if (sub.size() == 4 && digits(sub) && known && (e.value().is_null() || (e.value().is_string() && digits(e.value().get<std::string>()))))
                    keep[e.key()] = e.value();
            }
            if (!keep.empty()) f[k] = keep;
            continue;
        }
        if (k == "timer") ok = number(v);
        else if (k == "mmcss") ok = v.is_object() && number(v.value("nti", json())) && number(v.value("sr", json()));
        else if (k == "netspeed") ok = v.is_object() && v.value("autotuning", json()).is_string() && v.value("rss", json()).is_string();   // only known words reach netsh
        else if (k == "boottimer") ok = v.is_object() && std::all_of(v.begin(), v.end(), [](const json& j) { return j.is_string(); });
        else if (k == "priosep") ok = v.is_null() || (v.is_object() && v.value("t", json()) == (DWORD)REG_DWORD && snapshot_value(v).data.size() == sizeof(DWORD));
        else if (k == "sfc") ok = v.is_object() && v.value("state", json()).is_number_integer() && v.value("when", json()).is_number_integer();
        else if (k == "restart_after") ok = v.is_number_integer();
        else if (k == "firewall") ok = v.is_boolean();
        else if (k == "defender_self") ok = v.is_string();   // only ever taken off Defender's list, never put on it
        else if (k == "always_on") ok = v.is_array();        // always_on_keys skips what isn't an item
        else if (k == "always") ok = v.is_object();
        if (ok) f[k] = v;
        else log_msg("[FIX] Skipped in an older version's system_fixes.json: " + k);
    }
    if (fixes_write(f)) fs::remove(was, ec);   // if the new one couldn't be written, the next start does this again
}

void fix_net_tune()
{
    const auto on = net_settings_on();
    if (on.empty()) { log_msg("[FIX] The network adapter is already tuned"); return; }
    json f = fixes_read();
    json& saved = f["net"];
    if (!saved.is_object()) saved = json::object();
    std::set<std::wstring> adapters;
    for (auto& e : on) {
        const std::string k = to_narrow(e.subkey) + "|" + to_narrow(e.keyword);
        if (!saved.contains(k)) saved[k] = e.present ? json(to_narrow(e.value)) : json();   // first original wins; null = had no value
        const std::wstring key = std::wstring(NET_CLASS) + L"\\" + e.subkey;
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), e.keyword.c_str(), REG_SZ, L"0", 2 * sizeof(wchar_t));
        adapters.insert(e.subkey);
    }
    fixes_write(f);
    for (auto& a : adapters) restart_net_adapter(a);
    log_msg("[FIX] Network adapter tuned: " + std::to_string(on.size()) + " setting(s) off on " +
            std::to_string(adapters.size()) + " adapter(s); the connection was restarted");
}

// Puts every saved value back ("net", and "eee" from the first 3.1 test builds).
void fix_net_undo()
{
    json f = fixes_read();
    std::set<std::wstring> adapters;
    for (const char* group : { "net", "eee" }) {
        if (!f.contains(group) || !f[group].is_object()) continue;
        for (auto it = f[group].begin(); it != f[group].end(); ++it) {
            const std::string k = it.key();
            const size_t bar = k.find('|');
            if (bar == std::string::npos) continue;
            const std::wstring sub = to_wide(k.substr(0, bar)), kw = to_wide(k.substr(bar + 1));
            const std::wstring key = std::wstring(NET_CLASS) + L"\\" + sub;
            if (it.value().is_string()) {
                const std::wstring val = to_wide(it.value().get<std::string>());
                RegSetKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), kw.c_str(), REG_SZ, val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
            }
            else RegDeleteKeyValueW(HKEY_LOCAL_MACHINE, key.c_str(), kw.c_str());   // it had no value: back to the driver's default
            adapters.insert(sub);
        }
        f.erase(group);
    }
    fixes_write(f);
    for (auto& a : adapters) restart_net_adapter(a);
    if (!adapters.empty()) log_msg("[FIX] Network adapter settings put back on " + std::to_string(adapters.size()) + " adapter(s)");
}

// ---- Global timer resolution requests (Windows 11) ----
// Since Windows 10 2004 a process asking for a finer timer only speeds up its own
// timers. This registry switch (Windows 11 / Server 2022+) makes such requests global
// again, which is what the Timer resolution tweak expects. Read at boot.
void fix_timer(bool on)
{
    json f = fixes_read();
    if (on) {
        if (!f.contains("timer")) f["timer"] = reg_dword_json(HKEY_LOCAL_MACHINE, KERNEL_KEY, L"GlobalTimerResolutionRequests");
        reg_set_dword(HKEY_LOCAL_MACHINE, KERNEL_KEY, L"GlobalTimerResolutionRequests", 1);
        log_msg("[FIX] Global timer resolution requests on (after a restart)");
    }
    else {
        if (!f.contains("timer")) return;
        reg_put_back(HKEY_LOCAL_MACHINE, KERNEL_KEY, L"GlobalTimerResolutionRequests", f["timer"]);
        f.erase("timer");
        log_msg("[FIX] Global timer resolution requests put back (after a restart)");
    }
    fixes_mark_restart(f);
    fixes_write(f);
}

// ---- Multimedia scheduler profile ----
// NetworkThrottlingIndex (default 10 packets/ms while multimedia plays) and
// SystemResponsiveness (default 20% of CPU kept for background work; 10 is the
// lowest Windows honors). Read at boot, so they're a fix, not a session tweak.
void fix_mmcss(bool on)
{
    json f = fixes_read();
    if (on) {
        if (!f.contains("mmcss"))
            f["mmcss"] = { { "nti", reg_dword_json(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"NetworkThrottlingIndex") },
                           { "sr", reg_dword_json(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"SystemResponsiveness") } };
        reg_set_dword(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"NetworkThrottlingIndex", 0xFFFFFFFF);
        reg_set_dword(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"SystemResponsiveness", 10);
        log_msg("[FIX] Multimedia scheduler tuned for games (after a restart)");
    }
    else {
        if (!f.contains("mmcss") || !f["mmcss"].is_object()) return;
        reg_put_back(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"NetworkThrottlingIndex", f["mmcss"].value("nti", json()));
        reg_put_back(HKEY_LOCAL_MACHINE, MMCSS_KEY, L"SystemResponsiveness", f["mmcss"].value("sr", json()));
        f.erase("mmcss");
        log_msg("[FIX] Multimedia scheduler put back (after a restart)");
    }
    fixes_mark_restart(f);
    fixes_write(f);
}

// ============================================================
// ALWAYS ON  (Tweaks > Always on)
// ============================================================
// Settings the user keeps on for good, game or not, until they turn them off ("Keep on" on
// screen). Their originals are in the store, with a lifetime crash recovery leaves alone:
// turning one off, or uninstalling, puts back exactly what was there. A game session can hold
// the same setting; it goes back when neither does. At each start (always_sync) they're applied
// again, which covers devices added since and a power plan Windows or the user switched.

// group: 0 Performance, 1 Gaming, 2 Windows clean-up. Each one saves exactly what it
// changes first, so turning it off puts back what was there.
struct AlwaysDef { const char* key; int group; const char* name; const char* desc; const char* note; };
static const AlwaysDef ALWAYS[] = {
    // ---- Performance ----
    { "power_plan", 0, "High performance power plan",
      "Keeps Windows on Ultimate Performance (or High performance), so the CPU never drops to power-saving clocks.",
      "More power use at idle, and less battery life on a laptop." },
    { "nagle", 0, "Nagle's algorithm off",
      "Small packets, like your inputs, are sent right away instead of being batched together.", "Takes effect after a restart." },
    { "nic_power", 0, "Network adapter power saving off",
      "Windows stops putting your network adapter to sleep to save power.", "Takes effect after a restart." },
    { "usb_power", 0, "USB power saving off",
      "USB ports and devices like your mouse and keyboard stop going to sleep.", "Takes effect when you replug them, or after a restart." },
    { "mem_compression", 0, "Memory compression off",
      "Windows stops compressing memory, which saves CPU time. Best with 16 GB of RAM or more.", "Takes effect after a restart." },
    { "animations", 0, "Window animations off",
      "Windows open, close and minimize instantly.", "" },
    { "transparency", 0, "Transparency effects off",
      "The taskbar, Start and windows stop blurring what's behind them, which saves a little GPU time.", "" },
    { "fast_startup", 0, "Fast startup off",
      "Shutting down really shuts down, so drivers start fresh each time. Fixes some driver and update problems.", "Startup takes a few seconds longer." },
    // ---- Gaming ----
    { "gamebar", 1, "Game Bar capture off",
      "Turns off Xbox Game Bar's background recording, which costs FPS in some games.", "" },
    { "mouse_accel", 1, "Enhance pointer precision off",
      "Turns off Windows' mouse acceleration, so the same hand movement always moves the pointer the same distance.", "" },
    { "sticky_keys", 1, "Sticky Keys shortcut off",
      "Pressing Shift five times no longer pops up the Sticky Keys window in the middle of a game.", "" },
    { "end_task", 1, "End task on the taskbar",
      "Right-click a frozen game on the taskbar and pick End task to close it.", "Windows 11 23H2 or newer." },
    { "no_auto_reboot", 1, "No restarts after updates while you're signed in",
      "Windows waits for you to restart instead of restarting on its own after an update.", "" },
    { "delivery_opt", 1, "Update sharing off",
      "Windows stops uploading updates to other PCs in the background (Delivery Optimization).", "" },
    { "amd_antilag", 1, "Radeon Anti-Lag on",
      "Turns on AMD's Anti-Lag in the Radeon driver, so what you do shows up on screen sooner. It only works inside games, so it can stay on.",
      "Left off on a card where Radeon Chill is on: the two can't run together." },
    // ---- Windows clean-up ----
    { "telemetry", 2, "Telemetry service off",
      "Turns off the Connected User Experiences and Telemetry service (DiagTrack), which sends usage data to Microsoft in the background.", "" },
    { "tracking", 2, "Telemetry, tracking and targeted ads off",
      "Diagnostic data to the minimum, and no advertising ID, app-launch tracking, activity history or feedback requests.", "" },
    { "tips", 2, "Tips, suggestions and ads off",
      "No tips, suggested apps, \"finish setting up\" prompts or ads in Windows, Start, Settings or on the lock screen.", "" },
    { "edge_ads", 2, "Edge ads and news feed off",
      "No news feed, shopping assistant, sponsored tiles or recommendations in Microsoft Edge.", "" },
    { "copilot", 2, "Copilot off",
      "Turns off Microsoft Copilot and removes its taskbar button.", "Takes effect after you sign out." },
    { "recall", 2, "Recall and Click to Do off",
      "Stops Recall from taking and analyzing screenshots, and turns off Click to Do.", "Takes effect after you sign out." },
    { "ai_service", 2, "AI service on demand",
      "Windows' AI service (WSAIFabricSvc) only starts when something needs it, instead of with Windows.", "Takes effect after a restart." },
    { "web_search", 2, "Bing and highlights in search off",
      "Start search only searches your PC: no Bing results, Copilot or search highlights.", "Takes effect after you sign out." },
    { "widgets", 2, "Widgets off",
      "Turns off the widgets board on the taskbar and lock screen, and the news it loads in the background.", "Takes effect after you sign out." },
    { "drag_tray", 2, "Drag Tray off",
      "The share panel stops popping up at the top of the screen when you drag a file.", "" },
    { "file_ext", 2, "Show file extensions",
      "File Explorer shows the end of each file name, like .exe or .pdf, so you can tell what a file really is.", "" },
};

// The settings that are only registry values: written and undone by the generic code below.
// del: the value is deleted (its original kept for undo) instead of set.
struct AlwaysReg { const char* item; HKEY root; const wchar_t* key; const wchar_t* name; DWORD value; bool del; };
static const AlwaysReg ALWAYS_REG[] = {
    { "transparency", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", 0, false },
    { "fast_startup", HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\Power", L"HiberbootEnabled", 0, false },
    { "end_task", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced\\TaskbarDeveloperSettings", L"TaskbarEndTask", 1, false },
    { "no_auto_reboot", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsUpdate\\AU", L"NoAutoRebootWithLoggedOnUsers", 1, false },
    { "delivery_opt", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\DeliveryOptimization", L"DODownloadMode", 0, false },
    // tracking
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\AdvertisingInfo", L"Enabled", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Privacy", L"TailoredExperiencesWithDiagnosticDataEnabled", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Speech_OneCore\\Settings\\OnlineSpeechPrivacy", L"HasAccepted", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Input\\TIPC", L"Enabled", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\InputPersonalization", L"RestrictImplicitInkCollection", 1, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\InputPersonalization", L"RestrictImplicitTextCollection", 1, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\InputPersonalization\\TrainedDataStore", L"HarvestContacts", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Personalization\\Settings", L"AcceptedPrivacyPolicy", 0, false },
    { "tracking", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\DataCollection", L"AllowTelemetry", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"Start_TrackProgs", 0, false },
    { "tracking", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"PublishUserActivities", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Siuf\\Rules", L"NumberOfSIUFInPeriod", 0, false },
    { "tracking", HKEY_CURRENT_USER, L"Software\\Microsoft\\Siuf\\Rules", L"PeriodInNanoSeconds", 0, true },
    { "tracking", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"PersonalizationReportingEnabled", 0, false },
    { "tracking", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"DiagnosticData", 0, false },
    // tips (Windows suggestions + lock screen tips)
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-310093Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-338388Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-338389Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-338393Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-353694Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-353696Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-353698Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SubscribedContent-338387Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"RotatingLockScreenOverlayEnabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SystemPaneSuggestionsEnabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SoftLandingEnabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\ContentDeliveryManager", L"SilentInstalledAppsEnabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"Start_IrisRecommendations", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"Start_AccountNotifications", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ShowSyncProviderNotifications", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\SystemSettings\\AccountNotifications", L"EnableAccountNotifications", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\UserProfileEngagement", L"ScoobeSystemSettingEnabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings\\Windows.SystemToast.Suggested", L"Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Notifications\\Settings\\Windows.SystemToast.BackupReminder", L"Enabled", 0, false },
    { "tips", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Mobility", L"OptedIn", 0, false },
    // edge_ads
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"NewTabPageContentEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"NewTabPageHideDefaultTopSites", 1, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"EdgeShoppingAssistantEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"TabServicesEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"AlternateErrorPagesEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"UserFeedbackAllowed", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"ShowRecommendationsEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"WalletDonationEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"DefaultBrowserSettingEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"DefaultBrowserSettingsCampaignEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"SpotlightExperiencesAndRecommendationsEnabled", 0, false },
    { "edge_ads", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Edge", L"ShowAcrobatSubscriptionButton", 0, false },
    // copilot
    { "copilot", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"ShowCopilotButton", 0, false },
    { "copilot", HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot", 1, false },
    { "copilot", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsCopilot", L"TurnOffWindowsCopilot", 1, false },
    // recall + Click to Do
    { "recall", HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableAIDataAnalysis", 1, false },
    { "recall", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableAIDataAnalysis", 1, false },
    { "recall", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"AllowRecallEnablement", 0, false },
    { "recall", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"TurnOffSavingSnapshots", 1, false },
    { "recall", HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableClickToDo", 1, false },
    { "recall", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\WindowsAI", L"DisableClickToDo", 1, false },
    // ai_service: manual start
    { "ai_service", HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\WSAIFabricSvc", L"Start", 3, false },
    // web_search: Bing / Cortana, plus search highlights
    { "web_search", HKEY_CURRENT_USER, L"Software\\Policies\\Microsoft\\Windows\\Explorer", L"DisableSearchBoxSuggestions", 1, false },
    { "web_search", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Search", L"AllowCortana", 0, false },
    { "web_search", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Search", L"CortanaConsent", 0, false },
    { "web_search", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Windows\\Windows Search", L"EnableDynamicContentInWSB", 0, false },
    { "web_search", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\SearchSettings", L"IsDynamicSearchBoxEnabled", 0, false },
    // widgets: the "Allow widgets" policy
    { "widgets", HKEY_LOCAL_MACHINE, L"SOFTWARE\\Policies\\Microsoft\\Dsh", L"AllowNewsAndInterests", 0, false },
    { "drag_tray", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\CDP", L"DragTrayEnabled", 0, false },
    { "file_ext", HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"HideFileExt", 0, false },
};

// Explorer, the taskbar and other apps pick up most of these when told settings changed
static void always_broadcast()
{
    DWORD_PTR r = 0;
    for (const wchar_t* area : { L"ImmersiveColorSet", L"TraySettings", L"Policy", L"Environment" })
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)area, SMTO_ABORTIFHUNG, 1000, &r);
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

static const AlwaysDef* always_def(const std::string& key)
{
    for (const auto& d : ALWAYS) if (key == d.key) return &d;
    return nullptr;
}

// ============================================================
// ALWAYS ON THROUGH THE STORE  (3.4)
// ============================================================
// Each item's changes are taken by the owner "always:<key>" with the Kept lifetime, in the same
// store as the game sessions' tweaks. A setting both use (Game Bar, USB power, animations, the
// power plan) goes back only when neither holds it any more, so Always on can change during a
// game now. system_fixes.json only lists which items are on ("always_on"); the originals are in
// the store. That list is written before the change when turning one on, and before letting go
// when turning one off, so a crash in between is finished off the right way at the next start.

static std::string always_owner(const std::string& key) { return "always:" + key; }

static std::vector<std::string> always_on_keys(const json& f)
{
    std::vector<std::string> out;
    if (f.contains("always_on") && f["always_on"].is_array())
        for (const json& k : f["always_on"])
            if (k.is_string()) out.push_back(k.get<std::string>());
    return out;
}

static void always_on_keys_write(json& f, const std::vector<std::string>& keys)
{
    f["always_on"] = keys;
    fixes_write(f);
}

static bool active_plan(GUID& g)
{
    GUID* cur = nullptr;
    if (PowerGetActiveScheme(nullptr, &cur) != ERROR_SUCCESS || !cur) return false;
    g = *cur;
    LocalFree(cur);
    return true;
}

// The changes one item makes, worked out now (devices, adapters, cards, the plan in use). An item
// that's already as it wants is still listed, so the store records who holds it.
static std::vector<fw::Change> always_changes(const std::string& key)
{
    using fw::Change;
    std::vector<Change> ch;
    for (const AlwaysReg& r : ALWAYS_REG)
        if (key == r.item) ch.push_back(r.del ? Change::reg_delete(r.root, r.key, r.name) : Change::reg_dword(r.root, r.key, r.name, r.value));
    if (!ch.empty()) return ch;
    if (key == "mouse_accel") {   // SPI writes Control Panel\Mouse too, and applies at once
        const int off[3] = { 0, 0, 0 };
        ch.push_back(Change::spi_value(fw::Spi::Mouse, fw::Value::bytes(REG_BINARY, off, sizeof(off)), true));
    }
    else if (key == "sticky_keys") {   // only the Shift x5 shortcut's flag
        Change c = Change::spi_setting(fw::Spi::StickyKeys, 0, true);
        fw::Value now;
        DWORD flags = 0;
        if (fw::read(c, now) && now.data.size() == sizeof(flags)) {
            memcpy(&flags, now.data.data(), sizeof(flags));
            c.want = fw::Value::dword(flags & ~(DWORD)SKF_HOTKEYACTIVE);
            ch.push_back(c);
        }
    }
    else if (key == "power_plan") {
        GUID active{};
        if (!active_plan(active)) return ch;
        GUID want = active;   // already on a performance plan: keep that one
        if (active != PWR_SCHEME_ULTIMATE && active != PWR_SCHEME_HIGH) {
            want = performance_plan_target();
            if (want == GUID{}) want = active;
        }
        ch.push_back(Change::power_plan(want));
    }
    // the same settings as the session tweak of that name, so the same list
    else if (key == "gamebar") return tweak_changes("gamebar_disable");
    else if (key == "usb_power") return tweak_changes("usb_power_disable");
    else if (key == "nagle") {
        for (const auto& k : nagle_interface_keys()) {
            ch.push_back(Change::reg_dword(HKEY_LOCAL_MACHINE, k, L"TcpAckFrequency", 1));
            ch.push_back(Change::reg_dword(HKEY_LOCAL_MACHINE, k, L"TCPNoDelay", 1));
        }
    }
    else if (key == "nic_power") {
        for (const auto& k : nic_adapter_keys()) ch.push_back(Change::reg_dword(HKEY_LOCAL_MACHINE, k, L"PnPCapabilities", 24));   // no wake, no power-off
    }
    else if (key == "animations") {   // saved to the profile: kept after a restart, unlike the session tweak
        ch.push_back(Change::spi_setting(fw::Spi::MinAnimate, 0, true));
        ch.push_back(Change::spi_setting(fw::Spi::ClientAreaAnimation, 0, true));
    }
    else if (key == "mem_compression") {
        ch.push_back(Change::custom("mmagent", L"compression", L"", fw::Value::dword(0)));
    }
    else if (key == "amd_antilag") {   // per card, left off where Radeon Chill is on (the two can't run together)
        std::vector<RadeonGpu> gpus;
        if (radeon_gpus(gpus))
            for (const RadeonGpu& g : gpus)
                if (g.antilag || !g.chill) ch.push_back(Change::custom("radeon_antilag", std::to_wstring(g.id), L"", fw::Value::dword(1)));
    }
    else if (key == "telemetry") {   // stopped first, then disabled: putting back goes the other way round
        ch.push_back(Change::service_running(L"DiagTrack", false));
        ch.push_back(Change::service_start(L"DiagTrack", SERVICE_DISABLED));
    }
    return ch;
}

// Before 3.4 each item's originals were in system_fixes.json under "always". They move into the
// store once, exactly as they were saved, owned by the item; nothing is changed on the PC. Until
// that has worked (the store saved), the old entry stays, and it's tried again at the next start.
static void always_migrate()
{
    json f = fixes_read();
    if (!f.contains("always") || !f["always"].is_object()) return;
    std::vector<std::string> keys = always_on_keys(f);
    int moved = 0;
    for (auto it = f["always"].begin(); it != f["always"].end(); ++it) {
        const std::string key = it.key();
        const json& s = it.value();
        if (!s.is_object()) continue;
        std::vector<std::pair<fw::Change, fw::Value>> o;
        if (s.contains("reg") && s["reg"].is_object())
            for (auto r = s["reg"].begin(); r != s["reg"].end(); ++r) {
                HKEY root;
                std::wstring k, name;
                if (!reg_path_parse(r.key(), root, k, name)) continue;
                const fw::Value v = snapshot_value(r.value());
                // Only this item's own settings: the file was one any program could write (old_reg_ok)
                bool ok = old_reg_ok(root, k, name, v);
                for (const AlwaysReg& a : ALWAYS_REG)
                    ok = ok || (key == a.item && root == a.root && k == a.key && name == a.name &&
                                (!v.exists || ((v.type == REG_DWORD || v.type == REG_QWORD) && v.data.size() <= 8)));
                if (ok) o.push_back({ fw::Change::reg_delete(root, k, name), v });
                else log_msg("[ALWAYS] Skipped a saved value that isn't one of \"" + key + "\"'s settings: " + r.key());
            }
        if (key == "mouse_accel" && s.contains("mouse") && s["mouse"].is_array() && s["mouse"].size() == 3) {
            const int m[3] = { s["mouse"][0].get<int>(), s["mouse"][1].get<int>(), s["mouse"][2].get<int>() };
            o.push_back({ fw::Change::spi_value(fw::Spi::Mouse, fw::Value::none(), true), fw::Value::bytes(REG_BINARY, m, sizeof(m)) });
        }
        if (key == "sticky_keys" && s.contains("flags") && s["flags"].is_number())
            o.push_back({ fw::Change::spi_setting(fw::Spi::StickyKeys, 0, true), fw::Value::dword(s["flags"].get<DWORD>()) });
        if (key == "power_plan" && s.value("plan", std::string()).size()) {
            GUID g{};
            if (SUCCEEDED(IIDFromString(to_wide(s.value("plan", std::string())).c_str(), &g)))
                o.push_back({ fw::Change::power_plan(g), fw::Value::bytes(REG_BINARY, &g, sizeof(g)) });
        }
        if (key == "animations" && s.contains("anim")) {
            o.push_back({ fw::Change::spi_setting(fw::Spi::MinAnimate, 0, true), fw::Value::dword((DWORD)s.value("anim", 1)) });
            o.push_back({ fw::Change::spi_setting(fw::Spi::ClientAreaAnimation, 0, true), fw::Value::dword(s.value("client", true) ? 1 : 0) });
        }
        if (key == "mem_compression" && s.contains("was_on"))
            o.push_back({ fw::Change::custom("mmagent", L"compression", L"", fw::Value::none()), fw::Value::dword(s.value("was_on", false) ? 1 : 0) });
        if (key == "amd_antilag" && s.contains("gpus") && s["gpus"].is_object())
            for (auto g = s["gpus"].begin(); g != s["gpus"].end(); ++g)
                if (g.value().is_boolean())
                    o.push_back({ fw::Change::custom("radeon_antilag", to_wide(g.key()), L"", fw::Value::none()), fw::Value::dword(g.value().get<bool>() ? 1 : 0) });
        if (key == "telemetry" && s.contains("start")) {
            o.push_back({ fw::Change::service_running(L"DiagTrack", false), fw::Value::dword(s.value("running", false) ? 1 : 0) });
            o.push_back({ fw::Change::service_start(L"DiagTrack", 0), fw::Value::dword(s.value("start", (DWORD)SERVICE_AUTO_START)) });
        }
        if (!o.empty() && originals().adopt(always_owner(key), fw::Kept, o).failed) {
            log_msg("[ALWAYS] Couldn't move the Keep on originals to the new store yet (tried again at the next start)");
            return;
        }
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(key);
        ++moved;
    }
    f.erase("always");
    always_on_keys_write(f, keys);
    if (moved) log_msg("[ALWAYS] " + std::to_string(moved) + " Keep on setting(s) moved to the new store, originals kept exactly");
}

// Why an item couldn't be set the last time it was tried, for its row: some Windows settings refuse
// every program but Windows' own, an administrator's too (the widgets policy on newer Windows 11)
static std::mutex g_always_mutex;
static std::map<std::string, std::string> g_always_problem;

static void always_note_result(const std::string& key, const fw::Result& r)
{
    std::string why;
    if (r.failed && r.done) why = std::to_string(r.failed) + " of its " + std::to_string(r.failed + r.done) + " settings couldn't be changed.";
    else if (r.failed) {
        const bool refused = std::any_of(r.problems.begin(), r.problems.end(),
                                         [](const std::string& p) { return p.find("access denied") != std::string::npos; });
        why = refused ? "Windows didn't allow this change, so it isn't set." : "This couldn't be changed, so it isn't set.";
        if (key == "widgets") why += " You can still turn widgets off yourself: Windows Settings, Personalization, Taskbar.";
    }
    for (const std::string& p : r.problems) log_msg("[ALWAYS]   " + p);
    std::lock_guard<std::mutex> lk(g_always_mutex);
    if (why.empty()) g_always_problem.erase(key);
    else g_always_problem[key] = why;
}

std::vector<AlwaysState> always_list()
{
    const std::vector<std::string> on = always_on_keys(fixes_read());
    std::vector<AlwaysState> out;
    for (const auto& d : ALWAYS) {
        AlwaysState s{ d.key, d.name, d.desc, d.note, std::find(on.begin(), on.end(), std::string(d.key)) != on.end(), true, d.group };
        const std::string k = d.key;
        const DWORD build = windows_build();
        if (k == "nagle") s.available = !nagle_interface_keys().empty();
        else if (k == "nic_power") s.available = !nic_adapter_keys().empty();
        else if (k == "end_task") s.available = build >= 22631;
        else if (k == "amd_antilag") s.available = gpu_vendors().amd && system_dll(L"amdadlx64.dll");
        else if (k == "recall" || k == "drag_tray" || k == "widgets" || k == "copilot") s.available = build >= 22000;
        else if (k == "ai_service") {
            HKEY h;
            s.available = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\WSAIFabricSvc", 0, KEY_READ, &h) == ERROR_SUCCESS;
            if (s.available) RegCloseKey(h);
        }
        {
            std::lock_guard<std::mutex> lk(g_always_mutex);
            if (auto p = g_always_problem.find(k); p != g_always_problem.end()) s.problem = p->second;
        }
        out.push_back(s);
    }
    return out;
}

static bool always_set_impl(const std::string& key, bool on, bool quiet = false)
{
    const AlwaysDef* d = always_def(key);
    if (!d) return false;
    json f = fixes_read();
    std::vector<std::string> keys = always_on_keys(f);
    const auto at = std::find(keys.begin(), keys.end(), key);
    if (on) {
        if (at == keys.end()) { keys.push_back(key); always_on_keys_write(f, keys); }   // listed first: a crash before the change is taken at the next start
        const fw::Result r = originals().take(always_owner(key), fw::Kept, always_changes(key));
        if (!r.done && r.failed) {   // nothing of it could be changed: it isn't on, so it isn't listed as on
            log_msg(std::string("[ALWAYS] Couldn't turn on: ") + d->name);
            always_note_result(key, r);
            f = fixes_read();
            keys = always_on_keys(f);
            keys.erase(std::remove(keys.begin(), keys.end(), key), keys.end());
            always_on_keys_write(f, keys);
            return false;
        }
        always_broadcast();
        // What really happened. The item's note ("Left off on a card where Radeon Chill is on")
        // is only added when nothing changed, where it may say why: before 3.4 it was always
        // added, and read like a result.
        if (!quiet) {
            const int changed = r.done - r.already;
            std::string what = changed ? std::to_string(changed) + " setting(s) changed"
                             : r.done ? std::string("already set") : std::string("nothing to change on this PC");
            if (r.already && changed) what += ", " + std::to_string(r.already) + " already set";
            if (!r.done && *d->note) what += std::string(" (") + d->note + ")";
            log_msg(std::string("[ALWAYS] On: ") + d->name + ": " + what +
                    (r.failed ? ", " + std::to_string(r.failed) + " couldn't be changed" : std::string()));
        }
        always_note_result(key, r);
    }
    else {
        if (at != keys.end()) { keys.erase(at); always_on_keys_write(f, keys); }   // unlisted first: a crash before it's back is finished at the next start
        const fw::Result r = originals().release(fw::Kept, always_owner(key));
        always_note_result(key, {});
        always_broadcast();
        log_msg(std::string("[ALWAYS] Off: ") + d->name + ", your original settings are back" +
                (r.failed ? " (" + std::to_string(r.failed) + " didn't go back yet, tried again later)" : std::string()));
    }
    return true;
}

bool always_set(const std::string& key, bool on) { return always_set_impl(key, on); }

// At startup: move pre-3.4 originals in, finish an "off" a crash interrupted, and take every item
// that's on again (devices added since, a plan Windows or the user switched)
void always_sync()
{
    always_migrate();
    const std::vector<std::string> keys = always_on_keys(fixes_read());
    for (const std::string& who : originals().owners("always:"))
        if (std::find(keys.begin(), keys.end(), who.substr(7)) == keys.end()) originals().release(fw::Kept, who);
    int n = 0, off = 0;
    for (const std::string& key : keys)
        if (const AlwaysDef* d = always_def(key)) {
            const fw::Result r = originals().take(always_owner(key), fw::Kept, always_changes(key));
            if (r.failed) log_msg(std::string("[ALWAYS] ") + (r.done ? "Only partly set: " : "Couldn't be set: ") + d->name);
            always_note_result(key, r);
            ++(r.failed && !r.done ? off : n);   // it stays listed, and is tried again at the next start
        }
    if (n) {
        always_broadcast();
        log_msg("[ALWAYS] " + std::to_string(n) + " Keep on setting(s) checked and kept on" +
                (off ? ", " + std::to_string(off) + " couldn't be set" : std::string()));
    }
}

// Uninstall: everything back
void always_undo_all()
{
    for (const std::string& key : always_on_keys(fixes_read())) always_set_impl(key, false, true);
    originals().release(fw::Kept);   // anything still held as Kept
}

#ifdef OPTIMIZER_DEV
// `dev fwtest always`: every Keep on item's changes, made and put back on this PC's real settings
int dev_always_test()
{
    int bad = 0;
    for (const AlwaysDef& d : ALWAYS) bad += dev_test_changes(std::string("keep on: ") + d.key, always_changes(d.key));
    always_broadcast();
    return bad;
}
#endif

// ---- Network speed (TCP auto-tuning and RSS) ----
// Auto-tuning off (or restricted) caps how fast downloads can go, and RSS off puts all
// network work on one CPU core: a user went from 500 to 920 Mbps by setting them back.
// Tweak tools and "network optimization" scripts leave them like that; Optimizer's own
// sessions only ever turn RSS on, and since 3.2 never touch auto-tuning. Read in the
// background (netsh takes a moment) and re-read every minute.
static std::mutex g_ns_mutex;
static int g_ns_state = -1;   // -1 not read yet, 0 unreadable, 1 slowed, 2 normal
static std::string g_ns_at, g_ns_rss;
static ULONGLONG g_ns_time = 0;
static std::atomic<bool> g_ns_busy{ false };

static void net_speed_refresh_now()
{
    std::string at, rss;
    tcp_speed_settings(at, rss);
    std::lock_guard<std::mutex> lk(g_ns_mutex);
    g_ns_at = at;
    g_ns_rss = rss;
    g_ns_state = at.empty() || rss.empty() ? 0 : (at != "normal" || rss != "enabled") ? 1 : 2;
    g_ns_time = GetTickCount64();
}

int net_speed_state(std::string& autotuning, std::string& rss)
{
    bool stale;
    {
        std::lock_guard<std::mutex> lk(g_ns_mutex);
        stale = g_ns_state < 0 || GetTickCount64() - g_ns_time > 60000;
    }
    if (stale && !g_ns_busy.exchange(true))
        std::thread([]() { net_speed_refresh_now(); g_ns_busy.store(false); }).detach();
    std::lock_guard<std::mutex> lk(g_ns_mutex);
    autotuning = g_ns_at;
    rss = g_ns_rss;
    return g_ns_state;
}

void fix_net_speed(bool on)
{
    json f = fixes_read();
    if (on) {
        std::string at, rss;
        tcp_speed_settings(at, rss);
        if (at.empty() || rss.empty()) { log_msg("[FIX] Couldn't read the network settings"); return; }
        if (!f.contains("netspeed")) f["netspeed"] = { { "autotuning", at }, { "rss", rss } };   // first original wins
        fixes_write(f);
        if (set_tcp_speed_settings("normal", "enabled"))
            log_msg("[FIX] Network back to Windows' defaults: auto-tuning normal (was " + at + "), RSS enabled (was " + rss + ")");
        else log_msg("[FIX] Couldn't change the network settings");
    }
    else {
        if (!f.contains("netspeed") || !f["netspeed"].is_object()) return;
        const std::string at = f["netspeed"].value("autotuning", std::string()), rss = f["netspeed"].value("rss", std::string());
        if (set_tcp_speed_settings(at, rss)) log_msg("[FIX] Network settings put back: auto-tuning " + at + ", RSS " + rss);
        f.erase("netspeed");
        fixes_write(f);
    }
    net_speed_refresh_now();
}

// ---- System timer boot settings (useplatformclock / disabledynamictick) ----
// Tweak tools and guides set these boot options. useplatformclock forces the HPET timer,
// which on most modern PCs costs FPS and adds input lag; disabledynamictick mostly just
// uses more power. Fix deletes them (Windows' default: no value, Windows picks the timer),
// Undo sets back what was there. Both only take effect after a restart. bcdedit takes
// a moment, so it's read in the background, like Network speed.
static const char* BOOT_TIMER[] = { "useplatformclock", "disabledynamictick" };
static std::mutex g_bt_mutex;
static int g_bt_state = -1;   // -1 not read yet, 0 unreadable, 1 dynamic tick off, 2 HPET forced, 3 fine
static ULONGLONG g_bt_time = 0;
static std::atomic<bool> g_bt_busy{ false };

// The two values as bcdedit shows them ("" = not set); false if bcdedit couldn't be read.
static bool boot_timer_read(std::string vals[2])
{
    const std::string out = run_system_tool_output(L"bcdedit /enum {current}");
    if (out.find("identifier") == std::string::npos) return false;   // no store (or not admin)
    vals[0].clear(); vals[1].clear();
    for (const auto& raw : str_split(out, '\n')) {
        const std::string line = trim(raw);
        for (int i = 0; i < 2; ++i)
            if (line.rfind(BOOT_TIMER[i], 0) == 0 && line.size() > strlen(BOOT_TIMER[i]) && isspace((unsigned char)line[strlen(BOOT_TIMER[i])]))
                vals[i] = trim(line.substr(strlen(BOOT_TIMER[i])));
    }
    return true;
}
// 1 on, 0 off or not set, -1 a value this code doesn't know (another language): left alone
static int boot_flag(const std::string& v)
{
    const std::string l = to_lower(v);
    if (l.empty() || l == "no" || l == "false" || l == "off") return 0;
    if (l == "yes" || l == "true" || l == "on") return 1;
    return -1;
}

static void boot_timer_refresh_now()
{
    std::string v[2];
    int st = 0;
    if (boot_timer_read(v)) {
        const int hpet = boot_flag(v[0]), tick = boot_flag(v[1]);
        st = hpet < 0 || tick < 0 ? 0 : hpet ? 2 : tick ? 1 : 3;
    }
    std::lock_guard<std::mutex> lk(g_bt_mutex);
    g_bt_state = st;
    g_bt_time = GetTickCount64();
}

int boot_timer_state()
{
    bool stale;
    {
        std::lock_guard<std::mutex> lk(g_bt_mutex);
        stale = g_bt_state < 0 || GetTickCount64() - g_bt_time > 60000;
    }
    if (stale && !g_bt_busy.exchange(true))
        std::thread([]() { boot_timer_refresh_now(); g_bt_busy.store(false); }).detach();
    std::lock_guard<std::mutex> lk(g_bt_mutex);
    return g_bt_state;
}

void fix_boot_timer(bool on)
{
    json f = fixes_read();
    if (on) {
        std::string v[2];
        if (!boot_timer_read(v)) { log_msg("[FIX] Couldn't read the boot settings"); return; }
        if (!f.contains("boottimer")) f["boottimer"] = { { BOOT_TIMER[0], v[0] }, { BOOT_TIMER[1], v[1] } };   // first original wins
        fixes_mark_restart(f);
        fixes_write(f);
        for (int i = 0; i < 2; ++i)
            if (boot_flag(v[i]) == 1) run_system_tool(L"bcdedit /deletevalue " + to_wide(BOOT_TIMER[i]));
        log_msg("[FIX] System timer back to Windows' default (takes effect after a restart)");
    }
    else {
        if (!f.contains("boottimer") || !f["boottimer"].is_object()) return;
        for (const char* name : BOOT_TIMER) {
            const int was = boot_flag(f["boottimer"].value(name, std::string()));
            if (was == 1) run_system_tool(L"bcdedit /set " + to_wide(name) + L" yes");
        }
        f.erase("boottimer");
        fixes_mark_restart(f);
        fixes_write(f);
        log_msg("[FIX] System timer boot settings put back (takes effect after a restart)");
    }
    boot_timer_refresh_now();
}

// ---- CPU priority between programs (Win32PrioritySeparation) ----
// How Windows splits CPU time between the window you're using and everything else. The
// default (2) gives the program in front longer turns. Tweak guides set other values; some
// (0x28, 0x18, ...) give the foreground no boost at all, so background programs get as
// much CPU time as the game. Applies at once, no restart. Fix writes Windows' default;
// Undo puts back exactly what was there (reg_snapshot).
static const wchar_t* PRIO_KEY = L"SYSTEM\\CurrentControlSet\\Control\\PriorityControl";

// -1 can't read, 0 the foreground gets no boost, 1 fine
int priority_split_state(DWORD& value)
{
    DWORD v = 0, sz = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, PRIO_KEY, L"Win32PrioritySeparation", RRF_RT_REG_DWORD, &type, &v, &sz) != ERROR_SUCCESS) return -1;
    value = v;
    if (v > 0x3F) return 0;
    const DWORD var = (v >> 2) & 3, boost = v & 3;
    const bool variable = var != 2;   // 0 / 3 mean the default, which is variable on a desktop
    return variable && boost > 0 ? 1 : 0;
}

void fix_priority_split(bool on)
{
    json f = fixes_read();
    if (on) {
        if (!f.contains("priosep")) f["priosep"] = reg_snapshot(HKEY_LOCAL_MACHINE, PRIO_KEY, L"Win32PrioritySeparation");
        fixes_write(f);
        const DWORD def = 2;
        RegSetKeyValueW(HKEY_LOCAL_MACHINE, PRIO_KEY, L"Win32PrioritySeparation", REG_DWORD, &def, sizeof(def));
        log_msg("[FIX] CPU priority back to Windows' default: the program in front gets more CPU time again");
    }
    else {
        if (!f.contains("priosep")) return;
        reg_restore_snapshot(HKEY_LOCAL_MACHINE, PRIO_KEY, L"Win32PrioritySeparation", f["priosep"]);
        f.erase("priosep");
        fixes_write(f);
        log_msg("[FIX] CPU priority setting put back");
    }
}

// ---- System files (System File Checker, and DISM when it can't repair) ----
// "Scan" runs sfc /scannow: it checks Windows' own files and repairs what it can, 5 to 15
// minutes, in the background with its progress in the row. When it finds damage it can't
// fix, "Repair" first repairs Windows' repair source with DISM /RestoreHealth (which may
// fetch clean files from Windows Update), then scans again. The result is read from
// sfc's English messages; on other languages the row just says it's done and its own
// message goes to the Output page. The last result is kept in system_fixes.json ("sfc").
static std::atomic<int> g_sfc_state{ -1 };   // see SfcState in engine.h; -1 not loaded yet
static std::atomic<int> g_sfc_pct{ -1 };
static std::atomic<long long> g_sfc_when{ 0 };

// Runs a System32 tool, calling progress(percent) as its output says, and returns all of it.
// sfc writes UTF-16 to a pipe, DISM the console code page; both come back as UTF-8.
static std::string run_tool_progress(const std::wstring& cmdline)
{
    std::string raw;
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return raw;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{}; si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    wchar_t dir[MAX_PATH]{};
    GetSystemDirectoryW(dir, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(dir) + L"\\" + cmdline;
    cmd.insert(cmd.find(L' '), L".exe\"");
    const bool started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0;
    CloseHandle(wr);
    auto text = [&]() {   // what came out so far, as UTF-8
        size_t zeros = 0;
        for (size_t i = 1; i < raw.size(); i += 2) zeros += raw[i] == 0;
        if (raw.size() > 8 && zeros * 3 > raw.size() / 2) {   // UTF-16
            std::wstring w(reinterpret_cast<const wchar_t*>(raw.data()), raw.size() / 2);
            w.erase(std::remove(w.begin(), w.end(), L'\0'), w.end());
            return to_narrow(w);
        }
        return raw;
    };
    if (started) {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n) {
            raw.append(buf, n);
            const std::string t = text();   // the last "45%" or "45.0%" it printed
            const size_t p = t.rfind('%');
            if (p != std::string::npos) {
                size_t b = p;
                while (b > 0 && (isdigit((unsigned char)t[b - 1]) || t[b - 1] == '.' || t[b - 1] == ',')) --b;
                if (b < p) g_sfc_pct.store(std::clamp(atoi(t.c_str() + b), 0, 100));
            }
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(rd);
    return text();
}

static void sfc_save(int state)
{
    g_sfc_state.store(state);
    g_sfc_when.store((long long)time(nullptr));
    json f = fixes_read();
    f["sfc"] = { { "state", state }, { "when", g_sfc_when.load() } };
    fixes_write(f);
}

static int sfc_scan_once()
{
    g_sfc_pct.store(0);
    const std::string out = run_tool_progress(L"sfc /scannow");
    const std::string l = to_lower(out);
    // its last lines say what happened, in Windows' language
    std::string tail;
    for (const auto& line : str_split(out, '\n'))
        if (!trim(line).empty() && trim(line).find('%') == std::string::npos) tail = trim(line);
    if (!tail.empty()) log_msg("[SFC] " + tail);
    if (l.find("did not find any integrity violations") != std::string::npos) return SFC_CLEAN;
    if (l.find("successfully repaired") != std::string::npos) return SFC_REPAIRED;
    if (l.find("unable to fix") != std::string::npos) return SFC_DAMAGED;
    if (l.find("could not perform") != std::string::npos || l.find("repair pending") != std::string::npos || out.empty()) return SFC_FAILED;
    return SFC_DONE;
}

int sfc_state(int& percent, long long& when)
{
    if (g_sfc_state.load() < 0) {   // the last result, once
        const json f = fixes_read();
        const json s = f.contains("sfc") && f["sfc"].is_object() ? f["sfc"] : json::object();
        g_sfc_when.store(s.value("when", 0LL));
        int st = s.value("state", (int)SFC_NONE);
        if (st == SFC_SCANNING || st == SFC_REPAIRING) st = SFC_NONE;   // cut short by a restart
        g_sfc_state.store(st);
    }
    percent = g_sfc_pct.load();
    when = g_sfc_when.load();
    return g_sfc_state.load();
}

void sfc_start(bool repair)
{
    int pct; long long when;
    const int st = sfc_state(pct, when);
    if (st == SFC_SCANNING || st == SFC_REPAIRING) return;
    g_sfc_state.store(repair ? SFC_REPAIRING : SFC_SCANNING);
    g_sfc_pct.store(0);
    std::thread([repair]() {
        try {
            if (repair) {
                log_msg("[SFC] Repairing Windows' repair source (DISM). This can take 10 to 30 minutes...");
                const std::string out = run_tool_progress(L"dism /Online /Cleanup-Image /RestoreHealth");
                std::string tail;
                for (const auto& line : str_split(out, '\n'))
                    if (!trim(line).empty() && trim(line).find('%') == std::string::npos) tail = trim(line);
                if (!tail.empty()) log_msg("[DISM] " + tail);
                g_sfc_state.store(SFC_SCANNING);
            }
            log_msg("[SFC] Checking Windows' files. This takes 5 to 15 minutes; you can keep using your PC.");
            const int r = sfc_scan_once();
            sfc_save(r);
            log_msg(r == SFC_CLEAN ? "[SFC] No damaged Windows files found"
                  : r == SFC_REPAIRED ? "[SFC] Damaged Windows files were found and repaired. Restart to finish."
                  : r == SFC_DAMAGED ? "[SFC] Found damaged files it couldn't repair. Try Repair in System checks."
                  : r == SFC_FAILED ? "[SFC] System File Checker couldn't run. Restart, then try again."
                  : "[SFC] Done (its message is above)");
        }
        catch (...) { sfc_save(SFC_FAILED); }
        g_sfc_pct.store(-1);
    }).detach();
}

// ---- Strict offline mode: Windows Firewall blocks Optimizer ----
// Basic offline mode is Optimizer's own promise (http_request refuses). Strict adds two
// firewall rules on optimizer.exe, in and out, so Windows enforces it even if a bug or a
// future feature tried. The firewall is only ever touched when the user picks Strict;
// system_fixes.json "firewall" records the rules exist, so uninstall can take them out.
static const wchar_t* FW_RULES[] = { L"Optimizer offline mode (outbound)", L"Optimizer offline mode (inbound)" };
static std::atomic<int> g_fw_state{ 0 };   // 0 no rule, 1 blocking, 2 rule but the firewall is off here, 3 failed

static int fw_set(bool on)
{
    const HRESULT hc = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int state = 3;
    INetFwPolicy2* pol = nullptr;
    INetFwRules* rules = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2), (void**)&pol))
        && SUCCEEDED(pol->get_Rules(&rules))) {
        for (auto name : FW_RULES) {   // out with the old ones first, so a moved exe gets fresh rules
            BSTR n = SysAllocString(name);
            for (int i = 0; i < 4; ++i) {
                INetFwRule* r = nullptr;
                if (FAILED(rules->Item(n, &r))) break;
                r->Release();
                rules->Remove(n);
            }
            SysFreeString(n);
        }
        state = 0;
        if (on) {
            wchar_t exe[MAX_PATH]{};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            bool ok = true;
            for (int i = 0; i < 2; ++i) {
                INetFwRule* r = nullptr;
                if (FAILED(CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwRule), (void**)&r))) { ok = false; break; }
                BSTR n = SysAllocString(FW_RULES[i]), app = SysAllocString(exe),
                     desc = SysAllocString(L"Added by Optimizer's Strict offline mode. Set Offline mode to Off or Basic in Optimizer to remove it.");
                r->put_Name(n);
                r->put_Description(desc);
                r->put_ApplicationName(app);
                r->put_Direction(i == 0 ? NET_FW_RULE_DIR_OUT : NET_FW_RULE_DIR_IN);
                r->put_Action(NET_FW_ACTION_BLOCK);
                r->put_Profiles(NET_FW_PROFILE2_ALL);
                r->put_Enabled(VARIANT_TRUE);
                ok = SUCCEEDED(rules->Add(r)) && ok;
                SysFreeString(n); SysFreeString(app); SysFreeString(desc);
                r->Release();
            }
            state = ok ? 1 : 3;
            long profiles = 0;   // a rule does nothing where the firewall itself is off
            if (ok && SUCCEEDED(pol->get_CurrentProfileTypes(&profiles)))
                for (NET_FW_PROFILE_TYPE2 p : { NET_FW_PROFILE2_DOMAIN, NET_FW_PROFILE2_PRIVATE, NET_FW_PROFILE2_PUBLIC }) {
                    VARIANT_BOOL en = VARIANT_TRUE;
                    if ((profiles & p) && SUCCEEDED(pol->get_FirewallEnabled(p, &en)) && en == VARIANT_FALSE) state = 2;
                }
        }
    }
    if (rules) rules->Release();
    if (pol) pol->Release();
    if (SUCCEEDED(hc)) CoUninitialize();
    return state;
}

void firewall_block_self(bool on)
{
    json f = fixes_read();
    if (!on && !f.contains("firewall")) { g_fw_state.store(0); return; }   // never added: leave the firewall alone
    if (on) { f["firewall"] = true; fixes_write(f); }   // recorded before the rules exist
    const int st = fw_set(on);
    g_fw_state.store(st);
    if (!on && st == 0) { f.erase("firewall"); fixes_write(f); }
    log_msg(on ? (st == 1 ? "[OFFLINE] Windows Firewall now blocks Optimizer (Strict offline mode)"
                 : st == 2 ? "[OFFLINE] Firewall rule added, but Windows Firewall is off on this network, so only Basic applies"
                 : "[WARN] [OFFLINE] Couldn't add the firewall rule; Basic offline mode still applies")
               : st == 0 ? "[OFFLINE] Firewall rule removed" : "[WARN] [OFFLINE] Couldn't remove the firewall rule");
}

int firewall_self_state() { return g_fw_state.load(); }

void firewall_sync()
{
    if (offline_level() == 2) firewall_block_self(true);   // refresh: the exe may have moved
    else if (fixes_read().contains("firewall")) firewall_block_self(false);   // e.g. config reset while Strict
}

void undo_all_system_fixes()
{
    always_undo_all();
    const json f = fixes_read();
    if (f.contains("net") || f.contains("eee")) fix_net_undo();
    if (f.contains("timer")) fix_timer(false);
    if (f.contains("mmcss")) fix_mmcss(false);
    if (f.contains("defender_self")) undo_defender_self();
    if (f.contains("netspeed")) fix_net_speed(false);
    if (f.contains("firewall")) firewall_block_self(false);
    if (f.contains("boottimer")) fix_boot_timer(false);
    if (f.contains("priosep")) fix_priority_split(false);
}

RamInfo ram_info()
{
    RamInfo r;
    const DWORD size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    if (!size) return r;
    std::vector<BYTE> buf(size);
    if (GetSystemFirmwareTable('RSMB', 0, buf.data(), size) != size || size < 8) return r;
    const DWORD len = *reinterpret_cast<DWORD*>(&buf[4]);
    const BYTE* p = &buf[8];
    const BYTE* end = p + std::min<DWORD>(len, size - 8);
    while (p + 4 <= end) {
        const BYTE type = p[0], flen = p[1];
        if (flen < 4 || p + flen > end) break;
        // the string set follows the formatted area, ending in two zero bytes
        const BYTE* str = p + flen;
        std::vector<std::string> strings;
        const BYTE* q = str;
        while (q < end && *q) { const char* sz = (const char*)q; strings.push_back(sz); q += strlen(sz) + 1; }
        const BYTE* next = q + 1;
        if (q == str) next = q + 2;
        auto word = [&](int off) -> int { return off + 1 < flen ? (int)(p[off] | (p[off + 1] << 8)) : 0; };
        if (type == 3 && flen > 5) {
            const int ch = p[5] & 0x7F;
            r.laptop = ch == 8 || ch == 9 || ch == 10 || ch == 14 || ch == 30 || ch == 31 || ch == 32;
        }
        if (type == 17 && flen > 0x15 && word(0x0C) != 0 && word(0x0C) != 0xFFFF) {   // populated slot
            const int mtype = p[0x12];
            if (mtype == 0x1A) r.ddr = 4; else if (mtype == 0x22 || mtype == 0x23) r.ddr = 5; else if (mtype == 0x18) r.ddr = 3;
            int speed = word(0x15);
            int conf = flen > 0x21 ? word(0x20) : 0;
            if (speed == 0xFFFF && flen >= 0x58) speed = *reinterpret_cast<const DWORD*>(p + 0x54);
            if (conf == 0xFFFF && flen >= 0x5C) conf = *reinterpret_cast<const DWORD*>(p + 0x58);
            if (conf > 0) r.configured = r.configured ? std::min(r.configured, conf) : conf;
            r.rated = std::max(r.rated, speed);
            const int pn = flen > 0x1A ? p[0x1A] : 0;
            if (pn > 0 && pn <= (int)strings.size()) {   // a 4-digit speed in the part number
                const std::string& s = strings[pn - 1];
                for (size_t i = 0; i + 4 <= s.size(); ++i) {
                    if (!isdigit((unsigned char)s[i]) || (i > 0 && isdigit((unsigned char)s[i - 1]))) continue;
                    size_t j = i;
                    while (j < s.size() && isdigit((unsigned char)s[j])) ++j;
                    if (j - i != 4) continue;
                    const int v = std::stoi(s.substr(i, 4));
                    if (v >= 1600 && v <= 9600 && (v % 100 == 0 || v % 100 == 33 || v % 100 == 66)) r.rated = std::max(r.rated, v);
                }
            }
        }
        p = next;
    }
    return r;
}

// ---- Memory integrity (HVCI) ----
bool memory_integrity_on()
{
    struct { ULONG Length; ULONG CodeIntegrityOptions; } ci{ 8, 0 };
    typedef LONG(NTAPI* NtQSI)(ULONG, PVOID, ULONG, PULONG);
    auto q = reinterpret_cast<NtQSI>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    if (!q || q(103 /* SystemCodeIntegrityInformation */, &ci, sizeof(ci), nullptr) != 0) return false;
    return (ci.CodeIntegrityOptions & 0x400) != 0;   // CODEINTEGRITY_OPTION_HVCI_KMCI_ENABLED
}

// ---- Defender exclusion for Optimizer itself ----
// Until 3.4 a button added optimizer.exe to Defender's exclusions. It's gone: a program that asks to be
// skipped by the antivirus is what malware does, and a build Defender flags is removed before anyone
// gets to click it. This takes off the exclusion an older version added (Undo, and uninstall).
void undo_defender_self()
{
    json f = fixes_read();
    if (!f.contains("defender_self") || !f["defender_self"].is_string()) return;
    const std::wstring p = to_wide(f["defender_self"].get<std::string>());
    if (wmi_call(DEFENDER_NS, L"MSFT_MpPreference", L"Remove", { WmiArg(L"ExclusionPath", std::vector<std::wstring>{ p }) }))
        log_msg("[FIX] Defender exclusion for Optimizer removed");
    else log_msg("[FIX] Couldn't remove the Defender exclusion for Optimizer");
    f.erase("defender_self");
    fixes_write(f);
}
