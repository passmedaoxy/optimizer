// core.cpp: Paths, global state, constants, string, json and registry helpers, run state, admin check, WMI.
#include "pch.h"
#include "engine.h"
#include "version.h"
#include "../fork.h"
#include <sddl.h>      // SIDs and permissions as text
#include <aclapi.h>    // GetSecurityInfo

 // ============================================================
 // MANUAL WIN32 API DECLARATIONS
 // These APIs require Win10+ but are not always exposed by windows.h
 // Declaring them explicitly avoids _WIN32_WINNT version issues
 // ============================================================

#ifndef PROCESS_POWER_THROTTLING_CURRENT_VERSION
typedef struct _PROCESS_POWER_THROTTLING_STATE {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
} PROCESS_POWER_THROTTLING_STATE;
static constexpr ULONG PROCESS_POWER_THROTTLING_CURRENT_VERSION = 1;
static constexpr ULONG PROCESS_POWER_THROTTLING_EXECUTION_SPEED = 0x1;
#endif

#ifndef ProcessPowerThrottling
#pragma warning(push)
#pragma warning(disable: 4005)
#define ProcessPowerThrottling ((PROCESS_INFORMATION_CLASS)4)
#pragma warning(pop)
#endif
PSetProcessInformation_t g_SetProcessInformation_fn = nullptr;
PGetSystemCpuSetInformation_t  g_GetSystemCpuSetInformation_fn = nullptr;
PSetProcessDefaultCpuSets_t    g_SetProcessDefaultCpuSets_fn = nullptr;

void init_win10_apis()
{
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    g_SetProcessInformation_fn =
        reinterpret_cast<PSetProcessInformation_t>(
            GetProcAddress(k32, "SetProcessInformation"));
    g_GetSystemCpuSetInformation_fn =
        reinterpret_cast<PGetSystemCpuSetInformation_t>(
            GetProcAddress(k32, "GetSystemCpuSetInformation"));
    g_SetProcessDefaultCpuSets_fn =
        reinterpret_cast<PSetProcessDefaultCpuSets_t>(
            GetProcAddress(k32, "SetProcessDefaultCpuSets"));
}

// ============================================================
// CONSTANTS
// ============================================================

const std::string VERSION = OPT_VERSION_STR;   // from version.h; full number for comparisons, show it with display_version() ("3.2")

// Where feedback, crash and freeze reports go when you click Send. Since 3.2 it's the feedback
// relay (relay/feedback-worker.js, a Cloudflare Worker that alone knows the Discord webhook), so
// its address is no secret and sits in the exe as plain text (until 3.4 it was scrambled, from
// when it still was the webhook). The official build's address isn't in the repo, so that other
// builds don't send their reports here. For feedback in your own build, create webhook_secret.h
// in engine/ (next to this file) with a single line:
//     #define FEEDBACK_WEBHOOK_URL_VALUE "https://optimizer-feedback.<you>.workers.dev"
// Without that file, the placeholder below leaves feedback cleanly disabled.
#if defined(__has_include)
#  if __has_include("webhook_secret.h")
#    include "webhook_secret.h"
#  endif
#endif
#ifndef FEEDBACK_WEBHOOK_URL_VALUE
#  define FEEDBACK_WEBHOOK_URL_VALUE "PASTE_YOUR_DISCORD_WEBHOOK_URL_HERE"
#endif

const std::string FEEDBACK_WEBHOOK_URL = FEEDBACK_WEBHOOK_URL_VALUE;
const double  UI_DELAY_MS = 25.0;
static const int     WORKER_EXIT_NORMAL = 0;
const int     WORKER_EXIT_RELOAD = 100;
const double  HIGH_CPU_THRESHOLD = 85.0;
const double  HIGH_MEM_THRESHOLD = 90.0;
const double  LOW_CPU_THRESHOLD = 60.0;
const double  LOW_MEM_THRESHOLD = 80.0;
const int     RAM_CLEAN_DEFAULT_INTERVAL_SEC = 300;

// ============================================================
// PATHS
// ============================================================

