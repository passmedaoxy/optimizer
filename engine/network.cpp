// network.cpp: Network tweaks: Nagle, NIC power saving, TCP auto-tuning / ECN / RSS, QoS and DSCP, Wi-Fi scan pause.
#include "pch.h"
#include "engine.h"

// ============================================================
// NETWORK OPTIMIZATIONS
// ============================================================

// Nagle's algorithm (per adapter): HKLM\SYSTEM\CurrentControlSet\Services\Tcpip\Parameters\
// Interfaces\{GUID}, TcpAckFrequency = 1, TCPNoDelay = 1. Windows only reads them when the adapter
// starts, so it's a Keep on item, not a session tweak. These are the TCP/IP interfaces that have an
// address: where the values go.
std::vector<std::wstring> nagle_interface_keys()
{
    std::vector<std::wstring> out;
    const std::wstring base = L"SYSTEM\\CurrentControlSet\\Services\\Tcpip\\Parameters\\Interfaces";
    HKEY interfaces_key;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, base.c_str(), 0, KEY_READ, &interfaces_key) != ERROR_SUCCESS) return out;
    wchar_t subkey_name[256];
    for (DWORD index = 0;; ++index) {
        DWORD name_len = 256;
        if (RegEnumKeyExW(interfaces_key, index, subkey_name, &name_len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        const std::wstring full_path = base + L"\\" + subkey_name;
        HKEY iface_key;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, full_path.c_str(), 0, KEY_READ, &iface_key) != ERROR_SUCCESS) continue;
        DWORD data_size = 0;
        const bool has_ip = RegQueryValueExW(iface_key, L"DhcpIPAddress", nullptr, nullptr, nullptr, &data_size) == ERROR_SUCCESS ||
                            RegQueryValueExW(iface_key, L"IPAddress", nullptr, nullptr, nullptr, &data_size) == ERROR_SUCCESS;
        RegCloseKey(iface_key);
        if (has_ip) out.push_back(full_path);
    }
    RegCloseKey(interfaces_key);
    return out;
}

// Network adapters (their driver keys): where PnPCapabilities goes (network adapter power saving).
// Read when the adapter starts, so it's a Keep on item too.
std::vector<std::wstring> nic_adapter_keys()
{
    std::vector<std::wstring> out;
    const std::wstring base = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4D36E972-E325-11CE-BFC1-08002BE10318}";
    HKEY net_class;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, base.c_str(), 0, KEY_READ, &net_class) != ERROR_SUCCESS) return out;
    wchar_t subkey_name[256];
    for (DWORD index = 0;; ++index) {
        DWORD name_len = 256;
        if (RegEnumKeyExW(net_class, index, subkey_name, &name_len, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (wcsncmp(subkey_name, L"Properties", 10) == 0) continue;
        const std::wstring full_path = base + L"\\" + subkey_name;
        DWORD data_size = 0;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, full_path.c_str(), L"DriverDesc", RRF_RT_REG_SZ, nullptr, nullptr, &data_size) == ERROR_SUCCESS)
            out.push_back(full_path);
    }
    RegCloseKey(net_class);
    return out;
}

// ============================================================
// ADVANCED NETWORK OPTIMIZATIONS
// ============================================================

// One "Name : value" line of `netsh interface tcp show global`, if its value is one of
// `allowed`; empty otherwise. On Windows in another language the labels differ, so the
// value can't be read: then the tweak is skipped, because a value we can't read is a
// value we couldn't put back. (Guessing "normal" / "enabled" used to restore Windows
// defaults over whatever the user had.)
static std::atomic<bool> g_netsh_changed{ false };   // a set just ran: read netsh again

