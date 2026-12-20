// ------------------------------------------------------------------ v60 part 2
// Add to Steam, update check, bug report zip, SteamGridDB art picker.
// (included from main.cpp, after extras.inc)

#define AOCD_VERSION "1.1.0"
#include <xinput.h>

// ================================================================ Add to Steam (as a non-Steam game)
// Steam keeps non-Steam games in userdata\<account>\config\shortcuts.vdf (binary VDF). The entry starts ANTI OCD with
// --play <id>, so playtime, backups and recording work when you start the game from Steam / Big Picture / the Deck UI.
// Steam rewrites that file when it closes, so it has to be closed while ANTI OCD adds the entry. A copy of the old file
// is kept next to it (shortcuts.vdf.before-anti-ocd).
namespace bvdf {
static bool SkipObj(const std::string& d, size_t& p) {          // p after the object's key; stops after its 0x08
    while (p < d.size()) {
        uint8_t t = (uint8_t)d[p++];
        if (t == 8) return true;
        size_t z = d.find('\0', p); if (z == std::string::npos) return false; p = z + 1;     // key
        if (t == 0) { if (!SkipObj(d, p)) return false; }
        else if (t == 1) { z = d.find('\0', p); if (z == std::string::npos) return false; p = z + 1; }
        else if (t == 2) p += 4;
        else if (t == 7) p += 8;
        else return false;
    }
    return false;
}
}
static bool SteamRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0); bool r = false;
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) do { if (!_wcsicmp(pe.szExeFile, L"steam.exe")) r = true; } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
    return r;
}
static fs::path SteamDir() {
    HKEY h; wchar_t b[MAX_PATH] = {}; DWORD bl = sizeof(b);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &h) == ERROR_SUCCESS) { RegQueryValueExW(h, L"SteamPath", nullptr, nullptr, (BYTE*)b, &bl); RegCloseKey(h); }
    return b[0] ? fs::path(b) : fs::path();
}
// The Steam account used last (its userdata folder)
static fs::path SteamUserConfig() {
    fs::path ud = SteamDir() / L"userdata"; std::error_code ec;
    fs::path best; int64_t bestT = -1;
    for (auto& e : fs::directory_iterator(ud, fs::directory_options::skip_permission_denied, ec)) {
        std::wstring n = e.path().filename().wstring();
        if (!e.is_directory(ec) || n == L"0" || n.find_first_not_of(L"0123456789") != std::wstring::npos) continue;
        int64_t t = FileWriteUnix(e.path() / L"config" / L"localconfig.vdf");
        if (t > bestT) { bestT = t; best = e.path() / L"config"; }
    }
    return best;
}
static void AddToSteam(const Game& g) {
    if (SteamDir().empty()) { PushToast("Steam isn't installed", 2); return; }
    if (SteamRunning()) { PushToast("Close Steam first (Steam > Exit) - it overwrites its list of non-Steam games when it closes", 2); return; }
    fs::path cfg = SteamUserConfig();
    if (cfg.empty()) { PushToast("Couldn't find your Steam account's folder (log into Steam once first)", 2); return; }
    fs::path file = cfg / L"shortcuts.vdf";
    std::string d; std::error_code ec;
    bool exists = fs::exists(file, ec);
    if (exists && !ReadFileAll(file, d)) { PushToast("Couldn't read Steam's shortcuts.vdf", 2); return; }
    std::string launch = "--play " + g.id;
    if (exists && d.find(launch) != std::string::npos) { PushToast(g.name + " is already in Steam", 0); return; }
    // count the entries ("0", "1", ...) and check the file is what we expect
    int count = 0;
    if (exists) {
        const std::string head = std::string("\0shortcuts\0", 11);
        if (d.compare(0, head.size(), head) != 0 || d.size() < 13 || d.substr(d.size() - 2) != "\x08\x08") { PushToast("Steam's shortcuts.vdf looks different than expected - not touching it", 2); return; }
        size_t p = head.size();
        while (p < d.size() && (uint8_t)d[p] == 0) {
            p++; size_t z = d.find('\0', p); if (z == std::string::npos) break; p = z + 1;
            if (!bvdf::SkipObj(d, p)) { PushToast("Couldn't read Steam's shortcuts.vdf - not touching it", 2); return; }
            count++;
        }
    } else d = std::string("\0shortcuts\0", 11) + "\x08\x08";
    auto str = [](std::string& o, const char* k, const std::string& v) { o += '\x01'; o += k; o += '\0'; o += v; o += '\0'; };
    auto i32 = [](std::string& o, const char* k, uint32_t v) { o += '\x02'; o += k; o += '\0'; o.append((const char*)&v, 4); };
    std::string exe = W2U(ExePathW()), name = g.name;
    std::string target = "\"" + exe + "\"";
    uint32_t appid = (uint32_t)mz_crc32(MZ_CRC32_INIT, (const unsigned char*)(target + name).data(), (target + name).size()) | 0x80000000u;
    std::string e;
    e += '\0'; e += std::to_string(count); e += '\0';
    i32(e, "appid", appid);
    str(e, "AppName", name);
    str(e, "Exe", target);
    str(e, "StartDir", "\"" + W2U(ExeDir().wstring()) + "\"");
    str(e, "icon", W2U(ExpandEnv(U2W(g.exe))));
    str(e, "ShortcutPath", "");
    str(e, "LaunchOptions", launch);
    i32(e, "IsHidden", 0); i32(e, "AllowDesktopConfig", 1); i32(e, "AllowOverlay", 1); i32(e, "OpenVR", 0); i32(e, "Devkit", 0);
    str(e, "DevkitGameID", ""); i32(e, "DevkitOverrideAppID", 0); i32(e, "LastPlayTime", 0); str(e, "FlatpakAppID", "");
    e += '\0'; e += "tags"; e += '\0'; e += '\x08';
    e += '\x08';
    std::string out = d.substr(0, d.size() - 2) + e + "\x08\x08";
    if (exists) { fs::path bk = file; bk += L".before-anti-ocd"; if (!fs::exists(bk, ec)) fs::copy_file(file, bk, ec); }
    if (!WriteFileAtomic(file, out)) { PushToast("Couldn't write Steam's shortcuts.vdf", 2); return; }
    // Steam's library art for it: the cover / banner ANTI OCD has
    fs::path grid = cfg / L"grid"; fs::create_directories(grid, ec);
    auto art = [&](const std::string& f, const std::wstring& suffix) {
        if (f.empty()) return;
        fs::path src = fs::path(f).is_absolute() ? fs::path(U2W(f)) : ArtDir() / U2W(f);
        if (fs::exists(src, ec)) fs::copy_file(src, grid / (std::to_wstring(appid) + suffix + src.extension().wstring()), fs::copy_options::overwrite_existing, ec);
    };
    std::string cover = g.customCover, banner = g.customBanner;
    if (cover.empty() && g.meta.is_object()) cover = g.meta.value("cover", std::string());
    if (banner.empty() && g.meta.is_object()) banner = g.meta.value("banner", std::string());
    art(cover, L"p"); art(banner, L"_hero");
    PushToast(g.name + " added to Steam - it shows up in your library next time Steam starts", 1);
}

