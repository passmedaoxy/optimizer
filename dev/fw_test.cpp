// fw_test.cpp: Checks the framework's store and registry changes, no administrator needed.
// Everything happens under HKCU\Software\OptimizerFrameworkTest (deleted at the end) and a
// store file in %TEMP%. Build and run: dev\build_fw_test.cmd
#include "../framework/fw.h"
#include <cstdio>
#include <fstream>
#include <string>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, what) do { if (cond) ++g_pass; else { ++g_fail; std::printf("  FAIL: %s  (line %d)\n", what, __LINE__); } } while (0)

static const wchar_t* KEY = L"Software\\OptimizerFrameworkTest";
static const wchar_t* KEY2 = L"Software\\OptimizerFrameworkTest\\Device";

static void set_dword(const wchar_t* key, const wchar_t* name, DWORD v) { RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &v, sizeof(v)); }
static void set_sz(const wchar_t* key, const wchar_t* name, const wchar_t* s)
{
    RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_SZ, s, (DWORD)((wcslen(s) + 1) * sizeof(wchar_t)));
}
static fw::Value now(const wchar_t* key, const wchar_t* name)
{
    fw::Value v;
    fw::read(fw::Change::reg_delete(HKEY_CURRENT_USER, key, name), v);
    return v;
}
static fw::Change dw(const wchar_t* name, DWORD v) { return fw::Change::reg_dword(HKEY_CURRENT_USER, KEY, name, v); }
static fw::Change del(const wchar_t* name) { return fw::Change::reg_delete(HKEY_CURRENT_USER, KEY, name); }