fs::path APPDATA_DIR;
fs::path GAMES_FILE;
fs::path CLOSE_APPS_FILE;
fs::path REOPEN_APPS_FILE;
fs::path PROCESS_GROUPS_FILE;
fs::path CONFIG_FILE;
fs::path PRESETS_FILE;
fs::path LOG_PATH;
fs::path RUN_STATE_FILE;
fs::path NOTES_FILE;   // restore_notes.json: a version before 3.4's originals (adopt_old_notes moves them into the store)
fs::path SAFE_DIR;         // what Optimizer writes back into Windows, where only administrators can change it (below)
fs::path ORIGINALS_FILE;   // SAFE_DIR/originals.json: the store
fs::path FIXES_FILE;       // SAFE_DIR/system_fixes.json: one-time fixes from the System checks card (kept until Undo)
fs::path HISTORY_FILE;
fs::path NEVER_ASK_FILE;
fs::path PROFILES_DIR;
fs::path THEMES_FILE;
fs::path STATS_FILE;   // lifetime totals (session_history.txt only keeps the last 50)

static std::wstring user_sid()
{
    std::wstring out;
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return out;
    BYTE buf[SECURITY_MAX_SID_SIZE + sizeof(TOKEN_USER)]{};
    DWORD n = 0;
    LPWSTR s = nullptr;
    if (GetTokenInformation(tok, TokenUser, buf, sizeof(buf), &n) && ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf)->User.Sid, &s)) {
        out = s;
        LocalFree(s);
    }
    CloseHandle(tok);
    return out;
}

void init_paths()
{
    wchar_t local_app[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, local_app);
    APPDATA_DIR = fs::path(local_app) / L"Optimizer";
    GAMES_FILE = APPDATA_DIR / "games.json";
    CLOSE_APPS_FILE = APPDATA_DIR / "close_apps.json";
    REOPEN_APPS_FILE = APPDATA_DIR / "reopen_apps.json";
    PROCESS_GROUPS_FILE = APPDATA_DIR / "process_groups.json";
    CONFIG_FILE = APPDATA_DIR / "config.json";
    PRESETS_FILE = APPDATA_DIR / "presets.json";
    LOG_PATH = APPDATA_DIR / "optimizer.log";
    RUN_STATE_FILE = APPDATA_DIR / "run_state.json";
    NOTES_FILE = APPDATA_DIR / "restore_notes.json";
    wchar_t program_data[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, 0, program_data);
    // One per user, like the folder in AppData. Not plain "Optimizer": other apps have that name.
    SAFE_DIR = fs::path(program_data) / (L"Optimizer-" OPT_W(OPT_PUBLISHER)) / user_sid();
    ORIGINALS_FILE = SAFE_DIR / "originals.json";
    FIXES_FILE = SAFE_DIR / "system_fixes.json";
    HISTORY_FILE = APPDATA_DIR / "session_history.txt";
    NEVER_ASK_FILE = APPDATA_DIR / "never_ask.json";
    PROFILES_DIR = APPDATA_DIR / "profiles";
    THEMES_FILE = APPDATA_DIR / "themes.json";
    STATS_FILE = APPDATA_DIR / "stats.json";
}

// ============================================================
// THE PROTECTED FOLDER
// ============================================================
// Optimizer runs as administrator, and everything in AppData can be changed by any program the user
// runs. So what it writes back into Windows (the originals, the one-time fixes) is kept in
// %ProgramData%\Optimizer-<publisher>\<the user's SID>, which only administrators can change: otherwise a program
// without those rights could write its own "original" there and have Optimizer put it into Windows.
// What stays in AppData (config, games, presets) only picks from things Optimizer knows.

