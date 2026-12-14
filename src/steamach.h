// steamach.h - achievement lists without Steam running
//
//  ParsePage:   Steam's public achievement page (https://steamcommunity.com/achievements/<appid>?l=english)
//               carries the game's whole achievement list as JSON inside <script id="valve-ssr-data">:
//               internal name ("ACHIEVEMENT_01"), display name, description, hidden flag, both icons, and how
//               many players have each one. Part of that JSON is itself a JSON string, so every string that
//               looks like JSON is parsed too - that way small layout changes on Steam's side don't break it.
//
//  ParseRecord: the list of unlocked achievements that Steam emulators keep on disk (every format - see below)
#pragma once
#include <string>
#include <vector>
#include <map>
#include <set>
#include <cstdint>
#include <cstdlib>
#include <cctype>
#include <nlohmann/json.hpp>

namespace sa {

struct Def {
    std::string api, name, desc, icon, iconGray;
    bool hidden = false;
    float rarity = -1;     // % of players (-1 = unknown)
    std::string key;       // Steam's internal number (links the rarity)
};

struct Rec {
    bool unlocked = false;
    int64_t at = 0;        // unix time (0 = unknown)
    double cur = 0, max = 0;
};

inline std::string Lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

inline void WalkPage(const nlohmann::json& v, int depth, std::vector<Def>& defs, std::set<std::string>& seen, std::map<std::string, float>& pct) {
    if (depth > 48) return;
    if (v.is_string()) {
        const std::string& s = v.get_ref<const std::string&>();
        if (s.size() < 40) return;
        size_t i = s.find_first_not_of(" \t\r\n");
        if (i == std::string::npos || (s[i] != '{' && s[i] != '[')) return;
        nlohmann::json inner = nlohmann::json::parse(s, nullptr, false);
        if (!inner.is_discarded()) WalkPage(inner, depth + 1, defs, seen, pct);
        return;
    }
    if (v.is_array()) { for (auto& x : v) WalkPage(x, depth + 1, defs, seen, pct); return; }
    if (!v.is_object()) return;
    auto an = v.find("api_name");
    if (an != v.end() && an->is_string()) {
        Def d;
        d.api = an->get<std::string>();
        auto str = [&](const char* k) { auto it = v.find(k); return (it != v.end() && it->is_string()) ? it->get<std::string>() : std::string(); };
        d.name = str("name"); d.desc = str("description");
        d.icon = str("icon_achieved"); d.iconGray = str("icon_unachieved");
        auto h = v.find("hidden"); d.hidden = h != v.end() && ((h->is_boolean() && h->get<bool>()) || (h->is_number() && h->get<double>() != 0));
        auto k = v.find("internal_key");
        if (k != v.end()) d.key = k->is_number() ? std::to_string(k->get<long long>()) : (k->is_string() ? k->get<std::string>() : std::string());
        if (d.name.empty()) d.name = d.api;
        if (!d.api.empty() && seen.insert(d.api).second) defs.push_back(d);
        return;
    }
    auto p = v.find("percentages");
    if (p != v.end() && p->is_object())
        for (auto it = p->begin(); it != p->end(); ++it)
            if (it.value().is_number()) pct[it.key()] = it.value().get<float>();
    for (auto it = v.begin(); it != v.end(); ++it) WalkPage(it.value(), depth + 1, defs, seen, pct);
}

// true when at least one achievement was found
inline bool ParsePage(const std::string& html, std::vector<Def>& out, std::string& err) {
    out.clear();
    size_t at = html.find("valve-ssr-data");
    if (at == std::string::npos) { err = "the page had no achievement data"; return false; }
    size_t open = html.find('>', at);
    size_t close = open == std::string::npos ? open : html.find("</script>", open);
    if (close == std::string::npos) { err = "the page was cut off"; return false; }
    nlohmann::json top = nlohmann::json::parse(html.begin() + open + 1, html.begin() + close, nullptr, false);
    if (top.is_discarded()) { err = "couldn't read the page's data"; return false; }
    std::set<std::string> seen; std::map<std::string, float> pct;
    WalkPage(top, 0, out, seen, pct);
    for (auto& d : out) { auto it = pct.find(d.key); if (it != pct.end()) d.rarity = it->second; }
    if (out.empty()) { err = "this game has no achievements on Steam"; return false; }
    return true;
}

// The cached copy ANTI OCD keeps (art\achievements\<appid>\schema.json)
inline nlohmann::json DefsToJson(const std::vector<Def>& defs) {
    nlohmann::json a = nlohmann::json::array();
    for (auto& d : defs) a.push_back({{"api", d.api}, {"name", d.name}, {"desc", d.desc}, {"icon", d.icon}, {"iconGray", d.iconGray}, {"hidden", d.hidden}, {"rarity", d.rarity}});
    return {{"v", 1}, {"achievements", a}};
}
inline bool DefsFromJson(const std::string& text, std::vector<Def>& out) {
    out.clear();
    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object() || !j.contains("achievements") || !j["achievements"].is_array()) return false;
    for (auto& x : j["achievements"]) {
        if (!x.is_object()) continue;
        Def d; d.api = x.value("api", std::string()); d.name = x.value("name", d.api); d.desc = x.value("desc", std::string());
        d.icon = x.value("icon", std::string()); d.iconGray = x.value("iconGray", std::string());
        d.hidden = x.value("hidden", false); d.rarity = x.value("rarity", -1.0f);
        if (!d.api.empty()) out.push_back(d);
    }
    return !out.empty();
}

