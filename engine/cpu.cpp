// cpu.cpp: The tweaks that act on the game's own process (priority, I/O priority, CPU sets, CCD pinning,
// P-cores, power throttling), and the timer resolution.
#include "pch.h"
#include "engine.h"

// (MMCSS: removed in 3.1. AvSetMmThreadCharacteristics only registers the thread that
// calls it, so one process can't put another's threads into the Games task; the old
// tweak registered nothing and logged "0 game threads". Games that want MMCSS do it
// themselves.)

// ============================================================
// I/O PRIORITY
// ============================================================

// NtSetInformationProcess for I/O priority (undocumented but stable)
typedef LONG(NTAPI* PNtSetInformationProcess)(HANDLE, UINT, PVOID, ULONG);
static PNtSetInformationProcess g_NtSetInformationProcess = nullptr;

// Turns on a privilege our (admin) token holds but has off by default.
static bool enable_privilege(const wchar_t* name)
{
    HANDLE tok;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &tok)) return false;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid) &&
              AdjustTokenPrivileges(tok, FALSE, &tp, sizeof(tp), nullptr, nullptr) &&
              GetLastError() == ERROR_SUCCESS;
    CloseHandle(tok);
    return ok;
}

static void init_io_priority_api()
{
    // High I/O priority needs SeIncreaseBasePriorityPrivilege switched on; without it
    // every attempt failed with STATUS_PRIVILEGE_NOT_HELD (-1073741727).
    enable_privilege(L"SeIncreaseBasePriorityPrivilege");
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll)
        g_NtSetInformationProcess =
        reinterpret_cast<PNtSetInformationProcess>(
            GetProcAddress(ntdll, "NtSetInformationProcess"));
}

void set_io_priority_high(DWORD pid)
{
    if (!g_NtSetInformationProcess) return;
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!h) return;

    // ProcessIoPriority = 33, value 3 = IoPriorityHigh
    ULONG io_priority = 3;
    LONG  status = g_NtSetInformationProcess(h, 33, &io_priority, sizeof(io_priority));
    if (status == 0)
        log_msg("[IO] Game I/O priority set to High (PID " + std::to_string(pid) + ")");
    else
        log_msg((unsigned long)status == 0xC0000022UL   // STATUS_ACCESS_DENIED: a protected (anti-cheat) process
            ? std::string("[IO] I/O priority blocked by the game's anti-cheat (protected process)")
            : "[IO] Could not set I/O priority (status " + std::to_string(status) + ")");
    CloseHandle(h);
}

void set_io_priority_normal(DWORD pid)
{
    if (!g_NtSetInformationProcess) return;
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if (!h) return;
    ULONG io_priority = 2; // IoPriorityNormal
    g_NtSetInformationProcess(h, 33, &io_priority, sizeof(io_priority));
    CloseHandle(h);
}

// ============================================================
// CCD PINNING (AMD CPUs with two CCDs: 7900X, 7950X, 7950X3D, 9950X3D ...)
// ============================================================

static DWORD_PTR g_game_affinity_backup = 0;

// CCDs are found from the L3 caches (one per CCD): dual-CCD Ryzens report a single
// NUMA node, so the old NUMA check never saw them. On X3D chips the CCD with the
// bigger L3 (3D V-Cache) is picked, otherwise the first one.
struct CcdInfo { int count = 0; KAFFINITY mask = 0; bool vcache = false; };

static const CcdInfo& ccd_info()
{
    static const CcdInfo info = [] {
        CcdInfo c;
        DWORD len = 0;
        GetLogicalProcessorInformationEx(RelationCache, nullptr, &len);
        std::vector<char> buf(len);
        if (!len || !GetLogicalProcessorInformationEx(RelationCache,
                reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()), &len)) return c;
        DWORD best = 0, smallest = MAXDWORD;
        for (DWORD off = 0; off < len;) {
            auto* p = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data() + off);
            if (p->Relationship == RelationCache && p->Cache.Level == 3 && p->Cache.GroupMask.Group == 0) {
                ++c.count;
                if (p->Cache.CacheSize > best) { best = p->Cache.CacheSize; c.mask = p->Cache.GroupMask.Mask; }
                smallest = std::min<DWORD>(smallest, p->Cache.CacheSize);
            }
            off += p->Size;
        }
        c.vcache = c.count >= 2 && best > smallest;
        return c;
    }();
    return info;
}