// A folder of our own making: owned by administrators, and nobody else may change anything in it.
// Anyone can create a folder in ProgramData, so one that's already there is checked, not trusted.
static bool only_admins_write(const fs::path& dir)
{
    HANDLE h = CreateFileW(dir.c_str(), READ_CONTROL | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    bool ok = GetFileInformationByHandle(h, &info) && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
              !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&   // a link to somewhere else
              GetSecurityInfo(h, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &acl, nullptr, &sd) == ERROR_SUCCESS;
    CloseHandle(h);
    auto trusted = [](PSID s) { return IsWellKnownSid(s, WinBuiltinAdministratorsSid) || IsWellKnownSid(s, WinLocalSystemSid); };
    ok = ok && owner && trusted(owner) && acl;   // no list at all means everyone may do anything
    const DWORD change = FILE_WRITE_DATA | FILE_APPEND_DATA | FILE_WRITE_EA | FILE_WRITE_ATTRIBUTES | FILE_DELETE_CHILD |
                         DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL | MAXIMUM_ALLOWED;
    for (DWORD i = 0; ok && i < acl->AceCount; ++i) {
        void* p = nullptr;
        if (!GetAce(acl, i, &p)) { ok = false; break; }
        const ACE_HEADER* a = static_cast<ACE_HEADER*>(p);
        if (a->AceType == ACCESS_DENIED_ACE_TYPE) continue;
        ACCESS_ALLOWED_ACE* allow = static_cast<ACCESS_ALLOWED_ACE*>(p);
        ok = a->AceType == ACCESS_ALLOWED_ACE_TYPE && (trusted(&allow->SidStart) || !(allow->Mask & change));
    }
    if (sd) LocalFree(sd);
    return ok;
}

// Made with these permissions from the start, so there's no moment another program could get in
static std::string make_admin_folder(const fs::path& dir, const std::wstring& sddl)
{
    for (int tries = 0; tries < 2; ++tries) {
        SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, FALSE };
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sa.lpSecurityDescriptor, nullptr))
            return "its permissions couldn't be set up (error " + std::to_string(GetLastError()) + ")";
        const bool made = CreateDirectoryW(dir.c_str(), &sa) != 0;
        const DWORD err = GetLastError();
        LocalFree(sa.lpSecurityDescriptor);
        if (!made && err != ERROR_ALREADY_EXISTS) return "it couldn't be created (error " + std::to_string(err) + ")";
        if (only_admins_write(dir)) return "";
        if (made) break;
        // Something that was already there and that others can change: moved aside, and a new one made
        fs::path aside = dir;
        aside += L".not-trusted-" + std::to_wstring(GetTickCount64());
        if (!MoveFileExW(dir.c_str(), aside.c_str(), 0))
            return "another program made it, and it couldn't be moved aside (error " + std::to_string(GetLastError()) + ")";
        log_msg("[WARN] " + to_narrow(dir.wstring()) + " could be changed by other programs, so it wasn't used. It's now called " + to_narrow(aside.filename().wstring()));
    }
    return "other programs can still change it";
}

// At startup, before anything in it is read. Returns what's wrong, or "".
std::string prepare_safe_dir()
{
    // Administrators and Windows: everything. The owner's own rights (OW) are cut down to reading, so
    // owning a file in it is no way in either. This user can read it, so Explorer never has to ask for more.
    const std::wstring base = L"O:BAG:BAD:P(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)(A;OICI;0x1200a9;;;OW)";
    const std::wstring sid = user_sid();
    if (sid.empty() || SAFE_DIR.empty()) return "Windows didn't say which user this is";
    if (const std::string why = make_admin_folder(SAFE_DIR.parent_path(), base + L"(A;;0x1200a9;;;BU)"); !why.empty()) return why;
    return make_admin_folder(SAFE_DIR, base + L"(A;OICI;0x1200a9;;;" + sid + L")");
}

// ============================================================
// GLOBAL STATE
// ============================================================

std::atomic<bool> g_paused{ false };
std::atomic<bool> g_running{ true };
std::atomic<bool> g_relaunch_pending{ false };
std::atomic<int>  g_exit_code{ WORKER_EXIT_NORMAL };
std::atomic<bool> g_console_muted{ false };

// Console view mode: 0 = not set, 1 = clean, 2 = debug
std::atomic<int>  g_view_mode{ 0 };
const int         VIEW_CLEAN = 1;
const int         VIEW_DEBUG = 2;

bool is_clean() { return g_view_mode.load() == VIEW_CLEAN; }

std::string g_current_game_name;
std::vector<std::string> g_companion_games;   // other listed games optimized alongside it (g_game_name_mutex)
std::mutex  g_game_name_mutex;

// Active-session tracking - powers the status panel, report card, restore verify
std::mutex               g_session_mutex;
std::vector<std::string> g_active_features;
std::chrono::steady_clock::time_point g_session_start_tp;
std::atomic<bool>        g_session_active{ false };

