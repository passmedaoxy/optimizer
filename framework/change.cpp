// change.cpp: The kinds of change: read, write, read back. Registry values and keys, power plan
// values and the active plan, drive write caches, Windows settings, services, and per-process
// priority / affinity / CPU sets / memory priority; plus kinds an app registers itself.
#include "fw.h"
#include <objbase.h>   // StringFromGUID2 (WIN32_LEAN_AND_MEAN leaves it out)
#include <powrprof.h>
#include <winioctl.h>
#include <map>
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")      // SystemParametersInfo
#pragma comment(lib, "advapi32.lib")    // the registry and services

namespace fw {

// ============================================================
// HELPERS
// ============================================================

static std::string utf8(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static std::string guid_text(const GUID& g)
{
    wchar_t w[40]{};
    StringFromGUID2(g, w, 40);
    return utf8(w);
}

static bool dword_of(const Value& v, DWORD& out)
{
    if (!v.exists || v.data.size() != sizeof(DWORD)) return false;
    memcpy(&out, v.data.data(), sizeof(out));
    return true;
}

Value Value::dword(DWORD v) { return bytes(REG_DWORD, &v, sizeof(v)); }
Value Value::qword(uint64_t v) { return bytes(REG_QWORD, &v, sizeof(v)); }
Value Value::text(const std::wstring& s) { return bytes(REG_SZ, s.c_str(), (s.size() + 1) * sizeof(wchar_t)); }

Value Value::bytes(DWORD type, const void* p, size_t n)
{
    Value x;
    x.exists = true;
    x.type = type;
    x.data.assign((const BYTE*)p, (const BYTE*)p + n);
    return x;
}

// ============================================================
// MAKING CHANGES
// ============================================================

Change Change::reg_dword(HKEY root, std::wstring key, std::wstring name, DWORD value)
{
    Change c;
    c.kind = Kind::Reg;
    c.root = root;
    c.key = std::move(key);
    c.name = std::move(name);
    c.want = Value::dword(value);
    return c;
}

Change Change::reg_text(HKEY root, std::wstring key, std::wstring name, const std::wstring& value)
{
    Change c = reg_dword(root, std::move(key), std::move(name), 0);
    c.want = Value::text(value);
    return c;
}

Change Change::reg_delete(HKEY root, std::wstring key, std::wstring name)
{
    Change c = reg_dword(root, std::move(key), std::move(name), 0);
    c.want = Value::none();
    return c;
}

Change Change::reg_key(HKEY root, std::wstring key, bool exists)
{
    Change c;
    c.kind = Kind::RegKey;
    c.root = root;
    c.key = std::move(key);
    c.want = Value::dword(exists ? 1 : 0);
    return c;
}

Change Change::power_ac(const GUID& sub, const GUID& setting, DWORD value)
{
    Change c;
    c.kind = Kind::Power;
    c.sub = sub;
    c.setting = setting;
    c.want = Value::dword(value);
    return c;
}

Change Change::power_plan(const GUID& plan)
{
    Change c;
    c.kind = Kind::PowerPlan;
    c.want = Value::bytes(REG_BINARY, &plan, sizeof(plan));
    return c;
}

Change Change::disk_write_cache(std::wstring drive, bool on)
{
    Change c;
    c.kind = Kind::DiskCache;
    c.key = std::move(drive);
    c.want = Value::dword(on ? 1 : 0);
    return c;
}

Change Change::spi_setting(Spi which, DWORD value, bool persist)
{
    return spi_value(which, Value::dword(value), persist);
}

Change Change::spi_value(Spi which, Value value, bool persist)
{
    Change c;
    c.kind = Kind::Spi;
    c.spi = which;
    c.persist = persist;
    c.want = std::move(value);
    return c;
}

Change Change::service_running(std::wstring service, bool running)
{
    Change c;
    c.kind = Kind::Service;
    c.key = std::move(service);
    c.want = Value::dword(running ? 1 : 0);
    return c;
}

Change Change::service_start(std::wstring service, DWORD start_type)
{
    Change c;
    c.kind = Kind::ServiceStart;
    c.key = std::move(service);
    c.want = Value::dword(start_type);
    return c;
}

static Change process_change(Kind k, DWORD pid, std::wstring exe, Value want)
{
    Change c;
    c.kind = k;
    c.pid = pid;
    c.name = std::move(exe);
    c.want = std::move(want);
    return c;
}

Change Change::priority(DWORD pid, std::wstring exe, DWORD priority_class)
{
    return process_change(Kind::Priority, pid, std::move(exe), Value::dword(priority_class));
}

Change Change::affinity(DWORD pid, std::wstring exe, uint64_t mask)
{
    return process_change(Kind::Affinity, pid, std::move(exe), Value::qword(mask));
}

Change Change::cpu_sets(DWORD pid, std::wstring exe, const std::vector<ULONG>& ids)
{
    return process_change(Kind::CpuSets, pid, std::move(exe), Value::bytes(REG_BINARY, ids.data(), ids.size() * sizeof(ULONG)));
}

Change Change::mem_priority(DWORD pid, std::wstring exe, ULONG priority)
{
    return process_change(Kind::MemPriority, pid, std::move(exe), Value::dword(priority));
}

Change Change::custom(std::string type, std::wstring key, std::wstring name, Value want)
{
    Change c;
    c.kind = Kind::Custom;
    c.type = std::move(type);
    c.key = std::move(key);
    c.name = std::move(name);
    c.want = std::move(want);
    return c;
}

static bool is_process_kind(Kind k)
{
    return k == Kind::Priority || k == Kind::Affinity || k == Kind::CpuSets || k == Kind::MemPriority;
}

std::string Change::id() const
{
    const std::string proc = utf8(name) + "|" + std::to_string(pid) + "|" + std::to_string(started);
    const char* hive = root == HKEY_CURRENT_USER ? "HKCU\\" : "HKLM\\";
    switch (kind) {
    case Kind::DiskCache: return "disk:" + utf8(key) + "|writecache";
    case Kind::Power: return "power:" + guid_text(plan) + "|" + guid_text(sub) + "|" + guid_text(setting);
    case Kind::PowerPlan: return "plan:active";
    case Kind::Spi: return "spi:" + std::to_string((UINT)spi);
    case Kind::Service: return "svc:" + utf8(key) + "|running";
    case Kind::ServiceStart: return "svc:" + utf8(key) + "|start";
    case Kind::Priority: return "prio:" + proc;
    case Kind::Affinity: return "affinity:" + proc;
    case Kind::CpuSets: return "cpusets:" + proc;
    case Kind::MemPriority: return "mempri:" + proc;
    case Kind::RegKey: return std::string("regkey:") + hive + utf8(key);
    case Kind::Custom: return type + ":" + utf8(key) + "|" + utf8(name);
    default: return std::string("reg:") + hive + utf8(key) + "|" + utf8(name);
    }
}

static uint64_t process_started(HANDLE h)
{
    FILETIME c{}, e{}, k{}, u{};
    return GetProcessTimes(h, &c, &e, &k, &u) ? ((uint64_t)c.dwHighDateTime << 32) | c.dwLowDateTime : 0;
}

bool resolve(Change& c)
{
    if (is_process_kind(c.kind) && c.started == 0) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, c.pid);
        if (!h) return false;
        c.started = process_started(h);
        CloseHandle(h);
        return c.started != 0;
    }
    if (c.kind != Kind::Power || c.plan != GUID{}) return true;
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) != ERROR_SUCCESS || !active) return false;
    c.plan = *active;
    LocalFree(active);
    return true;
}