int ccd_count() { return ccd_info().count; }

void apply_numa_affinity(DWORD pid)
{
    const CcdInfo& c = ccd_info();
    if (c.count < 2 || !c.mask) { log_msg("[CCD] One CCD on this CPU, nothing to pin"); return; }
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!h) return;
    DWORD_PTR proc_mask = 0, sys_mask = 0;
    if (GetProcessAffinityMask(h, &proc_mask, &sys_mask)) g_game_affinity_backup = proc_mask;
    if (SetProcessAffinityMask(h, static_cast<DWORD_PTR>(c.mask) & sys_mask))
        log_msg(c.vcache ? "[CCD] Game pinned to the 3D V-Cache CCD" : "[CCD] Game pinned to CCD 0");
    else
        log_msg("[CCD] Could not pin the game to one CCD");
    CloseHandle(h);
}

void restore_numa_affinity(DWORD pid)
{
    const DWORD_PTR was = std::exchange(g_game_affinity_backup, 0);
    if (!was) return;
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if (!h) return;   // the game is gone, and its affinity with it
    SetProcessAffinityMask(h, was);
    CloseHandle(h);
    log_msg("[CCD] Game affinity restored");
}

// (Interrupt moderation, adapter buffers and flow control used to be session tweaks
// here. A network adapter only reads its advanced settings when it starts, so writing
// them mid-session did nothing, and the restore deleted the driver's own values.
// Interrupt moderation and flow control are now part of the one-time Network adapter
// fix in System checks, which restarts the adapter; the buffer shrink was dropped:
// fewer receive buffers mostly means dropped packets under load.)

// ============================================================
// CPU-SET ISOLATION
// ============================================================

std::vector<ULONG> g_isolated_cpu_sets;

void isolate_game_cpu_sets(DWORD pid)
{
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    int cpu_count = static_cast<int>(si.dwNumberOfProcessors);
    if (!hardware_block_reason("cpu_set_isolation").empty()) {
        log_msg("[CPU-ADV] CPU set isolation skipped: " + hardware_block_reason("cpu_set_isolation"));
        return;
    }

    // Get all CPU set IDs
    ULONG needed = 0;
    if (!g_GetSystemCpuSetInformation_fn) { log_msg("[CPU-ADV] CPU Sets API not available"); return; }
    g_GetSystemCpuSetInformation_fn(nullptr, 0, &needed, GetCurrentProcess(), 0);
    if (needed == 0) return;

    std::vector<BYTE> buf(needed);
    ULONG count = 0;
    if (!g_GetSystemCpuSetInformation_fn(
        reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()),
        needed, &count, GetCurrentProcess(), 0))
        return;

    // Reserve last 1-2 cores for OS/background, give rest to game
    std::vector<ULONG> game_sets;
    std::vector<ULONG> bg_sets;
    int total_sets = 0;

    BYTE* ptr = buf.data();
    ULONG remaining = needed;
    while (remaining >= sizeof(SYSTEM_CPU_SET_INFORMATION)) {
        auto* info = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(ptr);
        if (info->Type == CpuSetInformation) {
            total_sets++;
            game_sets.push_back(info->CpuSet.Id);
        }
        if (info->Size == 0) break;
        ptr += info->Size;
        remaining -= info->Size;
    }

    // Reserve last 2 cores for background
    if (game_sets.size() > 2) {
        bg_sets.push_back(game_sets.back()); game_sets.pop_back();
        bg_sets.push_back(game_sets.back()); game_sets.pop_back();
    }

    // Assign game CPU sets to the game process
    HANDLE hGame = OpenProcess(PROCESS_SET_LIMITED_INFORMATION, FALSE, pid);
    if (hGame) {
        if (g_SetProcessDefaultCpuSets_fn &&
            g_SetProcessDefaultCpuSets_fn(hGame, game_sets.data(),
                static_cast<ULONG>(game_sets.size())))
        {
            g_isolated_cpu_sets = game_sets;
            log_msg("[CPU-ADV] Game isolated to " +
                std::to_string(game_sets.size()) + " CPU sets (" +
                std::to_string(bg_sets.size()) + " reserved for OS)");
        }
        else {
            log_msg("[CPU-ADV] Could not set CPU sets (Windows 10 1703+ required)");
        }
        CloseHandle(hGame);
    }
}

