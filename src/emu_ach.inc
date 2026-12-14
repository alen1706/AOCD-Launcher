// ------------------------------------------------------------ achievements read from the game's own record
// Games that run through a Steam emulator keep a list of what you've unlocked - a file, or (GreenLuma) the registry.
// Where to look and how to read each one follows Achievement Watcher (xan105) and Achievements (PSerban93): RUNE,
// CODEX, GSE, Goldberg, EMPRESS, Online-Fix, SKIDROW, SmartSteamEmu, CreamAPI, Reloaded/3DM, GreenLuma, and the
// emulators that keep it next to the game (ALI213, Hoodlum, DARKSiDERS, Tenoke - found from their .ini by the .exe).
// ANTI OCD finds the record by the game's Steam app id, reads it while you play, and fills in the real
// names, descriptions, pictures and rarity from Steam's public achievement page (no account, no key). That page is
// fetched once and kept in art\achievements\<appid>\ (refreshed weekly), so it all works offline afterwards.
// (included from main.cpp)

struct EmuWatch {
    int appid = 0;
    std::wstring path; std::string label;
    int64_t mt = -1; uint64_t size = 0;
    ULONGLONG nextFind = 0, nextCheck = 0;
    bool baseline = false, rebuild = false;
    std::set<std::string> seen;               // unlocked ones already known (no popup for those)
    std::map<std::string, sa::Rec> rec;
};
static std::map<std::string, EmuWatch> g_emu;     // by game id

struct SchemaEntry { int state = 0; std::vector<sa::Def> defs; std::string err; ULONGLONG retryAt = 0; };   // state: 0 not asked, 1 fetching, 2 ready, 3 failed
static std::map<int, SchemaEntry> g_schema;
static std::mutex g_schemaMx;
static std::vector<std::pair<int, SchemaEntry>> g_schemaDone;

static fs::path KnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr; fs::path r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
    if (p) CoTaskMemFree(p);
    return r;
}
static std::wstring EnvPath(const wchar_t* var) {
    wchar_t b[MAX_PATH]; DWORD n = GetEnvironmentVariableW(var, b, MAX_PATH);
    return (n && n < MAX_PATH) ? std::wstring(b, n) : std::wstring();
}
static fs::path SchemaCacheFile(int appid) { return AchIconDir(appid) / L"schema.json"; }

static void SchemaFetch(int appid, std::string testBase) {
    std::thread([appid, testBase]() {
        SchemaEntry e;
        std::error_code ec; fs::path dir = AchIconDir(appid); fs::create_directories(dir, ec);
        fs::path cf = SchemaCacheFile(appid);
        std::string body; bool have = false, stale = true;
        if (fs::exists(cf, ec) && ReadFileAll(cf, body) && sa::DefsFromJson(body, e.defs)) { have = true; stale = NowUnix() - FileWriteUnix(cf) > 7 * 86400; }
        if (!have || stale) {
            std::string url = testBase.empty() ? "https://steamcommunity.com/achievements/" + std::to_string(appid) + "?l=english"
                                               : testBase + "/steamcommunity/achievements/" + std::to_string(appid) + "?l=english";
            auto h = HttpDo(L"GET", url, {L"Accept-Language: en-US,en;q=0.9"}, "", 20000);
            std::vector<sa::Def> d; std::string err;
            if (h.status == 200 && sa::ParsePage(h.body, d, err)) { e.defs = d; have = true; WriteFileAtomic(cf, sa::DefsToJson(d).dump()); }
            else if (!have) e.err = h.status == 200 ? err : (h.err.empty() ? Fmt("Steam answered %d", h.status) : h.err);
        }
        e.state = have ? 2 : 3;
        { std::lock_guard<std::mutex> lk(g_schemaMx); g_schemaDone.push_back({appid, e}); }
        // the pictures: unlocked colour ones first is what you see most, so colour first, then grey
        if (have) for (int pass = 0; pass < 2; pass++) for (auto& d : e.defs) {
            const std::string& ic = pass == 0 ? d.icon : d.iconGray;
            if (ic.empty()) continue;
            fs::path f = dir / U2W(AchIconFile(ic));
            if (fs::exists(f, ec)) continue;
            std::string url = (testBase.empty() ? std::string("https://cdn.cloudflare.steamstatic.com") : testBase + "/steamcdn")
                              + "/steamcommunity/public/images/apps/" + std::to_string(appid) + "/" + ic;
            DownloadTo(url, f);
        }
    }).detach();
}

