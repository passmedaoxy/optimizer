// web.cpp: Web: WinHTTP, update check and updater, release notes, feedback, crash reports.
#include "pch.h"
#include "engine.h"
#include "../fork.h"    // the repo it updates from
#include <bcrypt.h>     // SHA-256, to check a downloaded update
#pragma comment(lib, "bcrypt.lib")

// ============================================================
// AUTO UPDATE CHECK
// ============================================================
// ---- release notes (GitHub releases, cached on disk) ----
// Everything here is text downloaded from the internet: it is only ever displayed,
// never executed, and is trimmed to sane lengths before it reaches the UI.
std::vector<ReleaseNote> g_changelog;
std::mutex               g_changelog_mutex;
std::atomic<int>         g_changelog_state{ 0 };   // 0 none, 1 loading, 2 loaded, 3 failed

// One line of a release body -> plain text. Bullets ("- ", "* ", "+ ") are bullets;
// anything else (plain lines, "## Headings") is a section title. Markdown markers
// that would otherwise show up literally (`code`, **bold**, __bold__) are removed.
static std::string clean_note_line(std::string t, bool& is_heading)
{
    for (char& c : t) if ((unsigned char)c < 0x20) c = ' ';   // no control characters
    t = trim(t);
    is_heading = true;
    if (t.size() >= 2 && (t[0] == '-' || t[0] == '*' || t[0] == '+') && t[1] == ' ') { is_heading = false; t = trim(t.substr(2)); }
    while (!t.empty() && t[0] == '#') t.erase(t.begin());
    t = trim(t);
    std::string out;
    for (size_t i = 0; i < t.size(); ++i) {
        if (t[i] == '`') continue;
        if ((t[i] == '*' || t[i] == '_') && i + 1 < t.size() && t[i + 1] == t[i]) { ++i; continue; }
        out += t[i];
    }
    out = trim(out);
    if (out.size() > 600) out = out.substr(0, 597) + "...";
    return out;
}

// ============================================================
// HTTPS  (WinHTTP, built into Windows)
// ============================================================
// Offline mode (config.json "offline", Settings > Behavior): Optimizer connects to nothing.
// Every connection goes through http_request below, so this one check covers them all.
// Strict (2) also has Windows Firewall block optimizer.exe (firewall_block_self in checks.cpp).
int offline_level()
{
    const json cfg = get_runtime_config();
    return cfg.contains("offline") && cfg["offline"].is_number_integer() ? cfg["offline"].get<int>() : 0;
}
bool offline_mode() { return offline_level() > 0; }

// Every web request goes through here: the update check and download, release notes
// and feedback. Before 3.1 they ran hidden PowerShell commands, which is exactly what
// antivirus heuristics look for. Redirects are followed (GitHub's release downloads
// hop to a CDN), the system proxy is used, and a download can stream to a file.
HttpResult http_request(const wchar_t* method, const std::wstring& url, const std::vector<std::wstring>& headers,
                               const std::string& body, const fs::path& save_to, DWORD timeout_ms)
{
    HttpResult r;
    if (offline_mode()) { log_msg("[OFFLINE] Offline mode is on, so nothing was sent or downloaded"); return r; }
    wchar_t host[256]{}, path[2048]{}, extra[2048]{};
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.lpszHostName = host;   uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;    uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return r;
    const std::wstring target = std::wstring(path) + extra;
    HINTERNET ses = WinHttpOpen(L"Optimizer", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) ses = WinHttpOpen(L"Optimizer", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return r;
    WinHttpSetTimeouts(ses, (int)timeout_ms, (int)timeout_ms, (int)timeout_ms, (int)timeout_ms);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, method, target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                              uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (req) {
        std::wstring hdr;
        for (auto& h : headers) hdr += h + L"\r\n";
        const BOOL sent = WinHttpSendRequest(req, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(), hdr.empty() ? 0 : (DWORD)-1L,
            body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0);
        if (sent && WinHttpReceiveResponse(req, nullptr)) {
            DWORD code = 0, len = sizeof(code);
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);
            r.status = (int)code;
            std::ofstream file;
            if (!save_to.empty()) file.open(save_to, std::ios::binary | std::ios::trunc);
            std::vector<char> buf(64 * 1024);
            for (;;) {
                DWORD got = 0;
                if (!WinHttpReadData(req, buf.data(), (DWORD)buf.size(), &got) || got == 0) break;
                if (file.is_open()) file.write(buf.data(), got);
                else r.body.append(buf.data(), got);
            }
        }
        WinHttpCloseHandle(req);
    }
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return r;
}

// Runs a program with no window and waits for it; its exit code, or -1.
int run_hidden(std::wstring cmdline, DWORD timeout_ms)
{
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
    WaitForSingleObject(pi.hProcess, timeout_ms);
    DWORD rc = (DWORD)-1;
    GetExitCodeProcess(pi.hProcess, &rc);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)rc;
}

// A Windows tool from System32 (netsh, powercfg, bcdedit), started directly with no window:
// "netsh interface tcp ..." runs System32\netsh.exe. Not through cmd.exe (system() /
// _popen): that's an extra process every time, and a program that keeps spawning hidden
// cmd.exe is what antivirus heuristics look for. run_system_tool waits and returns the
// exit code (-1 if it couldn't start); run_system_tool_output returns what it printed.
static std::wstring system_tool_cmdline(const std::wstring& cmdline)
{
    wchar_t dir[MAX_PATH]{};
    GetSystemDirectoryW(dir, MAX_PATH);
    const size_t sp = cmdline.find(L' ');
    const std::wstring exe = cmdline.substr(0, sp), args = sp == std::wstring::npos ? L"" : cmdline.substr(sp);
    return L"\"" + std::wstring(dir) + L"\\" + exe + L".exe\"" + args;
}

int run_system_tool(const std::wstring& cmdline)
{
    return run_hidden(system_tool_cmdline(cmdline), 30000);
}

std::string run_system_tool_output(const std::wstring& cmdline)
{
    std::string out;
    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return out;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{}; si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.hStdInput = nullptr;
    PROCESS_INFORMATION pi{};
    std::wstring cmd = system_tool_cmdline(cmdline);
    const bool started = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi) != 0;
    CloseHandle(wr);   // so the read below ends when the tool does
    if (started) {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n) out.append(buf, n);
        WaitForSingleObject(pi.hProcess, 30000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    CloseHandle(rd);
    return out;
}

// Windows' own tar.exe (Windows 10 1803+) reads and writes zip files.
std::wstring tar_exe()
{
    wchar_t sys[MAX_PATH]{};
    GetSystemDirectoryW(sys, MAX_PATH);
    const fs::path t = fs::path(sys) / L"tar.exe";
    std::error_code ec;
    return fs::exists(t, ec) ? t.wstring() : std::wstring();
}

