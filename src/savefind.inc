// ------------------------------------------------------------ finding a game's save folder by itself
// When you add a game, ANTI OCD looks for its saves in this order:
//  1. Ludusavi's manifest (github.com/mtkennerly/ludusavi-manifest, MIT; data from PCGamingWiki): where thousands
//     of PC games keep their saves. Downloaded once (~18 MB) into the data folder, refreshed weekly. The game is
//     looked up by its Steam app id, by an install-folder name in its .exe path, by name, or by its .exe's name.
//  2. Games that keep their saves in Steam's cloud: on a Steam-emulator copy those live in the emulator's folder for
//     the game (RUNE\<id>, CODEX\<id>, GSE Saves\<id>, EMPRESS\<id>\remote\<id>, ...) - and that folder also holds
//     the achievement record, so one folder covers both.
//  3. A folder named like the game in the usual places (Documents\My Games, Saved Games, AppData, ...).
//  4. If none of that finds it: after you've played, the folder the game wrote save files to while it ran is
//     suggested on its page (cracked copies often save somewhere their own, like RDR2's %APPDATA%\.1911).
// (included from main.cpp, after emu_ach.inc)

namespace sf {

struct FileRule { std::string path; bool save = false, config = false, windows = true; };
struct ManGame { std::string name; int steamId = 0; std::vector<std::string> installDirs, launches; std::vector<FileRule> files; bool steamCloud = false; std::string alias;
                 std::vector<std::pair<std::string, bool>> regs; };   // registry keys (key, tagged save)
static thread_local std::string tlReg;                   // the registry key a search found (games that save there)
struct Found { std::wstring path; std::string why; int score = 0; int64_t newest = 0; };

// ---- the manifest: kept on disk, indexed in memory (by top-level entry)
static std::mutex mx;
static bool indexed = false;
static std::mutex dlmx;                                    // one download / index at a time
static std::string text;                                  // the whole manifest (kept: blocks are parsed on demand)
struct Block { size_t at, len; };
static std::vector<Block> blocks;
static std::unordered_map<int, size_t> bySteam;            // steam id -> block
static std::unordered_map<std::string, size_t> byName, byDir;
static std::unordered_map<std::string, std::vector<size_t>> byExe;

static const std::set<std::string> kGeneric = {"game", "games", "bin", "binaries", "win64", "win32", "x64", "x86", "retail", "release", "common",
    "steamapps", "programfiles", "programfilesx86", "launcher", "client", "app", "data", "content", "build", "windows", "system32", "syswow64",
    "users", "public", "documents", "desktop", "downloads", "appdata", "local", "roaming", "start", "play", "setup", "unins000"};
static std::string Norm(const std::string& s) {           // "RESIDENT EVIL 7 biohazard™" -> "residentevil7biohazard"
    std::string o;
    for (unsigned char c : s) if (isalnum(c)) o += (char)tolower(c);
    return o;
}
static std::string YamlKey(const std::string& line, size_t indent, std::string* rest = nullptr) {
    if (line.size() <= indent) return "";
    size_t i = indent; std::string k;
    if (line[i] == '"') {
        i++;
        while (i < line.size() && line[i] != '"') { if (line[i] == '\\' && i + 1 < line.size()) { i++; k += line[i] == 'n' ? '\n' : line[i]; } else k += line[i]; i++; }
        i++;
        if (i < line.size() && line[i] == ':') i++;
    } else {
        size_t c = line.find(": ", i);
        if (c == std::string::npos) { c = line.size(); while (c > i && line[c - 1] != ':') c--; if (c == i) return ""; c--; k = line.substr(i, c - i); i = c + 1; }
        else { k = line.substr(i, c - i); i = c + 1; }
    }
    if (rest) { std::string r = i < line.size() ? line.substr(i) : std::string(); size_t s = r.find_first_not_of(' '); *rest = s == std::string::npos ? std::string() : r.substr(s); }
    return k;
}
static size_t Indent(const std::string& l) { size_t i = 0; while (i < l.size() && l[i] == ' ') i++; return i; }

static ManGame ParseBlock(size_t bi) {
    ManGame g;
    const Block& b = blocks[bi];
    std::string blk = text.substr(b.at, b.len);
    std::vector<std::string> lines;
    for (size_t p = 0; p < blk.size();) { size_t n = blk.find('\n', p); if (n == std::string::npos) n = blk.size(); std::string l = blk.substr(p, n - p); if (!l.empty() && l.back() == '\r') l.pop_back(); lines.push_back(l); p = n + 1; }
    if (lines.empty()) return g;
    g.name = YamlKey(lines[0], 0);
    std::string sec; std::string frPart;
    int fi = -1;                                   // the file rule being read
    std::vector<std::pair<bool, bool>> conds;      // its "when" items: (has os, os is windows)
    auto closeFile = [&]() {
        if (fi < 0) return;
        bool win = conds.empty();
        for (auto& [hasOs, isWin] : conds) if (!hasOs || isWin) win = true;
        g.files[fi].windows = win; fi = -1; conds.clear();
    };
    for (size_t i = 1; i < lines.size(); i++) {
        const std::string& l = lines[i];
        if (l.find_first_not_of(' ') == std::string::npos) continue;
        size_t ind = Indent(l); std::string rest;
        if (ind == 2) { closeFile(); sec = YamlKey(l, 2, &rest); if (sec == "alias") g.alias = rest.size() > 1 && rest[0] == '"' ? rest.substr(1, rest.size() - 2) : rest; continue; }
        if (sec == "files") {
            if (ind == 4) { closeFile(); g.files.push_back(FileRule()); fi = (int)g.files.size() - 1; g.files[fi].path = YamlKey(l, 4); frPart.clear(); }
            else if (fi >= 0 && ind == 6) frPart = YamlKey(l, 6);
            else if (fi >= 0 && ind >= 8) {
                std::string t = l.substr(ind);
                if (frPart == "tags") { if (t == "- save") g.files[fi].save = true; else if (t == "- config") g.files[fi].config = true; }
                else if (frPart == "when") {
                    if (t.rfind("- ", 0) == 0) { conds.push_back({false, false}); t = t.substr(2); }
                    if (!conds.empty() && t.rfind("os:", 0) == 0) { conds.back().first = true; conds.back().second = t.find("windows") != std::string::npos; }
                }
            }
        } else if (sec == "registry") {
            if (ind == 4) { g.regs.push_back({YamlKey(l, 4), false}); frPart.clear(); }
            else if (!g.regs.empty() && ind == 6) frPart = YamlKey(l, 6);
            else if (!g.regs.empty() && ind >= 8 && frPart == "tags" && l.substr(ind) == "- save") g.regs.back().second = true;
        } else if (sec == "installDir" && ind == 4) g.installDirs.push_back(YamlKey(l, 4));
        else if (sec == "launch" && ind == 4) g.launches.push_back(YamlKey(l, 4));
        else if (sec == "steam" && ind == 4) { std::string k = YamlKey(l, 4, &rest); if (k == "id") g.steamId = atoi(rest.c_str()); }
        else if (sec == "cloud" && ind == 4) { std::string k = YamlKey(l, 4, &rest); if (k == "steam" && rest == "true") g.steamCloud = true; }
    }
    closeFile();
    return g;
}

static void BuildIndex() {
    blocks.clear(); bySteam.clear(); byName.clear(); byDir.clear(); byExe.clear();
    size_t p = 0, cur = std::string::npos; std::string sec;
    auto lineAt = [&](size_t a, size_t& next) { size_t n = text.find('\n', a); if (n == std::string::npos) n = text.size(); next = n + 1; std::string l = text.substr(a, n - a); if (!l.empty() && l.back() == '\r') l.pop_back(); return l; };
    while (p < text.size()) {
        size_t next; std::string l = lineAt(p, next);
        if (!l.empty() && l[0] != ' ' && l[0] != '-' && l[0] != '#') {
            if (cur != std::string::npos) blocks.back().len = p - blocks.back().at;
            blocks.push_back({p, 0}); cur = blocks.size() - 1;
            std::string n = Norm(YamlKey(l, 0)); if (!n.empty() && !byName.count(n)) byName[n] = cur;
            sec.clear();
        } else if (cur != std::string::npos && l.size() > 2 && l[0] == ' ') {
            size_t ind = Indent(l); std::string rest;
            if (ind == 2) sec = YamlKey(l, 2, &rest);
            else if (ind == 4 && sec == "steam") { if (YamlKey(l, 4, &rest) == "id") { int id = atoi(rest.c_str()); if (id > 0 && !bySteam.count(id)) bySteam[id] = cur; } }
            else if (ind == 4 && sec == "installDir") { std::string d = Norm(YamlKey(l, 4)); if (d.size() >= 3 && !byDir.count(d)) byDir[d] = cur; }
            else if (ind == 4 && sec == "launch") {
                std::string k = YamlKey(l, 4); size_t s = k.find_last_of("/\\");
                std::string f = sa::Lower(s == std::string::npos ? k : k.substr(s + 1));
                if (f.size() > 4 && f.substr(f.size() - 4) == ".exe") byExe[f].push_back(cur);
            } else if (ind == 6 && sec == "id") {
                // steamExtra list items ("- 3950810") belong to the same game
                std::string t = l.substr(ind);
                if (t.rfind("- ", 0) == 0) { int id = atoi(t.c_str() + 2); if (id > 0 && !bySteam.count(id)) bySteam[id] = cur; }
            }
        }
        p = next;
    }
    if (cur != std::string::npos) blocks.back().len = text.size() - blocks.back().at;
}

static fs::path ManifestFile() { return DataDir() / L"cache" / L"ludusavi-manifest.yaml"; }
// Makes sure the manifest is downloaded and indexed (worker threads only - it can take a while the first time)
static bool EnsureManifest(const std::string& testBase, std::string& err) {
    std::lock_guard<std::mutex> dl(dlmx);
    {
        std::lock_guard<std::mutex> lk(mx);
        if (indexed) return true;
    }
    fs::path f = ManifestFile();
    std::error_code ec;
    bool have = fs::exists(f, ec) && fs::file_size(f, ec) > 1000000;
    bool old = have && NowUnix() - FileWriteUnix(f) > 7 * 86400;
    if (!have || old) {
        std::string url = testBase.empty() ? "https://raw.githubusercontent.com/mtkennerly/ludusavi-manifest/refs/heads/data/data/manifest.yaml"
                                           : testBase + "/ludusavi/manifest.yaml";
        auto r = HttpDo(L"GET", url, {}, "", 90000);
        if (r.status == 200 && r.body.size() > 1000000 && r.body.find("installDir") != std::string::npos) {
            fs::create_directories(f.parent_path(), ec);
            WriteFileAtomic(f, r.body);
            have = true;
        } else if (!have) { err = r.err.empty() ? "couldn't download the save-location list (" + std::to_string(r.status) + ")" : r.err; return false; }
    }
    std::string t;
    if (!ReadFileAll(f, t)) { err = "couldn't read the save-location list"; return false; }
    std::lock_guard<std::mutex> lk(mx);
    if (!indexed) { text = std::move(t); BuildIndex(); indexed = true; }
    return true;
}

// ---- turning a manifest path into folders on this PC
static std::wstring Kf(REFKNOWNFOLDERID id) { fs::path p = KnownFolder(id); return p.wstring(); }
static bool WildMatch(const wchar_t* p, const wchar_t* s) {
    if (!*p) return !*s;
    if (*p == L'*') { for (; ; s++) { if (WildMatch(p + 1, s)) return true; if (!*s) return false; } }
    if (!*s) return false;
    return (*p == L'?' || towlower(*p) == towlower(*s)) && WildMatch(p + 1, s + 1);
}
// "C:\Users\x\Documents\Rockstar Games\*\Profiles\*" -> every existing match (folders and files)
static void Glob(const std::wstring& pattern, std::vector<fs::path>& out, size_t cap = 40) {
    std::vector<std::wstring> parts; std::wstring cur;
    for (wchar_t c : pattern) { if (c == L'\\' || c == L'/') { if (!cur.empty()) parts.push_back(cur); cur.clear(); } else cur += c; }
    if (!cur.empty()) parts.push_back(cur);
    if (parts.empty()) return;
    std::vector<fs::path> level;
    size_t start = 0;
    if (parts[0].size() == 2 && parts[0][1] == L':') { level.push_back(fs::path(parts[0] + L"\\")); start = 1; }
    else if (pattern.rfind(L"\\\\", 0) == 0) return;
    else return;
    std::error_code ec;
    for (size_t i = start; i < parts.size() && !level.empty(); i++) {
        std::vector<fs::path> next;
        bool wild = parts[i].find_first_of(L"*?") != std::wstring::npos;
        bool last = i + 1 == parts.size();
        for (auto& d : level) {
            if (!wild) { fs::path x = d / parts[i]; if (fs::exists(x, ec)) next.push_back(x); continue; }
            if (!fs::is_directory(d, ec)) continue;
            for (auto& e : fs::directory_iterator(d, fs::directory_options::skip_permission_denied, ec)) {
                if (!last && !e.is_directory(ec)) continue;
                if (WildMatch(parts[i].c_str(), e.path().filename().c_str())) next.push_back(e.path());
                if (next.size() > 400) break;
            }
        }
        level.swap(next);
    }
    for (auto& p : level) { out.push_back(p); if (out.size() >= cap) break; }
}
static int64_t NewestIn(const fs::path& p, int depth = 3) {
    std::error_code ec; int64_t best = 0;
    if (fs::is_regular_file(p, ec)) return FileWriteUnix(p);
    if (!fs::is_directory(p, ec)) return 0;
    int n = 0;
    for (auto it = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it.depth() > depth) { it.disable_recursion_pending(); continue; }
        if (it->is_regular_file(ec)) { best = std::max(best, FileWriteUnix(it->path())); if (++n > 2000) break; }
    }
    return best;
}