// ============================================================
// REGISTRY VALUES AND KEYS
// ============================================================

static bool reg_read(const Change& c, Value& out)
{
    const DWORD flags = RRF_RT_ANY | RRF_NOEXPAND;
    DWORD type = 0, size = 0;
    LSTATUS s = RegGetValueW(c.root, c.key.c_str(), c.name.c_str(), flags, &type, nullptr, &size);
    if (s == ERROR_FILE_NOT_FOUND) { out = Value::none(); return true; }   // no value (or no key): that's a value too
    if (s != ERROR_SUCCESS) return false;
    Value v;
    v.exists = true;
    v.data.resize(size);
    s = RegGetValueW(c.root, c.key.c_str(), c.name.c_str(), flags, &type, size ? v.data.data() : nullptr, &size);
    if (s != ERROR_SUCCESS) return false;
    v.type = type;
    v.data.resize(size);
    out = std::move(v);
    return true;
}

static bool reg_key_exists(const Change& c)
{
    HKEY k;
    if (RegOpenKeyExW(c.root, c.key.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return true;
}

// Registry calls return their error instead of setting it: passed on, so the store can say why
static bool reg_ok(LSTATUS s)
{
    if (s != ERROR_SUCCESS) SetLastError((DWORD)s);
    return s == ERROR_SUCCESS;
}

static bool reg_write(const Change& c, const Value& v)
{
    if (v.exists)
        return reg_ok(RegSetKeyValueW(c.root, c.key.c_str(), c.name.c_str(), v.type,
                                      v.data.empty() ? nullptr : v.data.data(), (DWORD)v.data.size()));
    const LSTATUS s = RegDeleteKeyValueW(c.root, c.key.c_str(), c.name.c_str());
    return s == ERROR_FILE_NOT_FOUND || reg_ok(s);
}

static bool regkey_read(const Change& c, Value& out)
{
    HKEY k;
    const LSTATUS s = RegOpenKeyExW(c.root, c.key.c_str(), 0, KEY_READ, &k);
    if (s == ERROR_SUCCESS) { RegCloseKey(k); out = Value::dword(1); return true; }
    if (s == ERROR_FILE_NOT_FOUND) { out = Value::dword(0); return true; }
    return false;
}

// 1 creates the key; 0 deletes it with everything under it (only ever as the original, so
// only a key the change itself created)
static bool regkey_write(const Change& c, const Value& v)
{
    DWORD want = 0;
    if (!dword_of(v, want)) return false;
    if (want) {
        HKEY k;
        if (!reg_ok(RegCreateKeyExW(c.root, c.key.c_str(), 0, nullptr, 0, KEY_READ, nullptr, &k, nullptr))) return false;
        RegCloseKey(k);
        return true;
    }
    RegDeleteTreeW(c.root, c.key.c_str());
    const LSTATUS s = RegDeleteKeyW(c.root, c.key.c_str());
    return s == ERROR_SUCCESS || s == ERROR_FILE_NOT_FOUND;
}

// ============================================================
// POWER PLAN VALUES AND THE ACTIVE PLAN
// ============================================================

static bool power_read(const Change& c, Value& out)
{
    DWORD v = 0;
    if (PowerReadACValueIndex(nullptr, &c.plan, &c.sub, &c.setting, &v) != ERROR_SUCCESS) return false;
    out = Value::dword(v);
    return true;
}

static bool power_write(const Change& c, const Value& v)
{
    DWORD x = 0;
    if (!dword_of(v, x)) return false;
    if (PowerWriteACValueIndex(nullptr, &c.plan, &c.sub, &c.setting, x) != ERROR_SUCCESS) return false;
    // A plan's values only take effect when it's (re)applied: do that when it's the active one
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) == ERROR_SUCCESS && active) {
        if (*active == c.plan) PowerSetActiveScheme(nullptr, active);
        LocalFree(active);
    }
    return true;
}