static std::string netsh_tcp_global(const char* label, std::initializer_list<const char*> allowed)
{
    // One netsh run serves every value read within a few seconds, whichever thread asks (the
    // session, the System check), until something is set
    static std::mutex s_mutex;
    std::lock_guard<std::mutex> lk(s_mutex);
    static std::string s_out;
    static ULONGLONG s_at = 0;
    if (s_out.empty() || GetTickCount64() - s_at > 5000 || g_netsh_changed.exchange(false)) {
        s_out = run_system_tool_output(L"netsh interface tcp show global");
        s_at = GetTickCount64();
    }
    std::string out;
    std::istringstream lines(s_out);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find(label) == std::string::npos) continue;
        const size_t colon = line.find(':');
        const std::string v = colon == std::string::npos ? "" : to_lower(trim(line.substr(colon + 1)));
        for (const char* a : allowed) if (v == a) out = v;
        break;
    }
    return out;
}

static bool one_of(const std::string& v, std::initializer_list<const char*> allowed)
{
    for (const char* a : allowed) if (v == a) return true;
    return false;
}

// What netsh can report (and what may go into a command line) for each setting Optimizer touches.
// TCP auto-tuning: sessions leave it alone (until 3.2 they restricted it, which capped download
// speed); the System check below can set it back to normal.
#define AUTOTUNING_LEVELS { "normal", "disabled", "highlyrestricted", "restricted", "experimental" }
#define ECN_VALUES { "enabled", "disabled", "default" }
#define RSS_VALUES { "enabled", "disabled" }

// ---- Download speed: auto-tuning and RSS, for the System check ----
// The two global TCP settings that decide how fast downloads can go, as netsh reports them
// ("" when unreadable, e.g. Windows in another language).
void tcp_speed_settings(std::string& autotuning, std::string& rss)
{
    autotuning = netsh_tcp_global("Receive Window Auto-Tuning Level", AUTOTUNING_LEVELS);
    rss = netsh_tcp_global("Receive-Side Scaling State", RSS_VALUES);
}

// Sets them (only known values go into the command line). True if both were set.
bool set_tcp_speed_settings(const std::string& autotuning, const std::string& rss)
{
    if (!one_of(autotuning, AUTOTUNING_LEVELS) || !one_of(rss, RSS_VALUES)) return false;
    const bool a = run_system_tool(L"netsh interface tcp set global autotuninglevel=" + to_wide(autotuning)) == 0;
    const bool b = run_system_tool(L"netsh interface tcp set global rss=" + to_wide(rss)) == 0;
    g_netsh_changed.store(true);
    return a && b;
}

// ---- The net_advanced tweak ----
static const wchar_t* PSCHED_KEY = L"SOFTWARE\\Policies\\Microsoft\\Windows\\Psched";

// netsh's global TCP settings as a kind of change ("netsh", key = the netsh parameter). Only the
// listed values ever go into a command line; one that can't be read (Windows in another
// language) can't be changed either.
static std::string netsh_read(const std::wstring& key)
{
    if (key == L"ecncapability") return netsh_tcp_global("ECN Capability", ECN_VALUES);
    if (key == L"rss") return netsh_tcp_global("Receive-Side Scaling State", RSS_VALUES);
    if (key == L"autotuninglevel") return netsh_tcp_global("Receive Window Auto-Tuning Level", AUTOTUNING_LEVELS);   // only a note from 3.1 or older
    return "";
}

static bool netsh_allowed(const std::wstring& key, const std::string& v)
{
    return key == L"ecncapability" ? one_of(v, ECN_VALUES) : key == L"rss" ? one_of(v, RSS_VALUES)
         : key == L"autotuninglevel" ? one_of(v, AUTOTUNING_LEVELS) : false;
}

void register_netsh_kind()
{
    fw::register_kind("netsh", {
        [](const fw::Change& c, fw::Value& out) {
            const std::string v = netsh_read(c.key);
            if (v.empty()) return false;
            out = fw::Value::text(to_wide(v));
            return true;
        },
        [](const fw::Change& c, const fw::Value& v) {
            const std::string s = to_narrow(value_text(v));
            if (!netsh_allowed(c.key, s)) return false;
            const int r = run_system_tool(L"netsh interface tcp set global " + c.key + L"=" + to_wide(s));
            g_netsh_changed.store(true);   // the read-back runs netsh again
            return r == 0;
        } });
}