// The emulator's own folder for a Steam app id (saves of Steam-cloud games + the achievement record)
static void EmuSaveDirs(int appid, std::vector<Found>& out) {
    if (!appid) return;
    std::wstring id = std::to_wstring(appid);
    fs::path pub = EnvPath(L"PUBLIC"); if (pub.empty()) pub = L"C:\\Users\\Public";
    fs::path app = EnvPath(L"APPDATA"), local = EnvPath(L"LOCALAPPDATA");
    std::vector<std::pair<fs::path, std::string>> c = {
        {pub / L"Documents" / L"Steam" / L"RUNE" / id, "RUNE"}, {pub / L"Documents" / L"Steam" / L"CODEX" / id, "CODEX"},
        {pub / L"Documents" / L"EMPRESS" / id, "EMPRESS"}, {pub / L"Documents" / L"OnlineFix" / id, "Online-Fix"},
        {app / L"Steam" / L"CODEX" / id, "CODEX"}, {app / L"GSE Saves" / id, "GSE"}, {app / L"Goldberg SteamEmu Saves" / id, "Goldberg"},
        {app / L"EMPRESS" / id, "EMPRESS"}, {app / L"SmartSteamEmu" / id, "SmartSteamEmu"}, {local / L"SKIDROW" / id, "SKIDROW"},
    };
    std::error_code ec;
    for (auto& [p, label] : c) {
        if (!fs::is_directory(p, ec)) continue;
        bool hasRemote = fs::is_directory(p / L"remote", ec);
        Found f; f.path = p.wstring(); f.why = label + " folder for this game" + (hasRemote ? " (its saves are in \"remote\")" : "");
        f.score = hasRemote ? 95 : 70; f.newest = NewestIn(p);
        out.push_back(f);
    }
}

