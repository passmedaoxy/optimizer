// gpu.cpp: The GPU drivers' helper processes, game launch settings (DirectX preferences,
// NVIDIA low latency), Radeon Anti-Lag (for Always on), GPU load, MPO, shader cache.
#include "pch.h"
#include "engine.h"
#include "nvapi/nvapi.h"                 // NVIDIA driver settings (types only: nvapi64.dll is loaded when needed)
#include "nvapi/NvApiDriverSettings.h"
#include "radeon.h"                      // AMD driver settings (our own declarations: amdadlx64.dll is loaded when needed)

// ============================================================
// GPU PROCESS PRIORITY
// ============================================================

const std::vector<std::string> GPU_PROCESS_NAMES = {
    // NVIDIA
    "nvcontainer.exe", "nvidia web helper.exe", "nvspcaps64.exe",
    // AMD
    "amdow.exe", "amddvr.exe", "radeoninstaller.exe",
};
// (dwm.exe has a tweak of its own, dwm_priority.)

// Hardware-accelerated GPU scheduling: 1 on, 0 off, -1 not supported / unknown
int hags_state()
{
    DWORD v = 0;
    if (!reg_read_dword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", v)) return -1;
    return v == 2 ? 1 : 0;
}

// ============================================================
// MPO (Multi-Plane Overlay) TOGGLE  - persistent, reboot required
// ============================================================
// Disabling MPO is a well-known fix for flickering/stutter on modern GPUs.
// OverlayTestMode lives under HKLM\SOFTWARE\Microsoft\Windows\Dwm and is only
// read by the graphics stack at boot, so this is a manual on/off toggle, NOT an
// auto-applied per-session tweak.
void set_mpo(bool disable)
{
    HKEY key;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\Dwm",
        0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        log_msg("[MPO] Could not open DWM registry key (need admin).");
        return;
    }
    if (disable) {
        DWORD val = 5;  // 5 = Multi-Plane Overlay disabled
        RegSetValueExW(key, L"OverlayTestMode", 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&val), sizeof(val));
        log_msg("[MPO] Multi-Plane Overlay DISABLED. Reboot for it to take effect.");
    }
    else {
        RegDeleteValueW(key, L"OverlayTestMode");  // absent = Windows default (MPO on)
        log_msg("[MPO] Multi-Plane Overlay re-ENABLED (default). Reboot to take effect.");
    }
    RegCloseKey(key);
}

void mpo_status()
{
    HKEY key; DWORD val = 0, sz = sizeof(val), type = 0; bool disabled = false;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows\\Dwm", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        if (RegQueryValueExW(key, L"OverlayTestMode", nullptr, &type,
            reinterpret_cast<BYTE*>(&val), &sz) == ERROR_SUCCESS && type == REG_DWORD)
            disabled = (val == 5);
        RegCloseKey(key);
    }
    log_msg(std::string("[MPO] Multi-Plane Overlay is currently ") +
        (disabled ? "DISABLED." : "ENABLED (default).") + "  Use: mpo off  |  mpo on");
}

// ============================================================
// SHADER CACHE CLEANER  - maintenance, no restore (caches rebuild)
// ============================================================
// Stale DirectX / NVIDIA / AMD shader caches are a common cause of stutter and
// hitching. Clearing them forces a clean rebuild on next game launch.
void clear_shader_caches()
{
    // Asked from Windows, not from %LOCALAPPDATA% / %PROGRAMDATA%: any program can change those
    auto known = [](int id) { wchar_t w[MAX_PATH]{}; SHGetFolderPathW(nullptr, id, nullptr, 0, w); std::error_code e; return fs::canonical(w, e); };
    const fs::path lad = known(CSIDL_LOCAL_APPDATA), pd = known(CSIDL_COMMON_APPDATA);
    const std::vector<fs::path> dirs = {
        lad / L"NVIDIA" / L"DXCache",
        lad / L"NVIDIA" / L"GLCache",
        pd  / L"NVIDIA Corporation" / L"NV_Cache",
        lad / L"AMD" / L"DxCache",
        lad / L"AMD" / L"DxcCache",
        lad / L"AMD" / L"GLCache",
        lad / L"D3DSCache",
    };
    uintmax_t freed = 0; int files = 0; int dirs_hit = 0;
    for (const auto& d : dirs) {
        std::error_code ec;
        if (!d.is_absolute() || !fs::exists(d, ec)) continue;
        // A cache folder that's really a link to somewhere else is left alone: these files are
        // deleted with administrator rights. (Links inside one aren't followed.)
        if (_wcsicmp(fs::canonical(d, ec).c_str(), d.c_str()) != 0) {
            log_msg("[SHADERS] Skipped, it's a link to another folder: " + to_narrow(d.wstring()));
            continue;
        }
        ++dirs_hit;
        for (auto it = fs::recursive_directory_iterator(
                 d, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) { ec.clear(); continue; }
            std::error_code e_kind;
            if (!it->is_regular_file(e_kind)) continue;
            std::error_code e_sz; auto fsz = it->file_size(e_sz);
            std::error_code e_rm;
            if (fs::remove(it->path(), e_rm)) { if (!e_sz) freed += fsz; ++files; }
        }
    }
    char buf[160];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
        "[SHADERS] Cleared %d shader files from %d cache folder(s), ~%.1f MB freed. "
        "They rebuild on next game launch.",
        files, dirs_hit, static_cast<double>(freed) / (1024.0 * 1024.0));
    log_msg(buf);
}