// ...\RUNE\418370  ...\CODEX\..  ...\GSE Saves\..  ...\Goldberg SteamEmu Saves\..  ...\userdata\<account>\<appid>
static int AppIdFromPath(const std::wstring& path) {
    std::wstring p = LowerW(path); std::replace(p.begin(), p.end(), L'/', L'\\'); p += L"\\";
    auto digitsAt = [&](size_t i) { int v = 0, n = 0; while (i < p.size() && iswdigit(p[i]) && n < 10) { v = v * 10 + (p[i] - L'0'); i++; n++; } return (n >= 2 && i < p.size() && p[i] == L'\\') ? v : 0; };
    for (const wchar_t* mk : {L"\\rune\\", L"\\codex\\", L"\\gse saves\\", L"\\goldberg steamemu saves\\", L"\\empress\\", L"\\onlinefix\\",
                              L"\\skidrow\\", L"\\smartsteamemu\\", L"\\creamapi\\", L"\\remote\\"}) {
        size_t at = p.find(mk); if (at != std::wstring::npos) { int v = digitsAt(at + wcslen(mk)); if (v) return v; }
    }
    size_t u = p.find(L"\\userdata\\");
    if (u != std::wstring::npos) {
        size_t i = u + 10; while (i < p.size() && iswdigit(p[i])) i++;
        if (i < p.size() && p[i] == L'\\') { int v = digitsAt(i + 1); if (v) return v; }
    }
    return 0;
}
// steam_appid.txt / an emulator .ini next to the game's .exe ("AppId=418370")
static int AppIdFromGameFolder(const Game& g) {
    std::error_code ec;
    fs::path dir = fs::path(ExpandEnv(U2W(g.exe))).parent_path();
    if (dir.empty() || !fs::is_directory(dir, ec)) return 0;
    std::vector<fs::path> look = {dir / L"steam_appid.txt", dir / L"steam_settings" / L"steam_appid.txt"};
    for (auto& e : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::wstring ext = LowerW(e.path().extension().wstring());
        if (ext == L".ini" && e.file_size(ec) < 64 * 1024) look.push_back(e.path());
    }
    for (auto& f : look) {
        std::string t; if (!fs::exists(f, ec) || !ReadFileAll(f, t)) continue;
        if (LowerW(f.filename().wstring()) == L"steam_appid.txt") { int v = atoi(t.c_str()); if (v > 0) return v; continue; }
        std::string lt = sa::Lower(t);
        for (const char* key : {"appid", "app_id", "gameid"}) {
            size_t at = 0;
            while ((at = lt.find(key, at)) != std::string::npos) {
                size_t i = at + strlen(key);
                while (i < lt.size() && (lt[i] == ' ' || lt[i] == '\t')) i++;
                if (i < lt.size() && (lt[i] == '=' || lt[i] == ':')) {
                    i++; while (i < lt.size() && (lt[i] == ' ' || lt[i] == '\t' || lt[i] == '"')) i++;
                    int v = atoi(lt.c_str() + i);
                    if (v > 1000) return v;
                }
                at = i;
            }
        }
    }
    return 0;
}

// The names a record file goes by (Windows doesn't care about capitals)
static const wchar_t* kRecFiles[] = {L"achievements.json", L"achievements.ini", L"user_stats.ini", L"stats.bin",
                                     L"CreamAPI.Achievements.cfg", L"achiev.ini"};