// Latest CPU / RAM load, sampled by the tray status loop and read by the UI
std::atomic<double>      g_last_cpu{ 0 };
std::atomic<double>      g_last_mem{ 0 };

HWND            g_tray_hwnd = nullptr;
NOTIFYICONDATAW g_nid = {};
const UINT      TRAY_ICON_MSG = WM_USER + 20;
const int       HOTKEY_PANIC = 0xB001;         // global Ctrl+Alt+R
const UINT      WM_PANIC_ENABLE = WM_APP + 1;  // (un)register from the tray thread
const UINT      WM_PANIC_DISABLE = WM_APP + 2;
const UINT      WM_SHOW_UI = WM_APP + 3;       // another copy was started: show this one's window

std::vector<std::wstring> g_closed_reopen_paths;   // apps the session closed, to open again
std::mutex g_reopen_mutex;

std::ofstream g_log_file;
std::mutex    g_log_mutex;

json       g_runtime_config;
json       g_presets_cache;
std::mutex g_config_lock;

HWND g_console_hwnd = nullptr;
std::vector<DiscoveryItem> g_pending_discovery;
std::mutex                 g_console_mutex;
std::atomic<bool>          g_discovery_enabled{ true };
PNtSetTimerResolution g_NtSetTimerResolution = nullptr;
ULONG g_timer_current_res = 0;

// ============================================================
// STRING HELPERS
// ============================================================

std::string to_lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), ::tolower);
    return s;
}

std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    return (a == std::string::npos) ? "" : s.substr(a, b - a + 1);
}

std::vector<std::string> str_split(const std::string& s, char delim)
{
    std::vector<std::string> out;
    std::istringstream ss(s);
    std::string tok;
    while (std::getline(ss, tok, delim)) {
        std::string t = trim(tok);
        if (!t.empty()) out.push_back(t);
    }
    return out;
}

std::wstring to_wide(const std::string& s)
{
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n);
    if (!w.empty() && w.back() == 0) w.pop_back();
    return w;
}

std::string to_narrow(const std::wstring& w)
{
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    if (!s.empty() && s.back() == 0) s.pop_back();
    return s;
}

// ============================================================
// RUN STATE
// ============================================================

// The session part of run_state.json: whether a game session is running, which game, and
// when the last one ended. If Windows goes down while one runs (or right after), the next
// start can tell that apart from Optimizer itself crashing, and say so (see g_freeze).
static json g_run_session = json::object();
static double g_run_started = 0;

void run_state_session(bool active, const std::string& game)
{
    g_run_session["session_active"] = active;
    g_run_session["session_game"] = game;
    if (!active) g_run_session["session_end"] = static_cast<double>(time(nullptr));
    write_run_state(false);
}

void write_run_state(bool clean_exit)
{
    try {
        (void)fs::create_directories(APPDATA_DIR);
        json data = g_run_session;
        if (!g_run_started) g_run_started = static_cast<double>(time(nullptr));
        data["version"] = VERSION;
        data["timestamp"] = g_run_started;   // when this run started
        data["pid"] = static_cast<int>(GetCurrentProcessId());
        data["clean_exit"] = clean_exit;
        std::ofstream f(RUN_STATE_FILE);
        f << data.dump(4);
    }
    catch (...) {}
}

// ============================================================
// JSON I/O
// ============================================================

json load_json_file(const fs::path& path, const json& fallback)
{
    try {
        std::ifstream f(path);
        if (!f.is_open()) return fallback;
        json j;
        f >> j;
        return j;
    }
    catch (const json::parse_error& e) {
        log_msg("[CONFIG-ERROR] Invalid JSON in " + path.string() + ": " + e.what());
        return fallback;
    }
    catch (...) {
        log_msg("[CONFIG-ERROR] Failed to read " + path.string());
        return fallback;
    }
}

