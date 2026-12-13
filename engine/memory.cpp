// memory.cpp: Memory tweaks: standby list, working sets, RAM cleaner, memory compression, pagefile, memory priority.
#include "pch.h"
#include "engine.h"

// ============================================================
// STANDBY LIST CLEANER
// ============================================================

typedef LONG(NTAPI* PNtSetSystemInformation)(INT, PVOID, ULONG);
static PNtSetSystemInformation g_NtSetSystemInformation = nullptr;

void init_standby_api()
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll)
        g_NtSetSystemInformation =
        reinterpret_cast<PNtSetSystemInformation>(
            GetProcAddress(ntdll, "NtSetSystemInformation"));
}

// Size of the standby list in MB, or -1 if Windows won't say. "Available" memory already
// counts standby pages, so it can't show what a flush dropped: it moves them from standby to free.
static long long standby_mb()
{
    struct {   // SYSTEM_MEMORY_LIST_INFORMATION
        ULONG_PTR zero, free, modified, modified_no_write, bad;
        ULONG_PTR standby[8], repurposed[8];
        ULONG_PTR modified_pagefile;
    } info{};
    typedef LONG(NTAPI* NtQSI)(ULONG, PVOID, ULONG, PULONG);
    static const auto q = reinterpret_cast<NtQSI>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation"));
    if (!q || q(80 /* SystemMemoryListInformation */, &info, sizeof(info), nullptr) != 0) return -1;
    unsigned long long pages = 0;
    for (ULONG_PTR n : info.standby) pages += n;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    return (long long)(pages * si.dwPageSize / (1024ULL * 1024ULL));
}

void clean_standby_list()
{
    if (!g_NtSetSystemInformation) return;
    const long long mb = standby_mb();
    // SystemMemoryListInformation = 80, MemoryPurgeStandbyList = 4
    UINT cmd = 4;
    g_NtSetSystemInformation(80, &cmd, sizeof(cmd));
    log_msg(mb >= 0 ? "[MEM-ADV] Standby list flushed (" + std::to_string(mb) + " MB of cached files dropped)"
                    : std::string("[MEM-ADV] Standby list flushed"));
}

// ============================================================
// WORKING SET TRIM (all non-game processes)
// ============================================================

void trim_all_working_sets(DWORD game_pid)
{
    auto procs = enumerate_processes();
    int count = 0;
    for (auto& p : procs) {
        if (p.pid == game_pid) continue;
        HANDLE h = OpenProcess(PROCESS_SET_QUOTA | PROCESS_QUERY_INFORMATION,
            FALSE, p.pid);
        if (!h) continue;
        if (SetProcessWorkingSetSize(h, static_cast<SIZE_T>(-1),
            static_cast<SIZE_T>(-1)))
            ++count;
        CloseHandle(h);
        // Small yield between each process to avoid handle storm stutter
        Sleep(1);
    }
    log_msg("[MEM-ADV] Working sets trimmed on " +
        std::to_string(count) + " processes");
}

// ============================================================
// MEMORY COMPRESSION
// ============================================================
// Only under Keep on (and for a note an older version left): Windows applies it at a restart, so a
// session could never use it.

// Memory compression on / off as a kind of change ("mmagent"), through the WMI class
// Disable-MMAgent wraps (no PowerShell)
void register_mmagent_kind()
{
    fw::register_kind("mmagent", {
        [](const fw::Change&, fw::Value& out) {
            bool on = false;
            if (!mm_compression_enabled(on)) return false;
            out = fw::Value::dword(on ? 1 : 0);
            return true;
        },
        [](const fw::Change&, const fw::Value& v) {
            if (!v.exists || v.data.size() != sizeof(DWORD)) return false;
            DWORD on = 0;
            memcpy(&on, v.data.data(), sizeof(on));
            return wmi_call(MMAGENT_NS, L"PS_MMAgent", on ? L"Enable" : L"Disable", { WmiArg(L"MemoryCompression", true) });
        } });
}

