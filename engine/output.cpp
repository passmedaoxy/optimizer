// output.cpp: Logging, the Output page's line ring and input queue, console colors, toasts.
#include "pch.h"
#include "engine.h"

// ============================================================
// CONSOLE COLOR & CLEAN UI HELPERS
// ============================================================

// Color map for log prefixes
HANDLE g_con_handle = nullptr;

static void con_col(WORD attr) {
    if (g_con_handle) SetConsoleTextAttribute(g_con_handle, attr);
}
static void con_reset() { con_col(0x07); }

static WORD prefix_color(const std::string& msg) {
    if (msg.find("[APPLY]") != std::string::npos ||
        msg.find("[CLOSE]") != std::string::npos ||
        msg.find("[RESTORE]") != std::string::npos ||
        msg.find("[PERF]") != std::string::npos ||
        msg.find("[RAM]") != std::string::npos ||
        msg.find("[MMCSS]") != std::string::npos ||
        msg.find("[IO]") != std::string::npos ||
        msg.find("[GPU]") != std::string::npos ||
        msg.find("[NET]") != std::string::npos ||
        msg.find("[CPU]") != std::string::npos)
        return 0x0A; // green
    if (msg.find("[STATE]") != std::string::npos ||
        msg.find("[DETECTED]") != std::string::npos ||
        msg.find("[INIT]") != std::string::npos ||
        msg.find("[DETECTION]") != std::string::npos ||
        msg.find("[DISCOVERY]") != std::string::npos ||
        msg.find("[STARTUP]") != std::string::npos)
        return 0x0B; // cyan
    if (msg.find("[WARN]") != std::string::npos ||
        msg.find("[DRY-RUN]") != std::string::npos ||
        msg.find("[SKIP]") != std::string::npos ||
        msg.find("[AUDIT]") != std::string::npos)
        return 0x0E; // yellow
    if (msg.find("[ERROR]") != std::string::npos ||
        msg.find("[FAIL]") != std::string::npos ||
        msg.find("[CONFIG-ERROR]") != std::string::npos)
        return 0x0C; // red
    if (msg.find("[SESSION]") != std::string::npos ||
        msg.find("[BENCH]") != std::string::npos ||
        msg.find("[HISTORY]") != std::string::npos)
        return 0x0D; // magenta
    return 0x07;
}

static void print_divider(char c = '-', int len = 58) {
    con_col(0x08);
    std::string line(len, c);
    std::cout << line << "\n";
    con_reset();
}

static void print_section(const std::string& title) {
    print_divider('=');
    con_col(0x0F);
    int pad = (58 - (int)title.size()) / 2;
    if (pad < 0) pad = 0;
    std::string spaces(pad, ' ');
    std::cout << spaces << title << "\n";
    con_reset();
    print_divider('=');
}

static void print_kv(const std::string& key, const std::string& val,
    WORD val_color = 0x0F)
{
    con_col(0x08);
    std::string kline = key + ": ";
    std::cout << kline;
    con_col(val_color);
    std::cout << val << "\n";
    con_reset();
}

void print_dashboard(const std::string& mode,
    int game_count,
    bool detection_on,
    bool dry_run)
{
    std::string title = "Optimizer v" + display_version(VERSION);
    print_section(title);
    WORD mc = (mode == "aggressive") ? 0x0C : (mode == "safe") ? 0x0E : 0x0A;
    print_kv("Mode", mode, mc);
    print_kv("Games", std::to_string(game_count) + " loaded", 0x0F);
    print_kv("Detection", detection_on ? "ON" : "OFF", detection_on ? 0x0A : 0x08);
    if (dry_run) {
        con_col(0x0E);
        std::cout << "[DRY-RUN MODE ACTIVE - no changes will be applied]\n";
        con_reset();
    }
    print_divider();
    con_col(0x08);
    std::cout << "Waiting for a game to launch...\n";
    std::cout << "Type 'help' to see all commands.\n";
    con_reset();
    std::cout << "\n";
}