// Written to a .tmp next to it, then swapped in, so a crash or power cut mid-write leaves the
// old file or the new one, never half of one. (Before 3.4 files were truncated and rewritten in place.)
bool save_json_file(const fs::path& path, const json& data)
{
    try {
        (void)fs::create_directories(path.parent_path());
        fs::path tmp = path;
        tmp += L".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            f << data.dump(4);
            f.flush();
            if (!f) { std::error_code ec; fs::remove(tmp, ec); return false; }
        }
        // Antivirus often opens a just-written file for a moment, and the swap fails while it does
        for (int i = 0; i < 20; ++i) {
            if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
            const DWORD err = GetLastError();
            if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION) break;
            Sleep(25);
        }
        std::error_code ec;
        fs::remove(tmp, ec);
        return false;
    }
    catch (...) { return false; }
}

// ============================================================
// REGISTRY VALUES AS JSON  (the originals in system_fixes.json, and in notes from before 3.4)
// ============================================================

static bool reg_read_raw(HKEY root, const std::wstring& key, const std::wstring& name, DWORD& type, std::vector<BYTE>& data)
{
    DWORD size = 0;
    const DWORD flags = RRF_RT_ANY | RRF_NOEXPAND;
    if (RegGetValueW(root, key.c_str(), name.c_str(), flags, &type, nullptr, &size) != ERROR_SUCCESS) return false;
    data.assign(size, 0);
    if (RegGetValueW(root, key.c_str(), name.c_str(), flags, &type, size ? data.data() : nullptr, &size) != ERROR_SUCCESS) return false;
    data.resize(size);
    return true;
}

static std::string hex_of(const std::vector<BYTE>& d)
{
    static const char* digits = "0123456789abcdef";
    std::string s;
    for (BYTE b : d) { s += digits[b >> 4]; s += digits[b & 15]; }
    return s;
}

static std::vector<BYTE> bytes_of(const std::string& h)
{
    std::vector<BYTE> d;
    for (size_t i = 0; i + 1 < h.size(); i += 2) d.push_back((BYTE)std::stoi(h.substr(i, 2), nullptr, 16));
    return d;
}

// A value as it is now: {"t": type, "d": hex bytes}, or null when there's no value.
json reg_snapshot(HKEY root, const std::wstring& key, const std::wstring& name)
{
    DWORD t = 0;
    std::vector<BYTE> d;
    return reg_read_raw(root, key, name, t, d) ? json{ { "t", t }, { "d", hex_of(d) } } : json();
}

// Puts a snapshot back exactly (deleting the value when there was none) and reads it back.
// A key that's gone (a removed device) counts as done, and isn't created again.
bool reg_restore_snapshot(HKEY root, const std::wstring& key, const std::wstring& name, const json& snap)
{
    HKEY k;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return true;
    RegCloseKey(k);
    if (snap.is_object()) {
        const DWORD t = snap.value("t", (DWORD)REG_NONE);
        const std::vector<BYTE> d = bytes_of(snap.value("d", std::string()));
        DWORD t2 = 0;
        std::vector<BYTE> d2;
        return RegSetKeyValueW(root, key.c_str(), name.c_str(), t, d.empty() ? nullptr : d.data(), (DWORD)d.size()) == ERROR_SUCCESS &&
               reg_read_raw(root, key, name, t2, d2) && t2 == t && d2 == d;
    }
    const LSTATUS s = RegDeleteKeyValueW(root, key.c_str(), name.c_str());
    return s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND;
}

// "HKLM\<key>|<name>": how a value is named in system_fixes.json and in notes from before 3.4
bool reg_path_parse(const std::string& id, HKEY& root, std::wstring& key, std::wstring& name)
{
    if (id.size() < 6) return false;
    root = id.rfind("HKCU\\", 0) == 0 ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
    const std::string rest = id.substr(5);
    const size_t bar = rest.find('|');
    if (bar == std::string::npos) return false;
    key = to_wide(rest.substr(0, bar));
    name = to_wide(rest.substr(bar + 1));
    return true;
}

// A snapshot as a framework value, to move it into the store
fw::Value snapshot_value(const json& s)
{
    if (!s.is_object()) return fw::Value::none();
    const std::vector<BYTE> d = bytes_of(s.value("d", std::string()));
    return fw::Value::bytes(s.value("t", (DWORD)REG_NONE), d.data(), d.size());
}

// ============================================================
// ADMIN CHECK
// ============================================================