static std::vector<ReleaseNote> parse_releases(const json& data)
{
    std::vector<ReleaseNote> out;
    const json arr = data.is_array() ? data : json::array({ data });
    for (const auto& r : arr) {
        if (!r.is_object()) continue;
        if (r.value("draft", false)) continue;
        ReleaseNote n;
        n.version = trim(r.value("tag_name", r.value("name", std::string())));
        if (!n.version.empty() && (n.version[0] == 'v' || n.version[0] == 'V')) n.version.erase(n.version.begin());
        if (n.version.empty()) continue;
        n.date = r.value("published_at", std::string()).substr(0, 10);
        for (auto& raw : str_split(r.value("body", std::string()), '\n')) {
            bool heading = false;
            const std::string line = clean_note_line(raw, heading);
            if (line.empty()) continue;
            // a title that just repeats the version ("v2.9.0", "Optimizer v2.9.0") adds nothing here
            if (heading && n.lines.empty()) {   // "v3.0" under a "3.0.0" tag counts too
                std::string l = to_lower(line);
                if (l.rfind("optimizer ", 0) == 0) l.erase(0, 10);
                if (!l.empty() && l[0] == 'v') l.erase(0, 1);
                while (!l.empty() && (l.back() == '!' || l.back() == ':' || l.back() == '.')) l.pop_back();   // "v3.0!"
                if (!l.empty() && l.find_first_not_of("0123456789.") == std::string::npos && compare_versions(l, n.version) == 0) continue;
            }
            n.lines.emplace_back(line, heading);
            if (n.lines.size() >= 60) break;
        }
        out.push_back(std::move(n));
        if (out.size() >= 8) break;
    }
    return out;
}

static void set_changelog(std::vector<ReleaseNote> notes)
{
    std::lock_guard<std::mutex> lk(g_changelog_mutex);
    g_changelog = std::move(notes);
}

// Shows the cached copy immediately, then refreshes from GitHub in the background.
void fetch_changelog(bool force)
{
    const fs::path cache = APPDATA_DIR / "changelog.json";
    if (g_changelog_state.load() == 0) {
        json cached = load_json_file(cache, json::array());
        auto notes = parse_releases(cached);
        if (!notes.empty()) { set_changelog(notes); g_changelog_state.store(2); }
    }
    if (!force && g_changelog_state.load() == 2) return;   // already have something to show
    if (offline_mode()) return;   // the cached copy above is all there is
    int expected = g_changelog_state.load();
    if (expected == 1 || !g_changelog_state.compare_exchange_strong(expected, 1)) return;
    std::thread([cache]() {
        bool ok = false;
        try {
const HttpResult r = http_request(L"GET", L"https://api.github.com/repos/" OPT_W(OPT_GITHUB_REPO) L"/releases?per_page=8",
                { L"User-Agent: Optimizer", L"Accept: application/vnd.github+json" });
            json data = r.ok() ? json::parse(r.body, nullptr, false) : json();
            if (data.is_discarded()) data = json();
            auto notes = parse_releases(data);
            if (!notes.empty()) {
                // keep only what the app reads, so the cache stays small
                json slim = json::array();
                for (auto& rel : data)
                    if (rel.is_object())
                        slim.push_back({ { "tag_name", rel.value("tag_name", "") }, { "name", rel.value("name", "") },
                                         { "published_at", rel.value("published_at", "") }, { "draft", rel.value("draft", false) },
                                         { "body", rel.contains("body") && rel["body"].is_string() ? rel["body"].get<std::string>() : std::string() } });
                set_changelog(notes);
                save_json_file(cache, slim);
                ok = true;
                log_msg("[CHANGELOG] Loaded notes for " + std::to_string(notes.size()) + " release(s)");
            }
        }
        catch (...) {}
        std::lock_guard<std::mutex> lk(g_changelog_mutex);
        g_changelog_state.store(ok || !g_changelog.empty() ? 2 : 3);
        }).detach();
}

// ---- latest released version (for the About page) ----
// 0 not checked, 1 checking, 2 up to date, 3 newer version available, 4 check failed,
// 5 newer than any release, 6 not asked (Offline mode)
std::atomic<int> g_update_state{ 0 };
std::string      g_update_latest;
std::mutex       g_update_mutex;

// How a version is shown to people: a trailing ".0" patch number is dropped, so
// "3.0.0" reads "3.0" while "3.0.1" stays as is. Comparisons always use the full number.
std::string display_version(const std::string& v)
{
    std::vector<std::string> p = str_split(v, '.');
    if (p.size() >= 3 && p.back() == "0") p.pop_back();
    std::string out;
    for (size_t i = 0; i < p.size(); ++i) out += (i ? "." : "") + p[i];
    return out.empty() ? v : out;
}