// ============================================================
// GAME LAUNCH SETTINGS  (read by Windows / the graphics driver when a game starts)
// ============================================================
// Three tweaks can't be applied to a game that's already running: Windows reads the
// per-game DirectX preferences (flip model for windowed games, which GPU to use), and
// NVIDIA's driver reads the game's profile, when the game starts. So for every listed
// game whose preset has them on, they're kept in place while Optimizer runs, and taken
// away again when it closes (global_cleanup), crashes (recovery) or pauses. The value
// each one replaced is noted in the store first, so it goes back exactly.
// AMD's Anti-Lag is a live driver setting instead: since 3.3 it's under Always on.

const GpuVendors& gpu_vendors()
{
    static const GpuVendors v = [] {
        GpuVendors g;
        IDXGIFactory1* f = nullptr;
        if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f))) || !f) return g;
        // Counted by model, not by adapter LUID: one card can be listed twice under different
        // LUIDs (a virtual display such as Meta Quest Link's adds one), which made a single-GPU
        // PC look like it had two. A laptop's integrated and dedicated GPUs are different models.
        std::set<std::tuple<UINT, UINT, UINT, UINT>> seen;
        IDXGIAdapter1* a = nullptr;
        for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
            DXGI_ADAPTER_DESC1 d{};
            if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && d.VendorId != 0x1414) {   // 0x1414: Microsoft's software ones
                if (seen.insert({ d.VendorId, d.DeviceId, d.SubSysId, d.Revision }).second) ++g.count;
                if (d.VendorId == 0x10DE) g.nvidia = true;
                if (d.VendorId == 0x1002) g.amd = true;
            }
            a->Release();
        }
        f->Release();
        return g;
    }();
    return v;
}

DWORD windows_build()
{
    static const DWORD b = [] {
        typedef LONG(WINAPI* RtlGetVersion_t)(PRTL_OSVERSIONINFOW);
        RTL_OSVERSIONINFOW v{}; v.dwOSVersionInfoSize = sizeof(v);
        if (auto fn = reinterpret_cast<RtlGetVersion_t>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))
            if (fn(&v) == 0) return v.dwBuildNumber;   // GetVersionEx lies to unmanifested programs
        return (DWORD)0;
    }();
    return b;
}

bool system_dll(const wchar_t* name)
{
    wchar_t dir[MAX_PATH]{};
    GetSystemDirectoryW(dir, MAX_PATH);
    std::error_code ec;
    return fs::exists(fs::path(dir) / name, ec);
}

// ---- per-game DirectX preferences: HKCU\Software\Microsoft\DirectX\UserGpuPreferences ----
// One string value per exe path, like "GpuPreference=2;SwapEffectUpgradeEnable=1;"
// (what Windows Settings > Display > Graphics writes). We only add what's missing,
// so a choice the user made there (say, power saving for this game) stays theirs.

static std::vector<std::pair<std::string, std::string>> dxpref_parse(const std::string& s)
{
    std::vector<std::pair<std::string, std::string>> kv;
    std::stringstream ss(s);
    std::string part;
    while (std::getline(ss, part, ';')) {
        const size_t eq = part.find('=');
        if (eq != std::string::npos) kv.push_back({ trim(part.substr(0, eq)), trim(part.substr(eq + 1)) });
    }
    return kv;
}