// Inside an emulator's folder for one game, the record can sit a level deeper
static void AddRecDirs(std::vector<std::pair<fs::path, std::string>>& c, const fs::path& d, const std::wstring& id, const std::string& label) {
    std::error_code ec;
    if (!fs::is_directory(d, ec)) return;
    std::vector<fs::path> dirs = {d, d / L"stats", d / L"SteamData", d / L"remote" / id, d / L"steam_settings" / id};
    for (auto& x : dirs) {
        if (x != d && !fs::is_directory(x, ec)) continue;
        for (const wchar_t* f : kRecFiles) c.push_back({x / f, label});
    }
}
// Emulators that keep their record next to the game, found from their settings file by the .exe (walking up a few folders)
static void AddGameFolderRecs(std::vector<std::pair<fs::path, std::string>>& c, const Game& g, int& appidOut) {
    std::error_code ec;
    fs::path exeDir = fs::path(ExpandEnv(U2W(g.exe))).parent_path();
    if (exeDir.empty() || !fs::is_directory(exeDir, ec)) return;
    auto upFind = [&](const fs::path& rel) -> fs::path {          // nearest folder (exe's or above) that has rel
        fs::path d = exeDir;
        for (int i = 0; i < 5 && !d.empty(); i++) {
            if (fs::is_directory(d / rel, ec)) return d / rel;
            fs::path p = d.parent_path(); if (p == d) break; d = p;
        }
        return fs::path();
    };
    auto iniGet = [&](const std::string& text, const char* section, const char* key) -> std::string {
        std::string cur; size_t pos = 0;
        while (pos < text.size()) {
            size_t nl = text.find('\n', pos); if (nl == std::string::npos) nl = text.size();
            std::string line = text.substr(pos, nl - pos); pos = nl + 1;
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
            size_t s0 = line.find_first_not_of(" \t"); if (s0 == std::string::npos) continue; line = line.substr(s0);
            if (line[0] == '[') { size_t e = line.find(']'); cur = sa::Lower(line.substr(1, e == std::string::npos ? std::string::npos : e - 1)); continue; }
            size_t eq = line.find('='); if (eq == std::string::npos || cur != sa::Lower(section)) continue;
            std::string k = line.substr(0, eq); while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
            if (sa::Lower(k) != sa::Lower(key)) continue;
            std::string v = line.substr(eq + 1); size_t vs = v.find_first_not_of(" \t\""); if (vs == std::string::npos) return "";
            v = v.substr(vs); while (!v.empty() && (v.back() == '"' || v.back() == ' ')) v.pop_back();
            return v;
        }
        return "";
    };
    fs::path docs = KnownFolder(FOLDERID_Documents);
    auto use = [&](const fs::path& dir, const std::string& label, const std::string& id) {
        if (dir.empty()) return;
        int v = atoi(id.c_str()); if (v > 0 && !appidOut) appidOut = v;
        for (const wchar_t* f : kRecFiles) c.push_back({dir / f, label});
        c.push_back({dir / L"stats.ini", label});
    };
    std::string t;
    // ALI213 (and look-alikes): [Settings] AppID, PlayerName, SaveType
    for (const wchar_t* f : {L"ALI213.ini", L"valve.ini", L"SteamConfig.ini"}) {
        if (!ReadFileAll(exeDir / f, t)) continue;
        std::string id = iniGet(t, "Settings", "AppID"), player = iniGet(t, "Settings", "PlayerName"), save = iniGet(t, "Settings", "SaveType");
        if (id.empty()) continue;
        if (!player.empty() && save == "1" && !docs.empty()) use(docs / L"VALVE" / U2W(id) / U2W(player) / L"Stats", "ALI213", id);
        else if (!player.empty()) use(upFind(fs::path(L"Profile") / U2W(player) / L"Stats"), "ALI213", id);
        else use(upFind(fs::path(L"Profile") / L"Stats"), "ALI213", id);
    }
    // Hoodlum / DARKSiDERS / newer SKIDROW: [GameSettings] UserDataFolder, AppId, UserName
    for (const wchar_t* f : {L"ds.ini", L"hlm.ini", L"steam_api.ini"}) {
        if (!ReadFileAll(exeDir / f, t)) continue;
        std::string label = f == std::wstring(L"ds.ini") ? "DARKSiDERS" : f == std::wstring(L"hlm.ini") ? "Hoodlum" : "SKIDROW";
        std::string id = iniGet(t, "GameSettings", "AppId"), where = iniGet(t, "GameSettings", "UserDataFolder"), user = iniGet(t, "GameSettings", "UserName");
        if (!id.empty()) {
            if (sa::Lower(where) == "mydocs" && !user.empty() && !docs.empty()) {
                fs::path d = docs / U2W(user) / U2W(id) / L"SteamEmu";
                use(fs::is_directory(d / L"UserStats", ec) ? d / L"UserStats" : d, label, id);
            } else {
                fs::path d = upFind(fs::path(L"SteamEmu") / L"UserStats");
                if (d.empty()) d = upFind(L"SteamEmu");
                if (d.empty() && label == "Hoodlum") d = upFind(fs::path(L"Profile") / L"VALVE" / L"Stats");     // older Hoodlum
                use(d, label, id);
            }
        }
        // steam_api.ini of another kind: [Settings] AppId + SteamID -> SteamProfile\<SteamID>
        std::string id2 = iniGet(t, "Settings", "AppId"), sid = iniGet(t, "Settings", "SteamID");
        if (!id2.empty() && !sid.empty()) use(upFind(fs::path(L"SteamProfile") / U2W(sid)), "Steam emulator", id2);
    }
    // Tenoke: SteamData\user_stats.ini next to the game
    c.push_back({exeDir / L"SteamData" / L"user_stats.ini", "TENOKE"});
    c.push_back({exeDir / L"user_stats.ini", "TENOKE"});
}