static bool plan_read(const Change&, Value& out)
{
    GUID* active = nullptr;
    if (PowerGetActiveScheme(nullptr, &active) != ERROR_SUCCESS || !active) return false;
    out = Value::bytes(REG_BINARY, active, sizeof(GUID));
    LocalFree(active);
    return true;
}

static bool plan_of(const Value& v, GUID& g)
{
    if (!v.exists || v.data.size() != sizeof(GUID)) return false;
    memcpy(&g, v.data.data(), sizeof(g));
    return true;
}

// Still there to be put back? (a plan deleted since can't be, which counts as done.) Windows' own
// list, or a plan Windows can still read: Modern Standby laptops leave High performance out of
// the list (only Balanced shows), yet it can be the active plan. An original was active when it
// was taken, so reading its name is enough here; the hidden Ultimate template, readable but
// refusing to activate where it isn't installed, is never active.
static bool plan_exists(const GUID& g)
{
    for (ULONG i = 0;; ++i) {
        GUID p{};
        DWORD size = sizeof(p);
        if (PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, i, reinterpret_cast<UCHAR*>(&p), &size) != ERROR_SUCCESS) break;
        if (p == g) return true;
    }
    DWORD size = 0;
    return PowerReadFriendlyName(nullptr, &g, nullptr, nullptr, nullptr, &size) == ERROR_SUCCESS;
}

