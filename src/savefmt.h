// ANTI OCD - reading game save files for save-file achievements.
//
// Parse() takes the raw bytes of a save file and returns a flat list of "path = value" pairs that rules can
// check ("player.level >= 30", "bosses.gorgon_defeated == true"). Formats:
//   - Unreal Engine .sav (GVAS), UE4 and UE5 (incl. the 5.4+ property tag format)
//   - JSON, XML, INI / "key = value" text
//   - Capcom DSSS/Lime encrypted saves (RE4 Remake etc.) - auto-decrypted when a Steam Account ID is known
//   - any of those gzip / zlib compressed, or base64 encoded
//   - anything else: binary - rules can still read numbers at byte offsets ("@0x1A:u32")
// Arrays also get "<path>.#count" (number of entries) and, for lists of true/false, "<path>.#true".
// Portable C++17 (no Windows headers) so it can be tested on its own.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <functional>
#include <nlohmann/json.hpp>
#include "miniz.h"
#include "lime_decrypt.h"

namespace sf {

// Steam Account ID used for DSSS/Lime decryption (set from main.cpp once Steam userdata path is known)
inline uint32_t g_limeAccountId = 0;                 // Steam account found on this PC (set at startup)
inline thread_local uint32_t g_limeAccountForFile = 0;   // account from the save's own path (Steam\userdata\<id>\...), if any

enum Kind { K_TEXT = 0, K_NUM = 1, K_BOOL = 2 };
struct Value {
    int kind = K_TEXT;
    double num = 0;
    std::string text;
    static Value Num(double d) { Value v; v.kind = K_NUM; v.num = d; char b[64];
        if (std::fabs(d) < 9e15 && d == std::floor(d)) snprintf(b, sizeof(b), "%lld", (long long)d); else snprintf(b, sizeof(b), "%.6g", d);
        v.text = b; return v; }
    static Value Bool(bool x) { Value v; v.kind = K_BOOL; v.num = x ? 1 : 0; v.text = x ? "true" : "false"; return v; }
    static Value Text(const std::string& s) { Value v; v.kind = K_TEXT; v.text = s; return v; }
};

struct Flat {
    std::string format;                                  // "Unreal save (UE 5.4)", "JSON", ...
    std::vector<std::pair<std::string, Value>> items;    // in file order
    std::string error;                                   // why nothing could be read (empty = ok)
    std::string raw;                                     // the bytes the values came from (for "@offset" rules)
    bool binary = false;
    const Value* Find(const std::string& key) const {
        for (auto& kv : items) if (kv.first == key) return &kv.second;
        return nullptr;
    }
};

static const size_t kMaxItems = 50000;

// ---------------------------------------------------------------------------------------------------------
// helpers
inline std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ') a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ') b--;
    return s.substr(a, b - a);
}
inline bool LooksNumber(const std::string& s, double& out) {
    if (s.empty() || s.size() > 40) return false;
    char* e = nullptr;
    out = strtod(s.c_str(), &e);
    return e && *e == 0 && std::isfinite(out);
}
inline Value Guess(const std::string& raw) {
    std::string s = Trim(raw);
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) return Value::Text(s.substr(1, s.size() - 2));
    std::string l = s; for (auto& c : l) c = (char)tolower((unsigned char)c);
    if (l == "true" || l == "yes" || l == "on") return Value::Bool(true);
    if (l == "false" || l == "no" || l == "off") return Value::Bool(false);
    double d; if (LooksNumber(s, d)) return Value::Num(d);
    return Value::Text(s);
}
inline bool Printable(const std::string& b, size_t n = 4096) {
    size_t bad = 0, m = std::min(n, b.size());
    for (size_t i = 0; i < m; i++) { unsigned char c = (unsigned char)b[i]; if (c < 9 || (c > 13 && c < 32) || c == 127) bad++; }
    return m > 0 && bad * 100 / m < 2;
}

inline bool Inflate(const std::string& in, std::string& out) {
    // gzip: skip the header, then raw deflate; zlib: as is
    const unsigned char* p = (const unsigned char*)in.data(); size_t n = in.size();
    int flags = 0;
    if (n > 18 && p[0] == 0x1f && p[1] == 0x8b) {
        size_t off = 10; int fl = p[3];
        if (fl & 4) { if (off + 2 > n) return false; off += 2 + (p[off] | (p[off + 1] << 8)); }
        if (fl & 8) { while (off < n && p[off]) off++; off++; }
        if (fl & 16) { while (off < n && p[off]) off++; off++; }
        if (fl & 2) off += 2;
        if (off >= n) return false;
        p += off; n -= off;
    } else if (n > 2 && p[0] == 0x78 && (p[1] == 0x01 || p[1] == 0x5e || p[1] == 0x9c || p[1] == 0xda)) {
        flags = TINFL_FLAG_PARSE_ZLIB_HEADER;
    } else return false;
    size_t outLen = 0;
    void* r = tinfl_decompress_mem_to_heap(p, n, &outLen, flags);
    if (!r) return false;
    if (outLen > 512u * 1024 * 1024) { mz_free(r); return false; }
    out.assign((const char*)r, outLen); mz_free(r);
    return !out.empty();
}