static std::vector<std::pair<fs::path, std::string>> EmuCandidates(const Game& g, int appid) {
    std::vector<std::pair<fs::path, std::string>> c;
    fs::path pub = EnvPath(L"PUBLIC"); if (pub.empty()) pub = L"C:\\Users\\Public";
    fs::path app = EnvPath(L"APPDATA"), local = EnvPath(L"LOCALAPPDATA"), progData = EnvPath(L"PROGRAMDATA");
    fs::path docs = KnownFolder(FOLDERID_Documents);
    int folderId = 0;
    std::vector<std::pair<fs::path, std::string>> gameFolder;
    AddGameFolderRecs(gameFolder, g, folderId);
    if (!appid) appid = folderId;
    if (appid) {
        std::wstring id = std::to_wstring(appid);
        std::vector<std::pair<fs::path, std::string>> roots = {
            {pub / L"Documents" / L"Steam" / L"RUNE", "RUNE"},
            {pub / L"Documents" / L"Steam" / L"CODEX", "CODEX"},
            {pub / L"Documents" / L"OnlineFix", "Online-Fix"},
            {pub / L"Documents" / L"EMPRESS", "EMPRESS"},
        };
        if (!app.empty()) {
            roots.push_back({app / L"Steam" / L"CODEX", "CODEX"});
            roots.push_back({app / L"GSE Saves", "GSE"});
            roots.push_back({app / L"Goldberg SteamEmu Saves", "Goldberg"});
            roots.push_back({app / L"EMPRESS", "EMPRESS"});
            roots.push_back({app / L"SmartSteamEmu", "SmartSteamEmu"});
            roots.push_back({app / L"CreamAPI", "CreamAPI"});
        }
        if (!local.empty()) roots.push_back({local / L"SKIDROW", "SKIDROW"});
        if (!docs.empty()) roots.push_back({docs / L"SkidRow", "SKIDROW"});
        std::error_code ec;
        if (!progData.empty() && fs::is_directory(progData / L"Steam", ec))          // Reloaded / 3DM: ProgramData\Steam\<anything>\<app id>
            for (auto& e : fs::directory_iterator(progData / L"Steam", fs::directory_options::skip_permission_denied, ec))
                if (e.is_directory(ec)) roots.push_back({e.path(), "Reloaded / 3DM"});
        for (auto& [root, label] : roots) AddRecDirs(c, root / id, id, label);
        // GreenLuma: the registry (HKCU\SOFTWARE\GLR or GL2020 \AppID\<id>\Achievements)
        for (const wchar_t* k : {L"SOFTWARE\\GLR\\AppID\\", L"SOFTWARE\\GL2020\\AppID\\"}) {
            std::wstring key = std::wstring(k) + id + L"\\Achievements";
            HKEY h; if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_READ, &h) == ERROR_SUCCESS) {
                RegCloseKey(h);
                c.push_back({fs::path(L"reg:HKCU\\" + key), wcsstr(k, L"\\GLR\\") ? "GreenLuma Reborn" : "GreenLuma 2020"});
            }
        }
    }
    c.insert(c.end(), gameFolder.begin(), gameFolder.end());
    fs::path sd;
    if (ResolveSaveDir(g, sd)) {
        std::wstring id = appid ? std::to_wstring(appid) : std::wstring();
        std::error_code ec;
        for (const wchar_t* f : kRecFiles) c.push_back({sd / f, "save folder"});
        for (fs::path x : {sd / L"SteamData", sd / L"Stats"}) if (fs::is_directory(x, ec)) for (const wchar_t* f : kRecFiles) c.push_back({x / f, "save folder"});
        if (!id.empty()) { AddRecDirs(c, sd / id, id, "save folder"); AddRecDirs(c, sd / L"remote" / id, id, "save folder"); }
    }
    return c;
}
static bool RecExists(const fs::path& p) {
    std::wstring w = p.wstring();
    if (w.rfind(L"reg:", 0) == 0) return true;               // EmuCandidates only lists registry keys that exist
    std::error_code ec; return fs::is_regular_file(p, ec);
}
// GreenLuma's record: one DWORD per achievement (1 = unlocked) and <name>_Time
static bool ReadRegRecord(const std::wstring& spec, std::map<std::string, sa::Rec>& out, std::string& sig) {
    out.clear(); sig.clear();
    std::wstring key = spec.substr(9);                         // after "reg:HKCU\"
    HKEY h; if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return false;
    std::map<std::string, DWORD> vals;
    for (DWORD i = 0;; i++) {
        wchar_t name[256]; DWORD nl = 256, type = 0, data = 0, dl = sizeof(data);
        LONG r = RegEnumValueW(h, i, name, &nl, nullptr, &type, (BYTE*)&data, &dl);
        if (r == ERROR_NO_MORE_ITEMS) break;
        if (r != ERROR_SUCCESS || type != REG_DWORD) continue;
        vals[W2U(name)] = data;
    }
    RegCloseKey(h);
    for (auto& [n, v] : vals) {
        sig += n + "=" + std::to_string(v) + ";";
        if (n.size() > 5 && sa::Lower(n.substr(n.size() - 5)) == "_time") continue;
        sa::Rec r; r.unlocked = v != 0;
        auto t = vals.find(n + "_Time"); if (t != vals.end()) r.at = sa::NormTime(t->second);
        sa::Finish(r);
        out[n] = r;
    }
    return true;
}