struct Query { std::string name, exe; int appid = 0; std::string testBase; };

static std::wstring StripTrail(std::wstring p) { while (p.size() > 3 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back(); return p; }

static void FromEntry(const Query& q, const ManGame& g, const fs::path& exe, std::vector<Found>& out);
static void FromManifest(const Query& q, std::vector<Found>& out, std::string& note) {
    std::string err;
    if (!EnsureManifest(q.testBase, err)) { note = err; return; }
    fs::path exe = fs::path(ExpandEnv(U2W(q.exe)));
    // which entry - every way of matching, best first; the first one that has folders on this PC wins
    std::vector<std::pair<size_t, std::string>> tries;
    auto add = [&](size_t b, const std::string& how) { for (auto& t : tries) if (t.first == b) return; tries.push_back({b, how}); };
    {
        std::lock_guard<std::mutex> lk(mx);
        if (q.appid) { auto it = bySteam.find(q.appid); if (it != bySteam.end()) add(it->second, "Steam app id"); }
        for (fs::path d = exe.parent_path(); !d.empty() && d != d.parent_path(); d = d.parent_path()) {
            std::string n = Norm(W2U(d.filename().wstring()));
            if (n.size() < 4 || kGeneric.count(n)) continue;
            auto it = byDir.find(n); if (it != byDir.end()) add(it->second, "install folder");
        }
        if (!q.name.empty()) { auto it = byName.find(Norm(q.name)); if (it != byName.end()) add(it->second, "name"); }
        auto it = byExe.find(sa::Lower(W2U(exe.filename().wstring()))); if (it != byExe.end() && it->second.size() <= 2) for (size_t b : it->second) add(b, ".exe name");
    }
    if (tries.empty()) { note = "not in PCGamingWiki's save list"; return; }
    for (auto& [bi, how] : tries) {
        size_t before = out.size();
        ManGame g;
        { std::lock_guard<std::mutex> lk(mx); g = ParseBlock(bi); for (int i = 0; i < 3 && !g.alias.empty(); i++) { auto it = byName.find(Norm(g.alias)); if (it == byName.end()) break; g = ParseBlock(it->second); } }
        FromEntry(q, g, exe, out);
        if (note.empty() || out.size() > before) note = "PCGamingWiki: " + g.name + " (matched by " + how + ")";
        if (out.size() > before) return;
    }
}
static void FromEntry(const Query& q, const ManGame& g, const fs::path& exe, std::vector<Found>& out) {
    int appid = q.appid ? q.appid : g.steamId;
    // <base>: the install folder (an exe parent named like installDir), else the exe's folder
    std::wstring base = exe.parent_path().wstring(), game = g.installDirs.empty() ? U2W(g.name) : U2W(g.installDirs[0]);
    for (fs::path d = exe.parent_path(); !d.empty() && d != d.parent_path(); d = d.parent_path()) {
        bool hit = false;
        for (auto& idir : g.installDirs) if (Norm(W2U(d.filename().wstring())) == Norm(idir)) hit = true;
        if (hit) { base = d.wstring(); game = d.filename().wstring(); break; }
    }
    wchar_t user[256] = {}; DWORD ul = 256; GetUserNameW(user, &ul);
    std::vector<std::pair<std::wstring, std::wstring>> ph = {
        {L"<winAppData>", EnvPath(L"APPDATA")}, {L"<winLocalAppData>", EnvPath(L"LOCALAPPDATA")}, {L"<winLocalAppDataLow>", Kf(FOLDERID_LocalAppDataLow)},
        {L"<winDocuments>", Kf(FOLDERID_Documents)}, {L"<winPublic>", EnvPath(L"PUBLIC")}, {L"<winProgramData>", EnvPath(L"PROGRAMDATA")},
        {L"<winDir>", EnvPath(L"WINDIR")}, {L"<home>", Kf(FOLDERID_Profile)}, {L"<osUserName>", user}, {L"<storeUserId>", L"*"},
        {L"<storeGameId>", std::to_wstring(appid)}, {L"<base>", base}, {L"<game>", game},
    };
    bool steamCloud = g.steamCloud;
    // registry saves: the first key tagged "save" that exists on this PC
    for (auto& [key, save] : g.regs) {
        if (!save || !tlReg.empty()) continue;
        std::wstring k = U2W(key); std::replace(k.begin(), k.end(), L'/', L'\\');
        HKEY root = nullptr; std::wstring sub;
        if (k.rfind(L"HKEY_CURRENT_USER\\", 0) == 0) { root = HKEY_CURRENT_USER; sub = k.substr(18); }
        else if (k.rfind(L"HKEY_LOCAL_MACHINE\\", 0) == 0) { root = HKEY_LOCAL_MACHINE; sub = k.substr(19); }
        if (!root) continue;
        HKEY h;
        if (RegOpenKeyExW(root, sub.c_str(), 0, KEY_READ, &h) == ERROR_SUCCESS) { RegCloseKey(h); tlReg = W2U(k); }
    }
    for (auto& r : g.files) {
        if (!r.windows || (r.config && !r.save)) continue;
        std::wstring p = U2W(r.path);
        if (p.find(L"<root>") != std::wstring::npos) {
            // "<root>/userdata/<storeUserId>/<id>": Steam's cloud folder -> the real Steam userdata, or an emulator's folder
            if (p.find(L"/userdata/") != std::wstring::npos) {
                steamCloud = true;
                std::wstring sp;
                HKEY h; if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &h) == ERROR_SUCCESS) {
                    wchar_t b[MAX_PATH] = {}; DWORD bl = sizeof(b);
                    if (RegQueryValueExW(h, L"SteamPath", nullptr, nullptr, (BYTE*)b, &bl) == ERROR_SUCCESS) sp = b;
                    RegCloseKey(h);
                }
                if (!sp.empty()) { size_t at = p.find(L"<root>"); p.replace(at, 6, sp); } else continue;
            } else continue;
        }
        for (auto& [k, v] : ph) for (size_t at; (at = p.find(k)) != std::wstring::npos;) p.replace(at, k.size(), v);
        if (p.find(L'<') != std::wstring::npos) continue;
        std::replace(p.begin(), p.end(), L'/', L'\\');
        std::vector<fs::path> hits; Glob(p, hits);
        std::error_code ec;
        for (auto& h : hits) {
            fs::path folder = fs::is_directory(h, ec) ? h : h.parent_path();
            Found f; f.path = StripTrail(folder.wstring()); f.why = "PCGamingWiki's save location"; f.score = r.save ? 90 : 60; f.newest = NewestIn(folder);
            out.push_back(f);
        }
    }
    if (steamCloud) EmuSaveDirs(appid, out);
}