// ------------------------------------------------------------ the record files Steam emulators keep
// Every format Achievement Watcher (xan105, LGPL-3.0) and Achievements (PSerban93, MIT) read - written fresh here
// from what those projects document; no code taken from them:
//   GSE / Goldberg / EMPRESS   achievements.json  {"API": {"earned": true, "earned_time": 1700000000, "progress": 1, "max_progress": 5}}
//                              (also arrays [{"name": "API", "achieved": 1, ...}] and other key spellings)
//   CODEX / RUNE / generic     achievements.ini   [API] Achieved=1  UnlockTime=1700000000  CurProgress=1  MaxProgress=5
//   RLD! (Reloaded)            [API] State=01000000  Time=8b5f6865  CurProgress=..  MaxProgress=..   (hex, little-endian uint32)
//   Hoodlum / DARKSiDERS       [Achievements] API=1   [AchievementsUnlockTimes] API=1700000000
//   3DM                        [State] API=0101       [Time] API=8b5f6865 (hex LE)
//   ALI213-style               [ACHIEVE_DATA] API=1
//   Tenoke                     user_stats.ini  [ACHIEVEMENTS] "API" = {unlocked = true, time = 1700000000}
//   CreamAPI                   CreamAPI.Achievements.cfg  [API] achieved=1  unlocktime=1700000  (cut to 7 digits - x1000)
//   SmartSteamEmu              stats.bin  int32 count, then 24-byte entries: CRC32(api) | ? | unlock time | ... | state
//                              -> keys "#crc:xxxxxxxx", matched to Steam's list by CRC32 of each api name
// Shared rules (both projects): a time in milliseconds is turned into seconds; progress at its maximum counts as
// unlocked; [SteamAchievements] / [Steam] / [Steam64] / [Stats] are bookkeeping, not achievements.