// The record file for a game, for the save backup. Same search the Achievements tab uses.
static std::wstring AchRecordFileFor(const Game& g, std::string& label) {
    auto it = g_emu.find(g.id);
    if (it != g_emu.end() && !it->second.path.empty()) {
        if (it->second.path.rfind(L"reg:", 0) == 0) return L"";          // GreenLuma: in the registry, not a file
        label = it->second.label; return it->second.path;
    }
    int appid = g.steamAppId;
    if (!appid) { fs::path sd; if (ResolveSaveDir(g, sd)) appid = AppIdFromPath(sd.wstring()); }
    if (!appid) appid = AppIdFromGameFolder(g);
    std::error_code ec;
    for (auto& [p, l] : EmuCandidates(g, appid)) if (fs::is_regular_file(p, ec)) { label = l; return p.wstring(); }
    (void)ec;
    return L"";
}

static std::wstring EmuIconPath(int appid, const AchDef& a) {
    if (a.icon.empty()) return L"";
    return (AchIconDir(appid) / U2W(AchIconFile(a.icon))).wstring();
}

// (Re)build the list the Achievements tab shows from the record + Steam's names
static void EmuBuild(Game& g, AchState& st, EmuWatch& w) {
    SchemaEntry& se = g_schema[w.appid];
    if (w.appid && se.state == 0) { se.state = 1; SchemaFetch(w.appid, S.metaTestBase); }
    if (w.appid && se.state == 3 && GetTickCount64() > se.retryAt && se.retryAt) { se.state = 1; SchemaFetch(w.appid, S.metaTestBase); }
    std::map<std::string, AchDef> old;           // keep loaded pictures
    for (auto& a : st.list) old[a.api] = a;
    std::vector<AchDef> list;
    std::map<std::string, std::string> lowerToName;
    for (auto& [k, r] : w.rec) lowerToName[sa::Lower(k)] = k;
    std::set<std::string> used;
    // a record names an achievement by its API name (any capitals), by its shown name (Online-Fix), or by the
    // CRC32 of its API name (SmartSteamEmu)
    auto fill = [&](AchDef& a) {
        auto it = w.rec.find(a.api);
        if (it == w.rec.end()) { auto l = lowerToName.find(sa::Lower(a.api)); if (l != lowerToName.end()) it = w.rec.find(l->second); }
        if (it == w.rec.end() && !a.name.empty() && a.name != a.api) { auto l = lowerToName.find(sa::Lower(a.name)); if (l != lowerToName.end()) it = w.rec.find(l->second); }
        if (it == w.rec.end()) {
            char k[24]; snprintf(k, sizeof(k), "#crc:%08lx", (unsigned long)mz_crc32(MZ_CRC32_INIT, (const unsigned char*)a.api.data(), a.api.size()));
            it = w.rec.find(k);
        }
        if (it != w.rec.end()) { used.insert(it->first); a.unlocked = it->second.unlocked; a.unlockedAt = it->second.unlocked ? it->second.at : 0; }
        auto o = old.find(a.api);
        if (o != old.end() && o->second.icon == a.icon && o->second.unlocked == a.unlocked) { a.tex = o->second.tex; a.texW = o->second.texW; a.texH = o->second.texH; a.texTried = o->second.texTried; a.texGray = o->second.texGray; o->second.tex = nullptr; }
    };
    if (se.state == 2) for (auto& d : se.defs) {
        AchDef a; a.api = d.api; a.name = d.name; a.desc = d.desc; a.hidden = d.hidden; a.icon = d.icon; a.iconGray = d.iconGray; a.rarity = d.rarity;
        fill(a); list.push_back(a);
    }
    for (auto& [k, r] : w.rec) if (!used.count(k) && r.unlocked && k.rfind("#crc:", 0) != 0) {     // not on Steam's list (or the list isn't here yet)
        AchDef a; a.api = k; a.name = k; fill(a); list.push_back(a);
    }
    for (auto& [k, a] : old) if (a.tex) TrashTexture(a.tex);
    st.list = std::move(list);
    st.appid = w.appid; st.source = 1; st.sourceLabel = w.label; st.sourcePath = w.path;
    int n = 0; for (auto& a : st.list) n += a.unlocked;
    st.unlocked = n;
    st.why = st.list.empty() ? "Your " + w.label + " record has no achievements yet - they show up here as you unlock them." : std::string();
    g.achUnlocked = n; g.achTotal = (int)st.list.size();
}