// "3.10.2" vs "3.9.9": compared number by number, not as text; missing parts count as 0 ("3.0" == "3.0.0")
int compare_versions(const std::string& a, const std::string& b)
{
    const std::vector<std::string> pa = str_split(a, '.'), pb = str_split(b, '.');
    for (size_t i = 0; i < std::max(pa.size(), pb.size()); ++i) {
        int x = 0, y = 0;
        try { if (i < pa.size()) x = std::stoi(pa[i]); } catch (...) {}
        try { if (i < pb.size()) y = std::stoi(pb[i]); } catch (...) {}
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

// The newest released version from the repo's VERSION file, "" if it can't be read.
// GitHub's API first: raw.githubusercontent.com serves a copy up to 5 minutes old (and
// ignores cache-busting), so a just-published version looked like "up to date". The
// API caches for at most 60 s; raw is the fallback once its hourly limit is used up.
static std::string fetch_latest_version()
{
    HttpResult r = http_request(L"GET", L"https://api.github.com/repos/" OPT_W(OPT_GITHUB_REPO) L"/contents/VERSION",
        { L"User-Agent: Optimizer", L"Accept: application/vnd.github.raw" }, "", fs::path(), 10000);
    if (!r.ok()) r = http_request(L"GET", L"https://raw.githubusercontent.com/" OPT_W(OPT_GITHUB_REPO) L"/main/VERSION",
        { L"User-Agent: Optimizer" }, "", fs::path(), 10000);
    return r.ok() ? trim(r.body) : std::string();
}

#ifdef OPTIMIZER_DEV
// Dev build: pretend a newer version is out (the next minor-major, e.g. 3.2.0 -> 3.3.0), so
// About's Updates card, the notice card and the update steps can be seen without a real
// release. Nothing is downloaded or replaced while it's on.
static std::atomic<bool> g_fake_update{ false };

void set_fake_update(bool on)
{
    g_fake_update.store(on);
    if (on) {
        std::string next = "9.9.0";
        auto p = str_split(VERSION, '.');
        if (p.size() >= 2) next = p[0] + "." + std::to_string(atoi(p[1].c_str()) + 1) + ".0";
        {
            std::lock_guard<std::mutex> lk(g_update_mutex);
            g_update_latest = next;
        }
        g_update_state.store(3);
        log_msg("[DEV] Pretending v" + display_version(next) + " is out. About and the notice card show it now; Update now only pretends.");
    }
    else {
        g_update_state.store(0);
        log_msg("[DEV] Stopped pretending; checking GitHub for real");
        check_latest_version();
    }
}
#endif

// "You're on the newest version", with two little easter eggs: a build newer than any release
// (a friend's test build), and the Dev build, which is always the newest by definition.
static std::string newest_message(const std::string& latest, bool ahead)
{
#ifdef OPTIMIZER_DEV
    (void)latest; (void)ahead;
    return "[UPDATE] You're in the Dev build. Of course you're on the latest update.";
#else
    if (ahead) return "[UPDATE] You're past the latest release (v" + display_version(VERSION) + ", the newest public one is v" +
                      display_version(latest) + "). Do you have early access?";
    return "[UPDATE] You are on the newest version (" + display_version(VERSION) + ")";
#endif
}

// Reads the VERSION file from the repo (same source the updater uses). Runs on its
// own thread; the UI polls g_update_state.
void check_latest_version()
{
#ifdef OPTIMIZER_DEV
    if (g_fake_update.load()) { g_update_state.store(3); return; }   // keep pretending
#endif
    if (offline_mode()) { g_update_state.store(6); return; }   // 6: not asked, Offline mode is on
    int s = g_update_state.load();
    do { if (s == 1) return; } while (!g_update_state.compare_exchange_weak(s, 1));   // 1: already checking
    std::thread([]() {
        std::string latest;
        try {
            latest = fetch_latest_version();

            // must look like a version, e.g. 3.0.1 (and not an error page)
            bool ok = !latest.empty() && latest.size() <= 16 && isdigit((unsigned char)latest[0]);
            for (char c : latest) ok = ok && (isdigit((unsigned char)c) || c == '.');
            if (!ok) latest.clear();
        }
        catch (...) { latest.clear(); }
        {
            std::lock_guard<std::mutex> lk(g_update_mutex);
            g_update_latest = latest;
        }
        if (latest.empty()) { g_update_state.store(4); log_msg("[UPDATE] Could not check for updates right now"); return; }
        const int cmp = compare_versions(VERSION, latest);
        g_update_state.store(cmp < 0 ? 3 : cmp > 0 ? 5 : 2);   // 5: newer than any release (a test build)
        if (cmp < 0) log_msg("[UPDATE] Version " + display_version(latest) + " is available (you have " + display_version(VERSION) + ")");
        else log_msg(newest_message(latest, cmp > 0));
        }).detach();
}

// The SHA-256 GitHub lists for the newest release's exe (lowercase hex), from its answer to
// /releases/latest; "" if there isn't one. GitHub works it out itself when the exe is
// uploaded, so every release has it with nothing to add by hand.
static std::string release_sha256(const std::string& body)
{
    const json rel = json::parse(body, nullptr, false);
    if (!rel.is_object() || !rel.contains("assets") || !rel["assets"].is_array()) return "";
    for (const json& a : rel["assets"]) {
        if (!a.is_object() || !a.contains("name") || a["name"] != OPT_RELEASE_ASSET) continue;
        if (!a.contains("digest") || !a["digest"].is_string()) return "";
        const std::string d = to_lower(a["digest"].get<std::string>());
        return d.size() == 7 + 64 && d.compare(0, 7, "sha256:") == 0 ? d.substr(7) : "";
    }
    return "";
}

// A file's SHA-256 (lowercase hex), "" if it can't be read.
static std::string file_sha256(const fs::path& path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return "";
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char out[32]{};
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0
           && BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::vector<char> buf(64 * 1024);
    while (ok && f) {
        f.read(buf.data(), (std::streamsize)buf.size());
        if (f.gcount() > 0) ok = BCryptHashData(hash, (PUCHAR)buf.data(), (ULONG)f.gcount(), 0) >= 0;
    }
    ok = ok && !f.bad() && BCryptFinishHash(hash, out, sizeof(out), 0) >= 0;
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return "";
    std::string hex;
    for (unsigned char c : out) { hex += "0123456789abcdef"[c >> 4]; hex += "0123456789abcdef"[c & 15]; }
    return hex;
}

// In-app updater: download the release exe, check it's exactly the file GitHub lists (3.4:
// its SHA-256, so a damaged or swapped download is never run), swap it in (a running exe
// can be renamed, not overwritten), then restart through the normal exit, which restores
// the session first. The old launcher-script updater waited for
// Optimizer to close, never saw it happen, and force-killed it after 15 seconds.
static std::atomic<bool> g_updating{ false };

void check_for_updates()
{
    if (offline_mode()) { log_msg("[UPDATE] Offline mode is on. Turn it off in Settings > Behavior to update."); return; }
    if (g_updating.exchange(true)) { log_msg("[UPDATE] Already updating"); return; }
#ifdef OPTIMIZER_DEV
    if (g_fake_update.load()) {   // the steps a real update shows, minus the download and the swap
        std::thread([]() {
            struct Done { ~Done() { g_updating.store(false); } } done;
            std::string latest;
            {
                std::lock_guard<std::mutex> lk(g_update_mutex);
                latest = g_update_latest;
            }
            log_msg("[UPDATE] Checking for updates...");
            std::this_thread::sleep_for(std::chrono::milliseconds(700));
            log_msg("[UPDATE] Downloading v" + display_version(latest) + "...");
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            log_msg("[UPDATE] Updated to v" + display_version(latest) + ". Restarting...");
            log_msg("[DEV] Pretend update: nothing was downloaded or replaced, so Optimizer keeps running.");
        }).detach();
        return;
    }
#endif
    std::thread([]() {
        struct Done { ~Done() { g_updating.store(false); } } done;
        log_msg("[UPDATE] Checking for updates...");
        const std::string latest = fetch_latest_version();
        bool looks = !latest.empty() && latest.size() <= 16 && isdigit((unsigned char)latest[0]);
        for (char c : latest) looks = looks && (isdigit((unsigned char)c) || c == '.');
        if (!looks) { log_msg("[UPDATE] Couldn't reach GitHub. Try again in a bit."); return; }
        if (const int cmp = compare_versions(VERSION, latest); cmp >= 0) { log_msg(newest_message(latest, cmp > 0)); return; }

        wchar_t self[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        const fs::path exe(self), fresh = exe.parent_path() / L"optimizer.new.exe", old = exe.parent_path() / L"optimizer.old.exe";
        std::error_code ec;
        fs::remove(fresh, ec);
        const HttpResult rel = http_request(L"GET", L"https://api.github.com/repos/" OPT_W(OPT_GITHUB_REPO) L"/releases/latest",
            { L"User-Agent: Optimizer", L"Accept: application/vnd.github+json" });
        const std::string want = rel.ok() ? release_sha256(rel.body) : std::string();
        if (want.empty()) {   // never install what can't be checked
            log_msg("[UPDATE] Couldn't get the new version's checksum from GitHub, so nothing was downloaded. Try again in a bit, or get it from github.com/" OPT_GITHUB_REPO "/releases");
            return;
        }
        log_msg("[UPDATE] Downloading v" + display_version(latest) + "...");
        const HttpResult r = http_request(L"GET", L"https://github.com/" OPT_W(OPT_GITHUB_REPO) L"/releases/latest/download/" OPT_W(OPT_RELEASE_ASSET),
            { L"User-Agent: Optimizer" }, "", fresh, 60000);
        bool good = r.ok() && fs::exists(fresh, ec) && fs::file_size(fresh, ec) > 512 * 1024;
        if (good) {   // a Windows program, not an error page
            std::ifstream f(fresh, std::ios::binary);
            char mz[2]{};
            f.read(mz, 2);
            good = mz[0] == 'M' && mz[1] == 'Z';
        }
        if (good && file_sha256(fresh) != want) {
            fs::remove(fresh, ec);
            log_msg("[UPDATE] The download doesn't match the file GitHub lists, so it was deleted and nothing was changed. Try again in a bit.");
            return;
        }
        if (!good) {
            fs::remove(fresh, ec);
            log_msg("[UPDATE] The download didn't come through right, so nothing was changed. You can get it from github.com/" OPT_GITHUB_REPO "/releases");
            return;
        }
        fs::remove(old, ec);
        if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            fs::remove(fresh, ec);
            log_msg("[UPDATE] Couldn't replace the app file (is it in a protected folder?). Nothing was changed.");
            return;
        }
        if (!MoveFileExW(fresh.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);   // put the old one back
            fs::remove(fresh, ec);
            log_msg("[UPDATE] Couldn't put the new version in place. Nothing was changed.");
            return;
        }
        log_msg("[UPDATE] Updated to v" + display_version(latest) + ". Restarting...");
        schedule_relaunch();
        g_exit_code.store(WORKER_EXIT_RELOAD);
        safe_exit("Update installed");
    }).detach();
}

bool backup_configs()
{
    try {
        std::vector<fs::path> files = {
            GAMES_FILE, CLOSE_APPS_FILE, REOPEN_APPS_FILE,
            PROCESS_GROUPS_FILE, CONFIG_FILE, PRESETS_FILE
        };
        fs::path bdir = backup_dir_path();
        (void)fs::create_directories(bdir);
        for (auto& p : files)
            if (fs::exists(p))
                (void)fs::copy_file(p, bdir / p.filename(),
                    fs::copy_options::overwrite_existing);
        log_msg("[BACKUP] Saved: " + bdir.filename().string());
        return true;
    }
    catch (std::exception& e) {
        log_msg(std::string("[BACKUP] Failed: ") + e.what());
        return false;
    }
}

static fs::path latest_backup()
{
    try {
        if (!fs::exists(APPDATA_DIR)) return {};
        std::vector<fs::path> dirs;
        for (auto& entry : fs::directory_iterator(APPDATA_DIR))
            if (entry.is_directory() &&
                entry.path().filename().string().rfind("backup_", 0) == 0)
                dirs.push_back(entry.path());
        if (dirs.empty()) return {};
        std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) {
            return fs::last_write_time(a) > fs::last_write_time(b);
            });
        return dirs[0];
    }
    catch (...) { return {}; }
}