void restore_cpu_sets(DWORD pid)
{
    if (g_isolated_cpu_sets.empty()) return;
    HANDLE h = OpenProcess(PROCESS_SET_LIMITED_INFORMATION, FALSE, pid);
    if (h) {
        if (g_SetProcessDefaultCpuSets_fn)
            g_SetProcessDefaultCpuSets_fn(h, nullptr, 0);
        CloseHandle(h);
    }
    g_isolated_cpu_sets.clear();
    log_msg("[CPU-ADV] CPU set isolation removed");
}

// ---- Ideal Processor Hint ----
// The CPU's fastest core, by Windows' own ranking: the highest scheduling class (the
// "preferred cores" the CPU reports), then the highest efficiency class (P-cores), and
// never core 0 on a tie, because most device interrupts land there. -1 if unknown.
static int fastest_core()
{
    if (!g_GetSystemCpuSetInformation_fn) return -1;
    ULONG needed = 0;
    g_GetSystemCpuSetInformation_fn(nullptr, 0, &needed, GetCurrentProcess(), 0);
    if (!needed) return -1;
    std::vector<BYTE> buf(needed);
    if (!g_GetSystemCpuSetInformation_fn(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), needed, &needed, GetCurrentProcess(), 0))
        return -1;
    int best = -1, best_sched = -1, best_eff = -1;
    for (ULONG off = 0; off < needed;) {
        auto* si = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data() + off);
        if (si->Type == CpuSetInformation && si->CpuSet.Group == 0 && si->CpuSet.LogicalProcessorIndex < 64) {
            const int idx = si->CpuSet.LogicalProcessorIndex, sched = si->CpuSet.SchedulingClass, eff = si->CpuSet.EfficiencyClass;
            const bool better = sched > best_sched || (sched == best_sched && eff > best_eff) ||
                                (sched == best_sched && eff == best_eff && best == 0 && idx != 0);
            if (better) { best = idx; best_sched = sched; best_eff = eff; }
        }
        if (!si->Size) break;
        off += si->Size;
    }
    return best;
}

void set_ideal_processor(DWORD pid)
{
    // The game's main thread gets the CPU's fastest core as its preferred one. Before 3.2 this
    // was always core 0, the core most device interrupts land on.
    const int core = fastest_core();
    if (core < 0) return;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    bool done = false;
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid) continue;
            if (HANDLE ht = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, te.th32ThreadID)) {
                done = SetThreadIdealProcessor(ht, (DWORD)core) != (DWORD)-1;   // the first thread listed is the main one
                CloseHandle(ht);
            }
            break;
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
    if (done) log_msg("[CPU-ADV] Main thread prefers core " + std::to_string(core) + " (the CPU's fastest)");
}

// ============================================================
// POWER THROTTLING DISABLE
// ============================================================

void disable_power_throttling(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!h) return;

    // PROCESS_POWER_THROTTLING_EXECUTION_SPEED = 0x1
    // Setting StateMask = 0 with ControlMask = 1 disables EcoQoS throttling
    struct PROCESS_POWER_THROTTLING_STATE_LOCAL {
        ULONG Version = 0;
        ULONG ControlMask = 0;
        ULONG StateMask = 0;
    } throttle_state{};

    throttle_state.Version = 1; // PROCESS_POWER_THROTTLING_CURRENT_VERSION
    throttle_state.ControlMask = 0x1; // PROCESS_POWER_THROTTLING_EXECUTION_SPEED
    throttle_state.StateMask = 0;   // 0 = disable throttling

    // class 4 is ProcessPowerThrottling (it used to pass 1, ProcessMemoryExhaustionInfo,
    // which Windows rejected every time)
    if (g_SetProcessInformation_fn && g_SetProcessInformation_fn(h, static_cast<PROCESS_INFORMATION_CLASS>(4),
        &throttle_state, sizeof(throttle_state)))
        log_msg("[THROTTLE] Power throttling disabled for game (EcoQoS off)");
    else
        log_msg("[THROTTLE] Could not disable power throttling (error " + std::to_string(GetLastError()) + ")");

    CloseHandle(h);
}