bool is_admin()
{
    BOOL result = FALSE;
    PSID admin_group = nullptr;
    SID_IDENTIFIER_AUTHORITY nt_auth = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt_auth, 2,
        SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
        0, 0, 0, 0, 0, 0, &admin_group)) {
        CheckTokenMembership(nullptr, admin_group, &result);
        FreeSid(admin_group);
    }
    return result != FALSE;
}

// ============================================================
// WMI  (what cmdlets like Add-MpPreference / Disable-MMAgent wrap, called directly)
// ============================================================
// A few Windows settings are only exposed through WMI; their PowerShell cmdlets are thin
// wrappers over it. Calling it from here instead of starting a hidden powershell.exe is
// faster, needs no execution policy, and isn't what antivirus heuristics flag.
#include <wbemidl.h>
#pragma comment(lib, "wbemuuid.lib")

namespace {
struct ComScope {   // COM for this thread for the length of one call
    bool owned;
    ComScope() : owned(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}
    ~ComScope() { if (owned) CoUninitialize(); }
};
struct Bstr {
    BSTR b;
    explicit Bstr(const wchar_t* s) : b(SysAllocString(s)) {}
    ~Bstr() { SysFreeString(b); }
};
}

// Calls a static method of a WMI class. On success `out` (when given) gets the method's
// output object, which the caller releases. A non-zero ReturnValue counts as failure.
static bool wmi_exec(const wchar_t* ns, const wchar_t* cls, const wchar_t* method,
                     const std::vector<WmiArg>& args, IWbemClassObject** out)
{
    Bstr bns(ns), bcls(cls), bmethod(method);
    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;
    IWbemClassObject* klass = nullptr, * in_def = nullptr, * in = nullptr, * res = nullptr;
    bool ok = false;
    do {
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                                    reinterpret_cast<void**>(&loc)))) break;
        if (FAILED(loc->ConnectServer(bns.b, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc))) break;
        // act as this (admin) process on the WMI side, or the Defender / MMAgent providers refuse
        CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        if (FAILED(svc->GetObject(bcls.b, 0, nullptr, &klass, nullptr))) break;
        if (FAILED(klass->GetMethod(method, 0, &in_def, nullptr))) break;
        if (in_def && FAILED(in_def->SpawnInstance(0, &in))) break;
        bool put_ok = true;
        for (const WmiArg& a : args) {
            if (!in) { put_ok = false; break; }
            VARIANT v;
            VariantInit(&v);
            if (a.is_list) {
                SAFEARRAY* arr = SafeArrayCreateVector(VT_BSTR, 0, (ULONG)a.list.size());
                for (LONG k = 0; arr && k < (LONG)a.list.size(); ++k) {
                    BSTR e = SysAllocString(a.list[k].c_str());
                    SafeArrayPutElement(arr, &k, e);   // copies it
                    SysFreeString(e);
                }
                v.vt = VT_ARRAY | VT_BSTR;
                v.parray = arr;
            }
            else {
                v.vt = VT_BOOL;
                v.boolVal = a.flag ? VARIANT_TRUE : VARIANT_FALSE;
            }
            put_ok = SUCCEEDED(in->Put(a.name.c_str(), 0, &v, 0)) && put_ok;
            VariantClear(&v);
        }
        if (!put_ok) break;
        if (FAILED(svc->ExecMethod(bcls.b, bmethod.b, 0, nullptr, in, &res, nullptr))) break;
        ok = true;
        VARIANT rv;
        VariantInit(&rv);
        if (res && SUCCEEDED(res->Get(L"ReturnValue", 0, &rv, nullptr, nullptr)) &&
            (rv.vt == VT_I4 || rv.vt == VT_UI4) && rv.lVal != 0)
            ok = false;
        VariantClear(&rv);
    } while (false);
    if (ok && out) { *out = res; res = nullptr; }
    for (IUnknown* p : { (IUnknown*)res, (IUnknown*)in, (IUnknown*)in_def, (IUnknown*)klass, (IUnknown*)svc, (IUnknown*)loc })
        if (p) p->Release();
    return ok;
}

bool wmi_call(const wchar_t* ns, const wchar_t* cls, const wchar_t* method, const std::vector<WmiArg>& args)
{
    ComScope com;
    return wmi_exec(ns, cls, method, args, nullptr);
}

