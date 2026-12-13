// power.cpp: The power settings tweaks change, which performance plan to use, power source, loading the presets.
#include "pch.h"
#include "engine.h"

// ============================================================
// POWER SETTINGS  (the values the power tweaks change)
// ============================================================
const GUID PWR_SUB_PROCESSOR   = { 0x54533251, 0x82be, 0x4824, { 0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00 } };
const GUID PWR_CPMINCORES      = { 0x0cc5b647, 0xc1df, 0x4637, { 0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83 } };
const GUID PWR_PROCTHROTTLEMIN = { 0x893dee8e, 0x2bef, 0x41e0, { 0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c } };
const GUID PWR_IDLEDISABLE     = { 0x5d76a2ca, 0xe8c0, 0x402f, { 0xa1, 0x33, 0x21, 0x58, 0x49, 0x2d, 0x58, 0xad } };
const GUID PWR_PERFBOOSTMODE   = { 0xbe337238, 0x0d82, 0x4146, { 0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7 } };
const GUID PWR_PERFBOOSTPOL    = { 0x45bcc044, 0xd885, 0x43e2, { 0x86, 0x05, 0xee, 0x0e, 0xc6, 0xe9, 0x6b, 0x59 } };
const GUID PWR_PERFEPP         = { 0x36687f9e, 0xe3a5, 0x4dbf, { 0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63 } };
const GUID PWR_IDLEDEMOTE      = { 0x4b92d758, 0x5a24, 0x4851, { 0xa4, 0x70, 0x81, 0x5d, 0x78, 0xae, 0xe1, 0x19 } };
const GUID PWR_IDLEPROMOTE     = { 0x7b224883, 0xb3cc, 0x4d79, { 0x81, 0x9f, 0x83, 0x74, 0x15, 0x2c, 0xbe, 0x7c } };
const GUID PWR_SUB_PCIEXPRESS  = { 0x501a4d13, 0x42af, 0x4429, { 0x9f, 0xd1, 0xa8, 0x21, 0x8c, 0x26, 0x8e, 0x20 } };
const GUID PWR_ASPM            = { 0xee12f906, 0xd277, 0x404b, { 0xb6, 0xda, 0xe5, 0xfa, 0x1a, 0x57, 0x6d, 0xf5 } };
const GUID PWR_SCHEME_ULTIMATE = { 0xe9a42b02, 0xd5df, 0x448d, { 0xaa, 0x00, 0x03, 0xf1, 0x47, 0x49, 0xeb, 0x61 } };
const GUID PWR_SCHEME_HIGH     = { 0x8c5e7fda, 0xe8bf, 0x4a96, { 0x9a, 0x85, 0xa6, 0xe2, 0x3a, 0x8c, 0x63, 0x5c } };

// ============================================================
// PRESETS
// ============================================================

json load_presets()
{
    json data = load_json_file(PRESETS_FILE, DEFAULT_PRESETS);
    if (!data.is_object()) return DEFAULT_PRESETS;
    json out = json::object();
    for (auto it = data.begin(); it != data.end(); ++it) {
        const json& preset = it.value();
        if (!preset.is_object()) continue;
        if (!preset.contains("features") || !preset["features"].is_object()) continue;
        json entry;
        entry["description"] = preset.value("description", "");
        const std::string pk = to_lower(trim(it.key()));
        if (pk == "recommended") entry["features"] = recommended_features();   // made for this PC, every time
        else if (pk == "safe" || pk == "balanced" || pk == "aggressive") {
            // Built-ins are read-only in the app, so they always come from this version's
            // defaults: what presets.json holds for them is only an older version's copy
            // (before 3.2 the file's values won, so changes to a built-in never reached
            // existing users). To change one, duplicate it into your own preset.
            entry["features"] = DEFAULT_PRESETS[pk]["features"];
        }
        else entry["features"] = preset["features"];
        entry["locked"] = preset.value("locked", json::array());
        if (preset.contains("name") && preset["name"].is_string()) entry["name"] = preset["name"];
        out[to_lower(trim(it.key()))] = entry;
    }
    for (auto it = DEFAULT_PRESETS.begin(); it != DEFAULT_PRESETS.end(); ++it)
        if (!out.contains(it.key()))
            out[it.key()] = it.value();
    if (!out.contains("recommended"))
        out["recommended"] = json{ { "description", "Picked for this PC's hardware" }, { "features", recommended_features() },
                                   { "locked", json::array() } };
    return out;
}

// ============================================================
// POWER SOURCE
// ============================================================

std::string get_power_source()
{
    SYSTEM_POWER_STATUS s{};
    if (!GetSystemPowerStatus(&s)) return "unknown";
    if (s.ACLineStatus == 0) return "battery";
    if (s.ACLineStatus == 1) return "ac";
    return "unknown";
}

bool g_restart_pending = false;   // a boot setting changed this run (Overview's system checks)

// ============================================================
// POWER PLAN
// ============================================================
// Is this one of the PC's plans? Only Windows' own list says: reading a plan's name also works for
// a hidden template like Ultimate Performance where it isn't installed, and activating that one
// fails ("not supported").
bool power_plan_exists(const GUID& plan)
{
    for (ULONG i = 0;; ++i) {
        GUID g{};
        DWORD size = sizeof(g);
        if (PowerEnumerate(nullptr, nullptr, nullptr, ACCESS_SCHEME, i, reinterpret_cast<UCHAR*>(&g), &size) != ERROR_SUCCESS) return false;
        if (g == plan) return true;
    }
}

// The plan a session (and Always on) switches to: Ultimate Performance where it's installed, else
// High performance. Modern Standby laptops leave High performance out of Windows' list (only
// Balanced shows), yet switching to it works; so High also counts when
// Windows can read it. Ultimate must be listed: its hidden template reads too, but refuses to
// activate (error 50) where it isn't installed. GUID{} when neither is there.
GUID performance_plan_target()
{
    if (power_plan_exists(PWR_SCHEME_ULTIMATE)) return PWR_SCHEME_ULTIMATE;
    DWORD size = 0;
    if (power_plan_exists(PWR_SCHEME_HIGH) ||
        PowerReadFriendlyName(nullptr, &PWR_SCHEME_HIGH, nullptr, nullptr, nullptr, &size) == ERROR_SUCCESS)
        return PWR_SCHEME_HIGH;
    return GUID{};
}