// A folder named like the game in the usual save places
static void ByName(const Query& q, int appid, std::vector<Found>& out) {
    std::set<std::string> names;
    auto take = [&](const std::string& n) { if (n.size() >= 4 && !kGeneric.count(n)) names.insert(n); };
    take(Norm(q.name));
    fs::path exe = fs::path(ExpandEnv(U2W(q.exe)));
    take(Norm(W2U(exe.stem().wstring())));
    for (fs::path d = exe.parent_path(); !d.empty() && d != d.parent_path(); d = d.parent_path()) {     // the first non-generic folder above the exe
        std::string n = Norm(W2U(d.filename().wstring()));
        if (n.size() >= 4 && !kGeneric.count(n)) { names.insert(n); break; }
    }
    if (names.empty()) return;
    std::vector<fs::path> roots;
    fs::path docs = KnownFolder(FOLDERID_Documents);
    for (auto& r : {docs / L"My Games", docs, KnownFolder(FOLDERID_SavedGames), fs::path(EnvPath(L"APPDATA")), fs::path(EnvPath(L"LOCALAPPDATA")), KnownFolder(FOLDERID_LocalAppDataLow)})
        if (!r.empty()) roots.push_back(r);
    std::error_code ec;
    auto check = [&](const fs::path& d) {
        std::string n = Norm(W2U(d.filename().wstring()));
        if (!names.count(n)) return;
        Found f; f.path = d.wstring(); f.why = "a folder named like the game"; f.score = 50; f.newest = NewestIn(d);
        if (f.newest) out.push_back(f);
    };
    for (auto& r : roots) {
        if (!fs::is_directory(r, ec)) continue;
        for (auto& e : fs::directory_iterator(r, fs::directory_options::skip_permission_denied, ec)) {
            if (!e.is_directory(ec)) continue;
            check(e.path());
            // one publisher level: AppData\<Studio>\<Game>
            if (r != docs) for (auto& e2 : fs::directory_iterator(e.path(), fs::directory_options::skip_permission_denied, ec)) if (e2.is_directory(ec)) check(e2.path());
        }
    }
    (void)appid;
}