// ================================================================ update check (GitHub releases)
static std::string g_updTag, g_updUrl; static std::atomic<int> g_updState{0};   // 0 nothing, 1 checking, 2 newer one, 3 up to date, 4 failed
static std::vector<int> VerParts(std::string v) {
    std::vector<int> o; if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
    for (size_t p = 0; p < v.size();) { o.push_back(atoi(v.c_str() + p)); size_t d = v.find('.', p); if (d == std::string::npos) break; p = d + 1; }
    return o;
}
static bool NewerVersion(const std::string& a, const std::string& b) { return VerParts(a) > VerParts(b); }
static void CheckUpdate(bool manual) {
    if (S.updateRepo.empty() || g_updState == 1) { if (manual && S.updateRepo.empty()) PushToast("Type the GitHub repository first (owner/name)", 2); return; }
    g_updState = 1;
    std::string repo = S.updateRepo, skip = manual ? std::string() : S.updateSkip;
    std::thread([repo, skip, manual]() {
        auto r = HttpDo(L"GET", "https://api.github.com/repos/" + repo + "/releases/latest", {L"Accept: application/vnd.github+json"}, "");
        if (r.status != 200) { g_updState = 4; if (manual) PushToast(r.status == 404 ? "No releases found on " + repo : "Couldn't reach GitHub", 2); return; }
        try {
            json j = json::parse(r.body);
            std::string tag = j.value("tag_name", std::string()), url = j.value("html_url", std::string());
            if (!tag.empty() && NewerVersion(tag, AOCD_VERSION) && tag != skip) {
                g_updTag = tag; g_updUrl = url; g_updState = 2;
                PushToast("ANTI OCD " + tag + " is out - Settings > Data", 1);
            } else { g_updState = 3; if (manual) PushToast("You have the newest version (" AOCD_VERSION ")", 1); }
        } catch (...) { g_updState = 4; }
    }).detach();
}
static void TickUpdate() {
    static ULONGLONG next = 30000;               // 30 s after start, then once a day
    if (!S.updateCheck || S.updateRepo.empty() || GetTickCount64() < next) return;
    next = GetTickCount64() + 24ull * 3600 * 1000;
    CheckUpdate(false);
}