inline bool Base64Decode(const std::string& in, std::string& out) {
    static int T[256]; static bool init = false;
    if (!init) { for (int i = 0; i < 256; i++) T[i] = -1;
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; i++) T[(unsigned char)a[i]] = i; T['-'] = 62; T['_'] = 63; init = true; }
    out.clear(); int val = 0, bits = -8; size_t chars = 0;
    for (unsigned char c : in) {
        if (c == '=' || c == '\r' || c == '\n' || c == ' ') continue;
        if (T[c] < 0) return false;
        chars++;
        val = (val << 6) + T[c]; bits += 6;
        if (bits >= 0) { out.push_back(char((val >> bits) & 0xFF)); bits -= 8; }
    }
    return chars >= 16;
}

// ---------------------------------------------------------------------------------------------------------
// JSON
inline void FlattenJson(const nlohmann::json& j, const std::string& path, Flat& f, int depth = 0) {
    if (f.items.size() >= kMaxItems || depth > 64) return;
    auto key = [&](const std::string& k) { return path.empty() ? k : path + "." + k; };
    if (j.is_object()) {
        for (auto it = j.begin(); it != j.end(); ++it) FlattenJson(it.value(), key(it.key()), f, depth + 1);
    } else if (j.is_array()) {
        int t = 0; bool allBool = !j.empty();
        for (size_t i = 0; i < j.size(); i++) {
            if (j[i].is_boolean()) { if (j[i].get<bool>()) t++; } else allBool = false;
            FlattenJson(j[i], path + "[" + std::to_string(i) + "]", f, depth + 1);
        }
        f.items.push_back({path + ".#count", Value::Num((double)j.size())});
        if (allBool) f.items.push_back({path + ".#true", Value::Num(t)});
    } else if (j.is_boolean()) f.items.push_back({path, Value::Bool(j.get<bool>())});
    else if (j.is_number()) f.items.push_back({path, Value::Num(j.get<double>())});
    else if (j.is_string()) {
        std::string s = j.get<std::string>();
        // some games store JSON inside a JSON string
        std::string t = Trim(s);
        if (t.size() > 2 && (t[0] == '{' || t[0] == '[')) {
            auto inner = nlohmann::json::parse(t, nullptr, false);
            if (!inner.is_discarded()) { FlattenJson(inner, path, f, depth + 1); return; }
        }
        f.items.push_back({path, Value::Text(s)});
    } else if (j.is_null()) f.items.push_back({path, Value::Text("null")});
}