void print_game_start_banner(const std::string& game,
    const std::string& mode)
{
    std::cout << "\n";
    print_divider('=');
    con_col(0x0F);
    std::cout << "Game Detected\n";
    con_reset();
    print_kv("Game", game, 0x0F);
    WORD mc = (mode == "aggressive") ? 0x0C : (mode == "safe") ? 0x0E : 0x0A;
    print_kv("Mode", mode, mc);
    print_divider('=');
    std::cout << "\n";
}

void print_game_end_banner(const std::string& game, int duration_secs)
{
    std::cout << "\n";
    print_divider('-');
    con_col(0x08);
    int h = duration_secs / 3600;
    int m = (duration_secs % 3600) / 60;
    int s = duration_secs % 60;
    char tbuf[32] = {};
    _snprintf_s(tbuf, sizeof(tbuf), _TRUNCATE, "%02d:%02d:%02d", h, m, s);
    std::cout << "Session ended: " << game << "  (" << tbuf << ")\n";
    std::cout << "Restoring settings...\n";
    con_reset();
    print_divider('-');
    std::cout << "\n";
}

void prompt_view_mode() {
    // The console sits hidden behind the UI now, so there's nobody to ask.
    // Debug mode logs every message, which is what the UI's Output page shows
    // (the old clean/debug choice was only a console presentation style).
    g_view_mode.store(VIEW_DEBUG);
}

// LOGGING  (named log_msg to avoid collision with <cmath> log)
// ============================================================

std::string timestamp()
{
    char buf[32];
    time_t t = time(nullptr);
    tm tm_info{};
    localtime_s(&tm_info, &t);
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm_info);
    return buf;
}

// ============================================================
// UI OUTPUT + INPUT PLUMBING
// The console is hidden now. The UI's Output page shows what used to be
// printed there, and its command box feeds the commands (and the prompts
// inside them) that used to be typed there.
// ============================================================

bool console_visible()
{
    return g_console_hwnd && IsWindowVisible(g_console_hwnd);
}
std::mutex           g_ring_mutex;
std::deque<RingLine> g_ring;
static uint64_t             g_ring_seq = 0;
static const size_t         RING_MAX = 2000;

void ring_push(const std::string& text)
{
    if (text.empty()) return;
    char tbuf[16];
    time_t t = time(nullptr);
    tm tmv{};
    localtime_s(&tmv, &t);
    strftime(tbuf, sizeof(tbuf), "%H:%M:%S", &tmv);
    std::lock_guard<std::mutex> lk(g_ring_mutex);
    g_ring.push_back({ ++g_ring_seq, tbuf, text });
    if (g_ring.size() > RING_MAX) g_ring.pop_front();
}

// Sits under std::cout: help text, prompts and banners reach the ring, and
// still reach the console whenever someone has it open.
class UiTeeBuf : public std::streambuf {
public:
    explicit UiTeeBuf(std::streambuf* console) : m_console(console) {}
protected:
    int_type overflow(int_type ch) override
    {
        if (traits_type::eq_int_type(ch, traits_type::eof())) return traits_type::not_eof(ch);
        const char c = traits_type::to_char_type(ch);
        if (m_console && console_visible()) m_console->sputc(c);
        std::lock_guard<std::mutex> lk(m_mutex);
        if (c == '\n') flush_line();
        else if (c != '\r') m_line.push_back(c);
        return ch;
    }
    std::streamsize xsputn(const char* s, std::streamsize n) override
    {
        for (std::streamsize i = 0; i < n; ++i) overflow(traits_type::to_int_type(s[i]));
        return n;
    }
    int sync() override
    {
        if (m_console) m_console->pubsync();
        std::lock_guard<std::mutex> lk(m_mutex);
        if (!m_line.empty()) flush_line();   // a prompt that ends without a newline
        return 0;
    }
private:
    void flush_line()
    {
        // Console dividers ("=====", "+-----+") are decoration, not output
        bool divider = m_line.size() > 3 &&
            m_line.find_first_not_of(" =-+|") == std::string::npos;
        if (!divider) ring_push(m_line);
        m_line.clear();
    }
    std::streambuf* m_console;
    std::string     m_line;
    std::mutex      m_mutex;
};