static std::string dxpref_merge(const std::string& orig, bool flip, bool gpu)
{
    auto kv = dxpref_parse(orig);
    auto find = [&](const char* k) -> std::pair<std::string, std::string>* {
        for (auto& p : kv) if (p.first == k) return &p;
        return nullptr;
    };
    if (flip && !find("SwapEffectUpgradeEnable")) kv.push_back({ "SwapEffectUpgradeEnable", "1" });
    if (gpu) {
        auto* g = find("GpuPreference");
        if (!g) kv.push_back({ "GpuPreference", "2" });
        else if (g->second == "0") g->second = "2";   // 0 = "let Windows decide"; an explicit 1 (power saving) is kept
    }
    std::string out;
    for (auto& p : kv) out += p.first + "=" + p.second + ";";
    return out;
}

// The change for one game, merged into what was there before Optimizer (`orig`)
static fw::Change dxpref_change(const std::string& path, const fw::Value& orig, bool flip, bool gpu)
{
    return fw::Change::reg_text(HKEY_CURRENT_USER, DXPREF_KEY, to_wide(path), to_wide(dxpref_merge(to_narrow(value_text(orig)), flip, gpu)));
}

// ---- per-game fullscreen optimizations: HKCU\...\AppCompatFlags\Layers ----
// Windows reads this when the game starts, so like the DirectX preferences it's kept in
// place for every listed game while Optimizer runs. (Before 3.2 it was set after the game
// had started, which did nothing, and its restore deleted any compatibility settings the
// user had for that exe.) The flag is added to whatever is there (the exe's Properties >
// Compatibility).
static const wchar_t* FSO_FLAG = L"DISABLEDXMAXIMIZEDWINDOWEDMODE";

static fw::Change fso_change(const std::string& path, const fw::Value& orig)
{
    const std::wstring was = value_text(orig);
    return fw::Change::reg_text(HKEY_CURRENT_USER, LAYERS_KEY, to_wide(path), (was.empty() ? std::wstring(L"~") : was) + L" " + FSO_FLAG);
}

// ---- NVIDIA: Low Latency Mode "On" (max pre-rendered frames = 1) in the game's profile ----
// Through the driver's own settings API (NVAPI DRS), in the profile NVIDIA ships for
// that game. Games without one are left alone rather than getting a profile made up.
struct NvDrs {
    HMODULE dll = nullptr;
    NvDRSSessionHandle s = nullptr;
    decltype(&NvAPI_Initialize) Initialize = nullptr;
    decltype(&NvAPI_Unload) Unload = nullptr;
    decltype(&NvAPI_DRS_CreateSession) CreateSession = nullptr;
    decltype(&NvAPI_DRS_DestroySession) DestroySession = nullptr;
    decltype(&NvAPI_DRS_LoadSettings) LoadSettings = nullptr;
    decltype(&NvAPI_DRS_SaveSettings) SaveSettings = nullptr;
    decltype(&NvAPI_DRS_FindApplicationByName) FindApplicationByName = nullptr;
    decltype(&NvAPI_DRS_GetSetting) GetSetting = nullptr;
    decltype(&NvAPI_DRS_SetSetting) SetSetting = nullptr;
    decltype(&NvAPI_DRS_DeleteProfileSetting) DeleteProfileSetting = nullptr;
    bool dirty = false;