// ============================================================
// MEMORY PRIORITY
// ============================================================
// When RAM runs short, Windows reuses the pages of low memory priority processes
// first. Lowering everything in the background (browsers, launchers, chat) keeps the
// game's pages in memory the longest, so there's less stutter from it paging back in.

// What the memory_priority tweak lowers: every process in the user's session outside the game's
// tree, the system and anti-cheats, above low memory priority and changeable.
std::vector<std::pair<DWORD, std::string>> background_memory_targets(DWORD game_pid)
{
    static const std::set<std::string> skip = {
        "system", "registry", "smss.exe", "csrss.exe", "wininit.exe", "services.exe", "lsass.exe",
        "winlogon.exe", "svchost.exe", "dwm.exe", "audiodg.exe", "fontdrvhost.exe", "sihost.exe",
        "ctfmon.exe", "textinputhost.exe", "msmpeng.exe", "memory compression" };
    auto anticheat = [](const std::string& n) {
        for (const char* a : { "anticheat", "beservice", "battleye", "vgc", "vgtray", "faceit" })
            if (n.find(a) != std::string::npos) return true;
        return false;
    };
    std::vector<std::pair<DWORD, std::string>> out;
    std::map<DWORD, std::pair<DWORD, std::string>> procs;   // pid -> parent, name
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        procs[pe.th32ProcessID] = { pe.th32ParentProcessID, to_lower(to_narrow(pe.szExeFile)) };
    CloseHandle(snap);
    std::set<DWORD> family = { game_pid };
    for (bool grew = true; grew;) {
        grew = false;
        for (auto& kv : procs)
            if (!family.count(kv.first) && family.count(kv.second.first)) { family.insert(kv.first); grew = true; }
    }
    DWORD my_session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &my_session);
    for (auto& kv : procs) {
        const DWORD pid = kv.first;
        const std::string& name = kv.second.second;
        if (pid <= 4 || pid == GetCurrentProcessId() || family.count(pid) || skip.count(name) || anticheat(name)) continue;
        DWORD session = 0;
        if (!ProcessIdToSessionId(pid, &session) || session != my_session) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_INFORMATION, FALSE, pid);
        if (!h) continue;
        MEMORY_PRIORITY_INFORMATION mpi{};
        if (GetProcessInformation(h, ProcessMemoryPriority, &mpi, sizeof(mpi)) && mpi.MemoryPriority > MEMORY_PRIORITY_LOW)
            out.push_back({ pid, name });
        CloseHandle(h);
    }
    return out;
}

// ============================================================
// RAM CLEANER
// ============================================================
RamCleanerSettings resolve_ram_cleaner_settings(
    const json& game_cfg,
    const json& effective_features,
    const json& global_config)
{
    RamCleanerSettings s;
    s.enabled = feature_enabled("ram_cleaner", effective_features, game_cfg);

    if (global_config.contains("ram_cleaner") && global_config["ram_cleaner"].is_object()) {
        const auto& rc = global_config["ram_cleaner"];
        if (rc.contains("interval_sec") && rc["interval_sec"].is_number_integer())
            s.interval_sec = rc["interval_sec"].get<int>();
        if (rc.contains("empty_working_sets") && rc["empty_working_sets"].is_boolean())
            s.empty_working_sets = rc["empty_working_sets"].get<bool>();
        if (rc.contains("flush_file_cache") && rc["flush_file_cache"].is_boolean())
            s.flush_file_cache = rc["flush_file_cache"].get<bool>();
    }

    if (game_cfg.contains("ram_cleaner") && game_cfg["ram_cleaner"].is_object()) {
        const auto& rc = game_cfg["ram_cleaner"];
        if (rc.contains("interval_sec") && rc["interval_sec"].is_number_integer())
            s.interval_sec = rc["interval_sec"].get<int>();
        if (rc.contains("empty_working_sets") && rc["empty_working_sets"].is_boolean())
            s.empty_working_sets = rc["empty_working_sets"].get<bool>();
        if (rc.contains("flush_file_cache") && rc["flush_file_cache"].is_boolean())
            s.flush_file_cache = rc["flush_file_cache"].get<bool>();
    }

    if (s.interval_sec < 30)   s.interval_sec = 30;
    if (s.interval_sec > 3600) s.interval_sec = 3600;
    return s;
}