static std::ostream* g_con_out = &std::cout;   // the real console, bypassing the tee

void install_output_tee()
{
    static std::ostream real_console(std::cout.rdbuf());
    static UiTeeBuf tee(std::cout.rdbuf());
    g_con_out = &real_console;
    std::cout.rdbuf(&tee);
}

// One input queue, fed by the UI's command box (and the console's stdin if it
// is ever opened). Commands and the prompts inside them all read from it.
static std::mutex              g_input_mutex;
static std::condition_variable g_input_cv;
static std::deque<std::string> g_input_queue;

void input_push(const std::string& line)
{
    { std::lock_guard<std::mutex> lk(g_input_mutex); g_input_queue.push_back(line); }
    g_input_cv.notify_one();
}

bool input_getline(std::string& out)
{
    std::cout.flush();   // publish a pending prompt before waiting for its answer
    std::unique_lock<std::mutex> lk(g_input_mutex);
    while (g_input_queue.empty()) {
        if (!g_running.load()) return false;
        g_input_cv.wait_for(lk, std::chrono::milliseconds(500));
    }
    out = std::move(g_input_queue.front());
    g_input_queue.pop_front();
    return true;
}

void log_msg(const std::string& msg)
{
    std::string line = "[" + timestamp() + "] " + msg;
    ring_push(msg);

    if (!g_console_muted.load() && console_visible()) {
        if (is_clean()) {
            // Clean mode: color coded, no timestamp on console
            WORD col = prefix_color(msg);
            con_col(col);
            *g_con_out << msg << "\n";
            con_reset();
        }
        else {
            // Debug mode: raw timestamped output
            *g_con_out << line << "\n";
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(static_cast<int>(UI_DELAY_MS)));
    }

    // Always write full timestamped line to log file regardless of mode
    std::lock_guard<std::mutex> lk(g_log_mutex);
    if (g_log_file.is_open()) {
        // Every line goes to disk at once: when the PC freezes or the app crashes, the last
        // lines are the ones that matter (until 3.2 it flushed every 10th, and a freeze right
        // after a session lost the end of its restore). A session writes ~150 lines, so it's free.
        g_log_file << line << "\n";
        g_log_file.flush();
    }
}

void close_log()
{
    std::lock_guard<std::mutex> lk(g_log_mutex);
    if (g_log_file.is_open()) {
        g_log_file.flush();  // ensure all buffered writes are flushed
        g_log_file.close();
    }
}

// ============================================================
// CONSOLE
// ============================================================

void hide_console()
{
    if (g_console_hwnd)
        ShowWindow(g_console_hwnd, SW_HIDE);
}

// ============================================================
// CONSOLE COLOR / THEME
// ============================================================

// ============================================================
// CONSOLE COLOR / THEME (hex-based, themes.json driven)
// ============================================================

// Converts #RRGGBB hex string to COLORREF
static COLORREF hex_to_colorref(const std::string& hex)
{
    // Strip leading #
    std::string h = hex;
    if (!h.empty() && h[0] == '#') h = h.substr(1);
    if (h.size() != 6) return RGB(255, 255, 255);
    unsigned int r = 0, g = 0, b = 0;
    (void)std::sscanf(h.c_str(), "%02x%02x%02x", &r, &g, &b);
    return RGB(r, g, b);
}