// Everything, best first (duplicates merged)
static std::vector<Found> Find(const Query& q, std::string& note) {
    std::vector<Found> all;
    FromManifest(q, all, note);
    EmuSaveDirs(q.appid, all);
    if (all.empty()) ByName(q, q.appid, all);
    // merge the same folder, keep the best reason
    std::vector<Found> out;
    for (auto& f : all) {
        auto it = std::find_if(out.begin(), out.end(), [&](const Found& o) { return LowerW(o.path) == LowerW(f.path); });
        if (it == out.end()) out.push_back(f); else if (f.score > it->score) *it = f;
    }
    std::sort(out.begin(), out.end(), [](const Found& a, const Found& b) {
        bool ah = a.newest > 0, bh = b.newest > 0;               // folders with files first
        if (ah != bh) return ah;
        if (a.score != b.score) return a.score > b.score;
        return a.newest > b.newest;
    });
    return out;
}

} // namespace sf

// Paths are kept with %APPDATA% etc. where possible, so they still work after a restore on another PC
static std::string PortablePath(const std::wstring& p) {
    std::wstring lp = LowerW(p);
    for (const wchar_t* v : {L"LOCALAPPDATA", L"APPDATA", L"PUBLIC", L"PROGRAMDATA", L"USERPROFILE"}) {
        std::wstring e = EnvPath(v);
        if (e.empty()) continue;
        std::wstring le = LowerW(e);
        if (lp.rfind(le, 0) == 0 && (lp.size() == le.size() || lp[le.size()] == L'\\')) return "%" + W2U(v) + "%" + W2U(p.substr(e.size()));
    }
    return W2U(p);
}