// ---------------------------------------------------------------------------------------------------------
// XML (tolerant: elements, attributes, text; repeated elements get [n])
inline bool ParseXml(const std::string& s, Flat& f) {
    size_t p = 0, n = s.size();
    std::vector<std::string> stack;
    std::vector<std::map<std::string, int>> seen(1);
    std::string text;
    auto here = [&]() { std::string r; for (auto& x : stack) { if (!r.empty()) r += "."; r += x; } return r; };
    auto unescape = [](std::string t) {
        const std::pair<const char*, const char*> m[] = {{"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
        for (auto& [a, b] : m) { size_t q; while ((q = t.find(a)) != std::string::npos) t.replace(q, strlen(a), b); }
        return t;
    };
    int elements = 0;
    while (p < n && f.items.size() < kMaxItems) {
        size_t lt = s.find('<', p);
        if (lt == std::string::npos) break;
        text += s.substr(p, lt - p);
        if (s.compare(lt, 4, "<!--") == 0) { size_t e = s.find("-->", lt); p = e == std::string::npos ? n : e + 3; continue; }
        if (s.compare(lt, 9, "<![CDATA[") == 0) { size_t e = s.find("]]>", lt); text += s.substr(lt + 9, (e == std::string::npos ? n : e) - lt - 9); p = e == std::string::npos ? n : e + 3; continue; }
        if (lt + 1 < n && (s[lt + 1] == '?' || s[lt + 1] == '!')) { size_t e = s.find('>', lt); p = e == std::string::npos ? n : e + 1; continue; }
        size_t gt = s.find('>', lt);
        if (gt == std::string::npos) return false;
        std::string tag = s.substr(lt + 1, gt - lt - 1);
        p = gt + 1;
        if (!tag.empty() && tag[0] == '/') {
            std::string t = Trim(text); text.clear();
            if (!t.empty() && !stack.empty()) f.items.push_back({here(), Guess(unescape(t))});
            if (!stack.empty()) { stack.pop_back(); seen.pop_back(); }
            continue;
        }
        bool selfClose = !tag.empty() && tag.back() == '/';
        if (selfClose) tag.pop_back();
        size_t sp = 0; while (sp < tag.size() && !isspace((unsigned char)tag[sp])) sp++;
        std::string name = tag.substr(0, sp);
        if (name.empty()) continue;
        elements++;
        int idx = seen.back()[name]++;
        std::string nm = idx ? name + "[" + std::to_string(idx) + "]" : name;
        stack.push_back(nm); seen.push_back({});
        text.clear();
        // attributes
        std::string rest = tag.substr(sp);
        size_t q = 0;
        while (q < rest.size()) {
            while (q < rest.size() && isspace((unsigned char)rest[q])) q++;
            size_t eq = rest.find('=', q); if (eq == std::string::npos) break;
            std::string an = Trim(rest.substr(q, eq - q));
            size_t v0 = eq + 1; while (v0 < rest.size() && isspace((unsigned char)rest[v0])) v0++;
            if (v0 >= rest.size()) break;
            char quote = rest[v0];
            if (quote != '"' && quote != '\'') break;
            size_t v1 = rest.find(quote, v0 + 1); if (v1 == std::string::npos) break;
            f.items.push_back({here() + ".@" + an, Guess(unescape(rest.substr(v0 + 1, v1 - v0 - 1)))});
            q = v1 + 1;
        }
        if (selfClose) { stack.pop_back(); seen.pop_back(); }
    }
    return elements > 0;
}

// ---------------------------------------------------------------------------------------------------------
// INI / key = value / key: value
inline bool ParseIni(const std::string& s, Flat& f) {
    std::string section; size_t p = 0; int pairs = 0, lines = 0;
    while (p < s.size() && f.items.size() < kMaxItems) {
        size_t e = s.find('\n', p); if (e == std::string::npos) e = s.size();
        std::string line = Trim(s.substr(p, e - p)); p = e + 1;
        if (line.empty() || line[0] == ';' || line[0] == '#' || line.rfind("//", 0) == 0) continue;
        lines++;
        if (line.front() == '[' && line.back() == ']') { section = Trim(line.substr(1, line.size() - 2)); continue; }
        size_t eq = line.find('=');
        size_t co = line.find(':');
        size_t sep = eq != std::string::npos ? eq : co;
        if (sep == std::string::npos || sep == 0) continue;
        std::string k = Trim(line.substr(0, sep)), v = Trim(line.substr(sep + 1));
        if (!v.empty() && v.back() == ',') v.pop_back();
        if (k.size() > 2 && (k.front() == '"' || k.front() == '[') ) { k = k.substr(1); if (!k.empty() && (k.back() == '"' || k.back() == ']')) k.pop_back(); }
        if (k.empty() || k.size() > 200) continue;
        f.items.push_back({section.empty() ? k : section + "." + k, Guess(v)});
        pairs++;
    }
    return pairs > 0 && pairs * 2 >= lines;
}

// ---------------------------------------------------------------------------------------------------------
// Unreal Engine GVAS
class Gvas {
public:
    explicit Gvas(const std::string& b) : b_(b) {}
    bool Parse(Flat& f) {
        try {
            if (b_.size() < 32 || b_.compare(0, 4, "GVAS") != 0) return false;
            p_ = 4;
            uint32_t sgv = U32();
            ue4_ = U32();
            if (sgv >= 3 && sgv != 34) ue5_ = U32();
            major_ = U16(); minor_ = U16(); U16(); U32();
            std::string branch = Str();
            if (std::make_pair(major_, minor_) >= std::make_pair(4, 12)) {
                U32(); uint32_t n = U32();
                if (n > 10000) throw 1;
                Need((size_t)n * 20); p_ += (size_t)n * 20;
            }
            std::string cls = Str();
            newTags_ = std::make_pair(major_, minor_) >= std::make_pair(5, 4);
            if (newTags_) U8();
            char fmt[64]; snprintf(fmt, sizeof(fmt), "Unreal save (UE %d.%d)", major_, minor_);
            f.format = fmt;
            f.items.push_back({"#class", Value::Text(cls)});
            Props("", b_.size(), f, 0);
            return true;
        } catch (...) {
            return !f.items.empty();      // keep what was read before the part we don't understand
        }
    }
private:
    const std::string& b_;
    size_t p_ = 0;
    int major_ = 0, minor_ = 0; uint32_t ue4_ = 0, ue5_ = 0;
    bool newTags_ = false;

    void Need(size_t n) const { if (p_ + n > b_.size() || p_ + n < p_) throw 1; }
    template <class T> T Rd() { Need(sizeof(T)); T v; memcpy(&v, b_.data() + p_, sizeof(T)); p_ += sizeof(T); return v; }
    uint8_t U8() { return Rd<uint8_t>(); }
    uint16_t U16() { return Rd<uint16_t>(); }
    uint32_t U32() { return Rd<uint32_t>(); }
    int32_t I32() { return Rd<int32_t>(); }
    std::string Str() {
        int32_t len = I32();
        if (len == 0) return {};
        if (len > 0) {
            if (len > 1 << 20) throw 1;
            Need((size_t)len); std::string s(b_.data() + p_, (size_t)len - 1); p_ += (size_t)len; return s;
        }
        if (len < -(1 << 20)) throw 1;
        size_t n = (size_t)(-(int64_t)len); Need(n * 2);
        std::string s;
        for (size_t i = 0; i + 1 < n; i++) {                       // UTF-16 -> UTF-8 (BMP only; enough for names)
            uint16_t c; memcpy(&c, b_.data() + p_ + i * 2, 2);
            if (c < 0x80) s += (char)c;
            else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
            else { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
        }
        p_ += n * 2; return s;
    }
    void Add(Flat& f, const std::string& k, const Value& v) { if (f.items.size() < kMaxItems) f.items.push_back({k, v}); }

    struct Type { std::string name; std::vector<Type> inner; };
    Type Node() {
        Type t; t.name = Str(); uint32_t n = U32();
        if (n > 64) throw 1;
        for (uint32_t i = 0; i < n; i++) t.inner.push_back(Node());
        return t;
    }
    // old format: the extra header bytes of a tag -> same Type tree as the new format
    Type OldTagType(const std::string& type) {
        Type t; t.name = type;
        if (type == "StructProperty") { Type s; s.name = Str(); t.inner.push_back(s); Need(16); p_ += 16; }
        else if (type == "ArrayProperty" || type == "SetProperty") { Type in; in.name = Str(); t.inner.push_back(in); }
        else if (type == "MapProperty") { Type k, v; k.name = Str(); v.name = Str(); t.inner.push_back(k); t.inner.push_back(v); }
        else if (type == "ByteProperty" || type == "EnumProperty") { Type e; e.name = Str(); t.inner.push_back(e); }
        return t;
    }
    static std::string StructName(const Type& t) {           // "StructProperty" node -> "Vector" / "MyStruct"
        if (t.inner.empty()) return {};
        std::string n = t.inner[0].name;
        size_t d = n.rfind('.'); if (d != std::string::npos) n = n.substr(d + 1);
        return n;
    }
    // A list of tagged properties until "None" (or until `end`)
    void Props(const std::string& path, size_t end, Flat& f, int depth) {
        if (depth > 48) throw 1;
        while (p_ < end && f.items.size() < kMaxItems) {
            std::string name = Str();
            if (name == "None" || name.empty()) return;
            Type type; uint32_t size = 0; uint32_t index = 0; bool boolVal = false, raw = false;
            if (newTags_) {
                type = Node();
                size = U32();
                uint8_t flags = U8();
                if (flags & 0x01) index = U32();
                if (flags & 0x02) { Need(16); p_ += 16; }
                if (flags & 0x04) { uint8_t ext = U8(); if (ext & 0x02) { U8(); U8(); } }
                boolVal = (flags & 0x10) != 0;
                raw = (flags & 0x08) != 0;
            } else {
                std::string tn = Str();
                size = U32(); index = U32();
                if (tn == "BoolProperty") { type.name = tn; boolVal = U8() != 0; }
                else type = OldTagType(tn);
                if (std::make_pair(major_, minor_) >= std::make_pair(4, 12)) { if (U8()) { Need(16); p_ += 16; } }
            }
            std::string key = path.empty() ? name : path + "." + name;
            if (index) key += "[" + std::to_string(index) + "]";
            size_t start = p_;
            Need(size);
            size_t stop = start + size;
            if (type.name == "BoolProperty") { Add(f, key, Value::Bool(boolVal)); p_ = stop; continue; }
            try { Value1(type, key, stop, f, depth, raw); }
            catch (...) {}
            p_ = stop;                                     // always continue right after this property
        }
    }
    // One value of a property whose bytes end at `stop`
    void Value1(const Type& t, const std::string& key, size_t stop, Flat& f, int depth, bool raw) {
        const std::string& n = t.name;
        if (n == "ArrayProperty" || n == "SetProperty") {
            if (t.inner.empty()) return;
            if (n == "SetProperty") U32();                // elements to remove
            uint32_t count = U32();
            if (count > 1000000) return;
            Add(f, key + ".#count", Value::Num(count));
            const Type& in = t.inner[0];
            if (in.name == "StructProperty") {
                Type st = in;
                if (!newTags_) {                           // inner tag: name, type, size, index, struct name, guid, hasGuid
                    Str(); Str(); U32(); U32(); st.inner.clear(); Type s; s.name = Str(); st.inner.push_back(s); Need(17); p_ += 17;
                }
                for (uint32_t i = 0; i < count && p_ < stop; i++) Struct(st, key + "[" + std::to_string(i) + "]", stop, f, depth, raw);
                return;
            }
            int t1 = 0; bool allBool = in.name == "BoolProperty";
            for (uint32_t i = 0; i < count && p_ < stop; i++) {
                Value v;
                if (!Simple(in, v)) return;
                if (allBool && v.num) t1++;
                if (count <= 4096) Add(f, key + "[" + std::to_string(i) + "]", v);
            }
            if (allBool) Add(f, key + ".#true", Value::Num(t1));
            return;
        }
        if (n == "MapProperty") {
            if (t.inner.size() < 2) return;
            U32();                                         // keys to remove
            uint32_t count = U32();
            if (count > 1000000) return;
            Add(f, key + ".#count", Value::Num(count));
            for (uint32_t i = 0; i < count && p_ < stop; i++) {
                std::string kname;
                if (t.inner[0].name == "StructProperty") {   // usually a Guid
                    std::string sn = StructName(t.inner[0]);
                    if (!sn.empty() && sn != "Guid") return;  // unknown key layout: stop here (rest is skipped)
                    Need(16); kname = Hex(16); p_ += 16;
                } else { Value kv; if (!Simple(t.inner[0], kv)) return; kname = kv.text; }
                std::string sub = key + "[" + kname + "]";
                if (t.inner[1].name == "StructProperty") Struct(t.inner[1], sub, stop, f, depth, false);
                else { Value vv; if (!Simple(t.inner[1], vv)) return; Add(f, sub, vv); }
            }
            return;
        }
        if (n == "StructProperty") { Struct(t, key, stop, f, depth, raw); return; }
        Value v;
        if (Simple(t, v)) Add(f, key, v);
    }
    std::string Hex(size_t n) const { static const char* h = "0123456789ABCDEF"; std::string s;
        for (size_t i = 0; i < n; i++) { unsigned char c = (unsigned char)b_[p_ + i]; s += h[c >> 4]; s += h[c & 15]; } return s; }
    // Structs: the well-known binary ones are read directly; others are a nested property list
    void Struct(const Type& t, const std::string& key, size_t stop, Flat& f, int depth, bool raw) {
        std::string sn = StructName(t);
        bool lwc = major_ >= 5;
        auto vec = [&](int n, bool dbl, const char* names) {
            for (int i = 0; i < n; i++) { double d = dbl ? Rd<double>() : Rd<float>(); Add(f, key + "." + names[i], Value::Num(d)); }
        };
        if (sn == "Vector" || sn == "Rotator") { vec(3, lwc, sn == "Vector" ? "XYZ" : "PYR"); return; }
        if (sn == "Vector2D") { vec(2, lwc, "XY"); return; }
        if (sn == "Vector4" || sn == "Quat" || sn == "Plane") { vec(4, lwc, "XYZW"); return; }
        if (sn == "LinearColor") { vec(4, false, "RGBA"); return; }
        if (sn == "Color") { Need(4); p_ += 4; return; }
        if (sn == "IntPoint") { Add(f, key + ".X", Value::Num(I32())); Add(f, key + ".Y", Value::Num(I32())); return; }
        if (sn == "IntVector") { for (const char* c : {".X", ".Y", ".Z"}) Add(f, key + c, Value::Num(I32())); return; }
        if (sn == "Guid") { Need(16); Add(f, key, Value::Text(Hex(16))); p_ += 16; return; }
        if (sn == "DateTime" || sn == "Timespan") {
            int64_t ticks = Rd<int64_t>();
            if (sn == "DateTime") Add(f, key, Value::Num((double)((ticks - 621355968000000000LL) / 10000000LL)));   // unix seconds
            else Add(f, key, Value::Num((double)(ticks / 10000000LL)));                                               // seconds
            return;
        }
        if (sn == "GameplayTagContainer") {
            uint32_t c = U32(); if (c > 100000) throw 1;
            Add(f, key + ".#count", Value::Num(c));
            for (uint32_t i = 0; i < c; i++) Add(f, key + "[" + std::to_string(i) + "]", Value::Text(Str()));
            return;
        }
        if (sn == "GameplayTag") { Add(f, key, Value::Text(Str())); return; }
        if (sn == "SoftObjectPath" || sn == "SoftClassPath") { Add(f, key, Value::Text(Str())); Str(); return; }
        if (raw) throw 1;                                  // natively serialized struct we don't know: skip it
        Props(key, stop, f, depth + 1);
    }
    bool Simple(const Type& t, Value& v) {
        const std::string& n = t.name;
        if (n == "IntProperty") { v = Value::Num(I32()); return true; }
        if (n == "UInt32Property") { v = Value::Num(U32()); return true; }
        if (n == "Int64Property") { v = Value::Num((double)Rd<int64_t>()); return true; }
        if (n == "UInt64Property") { v = Value::Num((double)Rd<uint64_t>()); return true; }
        if (n == "Int16Property") { v = Value::Num(Rd<int16_t>()); return true; }
        if (n == "UInt16Property") { v = Value::Num(U16()); return true; }
        if (n == "Int8Property") { v = Value::Num(Rd<int8_t>()); return true; }
        if (n == "UInt8Property") { v = Value::Num(U8()); return true; }
        if (n == "FloatProperty") { v = Value::Num(Rd<float>()); return true; }
        if (n == "DoubleProperty") { v = Value::Num(Rd<double>()); return true; }
        if (n == "BoolProperty") { v = Value::Bool(U8() != 0); return true; }
        if (n == "StrProperty" || n == "NameProperty" || n == "ObjectProperty" || n == "EnumProperty" || n == "ClassProperty") { v = Value::Text(Str()); return true; }
        if (n == "SoftObjectProperty" || n == "SoftClassProperty") { v = Value::Text(Str()); Str(); return true; }
        if (n == "ByteProperty") {
            bool isEnum = !t.inner.empty() && !t.inner[0].name.empty() && t.inner[0].name != "None";
            if (isEnum) v = Value::Text(Str()); else v = Value::Num(U8());
            return true;
        }
        if (n == "TextProperty") {
            U32(); int8_t ht = Rd<int8_t>();
            if (ht == -1) { if (U32()) v = Value::Text(Str()); else v = Value::Text(""); return true; }
            if (ht == 0) { Str(); Str(); v = Value::Text(Str()); return true; }
            return false;
        }
        return false;
    }
};


// ---------------------------------------------------------------------------------------------------------
// Trophy list written by PS4 ports / emulators (e.g. Bloodborne's PC port): "trophies.txt", one line per
// unlocked trophy: "<id> <unix time>"  ->  trophy.<id> = <unix time>
inline bool ParseTrophyList(const std::string& s, Flat& f) {
    size_t p = 0; int n = 0, lines = 0;
    while (p < s.size()) {
        size_t e = s.find('\n', p); if (e == std::string::npos) e = s.size();
        std::string line = Trim(s.substr(p, e - p)); p = e + 1;
        if (line.empty()) continue;
        lines++;
        char* x = nullptr;
        long id = strtol(line.c_str(), &x, 10);
        if (!x || (*x != ' ' && *x != '\t')) return false;
        long long t = strtoll(x, &x, 10);
        if (!x || *x || id < 0 || id > 999 || t < 0) return false;
        f.items.push_back({"trophy." + std::to_string(id), Value::Num((double)t)});
        n++;
    }
    if (!n || n != lines) { f.items.clear(); return false; }
    f.items.push_back({"trophy.#count", Value::Num(n)});
    return true;
}

// Elden Ring PC save (ER0000.sl2): a BND4 archive of 10 character slots + a profile summary. Not encrypted.
// Read per character: name, level, attributes, runes, runes earned, playtime.
inline bool ParseEldenRing(const std::string& b, Flat& f) {
    auto u32 = [&](size_t o) -> uint32_t { uint32_t v = 0; if (o + 4 <= b.size()) memcpy(&v, b.data() + o, 4); return v; };
    auto u64 = [&](size_t o) -> uint64_t { uint64_t v = 0; if (o + 8 <= b.size()) memcpy(&v, b.data() + o, 8); return v; };
    if (b.size() < 0x1000 || b.compare(0, 4, "BND4") != 0) return false;
    uint32_t n = u32(12);
    if (n < 11 || n > 64) return false;
    struct E { size_t off, size; };
    std::vector<E> ents;
    for (uint32_t i = 0; i < n; i++) { size_t h = 64 + (size_t)i * 32; ents.push_back({u32(h + 16), (size_t)u64(h + 8)}); }
    const E& prof = ents[10];
    if (prof.off + prof.size > b.size() || prof.size < 0x2000) return false;
    const char* d = b.data() + prof.off + 16;           // skip the 16-byte checksum
    size_t dsz = prof.size - 16;
    const size_t kActive = 0x1954, kSummary = 0x195E, kSummarySize = 0x24C;
    if (kSummary + 10 * kSummarySize > dsz) return false;
    f.format = "Elden Ring save";
    int chars = 0, best = -1; uint32_t bestLevel = 0;
    for (int slot = 0; slot < 10; slot++) {
        if (!d[kActive + slot]) continue;
        const char* ps = d + kSummary + slot * kSummarySize;
        std::u16string nm;
        for (int i = 0; i < 16; i++) { char16_t c; memcpy(&c, ps + i * 2, 2); if (!c) break; nm += c; }
        if (nm.empty()) continue;
        std::string name;
        for (char16_t c : nm) { if (c < 0x80) name += (char)c; else if (c < 0x800) { name += (char)(0xC0 | (c >> 6)); name += (char)(0x80 | (c & 0x3F)); } else { name += (char)(0xE0 | (c >> 12)); name += (char)(0x80 | ((c >> 6) & 0x3F)); name += (char)(0x80 | (c & 0x3F)); } }
        uint32_t level, secs, runesMem;
        memcpy(&level, ps + 0x22, 4); memcpy(&secs, ps + 0x26, 4); memcpy(&runesMem, ps + 0x2A, 4);
        std::string k = "character" + std::to_string(slot + 1) + ".";
        f.items.push_back({k + "name", Value::Text(name)});
        f.items.push_back({k + "level", Value::Num(level)});
        f.items.push_back({k + "playtimeHours", Value::Num(std::floor(secs / 36.0) / 100.0)});
        f.items.push_back({k + "runesEarned", Value::Num(runesMem)});
        // the character slot: attributes sit right before the character's name
        const E& se = ents[slot];
        if (se.off + se.size <= b.size()) {
            std::string needle((const char*)nm.data(), nm.size() * 2);
            size_t at = b.find(needle, se.off + 16);
            if (at != std::string::npos && at < se.off + se.size && at >= se.off + 16 + 0x60) {
                static const char* attr[] = {"vigor", "mind", "endurance", "strength", "dexterity", "intelligence", "faith", "arcane"};
                uint32_t sum = 0, vals[8];
                for (int i = 0; i < 8; i++) { vals[i] = u32(at - 0x60 + i * 4); sum += vals[i]; }
                if (sum >= 80 && sum - 79 == u32(at - 0x34)) {       // only if it adds up (level = attributes - 79)
                    for (int i = 0; i < 8; i++) f.items.push_back({k + attr[i], Value::Num(vals[i])});
                    f.items.push_back({k + "runesHeld", Value::Num(u32(at - 0x30))});
                }
            }
        }
        chars++;
        if (level >= bestLevel) { bestLevel = level; best = slot; }
    }
    f.items.push_back({"characters", Value::Num(chars)});
    if (best >= 0) f.items.push_back({"highestLevel", Value::Num(bestLevel)});
    // best of all characters, for achievements that don't care which character did it
    auto best1 = [&](const std::string& suffix) { double m = 0; bool any = false;
        for (auto& kv : f.items) if (kv.first.size() > suffix.size() && kv.first.compare(kv.first.size() - suffix.size(), suffix.size(), suffix) == 0 && kv.first.rfind("character", 0) == 0) { m = std::max(m, kv.second.num); any = true; }
        return any ? m : -1.0; };
    double r = best1(".runesEarned"); if (r >= 0) f.items.push_back({"mostRunesEarned", Value::Num(r)});
    double v = best1(".vigor"); if (v >= 0) f.items.push_back({"highestVigor", Value::Num(v)});
    double hi = -1;
    for (const char* a : {".mind", ".endurance", ".strength", ".dexterity", ".intelligence", ".faith", ".arcane", ".vigor"}) hi = std::max(hi, best1(a));
    if (hi >= 0) f.items.push_back({"highestAttribute", Value::Num(hi)});
    return chars > 0;
}

// ---------------------------------------------------------------------------------------------------------
// Rockstar saves (RDR2, GTA V): 00 00 00 04, then the slot title in UTF-16 - "(Autosave) To the Ends of the Earth (100.0%) - 12/13/26 14:04:31".
// The game data after it is encrypted; the title alone gives the mission and story completion.
inline bool ParseRockstarTitle(const std::string& b, Flat& f) {
    if (b.size() < 64 || b[0] != 0 || b[1] != 0 || b[2] != 0 || b[3] != 4) return false;
    std::string title;
    for (size_t i = 4; i + 1 < b.size() && i < 4 + 512; i += 2) {
        unsigned c = (unsigned char)b[i] | ((unsigned char)b[i + 1] << 8);
        if (c == 0) break;
        if (c < 0x20) return false;
        if (c < 0x80) title += (char)c;
        else if (c < 0x800) { title += (char)(0xC0 | (c >> 6)); title += (char)(0x80 | (c & 0x3F)); }
        else { title += (char)(0xE0 | (c >> 12)); title += (char)(0x80 | ((c >> 6) & 0x3F)); title += (char)(0x80 | (c & 0x3F)); }
    }
    if (title.size() < 3) return false;
    f.format = "Rockstar save (title only - the rest is encrypted)";
    f.items.push_back({"title", Guess(title)});
    std::string mission = title, saved;
    size_t dash = mission.rfind(" - ");
    if (dash != std::string::npos) { saved = mission.substr(dash + 3); mission = mission.substr(0, dash); }
    size_t pct = mission.rfind('%');
    size_t open = pct == std::string::npos ? pct : mission.rfind('(', pct);
    if (open != std::string::npos) {
        f.items.push_back({"completion", Guess(Trim(mission.substr(open + 1, pct - open - 1)))});
        mission = Trim(mission.substr(0, open));
    }
    if (mission.rfind("(Autosave)", 0) == 0) { mission = Trim(mission.substr(10)); f.items.push_back({"autosave", Guess("1")}); }
    f.items.push_back({"mission", Guess(mission)});
    if (!saved.empty()) f.items.push_back({"saved", Guess(saved)});
    return true;
}

inline Flat Parse(const std::string& bytes, int depth = 0) {
    Flat f;
    f.raw = bytes;
    if (bytes.empty()) { f.error = "The file is empty."; return f; }
    std::string un;
    if (depth < 3 && Inflate(bytes, un)) {
        Flat g = Parse(un, depth + 1);
        g.format = "compressed, " + g.format;
        return g;
    }
    if (bytes.compare(0, 4, "BND4") == 0) {
        Flat x; x.raw = bytes;
        if (ParseEldenRing(bytes, x)) return x;
    }
    { Flat x; x.raw = bytes; if (ParseRockstarTitle(bytes, x)) return x; }
    if (bytes.compare(0, 4, "GVAS") == 0) {
        Gvas gv(bytes);
        if (gv.Parse(f)) return f;
        f.items.clear();
    }
    std::string t = bytes;
    if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF) t = t.substr(3);
    if (Printable(t)) {
        std::string tt = Trim(t);
        { Flat x; x.raw = bytes; if (ParseTrophyList(tt, x)) { x.format = "Trophy list"; return x; } }
        if (!tt.empty() && (tt[0] == '{' || tt[0] == '[')) {
            auto j = nlohmann::json::parse(tt, nullptr, false);
            if (!j.is_discarded()) { f.format = "JSON"; FlattenJson(j, "", f); return f; }
        }
        if (!tt.empty() && tt[0] == '<') { Flat x; x.raw = bytes; if (ParseXml(tt, x)) { x.format = "XML"; return x; } }
        std::string dec;
        if (depth < 3 && tt.find_first_of(" \t,;{}:[]\"") == std::string::npos && Base64Decode(tt, dec)) {
            Flat g = Parse(dec, depth + 1);
            if (g.error.empty() && !g.binary) { g.format = "base64, " + g.format; return g; }
        }
        { Flat x; x.raw = bytes; if (ParseIni(t, x)) { x.format = "Text (key = value)"; return x; } }
    }
    // DSSS/Lime encrypted saves (Capcom RE Engine games) - try to decrypt if we have a Steam Account ID
    if (bytes.size() >= 16 && depth < 3) {
        uint32_t dssMagic = 0;
        memcpy(&dssMagic, bytes.data(), 4);
        if (dssMagic == 0x53535344) {   // "DSSS" little-endian
            uint32_t encType = 0;
            memcpy(&encType, bytes.data() + 8, 4);
            uint32_t acct = g_limeAccountForFile ? g_limeAccountForFile : g_limeAccountId;
            if (encType == 0x10 && acct != 0) {
                // Lime encryption - try to decrypt
                std::vector<uint8_t> raw(bytes.begin(), bytes.end());
                auto dec = lime::Decrypt(raw, acct);
                if (!dec.empty()) {
                    std::string decStr(dec.begin(), dec.end());
                    Flat g = Parse(decStr, depth + 1);
                    g.format = "DSSS/Lime decrypted, " + g.format;
                    if (g.binary) g.error = "Decrypted fine. The inside is the game's own binary format (no readable names), so make rules that read a number at a byte position, e.g. @0x1A:u32.";
                    return g;
                }
                f.format = "DSSS/Lime encrypted";
                f.binary = true;
                f.error = "This is a Capcom DSSS/Lime encrypted save file but decryption failed (wrong Steam Account ID or corrupted file).";
                return f;
            }
            // Known DSSS but unsupported encryption type
            f.format = "DSSS encrypted (type " + std::to_string(encType) + ")";
            f.binary = true;
            if (encType == 0x10)
                f.error = "This is a Capcom DSSS/Lime encrypted save, but no Steam account was found to decrypt it with.";
            else if (encType == 0x03)
                f.error = "This is a Capcom DSSS/AutoStrong encrypted save. ANTI OCD can read Lime (type 16) but not AutoStrong (type 3) yet.";
            else
                f.error = "This is a Capcom DSSS encrypted save (encryption type " + std::to_string(encType) + ") which ANTI OCD doesn't support yet.";
            return f;
        }
    }
    f.format = "Binary";
    f.binary = true;
    f.error = "This file isn't in a format ANTI OCD can read by itself (it may be encrypted or a game-specific binary format). "
              "You can still make rules that read a number at a byte position, e.g. @0x1A:u32.";
    return f;
}

// "@0x1A:u32" / "@26:i16" / "@0x10:f32" - read a number straight from the bytes
inline bool ReadOffset(const std::string& raw, const std::string& key, Value& out) {
    if (key.size() < 2 || key[0] != '@') return false;
    size_t c = key.find(':');
    std::string off = key.substr(1, c == std::string::npos ? std::string::npos : c - 1);
    std::string ty = c == std::string::npos ? "u32" : key.substr(c + 1);
    char* e = nullptr;
    unsigned long long o = strtoull(off.c_str(), &e, 0);
    if (!e || *e) return false;
    size_t sz = ty == "u8" || ty == "i8" ? 1 : ty == "u16" || ty == "i16" ? 2 : ty == "u64" || ty == "i64" || ty == "f64" ? 8 : 4;
    if (o + sz > raw.size()) return false;
    const char* p = raw.data() + o;
    double d = 0;
    if (ty == "u8") d = (uint8_t)*p; else if (ty == "i8") d = (int8_t)*p;
    else if (ty == "u16") { uint16_t v; memcpy(&v, p, 2); d = v; } else if (ty == "i16") { int16_t v; memcpy(&v, p, 2); d = v; }
    else if (ty == "i32") { int32_t v; memcpy(&v, p, 4); d = v; } else if (ty == "f32") { float v; memcpy(&v, p, 4); d = v; }
    else if (ty == "u64") { uint64_t v; memcpy(&v, p, 8); d = (double)v; } else if (ty == "i64") { int64_t v; memcpy(&v, p, 8); d = (double)v; }
    else if (ty == "f64") { double v; memcpy(&v, p, 8); d = v; }
    else { uint32_t v; memcpy(&v, p, 4); d = v; }
    out = Value::Num(d);
    return true;
}

inline bool Get(const Flat& f, const std::string& key, Value& out) {
    if (!key.empty() && key[0] == '@') return ReadOffset(f.raw, key, out);
    if (const Value* v = f.Find(key)) { out = *v; return true; }
    return false;
}

// Rule check. ops: == != >= > <= < contains exists
inline bool Check(const Flat& f, const std::string& key, const std::string& op, const std::string& target) {
    Value v;
    bool has = Get(f, key, v);
    if (op == "exists") return has;
    if (!has) return false;
    Value t = Guess(target);
    if (op == "contains") {
        std::string a = v.text, b = target;
        for (auto& c : a) c = (char)tolower((unsigned char)c);
        for (auto& c : b) c = (char)tolower((unsigned char)c);
        return a.find(b) != std::string::npos;
    }
    bool numeric = (v.kind != K_TEXT && t.kind != K_TEXT) || (v.kind == K_NUM && t.kind == K_NUM);
    if (numeric) {
        double a = v.num, b = t.num;
        if (op == "==") return std::fabs(a - b) < 1e-9; if (op == "!=") return std::fabs(a - b) >= 1e-9;
        if (op == ">=") return a >= b; if (op == ">") return a > b; if (op == "<=") return a <= b; if (op == "<") return a < b;
        return false;
    }
    std::string a = v.text, b = t.text;
    for (auto& c : a) c = (char)tolower((unsigned char)c);
    for (auto& c : b) c = (char)tolower((unsigned char)c);
    if (op == "==") return a == b; if (op == "!=") return a != b;
    double x, y;
    if (LooksNumber(a, x) && LooksNumber(b, y)) {
        if (op == ">=") return x >= y; if (op == ">") return x > y; if (op == "<=") return x <= y; if (op == "<") return x < y;
    }
    return false;
}

// What changed between two reads of the same save (for "what does this value mean?" in the inspector)
struct Change { std::string key; std::string before, after; };
inline std::vector<Change> Diff(const Flat& a, const Flat& b, size_t max = 300) {
    std::vector<Change> out;
    if (!a.binary && !b.binary) {
        std::map<std::string, const Value*> old;
        for (auto& kv : a.items) old[kv.first] = &kv.second;
        for (auto& kv : b.items) {
            auto it = old.find(kv.first);
            if (it == old.end()) out.push_back({kv.first, "(new)", kv.second.text});
            else if (it->second->text != kv.second.text) out.push_back({kv.first, it->second->text, kv.second.text});
            if (out.size() >= max) break;
        }
        return out;
    }
    // binary: 4-byte numbers that changed
    size_t n = std::min(a.raw.size(), b.raw.size()) & ~(size_t)3;
    for (size_t o = 0; o < n && out.size() < max; o += 4) {
        uint32_t x, y; memcpy(&x, a.raw.data() + o, 4); memcpy(&y, b.raw.data() + o, 4);
        if (x != y) { char k[32]; snprintf(k, sizeof(k), "@0x%zX:u32", o); out.push_back({k, std::to_string(x), std::to_string(y)}); }
    }
    return out;
}

} // namespace sf