// Sets a specific console palette slot to a COLORREF
static void set_console_palette_entry(HANDLE hcon, int index, COLORREF color)
{
    CONSOLE_SCREEN_BUFFER_INFOEX info{};
    info.cbSize = sizeof(info);
    if (!GetConsoleScreenBufferInfoEx(hcon, &info)) return;
    info.ColorTable[index] = color;
    // Prevent window resize on SetConsoleScreenBufferInfoEx
    info.srWindow.Right++;
    info.srWindow.Bottom++;
    (void)SetConsoleScreenBufferInfoEx(hcon, &info);
}

struct HexTheme {
    std::string normal;    // #RRGGBB - main text color
    std::string highlight; // #RRGGBB - bright/accent
    std::string warning;   // #RRGGBB - warnings
    std::string error_col; // #RRGGBB - errors
    std::string background;// #RRGGBB - background
};

// Built-in themes as hex
static const std::map<std::string, HexTheme> BUILTIN_THEMES = {
    { "default", { "#C0C0C0", "#FFFFFF", "#FFFF00", "#FF4444", "#0C0C0C" } },
    { "green",   { "#00FF00", "#00FFCC", "#FFFF00", "#FF4444", "#0C0C0C" } },
    { "cyan",    { "#00CCFF", "#FFFFFF", "#FFFF00", "#FF4444", "#0C0C0C" } },
    { "amber",   { "#FFB300", "#FFD700", "#FF6600", "#FF2200", "#0C0C0C" } },
    { "red",     { "#FF4444", "#FF8888", "#FFAA00", "#FF0000", "#0C0C0C" } },
    { "white",   { "#FFFFFF", "#FFFFFF", "#FFFF00", "#FF4444", "#0C0C0C" } },
    { "purple",  { "#CC88FF", "#FFFFFF", "#FFFF00", "#FF4444", "#0C0C0C" } },
    { "matrix",  { "#00FF41", "#FFFFFF", "#FFFF00", "#FF0000", "#000000" } },
    { "ocean",   { "#4FC3F7", "#B3E5FC", "#FFD54F", "#EF5350", "#001B2E" } },
    { "rose",    { "#F48FB1", "#FFFFFF", "#FFD54F", "#EF5350", "#1A0010" } },
};

static std::map<std::string, HexTheme> g_all_themes; // builtin + user themes
static std::string g_current_theme = "default";

static json make_default_themes()
{
    json j;
    // Write all builtins as examples so user can see the format
    for (auto& kv : BUILTIN_THEMES) {
        j[kv.first]["normal"] = kv.second.normal;
        j[kv.first]["highlight"] = kv.second.highlight;
        j[kv.first]["warning"] = kv.second.warning;
        j[kv.first]["error"] = kv.second.error_col;
        j[kv.first]["background"] = kv.second.background;
    }
    return j;
}

static void load_themes()
{
    // Start with builtins
    g_all_themes.clear();
    for (auto& kv : BUILTIN_THEMES)
        g_all_themes[kv.first] = kv.second;

    // Create themes.json if it doesn't exist
    if (!fs::exists(THEMES_FILE))
        save_json_file(THEMES_FILE, make_default_themes());

    // Load and merge user themes (user can override builtins or add new ones)
    json j = load_json_file(THEMES_FILE, json::object());
    for (auto it = j.begin(); it != j.end(); ++it) {
        HexTheme t;
        t.normal = it.value().value("normal", "#C0C0C0");
        t.highlight = it.value().value("highlight", "#FFFFFF");
        t.warning = it.value().value("warning", "#FFFF00");
        t.error_col = it.value().value("error", "#FF4444");
        t.background = it.value().value("background", "#0C0C0C");
        g_all_themes[it.key()] = t;
    }
}