    bool open()
    {
        dll = LoadLibraryExW(L"nvapi64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);   // never one sitting next to the exe
        if (!dll) return false;
        typedef void* (__cdecl* QI)(unsigned int);
        auto qi = reinterpret_cast<QI>(GetProcAddress(dll, "nvapi_QueryInterface"));
        if (!qi) return false;
        // IDs from nvapi_interface.h
        Initialize = reinterpret_cast<decltype(Initialize)>(qi(0x0150e828));
        Unload = reinterpret_cast<decltype(Unload)>(qi(0xd22bdd7e));
        CreateSession = reinterpret_cast<decltype(CreateSession)>(qi(0x0694d52e));
        DestroySession = reinterpret_cast<decltype(DestroySession)>(qi(0xdad9cff8));
        LoadSettings = reinterpret_cast<decltype(LoadSettings)>(qi(0x375dbd6b));
        SaveSettings = reinterpret_cast<decltype(SaveSettings)>(qi(0xfcbc7e14));
        FindApplicationByName = reinterpret_cast<decltype(FindApplicationByName)>(qi(0xeee566b2));
        GetSetting = reinterpret_cast<decltype(GetSetting)>(qi(0x73bf8338));
        SetSetting = reinterpret_cast<decltype(SetSetting)>(qi(0x577dd202));
        DeleteProfileSetting = reinterpret_cast<decltype(DeleteProfileSetting)>(qi(0xe4a26362));
        if (!Initialize || !Unload || !CreateSession || !DestroySession || !LoadSettings || !SaveSettings ||
            !FindApplicationByName || !GetSetting || !SetSetting || !DeleteProfileSetting) return false;
        if (Initialize() != NVAPI_OK) { Unload = nullptr; return false; }
        if (CreateSession(&s) != NVAPI_OK) { s = nullptr; return false; }
        return LoadSettings(s) == NVAPI_OK;
    }
    ~NvDrs()
    {
        if (s) { if (dirty) SaveSettings(s); DestroySession(s); }
        if (Unload) Unload();
        if (dll) FreeLibrary(dll);
    }
    NvDRSProfileHandle profile_of(const std::string& exe)
    {
        NvAPI_UnicodeString name{};
        const std::wstring w = to_wide(exe);
        for (size_t i = 0; i < w.size() && i < NVAPI_UNICODE_STRING_MAX - 1; ++i) name[i] = (NvU16)w[i];
        NVDRS_APPLICATION app{};
        app.version = NVDRS_APPLICATION_VER;
        NvDRSProfileHandle prof = nullptr;
        return FindApplicationByName(s, name, &prof, &app) == NVAPI_OK ? prof : nullptr;
    }
};

// ---- NVIDIA low latency as a kind of change ("nvdrs_llm", key = the game's exe), 3.4 ----
// The value is the game profile's own max pre-rendered frames, or none when the profile has no
// value of its own (NVIDIA's default for the game applies): putting back "none" deletes ours.
// One driver session serves a whole sync: opened on
// first use, saved and closed by nvdrs_close, so nvapi64.dll is still only loaded while
// settings are read or changed.
static std::recursive_mutex g_nv_mutex;
static std::unique_ptr<NvDrs> g_nv;

static NvDrs* nv_session()
{
    if (g_nv) return g_nv.get();
    auto nv = std::make_unique<NvDrs>();
    if (!nv->open()) return nullptr;
    g_nv = std::move(nv);
    return g_nv.get();
}

void nvdrs_close()
{
    std::lock_guard<std::recursive_mutex> lk(g_nv_mutex);
    g_nv.reset();   // saves what changed, then unloads the driver's DLL
}

struct NvLlm {
    bool profile = false;            // NVIDIA has a profile for the game
    bool set = false;                // the setting has a value (the game's own, or NVIDIA's default)
    bool own = false;                // ...and it's the profile's own, not NVIDIA's default
    NvU32 value = 0;
};

static NvLlm nv_llm_read(NvDrs& nv, const std::string& exe)
{
    NvLlm r;
    NvDRSProfileHandle prof = nv.profile_of(exe);
    if (!prof) return r;
    r.profile = true;
    NVDRS_SETTING cur{};
    cur.version = NVDRS_SETTING_VER;
    if (nv.GetSetting(nv.s, prof, PRERENDERLIMIT_ID, &cur) == NVAPI_OK && cur.settingType == NVDRS_DWORD_TYPE) {
        r.set = true;
        r.value = cur.u32CurrentValue;
        r.own = cur.settingLocation == NVDRS_CURRENT_PROFILE_LOCATION && !cur.isCurrentPredefined;
    }
    return r;
}

void register_nvidia_kind()
{
    fw::register_kind("nvdrs_llm", {
        [](const fw::Change& c, fw::Value& out) {
            std::lock_guard<std::recursive_mutex> lk(g_nv_mutex);
            NvDrs* nv = nv_session();
            if (!nv) return false;
            const NvLlm r = nv_llm_read(*nv, to_narrow(c.key));
            if (!r.profile) return false;   // no profile: left alone
            out = r.own ? fw::Value::dword(r.value) : fw::Value::none();
            return true;
        },
        [](const fw::Change& c, const fw::Value& v) {
            std::lock_guard<std::recursive_mutex> lk(g_nv_mutex);
            NvDrs* nv = nv_session();
            if (!nv) return false;
            NvDRSProfileHandle prof = nv->profile_of(to_narrow(c.key));
            if (!prof) return false;
            NvAPI_Status st;
            if (v.exists && v.data.size() == sizeof(NvU32)) {
                NVDRS_SETTING set{};
                set.version = NVDRS_SETTING_VER;
                set.settingId = PRERENDERLIMIT_ID;
                set.settingType = NVDRS_DWORD_TYPE;
                memcpy(&set.u32CurrentValue, v.data.data(), sizeof(NvU32));
                st = nv->SetSetting(nv->s, prof, &set);
            }
            else {   // no value of its own: NVIDIA's default for the game again
                st = nv->DeleteProfileSetting(nv->s, prof, PRERENDERLIMIT_ID);
                if (st == NVAPI_SETTING_NOT_FOUND) st = NVAPI_OK;
            }
            if (st != NVAPI_OK) return false;
            nv->dirty = true;
            return true;
        },
        [](const fw::Change&) { return !system_dll(L"nvapi64.dll"); } });   // the driver's gone, and its profiles with it
}

// ---- keeping them in step with games.json / presets / config ----
static std::mutex g_launch_mutex;
static std::string g_launch_sig;   // what the last sync saw; "" forces the next one

void sync_launch_prefs(bool force)
{
    std::lock_guard<std::mutex> lk(g_launch_mutex);
    std::error_code ec;
    auto stamp = [&](const fs::path& f) { auto t = fs::last_write_time(f, ec); return ec ? 0LL : (long long)t.time_since_epoch().count(); };
    const std::string sig = std::to_string(stamp(GAMES_FILE)) + "|" + std::to_string(stamp(PRESETS_FILE)) + "|" +
                            std::to_string(stamp(CONFIG_FILE)) + "|" + (g_paused.load() ? "p" : "");
    if (!force && sig == g_launch_sig) return;
    g_launch_sig = sig;

    const json games = load_json_file(GAMES_FILE, json::object());
    const json presets = load_presets();
    const json cfg = get_runtime_config();
    std::map<std::string, std::pair<bool, bool>> want_dx;   // exe path -> flip, gpu
    std::set<std::string> want_nv;                          // exe name
    std::set<std::string> want_fso;                         // exe path
    if (!g_paused.load() && games.is_object())
        for (auto it = games.begin(); it != games.end(); ++it) {
            const json& g = it.value();
            if (!g.is_object() || !g.value("enabled", true)) continue;
            const auto eff = get_effective_features(cfg.value("mode", "balanced"), cfg.value("features", json::object()), g, presets).first;
            const bool flip = feature_enabled("windowed_flip", eff, g), gpu = feature_enabled("gpu_preference", eff, g);
            const std::string path = g.value("path", "");
            if ((flip || gpu) && !path.empty()) want_dx[path] = { flip, gpu };
            if (feature_enabled("fso_disable", eff, g) && !path.empty()) want_fso.insert(path);
            if (gpu_vendors().nvidia && feature_enabled("gpu_low_latency", eff, g)) want_nv.insert(to_lower(it.key()));
        }

    // Through the store, owner "launch:dx:<path>" / "launch:fso:<path>" / "launch:nv:<exe>", lifetime
    // App: put back when Optimizer quits, pauses or crashes
    int dx_set = 0, dx_back = 0;
    for (const std::string& who : originals().owners("launch:dx:"))
        if (!want_dx.count(who.substr(10))) { originals().release(fw::App, who); ++dx_back; }
    for (auto& kv : want_dx) {
        const fw::Change here = fw::Change::reg_delete(HKEY_CURRENT_USER, DXPREF_KEY, to_wide(kv.first));
        fw::Value now, orig;
        if (!fw::read(here, now)) continue;
        const bool ours = originals().original(here.id(), orig);   // already ours: merge into the original, not into our own value
        if (!ours) orig = now;
        const fw::Change c = dxpref_change(kv.first, orig, kv.second.first, kv.second.second);
        if (now == c.want) continue;   // in place, or the user's own setting already has it
        if (originals().take("launch:dx:" + kv.first, fw::App, { c }).done) ++dx_set;
    }
    if (dx_set) log_msg("[LAUNCH] Windowed game optimizations / GPU preference set for " + std::to_string(dx_set) + " game(s)");
    if (dx_back) log_msg("[LAUNCH] Put back the DirectX settings of " + std::to_string(dx_back) + " game(s)");

    int fso_set = 0, fso_back = 0;
    for (const std::string& who : originals().owners("launch:fso:"))
        if (!want_fso.count(who.substr(11))) { originals().release(fw::App, who); ++fso_back; }
    for (auto& path : want_fso) {
        if (originals().owns("launch:fso:" + path)) continue;   // already ours
        fw::Value now;
        if (!fw::read(fw::Change::reg_delete(HKEY_CURRENT_USER, LAYERS_KEY, to_wide(path)), now)) continue;
        if (value_text(now).find(FSO_FLAG) != std::wstring::npos) continue;   // already off: the user's own setting
        const fw::Change c = fso_change(path, now);
        if (originals().take("launch:fso:" + path, fw::App, { c }).done) ++fso_set;
    }
    if (fso_set) log_msg("[LAUNCH] Fullscreen optimizations off for " + std::to_string(fso_set) + " game(s)");
    if (fso_back) log_msg("[LAUNCH] Put back the fullscreen optimizations of " + std::to_string(fso_back) + " game(s)");

    const auto owned_nv = originals().owners("launch:nv:");
    if (want_nv.empty() && owned_nv.empty()) return;
    int nv_set = 0, nv_back = 0, no_profile = 0;
    for (const std::string& who : owned_nv)
        if (!want_nv.count(who.substr(10))) { originals().release(fw::App, who); ++nv_back; }
    for (auto& exe : want_nv) {
        if (originals().owns("launch:nv:" + exe)) continue;   // already on
        NvLlm r;
        {
            std::lock_guard<std::recursive_mutex> lk(g_nv_mutex);
            NvDrs* nv = nv_session();
            if (!nv) break;   // no driver to talk to
            r = nv_llm_read(*nv, exe);
        }
        if (!r.profile) { ++no_profile; continue; }   // games without a profile are left alone
        if (r.set && r.value == 1) continue;           // already 1
        if (originals().take("launch:nv:" + exe, fw::App, { fw::Change::custom("nvdrs_llm", to_wide(exe), L"", fw::Value::dword(1)) }).done) ++nv_set;
    }
    nvdrs_close();
    if (nv_set) log_msg("[NVIDIA] Low latency mode on for " + std::to_string(nv_set) + " game(s)" +
                        (no_profile ? " (" + std::to_string(no_profile) + " have no NVIDIA profile, left alone)" : ""));
    if (nv_back) log_msg("[NVIDIA] Low latency mode put back for " + std::to_string(nv_back) + " game(s)");
}

#ifdef OPTIMIZER_DEV
// `dev fwtest launch`: the DirectX preferences and fullscreen optimizations of a made-up game
// (nothing real), from no value at all and from a choice the user made (which must survive)
int dev_launch_test()
{
    const std::string path = "C:\\OptimizerFwTest\\game.exe";
    const fw::Change dx = fw::Change::reg_delete(HKEY_CURRENT_USER, DXPREF_KEY, to_wide(path));
    const fw::Change fso = fw::Change::reg_delete(HKEY_CURRENT_USER, LAYERS_KEY, to_wide(path));
    auto start_at = [](fw::Change c, const wchar_t* text) { c.want = text ? fw::Value::text(text) : fw::Value::none(); fw::apply(c); };
    int bad = 0;
    for (const bool own : { false, true }) {
        start_at(dx, own ? L"GpuPreference=1;" : nullptr);   // 1 = the user picked power saving
        start_at(fso, own ? L"~ HIGHDPIAWARE" : nullptr);
        fw::Value dx0, fso0;
        fw::read(dx, dx0);
        fw::read(fso, fso0);
        const fw::Change a = dxpref_change(path, dx0, true, true), b = fso_change(path, fso0);
        const bool right = value_text(a.want) == (own ? L"GpuPreference=1;SwapEffectUpgradeEnable=1;" : L"SwapEffectUpgradeEnable=1;GpuPreference=2;") &&
                           value_text(b.want) == (own ? std::wstring(L"~ HIGHDPIAWARE ") : std::wstring(L"~ ")) + FSO_FLAG;
        if (!right) { ++bad; log_msg("[FWTEST]   PROBLEM: wrong values: " + to_narrow(value_text(a.want)) + " / " + to_narrow(value_text(b.want))); }
        bad += dev_test_changes(std::string("launch settings, ") + (own ? "the user's own choices" : "nothing set"), { a, b });
    }
    start_at(dx, nullptr);
    start_at(fso, nullptr);
    return bad;
}

// `dev fwtest nvidia`: low latency on up to three listed games that have an NVIDIA profile, from the
// game's setting as it is and from a value of its own (3); the game's own setting goes back at the end
int dev_nvidia_test()
{
    engine_kinds_init();
    if (!gpu_vendors().nvidia || !system_dll(L"nvapi64.dll")) {
        log_msg("[FWTEST] No NVIDIA driver on this PC (nvapi64.dll), so there's nothing to test");
        return 0;
    }
    const json games = load_json_file(GAMES_FILE, json::object());
    int tested = 0, bad = 0;
    for (auto it = games.begin(); it != games.end() && tested < 3; ++it) {
        fw::Change c = fw::Change::custom("nvdrs_llm", to_wide(to_lower(it.key())), L"", fw::Value::dword(1));
        fw::Value yours;
        const bool profile = fw::read(c, yours);
        nvdrs_close();
        if (!profile) continue;
        ++tested;
        bad += dev_test_changes("NVIDIA low latency, " + it.key(), { c });
        fw::Change own = c;
        own.want = fw::Value::dword(3);
        fw::apply(own);
        nvdrs_close();
        bad += dev_test_changes("NVIDIA low latency, " + it.key() + " with its own value", { c });
        own.want = yours;
        const bool back = fw::apply(own);
        nvdrs_close();
        if (!back) { ++bad; log_msg("[FWTEST]   PROBLEM: " + it.key() + "'s own setting didn't come back at the end"); }
    }
    if (!tested) log_msg("[FWTEST] None of your listed games has an NVIDIA profile: add a well-known one on the Games page (cs2.exe works, installed or not) and run it again");
    return bad;
}
#endif

// Everything back (app closing, panic, crash recovery). The next sync sets it again.
void restore_launch_prefs()
{
    std::lock_guard<std::mutex> lk(g_launch_mutex);
    const int n = (int)(originals().owners("launch:dx:").size() + originals().owners("launch:fso:").size() + originals().owners("launch:nv:").size());
    originals().release(fw::App);
    nvdrs_close();
    if (n) log_msg("[LAUNCH] Game launch settings put back (" + std::to_string(n) + ")");
    g_launch_sig.clear();
}

// ---- AMD: Radeon Anti-Lag ----
// Through the Radeon driver's own settings DLL, with Optimizer's own declarations (radeon.h).
// It's a Keep on setting (checks.cpp), not a session tweak: Anti-Lag only works inside a game
// anyway, so it can simply stay on.
struct Radeon {
    HMODULE dll = nullptr;
    radeon::System* sys = nullptr;
    radeon::TerminateFn term = nullptr;
    bool open()
    {
        dll = LoadLibraryExW(L"amdadlx64.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!dll) return false;
        auto init = reinterpret_cast<radeon::InitializeFn>(GetProcAddress(dll, radeon::INITIALIZE));
        term = reinterpret_cast<radeon::TerminateFn>(GetProcAddress(dll, radeon::TERMINATE));
        return init && term && init(radeon::VERSION, &sys) == radeon::OK && sys;
    }
    ~Radeon()
    {
        if (sys && term) term();
        if (dll) FreeLibrary(dll);
    }
    // calls fn(gpu unique id, anti-lag, chill) for each GPU that has Anti-Lag
    template <class Fn> void each(Fn&& fn)
    {
        radeon::GpuList* gpus = nullptr;
        radeon::Settings3D* svc = nullptr;
        if (sys->GetGPUs(&gpus) == radeon::OK && gpus && sys->Get3DSettingsServices(&svc) == radeon::OK && svc)
            for (uint32_t i = 0; i < gpus->Size(); ++i) {
                radeon::Gpu* g = nullptr;
                if (gpus->At(i, &g) != radeon::OK || !g) continue;
                int32_t id = -1;
                g->UniqueId(&id);
                radeon::AntiLag* al = nullptr;
                radeon::Chill* ch = nullptr;
                bool sup = false;
                if (svc->GetAntiLag(g, &al) == radeon::OK && al && al->IsSupported(&sup) == radeon::OK && sup) {
                    svc->GetChill(g, &ch);
                    fn((int)id, al, ch);
                }
                if (ch) ch->Release();
                if (al) al->Release();
                g->Release();
            }
        if (svc) svc->Release();
        if (gpus) gpus->Release();
    }
};

// Every GPU with Anti-Lag, and whether Anti-Lag and Chill are on. False: the driver's
// settings couldn't be reached (no AMD driver, or an old one).
bool radeon_gpus(std::vector<RadeonGpu>& out)
{
    out.clear();
    Radeon r;
    if (!r.open()) return false;
    r.each([&](int id, radeon::AntiLag* al, radeon::Chill* ch) {
        RadeonGpu g;
        g.id = id;
        al->IsEnabled(&g.antilag);
        if (ch) ch->IsEnabled(&g.chill);
        out.push_back(g);
    });
    return true;
}

bool radeon_set_antilag(int id, bool on)
{
    Radeon r;
    if (!r.open()) return false;
    bool ok = false;
    r.each([&](int gid, radeon::AntiLag* al, radeon::Chill*) {
        if (gid == id) ok = al->SetEnabled(on) == radeon::OK;
    });
    return ok;
}

// Radeon Anti-Lag as a kind of change ("radeon_antilag", key = the card's driver unique ID):
// 1 on, 0 off
void register_radeon_kind()
{
    fw::register_kind("radeon_antilag", {
        [](const fw::Change& c, fw::Value& out) {
            std::vector<RadeonGpu> gpus;
            if (!radeon_gpus(gpus)) return false;
            const int id = _wtoi(c.key.c_str());
            for (const RadeonGpu& g : gpus)
                if (g.id == id) { out = fw::Value::dword(g.antilag ? 1 : 0); return true; }
            return false;
        },
        [](const fw::Change& c, const fw::Value& v) {
            if (!v.exists || v.data.size() != sizeof(DWORD)) return false;
            DWORD on = 0;
            memcpy(&on, v.data.data(), sizeof(on));
            return radeon_set_antilag(_wtoi(c.key.c_str()), on != 0);
        },
        [](const fw::Change&) { return !system_dll(L"amdadlx64.dll"); } });   // the driver's gone, and its settings with it
}

// ============================================================
// GPU LOAD  (for the Overview; only sampled while the window is open)
// ============================================================

std::atomic<double>    g_last_gpu{ -1.0 };          // -1 = not available on this PC
std::atomic<ULONGLONG> g_gpu_wanted_until{ 0 };     // the UI asked recently

static HANDLE g_stats_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);

// The window is polling status: keep the live numbers coming for a few seconds more.
void live_stats_poke()
{
    const ULONGLONG now = GetTickCount64();
    const bool was_asleep = now > g_gpu_wanted_until.load();
    g_gpu_wanted_until.store(now + 4000);
    if (was_asleep) SetEvent(g_stats_wake);
}

// CPU, RAM and GPU load for the Overview, once a second while the window asks for them.
// Otherwise the thread sleeps on an event and costs nothing, and the GPU counters (the
// "3D" engine load of every process, like Task Manager's GPU column: a heavy counter
// set) are closed, so their memory goes back too. (Before 3.4 this thread and the tray's
// woke every second or two forever, window or not.)
void live_stats_loop()
{
    PDH_HQUERY q = nullptr;
    PDH_HCOUNTER c = nullptr;
    bool gpu_ok = true, primed = false;
    std::vector<BYTE> buf;
    while (g_running.load()) {
        if (GetTickCount64() > g_gpu_wanted_until.load()) {
            if (q) { PdhCloseQuery(q); q = nullptr; primed = false; }
            std::vector<BYTE>().swap(buf);
            WaitForSingleObject(g_stats_wake, INFINITE);
            continue;
        }
        g_last_cpu.store(get_cpu_percent());
        g_last_mem.store(get_mem_percent());
        if (gpu_ok && !q) {
            gpu_ok = PdhOpenQueryW(nullptr, 0, &q) == ERROR_SUCCESS &&
                PdhAddEnglishCounterW(q, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &c) == ERROR_SUCCESS;
            if (!gpu_ok && q) { PdhCloseQuery(q); q = nullptr; }   // older Windows or no WDDM 2 driver: stays -1
        }
        if (q && PdhCollectQueryData(q) == ERROR_SUCCESS) {
            DWORD size = 0, count = 0;
            if (!primed) primed = true;   // rates need two samples
            else if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, nullptr) == PDH_MORE_DATA && size) {
                buf.resize(size);
                auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
                if (PdhGetFormattedCounterArrayW(c, PDH_FMT_DOUBLE, &size, &count, items) == ERROR_SUCCESS) {
                    double sum = 0;
                    for (DWORD i = 0; i < count; ++i)
                        if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA) sum += items[i].FmtValue.doubleValue;
                    g_last_gpu.store(std::min(100.0, std::max(0.0, sum)));
                }
            }
        }
        Sleep(1000);
    }
    if (q) PdhCloseQuery(q);
}