static bool plan_active(const GUID& g)
{
    GUID* cur = nullptr;
    if (PowerGetActiveScheme(nullptr, &cur) != ERROR_SUCCESS || !cur) return false;
    const bool same = *cur == g;
    LocalFree(cur);
    return same;
}

// The power service can refuse or delay a switch that comes right after another one: try a
// few times, and give the new plan up to half a second to show. The API returns its error
// rather than setting it, so it's set here for whoever reports the failure.
static bool plan_write(const Change&, const Value& v)
{
    GUID g{};
    if (!plan_of(v, g)) return false;
    DWORD err = ERROR_SUCCESS;
    for (int attempt = 0; attempt < 3; ++attempt) {
        err = PowerSetActiveScheme(nullptr, &g);
        if (err == ERROR_SUCCESS)
            for (int i = 0; i < 20; ++i) {
                if (plan_active(g)) return true;
                Sleep(25);
            }
        Sleep(100);
    }
    SetLastError(err);
    return err == ERROR_SUCCESS;   // switched but never showed: the read-back reports it
}

// ============================================================
// DRIVE WRITE CACHE  (IOCTL_DISK_GET / SET_CACHE_INFORMATION)
// ============================================================

static HANDLE disk_open(const Change& c)
{
    return CreateFileW(c.key.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       nullptr, OPEN_EXISTING, 0, nullptr);
}

static bool disk_read(const Change& c, Value& out)
{
    HANDLE h = disk_open(c);
    if (h == INVALID_HANDLE_VALUE) return false;
    DISK_CACHE_INFORMATION dci{};
    DWORD bytes = 0;
    const bool ok = DeviceIoControl(h, IOCTL_DISK_GET_CACHE_INFORMATION, nullptr, 0, &dci, sizeof(dci), &bytes, nullptr) != 0;
    CloseHandle(h);
    if (ok) out = Value::dword(dci.WriteCacheEnabled ? 1 : 0);
    return ok;
}

static bool disk_write(const Change& c, const Value& v)
{
    DWORD on = 0;
    if (!dword_of(v, on)) return false;
    HANDLE h = disk_open(c);
    if (h == INVALID_HANDLE_VALUE) return false;
    DISK_CACHE_INFORMATION dci{};
    DWORD bytes = 0;
    bool ok = DeviceIoControl(h, IOCTL_DISK_GET_CACHE_INFORMATION, nullptr, 0, &dci, sizeof(dci), &bytes, nullptr) != 0;
    if (ok && (dci.WriteCacheEnabled != 0) != (on != 0)) {
        dci.WriteCacheEnabled = on ? TRUE : FALSE;
        ok = DeviceIoControl(h, IOCTL_DISK_SET_CACHE_INFORMATION, &dci, sizeof(dci), nullptr, 0, &bytes, nullptr) != 0;
    }
    CloseHandle(h);
    return ok;
}

// ============================================================
// WINDOWS SETTINGS  (SystemParametersInfo)
// ============================================================

