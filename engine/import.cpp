// import.cpp: Finding where games live (games.json "path", for icons) and Import games (Steam, Epic, GOG, Xbox, others).
#include "pch.h"
#include "engine.h"

// ============================================================
// FINDING WHERE GAMES LIVE  (games.json "path", used for their icons)
// ============================================================

// Steam's own folder plus every extra library drive listed in libraryfolders.vdf
static std::vector<fs::path> steam_game_dirs()
{
    std::vector<fs::path> out;
    std::wstring steam;
    const std::pair<HKEY, const wchar_t*> keys[] = {
        { HKEY_CURRENT_USER,  L"SOFTWARE\\Valve\\Steam" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam" },
        { HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam" },
    };
    for (auto& k : keys) {
        for (const wchar_t* value : { L"SteamPath", L"InstallPath" }) {
            wchar_t buf[MAX_PATH]{};
            DWORD len = sizeof(buf);
            if (RegGetValueW(k.first, k.second, value, RRF_RT_REG_SZ, nullptr, buf, &len) == ERROR_SUCCESS && buf[0])
                steam = buf;
            if (!steam.empty()) break;
        }
        if (!steam.empty()) break;
    }
    if (steam.empty()) return out;
    std::error_code ec;
    out.push_back(fs::path(steam) / L"steamapps" / L"common");
    std::ifstream f(fs::path(steam) / L"steamapps" / L"libraryfolders.vdf");
    std::string line;
    while (std::getline(f, line)) {
        // 		"path"		"D:\\SteamLibrary"
        const size_t k = line.find("\"path\"");
        if (k == std::string::npos) continue;
        const size_t q1 = line.find('"', k + 6), q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
        if (q2 == std::string::npos) continue;
        std::string raw = line.substr(q1 + 1, q2 - q1 - 1), lib;
        for (size_t i = 0; i < raw.size(); ++i) {   // the file escapes backslashes
            lib += raw[i];
            if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == '\\') ++i;
        }
        if (!lib.empty()) out.push_back(fs::path(to_wide(lib)) / L"steamapps" / L"common");
    }
    return out;
}

// Every folder the Epic launcher says it installed a game into
static std::vector<fs::path> epic_game_dirs()
{
    std::vector<fs::path> out;
    wchar_t pd[MAX_PATH]{};
    if (SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, 0, pd) != S_OK) return out;
    const fs::path manifests = fs::path(pd) / L"Epic" / L"EpicGamesLauncher" / L"Data" / L"Manifests";
    std::error_code ec;
    if (!fs::exists(manifests, ec)) return out;
    for (auto& e : fs::directory_iterator(manifests, ec)) {
        if (e.path().extension() != ".item") continue;
        std::ifstream f(e.path());
        json j = json::parse(f, nullptr, false);
        if (j.is_object() && j.contains("InstallLocation") && j["InstallLocation"].is_string())
            out.push_back(fs::path(to_wide(j["InstallLocation"].get<std::string>())));
    }
    return out;
}