// ---- running a search in the background; results come back to the main thread
struct SaveSearch { int state = 0; std::vector<sf::Found> found; std::string note, reg; };    // 0 none, 1 searching, 2 done
static std::map<std::string, SaveSearch> g_saveSearch;           // by game id
static std::mutex g_saveSearchMx;
static std::vector<std::pair<std::string, SaveSearch>> g_saveSearchDone;

static void StartSaveSearch(const Game& g) {
    SaveSearch& s = g_saveSearch[g.id];
    if (s.state == 1) return;
    s = SaveSearch(); s.state = 1;
    sf::Query q; q.name = g.name; q.exe = g.exe; q.appid = g.steamAppId; q.testBase = S.metaTestBase;
    if (!q.appid) q.appid = AppIdFromGameFolder(g);
    std::string id = g.id;
    std::thread([q, id]() {
        SaveSearch r; r.state = 2;
        sf::tlReg.clear();
        try { r.found = sf::Find(q, r.note); } catch (...) { r.note = "the search failed"; }
        r.reg = sf::tlReg;
        std::lock_guard<std::mutex> lk(g_saveSearchMx);
        g_saveSearchDone.push_back({id, r});
    }).detach();
}

// ---- after a session: which folder did the game write save files to?
struct SaveHint { std::wstring path; int files = 0; };
static std::map<std::string, SaveHint> g_saveHint;              // by game id: shown on the game's page
static std::set<std::string> g_saveHintNo;                      // "not it" for this run

