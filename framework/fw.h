// fw.h: The framework's public interface: reversible changes to Windows, and the store that
// remembers what each change replaced, so every one of them can be put back exactly.
//
// Nothing in framework/ knows about Optimizer: no presets, no games, no UI, no logging. The
// app decides what to change and when; the framework makes each change safely and undoes it.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace fw {

// ============================================================
// VALUE  (what a setting holds: typed bytes, or nothing at all)
// ============================================================
// Registry values keep their exact type and bytes; every other kind stores its value the same
// way (a DWORD, a GUID, a list of IDs...). `exists = false` means "no value", which matters:
// putting back a value that wasn't there means deleting it, never writing a guessed default.
struct Value {
    bool exists = false;
    DWORD type = REG_NONE;
    std::vector<BYTE> data;

    static Value dword(DWORD v);
    static Value qword(uint64_t v);
    static Value text(const std::wstring& s);                           // REG_SZ, with its terminating null
    static Value bytes(DWORD type, const void* p, size_t n);
    static Value none() { return {}; }
    bool operator==(const Value&) const = default;
};

// ============================================================
// CHANGE  (one reversible edit to Windows)
// ============================================================
// Every kind knows how to read what's there, write a value and read it back. Putting a change
// back is writing the original it replaced. A new kind of change is the only place new "put it
// back" code is ever written; an app can add its own with register_kind (Custom).
enum class Kind : uint8_t {
    Reg = 1,            // a registry value
    Power = 2,          // an AC value of a power plan
    DiskCache = 3,      // a drive's write cache
    Spi = 4,            // a Windows setting (SystemParametersInfo)
    Service = 5,        // a service running or stopped
    Priority = 6,       // a process's priority class
    PowerPlan = 7,      // which power plan is active
    Affinity = 8,       // a process's CPU affinity mask
    CpuSets = 9,        // a process's default CPU sets
    MemPriority = 10,   // a process's memory priority
    RegKey = 11,        // a registry key existing or not
    ServiceStart = 12,  // a service's start type
    Custom = 13,        // a kind the app registered (register_kind)
};

// The Windows settings (SystemParametersInfo) the Spi kind knows.
enum class Spi : UINT {
    MinAnimate = 1,            // window minimize / maximize animations (ANIMATIONINFO.iMinAnimate), a DWORD
    ClientAreaAnimation = 2,   // animations inside windows, a DWORD
    Mouse = 3,                 // mouse acceleration: the three ints of SPI_GETMOUSE
    StickyKeys = 4,            // STICKYKEYS.dwFlags, a DWORD
};

struct Change {
    Kind kind = Kind::Reg;
    // Reg / RegKey: a value (or a key) under HKLM or HKCU
    HKEY root = nullptr;
    std::wstring key, name;
    // DiskCache: `key` = the drive, "\\.\C:" (the value is a DWORD, 1 = on)
    // Service / ServiceStart: `key` = the service name (running: 1 / 0; start type: SERVICE_*_START)
    // Power: an AC value of a power plan. `plan` empty = the plan that's active when the
    // change is made (resolve() fills it in, so it's put back into the plan it came from).
    // PowerPlan: the value is the active plan's GUID.
    GUID plan{}, sub{}, setting{};
    // Spi: which setting, and whether it's saved to the user's profile (survives sign-out) or
    // only lasts until then
    Spi spi = Spi::MinAnimate;
    bool persist = false;
    // Priority / Affinity / CpuSets / MemPriority: a process, by `pid` plus its start time
    // (`started`, filled in by resolve()), so a new process that reuses the PID is never
    // touched; `name` is its exe, for reading the store. A process that's gone counts as put back.
    DWORD pid = 0;
    uint64_t started = 0;
    // Custom: the registered kind's name; `key` and `name` are its own to use
    std::string type;
    // What the change writes. For Reg, `exists = false` deletes the value.
    Value want;

    static Change reg_dword(HKEY root, std::wstring key, std::wstring name, DWORD value);
    static Change reg_text(HKEY root, std::wstring key, std::wstring name, const std::wstring& value);
    static Change reg_delete(HKEY root, std::wstring key, std::wstring name);
    static Change reg_key(HKEY root, std::wstring key, bool exists);
    static Change power_ac(const GUID& sub, const GUID& setting, DWORD value);
    static Change power_plan(const GUID& plan);
    static Change disk_write_cache(std::wstring drive, bool on);   // drive: "\\.\C:"
    static Change spi_setting(Spi which, DWORD value, bool persist);
    static Change spi_value(Spi which, Value value, bool persist);   // Mouse: Value::bytes(REG_BINARY, int[3])
    static Change service_running(std::wstring service, bool running);
    static Change service_start(std::wstring service, DWORD start_type);
    static Change priority(DWORD pid, std::wstring exe, DWORD priority_class);
    static Change affinity(DWORD pid, std::wstring exe, uint64_t mask);
    static Change cpu_sets(DWORD pid, std::wstring exe, const std::vector<ULONG>& ids);   // empty: no preference
    static Change mem_priority(DWORD pid, std::wstring exe, ULONG priority);
    static Change custom(std::string type, std::wstring key, std::wstring name, Value want);