// Folders games usually end up in, on every fixed drive
static std::vector<fs::path> common_game_dirs()
{
    std::vector<fs::path> out;
    std::error_code ec;
    wchar_t buf[MAX_PATH]{};
    for (int id : { CSIDL_PROGRAM_FILES, CSIDL_PROGRAM_FILESX86, CSIDL_LOCAL_APPDATA })
        if (SHGetFolderPathW(nullptr, id, nullptr, 0, buf) == S_OK) out.push_back(fs::path(buf));
    const wchar_t* named[] = { L"Games", L"Riot Games", L"SteamLibrary", L"Epic Games", L"XboxGames", L"Program Files (x86)\\Steam\\steamapps\\common" };
    wchar_t drives[256]{};
    const DWORD n = GetLogicalDriveStringsW(255, drives);
    for (DWORD i = 0; i < n;) {
        const std::wstring root = drives + i;
        i += (DWORD)root.size() + 1;
        if (root.empty() || GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
        for (const wchar_t* d : named) {
            const fs::path pth = fs::path(root) / d;
            if (fs::exists(pth, ec)) out.push_back(pth);
        }
    }
    return out;
}

// Fills in games.json "path" for games that don't have one yet: processes running
// right now, the App Paths registry, then a depth- and time-limited walk of the
// game folders above. Slow enough to belong on a worker thread. The automatic run at
// startup (force false) skips the disk walk when the same games were already searched
// for in the last week and not found (usually games that aren't installed): it used to
// re-walk every drive for up to 40 s on every launch. `findicons` and the Games page
// button always search.
void resolve_game_paths(bool force)
{
    json g = load_json_file(GAMES_FILE, json::object());
    if (!g.is_object()) return;
    std::error_code ec;
    std::map<std::string, std::string> want;   // lowercase exe -> games.json key
    for (auto it = g.begin(); it != g.end(); ++it) {
        if (!it.value().is_object()) continue;
        const std::string have = it.value().value("path", "");
        if (!have.empty() && fs::exists(fs::path(to_wide(have)), ec)) continue;
        want[to_lower(it.key())] = it.key();
    }
    if (want.empty()) return;
    const fs::path memo_file = APPDATA_DIR / "icon_search.json";
    json searched = json::array();
    for (auto& kv : want) searched.push_back(kv.first);   // std::map: already sorted
    const long long now_s = (long long)time(nullptr);
    const json memo = load_json_file(memo_file, json::object());
    const bool recent = memo.is_object() && memo.value("want", json()) == searched &&
                        now_s - memo.value("at", 0LL) < 7LL * 86400;
    if (!force && recent) return;
    log_msg("[ICONS] Looking for " + std::to_string(want.size()) + " game" + (want.size() == 1 ? "" : "s") + " on disk...");

    std::map<std::string, std::wstring> found;
    for (auto& pr : enumerate_processes()) {   // anything running right now is free
        const std::string k = to_lower(pr.name);
        if (want.count(k) && !pr.exe_path.empty()) found[k] = pr.exe_path;
    }
    for (auto& kv : want) {                    // apps that registered themselves with Windows
        if (found.count(kv.first)) continue;
        const std::wstring key = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + to_wide(kv.first);
        for (HKEY root : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER }) {
            wchar_t buf[MAX_PATH]{};
            DWORD len = sizeof(buf);
            if (RegGetValueW(root, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, buf, &len) == ERROR_SUCCESS &&
                buf[0] && fs::exists(fs::path(buf), ec)) {
                found[kv.first] = buf;
                break;
            }
        }
    }
    if (found.size() < want.size()) {
        std::vector<fs::path> roots = steam_game_dirs();
        for (auto& d : epic_game_dirs()) roots.push_back(d);
        for (auto& d : common_game_dirs()) roots.push_back(d);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(40);
        size_t seen = 0;
        for (auto& root : roots) {
            if (found.size() == want.size() || std::chrono::steady_clock::now() > deadline) break;
            if (!fs::exists(root, ec)) continue;
            fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
            for (; it != end; it.increment(ec)) {
                if (ec) { ec.clear(); continue; }
                if (++seen % 4096 == 0 && (std::chrono::steady_clock::now() > deadline || !g_running.load())) break;
                if (it->is_directory(ec)) {
                    if (it.depth() >= 6) it.disable_recursion_pending();
                    continue;
                }
                const std::string name = to_lower(to_narrow(it->path().filename().wstring()));
                auto w = want.find(name);
                if (w != want.end() && !found.count(name)) {
                    found[name] = it->path().wstring();
                    if (found.size() == want.size()) break;
                }
            }
        }
    }
    for (auto& kv : found) g[want[kv.first]]["path"] = to_narrow(kv.second);
    if (!found.empty()) save_json_file(GAMES_FILE, g);
    json left = json::array();   // what's still missing, so the next startup can skip the walk
    for (auto& kv : want) if (!found.count(kv.first)) left.push_back(kv.first);
    if (left.empty()) { std::error_code rm; fs::remove(memo_file, rm); }
    else save_json_file(memo_file, json{ { "want", left }, { "at", now_s } });
    const size_t missing = want.size() - found.size();
    log_msg("[ICONS] Found " + std::to_string(found.size()) + " of " + std::to_string(want.size()) +
        (missing ? ". The rest get their icon the next time you play them." : "."));
}