// ================================================================ bug report
static void MakeBugReport(bool withLibrary) {
    PWSTR desk = nullptr; fs::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desk))) { dir = desk; CoTaskMemFree(desk); } else dir = DataDir();
    fs::path zipPath = dir / U2W("ANTI OCD bug report " + FmtDate(NowUnix(), "%Y-%m-%d %H-%M") + ".zip");
    mz_zip_archive z{};
    if (!mz_zip_writer_init_file(&z, W2U(zipPath.wstring()).c_str(), 0)) { PushToast("Couldn't create the bug report", 2); return; }
    auto addFile = [&](const fs::path& f, const std::string& as) { std::string d; if (ReadWholeShared(f, d, 64ull << 20)) mz_zip_writer_add_mem(&z, as.c_str(), d.data(), d.size(), MZ_BEST_COMPRESSION); };
    for (auto* n : {L"crash.log", L"recorder.log"}) addFile(DataDir() / n, W2U(n));
    // settings without passwords / keys
    {
        std::string d;
        if (ReadFileAll(DataDir() / L"settings.json", d)) {
            try {
                json j = json::parse(d);
                for (auto* k : {"obsPasswordEnc", "igdbSecretEnc", "sgdbKeyEnc", "igdbClientId", "obsPassword", "igdbSecret", "sgdbKey"}) if (j.contains(k)) j[k] = "(removed)";
                std::string t = j.dump(2); mz_zip_writer_add_mem(&z, "settings.json", t.data(), t.size(), MZ_BEST_COMPRESSION);
            } catch (...) {}
        }
    }
    if (withLibrary) addFile(DataDir() / L"library.json", "library.json");
    // about this PC
    {
        std::string info = "ANTI OCD " AOCD_VERSION "\r\n";
        OSVERSIONINFOEXW v{sizeof(v)};
        typedef LONG (WINAPI* RtlGetVersionFn)(OSVERSIONINFOEXW*);
        if (auto fn = (RtlGetVersionFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")) fn(&v);
        info += Fmt("Windows %lu.%lu build %lu\r\n", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber);
        DISPLAY_DEVICEW dd{sizeof(dd)};
        for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); i++) if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) info += "GPU: " + W2U(dd.DeviceString) + "\r\n";
        MEMORYSTATUSEX ms{sizeof(ms)}; GlobalMemoryStatusEx(&ms);
        info += Fmt("RAM: %.1f GB\r\nScreens: %d\r\nGames in library: %d\r\n", ms.ullTotalPhys / 1073741824.0, GetSystemMetrics(SM_CMONITORS), (int)G.size());
        info += "Data folder: " + W2U(DataDir().wstring()) + "\r\n";
        mz_zip_writer_add_mem(&z, "about this PC.txt", info.data(), info.size(), MZ_BEST_COMPRESSION);
    }
    bool ok = mz_zip_writer_finalize_archive(&z); mz_zip_writer_end(&z);
    if (!ok) { PushToast("Couldn't finish the bug report", 2); return; }
    PushToast("Bug report saved on your Desktop - attach it to a GitHub issue", 1);
    std::wstring arg = L"/select,\"" + zipPath.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
}