// Get-MMAgent's MemoryCompression. False when it can't be read.
bool mm_compression_enabled(bool& on)
{
    ComScope com;
    IWbemClassObject* out = nullptr;
    if (!wmi_exec(MMAGENT_NS, L"PS_MMAgent", L"Get", {}, &out) || !out) return false;
    bool ok = false;
    VARIANT v;
    VariantInit(&v);
    if (SUCCEEDED(out->Get(L"cmdletOutput", 0, &v, nullptr, nullptr))) {
        IUnknown* u = nullptr;
        if (v.vt == VT_UNKNOWN && v.punkVal) { u = v.punkVal; u->AddRef(); }
        else if (v.vt == (VT_ARRAY | VT_UNKNOWN) && v.parray) { LONG k = 0; SafeArrayGetElement(v.parray, &k, &u); }
        IWbemClassObject* agent = nullptr;
        if (u && SUCCEEDED(u->QueryInterface(IID_IWbemClassObject, reinterpret_cast<void**>(&agent))) && agent) {
            VARIANT mc;
            VariantInit(&mc);
            if (SUCCEEDED(agent->Get(L"MemoryCompression", 0, &mc, nullptr, nullptr)) && mc.vt == VT_BOOL) {
                on = mc.boolVal != VARIANT_FALSE;
                ok = true;
            }
            VariantClear(&mc);
            agent->Release();
        }
        if (u) u->Release();
    }
    VariantClear(&v);
    out->Release();
    return ok;
}

// The first object a WQL query returns (the caller releases it), inside an existing ComScope.
static IWbemClassObject* wmi_first(const wchar_t* ns, const wchar_t* wql)
{
    Bstr bns(ns), lang(L"WQL"), q(wql);
    IWbemLocator* loc = nullptr;
    IWbemServices* svc = nullptr;
    IEnumWbemClassObject* en = nullptr;
    IWbemClassObject* obj = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator, reinterpret_cast<void**>(&loc))) &&
        SUCCEEDED(loc->ConnectServer(bns.b, nullptr, nullptr, nullptr, 0, nullptr, nullptr, &svc))) {
        CoSetProxyBlanket(svc, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
        if (SUCCEEDED(svc->ExecQuery(lang.b, q.b, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, &en)) && en) {
            CoSetProxyBlanket(en, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                              RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
            ULONG got = 0;
            if (FAILED(en->Next(5000, 1, &obj, &got)) || got == 0) obj = nullptr;
        }
    }
    for (IUnknown* p : { (IUnknown*)en, (IUnknown*)svc, (IUnknown*)loc }) if (p) p->Release();
    return obj;
}

// Is Windows Defender the active antivirus, and which paths does it skip? False when it
// can't be read (Defender not installed, or WMI unavailable).
bool defender_status(bool& active, std::vector<std::wstring>& exclusions)
{
    ComScope com;
    active = false;
    exclusions.clear();
    IWbemClassObject* st = wmi_first(DEFENDER_NS, L"SELECT AntivirusEnabled FROM MSFT_MpComputerStatus");
    if (!st) return false;
    VARIANT v;
    VariantInit(&v);
    if (SUCCEEDED(st->Get(L"AntivirusEnabled", 0, &v, nullptr, nullptr)) && v.vt == VT_BOOL) active = v.boolVal != VARIANT_FALSE;
    VariantClear(&v);
    st->Release();
    IWbemClassObject* pref = wmi_first(DEFENDER_NS, L"SELECT ExclusionPath FROM MSFT_MpPreference");
    if (!pref) return false;
    VariantInit(&v);
    if (SUCCEEDED(pref->Get(L"ExclusionPath", 0, &v, nullptr, nullptr)) && v.vt == (VT_ARRAY | VT_BSTR) && v.parray) {
        LONG lo = 0, hi = -1;
        SafeArrayGetLBound(v.parray, 1, &lo);
        SafeArrayGetUBound(v.parray, 1, &hi);
        for (LONG k = lo; k <= hi; ++k) {
            BSTR b = nullptr;
            if (SUCCEEDED(SafeArrayGetElement(v.parray, &k, &b)) && b) { exclusions.push_back(b); SysFreeString(b); }
        }
    }
    VariantClear(&v);
    pref->Release();
    return true;
}
