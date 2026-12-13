// store.cpp: The store of originals: what each change replaced, who owns it, and putting it back.
#include "fw.h"
#include <objbase.h>   // StringFromGUID2 / IIDFromString (WIN32_LEAN_AND_MEAN leaves them out)
#include "json.hpp"
#include <algorithm>
#include <fstream>

using json = nlohmann::json;

namespace fw {

// ============================================================
// ON DISK
// ============================================================
// {"seq": 13, "entries": [{"id": "...", "k": 1, "root": "HKCU", "key": "...", "name": "...",
//   "orig": {"t": 4, "d": "00000000"} | null, "owners": [{"who": "gamebar_disable", "life": 1}], "seq": 12}]}
// Each kind keeps only the fields it uses (power: plan / sub / set GUIDs; processes: name, pid,
// started; app kinds: type, key, name...). The id is only there to make the file readable: it's
// always rebuilt from the target.

static std::string utf8(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static std::wstring wide(const std::string& s)
{
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

static std::string guid_text(const GUID& g)
{
    wchar_t w[40]{};
    StringFromGUID2(g, w, 40);
    return utf8(w);
}

static bool guid_parse(const std::string& s, GUID& g)
{
    return SUCCEEDED(IIDFromString(wide(s).c_str(), &g));
}

static std::string hex(const std::vector<BYTE>& d)
{
    static const char digits[] = "0123456789abcdef";
    std::string s;
    s.reserve(d.size() * 2);
    for (BYTE b : d) { s += digits[b >> 4]; s += digits[b & 15]; }
    return s;
}

static std::vector<BYTE> unhex(const std::string& h)
{
    auto nib = [](char c) -> int { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::vector<BYTE> d;
    d.reserve(h.size() / 2);
    for (size_t i = 0; i + 1 < h.size(); i += 2) {
        const int a = nib(h[i]), b = nib(h[i + 1]);
        if (a < 0 || b < 0) break;
        d.push_back((BYTE)(a << 4 | b));
    }
    return d;
}

static json value_json(const Value& v)
{
    return v.exists ? json{ { "t", v.type }, { "d", hex(v.data) } } : json();
}

static Value value_from(const json& j)
{
    Value v;
    if (!j.is_object()) return v;
    v.exists = true;
    v.type = j.value("t", (DWORD)REG_NONE);
    v.data = unhex(j.value("d", std::string()));
    return v;
}

static bool is_process_kind(Kind k)
{
    return k == Kind::Priority || k == Kind::Affinity || k == Kind::CpuSets || k == Kind::MemPriority;
}

static json entry_json(const Entry& e)
{
    const Change& t = e.target;
    json j;
    j["id"] = e.id;
    j["k"] = (int)t.kind;
    switch (t.kind) {
    case Kind::Power:
        j["plan"] = guid_text(t.plan);
        j["sub"] = guid_text(t.sub);
        j["set"] = guid_text(t.setting);
        break;
    case Kind::Spi:
        j["spi"] = (UINT)t.spi;
        j["persist"] = t.persist;
        break;
    case Kind::Reg:
    case Kind::RegKey:
        j["root"] = t.root == HKEY_CURRENT_USER ? "HKCU" : "HKLM";
        j["key"] = utf8(t.key);
        if (t.kind == Kind::Reg) j["name"] = utf8(t.name);
        break;
    case Kind::Custom:
        j["type"] = t.type;
        j["key"] = utf8(t.key);
        j["name"] = utf8(t.name);
        break;
    case Kind::PowerPlan:
        break;
    default:
        if (is_process_kind(t.kind)) {
            j["name"] = utf8(t.name);
            j["pid"] = t.pid;
            j["started"] = t.started;
        }
        else j["key"] = utf8(t.key);   // DiskCache, Service, ServiceStart: the drive or service name
        break;
    }
    j["orig"] = value_json(e.original);
    json owners = json::array();
    for (const Owner& o : e.owners) owners.push_back({ { "who", o.who }, { "life", (int)o.life } });
    j["owners"] = owners;
    j["seq"] = e.seq;
    return j;
}

static bool entry_from(const json& j, Entry& e)
{
    if (!j.is_object()) return false;
    const int k = j.value("k", 0);
    if (k < (int)Kind::Reg || k > (int)Kind::Custom) return false;
    Change& t = e.target;
    t.kind = (Kind)k;
    switch (t.kind) {
    case Kind::Power:
        if (!guid_parse(j.value("plan", ""), t.plan) || !guid_parse(j.value("sub", ""), t.sub) ||
            !guid_parse(j.value("set", ""), t.setting)) return false;
        break;
    case Kind::Spi:
        t.spi = (Spi)j.value("spi", 0u);
        t.persist = j.value("persist", false);
        if ((UINT)t.spi == 0) return false;
        break;
    case Kind::Reg:
    case Kind::RegKey:
        t.root = j.value("root", "") == "HKCU" ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
        t.key = wide(j.value("key", ""));
        t.name = wide(j.value("name", ""));
        if (t.key.empty()) return false;
        break;
    case Kind::Custom:
        t.type = j.value("type", "");
        t.key = wide(j.value("key", ""));
        t.name = wide(j.value("name", ""));
        if (t.type.empty()) return false;
        break;
    case Kind::PowerPlan:
        break;
    default:
        if (is_process_kind(t.kind)) {
            t.name = wide(j.value("name", ""));
            t.pid = j.value("pid", (DWORD)0);
            t.started = j.value("started", (uint64_t)0);
            if (!t.pid || !t.started) return false;
        }
        else {
            t.key = wide(j.value("key", ""));
            if (t.key.empty()) return false;
        }
        break;
    }
    e.id = t.id();
    e.original = value_from(j.contains("orig") ? j["orig"] : json());
    if (j.contains("owners") && j["owners"].is_array())
        for (const json& o : j["owners"])
            if (o.is_object()) e.owners.push_back({ o.value("who", ""), (Lifetime)o.value("life", (int)Session) });
    e.seq = j.value("seq", (uint64_t)0);
    return true;
}

// ============================================================
// LOAD / SAVE
// ============================================================

Store::Store(std::filesystem::path file) : m_file(std::move(file))
{
    load();
}

void Store::load()
{
    std::ifstream f(m_file, std::ios::binary);
    if (!f) return;   // no file yet: nothing has been changed
    const json j = json::parse(f, nullptr, false);
    f.close();
    if (!j.is_object() || !j.contains("entries") || !j["entries"].is_array()) {
        // Unreadable (it shouldn't be: saves replace the file whole). Keep it aside rather than
        // overwrite the only record of what to put back.
        std::error_code ec;
        std::filesystem::path bad = m_file;
        bad += L".bad";
        std::filesystem::rename(m_file, bad, ec);
        return;
    }
    m_seq = j.value("seq", (uint64_t)0);
    for (const json& je : j["entries"]) {
        Entry e;
        if (entry_from(je, e)) {
            m_seq = std::max(m_seq, e.seq);
            m_entries.push_back(std::move(e));
        }
    }
}

bool Store::save() const
{
    json j;
    j["seq"] = m_seq;
    json list = json::array();
    for (const Entry& e : m_entries) list.push_back(entry_json(e));
    j["entries"] = list;
    std::error_code ec;
    std::filesystem::create_directories(m_file.parent_path(), ec);
    std::filesystem::path tmp = m_file;
    tmp += L".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << j.dump(2);
        f.flush();
        if (!f) { std::filesystem::remove(tmp, ec); return false; }
    }
    // Antivirus (Defender too) often opens a file that was just written, for a moment, and the
    // swap fails while it does: try again for up to half a second
    for (int i = 0; i < 20; ++i) {
        if (MoveFileExW(tmp.c_str(), m_file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        const DWORD err = GetLastError();
        if (err != ERROR_ACCESS_DENIED && err != ERROR_SHARING_VIOLATION && err != ERROR_LOCK_VIOLATION) break;
        Sleep(25);
    }
    std::filesystem::remove(tmp, ec);
    return false;
}

Entry* Store::find(const std::string& id)
{
    for (Entry& e : m_entries)
        if (e.id == id) return &e;
    return nullptr;
}

// ============================================================
// TAKE / RELEASE / ADOPT
// ============================================================

static bool has_owner(const Entry& e, const std::string& who, Lifetime life)
{
    for (const Owner& o : e.owners)
        if (o.who == who && o.life == life) return true;
    return false;
}

Result Store::take(const std::string& who, Lifetime life, std::vector<Change> changes)
{
    std::vector<Request> one;
    one.push_back({ who, std::move(changes) });
    return take(life, std::move(one)).front();
}

std::vector<Result> Store::take(Lifetime life, std::vector<Request> requests)
{
    std::lock_guard<std::mutex> lk(m_mutex);
    std::vector<Result> results(requests.size());
    // `same`: a new entry whose original already is the wanted value. It's noted and owned all the
    // same (whoever takes it next finds it, and an owner can still keep it), but it isn't written:
    // no registry change notification, no driver call, no second plan switch. Except a setting
    // kept past sign-out (Spi `persist`), where the saved profile may still differ from the session.
    struct Planned { size_t request, change; std::string id; bool same = false; };
    std::vector<Planned> plan;
    const std::vector<Entry> before = m_entries;
    const uint64_t seq_before = m_seq;

    // 1. Note every original (or add the owner to a setting already noted), in memory
    for (size_t q = 0; q < requests.size(); ++q) {
        const std::string& who = requests[q].who;
        Result& r = results[q];
        for (size_t i = 0; i < requests[q].changes.size(); ++i) {
            Change& c = requests[q].changes[i];
            if (!resolve(c)) { ++r.failed; r.problems.push_back(c.id() + ": not found (its plan or process)"); continue; }
            std::string id = c.id();
            if (Entry* e = find(id)) {
                if (!has_owner(*e, who, life)) e->owners.push_back({ who, life });
                if (c.kind == Kind::Spi && c.persist) e->target.persist = true;   // someone keeps it past sign-out: so does putting it back
                plan.push_back({ q, i, std::move(id) });
                continue;
            }
            Entry e;
            if (!read(c, e.original)) { ++r.failed; r.problems.push_back(id + ": couldn't be read, so it wasn't touched"); continue; }
            e.id = id;
            e.target = c;
            e.target.want = Value::none();
            e.owners.push_back({ who, life });
            e.seq = ++m_seq;
            const bool same = e.original == c.want && !(c.kind == Kind::Spi && c.persist);
            m_entries.push_back(std::move(e));
            plan.push_back({ q, i, std::move(id), same });
        }
    }
    if (plan.empty()) return results;

    // 2. ...on disk, before anything changes. If that fails, change nothing.
    if (!save()) {
        const std::string why = "the store's file couldn't be saved (error " + std::to_string(GetLastError()) + "), so nothing was changed";
        m_entries = before;
        m_seq = seq_before;
        for (const Planned& p : plan) {
            Result& r = results[p.request];
            ++r.failed;
            if (r.problems.empty() || r.problems.back() != why) r.problems.push_back(why);
        }
        return results;
    }

    // 3. Make the changes. One that doesn't stick leaves nothing behind for its owner.
    bool dropped = false;
    for (const Planned& p : plan) {
        Result& r = results[p.request];
        if (p.same) { ++r.done; ++r.already; continue; }
        if (apply(requests[p.request].changes[p.change])) { ++r.done; continue; }
        ++r.failed;
        const DWORD why = GetLastError();
        r.problems.push_back(p.id + (why == ERROR_ACCESS_DENIED ? std::string(": Windows refused the change (access denied)")
                                     : why ? ": the change failed (error " + std::to_string(why) + ")"
                                           : std::string(": the change didn't stick")) + ", put back");
        dropped = true;
        Entry* e = find(p.id);
        if (!e) continue;
        const std::string& who = requests[p.request].who;
        e->owners.erase(std::remove_if(e->owners.begin(), e->owners.end(),
                                       [&](const Owner& o) { return o.who == who && o.life == life; }), e->owners.end());
        if (!e->owners.empty()) continue;   // someone else holds it too
        // Nobody else does: a failed write may still have changed it partly, so put the original
        // back to be sure. If even that fails it stays, owner-less, and the next release tries again.
        if (put_back(e->target, e->original)) m_entries.erase(m_entries.begin() + (e - m_entries.data()));
    }
    if (dropped) save();
    return results;
}

Result Store::release(unsigned mask, const std::string& who)
{
    std::lock_guard<std::mutex> lk(m_mutex);
    bool changed = false;
    for (Entry& e : m_entries) {
        const size_t had = e.owners.size();
        e.owners.erase(std::remove_if(e.owners.begin(), e.owners.end(), [&](const Owner& o) {
            return (o.life & mask) && (who.empty() || o.who == who);
        }), e.owners.end());
        changed |= e.owners.size() != had;
    }
    const Result r = put_back_unowned();
    // Owners let go of settings others still hold: nothing went back, but that has to reach
    // the disk too, or after a restart they'd still count as owners and the setting would
    // never go back. (put_back_unowned saves when it put something back.)
    if (changed && r.done == 0 && r.failed == 0) save();
    return r;
}

Result Store::put_back_unowned()
{
    Result r;
    std::vector<Entry*> unowned;
    for (Entry& e : m_entries)
        if (e.owners.empty()) unowned.push_back(&e);
    if (unowned.empty()) return r;
    std::sort(unowned.begin(), unowned.end(), [](const Entry* a, const Entry* b) { return a->seq > b->seq; });
    std::vector<uint64_t> back;
    for (Entry* e : unowned) {
        if (put_back(e->target, e->original)) { ++r.done; back.push_back(e->seq); }
        else ++r.failed;   // stays, owner-less: tried again next time
    }
    m_entries.erase(std::remove_if(m_entries.begin(), m_entries.end(), [&](const Entry& e) {
        return std::find(back.begin(), back.end(), e.seq) != back.end();
    }), m_entries.end());
    save();
    return r;
}

Result Store::adopt(const std::string& who, Lifetime life, const std::vector<std::pair<Change, Value>>& originals)
{
    std::lock_guard<std::mutex> lk(m_mutex);
    Result r;
    for (const auto& [change, original] : originals) {
        Change c = change;
        if (!resolve(c)) { ++r.failed; continue; }
        const std::string id = c.id();
        if (Entry* e = find(id)) {
            if (!has_owner(*e, who, life)) e->owners.push_back({ who, life });
            if (c.kind == Kind::Spi && c.persist) e->target.persist = true;
            ++r.done;
            continue;
        }
        Entry e;
        e.id = id;
        e.target = c;
        e.target.want = Value::none();
        e.original = original;
        e.owners.push_back({ who, life });
        e.seq = ++m_seq;
        m_entries.push_back(std::move(e));
        ++r.done;
    }
    if (r.done && !save()) { r.failed += r.done; r.done = 0; }
    return r;
}

// ============================================================
// LOOKING
// ============================================================

bool Store::owns(const std::string& who) const
{
    std::lock_guard<std::mutex> lk(m_mutex);
    for (const Entry& e : m_entries)
        for (const Owner& o : e.owners)
            if (o.who == who) return true;
    return false;
}

std::vector<std::string> Store::owners(const std::string& prefix) const
{
    std::lock_guard<std::mutex> lk(m_mutex);
    std::vector<std::string> out;
    for (const Entry& e : m_entries)
        for (const Owner& o : e.owners)
            if (o.who.rfind(prefix, 0) == 0 && std::find(out.begin(), out.end(), o.who) == out.end()) out.push_back(o.who);
    return out;
}

bool Store::original(const std::string& id, Value& out) const
{
    std::lock_guard<std::mutex> lk(m_mutex);
    for (const Entry& e : m_entries)
        if (e.id == id) { out = e.original; return true; }
    return false;
}

std::vector<Entry> Store::entries() const
{
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_entries;
}

bool Store::empty() const
{
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_entries.empty();
}

}   // namespace fw