// Advanced network: ECN off and RSS on (only when they're readable and not already so), the
// QoS bandwidth reserve off, and a QoS policy tagging the game's packets DSCP 46 (a key of its
// own, made and removed with its values)
std::vector<fw::Change> net_advanced_changes(const std::string& game_exe)
{
    std::vector<fw::Change> ch;
    const std::string ecn = netsh_read(L"ecncapability"), rss = netsh_read(L"rss");
    if (!ecn.empty() && ecn != "disabled") ch.push_back(fw::Change::custom("netsh", L"ecncapability", L"", fw::Value::text(L"disabled")));
    if (!rss.empty() && rss != "enabled") ch.push_back(fw::Change::custom("netsh", L"rss", L"", fw::Value::text(L"enabled")));
    ch.push_back(fw::Change::reg_dword(HKEY_LOCAL_MACHINE, PSCHED_KEY, L"NonBestEffortLimit", 0));
    if (!game_exe.empty()) {
        const std::wstring k = std::wstring(DSCP_POLICY_KEY) + L"\\" + DSCP_POLICY_PREFIX + to_wide(game_exe);
        ch.push_back(fw::Change::reg_key(HKEY_LOCAL_MACHINE, k, true));
        for (const auto& [name, val] : std::vector<std::pair<const wchar_t*, std::wstring>>{
                 { L"Version", L"1.0" }, { L"ApplicationName", to_wide(game_exe) }, { L"Protocol", L"*" }, { L"LocalPort", L"*" },
                 { L"RemotePort", L"*" }, { L"LocalIP", L"*" }, { L"RemoteIP", L"*" } })
            ch.push_back(fw::Change::reg_text(HKEY_LOCAL_MACHINE, k, name, val));
        ch.push_back(fw::Change::reg_dword(HKEY_LOCAL_MACHINE, k, L"DSCPValue", 46));            // EF: the highest priority
        ch.push_back(fw::Change::reg_dword(HKEY_LOCAL_MACHINE, k, L"ThrottleRate", 0xFFFFFFFF));  // no throttle
    }
    return ch;
}