int main()
{
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::filesystem::path file = std::filesystem::path(tmp) / L"fw_test_originals.json";
    std::error_code ec;
    std::filesystem::remove(file, ec);
    RegDeleteTreeW(HKEY_CURRENT_USER, KEY);

    // Starting point: A = 5, B = "hello" (a string, to check types survive), C missing
    set_dword(KEY, L"A", 5);
    set_sz(KEY, L"B", L"hello");
    const fw::Value A0 = now(KEY, L"A"), B0 = now(KEY, L"B"), C0 = now(KEY, L"C");
    CHECK(A0 == fw::Value::dword(5) && B0.exists && B0.type == REG_SZ && !C0.exists, "setup");

    std::printf("1. take, then a 'crash' (store dropped), then a fresh store releases\n");
    {
        fw::Store s(file);
        const fw::Result r = s.take("t1", fw::Session, { dw(L"A", 0), del(L"B"), dw(L"C", 1) });
        CHECK(r.done == 3 && r.failed == 0, "three changes made");
        CHECK(s.entries().size() == 3, "three originals kept");
    }
    CHECK(now(KEY, L"A") == fw::Value::dword(0), "A changed to 0");
    CHECK(!now(KEY, L"B").exists, "B deleted");
    CHECK(now(KEY, L"C") == fw::Value::dword(1), "C created as 1");
    {
        fw::Store s(file);   // as after a crash: only the file is left
        CHECK(s.entries().size() == 3, "originals read back from the file");
        const fw::Result r = s.release(fw::Session);
        CHECK(r.done == 3 && r.failed == 0, "three put back");
        CHECK(s.empty(), "store empty after");
    }
    CHECK(now(KEY, L"A") == A0, "A back to 5");
    CHECK(now(KEY, L"B") == B0, "B back, same type and bytes");
    CHECK(!now(KEY, L"C").exists, "C deleted again (it didn't exist before)");

    std::printf("2. owners: a Kept owner keeps a setting changed after the session lets go\n");
    {
        fw::Store s(file);
        s.take("session_tweak", fw::Session, { dw(L"A", 0) });
        s.take("always_on", fw::Kept, { dw(L"A", 0) });
        CHECK(s.entries().size() == 1 && s.entries()[0].owners.size() == 2, "one setting, two owners");
        s.release(fw::Session);
        CHECK(now(KEY, L"A") == fw::Value::dword(0), "still 0 while Kept owns it");
        s.release(fw::Kept);
        CHECK(now(KEY, L"A") == A0, "back to 5 when the last owner lets go");
        CHECK(s.empty(), "store empty after");
    }

    std::printf("3. the first original wins\n");
    {
        fw::Store s(file);
        s.take("x", fw::Session, { dw(L"A", 7) });
        s.take("y", fw::Session, { dw(L"A", 9) });
        CHECK(now(KEY, L"A") == fw::Value::dword(9), "the latest change is applied");
        s.release(fw::Session);
        CHECK(now(KEY, L"A") == A0, "back to the real original 5, not 7");
    }

    std::printf("4. release one owner by name\n");
    {
        fw::Store s(file);
        s.take("gamebar", fw::Kept, { dw(L"A", 0) });
        s.take("mouse", fw::Kept, { dw(L"C", 1) });
        s.release(fw::AnyLifetime, "gamebar");
        CHECK(now(KEY, L"A") == A0, "A back (its owner let go)");
        CHECK(now(KEY, L"C") == fw::Value::dword(1), "C untouched (still owned)");
        s.release(fw::Kept);
        CHECK(!now(KEY, L"C").exists && s.empty(), "C back too");
    }

    std::printf("5. a setting whose key is gone (a removed device) counts as put back, and isn't created again\n");
    {
        set_dword(KEY2, L"Power", 1);
        fw::Store s(file);
        s.take("usb", fw::Session, { fw::Change::reg_dword(HKEY_CURRENT_USER, KEY2, L"Power", 0) });
        RegDeleteTreeW(HKEY_CURRENT_USER, KEY2);
        const fw::Result r = s.release(fw::Session);
        CHECK(r.done == 1 && r.failed == 0 && s.empty(), "done, store empty");
        HKEY k;
        const bool recreated = RegOpenKeyExW(HKEY_CURRENT_USER, KEY2, 0, KEY_READ, &k) == ERROR_SUCCESS;
        if (recreated) RegCloseKey(k);
        CHECK(!recreated, "key not created again");
    }

    std::printf("6. newest first: the order settings were taken in is kept across a reload\n");
    {
        fw::Store s(file);
        s.take("first", fw::Session, { dw(L"A", 1) });
        s.take("second", fw::Session, { dw(L"C", 2) });
        fw::Store again(file);
        const auto e = again.entries();
        CHECK(e.size() == 2 && e[0].seq < e[1].seq, "sequence numbers kept");
        again.release(fw::Session);
        CHECK(now(KEY, L"A") == A0 && !now(KEY, L"C").exists, "both back");
    }

    std::printf("7. is_applied reads Windows, not the store\n");
    {
        const fw::Change c = dw(L"A", 0);
        CHECK(!fw::is_applied(c), "not applied at the start");
        fw::Store s(file);
        s.take("t", fw::Session, { c });
        CHECK(fw::is_applied(c), "applied after take");
        set_dword(KEY, L"A", 3);   // something else changes it behind our back
        CHECK(!fw::is_applied(c), "seen as not applied once changed elsewhere");
        s.release(fw::Session);
        CHECK(now(KEY, L"A") == A0, "the original still goes back");
    }

    std::printf("8. a broken store file is kept aside, never overwritten\n");
    {
        { std::ofstream f(file, std::ios::binary | std::ios::trunc); f << "{ not json"; }
        fw::Store s(file);
        std::filesystem::path bad = file;
        bad += L".bad";
        CHECK(s.empty() && std::filesystem::exists(bad), "empty store, file moved to .bad");
        std::filesystem::remove(bad, ec);
    }

    std::printf("9. letting go is saved even when nothing goes back yet (a fresh store each step, like restarts)\n");
    {
        { fw::Store s(file); s.take("session_tweak", fw::Session, { dw(L"A", 0) }); s.take("always_on", fw::Kept, { dw(L"A", 0) }); }
        { fw::Store s(file); s.release(fw::Session); }
        CHECK(now(KEY, L"A") == fw::Value::dword(0), "still 0 while Kept owns it");
        {
            fw::Store s(file);
            const auto e = s.entries();
            CHECK(e.size() == 1 && e[0].owners.size() == 1 && e[0].owners[0].who == "always_on", "only the Kept owner is left on disk");
            s.release(fw::Kept);
        }
        CHECK(now(KEY, L"A") == A0, "back to 5 after a restart");
        CHECK(fw::Store(file).empty(), "store empty on disk");
    }

    std::printf("10. process priority: put back across a restart, and a process that ended counts as done\n");
    {
        auto spawn = [](PROCESS_INFORMATION& pi) {   // a quiet child that waits ~30 s
            wchar_t cmd[] = L"cmd.exe /c ping -n 30 127.0.0.1 >nul";
            STARTUPINFOW si{ sizeof(si) };
            return CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0;
        };
        PROCESS_INFORMATION pi{};
        CHECK(spawn(pi), "child started");
        const fw::Change c = fw::Change::priority(pi.dwProcessId, L"cmd.exe", BELOW_NORMAL_PRIORITY_CLASS);
        { fw::Store s(file); s.take("explorer_priority_tweak", fw::Session, { c }); }
        CHECK(GetPriorityClass(pi.hProcess) == BELOW_NORMAL_PRIORITY_CLASS, "lowered");
        { fw::Store s(file); s.release(fw::Session); }   // a fresh store: the PID and start time came from the file
        CHECK(GetPriorityClass(pi.hProcess) == NORMAL_PRIORITY_CLASS, "back to normal after a restart");
        { fw::Store s(file); s.take("t", fw::Session, { c }); }
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 5000);
        {
            fw::Store s(file);
            const fw::Result r = s.release(fw::Session);
            CHECK(r.done == 1 && r.failed == 0 && s.empty(), "an ended process counts as put back");
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    std::printf("11. a registry key: created with its values, and gone again afterwards (values first, then the key)\n");
    {
        const std::wstring POL = std::wstring(KEY) + L"\\Policy";
        {
            fw::Store s(file);
            const fw::Result r = s.take("dscp", fw::Session, {
                fw::Change::reg_key(HKEY_CURRENT_USER, POL, true),
                fw::Change::reg_text(HKEY_CURRENT_USER, POL, L"ApplicationName", L"game.exe"),
                fw::Change::reg_dword(HKEY_CURRENT_USER, POL, L"DSCPValue", 46) });
            CHECK(r.done == 3 && r.failed == 0, "key and two values made");
        }
        CHECK(now(POL.c_str(), L"DSCPValue") == fw::Value::dword(46), "value there");
        CHECK(now(POL.c_str(), L"ApplicationName") == fw::Value::text(L"game.exe"), "text value there, read back the same");
        { fw::Store s(file); s.release(fw::Session); CHECK(s.empty(), "store empty"); }
        HKEY k;
        const bool left = RegOpenKeyExW(HKEY_CURRENT_USER, POL.c_str(), 0, KEY_READ, &k) == ERROR_SUCCESS;
        if (left) RegCloseKey(k);
        CHECK(!left, "the key it created is gone");
        // a key that was already there stays (only its values go back)
        set_dword(POL.c_str(), L"Mine", 7);
        { fw::Store s(file); s.take("dscp", fw::Session, { fw::Change::reg_key(HKEY_CURRENT_USER, POL, true), fw::Change::reg_dword(HKEY_CURRENT_USER, POL, L"DSCPValue", 46) }); }
        { fw::Store s(file); s.release(fw::Session); }
        CHECK(now(POL.c_str(), L"Mine") == fw::Value::dword(7) && !now(POL.c_str(), L"DSCPValue").exists, "an existing key keeps its own values");
        RegDeleteTreeW(HKEY_CURRENT_USER, POL.c_str());
        RegDeleteKeyW(HKEY_CURRENT_USER, POL.c_str());
    }

    std::printf("12. an app's own kind of change, and one nobody registered is kept, not dropped\n");
    {
        static DWORD fake_setting = 3;
        fw::register_kind("fake", {
            [](const fw::Change&, fw::Value& out) { out = fw::Value::dword(fake_setting); return true; },
            [](const fw::Change&, const fw::Value& v) { if (v.data.size() != 4) return false; memcpy(&fake_setting, v.data.data(), 4); return true; } });
        { fw::Store s(file); s.take("t", fw::Session, { fw::Change::custom("fake", L"thing", L"", fw::Value::dword(9)) }); }
        CHECK(fake_setting == 9, "changed through the app's code");
        { fw::Store s(file); s.release(fw::Session); CHECK(s.empty(), "store empty"); }
        CHECK(fake_setting == 3, "put back through the app's code");
        { fw::Store s(file); s.take("t", fw::Session, { fw::Change::custom("unknown_kind", L"x", L"", fw::Value::dword(1)) }); }
        CHECK(fw::Store(file).empty(), "an unregistered kind can't be read, so nothing is taken");
        // one already in the store whose kind isn't registered (yet) stays for later
        { fw::Store s(file); s.adopt("t", fw::Session, { { fw::Change::custom("later_kind", L"x", L"", fw::Value::none()), fw::Value::dword(1) } }); }
        { fw::Store s(file); const fw::Result r = s.release(fw::Session); CHECK(r.failed == 1 && !s.empty(), "kept, owner-less, for later"); }
        fw::register_kind("later_kind", {
            [](const fw::Change&, fw::Value& out) { out = fw::Value::dword(1); return true; },
            [](const fw::Change&, const fw::Value&) { return true; } });
        { fw::Store s(file); const fw::Result r = s.release(fw::Session); CHECK(r.done == 1 && s.empty(), "put back once its kind is registered"); }
        // a driver setting that can't be read is kept, until the app says its driver is gone
        static bool uninstalled = false;
        fw::register_kind("driver", {
            [](const fw::Change&, fw::Value&) { return false; },
            [](const fw::Change&, const fw::Value&) { return false; },
            [](const fw::Change&) { return uninstalled; } });
        { fw::Store s(file); s.adopt("t", fw::Session, { { fw::Change::custom("driver", L"x", L"", fw::Value::none()), fw::Value::dword(1) } }); }
        { fw::Store s(file); s.release(fw::Session); CHECK(!s.empty(), "unreadable: kept for later"); }
        uninstalled = true;
        { fw::Store s(file); s.release(fw::Session); CHECK(s.empty(), "its driver is gone: counts as put back"); }
    }

    std::printf("13. adopt: originals saved elsewhere move in without changing anything\n");
    {
        set_dword(KEY, L"A", 0);   // as if an older version had already changed it
        {
            fw::Store s(file);
            const fw::Result r = s.adopt("always:x", fw::Kept, { { dw(L"A", 0), A0 } });
            CHECK(r.done == 1, "adopted");
            CHECK(now(KEY, L"A") == fw::Value::dword(0), "nothing changed");
            CHECK(s.owns("always:x") && !s.owns("always:y"), "owns()");
            CHECK(s.owners("always:") == std::vector<std::string>{ "always:x" }, "owners(prefix)");
            fw::Value o;
            CHECK(s.original(dw(L"A", 0).id(), o) && o == A0, "original()");
        }
        { fw::Store s(file); s.release(fw::Kept, "always:x"); CHECK(s.empty(), "store empty"); }
        CHECK(now(KEY, L"A") == A0, "the adopted original went back");
    }

    std::printf("14. affinity, memory priority and CPU sets of a process\n");
    {
        PROCESS_INFORMATION pi{};
        wchar_t cmd[] = L"cmd.exe /c ping -n 30 127.0.0.1 >nul";
        STARTUPINFOW si{ sizeof(si) };
        CHECK(CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0, "child started");
        DWORD_PTR pm0 = 0, sm = 0;
        GetProcessAffinityMask(pi.hProcess, &pm0, &sm);
        MEMORY_PRIORITY_INFORMATION mp0{};
        GetProcessInformation(pi.hProcess, ProcessMemoryPriority, &mp0, sizeof(mp0));
        const DWORD_PTR one = 1;   // the first logical processor only
        {
            fw::Store s(file);
            const fw::Result r = s.take("t", fw::Session, {
                fw::Change::affinity(pi.dwProcessId, L"cmd.exe", one),
                fw::Change::mem_priority(pi.dwProcessId, L"cmd.exe", MEMORY_PRIORITY_LOW),
                fw::Change::cpu_sets(pi.dwProcessId, L"cmd.exe", {}) });
            CHECK(r.done == 3 && r.failed == 0, "three changes made");
        }
        DWORD_PTR pm = 0;
        GetProcessAffinityMask(pi.hProcess, &pm, &sm);
        MEMORY_PRIORITY_INFORMATION mp{};
        GetProcessInformation(pi.hProcess, ProcessMemoryPriority, &mp, sizeof(mp));
        CHECK(pm == one && mp.MemoryPriority == MEMORY_PRIORITY_LOW, "applied");
        { fw::Store s(file); s.release(fw::Session); CHECK(s.empty(), "store empty"); }
        GetProcessAffinityMask(pi.hProcess, &pm, &sm);
        GetProcessInformation(pi.hProcess, ProcessMemoryPriority, &mp, sizeof(mp));
        CHECK(pm == pm0 && mp.MemoryPriority == mp0.MemoryPriority, "both back");
        TerminateProcess(pi.hProcess, 0);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    std::printf("15. a setting already as wanted: noted and owned like any other, but never written\n");
    {
        static DWORD held = 4;
        static int writes = 0;
        fw::register_kind("counted", {
            [](const fw::Change&, fw::Value& out) { out = fw::Value::dword(held); return true; },
            [](const fw::Change&, const fw::Value& v) { if (v.data.size() != 4) return false; ++writes; memcpy(&held, v.data.data(), 4); return true; } });
        {
            fw::Store s(file);
            const fw::Result r = s.take("t", fw::Session, { fw::Change::custom("counted", L"x", L"", fw::Value::dword(4)) });
            CHECK(r.done == 1 && r.already == 1 && r.failed == 0, "counted as done, and as already set");
            CHECK(s.owns("t") && s.entries().size() == 1, "noted and owned all the same");
            CHECK(writes == 0, "nothing written when taken");
        }
        // a second owner who wants it changed finds the original that was there
        { fw::Store s(file); const fw::Result r = s.take("u", fw::Kept, { fw::Change::custom("counted", L"x", L"", fw::Value::dword(7)) });
          CHECK(r.done == 1 && r.already == 0 && held == 7, "a later owner changes it"); }
        { fw::Store s(file); s.release(fw::Session | fw::Kept); CHECK(s.empty(), "store empty"); }
        CHECK(held == 4, "back to the original");
        writes = 0;
        { fw::Store s(file); s.take("t", fw::Session, { fw::Change::custom("counted", L"x", L"", fw::Value::dword(4)) }); s.release(fw::Session); }
        CHECK(writes == 0, "nothing written when let go either (it already held the original)");
    }

    std::printf("16. several owners in one take (how a session starts)\n");
    {
        set_dword(KEY, L"A", 5);
        set_dword(KEY, L"D", 8);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, KEY, L"C");
        // a kind that refuses the write, and a setting two of them want
        static DWORD stubborn = 1;
        fw::register_kind("stubborn", {
            [](const fw::Change&, fw::Value& out) { out = fw::Value::dword(stubborn); return true; },
            [](const fw::Change&, const fw::Value&) { return false; } });
        {
            fw::Store s(file);
            const auto r = s.take(fw::Session, {
                { "one", { dw(L"A", 0), dw(L"C", 1) } },
                { "two", { dw(L"A", 2), fw::Change::custom("stubborn", L"x", L"", fw::Value::dword(9)) } },
                { "three", { dw(L"D", 8) } },
                { "four", {} } });
            CHECK(r.size() == 4, "one result each");
            CHECK(r[0].done == 2 && r[0].failed == 0, "the first made both its changes");
            CHECK(r[1].done == 1 && r[1].failed == 1 && r[1].problems.size() == 1, "the second made one; the other failed, with a reason");
            CHECK(r[2].done == 1 && r[2].already == 1, "the third's was already set");
            CHECK(r[3].done == 0 && r[3].failed == 0, "nothing asked, nothing done");
            CHECK(now(KEY, L"A") == fw::Value::dword(2), "they're made in order: the later one wins");
            CHECK(s.entries().size() == 3 && !s.owners("two").empty(), "the one that failed left nothing behind");
            // one lets go: what the other still holds stays
            s.release(fw::Session, "one");
            CHECK(now(KEY, L"A") == fw::Value::dword(2) && !now(KEY, L"C").exists, "shared setting stays, the rest goes back");
        }
        { fw::Store s(file); s.release(fw::Session); CHECK(s.empty(), "store empty"); }   // after a "crash"
        CHECK(now(KEY, L"A") == fw::Value::dword(5) && now(KEY, L"D") == fw::Value::dword(8), "all as it was");
        // a store that can't be saved changes nothing, whoever asked
        {
            fw::Store s(std::filesystem::path(tmp) / L"fw_test_no_such_folder" / L"x?" / L"o.json");
            const auto r = s.take(fw::Session, { { "one", { dw(L"A", 0) } }, { "two", { dw(L"D", 0), dw(L"C", 1) } } });
            CHECK(r[0].done == 0 && r[0].failed == 1 && r[1].done == 0 && r[1].failed == 2, "every change counted as failed");
            CHECK(r[0].problems.size() == 1 && r[1].problems.size() == 1, "with the reason once each");
            CHECK(s.empty() && now(KEY, L"A") == fw::Value::dword(5) && now(KEY, L"D") == fw::Value::dword(8), "nothing was changed");
        }
    }

    RegDeleteTreeW(HKEY_CURRENT_USER, KEY);
    std::filesystem::remove(file, ec);
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