// Called for every game each tick. True = this game's achievements come from a record (skip Steam for it).
static bool EmuPoll(Game& g, bool hot) {
    if (g.saveDir.empty()) return false;          // only once you've given the game its save folder
    EmuWatch& w = g_emu[g.id];
    ULONGLONG now = GetTickCount64();
    if (g.steamAppId && w.appid != g.steamAppId) { w = EmuWatch(); w.appid = g.steamAppId; }
    if (w.path.empty()) {
        if (now < w.nextFind) return false;
        w.nextFind = now + 30000;
        std::error_code ec;
        int found = 0;
        auto cands = EmuCandidates(g, w.appid);
        for (auto& [p, label] : cands) if (RecExists(p)) { w.path = p.wstring(); w.label = label; break; }
        (void)ec; (void)found;
        if (w.path.empty()) return false;
        if (!w.appid) {                               // RE7-style: the record sits in a folder named after the app id,
            w.appid = AppIdFromPath(w.path);          // or the emulator's .ini by the game says it
            if (!w.appid) { std::vector<std::pair<fs::path, std::string>> tmp; int id = 0; AddGameFolderRecs(tmp, g, id); w.appid = id; }
            if (w.appid && !g.steamAppId && !g.steamAppIdManual) { g.steamAppId = w.appid; SaveLibrary(); }
        }
    }
    AchState& st = g_ach[g.id];
    if (now < w.nextCheck && !w.rebuild) return true;
    w.nextCheck = now + (g.running ? 1000 : hot ? 3000 : 30000);
    std::error_code ec;
    std::map<std::string, sa::Rec> rec;
    if (w.path.rfind(L"reg:", 0) == 0) {                                   // GreenLuma
        std::string sig;
        if (!ReadRegRecord(w.path, rec, sig)) { w.path.clear(); return false; }
        uint64_t h = std::hash<std::string>()(sig);
        if (h == w.size && st.source == 1 && !w.rebuild) return true;
        w.size = h;
    } else {
        int64_t mt = FileWriteUnix(fs::path(w.path));
        uint64_t size = fs::file_size(fs::path(w.path), ec);
        if (ec) { w.path.clear(); w.nextFind = 0; return false; }          // the file went away: look again
        if (mt == w.mt && size == w.size && st.source == 1 && !w.rebuild) return true;
        std::string text;
        if (!ReadWholeShared(fs::path(w.path), text)) return true;       // in use - next time
        if (!sa::ParseRecord(text, rec, W2U(fs::path(w.path).filename().wstring()))) return true;
        w.mt = mt; w.size = size;
    }
    w.rec = std::move(rec); w.rebuild = false;
    EmuBuild(g, st, w);
    for (auto& a : st.list) {
        if (!a.unlocked || w.seen.count(a.api)) continue;
        w.seen.insert(a.api);
        if (!w.baseline) continue;                    // already unlocked when ANTI OCD started: no fanfare
        PushToast("Achievement unlocked - " + g.name + ": " + a.name, 1);
        AchSouvenir(g, a.name);
        AchPopup(g.name, a.name, a.desc, EmuIconPath(st.appid, a), a.rarity);
        bool visible = IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
        if (!visible && !S.popupOn) ShowTrayBalloon(U2W("Achievement unlocked"), U2W(a.name + " (" + g.name + ")"));
    }
    w.baseline = true;
    return true;
}

// Main thread: names/pictures arrived - rebuild the lists that use them
static void EmuTickSchemas() {
    std::vector<std::pair<int, SchemaEntry>> done;
    { std::lock_guard<std::mutex> lk(g_schemaMx); done.swap(g_schemaDone); }
    for (auto& [appid, e] : done) {
        SchemaEntry& se = g_schema[appid];
        se = e;
        if (se.state == 3) se.retryAt = GetTickCount64() + 10 * 60 * 1000;
        for (auto& [gid, w] : g_emu) if (w.appid == appid) { w.rebuild = true; w.nextCheck = 0; }
    }
}

static bool EmuActive(const Game& g) { auto it = g_ach.find(g.id); return it != g_ach.end() && it->second.source == 1; }
static const SchemaEntry* EmuSchema(int appid) { auto it = g_schema.find(appid); return it == g_schema.end() ? nullptr : &it->second; }