bool restore_latest_backup()
{
    fs::path src = latest_backup();
    if (src.empty()) { log_msg("[RESTORE] No backup folder found"); return false; }
    try {
        for (auto& entry : fs::directory_iterator(src))
            (void)fs::copy_file(entry.path(), APPDATA_DIR / entry.path().filename(),
                fs::copy_options::overwrite_existing);
        log_msg("[RESTORE] Restored from: " + src.filename().string());
        refresh_runtime_config();
        return true;
    }
    catch (std::exception& e) {
        log_msg(std::string("[RESTORE] Failed: ") + e.what());
        return false;
    }
}

void reset_configs()
{
    if (!backup_configs()) { log_msg("[RESET] Backup failed; refusing to reset"); return; }
    try {
        save_json_file(GAMES_FILE, json::object());
        save_json_file(CLOSE_APPS_FILE, json::array());
        save_json_file(REOPEN_APPS_FILE, json::array());
        save_json_file(PROCESS_GROUPS_FILE, json::object());
        save_json_file(PRESETS_FILE, DEFAULT_PRESETS);
        save_json_file(CONFIG_FILE, DEFAULT_CONFIG);
        refresh_runtime_config();
        log_msg("[RESET] Configs reset to defaults");
    }
    catch (std::exception& e) {
        log_msg(std::string("[RESET] Failed: ") + e.what());
    }
}

// ============================================================
// NEWS  (announcements.json on the repo's main branch: the notice card and About's News)
// ============================================================
// The maintainer posts news by editing announcements.json in the repo (format in
// ARCHITECTURE.md). Read at startup, then every 30 minutes, or sooner when the window opens
// (GitHub's raw files are cached ~5 minutes anyway, so checking more often gains nothing).
// Plain text only, and no links at all: an item can only say "discord": true, which shows a
// button for the invite built into the app (fork.h). A hijacked repo can't send anyone anywhere.
static std::mutex g_news_mutex;
static std::vector<NewsItem> g_news;
static std::atomic<ULONGLONG> g_news_at{ 0 };      // last successful read (GetTickCount64)
static std::atomic<bool> g_news_poke{ false };
static HANDLE g_news_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);

static std::string news_text(const json& o, const char* key, size_t cap)
{
    std::string s = o.contains(key) && o[key].is_string() ? o[key].get<std::string>() : std::string();
    for (char& c : s) if ((unsigned char)c < 0x20 && c != '\n') c = ' ';
    s = trim(s);
    if (s.size() > cap) {   // cut on a character boundary, not inside a UTF-8 sequence
        s.resize(cap);
        while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80) s.pop_back();
        if (!s.empty() && (unsigned char)s.back() >= 0xC0) s.pop_back();
    }
    return s;
}