// ============================================================
// IMPORTING INSTALLED GAMES  (Games > Import games)
// ============================================================
// Reads what each launcher says it installed (Steam manifests, Epic manifests, GOG's
// registry keys, the Xbox app's XboxGames folders, and Windows' uninstall list for
// Riot, Blizzard, EA, Ubisoft and Rockstar), then picks the exe each game really runs
// as. Nothing is added until the user ticks it in the window.
static std::string alnum_lower(const std::string& s)
{
    std::string o;
    for (char c : s) if (isalnum((unsigned char)c)) o += (char)tolower((unsigned char)c);
    return o;
}

// "Counter-Strike 2" -> "cs2", "Half-Life" -> "hl": exes are often named this way
static std::string initials(const std::string& s)
{
    std::string o;
    bool start = true;
    for (char c : s) {
        if (isdigit((unsigned char)c)) { o += c; start = true; }
        else if (isalpha((unsigned char)c)) { if (start) o += (char)tolower((unsigned char)c); start = false; }
        else if (c != '\'') start = true;
    }
    return o;
}

// The exe a game folder actually runs as. Candidates skip installers, crash reporters,
// redistributables, anti-cheat wrappers and engine tools (Source games ship dozens of
// bigger tool exes next to the game). Then, best first: Unreal's *-Shipping.exe (the
// real process behind the small launcher stub), an exe named after the game (full
// name, folder name or initials, so cs2.exe matches "Counter-Strike 2"), and finally
// the biggest exe closest to the top of the folder.
static std::wstring main_exe_in(const fs::path& dir, const std::string& name, const std::string& folder = "")
{
    static const char* junk[] = { "unins", "setup", "install", "redist", "dxsetup", "crash", "report", "helper",
        "easyanticheat", "beservice", "battleye", "prereq", "updater", "launcher", "bootstrap", "cefprocess", "webhelper",
        "dotnet", "directx", "touchup", "cleanup", "benchmark", "config", "editor", "server", "uploader", "stockfish", "publish" };
    static const char* tools[] = { "vconsole", "qc_eyes", "studiomdl", "hlds", "srcds", "elementviewer", "vbsp", "vvis",
        "vrad", "vlocalize", "maretf", "hammer", "hlmv", "hlfaceposer", "captioncompiler", "glview", "height2normal",
        "motionmapper", "vtex", "shadercompile", "vpk", "bspzip", "dmxconvert", "dmxedit", "demoinfo", "vtf2tga", "resourcecompiler" };
    static const char* skip_dirs[] = { "_commonredist", "redist", "redistributables", "directx", "support", "easyanticheat",
        "battleye", "__installer", "installers", "prerequisites", "commonredist", "vcredist", "dotnet", "sdk", "sdktools" };
    std::set<std::string> want = { alnum_lower(name), alnum_lower(folder), initials(name), initials(folder) };
    want.erase("");
    auto matches = [&](const std::string& stem) {
        for (const std::string& w : want) {
            if (stem == w) return true;
            if (stem.size() >= 4 && w.size() >= 4 && (w.find(stem) != std::string::npos || stem.find(w) != std::string::npos)) return true;
            if (stem.size() >= 6 && w.find(stem.substr(0, 6)) != std::string::npos) return true;
        }
        return false;
    };
    struct Pick { std::wstring path; int tier = -1; int depth = 99; uintmax_t size = 0; } best;
    std::error_code ec;
    size_t seen = 0;
    fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        if (++seen > 20000) break;   // a huge folder: what we have is good enough
        const std::string fn = to_lower(to_narrow(it->path().filename().wstring()));
        if (it->is_directory(ec)) {
            bool skip = it.depth() >= 5;
            for (const char* d : skip_dirs) skip |= fn == d;
            if (skip) it.disable_recursion_pending();
            continue;
        }
        if (fn.size() < 5 || fn.compare(fn.size() - 4, 4, ".exe") != 0) continue;
        const std::string stem = fn.substr(0, fn.size() - 4);
        bool bad = false;
        for (const char* j : junk) bad |= stem.find(j) != std::string::npos;
        for (const char* t : tools) bad |= stem.rfind(t, 0) == 0;
        for (const char* suf : { "_eac", "_be", "_eac_eos" }) bad |= stem.size() > strlen(suf) && stem.compare(stem.size() - strlen(suf), strlen(suf), suf) == 0;
        if (bad) continue;
        const uintmax_t size = it->file_size(ec);
        if (ec) { ec.clear(); continue; }
        Pick c{ it->path().wstring(), stem.find("-shipping") != std::string::npos ? 2 : matches(alnum_lower(stem)) ? 1 : 0, it.depth(), size };
        const bool better = c.tier != best.tier ? c.tier > best.tier
                          : c.tier == 0 ? (c.depth != best.depth ? c.depth < best.depth : c.size > best.size)
                          : c.size > best.size;
        if (better) best = c;
    }
    return best.path;
}

