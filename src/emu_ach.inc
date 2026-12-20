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
static std::mutex g_achQuietMx; static std::set<std::string> g_achQuiet;     // games whose record a restore just changed: no popups for that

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
    { std::lock_guard<std::mutex> lk(g_achQuietMx); if (g_achQuiet.erase(g.id)) w.baseline = false; }     // put back by a restore, not unlocked now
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

// ------------------------------------------------------------------ the achievement list a Steam emulator needs (v62)
// GSE / Goldberg only record achievements they know by name: steam_settings\achievements.json next to steam_api(64).dll
// (what "generate_emu_config" makes). Without it the game's unlocks are dropped and no record is ever written.
// ANTI OCD can make it from Steam's public achievement page (the same data it shows names and pictures from) - only
// when you click, and an existing file is kept as achievements.json.before-anti-ocd.
struct EmuCfgInfo {
    bool emulator = false, hasList = false; fs::path settings; int appid = 0;
    // a crack that doesn't keep any record of achievements (FLT): what it is, where, and a Goldberg one shipped beside it
    std::string crack; fs::path dllDir, dll, alt, crackIni;
};
// A Goldberg / GSE steam_api next to steam_settings or steam_interfaces.txt, somewhere in the game's folder (releases
// often ship alternatives in a NoDVD or Crack folder)
static fs::path FindGoldbergAlt(const fs::path& root, const std::wstring& dllName) {
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
        if (!it->is_directory(ec)) continue;
        fs::path d = it->path();
        std::wstring n = LowerW(d.filename().wstring());
        if (n == L"steam_settings" || n.rfind(L"_", 0) == 0) { it.disable_recursion_pending(); continue; }
        if (fs::exists(d / dllName, ec) && (fs::is_directory(d / L"steam_settings", ec) || fs::exists(d / L"steam_interfaces.txt", ec)))
            return d;
    }
    return {};
}
static EmuCfgInfo EmuConfigFor(const Game& g) {
    EmuCfgInfo r;
    std::error_code ec;
    fs::path exe = fs::path(ExpandEnv(U2W(g.exe)));
    if (g.exe.empty() || !fs::exists(exe, ec)) return r;
    // steam_api(64).dll in the exe's folder or up to 3 levels above (Unreal games keep the exe in Binaries\Win64)
    // Unreal games also keep it in Engine\Binaries\ThirdParty\Steamworks\Steamv157\Win64 under the game's root
    std::vector<fs::path> dirs;
    fs::path dir = exe.parent_path();
    for (int up = 0; up < 4 && !dir.empty(); up++, dir = dir.parent_path()) {
        dirs.push_back(dir);
        if (dir == dir.parent_path()) break;
    }
    for (int up = 0; up < 4 && up < (int)dirs.size(); up++) {
        fs::path sw = dirs[up] / L"Engine" / L"Binaries" / L"ThirdParty" / L"Steamworks";
        if (!fs::is_directory(sw, ec)) continue;
        for (auto& v : fs::directory_iterator(sw, ec))
            for (const wchar_t* arch : {L"Win64", L"Win32"})
                if (fs::is_directory(v.path() / arch, ec)) dirs.push_back(v.path() / arch);
    }
    for (auto& dir : dirs) {
        for (const wchar_t* dll : {L"steam_api64.dll", L"steam_api.dll"}) {
            if (!fs::exists(dir / dll, ec)) continue;
            fs::path ss = dir / L"steam_settings";
            if (!fs::is_directory(ss, ec)) {                   // a real Steam game, or another emulator (CODEX, RUNE...) that doesn't need this
                // cracks that unlock the game but write no achievement record anywhere
                std::string ini;
                if (fs::exists(dir / L"flt.ini", ec)) { r.crack = "FLT"; r.crackIni = dir / L"flt.ini"; }
                else if (ReadFileAll(dir / L"steam_api.ini", ini) && ini.size() < (1 << 20) && sa::Lower(ini).find("discoveryport") != std::string::npos) {
                    r.crack = "SteamLAN"; r.crackIni = dir / L"steam_api.ini";      // keeps achievements in memory only
                }
                if (!r.crack.empty()) {
                    r.dllDir = dir; r.dll = dir / dll;
                    r.alt = FindGoldbergAlt(dir, dll);
                    r.appid = g.steamAppId;
                    std::string t; if (!r.appid && ReadFileAll(dir / L"steam_appid.txt", t)) r.appid = std::max(0, atoi(t.c_str()));
                }
                return r;
            }
            r.emulator = true; r.settings = ss;
            r.hasList = fs::exists(ss / L"achievements.json", ec) && fs::file_size(ss / L"achievements.json", ec) > 2;
            std::string t;
            if (ReadFileAll(ss / L"steam_appid.txt", t)) r.appid = atoi(t.c_str());
            if (!r.appid && ReadFileAll(dir / L"steam_appid.txt", t)) r.appid = atoi(t.c_str());
            if (!r.appid) r.appid = g.steamAppId;
            return r;
        }
    }
    return r;
}
static std::atomic<int> g_emuCfgState{0};     // 0 -, 1 writing, 2 done, 3 failed
static std::string g_emuCfgMsg, g_emuCfgFor;
static std::mutex g_emuCfgMx;
static bool g_openEmuCfg = false;
static void WriteEmuConfig(const std::string& gameId, fs::path settings, int appid, std::vector<sa::Def> defs, std::string testBase) {
    g_emuCfgState = 1;
    std::thread([=]() {
        auto done = [&](int st, const std::string& m) { { std::lock_guard<std::mutex> lk(g_emuCfgMx); g_emuCfgMsg = m; } g_emuCfgState = st; };
        std::error_code ec;
        fs::path img = settings / L"images";
        fs::create_directories(img, ec);
        int pics = 0;
        nlohmann::json a = nlohmann::json::array();
        for (auto& d : defs) {
            nlohmann::json x = {{"name", d.api}, {"displayName", d.name}, {"description", d.desc}, {"hidden", d.hidden ? 1 : 0}};
            for (int k = 0; k < 2; k++) {
                const std::string& ic = k ? d.iconGray : d.icon;
                if (ic.empty()) continue;
                std::string file = AchIconFile(ic);
                fs::path dst = img / U2W(file), have = AchIconDir(appid) / U2W(file);
                if (!fs::exists(dst, ec)) {
                    if (fs::exists(have, ec)) fs::copy_file(have, dst, ec);
                    else DownloadTo((testBase.empty() ? std::string("https://cdn.cloudflare.steamstatic.com") : testBase + "/steamcdn")
                                    + "/steamcommunity/public/images/apps/" + std::to_string(appid) + "/" + ic, dst);
                }
                if (fs::exists(dst, ec)) { x[k ? "icongray" : "icon"] = "images/" + file; pics++; }
            }
            a.push_back(x);
        }
        fs::path out = settings / L"achievements.json";
        if (fs::exists(out, ec)) {
            fs::path bk = out; bk += L".before-anti-ocd";
            if (!fs::exists(bk, ec)) fs::copy_file(out, bk, ec);
        }
        if (!WriteFileAtomic(out, a.dump(2))) { done(3, "Couldn't write " + W2U(out.wstring()) + " - is the game folder read-only, or does it need admin rights?"); return; }
        done(2, Fmt("Wrote %d achievements (%d pictures) to %s", (int)defs.size(), pics, W2U(out.wstring()).c_str()));
        PushToast(Fmt("Achievement list for the emulator written (%d achievements)", (int)defs.size()), 1);
    }).detach();
}
// The emulator has its list but hasn't written a record yet (nothing unlocked since): show the list, all locked
static void DrawEmuListWaiting(Game& g, const EmuCfgInfo& info) {
    struct Item { std::string name, desc; bool hidden; fs::path icon; };
    static std::string forPath; static std::vector<Item> items; static ULONGLONG at = 0;
    static std::map<std::wstring, ID3D11ShaderResourceView*> tex;
    std::string key = W2U(info.settings.wstring());
    if (forPath != key || GetTickCount64() - at > 10000) {
        forPath = key; at = GetTickCount64(); items.clear();
        std::string t;
        if (ReadFileAll(info.settings / L"achievements.json", t)) {
            nlohmann::json a = nlohmann::json::parse(t, nullptr, false);
            if (a.is_array()) for (auto& x : a) {
                if (!x.is_object()) continue;
                Item it;
                it.name = x.contains("displayName") && x["displayName"].is_string() ? x["displayName"].get<std::string>() : x.value("name", std::string());
                if (x.contains("displayName") && x["displayName"].is_object()) it.name = x["displayName"].value("english", it.name);
                it.desc = x.contains("description") && x["description"].is_string() ? x["description"].get<std::string>() : std::string();
                it.hidden = x.contains("hidden") && ((x["hidden"].is_number() && x["hidden"].get<int>()) || (x["hidden"].is_string() && x["hidden"].get<std::string>() == "1"));
                std::string ic = x.value("icongray", x.value("icon", std::string()));
                if (!ic.empty()) it.icon = info.settings / U2W(ic);
                items.push_back(it);
            }
        }
    }
    if (items.empty()) return;
    SectionLabel("ACHIEVEMENTS");
    ImGui::PushFont(F_Num); ImGui::Text("0 / %d", (int)items.size()); ImGui::PopFont();
    ImGui::PushFont(F_Small); ImGui::PushTextWrapPos(0);
    ImGui::TextColored(V4(S.accent), "Waiting for the first unlock.");
    ImGui::TextDisabled("The emulator has the achievement list now. It reads it when the game starts, so restart the game if it's running. "
                        "Its record appears with the first unlock - then they're counted here, with popups.");
    ImGui::PopTextWrapPos(); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    float ic = Sc(40);
    for (size_t i = 0; i < items.size(); i++) {
        auto& it = items[i];
        ImGui::PushID((int)i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ID3D11ShaderResourceView*& t = tex[it.icon.wstring()];
        if (!t && !it.icon.empty()) { int w = 0, h = 0; std::error_code ec; if (fs::exists(it.icon, ec)) t = LoadImageTexture(it.icon, w, h, 128); }
        if (t) ImGui::GetWindowDrawList()->AddImage((ImTextureID)t, p, ImVec2(p.x + ic, p.y + ic), ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 140));
        else ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + ic, p.y + ic), U32(V4(S.panel2)));
        ImGui::Dummy(ImVec2(ic, ic)); ImGui::SameLine(0, Sc(10));
        ImGui::BeginGroup();
        ImGui::TextDisabled("%s", it.hidden ? "Hidden achievement" : it.name.c_str());
        ImGui::PushFont(F_Small); ImGui::TextDisabled("%s", it.hidden ? "Unlock it to see what it is" : it.desc.c_str()); ImGui::PopFont();
        ImGui::EndGroup();
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0, Sc(8)));
}
// ---- switching a game from a crack that records nothing to the Goldberg one that came with it
static std::string IniValue(const fs::path& ini, const char* key) {
    std::string t; if (!ReadFileAll(ini, t)) return {};
    std::string k = sa::Lower(key); size_t i = 0;
    while (i < t.size()) {
        size_t e = t.find('\n', i); if (e == std::string::npos) e = t.size();
        std::string line = t.substr(i, e - i); i = e + 1;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string a = line.substr(0, eq), b = line.substr(eq + 1);
        auto tr = [](std::string x) { size_t p = x.find_first_not_of(" \t\r"), q = x.find_last_not_of(" \t\r"); return p == std::string::npos ? std::string() : x.substr(p, q - p + 1); };
        if (sa::Lower(tr(a)) == k) return tr(b);
    }
    return {};
}
// The Steam ID in the save folder's path (games name their save folder after it), so saves stay where they are
static std::string SteamIdIn(const std::string& path) {
    std::string p = W2U(ExpandEnv(U2W(path)));
    for (size_t i = 0; i + 17 <= p.size(); i++)
        if (p.compare(i, 7, "7656119") == 0 && (i == 0 || !isdigit((unsigned char)p[i - 1])) && (i + 17 == p.size() || !isdigit((unsigned char)p[i + 17]))) {
            bool ok = true; for (size_t k = i; k < i + 17; k++) ok &= isdigit((unsigned char)p[k]) != 0;
            if (ok) return p.substr(i, 17);
        }
    return {};
}
// The [DLC] section of a crack's ini: id = name
static std::vector<std::pair<std::string, std::string>> IniDlcs(const fs::path& ini) {
    std::vector<std::pair<std::string, std::string>> out; std::string t;
    if (!ReadFileAll(ini, t)) return out;
    bool in = false; size_t i = 0;
    while (i < t.size()) {
        size_t e = t.find('\n', i); if (e == std::string::npos) e = t.size();
        std::string line = t.substr(i, e - i); i = e + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        size_t a = line.find_first_not_of(" \t"); if (a == std::string::npos) continue; line = line.substr(a);
        if (line[0] == '[') { in = sa::Lower(line) == "[dlc]"; continue; }
        if (!in || line[0] == ';' || line[0] == '#') continue;
        size_t eq = line.find('='); if (eq == std::string::npos) continue;
        std::string id = line.substr(0, eq), nm = line.substr(eq + 1);
        while (!id.empty() && id.back() == ' ') id.pop_back();
        size_t b = nm.find_first_not_of(' '); nm = b == std::string::npos ? std::string() : nm.substr(b);
        if (!id.empty() && id.find_first_not_of("0123456789") == std::string::npos) out.push_back({id, nm});
    }
    return out;
}
// A Goldberg / GSE steam_api(64).dll? Same name, same bitness, and it knows about steam_settings
static bool IsGoldbergDll(const fs::path& f, const fs::path& want, std::string& why) {
    std::error_code ec;
    if (LowerW(f.filename().wstring()) != LowerW(want.filename().wstring())) { why = "It has to be called " + W2U(want.filename().wstring()); return false; }
    std::string d;
    if (!ReadWholeShared(f, d, 64ull << 20) || d.size() < 0x200 || d[0] != 'M' || d[1] != 'Z') { why = "That isn't a DLL"; return false; }
    uint32_t pe = 0; memcpy(&pe, d.data() + 0x3C, 4);
    if (pe + 6 > d.size()) { why = "That isn't a DLL"; return false; }
    uint16_t mach = 0; memcpy(&mach, d.data() + pe + 4, 2);
    bool want64 = LowerW(want.filename().wstring()) == L"steam_api64.dll";
    if ((mach == 0x8664) != want64) { why = want64 ? "That's the 32-bit DLL - the game needs the 64-bit one" : "That's the 64-bit DLL - the game needs the 32-bit one"; return false; }
    if (d.find("steam_settings") == std::string::npos) { why = "That doesn't look like a Goldberg / GSE DLL (it doesn't use a steam_settings folder)"; return false; }
    std::string cur; if (ReadWholeShared(want, cur, 64ull << 20) && cur == d) { why = "That's the DLL the game already has"; return false; }
    return true;
}
static bool SwitchToGoldberg(const Game& g, const EmuCfgInfo& info, std::string& msg, const fs::path& pickedDll = {}) {
    std::error_code ec;
    fs::path d = info.dllDir, alt = pickedDll.empty() ? info.alt : pickedDll.parent_path(), dllName = info.dll.filename();
    fs::path srcDll = pickedDll.empty() ? alt / dllName : pickedDll;
    if (d.empty() || alt.empty() || !fs::exists(srcDll, ec)) { msg = "The Goldberg files aren't there any more"; return false; }
    // 1. FLT's files into a backup folder (moved, nothing deleted)
    fs::path bk = d / U2W("_" + info.crack + " backup (ANTI OCD)");
    for (int n = 2; fs::exists(bk, ec); n++) bk = d / U2W("_" + info.crack + " backup (ANTI OCD) " + std::to_string(n));
    fs::create_directories(bk, ec);
    std::string name = IniValue(info.crackIni, "UserName"), lang = IniValue(info.crackIni, "Language");
    std::string iniId = IniValue(info.crackIni, "SteamID");
    auto dlcs = IniDlcs(info.crackIni);
    std::wstring iniName = info.crackIni.filename().wstring();
    std::vector<std::wstring> moved;
    for (const wchar_t* f : {dllName.c_str(), L"steam_appid.txt", iniName.c_str(), L"steam_interfaces.txt"}) {
        if (!fs::exists(d / f, ec)) continue;
        if (!MoveFileExW((d / f).c_str(), (bk / f).c_str(), MOVEFILE_COPY_ALLOWED)) {
            for (auto& m : moved) MoveFileExW((bk / m).c_str(), (d / m).c_str(), MOVEFILE_COPY_ALLOWED);      // put back what moved
            msg = "Couldn't move " + W2U(f) + " - is the game running?"; return false;
        }
        moved.push_back(f);
    }
    // 2. Goldberg's files in their place
    bool ok = fs::copy_file(srcDll, d / dllName, fs::copy_options::overwrite_existing, ec);
    if (fs::exists(alt / L"steam_interfaces.txt", ec)) fs::copy_file(alt / L"steam_interfaces.txt", d / L"steam_interfaces.txt", fs::copy_options::overwrite_existing, ec);
    std::string appTxt; if (!ReadFileAll(alt / L"steam_appid.txt", appTxt) || atoi(appTxt.c_str()) <= 0) appTxt = std::to_string(info.appid);
    WriteFileAtomic(d / L"steam_appid.txt", appTxt);
    fs::path ss = d / L"steam_settings";
    if (fs::is_directory(alt / L"steam_settings", ec)) fs::copy(alt / L"steam_settings", ss, fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
    fs::create_directories(ss, ec);
    // 3. the same identity the old crack had: old Goldberg reads force_*.txt, GSE reads configs.user.ini
    std::string id = (iniId.size() == 17 && iniId.rfind("7656119", 0) == 0) ? iniId : SteamIdIn(g.saveDir);
    if (name.empty()) name = "Player";
    if (lang.empty()) lang = "english";
    if (!id.empty()) WriteFileAtomic(ss / L"force_steamid.txt", id);
    WriteFileAtomic(ss / L"force_account_name.txt", name);
    WriteFileAtomic(ss / L"force_language.txt", lang);
    if (!fs::exists(ss / L"configs.user.ini", ec))
        WriteFileAtomic(ss / L"configs.user.ini", "[user::general]\r\naccount_name=" + name + "\r\nlanguage=" + lang + (id.empty() ? std::string() : "\r\naccount_steamid=" + id) + "\r\n");
    // the DLC the old crack unlocked: GSE reads configs.app.ini, old Goldberg DLC.txt
    if (!dlcs.empty()) {
        std::string app = "[app::dlcs]\r\nunlock_all=0\r\n", txt;
        for (auto& [k, v] : dlcs) { app += k + "=" + v + "\r\n"; txt += k + "=" + v + "\r\n"; }
        if (!fs::exists(ss / L"configs.app.ini", ec)) WriteFileAtomic(ss / L"configs.app.ini", app);
        if (!fs::exists(ss / L"DLC.txt", ec)) WriteFileAtomic(ss / L"DLC.txt", txt);
    }
    WriteFileAtomic(bk / L"Read me.txt",
        "These are the " + info.crack + " crack files that were next to the game.\r\n"
        "ANTI OCD switched the game to the Goldberg / GSE DLL from " + W2U(srcDll.wstring()) + " so achievements get recorded.\r\n"
        "To go back: move these files back (replace), then rename the steam_settings folder there.\r\n");
    if (!ok) { msg = "Copying Goldberg's " + W2U(dllName.wstring()) + " failed - the old files are in " + W2U(bk.filename().wstring()); return false; }
    msg = "Switched to Goldberg. The old files are in " + W2U(bk.filename().wstring()) + ".";
    return true;
}
static bool g_emuInfoStale = false;            // a switch just changed the game's files: look again now
static bool g_openSwitchEmu = false; static EmuCfgInfo g_switchInfo; static std::string g_switchFor; static fs::path g_switchDll;
static void DrawSwitchEmuPopup() {
    if (g_openSwitchEmu) { ImGui::OpenPopup("Switch to Goldberg?"); g_openSwitchEmu = false; }
    BeginModalCentered(Sc(600));
    if (!ImGui::BeginPopupModal("Switch to Goldberg?", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) return;
    Game* g = FindGame(g_switchFor);
    ImGui::PushTextWrapPos(Sc(560));
    ImGui::TextWrapped("ANTI OCD will:");
    ImGui::Bullet(); ImGui::TextWrapped("move %s's files (%s, steam_appid.txt, %s) into a backup folder next to them - nothing is deleted",
                      g_switchInfo.crack.c_str(), W2U(g_switchInfo.dll.filename().wstring()).c_str(), W2U(g_switchInfo.crackIni.filename().wstring()).c_str());
    if (g_switchDll.empty()) { ImGui::Bullet(); ImGui::TextWrapped("copy in the Goldberg files from %s", W2U(g_switchInfo.alt.wstring()).c_str()); }
    else { ImGui::Bullet(); ImGui::TextWrapped("copy in %s, with a steam_settings folder for it", W2U(g_switchDll.wstring()).c_str()); }
    auto dl = IniDlcs(g_switchInfo.crackIni);
    if (!dl.empty()) { ImGui::Bullet(); ImGui::TextWrapped("keep the %d DLC %s unlocked", (int)dl.size(), g_switchInfo.crack.c_str()); }
    std::string iniId = IniValue(g_switchInfo.crackIni, "SteamID");
    std::string id = (iniId.size() == 17 && iniId.rfind("7656119", 0) == 0) ? iniId : (g ? SteamIdIn(g->saveDir) : std::string());
    ImGui::Bullet();
    if (!id.empty()) ImGui::TextWrapped("give Goldberg the same Steam ID (%s) - the game names its save folder after it, so your saves stay put", id.c_str());
    else ImGui::TextWrapped("keep the same player name and language");
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImGui::TextDisabled("Achievements you unlocked with %s weren't recorded anywhere, so they don't carry over. If the game doesn't start "
                        "with Goldberg, move the backed-up files back.", g_switchInfo.crack.c_str());
    if (!id.empty()) {} else ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.35f, 1), "Couldn't tell the Steam ID from the save folder - if your save is missing afterwards, switch back.");
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    bool running = g && g->running;
    ImGui::BeginDisabled(running || !g);
    if (AccentButton("Switch")) {
        std::string msg;
        bool ok = g && SwitchToGoldberg(*g, g_switchInfo, msg, g_switchDll);
        PushToast(ok ? msg + " Now create the achievement list." : msg, ok ? 1 : 2);
        g_emuInfoStale = true;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    if (running) { ImGui::SameLine(); ImGui::TextDisabled("Close the game first"); }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
// FLT & co.: say why there's nothing, and offer the way out
static void DrawCrackExplain(Game& g, const EmuCfgInfo& info) {
    ImGui::Dummy(ImVec2(0, Sc(4)));
    SectionLabel("WHY NO ACHIEVEMENTS");
    ImGui::PushTextWrapPos(0);
    ImGui::TextWrapped("This game runs with the %s crack (%s next to %s). %s unlocks the game, but it doesn't save a record of "
                       "the achievements you unlock anywhere - so there's nothing for ANTI OCD to read.",
                       info.crack.c_str(), W2U(info.dll.filename().wstring()).c_str(), W2U(info.crackIni.filename().wstring()).c_str(), info.crack.c_str());
    ImGui::Dummy(ImVec2(0, Sc(2)));
    if (!info.alt.empty()) {
        ImGui::TextWrapped("The game folder also has a Goldberg version of the crack, which does record them:");
        ImGui::PushFont(F_Small); ImGui::TextDisabled("%s", W2U(info.alt.wstring()).c_str()); ImGui::PopFont();
        ImGui::PopTextWrapPos();
        if (AccentButton("Switch to Goldberg...")) { g_switchInfo = info; g_switchFor = g.id; g_switchDll.clear(); g_openSwitchEmu = true; }
        HelpTip("The old files are kept in a backup folder, and your saves stay where they are. Afterwards ANTI OCD offers to create the "
                "achievement list, like for any Goldberg game.");
    } else {
        ImGui::TextWrapped("A Goldberg or GSE version of the crack records them - with one in place, ANTI OCD can create the achievement "
                           "list and show your unlocks. If you have a GSE %s, ANTI OCD can put it in for you:",
                           W2U(info.dll.filename().wstring()).c_str());
        ImGui::PopTextWrapPos();
        if (AccentButton("Use a GSE / Goldberg DLL...")) {
            std::string f = PickFileOpen(g_hwnd, L"Steam API (steam_api*.dll)\0steam_api*.dll\0", L"Choose a GSE / Goldberg steam_api DLL");
            if (!f.empty()) {
                std::string why;
                if (IsGoldbergDll(fs::path(U2W(f)), info.dll, why)) { g_switchInfo = info; g_switchFor = g.id; g_switchDll = fs::path(U2W(f)); g_openSwitchEmu = true; }
                else PushToast(why, 2);
            }
        }
        HelpTip("The DLL is copied (the file you pick stays where it is). The old files go into a backup folder, and the Steam ID, "
                "name, language and DLC carry over, so saves stay where they are.");
    }
    ImGui::Dummy(ImVec2(0, Sc(8)));
}
// The panel on a game's Achievements tab
static void DrawEmuConfigOffer(Game& g) {
    static std::string cachedFor; static EmuCfgInfo info; static ULONGLONG at = 0;
    if (cachedFor != g.id || GetTickCount64() - at > 5000 || g_emuInfoStale) { info = EmuConfigFor(g); cachedFor = g.id; at = GetTickCount64(); g_emuInfoStale = false; }
    if (!info.emulator && !info.crack.empty()) { DrawCrackExplain(g, info); return; }
    if (!info.emulator || !info.appid) return;
    if (info.hasList) { DrawEmuListWaiting(g, info); return; }
    ImGui::Dummy(ImVec2(0, Sc(4)));
    SectionLabel("EMULATOR SETUP");
    ImGui::PushTextWrapPos(0);
    ImGui::TextWrapped("This game's Steam emulator (GSE / Goldberg) has no achievement list, so it ignores every achievement "
                       "the game unlocks - nothing is recorded and ANTI OCD has nothing to show.");
    ImGui::PopTextWrapPos();
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("Missing: %s", W2U((info.settings / L"achievements.json").wstring()).c_str());
    ImGui::PopFont();
    if (AccentButton("Create the achievement list...")) {
        g_emuCfgFor = g.id; g_openEmuCfg = true; g_emuCfgState = 0;
        SchemaEntry& se = g_schema[info.appid];
        if (se.state == 0 || se.state == 3) { se.state = 1; SchemaFetch(info.appid, S.metaTestBase); }
    }
    HelpTip("Makes the steam_settings\\achievements.json that \"generate emu config\" would, from Steam's public achievement page");
}
static void DrawEmuConfigPopup() {
    if (g_openEmuCfg) { ImGui::OpenPopup("Achievement list for the emulator"); g_openEmuCfg = false; }
    BeginModalCentered(Sc(600));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (!ImGui::BeginPopupModal("Achievement list for the emulator", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    Game* g = FindGame(g_emuCfgFor);
    EmuCfgInfo info = g ? EmuConfigFor(*g) : EmuCfgInfo();
    if (!g || !info.emulator) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    const SchemaEntry* se = EmuSchema(info.appid);
    int st = g_emuCfgState;
    ImGui::PushTextWrapPos(Sc(556));
    ImGui::PushFont(F_Bold); ImGui::TextWrapped("%s (Steam app %d)", g->name.c_str(), info.appid); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    bool ready = se && se->state == 2 && !se->defs.empty();
    if (st == 2 || st == 3) {
        std::lock_guard<std::mutex> lk(g_emuCfgMx);
        ImGui::TextColored(st == 2 ? ImVec4(0.45f, 0.85f, 0.55f, 1) : ImVec4(0.95f, 0.45f, 0.40f, 1), "%s", g_emuCfgMsg.c_str());
        if (st == 2) ImGui::TextWrapped("Start the game again - the emulator reads the list when the game starts. From then on every unlock is "
                                        "recorded and shows up here. Ones you got before only count once the game unlocks them again "
                                        "(some games re-check when you load a save).");
    } else if (st == 1) ImGui::TextColored(V4(S.accent), "Writing the list and downloading the pictures...");
    else if (!se || se->state <= 1) ImGui::TextColored(V4(S.accent), "Getting the achievement list from Steam's public page...");
    else if (se->state == 3) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "Couldn't get it: %s", se->err.c_str());
    else if (ready) {
        int hidden = 0; for (auto& d : se->defs) hidden += d.hidden;
        ImGui::TextWrapped("Steam lists %d achievements%s for it:", (int)se->defs.size(), hidden ? Fmt(" (%d hidden)", hidden).c_str() : "");
        if (ImGui::BeginChild("##emucfglist", ImVec2(Sc(556), Sc(std::min(8, (int)se->defs.size()) * 22 + 8)), true)) {
            for (auto& d : se->defs) {
                ImGui::TextUnformatted(d.name.c_str());
                ImGui::SameLine(); ImGui::TextDisabled("%s%s", d.api.c_str(), d.hidden ? "  (hidden)" : "");
            }
        }
        ImGui::EndChild();
        ImGui::PushFont(F_Small);
        ImGui::TextDisabled("Written to: %s", W2U((info.settings / L"achievements.json").wstring()).c_str());
        ImGui::TextDisabled("Pictures go into steam_settings\\images. Nothing else in the game folder is touched.");
        ImGui::PopFont();
    }
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    if (st == 0 && ready) {
        if (AccentButton("Write it")) WriteEmuConfig(g->id, info.settings, info.appid, se->defs, S.metaTestBase);
        ImGui::SameLine();
    }
    if (ImGui::Button(st == 2 ? "Done" : "Close") || (st != 1 && ImGui::IsKeyPressed(ImGuiKey_Escape))) { if (st != 1) { g_emuCfgState = 0; ImGui::CloseCurrentPopup(); } }
    ImGui::EndPopup();
}