static void SaveWatchSessionEnded(const Game& g, int64_t from, int64_t to) {
    if (!g.saveDir.empty() || to - from < 60) return;
    std::string id = g.id, name = g.name, exe = g.exe;
    std::thread([id, name, exe, from, to]() {
        std::vector<fs::path> roots;
        fs::path docs = KnownFolder(FOLDERID_Documents);
        for (auto& r : {docs, KnownFolder(FOLDERID_SavedGames), fs::path(EnvPath(L"APPDATA")), fs::path(EnvPath(L"LOCALAPPDATA")),
                        KnownFolder(FOLDERID_LocalAppDataLow), fs::path(EnvPath(L"PUBLIC")) / L"Documents", fs::path(ExpandEnv(U2W(exe))).parent_path()})
            if (!r.empty()) roots.push_back(r);
        static const char* skip[] = {"anti ocd", "microsoft", "google", "mozilla", "temp", "tmp", "nvidia", "amd", "crashdumps", "d3dscache", "packages",
                                     "discord", "cache", "caches", "htmlcache", "shadercache", "logs", "log", "spotify", "comms", "connecteddevicesplatform",
                                     "claude", "npm", "pip", "code", "obs-studio", "battle.net", "epicgameslauncher", "riot games", "bravesoftware",
                                     "opera software", "edge", "steam", "videos", "nvidia corporation", "programs", "squirreltemp", "electron", "webcache",
                                     "gpucache", "dxcache", "glcache", "vulkan", "intel", "realtek", "windowsapps", "unrealengine", "crashreportclient", "crashes"};
        auto skipName = [&](const std::wstring& n) { std::string l = sa::Lower(W2U(n)); for (const char* s : skip) if (l == s) return true; return false; };
        std::map<std::wstring, std::pair<int, int>> dirs;            // folder -> (save-like files, all changed files)
        int seen = 0;
        for (auto& root : roots) {
            std::error_code ec;
            if (!fs::is_directory(root, ec)) continue;
            for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) { ec.clear(); continue; }
                if (++seen > 150000) break;
                if (it->is_directory(ec)) { if (it.depth() >= 5 || skipName(it->path().filename().wstring())) it.disable_recursion_pending(); continue; }
                if (!it->is_regular_file(ec)) continue;
                int64_t t = FileWriteUnix(it->path());
                if (t < from - 30 || t > to + 120) continue;
                std::string ext = sa::Lower(W2U(it->path().extension().wstring())), fn = sa::Lower(W2U(it->path().filename().wstring()));
                if (ext == ".log" || ext == ".tmp" || ext == ".etl" || ext == ".dmp" || ext == ".lock" || ext == ".pf" || ext == ".db-journal" || ext == ".lnk") continue;
                bool saveLike = fn.find("save") != std::string::npos || fn.find("slot") != std::string::npos || fn.find("profile") != std::string::npos ||
                                ext == ".sav" || ext == ".sl2" || ext == ".save" || ext == ".dat" || ext == ".bin" || ext == ".json" || ext == ".ini" || ext.empty();
                auto& d = dirs[it->path().parent_path().wstring()];
                d.second++; if (saveLike) d.first++;
            }
        }
        // best folder: most save-like files; a name like the game's wins
        std::string nn = sf::Norm(name);
        SaveHint best; int bestScore = 0;
        for (auto& [d, c] : dirs) {
            if (c.first == 0) continue;
            std::string ld = sf::Norm(W2U(d));
            int sc = c.first * 2 + c.second + (nn.size() >= 4 && ld.find(nn) != std::string::npos ? 50 : 0) + (sa::Lower(W2U(d)).find("save") != std::string::npos ? 20 : 0);
            if (sc > bestScore) { bestScore = sc; best.path = d; best.files = c.first; }
        }
        if (best.path.empty() || bestScore < 4) return;
        std::lock_guard<std::mutex> lk(g_saveSearchMx);
        SaveSearch r; r.state = 3; sf::Found f; f.path = best.path; f.why = "written to while you played"; f.newest = to; r.found.push_back(f);
        g_saveSearchDone.push_back({id, r});
    }).detach();
}

// Main thread, every frame: finished searches -> the editor / the game (only fills an empty save folder)
static void TickSaveSearch() {
    std::vector<std::pair<std::string, SaveSearch>> done;
    { std::lock_guard<std::mutex> lk(g_saveSearchMx); done.swap(g_saveSearchDone); }
    for (auto& [id, r] : done) {
        if (r.state == 3) {                                       // a hint after playing
            Game* g = FindGame(id);
            if (g && g->saveDir.empty() && !g_saveHintNo.count(id) && !r.found.empty()) {
                g_saveHint[id] = {r.found[0].path, 0};
                PushToast("Found where " + g->name + " saves - see its page", 1);
            }
            continue;
        }
        g_saveSearch[id] = r;
        // a game added without the editor: fill it in directly
        Game* g = FindGame(id);
        if (g && g->saveReg.empty() && !r.reg.empty() && g->autoSaveSearch) { g->saveReg = r.reg; g->hasSaves = true; SaveLibrary(); }
        if (g && g->saveDir.empty() && !r.found.empty() && g->autoSaveSearch) {
            g->saveDir = PortablePath(r.found[0].path); g->hasSaves = true; g->autoSaveSearch = false;
            SaveLibrary();
            PushToast("Found " + g->name + "'s saves: " + W2U(r.found[0].path), 1);
            g_offerRestoreId = g->id;             // a backup of them may be waiting (new PC, reinstall)
        }
    }
}

