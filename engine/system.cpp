// system.cpp: The services a session pauses, and Defender's folder exclusions.
#include "pch.h"
#include "engine.h"

// ============================================================
// DEFENDER EXCLUSIONS
// ============================================================

// A folder in Defender's exclusions as a kind of change ("defender", key = the folder): 1 listed,
// 0 not. Through the WMI class Add-MpPreference wraps (no PowerShell). A folder the user had
// excluded already reads as 1, so putting it back leaves their own exclusion alone.
void register_defender_kind()
{
    fw::register_kind("defender", {
        [](const fw::Change& c, fw::Value& out) {
            bool active = false;
            std::vector<std::wstring> list;
            if (!defender_status(active, list)) return false;
            bool listed = false;
            for (const auto& p : list) listed |= _wcsicmp(p.c_str(), c.key.c_str()) == 0;
            out = fw::Value::dword(listed ? 1 : 0);
            return true;
        },
        [](const fw::Change& c, const fw::Value& v) {
            if (!v.exists || v.data.size() != sizeof(DWORD)) return false;
            DWORD on = 0;
            memcpy(&on, v.data.data(), sizeof(on));
            return wmi_call(DEFENDER_NS, L"MSFT_MpPreference", on ? L"Add" : L"Remove",
                            { WmiArg(L"ExclusionPath", std::vector<std::wstring>{ c.key }) });
        } });
}

// ============================================================
// SERVICES
// ============================================================

// Stopped while a game runs, when they were running (the service_suspend tweak)
const std::vector<std::wstring> SUSPENDABLE_SERVICES = {
    L"SysMain",          // Superfetch - disk prefetching
    L"WSearch",          // Windows Search indexer
    L"DiagTrack",        // Connected User Experiences / telemetry
    L"wuauserv",         // Windows Update
    L"DoSvc",            // Delivery Optimization: does the actual update/Store downloading
    L"BITS",             // Background Intelligent Transfer: other background downloads
    L"MapsBroker",       // Downloaded Maps Manager
    L"RetailDemo",       // Retail demo service
};
// The print spooler was on this list until 3.4: idle, it costs no frame time, and stopping it
// left anyone printing with a game open stuck until the game closed.

bool is_service_running(const std::wstring& name)
{
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_QUERY_STATUS);
    if (!svc) { CloseServiceHandle(scm); return false; }

    SERVICE_STATUS ss{};
    bool running = false;
    if (QueryServiceStatus(svc, &ss))
        running = (ss.dwCurrentState == SERVICE_RUNNING);

    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return running;
}
