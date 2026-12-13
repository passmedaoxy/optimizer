// processes.cpp: Process listing and control: enumerate, close and reopen apps, preserved processes.
#include "pch.h"
#include "engine.h"

// ============================================================
// PROCESS UTILITIES
// ============================================================

// Full enumeration - name + exe path (used when optimizing a known game)
// One process list for the whole apply at the start of a session: each tweak used to take
// its own (10+ lists, each opening every process for its path). Only on the thread that
// started it, so the tray, discovery and the hot-plug monitor always get a fresh list.
static thread_local std::unique_ptr<std::vector<ProcessInfo>> t_snapshot;
static std::vector<ProcessInfo> enumerate_processes_now();

std::vector<ProcessInfo> enumerate_processes()
{
    if (t_snapshot) return *t_snapshot;
    return enumerate_processes_now();
}

void begin_process_snapshot()
{
    t_snapshot.reset();
    t_snapshot = std::make_unique<std::vector<ProcessInfo>>(enumerate_processes_now());
}

void end_process_snapshot() { t_snapshot.reset(); }

static std::vector<ProcessInfo> enumerate_processes_now()
{
    std::vector<ProcessInfo> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            ProcessInfo info;
            info.pid = pe.th32ProcessID;
            info.name = to_narrow(pe.szExeFile);
            HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,
                FALSE, pe.th32ProcessID);
            if (hProc) {
                wchar_t buf[MAX_PATH]{};
                DWORD len = MAX_PATH;
                if (QueryFullProcessImageNameW(hProc, 0, buf, &len))
                    info.exe_path = buf;
                CloseHandle(hProc);
            }
            out.push_back(info);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}

// Lightweight enumeration - name only, no handle opens (used by discovery loop)
std::vector<ProcessInfo> enumerate_processes_light()
{
    std::vector<ProcessInfo> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            ProcessInfo info;
            info.pid = pe.th32ProcessID;
            info.name = to_narrow(pe.szExeFile);

            out.push_back(info);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return out;
}

// The first running process whose exe name is in `names` (lowercase, sorted). The game
// wait calls this every 0.5-2 s for as long as Optimizer sits in the tray, so it walks the
// process list without allocating anything per process (enumerate_processes_light makes
// two strings and grows a vector for each of the ~300 processes, every time).
bool find_process_named(const std::vector<std::wstring>& names, DWORD& pid, std::wstring& exe)
{
    if (names.empty()) return false;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            wchar_t low[MAX_PATH];
            size_t n = 0;
            for (; n < MAX_PATH - 1 && pe.szExeFile[n]; ++n) low[n] = (wchar_t)towlower(pe.szExeFile[n]);
            const std::wstring_view v(low, n);
            if (std::binary_search(names.begin(), names.end(), v,
                                   [](std::wstring_view a, std::wstring_view b) { return a < b; })) {
                pid = pe.th32ProcessID;
                exe = pe.szExeFile;
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

bool pid_exists(DWORD pid)
{
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!h) return false;
    DWORD code = WaitForSingleObject(h, 0);
    CloseHandle(h);
    return code == WAIT_TIMEOUT;
}

// ============================================================
// PROCESS CONTROL
// ============================================================

void kill_processes(
    const std::vector<std::string>& names,
    const std::set<std::string>& store_paths_for)
{
    std::set<std::string> names_l;
    for (auto& n : names) names_l.insert(to_lower(n));

    auto procs = enumerate_processes();
    for (auto& p : procs) {
        std::string nl = to_lower(p.name);
        if (!names_l.count(nl)) continue;
        if (store_paths_for.count(nl) && !p.exe_path.empty()) {
            std::lock_guard<std::mutex> lk(g_reopen_mutex);
            g_closed_reopen_paths.push_back(p.exe_path);
        }
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, p.pid);
        if (h) {
            TerminateProcess(h, 1);
            log_msg("[CLOSE] " + p.name);
            CloseHandle(h);
        }
    }
}

// Opens something the way double-clicking it would: Explorer does it, so it runs as the user. Opened
// from here it would get our administrator rights, and which program opens a file or a link is a
// setting any program can change. Nothing Optimizer opens for the user may skip this.
bool open_as_user(const std::wstring& what)
{
    if (what.empty() || what.find(L'"') != std::wstring::npos) return false;
    wchar_t win[MAX_PATH]{};
    if (!GetSystemWindowsDirectoryW(win, MAX_PATH)) return false;
    const std::wstring explorer = std::wstring(win) + L"\\explorer.exe";   // the full path: a name alone is searched for
    std::wstring cmd = L"\"" + explorer + L"\" \"" + what + L"\"";
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(explorer.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, win, &si, &pi)) return false;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

void restart_paths(const std::vector<std::wstring>& paths)
{
    std::set<std::wstring> unique(paths.begin(), paths.end());
    for (auto& path : unique) {
        if (open_as_user(path))
            log_msg("[REOPEN] Started: " + to_narrow(path));
        else
            log_msg("[REOPEN] Failed: " + to_narrow(path));
    }
}

// ============================================================
// PRESERVED PROCESSES
// ============================================================

std::set<std::string> compute_preserved_processes(
    const json& game_cfg,
    const std::map<std::string, std::vector<std::string>>& groups)
{
    std::set<std::string> preserved;

    json group_names = game_cfg.value("preserve_groups", json{});
    if (group_names.is_null())
        group_names = game_cfg.value("preserve_launchers", json{});

    if (group_names.is_array())
        for (auto& g : group_names)
            if (g.is_string()) {
                auto it = groups.find(to_lower(trim(g.get<std::string>())));
                if (it != groups.end())
                    for (auto& p : it->second) preserved.insert(p);
            }

    if (game_cfg.contains("preserve_processes") &&
        game_cfg["preserve_processes"].is_array())
        for (auto& p : game_cfg["preserve_processes"])
            if (p.is_string()) {
                std::string s = trim(p.get<std::string>());
                if (!s.empty()) preserved.insert(to_lower(s));
            }

    return preserved;
}
