// profiles.cpp: Startup shortcut, backup / restore / reset, profiles (export / import), uninstall.
#include "pch.h"
#include "engine.h"

// ============================================================
// STARTUP SHORTCUT
// ============================================================

bool is_startup_enabled()
{
    wchar_t dir[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, dir);
    return fs::exists(fs::path(dir) / L"Optimizer.lnk");
}

bool enable_startup()
{
    (void)CoInitialize(nullptr);
    wchar_t dir[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, dir);
    fs::path lnk = fs::path(dir) / L"Optimizer.lnk";

    IShellLinkW* pLink = nullptr;
    IPersistFile* pFile = nullptr;
    bool ok = false;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_IShellLinkW,
        reinterpret_cast<void**>(&pLink));
    if (SUCCEEDED(hr)) {
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        pLink->SetPath(exe);
        pLink->SetDescription(L"Optimizer (run on startup)");
        pLink->SetShowCmd(SW_SHOWMINNOACTIVE);
        hr = pLink->QueryInterface(IID_IPersistFile,
            reinterpret_cast<void**>(&pFile));
        if (SUCCEEDED(hr)) {
            ok = SUCCEEDED(pFile->Save(lnk.wstring().c_str(), TRUE));
            pFile->Release();
        }
        pLink->Release();
    }
    CoUninitialize();
    return ok;
}

bool disable_startup()
{
    wchar_t dir[MAX_PATH]{};
    SHGetFolderPathW(nullptr, CSIDL_STARTUP, nullptr, 0, dir);
    fs::path lnk = fs::path(dir) / L"Optimizer.lnk";
    try {
        if (fs::exists(lnk)) { (void)fs::remove(lnk); return true; }
    }
    catch (...) {}
    return false;
}

void toggle_startup()
{
    if (is_startup_enabled()) {
        if (disable_startup()) log_msg("[STARTUP] Disabled");
    }
    else {
        if (enable_startup()) log_msg("[STARTUP] Enabled");
    }
}

// ============================================================
// BACKUP / RESTORE / RESET
// ============================================================

fs::path backup_dir_path()
{
    char buf[32];
    time_t t = time(nullptr);
    tm tm_info{};
    localtime_s(&tm_info, &t);
    strftime(buf, sizeof(buf), "backup_%Y%m%d_%H%M%S", &tm_info);
    return APPDATA_DIR / buf;
}

// ============================================================
// EXPORT / IMPORT (named config zips, via Windows' tar.exe)
// ============================================================

static std::vector<fs::path> get_config_files()
{
    return {
        CONFIG_FILE,
        GAMES_FILE,
        CLOSE_APPS_FILE,
        REOPEN_APPS_FILE,
        PROCESS_GROUPS_FILE,
        THEMES_FILE,
        NEVER_ASK_FILE,
        PRESETS_FILE
    };
}

bool export_config(const std::string& name)
{
    try {
        (void)fs::create_directories(PROFILES_DIR);
        fs::path zip = PROFILES_DIR / (name + ".zip");

        // Build temp staging folder
        fs::path stage = PROFILES_DIR / ("_stage_" + name);
        (void)fs::create_directories(stage);

        // Copy all config files into staging folder
        for (auto& f : get_config_files())
            if (fs::exists(f))
                (void)fs::copy_file(f, stage / f.filename(),
                    fs::copy_options::overwrite_existing);

        // Remove existing zip if present
        if (fs::exists(zip)) (void)fs::remove(zip);

        // Windows' tar.exe writes the zip (-a picks the format from the .zip name)
        const std::wstring tar = tar_exe();
        if (!tar.empty()) {
            std::wstring cmd = L"\"" + tar + L"\" -a -c -f \"" + zip.wstring() + L"\" -C \"" + stage.wstring() + L"\"";
            for (auto& e : fs::directory_iterator(stage)) cmd += L" \"" + e.path().filename().wstring() + L"\"";
            (void)run_hidden(cmd);
        }
        // Cleanup staging folder
        (void)fs::remove_all(stage);

        if (fs::exists(zip)) {
            log_msg("[PROFILE] Saved: " + zip.string());
            return true;
        }
        log_msg("[PROFILE] Failed to create zip");
        return false;
    }
    catch (std::exception& e) {
        log_msg(std::string("[PROFILE] Error: ") + e.what());
        return false;
    }
}

bool import_config(const std::string& name)
{
    try {
        fs::path zip = PROFILES_DIR / (name + ".zip");
        if (!fs::exists(zip)) {
            // Also check current directory
            zip = fs::path(name + ".zip");
            if (!fs::exists(zip)) {
                log_msg("[PROFILE] File not found: " + name + ".zip");
                log_msg("[PROFILE] Place the zip in: " + PROFILES_DIR.string());
                return false;
            }
        }

        // Stage extract folder
        fs::path stage = PROFILES_DIR / ("_import_" + name);
        (void)fs::create_directories(stage);

        // Windows' tar.exe reads zips too (including ones PowerShell made in older versions)
        const std::wstring tar = tar_exe();
        if (!tar.empty()) (void)run_hidden(L"\"" + tar + L"\" -x -f \"" + zip.wstring() + L"\" -C \"" + stage.wstring() + L"\"");
        // Copy extracted files to AppData
        int copied = 0;
        for (auto& entry : fs::recursive_directory_iterator(stage)) {
            if (!entry.is_regular_file()) continue;
            std::string fn = entry.path().filename().string();
            // Only import known config files
            static const std::set<std::string> allowed = {
                "config.json", "games.json", "close_apps.json",
                "reopen_apps.json", "process_groups.json",
                "themes.json", "never_ask.json", "presets.json"
            };
            if (!allowed.count(fn)) continue;
            (void)fs::copy_file(entry.path(), APPDATA_DIR / fn,
                fs::copy_options::overwrite_existing);
            copied++;
        }

        (void)fs::remove_all(stage);

        if (copied > 0) {
            refresh_runtime_config();
            log_msg("[PROFILE] Loaded " + std::to_string(copied) +
                " files from " + name + ".zip");
            log_msg("[PROFILE] Restart optimizer to apply all changes");
            return true;
        }
        log_msg("[PROFILE] No valid config files found in zip");
        return false;
    }
    catch (std::exception& e) {
        log_msg(std::string("[PROFILE] Error: ") + e.what());
        return false;
    }
}