static bool spi_read(const Change& c, Value& out)
{
    switch (c.spi) {
    case Spi::MinAnimate: {
        ANIMATIONINFO ai{ sizeof(ai) };
        if (!SystemParametersInfoW(SPI_GETANIMATION, sizeof(ai), &ai, 0)) return false;
        out = Value::dword((DWORD)ai.iMinAnimate);
        return true;
    }
    case Spi::ClientAreaAnimation: {
        BOOL on = TRUE;
        if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return false;
        out = Value::dword(on ? 1 : 0);
        return true;
    }
    case Spi::Mouse: {
        int m[3] = {};
        if (!SystemParametersInfoW(SPI_GETMOUSE, 0, m, 0)) return false;
        out = Value::bytes(REG_BINARY, m, sizeof(m));
        return true;
    }
    case Spi::StickyKeys: {
        STICKYKEYS sk{ sizeof(sk) };
        if (!SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof(sk), &sk, 0)) return false;
        out = Value::dword(sk.dwFlags);
        return true;
    }
    }
    return false;
}

static bool spi_write(const Change& c, const Value& v)
{
    const UINT flags = SPIF_SENDCHANGE | (c.persist ? SPIF_UPDATEINIFILE : 0);
    DWORD x = 0;
    switch (c.spi) {
    case Spi::MinAnimate: {
        if (!dword_of(v, x)) return false;
        ANIMATIONINFO ai{ sizeof(ai), (int)x };
        return SystemParametersInfoW(SPI_SETANIMATION, sizeof(ai), &ai, flags) != 0;
    }
    case Spi::ClientAreaAnimation:   // this family takes the BOOL itself in pvParam, not a pointer to it
        if (!dword_of(v, x)) return false;
        return SystemParametersInfoW(SPI_SETCLIENTAREAANIMATION, 0, (PVOID)(UINT_PTR)(x ? TRUE : FALSE), flags) != 0;
    case Spi::Mouse: {
        int m[3] = {};
        if (!v.exists || v.data.size() != sizeof(m)) return false;
        memcpy(m, v.data.data(), sizeof(m));
        return SystemParametersInfoW(SPI_SETMOUSE, 0, m, flags) != 0;
    }
    case Spi::StickyKeys: {
        if (!dword_of(v, x)) return false;
        STICKYKEYS sk{ sizeof(sk) };
        if (!SystemParametersInfoW(SPI_GETSTICKYKEYS, sizeof(sk), &sk, 0)) return false;
        sk.dwFlags = x;
        return SystemParametersInfoW(SPI_SETSTICKYKEYS, sizeof(sk), &sk, flags) != 0;
    }
    }
    return false;
}

// ============================================================
// SERVICES  (running or stopped, and start type)
// ============================================================

struct ScHandles {
    SC_HANDLE scm = nullptr, svc = nullptr;
    ~ScHandles() { if (svc) CloseServiceHandle(svc); if (scm) CloseServiceHandle(scm); }
};

static bool svc_open(const Change& c, DWORD access, ScHandles& h)
{
    h.scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!h.scm) return false;
    h.svc = OpenServiceW(h.scm, c.key.c_str(), access | SERVICE_QUERY_STATUS);
    return h.svc != nullptr;
}

static bool svc_state(SC_HANDLE s, DWORD& state)
{
    SERVICE_STATUS ss{};
    if (!QueryServiceStatus(s, &ss)) return false;
    state = ss.dwCurrentState;
    return true;
}

static bool service_read(const Change& c, Value& out)
{
    ScHandles h;
    DWORD st = 0;
    if (!svc_open(c, 0, h) || !svc_state(h.svc, st)) return false;
    out = Value::dword(st == SERVICE_STOPPED || st == SERVICE_STOP_PENDING ? 0 : 1);
    return true;
}

static bool pending(DWORD st)
{
    return st == SERVICE_START_PENDING || st == SERVICE_STOP_PENDING || st == SERVICE_CONTINUE_PENDING || st == SERVICE_PAUSE_PENDING;
}