static std::vector<NewsItem> parse_news(const json& arr)
{
    std::vector<NewsItem> out;
    if (!arr.is_array()) return out;
    char today[16];
    { SYSTEMTIME t; GetLocalTime(&t); snprintf(today, sizeof(today), "%04d-%02d-%02d", t.wYear, t.wMonth, t.wDay); }
    for (const json& o : arr) {
        if (!o.is_object()) continue;
        NewsItem n;
        n.id = news_text(o, "id", 64);
        n.title = news_text(o, "title", 80);
        n.body = news_text(o, "body", 500);
        n.date = news_text(o, "date", 10);
        n.discord = o.contains("discord") && o["discord"].is_boolean() && o["discord"].get<bool>();
        const std::string until = news_text(o, "until", 10), minv = news_text(o, "min_version", 16), maxv = news_text(o, "max_version", 16);
        if (n.id.empty() || n.title.empty()) continue;
        if (!n.date.empty() && n.date > today) continue;   // scheduled for later
        if (!until.empty() && until < today) continue;     // over
        if (!minv.empty() && compare_versions(VERSION, minv) < 0) continue;
        if (!maxv.empty() && compare_versions(VERSION, maxv) > 0) continue;
        out.push_back(std::move(n));
        if (out.size() >= 20) break;
    }
    return out;
}

static bool news_enabled()
{
    const json cfg = get_runtime_config();
    return !cfg.contains("news") || !cfg["news"].is_boolean() || cfg["news"].get<bool>();
}

static void news_fetch()
{
    const HttpResult r = http_request(L"GET", L"https://raw.githubusercontent.com/" OPT_W(OPT_GITHUB_REPO) L"/main/announcements.json",
        { L"User-Agent: Optimizer" }, "", fs::path(), 10000);
    json data;
    if (r.status == 404) data = json::array();   // no news file in the repo: no news
    else if (r.ok()) data = json::parse(r.body, nullptr, false);
    else return;   // offline, or GitHub didn't answer: keep what we have
    if (data.is_discarded() || !data.is_array()) return;
    save_json_file(APPDATA_DIR / "news.json", data);   // so it still shows offline
    std::vector<NewsItem> fresh = parse_news(data);
    {
        std::lock_guard<std::mutex> lk(g_news_mutex);
        g_news = std::move(fresh);
    }
    g_news_at.store(GetTickCount64());
}

void news_loop()
{
    {   // what was read last time, right away
        std::vector<NewsItem> cached = parse_news(load_json_file(APPDATA_DIR / "news.json", json::array()));
        std::lock_guard<std::mutex> lk(g_news_mutex);
        g_news = std::move(cached);
    }
    std::this_thread::sleep_for(std::chrono::seconds(25));   // after the update check, out of startup's way
    // Sleeps until the next read is due (30 minutes) or the window opens (news_poke), instead
    // of waking every 5 seconds to check the clock. With news off it sleeps until a poke.
    const ULONGLONG every = 30 * 60 * 1000ULL;
    ULONGLONG last_try = 0;
    while (g_running.load()) {
        const ULONGLONG now = GetTickCount64();
        const bool due = last_try == 0 || now - last_try > every ||
                         (g_news_poke.exchange(false) && now - last_try > 10 * 60 * 1000ULL);
        const bool on = news_enabled();
        if (due && on) {
            last_try = now;
            try { news_fetch(); } catch (...) {}
        }
        const ULONGLONG since = GetTickCount64() - last_try;
        WaitForSingleObject(g_news_wake, !on ? INFINITE : since >= every ? 1000 : (DWORD)(every - since));
    }
}

void news_poke() { g_news_poke.store(true); SetEvent(g_news_wake); }

std::vector<NewsItem> news_items()
{
    if (!news_enabled()) return {};
    std::lock_guard<std::mutex> lk(g_news_mutex);
    return g_news;
}

// ============================================================
// FEEDBACK  (user-submitted reports -> the relay -> Discord)
// ============================================================
// Not a system tweak: applies nothing and reverts nothing, so it is
// intentionally absent from global_cleanup() and crash recovery.

// Since 3.2 the address is the feedback relay (relay/feedback-worker.js), which alone knows
// the Discord webhook; a webhook URL still works for a build of your own.
// Reports never carry the Windows account name. In text (logs, the crash summary) every
// "\Users\<name>" in a path becomes "\Users\<user>"; in a crash dump the account's own name
// after "\Users\" is masked with as many '_' (same length, so the dump still opens).
static std::vector<std::wstring> account_names()   // this PC's: the profile folder's name, and the account's
{
    std::vector<std::wstring> names;
    wchar_t buf[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH)) {
        const std::wstring p = buf;
        const size_t s = p.find_last_of(L"\\/");
        if (s != std::wstring::npos && s + 1 < p.size()) names.push_back(p.substr(s + 1));
    }
    DWORD n = MAX_PATH;
    if (GetUserNameW(buf, &n) && n > 1 && (names.empty() || _wcsicmp(names[0].c_str(), buf) != 0)) names.push_back(buf);
    return names;
}