void list_exports()
{
    if (!fs::exists(PROFILES_DIR)) {
        log_msg("[PROFILE] No exports folder yet. Use: profile save <name>");
        return;
    }
    std::vector<std::string> found;
    for (auto& entry : fs::directory_iterator(PROFILES_DIR)) {
        if (entry.path().extension() == ".zip")
            found.push_back(entry.path().stem().string());
    }
    if (found.empty()) {
        log_msg("[PROFILE] No config zips found in " + PROFILES_DIR.string());
        return;
    }
    log_msg("[PROFILE] Available configs (" +
        std::to_string(found.size()) + "):");
    for (auto& n : found)
        log_msg("  " + n);
    log_msg("[PROFILE] Use: profile load <name>  to load one");
}

// ============================================================
// COPY PROFILE
// ============================================================
void copy_profile(const std::string& src, const std::string& dst)
{
    json games = load_json_file(GAMES_FILE, json::object());
    std::string sl = to_lower(src);
    std::string dl = to_lower(dst);
    if (!games.contains(sl)) {
        log_msg("[PROFILE] Source not found: " + src);
        log_msg("[PROFILE] Available: check games.json");
        return;
    }
    if (games.contains(dl)) {
        log_msg("[PROFILE] " + dst + " already exists. Overwrite? (yes/no)");
        // Simple inline confirm
        std::string line;
        input_getline(line);
        if (to_lower(trim(line)) != "yes") {
            log_msg("[PROFILE] Cancelled");
            return;
        }
    }
    games[dl] = games[sl];
    save_json_file(GAMES_FILE, games);
    log_msg("[PROFILE] Copied " + src + " -> " + dst);
}

// ============================================================
// UNINSTALL  (revert everything, then remove app and/or configs)
// ============================================================
void uninstall_app(bool del_exe, bool del_config)
{
    log_msg("[UNINSTALL] Putting every setting back...");
    try { global_cleanup(false); } catch (...) {}
    try { undo_all_system_fixes(); } catch (...) {}   // one-time fixes from System checks go too
    try { disable_startup(); } catch (...) {}

    wchar_t exe[MAX_PATH]{}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    // In the protected folder, not in Temp: it runs as administrator, so nobody else may change it
    const fs::path script = SAFE_DIR.parent_path() / L"uninstall.cmd";
    wchar_t sys[MAX_PATH]{}; GetSystemDirectoryW(sys, MAX_PATH);

    // A small batch file that waits for us to exit (up to ~40 s), removes what was
    // chosen, then deletes itself. % is doubled so a path can't break the batch syntax.
    auto esc = [](const std::string& s) { std::string o; for (char c : s) { o += c; if (c == '%') o += '%'; } return o; };
    const std::string exe_n = esc(to_narrow(exe)), appdata_n = esc(to_narrow(APPDATA_DIR.wstring()));
    std::string bat = "@echo off\r\nchcp 65001 >nul\r\nset n=0\r\n:wait\r\n";   // 65001: the paths below are UTF-8
    if (del_exe) bat += "del /f /q \"" + exe_n + "\" >nul 2>&1\r\nif exist \"" + exe_n + "\" goto again\r\n";
    if (del_config) bat += "rmdir /s /q \"" + appdata_n + "\" >nul 2>&1\r\nif exist \"" + appdata_n + "\" goto again\r\n";
    bat += "goto finish\r\n:again\r\nset /a n+=1\r\nif %n% geq 40 goto finish\r\nping -n 2 127.0.0.1 >nul\r\ngoto wait\r\n:finish\r\n";
    if (del_exe) bat += "del /f /q \"" + exe_n + ".bak\" >nul 2>&1\r\ndel /f /q \"" + esc(to_narrow((fs::path(exe).parent_path() / L"optimizer.old.exe").wstring())) + "\" >nul 2>&1\r\n";
    if (del_config) bat += "rmdir /s /q \"" + esc(to_narrow(SAFE_DIR.wstring())) + "\" >nul 2>&1\r\n";
    bat += "(goto) 2>nul & del \"%~f0\" & rmdir \"" + esc(to_narrow(SAFE_DIR.parent_path().wstring())) + "\" 2>nul\r\n";   // the second only if it's empty: other users have theirs in it

    try { std::ofstream f(script, std::ios::binary); f << bat; f.close(); }
    catch (...) { log_msg("[UNINSTALL] Could not write cleanup script. Aborting."); return; }

    const std::wstring cmd = std::wstring(sys) + L"\\cmd.exe";   // the full path: a name alone is looked for next to the exe first
    std::wstring cmdline = L"\"" + cmd + L"\" /d /c \"" + script.wstring() + L"\"";
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmdline.begin(), cmdline.end());
    buf.push_back(L'\0');
    if (CreateProcessW(cmd.c_str(), buf.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, sys, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }

    std::string what = (del_exe && del_config) ? "app + config folder"
                     : del_exe ? "app (.exe)" : "config folder";
    log_msg("[UNINSTALL] Scheduled removal of: " + what + ". Optimizer will now close.");
    safe_exit("Uninstall");
}