static bool do_flush_file_cache()
{
    HANDLE hToken;
    if (!OpenProcessToken(GetCurrentProcess(),
        TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hToken))
        return false;
    bool ok = false;
    LUID luid{};
    if (LookupPrivilegeValueW(nullptr, L"SeIncreaseQuotaPrivilege", &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        (void)AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
        ok = SetSystemFileCacheSize(1, 1, 0) != 0;
        tp.Privileges[0].Attributes = 0;
        (void)AdjustTokenPrivileges(hToken, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    }
    CloseHandle(hToken);
    return ok;
}

static int do_empty_working_sets(DWORD skip_pid = 0)
{
    int count = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            // Skip system processes and most importantly the game itself
            if (pe.th32ProcessID <= 4) continue;
            if (skip_pid && pe.th32ProcessID == skip_pid) continue;
            HANDLE h = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_SET_QUOTA,
                FALSE, pe.th32ProcessID);
            if (!h) continue;
            if (EmptyWorkingSet(h)) ++count;
            CloseHandle(h);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return count;
}

double run_ram_clean(const RamCleanerSettings& settings, DWORD game_pid)
{
    // Run RAM clean at idle priority to minimize game impact
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
    MEMORYSTATUSEX before{}, after{};
    before.dwLength = sizeof(before);
    after.dwLength = sizeof(after);
    GlobalMemoryStatusEx(&before);

    if (settings.empty_working_sets) {
        // Pass game_pid so we never evict the game's own working set
        int n = do_empty_working_sets(game_pid);
        log_msg("[RAM] Trimmed working sets of " + std::to_string(n) + " processes (game excluded)");
    }
    if (settings.flush_file_cache) {
        bool ok = do_flush_file_cache();
        log_msg(std::string("[RAM] File cache flush: ") +
            (ok ? "OK" : "failed (needs elevated token)"));
    }

    GlobalMemoryStatusEx(&after);
    return static_cast<double>(
        static_cast<long long>(after.ullAvailPhys) -
        static_cast<long long>(before.ullAvailPhys)
        ) / (1024.0 * 1024.0);
}

void ram_cleaner_loop(DWORD game_pid, RamCleanerSettings settings)
{
    log_msg("[RAM] Cleaner started (interval: " +
        std::to_string(settings.interval_sec) + "s" +
        (settings.empty_working_sets ? ", working-sets" : "") +
        (settings.flush_file_cache ? ", file-cache" : "") + ")");

    int warmup = (settings.interval_sec < 60) ? settings.interval_sec : 60;
    for (int i = 0; i < warmup && g_running.load() && pid_exists(game_pid); ++i)
        std::this_thread::sleep_for(std::chrono::seconds(1));

    // Open a handle to wait on instead of polling pid_exists every second
    HANDLE hGame = OpenProcess(SYNCHRONIZE, FALSE, game_pid);

    while (g_running.load()) {
        // Check if game is still running cheaply via handle
        if (hGame) {
            DWORD wr = WaitForSingleObject(hGame, 0);
            if (wr == WAIT_OBJECT_0) break; // game exited
        }
        else if (!pid_exists(game_pid)) break;

        double freed = run_ram_clean(settings, game_pid);
        char buf[96];
        if (freed >= 0.0)
            _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "[RAM] Clean done. ~%.0f MB freed", freed);
        else
            _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "[RAM] Clean done. (%.0f MB consumed by OS - normal)", - freed);
        log_msg(buf);

        // Wait for interval using the game handle - wakes immediately if game exits
        if (hGame) {
            DWORD wait_ms = static_cast<DWORD>(settings.interval_sec) * 1000;
            WaitForSingleObject(hGame, wait_ms);
        }
        else {
            for (int i = 0;
                i < settings.interval_sec && g_running.load() && pid_exists(game_pid);
                ++i)
                std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
    if (hGame) CloseHandle(hGame);
    log_msg("[RAM] Cleaner stopped");
}