static std::string acf_value(const std::string& text, const char* key)   // "name"		"Counter-Strike 2"
{
    const std::string k = std::string("\"") + key + "\"";
    const size_t p = text.find(k);
    if (p == std::string::npos) return "";
    const size_t q1 = text.find('"', p + k.size());
    const size_t q2 = q1 == std::string::npos ? q1 : text.find('"', q1 + 1);
    return q2 == std::string::npos ? "" : text.substr(q1 + 1, q2 - q1 - 1);
}

std::vector<FoundGame> scan_installed_games()
{
    std::vector<FoundGame> out;
    std::set<std::string> have;   // exe (lowercase), so each game shows once
    std::error_code ec;
    auto add = [&](const std::string& name, const std::wstring& exe, const std::string& launcher) {
        if (exe.empty() || !fs::exists(fs::path(exe), ec)) return;
        const std::string e = to_lower(to_narrow(fs::path(exe).filename().wstring()));
        if (!have.insert(e).second) return;
        out.push_back({ name, e, launcher, exe });
    };
    auto not_a_game = [](const std::string& n) {
        const std::string l = to_lower(n);
        for (const char* w : { "redistributable", "steamworks", "proton", "steam linux runtime", "dedicated server", "sdk",
                               "steamvr", "launcher", "battle.net", "ea app", "ubisoft connect", "riot client", "social club",
                               "wallpaper engine" })
            if (l.find(w) != std::string::npos) return true;
        return false;
    };
    // Steam: every library's appmanifest_*.acf names the game and its folder
    for (const fs::path& common : steam_game_dirs()) {
        const fs::path apps = common.parent_path();
        if (!fs::exists(apps, ec)) continue;
        for (auto& e : fs::directory_iterator(apps, ec)) {
            const std::string fn = to_lower(to_narrow(e.path().filename().wstring()));
            if (fn.rfind("appmanifest_", 0) != 0) continue;
            std::ifstream f(e.path());
            const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            const std::string name = acf_value(text, "name"), dir = acf_value(text, "installdir");
            if (name.empty() || dir.empty() || not_a_game(name)) continue;
            const fs::path folder = common / to_wide(dir);
            if (fs::exists(folder, ec)) add(name, main_exe_in(folder, name, dir), "steam");
        }
    }
    // Epic: one .item manifest per install
    {
        wchar_t pd[MAX_PATH]{};
        if (SHGetFolderPathW(nullptr, CSIDL_COMMON_APPDATA, nullptr, 0, pd) == S_OK) {
            const fs::path manifests = fs::path(pd) / L"Epic" / L"EpicGamesLauncher" / L"Data" / L"Manifests";
            if (fs::exists(manifests, ec))
                for (auto& e : fs::directory_iterator(manifests, ec)) {
                    if (e.path().extension() != ".item") continue;
                    std::ifstream f(e.path());
                    const json j = json::parse(f, nullptr, false);
                    if (!j.is_object()) continue;
                    const std::string name = j.value("DisplayName", ""), loc = j.value("InstallLocation", ""), run = j.value("LaunchExecutable", "");
                    bool game = !j.contains("AppCategories");
                    if (j.contains("AppCategories") && j["AppCategories"].is_array())
                        for (auto& c : j["AppCategories"]) game |= c.is_string() && c.get<std::string>() == "games";
                    if (!game || name.empty() || loc.empty() || not_a_game(name)) continue;
                    std::wstring exe;
                    const std::string rl = to_lower(run);   // Fortnite's is a bootstrapper, not the game process
                    if (!run.empty() && rl.find("launcher") == std::string::npos && rl.find("bootstrap") == std::string::npos)
                        exe = (fs::path(to_wide(loc)) / to_wide(run)).wstring();
                    if (exe.empty() || !fs::exists(fs::path(exe), ec)) exe = main_exe_in(fs::path(to_wide(loc)), name);
                    add(name, exe, "epic");
                }
        }
    }
    // GOG Galaxy: registry keys hold the exact exe
    {
        HKEY k;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\GOG.com\\Games", 0, KEY_READ, &k) == ERROR_SUCCESS) {
            wchar_t sub[128];
            for (DWORD i = 0, n = 128; RegEnumKeyExW(k, i, sub, &n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, n = 128) {
                wchar_t name[256]{}, exe[MAX_PATH]{};
                DWORD a = sizeof(name), b = sizeof(exe);
                RegGetValueW(k, sub, L"gameName", RRF_RT_REG_SZ, nullptr, name, &a);
                RegGetValueW(k, sub, L"exe", RRF_RT_REG_SZ, nullptr, exe, &b);
                if (name[0] && exe[0]) add(to_narrow(name), exe, "gog");
            }
            RegCloseKey(k);
        }
    }
    // Xbox app / Microsoft Store: X:\XboxGames\<Game>\Content
    {
        wchar_t drives[256]{};
        const DWORD n = GetLogicalDriveStringsW(255, drives);
        for (DWORD i = 0; i < n;) {
            const std::wstring root = drives + i;
            i += (DWORD)root.size() + 1;
            if (root.empty() || GetDriveTypeW(root.c_str()) != DRIVE_FIXED) continue;
            const fs::path xg = fs::path(root) / L"XboxGames";
            if (!fs::exists(xg, ec)) continue;
            for (auto& e : fs::directory_iterator(xg, ec)) {
                if (!e.is_directory(ec)) continue;
                const std::string name = to_narrow(e.path().filename().wstring());
                const fs::path content = e.path() / L"Content";
                if (fs::exists(content, ec) && !not_a_game(name)) add(name, main_exe_in(content, name), "xbox");
            }
        }
    }
    // Riot, Blizzard, EA, Ubisoft and Rockstar games list themselves as installed programs
    {
        const std::pair<const char*, const char*> publishers[] = {
            { "riot games", "riot" }, { "blizzard", "battlenet" }, { "electronic arts", "ea" }, { "ubisoft", "ubisoft" }, { "rockstar games", "rockstar" } };
        for (HKEY root : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER })
            for (const wchar_t* path : { L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall", L"SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall" }) {
                HKEY k;
                if (RegOpenKeyExW(root, path, 0, KEY_READ, &k) != ERROR_SUCCESS) continue;
                wchar_t sub[256];
                for (DWORD i = 0, n = 256; RegEnumKeyExW(k, i, sub, &n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS; ++i, n = 256) {
                    wchar_t pub[256]{}, name[256]{}, loc[MAX_PATH]{};
                    DWORD a = sizeof(pub), b = sizeof(name), c = sizeof(loc);
                    RegGetValueW(k, sub, L"Publisher", RRF_RT_REG_SZ, nullptr, pub, &a);
                    RegGetValueW(k, sub, L"DisplayName", RRF_RT_REG_SZ, nullptr, name, &b);
                    RegGetValueW(k, sub, L"InstallLocation", RRF_RT_REG_SZ, nullptr, loc, &c);
                    if (!pub[0] || !name[0] || !loc[0]) continue;
                    const std::string p = to_lower(to_narrow(pub)), nm = to_narrow(name);
                    for (auto& pb : publishers)
                        if (p.find(pb.first) != std::string::npos && !not_a_game(nm) && fs::exists(fs::path(loc), ec)) {
                            add(nm, main_exe_in(fs::path(loc), nm), pb.second);
                            break;
                        }
                }
                RegCloseKey(k);
            }
    }
    std::sort(out.begin(), out.end(), [](const FoundGame& a, const FoundGame& b) { return to_lower(a.name) < to_lower(b.name); });
    return out;
}

std::mutex             g_found_mutex;
std::vector<FoundGame> g_found_games;
std::atomic<int>       g_found_state{ 0 };   // 0 not run, 1 scanning, 2 done