    // Names the setting itself (not the value), e.g. "reg:HKCU\<key>|<name>", "power:<plan>|<sub>|<setting>",
    // "disk:\\.\C:|writecache", "spi:<n>", "svc:<name>|running", "prio:<exe>|<pid>|<started>".
    // Two changes to the same setting have the same id, whoever makes them.
    std::string id() const;
};

bool resolve(Change& c);                          // fills in what's decided when the change is made (the active plan, a process's start time)
bool read(const Change& c, Value& out);           // what the setting holds now
bool apply(const Change& c);                      // writes c.want, then reads it back
bool put_back(const Change& c, const Value& v);   // writes an original back (a removed device, plan or process counts as done)
bool is_applied(const Change& c);                 // does Windows hold c.want right now?

// An app's own kind of change (a driver setting, something only reachable through WMI...).
// Register it before any store that may hold it is read: a stored change of a kind nobody
// registered is never dropped, only kept for later.
struct CustomKind {
    bool (*read)(const Change& c, Value& out) = nullptr;
    bool (*write)(const Change& c, const Value& v) = nullptr;
    // Optional: is the setting gone for good (its driver was uninstalled)? Then it counts as put back.
    // Without it, one that can't be read is always kept for later.
    bool (*gone)(const Change& c) = nullptr;
};
void register_kind(const std::string& type, CustomKind k);

// ============================================================
// STORE  (one file of originals, each with who owns it and for how long)
// ============================================================
// How long a change lasts, set by whoever takes it:
//   Session  until the game session ends (and after a crash, at the next start)
//   App      until the app quits (and after a crash, at the next start)
//   Kept     until the user turns it off, or uninstalls
//   Fix      until the user presses Undo, or uninstalls
enum Lifetime : uint8_t { Session = 1, App = 2, Kept = 4, Fix = 8 };
constexpr unsigned AnyLifetime = Session | App | Kept | Fix;

struct Owner {
    std::string who;   // a tweak's key, or anything else that names the owner
    Lifetime life = Session;
};

struct Entry {
    std::string id;             // target.id(), kept so lookups don't rebuild it
    Change target;              // the setting (its `want` isn't kept: only the original matters)
    Value original;             // what it held before anyone changed it
    std::vector<Owner> owners;  // who still wants it changed; none left = it goes back
    uint64_t seq = 0;           // order taken: put back newest first
};

struct Result {
    int done = 0, failed = 0;
    int already = 0;                     // take(): of `done`, the ones that already held the wanted value
                                         // (noted and owned like the rest, but nothing was written)
    std::vector<std::string> problems;   // one line per failure: the setting's id and why
};

// Rules:
// - The first original wins. A setting already in the store keeps the original it was taken
//   with; a second owner only adds itself, so nobody ever records an earlier change as "original".
// - Owners, not order. A setting goes back only when its last owner lets go: a game session
//   ending can't undo a setting the user keeps on.
// - Newest first. Settings go back in the reverse of the order they were taken.
// - Originals reach the disk before anything changes, in one write per take(), and every write
//   replaces the file whole (a crash leaves the old file or the new one, never half of one).
// - Putting back is verified: a setting is only crossed off once reading it back gives the
//   original. One that fails stays, with no owners, and is tried again on the next release().
// - The file is trusted: what it says is written back as it is. An app that runs as administrator
//   has to keep it where only administrators can write, or any program could have it write settings.
class Store {
public:
    explicit Store(std::filesystem::path file);

    // Records the originals of these changes for `who`, saves, then applies them. A change
    // that can't be read or applied is skipped (and nothing is kept for it).
    Result take(const std::string& who, Lifetime life, std::vector<Change> changes);

    // The same for several owners at once, in order, with one write to disk for all of them. One
    // result per request. (A power plan switch goes in a take of its own, before any power values:
    // which plan they belong to is looked up before anything in the same take is changed.)
    struct Request { std::string who; std::vector<Change> changes; };
    std::vector<Result> take(Lifetime life, std::vector<Request> requests);

    // Lets go of every owner with a lifetime in `mask` (only `who`'s when given), then puts
    // back every setting no one owns any more, newest first.
    Result release(unsigned mask, const std::string& who = "");

    // Records originals that were saved somewhere else (moving from an older format), for
    // `who`, without changing anything. A setting already in the store keeps its original.
    Result adopt(const std::string& who, Lifetime life, const std::vector<std::pair<Change, Value>>& originals);

    bool owns(const std::string& who) const;                             // does `who` hold anything?
    std::vector<std::string> owners(const std::string& prefix) const;    // every owner whose name starts with it
    bool original(const std::string& id, Value& out) const;              // the original a setting was taken with
    std::vector<Entry> entries() const;                                   // a copy, for display
    bool empty() const;

private:
    void load();
    bool save() const;
    Result put_back_unowned();
    Entry* find(const std::string& id);

    std::filesystem::path m_file;
    mutable std::mutex m_mutex;
    std::vector<Entry> m_entries;
    uint64_t m_seq = 0;
};

}   // namespace fw