std::string scrub_user_text(const std::string& in)
{
    std::string s = in;
    for (const std::wstring& w : account_names()) {   // this account's own name first, spaces and all
        const std::string name = to_narrow(w);
        for (const char* sep : { "\\", "/", "\\\\" })
            for (const char* users : { "Users", "users", "USERS" }) {
                const std::string pat = std::string(sep) + users + sep + name;
                for (size_t at = s.find(pat); at != std::string::npos; at = s.find(pat, at + 1))
                    s.replace(at + pat.size() - name.size(), name.size(), "<user>");
            }
    }
    // then any other "\Users\<name>" (another account's path in a log line)
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    auto is_sep = [](char c) { return c == '\\' || c == '/'; };
    while (i < s.size()) {
        if (is_sep(s[i]) && i + 6 < s.size() && _strnicmp(s.c_str() + i + 1, "users", 5) == 0 && is_sep(s[i + 6])) {
            size_t j = i + 6;
            while (j < s.size() && is_sep(s[j])) ++j;   // "\Users\" or an escaped "\\Users\\"
            size_t k = j;
            while (k < s.size() && !is_sep(s[k]) && !strchr("\"'<>|:*?\r\n\t ", s[k])) ++k;
            if (k > j && s.compare(j, k - j, "<user>") != 0) {
                out.append(s, i, j - i);
                out += "<user>";
                i = k;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

std::string scrub_user_dump(std::string d)
{
    for (const std::wstring& name : account_names()) {
        const std::wstring w = L"\\Users\\" + name;
        const std::string a = to_narrow(w);
        const std::string u(reinterpret_cast<const char*>(w.data()), w.size() * sizeof(wchar_t));
        for (int k = 0; k < 2; ++k) {   // as ANSI, then as UTF-16
            const std::string& pat = k == 0 ? a : u;
            const size_t step = k == 0 ? 1 : sizeof(wchar_t);
            const size_t keep = 7 * step;   // "\Users\" stays
            for (size_t at = d.find(pat); at != std::string::npos; at = d.find(pat, at + pat.size()))
                for (size_t b = at + keep; b < at + pat.size(); b += step) d[b] = '_';
        }
    }
    return d;
}

bool feedback_configured()
{
    return FEEDBACK_WEBHOOK_URL.rfind("https://", 0) == 0;
}

// Headers for a post to the relay: it turns away anything that doesn't say it's Optimizer.
std::vector<std::wstring> feedback_headers(const std::wstring& content_type)
{
    return { L"Content-Type: " + content_type, L"X-Optimizer: " + to_wide(VERSION) };
}

// The main graphics card: the hardware adapter with the most dedicated video memory
// (so a gaming GPU wins over the CPU's integrated one). "" if DXGI can't say.
std::string get_gpu_name()
{
    IDXGIFactory1* f = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&f))) || !f) return "";
    std::string best;
    SIZE_T best_mem = 0;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; f->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        if (SUCCEEDED(a->GetDesc1(&d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
            (best.empty() || d.DedicatedVideoMemory > best_mem)) {
            best = to_narrow(d.Description);
            best_mem = d.DedicatedVideoMemory;
        }
        a->Release();
    }
    f->Release();
    return best;
}

std::string get_cpu_name()
{
    std::wstring w = reg_read_wstr(HKEY_LOCAL_MACHINE,
        L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
        L"ProcessorNameString");
    return trim(to_narrow(w));
}

static std::string get_windows_version()
{
    const std::wstring base = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::string product = to_narrow(reg_read_wstr(HKEY_LOCAL_MACHINE, base, L"ProductName"));
    std::string disp = to_narrow(reg_read_wstr(HKEY_LOCAL_MACHINE, base, L"DisplayVersion"));
    std::string build = to_narrow(reg_read_wstr(HKEY_LOCAL_MACHINE, base, L"CurrentBuild"));
    // The ProductName key still says "Windows 10" on many Win11 builds; correct it.
    if (!build.empty() && atoi(build.c_str()) >= 22000) {
        size_t p = product.find("Windows 10");
        if (p != std::string::npos) product.replace(p, 10, "Windows 11");
    }
    std::string s = product.empty() ? "Windows" : product;
    if (!disp.empty())  s += " " + disp;
    if (!build.empty()) s += " (build " + build + ")";
    return s;
}

static std::string get_cpu_cores()
{
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    char b[48]{};
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%lu logical cores", si.dwNumberOfProcessors);
    return b;
}

static std::string get_gpu_names()
{
    std::vector<std::string> gpus;
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i) {
        if (!(dd.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER)) {
            std::string name = trim(to_narrow(dd.DeviceString));
            if (!name.empty() &&
                std::find(gpus.begin(), gpus.end(), name) == gpus.end())
                gpus.push_back(name);
        }
        dd.cb = sizeof(dd);
    }
    if (gpus.empty()) return "Unknown";
    std::string out;
    for (size_t i = 0; i < gpus.size(); ++i) { if (i) out += ", "; out += gpus[i]; }
    return out;
}

static std::string get_total_ram()
{
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (!GlobalMemoryStatusEx(&ms)) return "Unknown";
    char b[32]{};
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%.1f GB",
        static_cast<double>(ms.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0));
    return b;
}

static std::string get_motherboard()
{
    const std::wstring base = L"HARDWARE\\DESCRIPTION\\System\\BIOS";
    std::string mfr = to_narrow(reg_read_wstr(HKEY_LOCAL_MACHINE, base, L"BaseBoardManufacturer"));
    std::string prod = to_narrow(reg_read_wstr(HKEY_LOCAL_MACHINE, base, L"BaseBoardProduct"));
    std::string s = trim(trim(mfr) + " " + trim(prod));
    return s.empty() ? "Unknown" : s;
}

std::string iso8601_utc_now()
{
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[32]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S.000Z", &tm);
    return buf;
}

