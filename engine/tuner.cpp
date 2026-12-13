// tuner.cpp: The preset auto-tuner ("Find my best preset"): plays sessions on each candidate preset and keeps the best.
#include "pch.h"
#include "engine.h"

// ============================================================
// PRESET AUTO-TUNER  ("Find my best preset")
// ============================================================
// Plays a game's next sessions on each candidate preset in turn, measures them with
// the frame tracer, and once every candidate has enough measured play, makes the one
// with the best 1% lows (average FPS breaks ties) that game's preset. The state lives
// in the game's games.json entry under "tune"; nothing is applied outside a session.
static const int TUNE_MIN_SECONDS = 300;   // shorter sessions don't count

// The preset this session should run while tuning ("" when not tuning): the candidate
// with the fewest counted sessions, in list order.
std::string tune_next_preset(const std::string& game, const json& presets)
{
    const json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, game);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object()) return "";
    const json t = g[key].value("tune", json());
    if (!t.is_object() || t.value("state", "") != "running" || !t.contains("presets") || !t["presets"].is_array()) return "";
    const json results = t.contains("results") && t["results"].is_object() ? t["results"] : json::object();
    std::string pick;
    int least = std::numeric_limits<int>::max();
    for (auto& p : t["presets"]) {
        if (!p.is_string() || !presets.contains(p.get<std::string>())) continue;
        const std::string k = p.get<std::string>();
        const int n = results.contains(k) && results[k].is_object() ? results[k].value("n", 0) : 0;
        if (n < least) { least = n; pick = k; }
    }
    if (!pick.empty()) log_msg("[TUNE] " + game + " runs the " + preset_display_name(presets, pick) + " preset this session (finding its best preset)");
    return pick;
}

void tune_record(const std::string& game, const std::string& preset, long long secs, double avg, double low)
{
    json g = load_json_file(GAMES_FILE, json::object());
    const std::string key = games_key(g, game);
    if (!g.is_object() || !g.contains(key) || !g[key].is_object() || !g[key].contains("tune") || !g[key]["tune"].is_object()) return;
    json& t = g[key]["tune"];
    if (t.value("state", "") != "running" || !t.contains("presets") || !t["presets"].is_array()) return;
    bool candidate = false;
    for (auto& p : t["presets"]) candidate |= p.is_string() && p.get<std::string>() == preset;
    if (!candidate) return;
    if (avg <= 0) { log_msg("[TUNE] No FPS was measured this session, so it doesn't count toward tuning"); return; }
    if (secs < TUNE_MIN_SECONDS) { log_msg("[TUNE] Played under 5 minutes, so this session doesn't count toward tuning"); return; }
    if (!t.contains("results") || !t["results"].is_object()) t["results"] = json::object();
    json& r = t["results"][preset];
    if (!r.is_object()) r = json::object();
    r["n"] = r.value("n", 0) + 1;
    r["secs"] = r.value("secs", 0.0) + (double)secs;
    r["avg"] = r.value("avg", 0.0) + avg * secs;   // play-time weighted sums
    r["low"] = r.value("low", 0.0) + low * secs;
    const int need = t.value("need", 2);
    bool complete = true;
    std::string winner;
    double best_low = -1, best_avg = -1;
    for (auto& p : t["presets"]) {
        if (!p.is_string()) continue;
        const std::string k = p.get<std::string>();
        const json rr = t["results"].contains(k) && t["results"][k].is_object() ? t["results"][k] : json::object();
        if (rr.value("n", 0) < need) { complete = false; continue; }
        const double s = std::max(1.0, rr.value("secs", 1.0)), l = rr.value("low", 0.0) / s, a = rr.value("avg", 0.0) / s;
        if (l > best_low || (l == best_low && a > best_avg)) { best_low = l; best_avg = a; winner = k; }
    }
    if (complete && !winner.empty()) {
        t["state"] = "done";
        t["winner"] = winner;
        t["done_at"] = timestamp();
        g[key]["mode"] = winner;
        log_msg("[TUNE] " + game + ": " + winner + " gave the best 1% lows, so it's now this game's preset");
    }
    else log_msg("[TUNE] Session counted toward finding " + game + "'s best preset");
    save_json_file(GAMES_FILE, g);
}