void apply_console_color(const std::string& theme_name)
{
    auto it = g_all_themes.find(theme_name);
    if (it == g_all_themes.end()) {
        std::string names;
        for (auto& kv : g_all_themes) names += kv.first + " ";
        log_msg("[COLOR] Unknown theme: " + theme_name + ". Available: " + names);
        return;
    }

    HANDLE hcon = GetStdHandle(STD_OUTPUT_HANDLE);
    auto& t = it->second;

    // Set palette slots:
    // Slot 7  = normal text (FOREGROUND_RED|GREEN|BLUE)
    // Slot 15 = bright text (FOREGROUND_INTENSITY)
    // Slot 6  = warning (yellow slot)
    // Slot 4  = error (red slot)
    // Slot 0  = background
    set_console_palette_entry(hcon, 7, hex_to_colorref(t.normal));
    set_console_palette_entry(hcon, 15, hex_to_colorref(t.highlight));
    set_console_palette_entry(hcon, 14, hex_to_colorref(t.warning));
    set_console_palette_entry(hcon, 12, hex_to_colorref(t.error_col));
    set_console_palette_entry(hcon, 0, hex_to_colorref(t.background));

    // Set text attribute to normal slot
    SetConsoleTextAttribute(hcon, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);

    g_current_theme = theme_name;
    log_msg("[COLOR] Theme set to: " + theme_name +
        " (normal: " + t.normal + " bg: " + t.background + ")");
}

static void load_saved_theme()
{
    // Console colors are for the hidden legacy console only. ui.theme is the window's
    // theme ("Mint", "Custom"...), not a console theme, so it isn't read here any more
    // (that logged "Unknown theme: Custom" on every start).
    load_themes();
}

// The `color` command lasts for this session. It used to save into ui.theme, which is
// the window's theme, and the window saves its whole "ui" block, so there's nowhere safe
// to keep it.
void save_theme(const std::string&) {}

void list_themes()
{
    log_msg("[COLOR] Available themes:");
    for (auto& kv : g_all_themes) {
        std::string marker = (kv.first == g_current_theme) ? " <- active" : "";
        log_msg("  " + kv.first + "  (normal: " + kv.second.normal +
            ", bg: " + kv.second.background + ")" + marker);
    }
    log_msg("[COLOR] Edit themes.json to add custom themes using #RRGGBB hex colors.");
}

// ============================================================
// TAIL LOG
// ============================================================

void tail_log(int n_lines)
{
    try {
        if (!fs::exists(LOG_PATH)) { log_msg("No log file yet."); return; }
        std::ifstream f(LOG_PATH);
        std::deque<std::string> lines;
        std::string line;
        while (std::getline(f, line)) {
            lines.push_back(line);
            if (static_cast<int>(lines.size()) > n_lines) lines.pop_front();
        }
        for (auto& l : lines) {
            std::cout << l << "\n";
            if (console_visible())
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(static_cast<int>(UI_DELAY_MS)));
        }
    }
    catch (...) { log_msg("Failed to read log"); }
}

// ============================================================
// PRINT COMMANDS
// ============================================================

// ============================================================
// TOAST NOTIFICATIONS  (tray balloon; respects config "notifications")
// ============================================================
void show_toast(const std::string& title, const std::string& body)
{
    if (!g_tray_hwnd) return;
    if (!get_runtime_config().value("notifications", true)) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = g_tray_hwnd;
    nid.uID = 0;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(nid.szInfoTitle, to_wide(title).c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, to_wide(body).c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// ============================================================
// LOG INIT
// ============================================================

void init_log()
{
    (void)fs::create_directories(APPDATA_DIR);
    {   // the previous run's log stays as optimizer.prev.log: after a freeze it's all there is
        std::error_code ec;
        fs::path prev = LOG_PATH;
        prev.replace_filename(L"optimizer.prev.log");
        fs::copy_file(LOG_PATH, prev, fs::copy_options::overwrite_existing, ec);
    }
    {
        std::lock_guard<std::mutex> lk(g_log_mutex);
        g_log_file.open(LOG_PATH, std::ios::out | std::ios::trunc);
    }
    log_msg("[INIT] Log started");
    write_run_state(false);
    load_saved_theme();
    load_session_history();
    load_lifetime_stats();
}