inline bool Truthy(const std::string& v) {
    std::string s = Lower(v);
    while (!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    size_t i = s.find_first_not_of(" \t\""); if (i == std::string::npos) return false; s = s.substr(i);
    while (!s.empty() && (s.back() == '"' || s.back() == ',')) s.pop_back();
    if (s == "true" || s == "yes") return true;
    return atof(s.c_str()) != 0;
}
inline int64_t NormTime(double t) {
    if (!(t > 0)) return 0;
    if (t > 1e11) t /= 1000.0;                 // milliseconds
    return (int64_t)t;
}
// "8b5f6865" -> little-endian uint32 (RLD! / 3DM write their numbers like this)
inline bool HexLE32(const std::string& raw, uint32_t& out) {
    std::string h;
    for (char c : raw) if (isxdigit((unsigned char)c)) h += c; else if (!isspace((unsigned char)c) && c != '"') return false;
    if (h.size() < 8) return false;
    uint32_t v = 0;
    for (int b = 3; b >= 0; b--) v = (v << 8) | (uint32_t)strtoul(h.substr(b * 2, 2).c_str(), nullptr, 16);
    out = v; return true;
}
inline std::string Utf16ToUtf8(const std::string& in, bool bigEndian) {
    std::string o;
    for (size_t i = 0; i + 1 < in.size(); i += 2) {
        uint32_t c = bigEndian ? ((unsigned char)in[i] << 8 | (unsigned char)in[i + 1]) : ((unsigned char)in[i + 1] << 8 | (unsigned char)in[i]);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < in.size()) {
            uint32_t d = bigEndian ? ((unsigned char)in[i + 2] << 8 | (unsigned char)in[i + 3]) : ((unsigned char)in[i + 3] << 8 | (unsigned char)in[i + 2]);
            c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i += 2;
        }
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | (c >> 6 & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
        else { o += (char)(0xF0 | c >> 18); o += (char)(0x80 | (c >> 12 & 0x3F)); o += (char)(0x80 | (c >> 6 & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
    }
    return o;
}
inline void Finish(Rec& r) {
    if (!r.unlocked && r.max > 0 && r.cur >= r.max) r.unlocked = true;      // progress full = unlocked (CODEX Gears 5 & co.)
    if (!r.unlocked) r.at = 0;
}

// SmartSteamEmu's binary stats.bin
inline bool ParseSseBin(const std::string& b, std::map<std::string, Rec>& out) {
    if (b.size() < 4) return false;
    auto u32 = [&](size_t o) { return (uint32_t)(unsigned char)b[o] | (uint32_t)(unsigned char)b[o + 1] << 8 | (uint32_t)(unsigned char)b[o + 2] << 16 | (uint32_t)(unsigned char)b[o + 3] << 24; };
    uint32_t n = u32(0);
    if ((size_t)n * 24 + 4 != b.size()) return false;
    for (uint32_t i = 0; i < n; i++) {
        size_t o = 4 + (size_t)i * 24;
        int32_t state = (int32_t)u32(o + 20);
        if (state > 1 || state < 0) continue;              // a stat, not an achievement
        char k[24]; snprintf(k, sizeof(k), "#crc:%08x", u32(o));
        Rec r; r.unlocked = state == 1; r.at = NormTime((double)(int32_t)u32(o + 8)); Finish(r);
        out[k] = r;
    }
    return true;
}

inline bool ParseRecordJson(const nlohmann::json& j, std::map<std::string, Rec>& out) {
    auto num = [](const nlohmann::json& v) -> double {
        if (v.is_number()) return v.get<double>();
        if (v.is_boolean()) return v.get<bool>() ? 1 : 0;
        if (v.is_string()) { std::string s = Lower(v.get<std::string>()); return (s == "true" || s == "yes") ? 1 : atof(s.c_str()); }
        return 0;
    };
    // a schema (steam_settings\achievements.json: displayName, description, icon...) isn't a record
    int defs = 0, recs = 0;
    auto one = [&](std::string name, const nlohmann::json& o) {
        if (o.is_number() || o.is_boolean() || o.is_string()) {          // {"API": 1}
            if (name.empty()) return;
            Rec r; r.unlocked = num(o) != 0; Finish(r); out[name] = r; recs++; return;
        }
        if (!o.is_object()) return;
        Rec r; bool any = false, def = false;
        double t = 0;
        for (auto it = o.begin(); it != o.end(); ++it) {
            std::string k = Lower(it.key()); const auto& v = it.value();
            if (k == "earned" || k == "achieved" || k == "unlocked" || k == "unlock" || k == "haveachieved") { r.unlocked = num(v) != 0; any = true; }
            else if (k == "state") { r.unlocked = num(v) == 1; any = true; }
            else if (k == "earned_time" || k == "earnedtime" || k == "unlocktime" || k == "unlock_time" || k == "unlockedtime" ||
                     k == "haveachievedtime" || k == "havehaveachievedtime" || k == "time" || k == "timestamp") { t = num(v); any = true; }
            else if (k == "progress" || k == "curprogress") { r.cur = num(v); any = true; }
            else if (k == "max_progress" || k == "maxprogress" || k == "max") { r.max = num(v); any = true; }
            else if (k == "displayname" || k == "description" || k == "icon" || k == "icon_gray" || k == "icongray") def = true;
            if (name.empty() && (k == "name" || k == "api_name" || k == "apiname" || k == "id" || k == "achievementid") && v.is_string()) name = v.get<std::string>();
        }
        if (def && !any) { defs++; return; }
        if (name.empty() || !any) return;
        r.at = NormTime(t);
        if (!r.unlocked && r.at > 0 && !o.contains("earned") && !o.contains("achieved")) r.unlocked = true;   // only a time = unlocked then
        Finish(r);
        out[name] = r; recs++;
    };
    if (j.is_object()) for (auto it = j.begin(); it != j.end(); ++it) one(it.key(), it.value());
    else if (j.is_array()) for (auto& o : j) one(std::string(), o);
    if (recs == 0 && defs > 0) { out.clear(); return false; }
    return true;
}

// Both record kinds (and all the INI dialects above). Achievements that aren't unlocked are kept too (they can
// carry progress). fileName decides binary formats (stats.bin).
inline bool ParseRecord(const std::string& textIn, std::map<std::string, Rec>& out, const std::string& fileName = std::string()) {
    out.clear();
    if (Lower(fileName) == "stats.bin") return ParseSseBin(textIn, out);
    std::string text = textIn;
    if (text.size() >= 2 && (unsigned char)text[0] == 0xFF && (unsigned char)text[1] == 0xFE) text = Utf16ToUtf8(text.substr(2), false);
    else if (text.size() >= 2 && (unsigned char)text[0] == 0xFE && (unsigned char)text[1] == 0xFF) text = Utf16ToUtf8(text.substr(2), true);
    else if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) text = text.substr(3);
    size_t first = text.find_first_not_of(" \t\r\n");
    if (first != std::string::npos && (text[first] == '{' || text[first] == '[')) {
        nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
        if (!j.is_discarded() && (j.is_object() || j.is_array())) return ParseRecordJson(j, out);   // (an INI also starts with '[')
    }
    // INI: read every section first, then interpret
    struct Sec { std::string name; std::vector<std::pair<std::string, std::string>> kv; };
    std::vector<Sec> secs;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos); if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos); pos = nl + 1;
        while (!line.empty() && (line.back() == '\r' || isspace((unsigned char)line.back()))) line.pop_back();
        size_t s = line.find_first_not_of(" \t"); if (s == std::string::npos) continue; line = line.substr(s);
        if (line[0] == ';' || line[0] == '#') continue;
        if (line[0] == '[') { size_t e = line.find(']'); secs.push_back({e == std::string::npos ? line.substr(1) : line.substr(1, e - 1), {}}); continue; }
        if (secs.empty()) continue;
        size_t eq = line.find('='); if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        while (!k.empty() && isspace((unsigned char)k.back())) k.pop_back();
        if (k.size() >= 2 && k.front() == '"' && k.back() == '"') k = k.substr(1, k.size() - 2);
        size_t vs = v.find_first_not_of(" \t"); v = vs == std::string::npos ? std::string() : v.substr(vs);
        secs.back().kv.push_back({k, v});
    }
    if (secs.empty()) return text.find('[') != std::string::npos;
    auto find = [&](const char* n) -> const Sec* { for (auto& s : secs) if (Lower(s.name) == n) return &s; return nullptr; };
    // Hoodlum / DARKSiDERS: [Achievements] API=1 + [AchievementsUnlockTimes]; Tenoke: [ACHIEVEMENTS] "API" = {unlocked = true, time = ..}
    if (const Sec* a = find("achievements")) {
        const Sec* times = find("achievementsunlocktimes");
        bool tenoke = false;
        for (auto& [k, v] : a->kv) if (!v.empty() && v[0] == '{') tenoke = true;
        for (auto& [k, v] : a->kv) {
            Rec r;
            if (tenoke) {
                std::string in = v.substr(1, v.find('}') == std::string::npos ? std::string::npos : v.find('}') - 1);
                size_t p0 = 0;
                while (p0 <= in.size()) {
                    size_t c = in.find(',', p0); if (c == std::string::npos) c = in.size();
                    std::string part = in.substr(p0, c - p0); p0 = c + 1;
                    size_t e = part.find('='); if (e == std::string::npos) continue;
                    std::string pk = Lower(part.substr(0, e)), pv = part.substr(e + 1);
                    pk.erase(0, pk.find_first_not_of(" \t")); while (!pk.empty() && isspace((unsigned char)pk.back())) pk.pop_back();
                    if (pk == "unlocked") r.unlocked = Truthy(pv);
                    else if (pk == "time") r.at = NormTime(atof(pv.c_str()));
                    else if (pk == "progress" || pk == "value") r.cur = atof(pv.c_str());
                    if (c >= in.size()) break;
                }
            } else {
                r.unlocked = Truthy(v);
                if (times) for (auto& [tk, tv] : times->kv) if (tk == k) r.at = NormTime(atof(tv.c_str()));
            }
            Finish(r); out[k] = r;
        }
        return true;
    }
    // 3DM: [State] API=0101 + [Time] API=<hex LE>
    if (const Sec* st = find("state")) {
        const Sec* tm = find("time");
        for (auto& [k, v] : st->kv) {
            Rec r; std::string vv = Lower(v);
            r.unlocked = vv.rfind("0101", 0) == 0 || vv == "1";
            if (tm) for (auto& [tk, tv] : tm->kv) if (tk == k) { uint32_t u; if (HexLE32(tv, u)) r.at = NormTime(u); }
            Finish(r); out[k] = r;
        }
        return true;
    }
    // ALI213-style: [ACHIEVE_DATA] API=1
    if (const Sec* ad = find("achieve_data")) {
        for (auto& [k, v] : ad->kv) {
            if (Lower(k) == "count") continue;
            Rec r; r.unlocked = Truthy(v); Finish(r); out[k] = r;
        }
        return true;
    }
    // One section per achievement (CODEX, RUNE, RLD!, CreamAPI, Online-Fix, SKIDROW, ...)
    for (auto& sec : secs) {
        std::string ln = Lower(sec.name);
        if (ln == "steamachievements" || ln == "steam" || ln == "steam64" || ln == "stats" || ln.empty()) continue;
        bool type2 = false, type1 = false;
        for (auto& [k, v] : sec.kv) {
            std::string lk = Lower(k);
            if (lk == "achieved" || lk == "earned" || lk == "unlocked" || lk == "unlock" || lk == "haveachieved" || lk == "unlocktime" || lk == "unlockedtime") type2 = true;
            if (lk == "state" || lk == "time" || lk == "curprogress" || lk == "maxprogress") type1 = true;
        }
        if (!type2 && !type1) continue;
        bool hex = !type2;              // RLD!: no Achieved key, numbers written as little-endian hex
        Rec r; double t = 0;
        auto numOf = [&](const std::string& v) -> double {
            uint32_t u;
            if (hex && HexLE32(v, u)) return u;
            return atof(v.c_str());
        };
        for (auto& [k, v] : sec.kv) {
            std::string lk = Lower(k);
            if (lk == "achieved" || lk == "earned" || lk == "unlocked" || lk == "unlock" || lk == "haveachieved") r.unlocked = Truthy(v);
            else if (lk == "state") { if (numOf(v) > 0) r.unlocked = true; }
            else if (lk == "unlocktime" || lk == "unlockedtime" || lk == "earned_time" || lk == "haveachievedtime" || lk == "havehaveachievedtime" || lk == "time" || lk == "timestamp") {
                std::string d; for (char c : v) if (isdigit((unsigned char)c)) d += c;
                t = numOf(v);
                if (!hex && d.size() == 7 && v.find_first_not_of("0123456789 \t") == std::string::npos) t *= 1000;     // CreamAPI cuts it to 7 digits
            }
            else if (lk == "curprogress" || lk == "progress") r.cur = numOf(v);
            else if (lk == "maxprogress" || lk == "max_progress" || lk == "max") r.max = numOf(v);
        }
        r.at = NormTime(t);
        Finish(r);
        out[sec.name] = r;
    }
    return true;
}

} // namespace sa