// ---- DNS Cache Flush ----
void flush_dns_cache()
{
    // The same call ipconfig /flushdns makes, without starting ipconfig
    typedef BOOL(WINAPI* DnsFlushFn)();
    HMODULE dns = LoadLibraryExW(L"dnsapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto flush = dns ? reinterpret_cast<DnsFlushFn>(GetProcAddress(dns, "DnsFlushResolverCache")) : nullptr;
    const bool ok = flush && flush();
    if (dns) FreeLibrary(dns);
    log_msg(ok ? "[NET-ADV] DNS cache flushed" : "[NET-ADV] DNS flush failed");
}

// ============================================================
// WI-FI BACKGROUND SCANNING
// ============================================================
// Even while connected, Windows scans for other networks about once a minute. Each
// scan tunes the radio away from your network for a moment, which shows up in games
// as a ping spike every minute or so. The WLAN API pauses background scans and turns
// on streaming mode (made for exactly this) while we hold a handle. Only connected
// adapters are touched, and wlanapi.dll is only loaded while it's in use.
static HMODULE g_wlanapi = nullptr;
static HANDLE  g_wlan = nullptr;

template <class F> static F wlan_fn(HMODULE m, const char* name) { return m ? reinterpret_cast<F>(GetProcAddress(m, name)) : nullptr; }

static HMODULE wlan_module() { return LoadLibraryExW(L"wlanapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); }

// scanning = false: pause on connected adapters. true: back on for every adapter.
static int wlan_set_all(HMODULE m, HANDLE h, bool scanning)
{
    auto enum_fn = wlan_fn<decltype(&WlanEnumInterfaces)>(m, "WlanEnumInterfaces");
    auto set_fn = wlan_fn<decltype(&WlanSetInterface)>(m, "WlanSetInterface");
    auto free_fn = wlan_fn<decltype(&WlanFreeMemory)>(m, "WlanFreeMemory");
    if (!enum_fn || !set_fn || !free_fn) return 0;
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (enum_fn(h, nullptr, &list) != ERROR_SUCCESS || !list) return 0;
    int n = 0;
    for (DWORD i = 0; i < list->dwNumberOfItems; ++i) {
        const WLAN_INTERFACE_INFO& it = list->InterfaceInfo[i];
        if (!scanning && it.isState != wlan_interface_state_connected) continue;
        BOOL scan = scanning ? TRUE : FALSE, stream = scanning ? FALSE : TRUE;
        if (set_fn(h, &it.InterfaceGuid, wlan_intf_opcode_background_scan_enabled, sizeof(scan), &scan, nullptr) == ERROR_SUCCESS) ++n;
        set_fn(h, &it.InterfaceGuid, wlan_intf_opcode_media_streaming_mode, sizeof(stream), &stream, nullptr);
    }
    free_fn(list);
    return n;
}

static HANDLE wlan_open(HMODULE m)
{
    auto open_fn = wlan_fn<decltype(&WlanOpenHandle)>(m, "WlanOpenHandle");
    DWORD ver = 0;
    HANDLE h = nullptr;
    if (!open_fn || open_fn(2, nullptr, &ver, &h) != ERROR_SUCCESS) return nullptr;
    return h;
}

static void wlan_close(HMODULE m, HANDLE h)
{
    if (auto close_fn = wlan_fn<decltype(&WlanCloseHandle)>(m, "WlanCloseHandle")) close_fn(h, nullptr);
}

int wifi_adapter_count()
{
    static const int count = [] {
        HMODULE m = wlan_module();
        if (!m) return 0;
        int n = 0;
        if (HANDLE h = wlan_open(m)) {
            auto enum_fn = wlan_fn<decltype(&WlanEnumInterfaces)>(m, "WlanEnumInterfaces");
            auto free_fn = wlan_fn<decltype(&WlanFreeMemory)>(m, "WlanFreeMemory");
            PWLAN_INTERFACE_INFO_LIST list = nullptr;
            if (enum_fn && free_fn && enum_fn(h, nullptr, &list) == ERROR_SUCCESS && list) { n = (int)list->dwNumberOfItems; free_fn(list); }
            wlan_close(m, h);
        }
        FreeLibrary(m);   // loaded again only while scanning is actually paused
        return n;
    }();
    return count;
}

void pause_wifi_scanning()
{
    if (g_wlan) return;
    g_wlanapi = wlan_module();
    g_wlan = g_wlanapi ? wlan_open(g_wlanapi) : nullptr;
    const int n = g_wlan ? wlan_set_all(g_wlanapi, g_wlan, false) : 0;
    if (n > 0) {
        log_msg("[WIFI] Background scanning paused on " + std::to_string(n) + " adapter(s)");
        return;
    }
    if (g_wlan) wlan_close(g_wlanapi, g_wlan);
    if (g_wlanapi) FreeLibrary(g_wlanapi);
    g_wlan = nullptr; g_wlanapi = nullptr;
    log_msg("[WIFI] Not connected over Wi-Fi, nothing to pause");
}

// force: after a crash our handle is gone, so switch scanning back on everywhere.
void restore_wifi_scanning(bool force)
{
    if (!g_wlan && !force) return;
    HMODULE m = g_wlanapi ? g_wlanapi : wlan_module();
    HANDLE h = g_wlan ? g_wlan : (m ? wlan_open(m) : nullptr);
    if (h) {
        wlan_set_all(m, h, true);
        wlan_close(m, h);
        log_msg("[WIFI] Background scanning back on");
    }
    if (m) FreeLibrary(m);
    g_wlan = nullptr; g_wlanapi = nullptr;
}