void restore_power_throttling(DWORD pid)
{
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION, FALSE, pid);
    if (!h) return;

    struct PROCESS_POWER_THROTTLING_STATE_LOCAL {
        ULONG Version = 0;
        ULONG ControlMask = 0;
        ULONG StateMask = 0;
    } throttle_state{};

    throttle_state.Version = 1;
    throttle_state.ControlMask = 0;  // release control back to Windows
    throttle_state.StateMask = 0;

    g_SetProcessInformation_fn&& g_SetProcessInformation_fn(h, static_cast<PROCESS_INFORMATION_CLASS>(4),
        &throttle_state, sizeof(throttle_state));
    CloseHandle(h);
    log_msg("[THROTTLE] Power throttling restored");
}

// ============================================================
// P-CORE PREFERENCE  (CPUs with performance + efficiency cores)
// ============================================================
// On hybrid CPUs (Intel 12th gen and newer, some Ryzen AI chips) Windows can put game
// threads on the slower E-cores. This gives the game the P-cores as its default CPU
// set and the listed background apps the E-cores. CPU sets are a strong preference,
// not a hard lock, and they end with each process, so a crash leaves nothing behind.
struct HybridInfo { std::vector<ULONG> p, e; };

static const HybridInfo& hybrid_info()
{
    static const HybridInfo info = [] {
        HybridInfo hi;
        auto fn = reinterpret_cast<PGetSystemCpuSetInformation_t>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetSystemCpuSetInformation"));
        if (!fn) return hi;
        ULONG len = 0;
        fn(nullptr, 0, &len, GetCurrentProcess(), 0);
        std::vector<char> buf(len);
        if (!len || !fn(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data()), len, &len, GetCurrentProcess(), 0)) return hi;
        BYTE top = 0, bottom = 255;
        for (ULONG off = 0; off < len;) {
            auto* si = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data() + off);
            if (si->Type == CpuSetInformation) { top = std::max(top, si->CpuSet.EfficiencyClass); bottom = std::min(bottom, si->CpuSet.EfficiencyClass); }
            off += si->Size;
        }
        if (top == bottom) return hi;   // every core is the same kind
        for (ULONG off = 0; off < len;) {
            auto* si = reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(buf.data() + off);
            if (si->Type == CpuSetInformation) (si->CpuSet.EfficiencyClass == top ? hi.p : hi.e).push_back(si->CpuSet.Id);
            off += si->Size;
        }
        return hi;
    }();
    return info;
}

bool cpu_is_hybrid() { return !hybrid_info().p.empty(); }
const std::vector<ULONG>& hybrid_e_cores() { return hybrid_info().e; }

static DWORD g_pcore_pid = 0;   // the game whose default CPU sets were set

// The game's side of hybrid_pcores; the background apps' E-cores go through the store (they outlive
// the session)
void prefer_pcores(DWORD game_pid)
{
    const std::vector<ULONG>& p = hybrid_info().p;
    if (p.empty() || !g_SetProcessDefaultCpuSets_fn) return;
    HANDLE h = OpenProcess(PROCESS_SET_LIMITED_INFORMATION, FALSE, game_pid);
    if (!h) return;
    if (g_SetProcessDefaultCpuSets_fn(h, p.data(), (ULONG)p.size())) {
        g_pcore_pid = game_pid;
        log_msg("[HYBRID] Game prefers the P-cores (" + std::to_string(p.size()) + " threads)");
    }
    CloseHandle(h);
}