// Starts or stops it and waits (up to 20 s) until it has, so the read-back sees where it settled.
// A service on its way somewhere (pending) is waited for before it's asked. One that's changing
// state by itself turns the request down: starting one that's still stopping fails with 1056
// ("already running", which used to leave services stopped), stopping one that's busy with
// 1061, stopping one that has just stopped with 1062. So it's asked again once it settles, up to
// three times, a second apart. Windows Update (wuauserv) can take minutes to stop while it's
// working: a service still on its way to where it was asked when the 20 s are up counts as there
// (it reads that way, and a later start waits for it to finish).
static bool service_write(const Change& c, const Value& v)
{
    DWORD run = 0;
    if (!dword_of(v, run)) return false;
    ScHandles h;
    if (!svc_open(c, run ? SERVICE_START : SERVICE_STOP, h)) return false;
    const DWORD settled = run ? SERVICE_RUNNING : SERVICE_STOPPED;
    const DWORD on_its_way = run ? SERVICE_START_PENDING : SERVICE_STOP_PENDING;
    DWORD st = 0, err = ERROR_SUCCESS;
    int asked = 0, next_ask = 0;
    for (int i = 0; i < 200; ++i) {
        if (!svc_state(h.svc, st)) return false;
        if (st == settled) return true;
        if (!pending(st) && i >= next_ask) {
            if (asked == 3) break;   // asked three times, and it isn't moving
            SERVICE_STATUS ss{};
            const BOOL ok = run ? StartServiceW(h.svc, 0, nullptr) : ControlService(h.svc, SERVICE_CONTROL_STOP, &ss);
            if (!ok) {
                err = GetLastError();
                if (err != ERROR_SERVICE_ALREADY_RUNNING && err != ERROR_SERVICE_CANNOT_ACCEPT_CTRL && err != ERROR_SERVICE_NOT_ACTIVE) break;
            }
            ++asked;
            next_ask = i + 10;
        }
        Sleep(100);
    }
    if (st == on_its_way) return true;
    SetLastError(err != ERROR_SUCCESS ? err : ERROR_SERVICE_REQUEST_TIMEOUT);
    return false;
}

static bool service_start_read(const Change& c, Value& out)
{
    ScHandles h;
    if (!svc_open(c, SERVICE_QUERY_CONFIG, h)) return false;
    DWORD need = 0;
    QueryServiceConfigW(h.svc, nullptr, 0, &need);
    if (!need) return false;
    std::vector<BYTE> buf(need);
    auto* cfg = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buf.data());
    if (!QueryServiceConfigW(h.svc, cfg, need, &need)) return false;
    out = Value::dword(cfg->dwStartType);
    return true;
}

static bool service_start_write(const Change& c, const Value& v)
{
    DWORD type = 0;
    if (!dword_of(v, type)) return false;
    ScHandles h;
    if (!svc_open(c, SERVICE_CHANGE_CONFIG, h)) return false;
    return ChangeServiceConfigW(h.svc, SERVICE_NO_CHANGE, type, SERVICE_NO_CHANGE,
                                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != 0;
}

// ============================================================
// PROCESSES  (priority, affinity, CPU sets, memory priority)
// ============================================================
// By PID and start time: a reused PID is never touched, and a process that's gone (exited, or
// the PID now belongs to someone else) can't be read, which put_back counts as done.

static HANDLE proc_open(const Change& c, DWORD access)
{
    HANDLE h = OpenProcess(access | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, c.pid);
    if (!h) return nullptr;
    if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0 || (c.started && process_started(h) != c.started)) {
        CloseHandle(h);
        return nullptr;
    }
    return h;
}

