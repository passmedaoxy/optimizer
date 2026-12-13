// app.cpp: Entry point, launcher / worker processes, system tray (incl. putting everything back
// when Windows shuts down or logs off).
#include "pch.h"
#include "engine.h"

// ============================================================
// SYSTEM TRAY
// ============================================================

static LRESULT CALLBACK tray_wnd_proc(
    HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == TRAY_ICON_MSG) {
        if (lparam == WM_LBUTTONUP) {
            ui_toggle();
            return 0;
        }
        if (lparam == WM_RBUTTONUP) {
            HMENU menu = CreatePopupMenu();
            // What's happening right now (not clickable)
            {
                std::string live;
                {
                    std::lock_guard<std::mutex> lk(g_game_name_mutex);
                    if (g_session_active.load() && !g_current_game_name.empty()) {
                        live = "Optimizing " + g_current_game_name;
                        if (!g_companion_games.empty()) live += " +" + std::to_string(g_companion_games.size());
                    }
                }
                if (live.empty()) live = g_paused.load() ? "Paused" : "Waiting for a game";
                AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, to_wide(live).c_str());
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            }
            // Preset picker: the check marks the active one (ids 100+)
            const json tray_presets = load_presets();
            std::vector<std::string> tray_keys = { "recommended", "safe", "balanced", "aggressive" };
            for (auto it = tray_presets.begin(); it != tray_presets.end(); ++it)
                if (!is_builtin_preset(it.key())) tray_keys.push_back(it.key());
            {
                HMENU sub = CreatePopupMenu();
                const std::string active = resolve_mode(get_runtime_config().value("mode", "balanced"), tray_presets);
                for (size_t i = 0; i < tray_keys.size() && i < 50; ++i) {
                    if (i == 4) AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(sub, MF_STRING | (tray_keys[i] == active ? MF_CHECKED : 0), 100 + (UINT)i,
                        to_wide(preset_display_name(tray_presets, tray_keys[i])).c_str());
                }
                AppendMenuW(menu, MF_POPUP, (UINT_PTR)sub, L"Preset");
            }
            AppendMenuW(menu, MF_STRING, 1, L"Open Optimizer");
            AppendMenuW(menu, MF_STRING, 2, L"Hide Window");
            AppendMenuW(menu, MF_STRING, 3,
                g_paused.load() ? L"Resume" : L"Pause");
            AppendMenuW(menu, MF_STRING, 5, L"Diagnostics Snapshot");
            AppendMenuW(menu, MF_STRING, 6, L"What Optimizer Does");
            AppendMenuW(menu, MF_STRING, 7, L"Open Log");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, 4, L"Quit (reverts everything)");

            POINT pt{};
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            UINT cmd = TrackPopupMenu(
                menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                pt.x, pt.y, 0, hwnd, nullptr);
            DestroyMenu(menu);

            switch (cmd) {
            case 1: ui_show();           break;
            case 2: ui_hide();           break;
            case 3:
                g_paused.store(!g_paused.load());
                log_msg(g_paused.load() ? "[STATE] Paused" : "[STATE] Resumed");
                break;
            case 4: std::thread([]() { safe_exit("Tray exit"); }).detach(); break;   // restoring blocks, keep the UI live
            case 5: diagnostics_snapshot(); break;
            case 6: self_audit_report();    break;
            case 7: open_log();             break;
            default:
                if (cmd >= 100 && cmd - 100 < tray_keys.size()) bridge::set_mode(tray_keys[cmd - 100]);
                break;
            }
            return 0;
        }
        return 0;
    }
    if (msg == WM_HOTKEY && wparam == HOTKEY_PANIC) {
        // Reverting takes seconds (powercfg, netsh, services); keep the window responsive
        std::thread(panic_revert).detach();
        return 0;
    }
    if (msg == WM_SHOW_UI) {
        ui_show();
        return 0;
    }
    if (msg == WM_PANIC_ENABLE) {
        RegisterHotKey(hwnd, HOTKEY_PANIC, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'R');
        return 0;
    }
    if (msg == WM_PANIC_DISABLE) {
        UnregisterHotKey(hwnd, HOTKEY_PANIC);
        return 0;
    }
    // Windows shutting down or logging off mid-game: put everything back first, the way
    // quitting does. While it works Windows shows the reason below (and lets the user
    // force it). Before 3.2 nothing handled this: the PC stayed tweaked until the next start.
    if (msg == WM_QUERYENDSESSION) {
        if (g_session_active.load()) ShutdownBlockReasonCreate(hwnd, L"Optimizer is putting your PC's settings back");
        return TRUE;
    }
    if (msg == WM_ENDSESSION) {
        if (wparam) {
            HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            std::thread([done]() { safe_exit("Windows is shutting down"); if (done) SetEvent(done); }).detach();
            // wait for it (up to 30 s), still answering messages, but not WM_CLOSE: safe_exit
            // posts that when it's done, and the window shouldn't close inside this message
            // (`done` stays open: if this gives up first, safe_exit may still set it)
            const ULONGLONG until = GetTickCount64() + 30000;
            while (done && GetTickCount64() < until &&
                   MsgWaitForMultipleObjects(1, &done, FALSE, 200, QS_ALLINPUT) != WAIT_OBJECT_0) {
                MSG m;
                while (PeekMessageW(&m, nullptr, 0, WM_CLOSE - 1, PM_REMOVE) || PeekMessageW(&m, nullptr, WM_CLOSE + 1, 0xFFFFFFFF, PM_REMOVE)) {
                    TranslateMessage(&m);
                    DispatchMessageW(&m);
                }
            }
        }
        ShutdownBlockReasonDestroy(hwnd);   // also when the shutdown was called off (wparam 0)
        return 0;
    }
    if (msg == WM_DESTROY) {
        UnregisterHotKey(hwnd, HOTKEY_PANIC);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

// The tray tooltip says what Optimizer is doing. It's refreshed by the loops that wake up
// anyway (the game wait, the session's monitor), and only talks to Explorer when the text
// changes: a game starts or ends, or pause. (Before 3.4 it had a thread of its own that
// woke every 2 seconds, forever.)
static HICON g_tray_icon = nullptr;

void tray_tip_refresh()
{
    if (!g_tray_hwnd) return;
    std::string game;
    {
        std::lock_guard<std::mutex> lk(g_game_name_mutex);
        game = g_current_game_name;
    }
    const int state = !game.empty() ? 2 : g_paused.load() ? 1 : 0;
    static std::mutex m;
    static std::string shown_game;
    static int shown_state = -1;
    std::lock_guard<std::mutex> lk(m);
    if (state == shown_state && game == shown_game) return;
    shown_state = state;
    shown_game = game;
    const std::wstring tip = L"Optimizer\n" + (state == 2 ? L"Optimizing " + to_wide(game)
                                               : state == 1 ? std::wstring(L"Paused") : std::wstring(L"Waiting for a game"));
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.hIcon = g_tray_icon;
    wcsncpy_s(g_nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

void tray_loop()
{
    HINSTANCE hinst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = tray_wnd_proc;
    wc.hInstance = hinst;
    wc.lpszClassName = L"OptimizerTrayClass";
    RegisterClassExW(&wc);

    // Never shown, but a normal top-level window: Windows doesn't tell message-only ones (HWND_MESSAGE)
    // that it's shutting down, so until 3.4 the WM_ENDSESSION code above only ever ran in `dev shutdown`
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"OptimizerTrayClass", L"OptimizerHidden",
        WS_POPUP, 0, 0, 0, 0, nullptr,
        nullptr, hinst, nullptr);
    g_tray_hwnd = hwnd;

    // Panic hotkey (Ctrl+Alt+R) -- registered on the tray thread that owns the window.
    if (get_runtime_config().value("panic_hotkey", true))
        RegisterHotKey(hwnd, HOTKEY_PANIC, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'R');

    HICON icon = static_cast<HICON>(LoadImageW(
        GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APPICON),
        IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!icon) icon = LoadIcon(nullptr, IDI_APPLICATION);
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 0;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = TRAY_ICON_MSG;
    g_nid.hIcon = icon;
    wcsncpy_s(g_nid.szTip, L"Optimizer", _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &g_nid);
    if (!is_clean()) log_msg("[TRAY] Running in system tray");

    g_tray_icon = icon;
    tray_tip_refresh();

    // The window lives on this thread and shares its message loop with the tray.
    const bool open_now = get_runtime_config().value("ui", json::object()).value("open_on_launch", true);
    if (!ui_create(hinst, open_now))
        log_msg("[UI] Could not create the window (DirectX 11 unavailable). Running from the tray only.");

    // Visible: pump messages, then draw a frame (ui_wait paces it, full rate only
    // while something moves). Hidden or minimized: block in GetMessage, so the
    // window costs nothing while you game.
    // Runs until safe_exit posts WM_CLOSE (after restoring), not when g_running drops:
    // the window stays up showing "restoring" while a quit winds the session down.
    MSG msg{};
    bool quit = false;
    while (!quit) {
        if (ui_visible()) {
            ui_wait();
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) { quit = true; break; }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!quit) ui_frame();
        }
        else {
            if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    ui_destroy();
}

// ============================================================
// WORKER / LAUNCHER
// ============================================================

static bool is_worker_mode(int argc, wchar_t* argv[])
{
    for (int i = 1; i < argc; ++i)
        if (_wcsicmp(argv[i], L"--worker") == 0) return true;
    return false;
}

// One Optimizer at a time. A second one would take the first one's session for a crashed run's and
// undo it, and both would save their own copy of the originals over the other's. So the second one
// shows the first one's window and leaves. (Checked by the worker, not the launcher: after an update
// the old version's launcher starts the new worker.)
static bool another_copy_runs()
{
    // 3.3 and older don't hold the mutex, but their tray window (message-only until 3.4) gives them away
    if (FindWindowExW(HWND_MESSAGE, nullptr, L"OptimizerTrayClass", nullptr)) {
        MessageBoxW(nullptr, L"An older version of Optimizer is still running.\n\nQuit it first (right-click its icon next to "
            L"the clock, then Quit), then start this one again.", L"Optimizer", MB_ICONINFORMATION | MB_OK | MB_SETFOREGROUND);
        return true;
    }
    const HANDLE mine = CreateMutexW(nullptr, FALSE, L"Local\\OptimizerRunning");   // never closed: it's gone when this process ends
    if (!mine || GetLastError() != ERROR_ALREADY_EXISTS) return false;
    for (int i = 0; i < 50; ++i, Sleep(100)) {   // it may still be starting
        HWND w = FindWindowW(L"OptimizerTrayClass", nullptr);
        if (!w) continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        AllowSetForegroundWindow(pid);   // the user just started this one, so it may hand the focus over
        PostMessageW(w, WM_SHOW_UI, 0, 0);
        break;
    }
    return true;
}

// ============================================================
// ENTRY POINT
// ============================================================

#pragma warning(suppress: 4211)  // VCR003: wmain cannot be static (linker entry point)
int wmain(int argc, wchar_t* argv[])
{
#ifdef OPTIMIZER_DEV
    // `dev fakegame` starts this exe as a stand-in game: a window to close, nothing else
    for (int i = 1; i < argc; ++i)
        if (_wcsicmp(argv[i], L"--dev-standin") == 0) {
            MessageBoxW(nullptr, L"This is the Dev build's stand-in game. Optimizer is running a real session on it "
                L"(it doesn't close any apps, and it isn't added to History).\n\nClick OK to close it: the session "
                L"ends and everything is put back. Then look for the [VERIFY] line on the Output page.",
                L"Optimizer: fake game", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
            return 0;
        }
#endif
    // The launcher only starts and watches the worker: none of the setup below is for it
    if (!is_worker_mode(argc, argv)) {
        run_launcher();
        return 0;
    }
    if (another_copy_runs()) return 0;
    init_paths();
    init_ntdll();
    g_console_hwnd = GetConsoleWindow();
    g_con_handle = GetStdHandle(STD_OUTPUT_HANDLE);
    DEFAULT_CONFIG = make_default_config();
    DEFAULT_PRESETS = make_default_presets();

    // ensure_files creates AppData dir so config.json can be read/written
    {
        try {
            ensure_files();
            prompt_view_mode();
            // Mute startup noise in clean mode until dashboard
            if (is_clean()) g_console_muted.store(true);
            run_worker();
        }
        catch (const std::exception& ex) {
            std::string m = std::string("Optimizer hit an error and has to close:\n\n") + ex.what();
            MessageBoxA(nullptr, m.c_str(), "Optimizer", MB_ICONERROR | MB_OK);
        }
        catch (...) {
            MessageBoxA(nullptr, "Optimizer hit an unknown error at startup and has to close.",
                "Optimizer", MB_ICONERROR | MB_OK);
        }
    }
    return 0;
}