// ================================================================ SteamGridDB art picker
struct SgThumb { std::string url, thumb; int id = 0; fs::path file; ID3D11ShaderResourceView* tex = nullptr; int w = 0, h = 0; bool loaded = false; };
static std::mutex g_sgMx;
static std::vector<SgThumb> g_sgList;
static std::atomic<int> g_sgState{0};        // 0 idle, 1 searching, 2 list ready, 3 failed, 4 downloading the picked one
static std::string g_sgMsg, g_sgPicked;      // picked: the file name in the art folder, when done
static int g_sgKind = 0;                     // 0 cover, 1 banner, 2 logo, 3 icon
static std::atomic<int> g_sgGen{0};         // which search is the current one
static std::string g_sgFor; static bool g_openSg = false;
static void SgClear() {
    g_sgGen++;                               // a search still running stops
    std::lock_guard<std::mutex> lk(g_sgMx);
    for (auto& t : g_sgList) if (t.tex) t.tex->Release();
    g_sgList.clear();
}
static void SgSearch(const std::string& name, int sgdbId, int steamId, int kind) {
    SgClear(); g_sgState = 1; g_sgMsg = "Looking on SteamGridDB...";
    std::string key = S.sgdbKey, tb = S.metaTestBase;
    int gen = ++g_sgGen;
    std::thread([=]() {
        std::vector<std::wstring> h = {L"Authorization: Bearer " + U2W(key)};
        int id = sgdbId;
        if (!id && steamId) { auto r = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/games/steam/" + std::to_string(steamId), tb), h, ""); try { if (r.status == 200) id = json::parse(r.body)["data"].value("id", 0); } catch (...) {} }
        if (!id) { auto r = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/search/autocomplete/" + UrlEnc(name), tb), h, ""); try { auto j = json::parse(r.body); if (j["data"].size()) id = j["data"][0].value("id", 0); } catch (...) {} }
        if (gen != g_sgGen) return;
        if (!id) { g_sgMsg = "SteamGridDB doesn't know this game (or the API key is wrong)"; g_sgState = 3; return; }
        static const char* ep[] = {"grids", "heroes", "logos", "icons"};
        std::string q = kind == 0 ? "?dimensions=600x900&nsfw=false" : "?nsfw=false";
        auto r = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/" + std::string(ep[kind]) + "/game/" + std::to_string(id) + q, tb), h, "");
        std::vector<SgThumb> list;
        try { json jr = json::parse(r.body); for (auto& x : jr["data"]) { if (list.size() >= 30) break; SgThumb t; t.url = x.value("url", std::string()); t.thumb = x.value("thumb", t.url); t.id = x.value("id", 0); if (!t.url.empty()) list.push_back(t); } } catch (...) {}
        if (gen != g_sgGen) return;
        if (list.empty()) { g_sgMsg = "No pictures of this kind yet"; g_sgState = 3; return; }
        fs::path cache = DataDir() / L"cache" / L"sgdb"; std::error_code ec; fs::create_directories(cache, ec);
        { std::lock_guard<std::mutex> lk(g_sgMx); if (gen != g_sgGen) return; g_sgList = list; }
        g_sgState = 2; g_sgMsg.clear();
        for (size_t i = 0; i < list.size(); i++) {       // thumbnails, one by one
            if (gen != g_sgGen) return;
            auto tr = HttpDo(L"GET", list[i].thumb, {}, "", 20000);
            if (tr.status != 200 || tr.body.empty()) continue;
            std::string ext = list[i].thumb.find(".png") != std::string::npos ? ".png" : list[i].thumb.find(".webp") != std::string::npos ? ".webp" : ".jpg";
            fs::path f = cache / U2W("t" + std::to_string(list[i].id) + ext);
            if (!WriteFileAtomic(f, tr.body)) continue;
            std::lock_guard<std::mutex> lk(g_sgMx);
            if (gen == g_sgGen && i < g_sgList.size() && g_sgList[i].id == list[i].id) g_sgList[i].file = f;
        }
    }).detach();
}
static void SgPick(const SgThumb& t) {
    g_sgState = 4; g_sgMsg = "Downloading...";
    std::string url = t.url; int id = t.id; int kind = g_sgKind;
    std::thread([url, id, kind]() {
        auto r = HttpDo(L"GET", url, {}, "", 60000);
        if (r.status != 200 || r.body.empty()) { g_sgMsg = "Download failed"; g_sgState = 2; return; }
        std::string ext = url.find(".png") != std::string::npos ? ".png" : url.find(".webp") != std::string::npos ? ".webp" : ".jpg";
        std::string name = "sgdb_" + std::string(kind == 0 ? "cover_" : kind == 1 ? "banner_" : kind == 2 ? "logo_" : "icon_") + std::to_string(id) + ext;
        std::error_code ec; fs::create_directories(ArtDir(), ec);
        if (!WriteFileAtomic(ArtDir() / U2W(name), r.body)) { g_sgMsg = "Couldn't save it"; g_sgState = 2; return; }
        std::lock_guard<std::mutex> lk(g_sgMx);
        g_sgPicked = name; g_sgState = 5;
    }).detach();
}
// Opens from the Edit window; puts the picked file into the draft
static void DrawSgPicker(Game& d) {
    if (g_openSg) {
        ImGui::OpenPopup("Pictures from SteamGridDB"); g_openSg = false;
        SgSearch(d.name, d.meta.is_object() ? d.meta.value("sgdbId", 0) : 0, d.steamAppId, g_sgKind);
    }
    ImGui::SetNextWindowSize(ImVec2(Sc(820), Sc(620)), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Pictures from SteamGridDB", nullptr, ImGuiWindowFlags_NoSavedSettings)) return;
    static const char* kinds[] = {"Covers", "Banners"};
    for (int i = 0; i < 2; i++) {
        if (i) ImGui::SameLine();
        bool on = g_sgKind == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, V4(S.accent, 0.85f));
        if (ImGui::Button(kinds[i]) && !on) { g_sgKind = i; SgSearch(d.name, d.meta.is_object() ? d.meta.value("sgdbId", 0) : 0, d.steamAppId, i); }
        if (on) ImGui::PopStyleColor();
    }
    ImGui::SameLine(); ImGui::TextDisabled("  %s", g_sgMsg.c_str());
    int st = g_sgState;
    if (st == 5) {
        { std::lock_guard<std::mutex> lk(g_sgMx); if (g_sgKind == 0) d.customCover = g_sgPicked; else d.customBanner = g_sgPicked; }
        g_sgState = 0; g_sgMsg.clear();
        ImGui::CloseCurrentPopup(); ImGui::EndPopup();
        SgClear();
        PushToast("Picture picked - press Save in the Edit window to keep it", 1);
        return;
    }
    ImGui::BeginChild("##sggrid", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() - Sc(6)), true);
    {
        std::lock_guard<std::mutex> lk(g_sgMx);
        float tw = g_sgKind == 0 ? Sc(140) : Sc(250), th = g_sgKind == 0 ? Sc(210) : Sc(81);
        int per = std::max(1, (int)((ImGui::GetContentRegionAvail().x + Sc(8)) / (tw + Sc(8))));
        int budget = 3;                          // pictures decoded per frame - the window stays smooth while they come in
        for (size_t i = 0; i < g_sgList.size(); i++) {
            auto& t = g_sgList[i];
            if (!t.loaded && !t.file.empty() && budget > 0) { budget--; t.loaded = true; t.tex = LoadImageTexture(t.file, t.w, t.h, 400); }
            if (i % per) ImGui::SameLine(0, Sc(8));
            ImGui::PushID((int)i);
            ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##t", ImVec2(tw, th)) && st == 2) SgPick(t);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            if (t.tex) dl->AddImage((ImTextureID)t.tex, p, ImVec2(p.x + tw, p.y + th));
            else { dl->AddRectFilled(p, ImVec2(p.x + tw, p.y + th), U32(V4(S.panel2))); dl->AddText(ImVec2(p.x + Sc(8), p.y + Sc(8)), U32(V4(S.dim)), "..."); }
            if (ImGui::IsItemHovered()) dl->AddRect(p, ImVec2(p.x + tw, p.y + th), U32(V4(S.accent)), 0, 0, Sc(3));
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) { ImGui::CloseCurrentPopup(); SgClear(); g_sgState = 0; }
    ImGui::EndPopup();
}

// ================================================================ Settings > Data: updates + bug report
static void DrawUpdateAndReport(bool& changed) {
    SectionLabel("UPDATES");
    ImGui::TextDisabled("This is ANTI OCD " AOCD_VERSION ".");
    changed |= ImGui::Checkbox("Check GitHub for a newer version once a day", &S.updateCheck);
    ImGui::SetNextItemWidth(Sc(300));
    changed |= ImGui::InputTextWithHint("GitHub repository##updrepo", "owner/name, e.g. yourname/ANTI-OCD", &S.updateRepo);
    if (ImGui::Button(g_updState == 1 ? "Checking..." : "Check now")) CheckUpdate(true);
    if (g_updState == 2) {
        ImGui::SameLine();
        ImGui::TextColored(V4(S.accent), "%s is out", g_updTag.c_str());
        ImGui::SameLine(); if (AccentButton("Open the download page")) OpenInExplorer(U2W(g_updUrl));
        ImGui::SameLine(); if (ImGui::SmallButton("Skip this version")) { S.updateSkip = g_updTag; g_updState = 3; changed = true; }
    }
    ImGui::PushFont(F_Small); ImGui::TextDisabled("Only asks GitHub for the latest release's version number - nothing about you is sent."); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    SectionLabel("SOMETHING WRONG?");
    static bool withLib = false;
    if (ImGui::Button("Make a bug report")) MakeBugReport(withLib);
    ImGui::SameLine(); ImGui::Checkbox("include my library (game list and playtime)", &withLib);
    ImGui::PushFont(F_Small); ImGui::PushTextWrapPos(Sc(580));
    ImGui::TextDisabled("Zips the crash and recorder logs, your settings (passwords and keys removed) and basic info about this PC "
                        "(Windows version, graphics card) onto your Desktop, for a GitHub issue.");
    ImGui::PopTextWrapPos(); ImGui::PopFont();
}

// ================================================================ controller: Back + Start brings ANTI OCD to the front
static void TickController() {
    if (!S.controllerFront) return;
    static ULONGLONG next = 0; static bool was = false;
    typedef DWORD (WINAPI* GetStateFn)(DWORD, XINPUT_STATE*);
    static GetStateFn get = nullptr; static bool tried = false;
    if (!tried) { tried = true; HMODULE m = LoadLibraryW(L"xinput1_4.dll"); if (!m) m = LoadLibraryW(L"xinput9_1_0.dll"); if (m) get = (GetStateFn)(void*)GetProcAddress(m, "XInputGetState"); }
    if (!get || GetTickCount64() < next) return;
    next = GetTickCount64() + 100;
    bool down = false;
    for (DWORD i = 0; i < 4; i++) { XINPUT_STATE st{}; if (get(i, &st) == ERROR_SUCCESS && (st.Gamepad.wButtons & (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) == (XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_START)) down = true; }
    if (down && !was) { ShowMainWindow(); SetForegroundWindow(g_hwnd); }
    was = down;
}

// ================================================================ emulators / ROM library
struct EmuPreset { const char* name; const char* exe; const char* args; const char* exts; };
static const EmuPreset kEmuPresets[] = {
    {"PlayStation (DuckStation)", "duckstation-qt-x64-ReleaseLTCG.exe", "-fullscreen -batch -- \"{rom}\"", "cue,chd,iso,m3u,pbp,ecm"},
    {"PlayStation 2 (PCSX2)", "pcsx2-qt.exe", "-fullscreen -batch -- \"{rom}\"", "iso,chd,cso,zso,gz"},
    {"PlayStation 3 (RPCS3)", "rpcs3.exe", "--no-gui \"{rom}\"", "eboot.bin"},
    {"PlayStation 4 (shadPS4)", "shadPS4.exe", "-g \"{rom}\"", "eboot.bin"},
    {"PSP (PPSSPP)", "PPSSPPWindows64.exe", "\"{rom}\"", "iso,cso,chd,pbp"},
    {"GameCube / Wii (Dolphin)", "Dolphin.exe", "-b -e \"{rom}\"", "iso,gcm,rvz,wbfs,ciso,gcz,wad"},
    {"Wii U (Cemu)", "Cemu.exe", "-f -g \"{rom}\"", "wud,wux,wua,rpx"},
    {"Switch (Ryujinx)", "Ryujinx.exe", "\"{rom}\"", "nsp,xci"},
    {"Xbox (xemu)", "xemu.exe", "-full-screen -dvd_path \"{rom}\"", "iso,xiso"},
    {"DS (melonDS)", "melonDS.exe", "-f \"{rom}\"", "nds"},
    {"Game Boy / GBA (mGBA)", "mGBA.exe", "-f \"{rom}\"", "gba,gb,gbc"},
    {"RetroArch", "retroarch.exe", "-f -L \"cores\\snes9x_libretro.dll\" \"{rom}\"", "sfc,smc,zip"},
    {"Something else", "", "\"{rom}\"", ""},
};
static std::string CleanRomName(const fs::path& p) {
    std::string stem = W2U(p.stem().wstring());
    if (LowerU(stem) == "eboot") {                       // PS3/PS4 folder games: the folder's name
        for (fs::path d = p.parent_path(); !d.empty() && d != d.parent_path(); d = d.parent_path()) {
            std::string n = LowerU(W2U(d.filename().wstring()));
            if (n != "usrdir" && n != "ps3_game" && n != "sce_sys") { stem = W2U(d.filename().wstring()); break; }
        }
    }
    std::string o; int depth = 0;
    for (char c : stem) {
        if (c == '(' || c == '[') { depth++; continue; }
        if (c == ')' || c == ']') { if (depth) depth--; continue; }
        if (!depth) o += (c == '_' ? ' ' : c);
    }
    std::string r; for (char c : o) if (!(c == ' ' && (r.empty() || r.back() == ' '))) r += c;
    while (!r.empty() && r.back() == ' ') r.pop_back();
    return r.empty() ? stem : r;
}
// Finds the ROMs in an emulator's folder and adds the new ones. Returns how many were added.
static int ScanRoms(const Settings::Emu& e) {
    std::error_code ec;
    fs::path dir = fs::path(ExpandEnv(U2W(e.romDir)));
    if (e.exe.empty() || !fs::is_directory(dir, ec)) { PushToast("Set the emulator's .exe and ROM folder first", 2); return 0; }
    std::set<std::string> exts;
    { std::string cur; for (char c : LowerU(e.exts) + ",") { if (c == ',' || c == ' ') { if (!cur.empty()) exts.insert(cur[0] == '.' ? cur.substr(1) : cur); cur.clear(); } else cur += c; } }
    std::set<std::wstring> have;
    for (auto* list : {&G, &R}) for (auto& g : *list) if (!g.romPath.empty()) have.insert(LowerW(ExpandEnv(U2W(g.romPath))));
    std::vector<fs::path> roms;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it.depth() > 5) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::string fn = LowerU(W2U(it->path().filename().wstring())), ext = LowerU(W2U(it->path().extension().wstring()));
        if (!ext.empty()) ext.erase(0, 1);
        if (!exts.count(ext) && !exts.count(fn)) continue;
        roms.push_back(it->path());
    }
    // a .cue / .m3u stands for its .bin / discs: skip those listed inside it
    std::set<std::wstring> skip;
    for (auto& r : roms) {
        std::wstring x = LowerW(r.extension().wstring());
        if (x != L".m3u" && x != L".cue") continue;
        std::string t; if (!ReadFileAll(r, t)) continue;
        for (size_t p = 0; p < t.size();) {
            size_t n = t.find('\n', p); if (n == std::string::npos) n = t.size();
            std::string l = t.substr(p, n - p); p = n + 1;
            while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
            if (x == L".cue") { size_t a = l.find('"'), b = l.rfind('"'); if (l.rfind("FILE", 0) != 0 || a == std::string::npos || b <= a) continue; l = l.substr(a + 1, b - a - 1); }
            if (!l.empty() && l[0] != '#') skip.insert(LowerW((r.parent_path() / U2W(l)).wstring()));
        }
    }
    int added = 0;
    for (auto& r : roms) {
        std::wstring key = LowerW(r.wstring());
        if (skip.count(key) || have.count(key)) continue;
        Game g; g.id = NewId(); g.name = CleanRomName(r); g.exe = e.exe; g.added = NowUnix();
        g.romPath = W2U(r.wstring());
        std::string a = e.args.empty() ? std::string("\"{rom}\"") : e.args;
        for (size_t p; (p = a.find("{rom}")) != std::string::npos;) a.replace(p, 5, g.romPath);
        g.args = a;
        if (S.emuShelves && !e.name.empty()) {
            g.shelves.push_back(e.name);
            if (std::find(S.shelves.begin(), S.shelves.end(), e.name) == S.shelves.end()) S.shelves.push_back(e.name);
        }
        G.push_back(g); have.insert(key); added++;
    }
    if (added) { SaveLibrary(); SaveSettings(); }
    PushToast(added ? Fmt("Added %d game%s from %s", added, added == 1 ? "" : "s", e.name.c_str()) : "No new ROMs in " + W2U(dir.wstring()), added ? 1 : 0);
    return added;
}
static void DrawEmulatorsTab(bool& changed) {
    ImGui::PushFont(F_Small); ImGui::PushTextWrapPos(Sc(600));
    ImGui::TextDisabled("Point ANTI OCD at an emulator and your ROM folder: every game in it becomes a game in your library, with "
                        "playtime, covers (IGDB knows console games), notes and recording - started straight into the game.");
    ImGui::PopTextWrapPos(); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    int del = -1;
    for (size_t i = 0; i < S.emus.size(); i++) {
        auto& e = S.emus[i];
        ImGui::PushID((int)i);
        SectionLabel(e.name.empty() ? "EMULATOR" : e.name.c_str());
        ImGui::SetNextItemWidth(Sc(300)); changed |= ImGui::InputText("Name (also its shelf)", &e.name);
        ImGui::SetNextItemWidth(Sc(450)); changed |= ImGui::InputTextWithHint("##exe", "the emulator's .exe", &e.exe);
        ImGui::SameLine(); if (ImGui::Button("Browse...##ex")) { std::string f = PickFileOpen(g_hwnd, L"Programs (*.exe)\0*.exe\0", L"The emulator's .exe"); if (!f.empty()) { e.exe = f; changed = true; } }
        ImGui::SetNextItemWidth(Sc(450)); changed |= ImGui::InputTextWithHint("##rom", "your ROM folder", &e.romDir);
        ImGui::SameLine(); if (ImGui::Button("Browse...##rd")) { std::string f = PickFolder(g_hwnd, e.romDir, L"The folder with your ROMs / games"); if (!f.empty()) { e.romDir = f; changed = true; } }
        ImGui::SetNextItemWidth(Sc(450)); changed |= ImGui::InputText("Start with", &e.args);
        HelpTip("The emulator's command line. {rom} becomes the game's file");
        ImGui::SetNextItemWidth(Sc(450)); changed |= ImGui::InputText("File types", &e.exts);
        HelpTip("Comma-separated extensions (or a file name like eboot.bin). A .cue / .m3u replaces the files it lists.");
        if (AccentButton("Find games")) { SaveSettings(); ScanRoms(e); }
        ImGui::SameLine(); if (ImGui::Button("Remove this emulator")) del = (int)i;
        ImGui::PushFont(F_Small); ImGui::TextDisabled("Removing it here doesn't remove its games from your library."); ImGui::PopFont();
        ImGui::PopID();
        ImGui::Dummy(ImVec2(0, Sc(6)));
    }
    if (del >= 0) { S.emus.erase(S.emus.begin() + del); changed = true; }
    static int preset = 0;
    ImGui::SetNextItemWidth(Sc(280));
    if (ImGui::BeginCombo("##preset", kEmuPresets[preset].name)) {
        for (int i = 0; i < (int)(sizeof(kEmuPresets) / sizeof(kEmuPresets[0])); i++) if (ImGui::Selectable(kEmuPresets[i].name, preset == i)) preset = i;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Add emulator")) {
        const EmuPreset& p = kEmuPresets[preset];
        std::string nm = p.name; size_t par = nm.find(" ("); if (par != std::string::npos && preset != (int)(sizeof(kEmuPresets) / sizeof(kEmuPresets[0])) - 1) nm = nm.substr(0, par);
        if (preset == (int)(sizeof(kEmuPresets) / sizeof(kEmuPresets[0])) - 1) nm = "Emulator";
        S.emus.push_back({nm, "", p.args, "", p.exts});
        if (p.exe[0]) { std::string f = PickFileOpen(g_hwnd, L"Programs (*.exe)\0*.exe\0", (L"Find " + U2W(p.exe)).c_str()); if (!f.empty()) S.emus.back().exe = f; }
        changed = true;
    }
    ImGui::Dummy(ImVec2(0, Sc(4)));
    changed |= ImGui::Checkbox("Put each emulator's games on a shelf named after it", &S.emuShelves);
}

// ================================================================ library export, lookups, cover collage
static void ExportLibraryCsv() {
    std::string f = PickFileSave(g_hwnd, L"CSV (*.csv)\0*.csv\0", L"ANTI OCD library.csv", L"csv", L"Export your library");
    if (f.empty()) return;
    auto q = [](const std::string& x) { std::string o = "\""; for (char c : x) { if (c == '"') o += '"'; o += c; } return o + "\""; };
    auto join = [](const std::vector<std::string>& v) { std::string o; for (auto& x : v) o += (o.empty() ? "" : ", ") + x; return o; };
    std::string out = "\xEF\xBB\xBFName,Hours played,Sessions,First played,Last played,Rating,Shelves,Genres,Status,Achievements,Executable,Save folder\r\n";
    for (auto* list : {&G}) for (auto& g : *list) {
        out += q(g.name) + "," + Fmt("%.2f", g.totalSeconds / 3600.0) + "," + std::to_string(g.sessions.size()) + "," +
               (g.firstPlayed ? FmtDate(g.firstPlayed, "%Y-%m-%d") : "") + "," + (g.lastPlayed ? FmtDate(g.lastPlayed, "%Y-%m-%d") : "") + "," +
               (g.rating ? std::to_string(g.rating) : "") + "," + q(join(g.shelves)) + "," + q(join(g.genres)) + "," +
               (g.archivedAt ? "archived" : "library") + "," + (g.achTotal ? Fmt("%d/%d", g.achUnlocked, g.achTotal) : "") + "," +
               q(g.exe) + "," + q(g.saveDir) + "\r\n";
    }
    if (WriteFileAtomic(fs::path(U2W(f)), out)) PushToast("Library exported: " + W2U(fs::path(U2W(f)).filename().wstring()), 1);
    else PushToast("Couldn't write " + f, 2);
}
static void LookupMenu(const Game& g) {
    if (!ImGui::BeginMenu("Look it up")) return;
    std::string n = UrlEnc(g.name);
    if (ImGui::MenuItem("PCGamingWiki (fixes, save locations)")) OpenInExplorer(U2W("https://www.pcgamingwiki.com/w/index.php?search=" + n));
    if (ImGui::MenuItem("Nexus Mods")) OpenInExplorer(U2W("https://www.nexusmods.com/search/?gsearch=" + n + "&gsearchtype=games"));
    if (ImGui::MenuItem("HowLongToBeat")) OpenInExplorer(U2W("https://howlongtobeat.com/?q=" + n));
    if (g.steamAppId && ImGui::MenuItem("Steam store page")) OpenInExplorer(U2W("https://store.steampowered.com/app/" + std::to_string(g.steamAppId)));
    if (g.steamAppId && ImGui::MenuItem("SteamDB")) OpenInExplorer(U2W("https://steamdb.info/app/" + std::to_string(g.steamAppId) + "/"));
    if (ImGui::MenuItem("YouTube")) OpenInExplorer(U2W("https://www.youtube.com/results?search_query=" + n));
    if (ImGui::MenuItem("Walkthroughs (Google)")) OpenInExplorer(U2W("https://www.google.com/search?q=" + n + "+walkthrough"));
    ImGui::EndMenu();
}
// One picture with the covers of your most-played games
static void MakeCollage(int cols, int count, bool withArchived, bool withNames) {
    std::vector<const Game*> v;
    for (auto& g : G) if ((withArchived || !g.archivedAt) && g.totalSeconds > 0) v.push_back(&g);
    std::sort(v.begin(), v.end(), [](const Game* a, const Game* b) { return a->totalSeconds > b->totalSeconds; });
    if ((int)v.size() > count) v.resize(count);
    if (v.empty()) { PushToast("Play something first - the collage shows your most-played games", 0); return; }
    if (!g_gdipToken) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr); }
    int cw = 300, ch = 450, gap = 12, label = withNames ? 44 : 0;
    int rows = ((int)v.size() + cols - 1) / cols;
    int W = cols * cw + (cols + 1) * gap, H = rows * (ch + label) + (rows + 1) * gap;
    Gdiplus::Bitmap bmp(W, H, PixelFormat32bppARGB);
    Gdiplus::Graphics gr(&bmp);
    gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    gr.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    gr.Clear(Gdiplus::Color(255, (BYTE)(S.bg[0] * 255), (BYTE)(S.bg[1] * 255), (BYTE)(S.bg[2] * 255)));
    Gdiplus::FontFamily ff(L"Segoe UI");
    std::unique_ptr<Gdiplus::FontFamily> fb; Gdiplus::FontFamily* fam = &ff;
    if (ff.GetLastStatus() != Gdiplus::Ok) { fb.reset(Gdiplus::FontFamily::GenericSansSerif()->Clone()); fam = fb.get(); }
    Gdiplus::Font fName(fam, 17, Gdiplus::FontStyleBold, Gdiplus::UnitPixel), fTime(fam, 14, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush white(Gdiplus::Color(240, 255, 255, 255)), dim(Gdiplus::Color(170, 255, 255, 255)), box(Gdiplus::Color(255, 40, 40, 44));
    Gdiplus::StringFormat sf; sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter); sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    std::error_code ec;
    for (size_t i = 0; i < v.size(); i++) {
        const Game& g = *v[i];
        int x = gap + (int)(i % cols) * (cw + gap), y = gap + (int)(i / cols) * (ch + label + gap);
        std::string c = !g.customCover.empty() ? g.customCover : (g.meta.is_object() ? g.meta.value("cover", std::string()) : std::string());
        bool drew = false;
        if (!c.empty() && fs::exists(ArtDir() / U2W(c), ec)) {
            Gdiplus::Bitmap img((ArtDir() / U2W(c)).c_str());
            if (img.GetLastStatus() == Gdiplus::Ok && img.GetWidth() && img.GetHeight()) {
                // fill the cell, cropping the extra
                float sx = (float)img.GetWidth() / cw, sy = (float)img.GetHeight() / ch, s = std::min(sx, sy);
                float srcW = cw * s, srcH = ch * s;
                gr.DrawImage(&img, Gdiplus::RectF((float)x, (float)y, (float)cw, (float)ch), (img.GetWidth() - srcW) / 2, (img.GetHeight() - srcH) / 2, srcW, srcH, Gdiplus::UnitPixel);
                drew = true;
            }
        }
        if (!drew) { gr.FillRectangle(&box, x, y, cw, ch); gr.DrawString(U2W(g.name).c_str(), -1, &fName, Gdiplus::RectF((float)x + 12, (float)y + ch - 40, (float)cw - 24, 30), &sf, &white); }
        if (withNames) {
            gr.DrawString(U2W(g.name).c_str(), -1, &fName, Gdiplus::RectF((float)x, (float)(y + ch + 4), (float)cw, 22), &sf, &white);
            gr.DrawString(U2W(FmtDuration(g.totalSeconds)).c_str(), -1, &fTime, Gdiplus::RectF((float)x, (float)(y + ch + 24), (float)cw, 20), &sf, &dim);
        }
    }
    PWSTR desk = nullptr; fs::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desk))) { dir = desk; CoTaskMemFree(desk); } else dir = DataDir();
    fs::path out = dir / U2W("ANTI OCD collage " + FmtDate(NowUnix(), "%Y-%m-%d") + ".png");
    CLSID cl;
    if (EncoderClsid(L"image/png", &cl) && bmp.Save(out.c_str(), &cl, nullptr) == Gdiplus::Ok) {
        PushToast("Collage saved on your Desktop", 1);
        ShellExecuteW(nullptr, L"open", out.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else PushToast("Couldn't save the collage", 2);
}
static void DrawExportExtras() {
    SectionLabel("EXPORT");
    if (ImGui::Button("Export library to CSV (Excel)...")) ExportLibraryCsv();
    HelpTip("Every game: playtime, sessions, dates, rating, shelves, genres, achievements, paths");
    static int cols = 5, count = 20; static bool arch = true, names = true;
    if (ImGui::Button("Make a cover collage")) MakeCollage(cols, count, arch, names);
    HelpTip("A picture of your most-played games' covers, saved on your Desktop");
    ImGui::SameLine(); ImGui::SetNextItemWidth(Sc(90)); ImGui::SliderInt("columns", &cols, 2, 10);
    ImGui::SameLine(); ImGui::SetNextItemWidth(Sc(90)); ImGui::SliderInt("games", &count, 1, 60);
    ImGui::Checkbox("with archived games", &arch); ImGui::SameLine(); ImGui::Checkbox("names and playtime under the covers", &names);
}