// CPU sets arrived in Windows 10 1607: looked up at runtime so the exe still starts before that
using GetCpuSetsFn = BOOL(WINAPI*)(HANDLE, PULONG, ULONG, PULONG);
using SetCpuSetsFn = BOOL(WINAPI*)(HANDLE, const ULONG*, ULONG);
static GetCpuSetsFn get_cpu_sets_fn()
{
    static const auto fn = reinterpret_cast<GetCpuSetsFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetProcessDefaultCpuSets"));
    return fn;
}
static SetCpuSetsFn set_cpu_sets_fn()
{
    static const auto fn = reinterpret_cast<SetCpuSetsFn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessDefaultCpuSets"));
    return fn;
}

// A process that can't be opened may only be protected from us: it's gone when its PID is free,
// has exited, or belongs to another process now
static bool proc_gone(const Change& c)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, c.pid);
    if (!h) return GetLastError() != ERROR_ACCESS_DENIED;
    const bool gone = WaitForSingleObject(h, 0) == WAIT_OBJECT_0 || (c.started && process_started(h) != c.started);
    CloseHandle(h);
    return gone;
}

static bool proc_read(const Change& c, Value& out)
{
    HANDLE h = proc_open(c, 0);
    if (!h) return false;
    bool ok = false;
    switch (c.kind) {
    case Kind::Priority:
        if (const DWORD cls = GetPriorityClass(h)) { out = Value::dword(cls); ok = true; }
        break;
    case Kind::Affinity: {
        DWORD_PTR pm = 0, sm = 0;
        if (GetProcessAffinityMask(h, &pm, &sm)) { out = Value::qword(pm); ok = true; }
        break;
    }
    case Kind::CpuSets: {
        auto get = get_cpu_sets_fn();
        if (!get) break;
        ULONG need = 0;
        if (get(h, nullptr, 0, &need)) { out = Value::bytes(REG_BINARY, nullptr, 0); ok = true; break; }   // none set
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || !need) break;
        std::vector<ULONG> ids(need);
        if (get(h, ids.data(), need, &need)) { out = Value::bytes(REG_BINARY, ids.data(), need * sizeof(ULONG)); ok = true; }
        break;
    }
    case Kind::MemPriority: {
        MEMORY_PRIORITY_INFORMATION mpi{};
        if (GetProcessInformation(h, ProcessMemoryPriority, &mpi, sizeof(mpi))) { out = Value::dword(mpi.MemoryPriority); ok = true; }
        break;
    }
    default: break;
    }
    CloseHandle(h);
    return ok;
}

static bool proc_write(const Change& c, const Value& v)
{
    const DWORD access = c.kind == Kind::CpuSets ? PROCESS_SET_LIMITED_INFORMATION : PROCESS_SET_INFORMATION;
    HANDLE h = proc_open(c, access);
    if (!h) return false;
    bool ok = false;
    DWORD x = 0;
    switch (c.kind) {
    case Kind::Priority:
        ok = dword_of(v, x) && SetPriorityClass(h, x);
        break;
    case Kind::Affinity:
        if (v.exists && v.data.size() == sizeof(uint64_t)) {
            uint64_t mask = 0;
            memcpy(&mask, v.data.data(), sizeof(mask));
            ok = SetProcessAffinityMask(h, (DWORD_PTR)mask) != 0;
        }
        break;
    case Kind::CpuSets:
        if (auto set = set_cpu_sets_fn(); set && v.exists && v.data.size() % sizeof(ULONG) == 0) {
            const ULONG n = (ULONG)(v.data.size() / sizeof(ULONG));
            ok = set(h, n ? reinterpret_cast<const ULONG*>(v.data.data()) : nullptr, n) != 0;
        }
        break;
    case Kind::MemPriority:
        if (dword_of(v, x)) {
            MEMORY_PRIORITY_INFORMATION mpi{ x };
            ok = SetProcessInformation(h, ProcessMemoryPriority, &mpi, sizeof(mpi)) != 0;
        }
        break;
    default: break;
    }
    CloseHandle(h);
    return ok;
}

// ============================================================
// THE APP'S OWN KINDS  (register_kind)
// ============================================================

static std::mutex g_kinds_mutex;
static std::map<std::string, CustomKind>& kinds()
{
    static std::map<std::string, CustomKind> m;
    return m;
}