// ---- "Set save folder..." on a game's page: what ANTI OCD found, or pick one yourself
static std::string g_findSaveFor;            // game id whose popup should open
static void AskSaveFolder(Game& g) {
    auto it = g_saveSearch.find(g.id);
    if (it == g_saveSearch.end() || it->second.state != 1) StartSaveSearch(g);
    g_findSaveFor = g.id;
}
static void SetSaveFolder(Game& g, const std::string& path) {
    g.saveDir = path; g.hasSaves = true; g_saveHint.erase(g.id);
    SaveLibrary();
    PushToast("Save folder set for " + g.name, 1);
}
static void DrawFindSavePopup() {
    static std::string forId;
    if (!g_findSaveFor.empty()) { forId = g_findSaveFor; g_findSaveFor.clear(); ImGui::OpenPopup("Save folder###findsave"); }
    BeginModalCentered(Sc(640));
    if (!ImGui::BeginPopupModal("Save folder###findsave", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) return;
    Game* g = FindGame(forId);
    if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    ImGui::PushFont(F_Bold); ImGui::Text("Where does %s keep its saves?", g->name.c_str()); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    auto it = g_saveSearch.find(g->id);
    float W = Sc(600);
    if (it == g_saveSearch.end() || it->second.state == 1) ImGui::TextColored(V4(S.accent), "Looking (PCGamingWiki's save list, Steam-emulator folders, folders named like the game)...");
    else if (it->second.found.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);
        ImGui::TextDisabled("Nothing found%s. Choose the folder yourself - or just play: ANTI OCD watches where the game saves and suggests it here afterwards.",
                            it->second.note.empty() ? "" : (" (" + it->second.note + ")").c_str());
        ImGui::PopTextWrapPos();
    } else {
        ImGui::TextDisabled("Click the right one:");
        if (!it->second.note.empty()) HelpTip(it->second.note.c_str());
        for (size_t i = 0; i < it->second.found.size() && i < 6; i++) {
            const sf::Found& f = it->second.found[i];
            ImGui::PushID((int)i);
            std::string label = W2U(f.path) + "\n" + f.why + (f.newest ? "  -  last saved " + FmtAgo(f.newest) : std::string());
            if (ImGui::Selectable(label.c_str(), i == 0, 0, ImVec2(W, Sc(40)))) { SetSaveFolder(*g, PortablePath(f.path)); ImGui::CloseCurrentPopup(); }
            ImGui::PopID();
        }
    }
    ImGui::Dummy(ImVec2(0, Sc(6)));
    if (ImGui::Button("Choose a folder myself...")) {
        std::string start = W2U(fs::path(ExpandEnv(U2W(g->exe))).parent_path().wstring());
        std::string r = PickFolder(g_hwnd, start, L"Choose the folder where this game keeps its saves");
        if (!r.empty()) { SetSaveFolder(*g, r); ImGui::CloseCurrentPopup(); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// After playing: "this is where it saved - use it?" (on the game's page)
static void DrawSaveHint(Game& g) {
    if (!g.saveDir.empty()) { g_saveHint.erase(g.id); return; }
    auto it = g_saveHint.find(g.id);
    if (it == g_saveHint.end()) return;
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, Mix(V4(S.panel2), V4(S.accent), 0.12f));
    ImGui::BeginChild("##savehint", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::TextWrapped("While you played, %s saved files to:", g.name.c_str());
    ImGui::PushFont(F_Bold); ImGui::TextWrapped("%s", W2U(it->second.path).c_str()); ImGui::PopFont();
    if (AccentButton("Use it as the save folder")) SetSaveFolder(g, PortablePath(it->second.path));
    ImGui::SameLine();
    if (ImGui::Button("Not it")) { g_saveHintNo.insert(g.id); g_saveHint.erase(g.id); }
    ImGui::SameLine();
    if (ImGui::Button("Open it")) OpenInExplorer(it->second.path);
    ImGui::EndChild();
    ImGui::PopStyleColor();
}