void restore_pcore_preference()
{
    const DWORD pid = std::exchange(g_pcore_pid, 0);
    if (!pid) return;
    HANDLE h = OpenProcess(PROCESS_SET_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;   // the game is gone
    g_SetProcessDefaultCpuSets_fn(h, nullptr, 0);
    CloseHandle(h);
    log_msg("[HYBRID] CPU set preference cleared");
}

// ============================================================
// TIMER RESOLUTION
// ============================================================

void init_ntdll()
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    if (ntdll)
        g_NtSetTimerResolution = reinterpret_cast<PNtSetTimerResolution>(
            GetProcAddress(ntdll, "NtSetTimerResolution"));
    // Without this, Windows doesn't let even an administrator change a service's process (the network
    // services', say). Switched on here, before anything is changed or put back: until 3.4 only
    // Priority boost did it, on its own thread, so the others depended on it having run first.
    enable_privilege(L"SeDebugPrivilege");
    init_io_priority_api();
    init_standby_api();
    init_win10_apis();
}

// The timer resolution the user picked, in 100 ns units (0.5 ms = 5000).
// Windows clamps it to what the hardware supports, so this is a request.
static ULONG configured_timer_units()
{
    double ms = 0.5;
    try { ms = get_runtime_config().value("timer_resolution_ms", 0.5); }
    catch (...) {}
    ms = std::max(0.5, std::min(15.6, ms));
    return static_cast<ULONG>(std::lround(ms * 10000.0));
}

static std::atomic<bool> g_timer_requested{ false };

void enable_timer()
{
    if (g_NtSetTimerResolution) {
        g_timer_requested.store(true);
        const ULONG want = configured_timer_units();
        g_NtSetTimerResolution(want, TRUE, &g_timer_current_res);
        char buf[96];
        _snprintf_s(buf, sizeof(buf), _TRUNCATE, "[TIMER] Requested %.2f ms, system now at %.2f ms",
            want / 10000.0, g_timer_current_res / 10000.0);
        log_msg(buf);
    }
}

void disable_timer()
{
    try {
        if (g_NtSetTimerResolution && g_timer_requested.exchange(false)) {
            g_NtSetTimerResolution(configured_timer_units(), FALSE, &g_timer_current_res);
            log_msg("[TIMER] Restored");
        }
    }
    catch (...) {}
}

// ============================================================
// PRIORITY
// ============================================================

static bool set_priority_win32(DWORD pid, DWORD priority_class)
{
    HANDLE h = OpenProcess(PROCESS_SET_INFORMATION | PROCESS_QUERY_INFORMATION,
        FALSE, pid);
    if (!h) return false;
    bool ok = SetPriorityClass(h, priority_class) != 0;
    CloseHandle(h);
    return ok;
}

static std::vector<DWORD> get_children(DWORD parent_pid)
{
    std::vector<DWORD> children;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return children;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe))
        do {
            if (pe.th32ParentProcessID == parent_pid &&
                pe.th32ProcessID != parent_pid)
                children.push_back(pe.th32ProcessID);
        } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
    return children;
}

void boost_priority(DWORD pid)
{
    log_msg("[PRIORITY] Boosting priority...");
    // Set once - no loop. Games override if they want to.
    // Looping caused stutter at game start from repeated child enumeration.
    const bool ok = set_priority_win32(pid, HIGH_PRIORITY_CLASS);
    // Set children too, with throttle
    int kids = 0;
    for (DWORD cpid : get_children(pid)) {
        if (set_priority_win32(cpid, HIGH_PRIORITY_CLASS)) ++kids;
        Sleep(1);
    }
    const std::string helpers = kids ? ", " + std::to_string(kids) + " helper process(es) raised" : "";
    if (ok) log_msg("[PRIORITY] Game set to HIGH" + helpers);
    else log_msg("[PRIORITY] The game blocks priority changes (anti-cheat), so it keeps its own" + helpers);
}

// ============================================================
// BACKGROUND APPS' CORES
// ============================================================

// The background apps' affinity: the last logical processor, and the one before it on 4+
uint64_t background_affinity_mask()
{
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const int n = static_cast<int>(si.dwNumberOfProcessors);
    if (n < 2) return 0;
    uint64_t m = uint64_t(1) << (std::min(n, 64) - 1);
    if (n >= 4) m |= uint64_t(1) << (std::min(n, 64) - 2);
    return m;
}