void register_kind(const std::string& type, CustomKind k)
{
    std::lock_guard<std::mutex> lk(g_kinds_mutex);
    kinds()[type] = k;
}

static bool custom_of(const Change& c, CustomKind& k)
{
    std::lock_guard<std::mutex> lk(g_kinds_mutex);
    const auto it = kinds().find(c.type);
    if (it == kinds().end() || !it->second.read || !it->second.write) return false;
    k = it->second;
    return true;
}

// ============================================================
// READ / APPLY / PUT BACK
// ============================================================

bool read(const Change& c, Value& out)
{
    switch (c.kind) {
    case Kind::Reg: return reg_read(c, out);
    case Kind::RegKey: return regkey_read(c, out);
    case Kind::Power: return power_read(c, out);
    case Kind::PowerPlan: return plan_read(c, out);
    case Kind::DiskCache: return disk_read(c, out);
    case Kind::Spi: return spi_read(c, out);
    case Kind::Service: return service_read(c, out);
    case Kind::ServiceStart: return service_start_read(c, out);
    case Kind::Custom: { CustomKind k; return custom_of(c, k) && k.read(c, out); }
    default: return is_process_kind(c.kind) && proc_read(c, out);
    }
}

static bool write_checked(const Change& c, const Value& v)
{
    bool ok = false;
    SetLastError(ERROR_SUCCESS);
    switch (c.kind) {
    case Kind::Reg: ok = reg_write(c, v); break;
    case Kind::RegKey: ok = regkey_write(c, v); break;
    case Kind::Power: ok = power_write(c, v); break;
    case Kind::PowerPlan: ok = plan_write(c, v); break;
    case Kind::DiskCache: ok = disk_write(c, v); break;
    case Kind::Spi: ok = spi_write(c, v); break;
    case Kind::Service: ok = service_write(c, v); break;
    case Kind::ServiceStart: ok = service_start_write(c, v); break;
    case Kind::Custom: { CustomKind k; ok = custom_of(c, k) && k.write(c, v); break; }
    default: ok = is_process_kind(c.kind) && proc_write(c, v); break;
    }
    const DWORD why = ok ? ERROR_SUCCESS : GetLastError();
    Value now;
    if (ok && read(c, now) && now == v) return true;
    SetLastError(why);   // ERROR_SUCCESS: the write went through, but Windows doesn't hold the value
    return false;
}

bool apply(const Change& c)
{
    return write_checked(c, c.want);
}

bool put_back(const Change& c, const Value& v)
{
    // A kind nobody registered (yet): keep it for later, never count it as done
    if (c.kind == Kind::Custom) {
        CustomKind k;
        if (!custom_of(c, k)) return false;
        if (k.gone && k.gone(c)) return true;
    }
    // Gone since (a removed device's key, a deleted power plan, a drive, service or process
    // that's gone): nothing left to put back, and it isn't created again
    if (c.kind == Kind::Reg && !reg_key_exists(c)) return true;
    if (c.kind == Kind::PowerPlan) {
        GUID g{};
        if (!plan_of(v, g) || !plan_exists(g)) return true;
    }
    Value now;
    const bool readable = read(c, now);
    if (!readable && is_process_kind(c.kind)) return proc_gone(c);
    if (!readable && c.kind != Kind::Reg && c.kind != Kind::RegKey && c.kind != Kind::Custom && c.kind != Kind::PowerPlan)
        return true;
    // (an app's own kind failing to read may only be for a moment: unless its `gone` says so, the
    // write is just tried, and kept for later if it fails)
    // Already holding the original (put back by someone else, or taken while it already held the
    // wanted value): nothing to write. Except a setting kept past sign-out, whose saved profile
    // may still differ from the session's.
    if (readable && now == v && !(c.kind == Kind::Spi && c.persist)) return true;
    return write_checked(c, v);
}

bool is_applied(const Change& c)
{
    Value now;
    return read(c, now) && now == c.want;
}

}   // namespace fw