// kind: "bug" | "idea" | "change" | "praise" | "other" (anything else is treated as "other")
bool send_feedback_ex(const std::string& kind, const std::string& raw_message,
    const std::string& contact, bool attach_log)
{
    if (!feedback_configured()) {
        log_msg("[FEEDBACK] Feedback is only wired up in the official pre-built Optimizer. "
                "If you compiled this yourself, grab the release build from "
                "github.com/" OPT_GITHUB_REPO " to send reports.");
        return false;
    }

    // Discord embed description caps at 4096 chars; keep well under it.
    std::string message = raw_message;
    if (message.size() > 1900) message = message.substr(0, 1900) + " [truncated]";

    // - Gather debug context (anonymous: no user identity attached) --
    std::string game;
    {
        std::lock_guard<std::mutex> lk(g_game_name_mutex);
        game = g_current_game_name.empty() ? "None (idle)" : g_current_game_name;
    }
    std::string mode = get_runtime_config().value("mode", "balanced");

    // Users can opt out of attaching hardware specs + performance (feedback specs off).
    bool include_specs = get_runtime_config()
        .value("feedback", json::object()).value("include_specs", true);

    // Zero-width space - Discord needs a non-empty field name/value; used as a
    // full-width blank row to force a clean gap / row break.
    const std::string ZWS = "\xE2\x80\x8B";
    const json spacer = json{{"name", ZWS}, {"value", ZWS}, {"inline", false}};

    json fields = json::array();
    fields.push_back(spacer);  // gap under the message

    if (include_specs) {
        std::string cpu_name = get_cpu_name();  if (cpu_name.empty()) cpu_name = "Unknown";
        std::string os_name = get_windows_version(); if (os_name.empty()) os_name = "Unknown";
        std::string gpu = get_gpu_names();
        std::string ram = get_total_ram();
        std::string board = get_motherboard();

        // Hardware as individual inline fields - same style as the
        // Version / Game / Performance row below.
        fields.push_back(json{{"name", "CPU"},         {"value", cpu_name + " (" + get_cpu_cores() + ")"}, {"inline", true}});
        fields.push_back(json{{"name", "GPU"},         {"value", gpu},     {"inline", true}});
        fields.push_back(json{{"name", "RAM"},         {"value", ram},     {"inline", true}});
        fields.push_back(json{{"name", "Motherboard"}, {"value", board},   {"inline", true}});
        fields.push_back(json{{"name", "OS"},          {"value", os_name}, {"inline", true}});
        fields.push_back(spacer);  // break before the Version row
    }

    fields.push_back(json{{"name", "Version"},     {"value", display_version(VERSION)}, {"inline", true}});
    fields.push_back(json{{"name", "Game / mode"}, {"value", game + " / " + mode}, {"inline", true}});

    // Performance is telemetry - only sent when the user leaves specs enabled.
    if (include_specs) {
        double cpu = get_cpu_percent();
        double mem = get_mem_percent();
        char perf[64]{};
        _snprintf_s(perf, sizeof(perf), _TRUNCATE, "CPU %.0f%% | RAM %.0f%%", cpu, mem);
        fields.push_back(json{{"name", "Performance"}, {"value", std::string(perf)}, {"inline", true}});
    }

    // - Build the Discord embed (json.hpp escapes the message safely) --
    // type of report: title, color and a field, so reports are easy to triage
    struct KindInfo { const char* key; const char* title; int color; };
    static const KindInfo kinds[] = {
        { "bug",    "Bug report",      15680580 },   // red
        { "idea",   "Feature idea",     5793266 },   // blurple
        { "change", "Change request",   16755763 },  // amber
        { "praise", "Nice words",       5025616 },   // green
        { "other",  "Feedback",         10070709 },  // grey
    };
    const KindInfo* ki = &kinds[4];
    for (auto& k : kinds) if (to_lower(trim(kind)) == k.key) ki = &k;
    fields.insert(fields.begin(), json{ {"name", "Type"}, {"value", std::string(ki->title)}, {"inline", true} });

    if (!trim(contact).empty()) {
        std::string who = trim(contact);
        if (who.size() > 100) who = who.substr(0, 100);
        fields.push_back(json{ {"name", "Contact"}, {"value", who}, {"inline", true} });
    }

    // Recent log lines, only when the user ticked the box. Discord caps a field at 1024.
    if (attach_log) {
        std::string tail;
        {
            std::lock_guard<std::mutex> lk(g_ring_mutex);
            size_t start = g_ring.size() > 25 ? g_ring.size() - 25 : 0;
            for (size_t i = start; i < g_ring.size(); ++i) tail += g_ring[i].time + " " + g_ring[i].text + "\n";
        }
        if (!tail.empty()) {
            tail = scrub_user_text(tail);
            if (tail.size() > 960) tail = "..." + tail.substr(tail.size() - 957);
            for (char& c : tail) if (c == '`') c = '\'';   // don't let it break out of the code block
            fields.push_back(spacer);
            fields.push_back(json{ {"name", "Last log lines"}, {"value", "```\n" + tail + "```"}, {"inline", false} });
        }
    }

    json embed;
    embed["title"] = ki->title;
    embed["description"] = message;
    embed["color"] = ki->color;
    embed["timestamp"] = iso8601_utc_now();
    embed["fields"] = fields;

    json payload;
    // The bot name and a one-line content carry the category, so it's obvious in the
    // channel list and in notifications, not just inside the embed.
    payload["username"] = std::string("Optimizer - ") + ki->title;
    payload["content"] = std::string("**") + ki->title + "** from v" + display_version(VERSION);
    payload["embeds"] = json::array({ embed });

    log_msg("[FEEDBACK] Sending...");
    const HttpResult r = http_request(L"POST", to_wide(FEEDBACK_WEBHOOK_URL), feedback_headers(L"application/json"), payload.dump(), fs::path(), 12000);
    if (r.ok()) {
        log_msg("[FEEDBACK] Sent - thanks! Your report reached the dev.");
        return true;
    }
    log_msg("[WARN] [FEEDBACK] Could not send (no internet, or webhook rejected it). Try again later.");
    return false;
}

// The `feedback` command still sends a plain message
void send_feedback(const std::string& raw_message)
{
    (void)send_feedback_ex("other", raw_message, "", false);
}

// ============================================================
// CRASH REPORTS
// ============================================================
// A crashing worker leaves a small crash dump (dbghelp.dll, part of Windows), a line
// saying what happened, and a copy of its log (the next start wipes the log) in
// %LOCALAPPDATA%\Optimizer\crashes. The launcher starts the worker again right away,
// so crash recovery puts every tweak back within seconds. When the window next opens,
// a notice offers to send the report; nothing leaves the PC unless the user says so.
static wchar_t g_crash_dir[MAX_PATH];   // prepared at startup: the handler shouldn't build paths
static wchar_t g_crash_log[MAX_PATH];

static void write_crash_report(EXCEPTION_POINTERS* ep)
{
    static std::atomic<bool> once{ false };
    if (once.exchange(true) || !g_crash_dir[0]) return;
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t stem[64], path[MAX_PATH];
    swprintf_s(stem, L"crash-%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    CreateDirectoryW(g_crash_dir, nullptr);
    swprintf_s(path, L"%s\\%s.dmp", g_crash_dir, stem);
    if (HMODULE dbg = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        using MiniDumpWriteDump_t = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE, PMINIDUMP_EXCEPTION_INFORMATION,
                                                  PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);
        if (auto write = reinterpret_cast<MiniDumpWriteDump_t>(GetProcAddress(dbg, "MiniDumpWriteDump"))) {
            HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                MINIDUMP_EXCEPTION_INFORMATION mei{ GetCurrentThreadId(), ep, FALSE };
                write(GetCurrentProcess(), GetCurrentProcessId(), f, (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo),
                      ep ? &mei : nullptr, nullptr, nullptr);
                CloseHandle(f);
            }
        }
    }
    swprintf_s(path, L"%s\\%s.log", g_crash_dir, stem);
    CopyFileW(g_crash_log, path, FALSE);
    swprintf_s(path, L"%s\\%s.txt", g_crash_dir, stem);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        const DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
        void* addr = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : nullptr;
        char mod[MAX_PATH] = "?";
        HMODULE hm = nullptr;
        if (addr && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)addr, &hm))
            GetModuleFileNameA(hm, mod, MAX_PATH);
        char text[640];
        const int n = sprintf_s(text, "Optimizer %s crashed\r\n%s 0x%08lX at %p\r\nModule %s + 0x%llX\r\n", VERSION.c_str(),
            ep ? "Exception" : "Uncaught C++ exception (terminate)", (unsigned long)code, addr, mod,
            (unsigned long long)(addr && hm ? (char*)addr - (char*)hm : 0));
        DWORD wrote = 0;
        WriteFile(f, text, n > 0 ? (DWORD)n : 0, &wrote, nullptr);
        CloseHandle(f);
    }
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep)
{
    write_crash_report(ep);
    return EXCEPTION_EXECUTE_HANDLER;   // then Windows ends the process with the exception code
}

static void install_crash_handler()
{
    const fs::path dir = APPDATA_DIR / L"crashes";
    wcscpy_s(g_crash_dir, dir.wstring().c_str());
    wcscpy_s(g_crash_log, LOG_PATH.wstring().c_str());
    SetUnhandledExceptionFilter(crash_filter);
    std::set_terminate([] { write_crash_report(nullptr); std::abort(); });
    // keep the newest five reports (names sort by time)
    std::error_code ec;
    std::vector<std::wstring> stems;
    if (fs::exists(dir, ec))
        for (auto& e : fs::directory_iterator(dir, ec))
            if (e.path().extension() == L".txt") stems.push_back(e.path().stem().wstring());
    std::sort(stems.begin(), stems.end());
    for (size_t i = 0; i + 5 < stems.size(); ++i)
        for (const wchar_t* ext : { L".dmp", L".txt", L".log" }) fs::remove(dir / (stems[i] + ext), ec);
}

void run_worker()
{
    install_crash_handler();
    hide_console();          // the UI window is the front end now
    install_output_tee();    // std::cout -> Output page
    if (!is_admin()) {
        MessageBoxW(nullptr, L"Optimizer needs to run as administrator.", L"Optimizer", MB_ICONERROR | MB_OK);
        exit(0);
    }
    if (const std::string why = prepare_safe_dir(); !why.empty()) {   // without it nothing could be put back, so nothing is changed
        const std::wstring m = L"Optimizer keeps your original settings in this folder, and it can't be used:\n\n" + SAFE_DIR.parent_path().wstring() +
            L"\n\nWhat's wrong: " + to_wide(why) + L".\n\nRename or delete that folder, then start Optimizer again.";
        MessageBoxW(nullptr, m.c_str(), L"Optimizer", MB_ICONERROR | MB_OK);
        exit(0);
    }
    adopt_old_fixes();
    adopt_old_notes();           // first update from 3.3 or older: its originals move into the store
    recover_if_unclean_exit();
    std::thread([] { try { always_sync(); } catch (...) {} }).detach();   // Always on stays on (WMI can be slow)
    std::thread([] { try { firewall_sync(); } catch (...) {} }).detach();   // Strict offline: the rule follows the exe
    stop_frame_trace_session();   // a crashed run can leave its trace session running
    {   // the updater renames the old exe aside; it can go once nothing runs it
        wchar_t self[MAX_PATH]{};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::error_code ec;
        fs::remove(fs::path(self).parent_path() / L"optimizer.old.exe", ec);
    }
    init_log();
    if (!is_clean()) log_msg("[INIT] Starting Optimizer...");
    migrate_config_features_to_preset();
    migrate_tweak_flags();
    normalize_game_keys();
    refresh_runtime_config();

    // Print dashboard synchronously before any threads start
    if (is_clean()) {
        g_console_muted.store(false);
        refresh_runtime_config();  // ensure config is loaded before reading
        auto cfg2 = get_runtime_config();
        std::string mode2 = cfg2.value("mode", "balanced");
        bool dry2 = cfg2.value("dry_run", false);
        auto games2 = load_proc_map(GAMES_FILE);
        bool det2 = feature_enabled("auto_discovery",
            cfg2.value("features", DEFAULT_CONFIG["features"]), json{});
        print_dashboard(mode2, (int)games2.size(), det2, dry2);
    }

    // Watch for queued discovery items and show prompt immediately
    std::thread([]() {
        while (g_running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            DiscoveryItem pending_item;
            bool has_item = false;
            {
                std::lock_guard<std::mutex> lk(g_console_mutex);
                if (!g_pending_discovery.empty() && !g_wizard_active) {
                    g_wizard_state = DiscoveryWizardState{};
                    g_wizard_state.item = g_pending_discovery.front();
                    g_pending_discovery.erase(g_pending_discovery.begin());
                    g_wizard_active = true;
                    pending_item = g_wizard_state.item;
                    has_item = true;
                }
            }
            // Print prompt outside the lock
            if (has_item) {
                discovery_wizard_prompt(DiscoveryStep::AskAdd, pending_item.name);
                show_toast("New game found", pending_item.name + ": open Optimizer to add it");
            }
        }
        }).detach();

    std::thread(live_stats_loop).detach();

    // Quietly ask GitHub what the newest version is, for the About page
    std::thread([]() {
        std::this_thread::sleep_for(std::chrono::seconds(20));
        try { check_latest_version(); } catch (...) {}
        try { fetch_changelog(false); } catch (...) {}
        }).detach();
    std::thread(news_loop).detach();   // announcements.json: the notice card and About's News

    // Fill in any missing game paths (for their icons) once, out of the way of startup
    std::thread([]() {
        std::this_thread::sleep_for(std::chrono::seconds(10));
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
        try { resolve_game_paths(); } catch (...) {}
        }).detach();

    try {
        std::thread(optimizer_loop).detach();
        std::thread(command_loop).detach();
        tray_loop();
    }
    catch (...) {}

    global_cleanup(true);
    write_run_state(true);
    close_log();
    exit(g_exit_code.load());
}

void run_launcher()
{
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);

    while (true) {
        std::wstring cmd_line = L"\"" + std::wstring(exe) + L"\" --worker";   // quoted: the folder may have spaces
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};

        // Both are Windows programs (no console), so there's no console window to hide
        if (!CreateProcessW(nullptr, cmd_line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            MessageBoxW(nullptr, L"Optimizer couldn't start. Try running it as administrator again.", L"Optimizer", MB_ICONERROR | MB_OK);
            return;
        }
        // From here the launcher only waits: hand its memory back to Windows while it does
        SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);

        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD rc = 0;
        GetExitCodeProcess(pi.hProcess, &rc);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);

        if (rc == static_cast<DWORD>(WORKER_EXIT_RELOAD)) {
            Sleep(500);
            continue;
        }
        // A crash (not a normal quit): start the worker again right away, so its crash
        // recovery puts the PC back now rather than the next time someone opens the app.
        // At most three times in ten minutes, so a crash at startup can't loop forever.
        static std::vector<ULONGLONG> crashes;
        const bool crashed = rc >= 0xC0000000u || rc == 3u || rc == 0xE06D7363u;
        if (crashed) {
            const ULONGLONG now = GetTickCount64();
            crashes.erase(std::remove_if(crashes.begin(), crashes.end(), [&](ULONGLONG t) { return now - t > 10 * 60 * 1000; }), crashes.end());
            crashes.push_back(now);
            if (crashes.size() <= 3) { Sleep(1000); continue; }
        }
        return;
    }
}
