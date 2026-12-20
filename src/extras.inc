// ------------------------------------------------------------------ while you play + save safety (v60)
// Pause hotkey, screenshots (and "souvenirs" when an achievement unlocks), keeping the PC awake,
// backups that are tested / kept / made automatically, restoring a backup, and the "newer saves in a backup" check.
// (included from main.cpp, after savefind.inc)

// ---- a key picker for the hotkey settings: click it, press the keys you want (Esc cancels)
static std::string g_hkCapture;      // id of the field waiting for keys
static bool HotkeyField(const char* id, int* mods, int* vk) {
    bool waiting = g_hkCapture == id, changed = false;
    std::string label = (waiting ? std::string("Press keys... (Esc)") : HkName(*mods, *vk)) + "###" + id;
    if (ImGui::Button(label.c_str(), ImVec2(Sc(210), 0))) g_hkCapture = waiting ? "" : id;
    if (!waiting) return false;
    ImGuiIO& io = ImGui::GetIO();
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) { g_hkCapture.clear(); return false; }
    int m = (io.KeyCtrl ? MOD_CONTROL : 0) | (io.KeyAlt ? MOD_ALT : 0) | (io.KeyShift ? MOD_SHIFT : 0);
    struct KV { ImGuiKey k; int vk; };
    static std::vector<KV> keys;
    if (keys.empty()) {
        for (int i = 0; i < 26; i++) keys.push_back({(ImGuiKey)(ImGuiKey_A + i), 'A' + i});
        for (int i = 0; i < 10; i++) keys.push_back({(ImGuiKey)(ImGuiKey_0 + i), '0' + i});
        for (int i = 0; i < 12; i++) keys.push_back({(ImGuiKey)(ImGuiKey_F1 + i), VK_F1 + i});
        for (int i = 0; i < 10; i++) keys.push_back({(ImGuiKey)(ImGuiKey_Keypad0 + i), VK_NUMPAD0 + i});
        keys.push_back({ImGuiKey_Pause, VK_PAUSE}); keys.push_back({ImGuiKey_ScrollLock, VK_SCROLL});
        keys.push_back({ImGuiKey_Insert, VK_INSERT}); keys.push_back({ImGuiKey_Home, VK_HOME}); keys.push_back({ImGuiKey_End, VK_END});
        keys.push_back({ImGuiKey_PageUp, VK_PRIOR}); keys.push_back({ImGuiKey_PageDown, VK_NEXT}); keys.push_back({ImGuiKey_Delete, VK_DELETE});
    }
    for (auto& k : keys) if (ImGui::IsKeyPressed(k.k, false)) {
        bool fkey = k.vk >= VK_F1 && k.vk <= VK_F24;
        if (!m && !fkey && k.vk != VK_PAUSE && k.vk != VK_SCROLL) { PushToast("Hold Ctrl, Alt or Shift too - a single letter would stop working in games", 0); break; }
        *mods = m; *vk = k.vk; changed = true; g_hkCapture.clear(); break;
    }
    return changed;
}
static void HotkeyTaken(bool on, bool ok, int mods, int vk) {
    if (!on || ok) return;
    ImGui::PushFont(F_Small);
    ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "Another program already uses %s - pick other keys.", HkName(mods, vk).c_str());
    ImGui::PopFont();
}

// ---- the game's processes and window
static std::vector<DWORD> GamePids(const Game& g) {
    std::vector<DWORD> out;
    std::string target = g.trackProc.empty() ? g.exe : g.trackProc;
    if (target.empty()) return out;
    std::wstring t = ExpandEnv(U2W(target));
    bool hasDir = t.find_first_of(L"\\/") != std::wstring::npos;
    std::wstring want = hasDir ? LowerW(FullPathW(t)) : L"", name = LowerW(fs::path(t).filename().wstring());
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) do {
        if (LowerW(pe.szExeFile) != name) continue;
        if (!want.empty()) {
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (h) {
                wchar_t buf[MAX_PATH * 4]; DWORD sz = MAX_PATH * 4; bool same = true;
                if (QueryFullProcessImageNameW(h, 0, buf, &sz)) same = LowerW(buf) == want;
                CloseHandle(h);
                if (!same) continue;
            }
        }
        out.push_back(pe.th32ProcessID);
    } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
    return out;
}
static HWND GameWindow(const std::vector<DWORD>& pids) {
    struct Ctx { const std::vector<DWORD>* pids; HWND best; LONG area; } c{&pids, nullptr, 0};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = (Ctx*)lp;
        if (!IsWindowVisible(h) || IsIconic(h) || GetWindow(h, GW_OWNER)) return TRUE;
        DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
        if (std::find(c->pids->begin(), c->pids->end(), pid) == c->pids->end()) return TRUE;
        RECT r; GetClientRect(h, &r);
        LONG a = (r.right - r.left) * (r.bottom - r.top);
        if (a > c->area) { c->area = a; c->best = h; }
        return TRUE;
    }, (LPARAM)&c);
    return c.best;
}
static Game* NewestRunning() {
    Game* best = nullptr;
    for (auto& g : G) if (g.running && (!best || g.sessionStart > best->sessionStart)) best = &g;
    return best;
}

// ---- small notices in the same corner popup as achievements
static void OvlNotice(const std::string& head, const std::string& title, const std::string& sub, int glyph) {
    if (!S.popupOn) return;
    OvlEnsure();
    if (!g_ovl) return;
    OvlItem it; it.head = U2W(head); it.title = U2W(title); it.sub = U2W(sub); it.glyph = glyph;
    if (g_ovlQ.size() > 20) g_ovlQ.pop_front();
    g_ovlQ.push_back(it);
    if (!g_ovlShowing) OvlNext();
}

// ---- pause: freezes every process of the game (like PlayState), and stops counting playtime
typedef LONG (NTAPI* NtProcFn)(HANDLE);
static std::vector<DWORD> g_pausedPids;
static void SuspendPids(const std::vector<DWORD>& pids, bool suspend) {
    static NtProcFn sus = (NtProcFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSuspendProcess");
    static NtProcFn res = (NtProcFn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtResumeProcess");
    NtProcFn fn = suspend ? sus : res;
    if (!fn) return;
    for (DWORD pid : pids) {
        HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, pid);
        if (h) { fn(h); CloseHandle(h); }
    }
}
static void ResumePausedGame(bool quiet = false) {
    if (g_pausedGameId.empty()) return;
    SuspendPids(g_pausedPids, false);
    Game* g = FindGame(g_pausedGameId);
    std::string name = g ? g->name : std::string("The game");
    g_pausedPids.clear(); g_pausedGameId.clear();
    if (g) g->lastTick = GetTickCount64();
    if (!quiet) { PushToast(name + " is running again", 1); OvlNotice("RESUMED", name, "", 1); }
}
static void PauseHotkey() {
    if (!g_pausedGameId.empty()) { ResumePausedGame(); return; }
    Game* g = NewestRunning();
    if (!g) { PushToast("No game is running to pause", 0); return; }
    auto pids = GamePids(*g);
    if (pids.empty()) { PushToast("Couldn't find " + g->name + "'s process", 2); return; }
    SuspendPids(pids, true);
    g_pausedPids = pids; g_pausedGameId = g->id;
    std::string keys = HkName(S.pauseHkMods, S.pauseHkVk);
    PushToast(g->name + " is paused - " + keys + " resumes it", 0);
    OvlNotice("PAUSED", g->name, keys + " to resume", 2);
    if (!S.popupOn) ShowTrayBalloon(L"ANTI OCD", U2W(g->name + " is paused. Press " + keys + " to resume."));
}
// the paused game closed (or was killed): forget it
static void TickPause() {
    if (g_pausedGameId.empty()) return;
    Game* g = FindGame(g_pausedGameId);
    if (!g || !g->running) { g_pausedPids.clear(); g_pausedGameId.clear(); }
}

// ---- screenshots
static fs::path ShotFolder(const Game* g) {
    std::string name = g ? SanitizeFileName(g->name) : std::string("Desktop");
    if (!S.shotDir.empty()) return fs::path(ExpandEnv(U2W(S.shotDir))) / U2W(name);
    if (g && !g->recordingsDir.empty()) return fs::path(ExpandEnv(U2W(g->recordingsDir))) / L"Screenshots";
    PWSTR p = nullptr; std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &p))) { base = p; CoTaskMemFree(p); }
    else base = ExpandEnv(L"%USERPROFILE%\\Pictures");
    return fs::path(base) / L"ANTI OCD" / U2W(name);
}
static bool EncoderClsid(const wchar_t* mime, CLSID* out) {
    UINT n = 0, size = 0;
    if (Gdiplus::GetImageEncodersSize(&n, &size) != Gdiplus::Ok || !size) return false;
    std::vector<BYTE> buf(size);
    auto* info = (Gdiplus::ImageCodecInfo*)buf.data();
    if (Gdiplus::GetImageEncoders(n, size, info) != Gdiplus::Ok) return false;
    for (UINT i = 0; i < n; i++) if (wcscmp(info[i].MimeType, mime) == 0) { *out = info[i].Clsid; return true; }
    return false;
}
static std::atomic<int> g_shotsSaving{0};
// Takes the picture now (what's on screen where the game's window is) and saves it in the background.
// what: shown in the file name ("Achievement - Beat the boss"); empty for a normal screenshot
static void TakeShot(Game* g, const std::string& what, bool announce) {
    HWND w = nullptr;
    if (g) w = GameWindow(GamePids(*g));
    if (!w) w = GetForegroundWindow();
    RECT r{};
    if (w && GetClientRect(w, &r) && r.right > 16 && r.bottom > 16) {
        POINT tl{0, 0}; ClientToScreen(w, &tl);
        OffsetRect(&r, tl.x, tl.y);
    } else {
        HMONITOR mon = MonitorFromWindow(w ? w : g_hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(mon, &mi); r = mi.rcMonitor;
    }
    int W = r.right - r.left, H = r.bottom - r.top;
    if (W <= 0 || H <= 0) return;
    HDC screen = GetDC(nullptr), mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, W, H);
    HGDIOBJ old = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, W, H, screen, r.left, r.top, SRCCOPY);
    SelectObject(mem, old); DeleteDC(mem); ReleaseDC(nullptr, screen);
    fs::path dir = ShotFolder(g);
    std::string base = (g ? SanitizeFileName(g->name) : std::string("Screenshot")) + " " + FmtDate(NowUnix(), "%Y-%m-%d %H-%M-%S");
    if (!what.empty()) base += " - " + SanitizeFileName(what);
    bool jpg = S.shotFormat == 1;
    fs::path file = dir / U2W(base + (jpg ? ".jpg" : ".png"));
    std::string gname = g ? g->name : std::string();
    g_shotsSaving++;
    std::thread([bmp, dir, file, jpg, announce, gname]() {
        std::error_code ec; fs::create_directories(dir, ec);
        bool ok = false;
        {
            if (!g_gdipToken) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr); }
            Gdiplus::Bitmap b(bmp, nullptr);
            CLSID cl;
            if (EncoderClsid(jpg ? L"image/jpeg" : L"image/png", &cl)) {
                Gdiplus::EncoderParameters ep{}; ULONG q = 92;
                ep.Count = 1; ep.Parameter[0].Guid = Gdiplus::EncoderQuality; ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
                ep.Parameter[0].NumberOfValues = 1; ep.Parameter[0].Value = &q;
                ok = b.Save(file.c_str(), &cl, jpg ? &ep : nullptr) == Gdiplus::Ok;
            }
        }
        DeleteObject(bmp);
        if (announce) {
            if (ok) PushToast("Screenshot saved: " + W2U(file.filename().wstring()), 1);
            else PushToast("Couldn't save the screenshot to " + W2U(dir.wstring()), 2);
        }
        g_shotsSaving--;
    }).detach();
    if (announce) OvlNotice("SCREENSHOT", gname.empty() ? std::string("Saved") : gname, W2U(dir.wstring()), 3);
}
static void ShotHotkey() { TakeShot(NewestRunning(), "", true); }
// Called right before an achievement popup: a picture of the moment (Hydra calls these souvenirs)
static void AchSouvenir(Game& g, const std::string& title) {
    if (!S.achShot || !g.running) return;
    TakeShot(&g, "Achievement - " + title, false);
}

// ---- keep the PC (and screen) awake while a game runs
static void TickKeepAwake() {
    static int applied = -1;
    bool any = false;
    for (auto& g : G) any |= g.running && g.id != g_pausedGameId;
    int want = any ? S.keepAwake : 0;
    if (want == applied) return;
    applied = want;
    EXECUTION_STATE f = ES_CONTINUOUS;
    if (want >= 1) f |= ES_SYSTEM_REQUIRED;
    if (want >= 2) f |= ES_DISPLAY_REQUIRED;
    SetThreadExecutionState(f);
}

// ---- backups: list, test, prune
struct BackupFile { fs::path path; int64_t when = 0; uint64_t size = 0; bool beforeRestore = false; };
static std::string BackupBase(const std::string& gameName) { return "Save File Of - " + SanitizeFileName(gameName); }
static bool IsBackupOf(const std::wstring& fileLower, const std::string& gameName, bool* beforeRestore = nullptr) {
    std::wstring a = LowerW(U2W(BackupBase(gameName))), b = LowerW(U2W("Before Restore - " + SanitizeFileName(gameName)));
    if (beforeRestore) *beforeRestore = false;
    for (int k = 0; k < 2; k++) {
        const std::wstring& p = k ? b : a;
        if (fileLower == p + L".zip" || (fileLower.rfind(p + L" (", 0) == 0 && fileLower.size() > 4 && fileLower.substr(fileLower.size() - 4) == L".zip")) {
            if (beforeRestore) *beforeRestore = k == 1;
            return true;
        }
    }
    return false;
}
static std::vector<BackupFile> BackupsOf(const Game& g, bool includeBeforeRestore = true) {
    std::vector<BackupFile> out; std::error_code ec;
    for (auto& e : fs::directory_iterator(BackupDir(), fs::directory_options::skip_permission_denied, ec)) {
        if (!e.is_regular_file(ec)) continue;
        bool br = false;
        if (!IsBackupOf(LowerW(e.path().filename().wstring()), g.name, &br)) continue;
        if (br && !includeBeforeRestore) continue;
        out.push_back({e.path(), FileWriteUnix(e.path()), (uint64_t)e.file_size(ec), br});
    }
    std::sort(out.begin(), out.end(), [](const BackupFile& a, const BackupFile& b) { return a.when > b.when; });
    return out;
}
// With dated backups: keep only the newest N (backups made before a restore are never removed)
static void PruneBackups(const std::string& gameName) {
    if (!S.backupTimestamp || S.backupKeep <= 0) return;
    Game tmp; tmp.name = gameName;
    auto list = BackupsOf(tmp, false);
    int kept = 0;
    for (auto& b : list) {
        if (kept++ < S.backupKeep) continue;
        std::error_code ec; fs::remove(b.path, ec);
    }
}
static bool ZipIsGood(const fs::path& zipPath) {
    mz_zip_archive z{};
    if (!mz_zip_reader_init_file(&z, W2U(zipPath.wstring()).c_str(), 0)) return false;
    bool ok = mz_zip_validate_archive(&z, 0);
    mz_zip_reader_end(&z);
    return ok;
}
static uint64_t FolderBytes(const fs::path& p, uint64_t stopAt) {
    uint64_t n = 0; std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it->is_regular_file(ec)) n += it->file_size(ec);
        if (n > stopAt) break;
    }
    return n;
}

// ---- registry saves: reg.exe export / import (hidden)
static bool RunHidden(const std::wstring& cmdline, DWORD waitMs = 30000, DWORD* exitCode = nullptr) {
    STARTUPINFOW si{sizeof(si)}; si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring cl = cmdline;
    if (!CreateProcessW(nullptr, cl.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    bool ok = WaitForSingleObject(pi.hProcess, waitMs) == WAIT_OBJECT_0;
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
    if (exitCode) *exitCode = code;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return ok && code == 0;
}
static std::wstring RegExe() { wchar_t b[MAX_PATH]; GetSystemDirectoryW(b, MAX_PATH); return std::wstring(b) + L"\\reg.exe"; }
static bool RegExport(const std::string& key, std::string& data) {
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring f = std::wstring(tmp) + L"aocd_reg_" + std::to_wstring(GetTickCount64()) + L".reg";
    bool ok = RunHidden(L"\"" + RegExe() + L"\" export \"" + U2W(key) + L"\" \"" + f + L"\" /y");
    if (ok) ok = ReadFileAll(fs::path(f), data) && !data.empty();
    DeleteFileW(f.c_str());
    return ok;
}
static bool RegImport(const std::string& data) {
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring f = std::wstring(tmp) + L"aocd_regin_" + std::to_wstring(GetTickCount64()) + L".reg";
    if (!WriteFileAtomic(fs::path(f), data)) return false;
    bool ok = RunHidden(L"\"" + RegExe() + L"\" import \"" + f + L"\"");
    DeleteFileW(f.c_str());
    return ok;
}

// ---- achievements in a backup
// Saves are a snapshot - going back to an older one is the point of restoring. Achievements only ever add up, so by
// default a restore adds the backup's unlocks to the ones here instead of replacing them.
static const char* kAchRestoreModes[] = {"Add to the ones here", "Replace with the backup's", "Leave the ones here alone"};
// GSE / Goldberg: <app id>\stats next to achievements.json
static fs::path AchStatsDirFor(const fs::path& rec) {
    std::error_code ec;
    if (rec.empty() || LowerW(rec.filename().wstring()) != L"achievements.json") return {};
    fs::path d = rec.parent_path() / L"stats";
    return fs::is_directory(d, ec) ? d : fs::path();
}
static bool JTruthy(const nlohmann::json& v) {
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0;
    if (v.is_string()) return sa::Truthy(v.get<std::string>());
    return false;
}
// {"API": {"earned": true, "earned_time": ..., "progress": ..}} (GSE, Goldberg, EMPRESS). False = not this shape.
static bool MergeRecordJson(std::string& cur, const std::string& bak, int& added) {
    nlohmann::json c = nlohmann::json::parse(cur, nullptr, false), b = nlohmann::json::parse(bak, nullptr, false);
    if (!c.is_object() || !b.is_object()) return false;
    for (auto& x : c) if (!x.is_object()) return false;
    for (auto& x : b) if (!x.is_object()) return false;
    nlohmann::json orig = c;
    auto earned = [](const nlohmann::json& o) { for (const char* k : {"earned", "achieved", "unlocked"}) if (o.contains(k)) return JTruthy(o[k]); return false; };
    std::map<std::string, std::string> lower;
    for (auto it = c.begin(); it != c.end(); ++it) lower[sa::Lower(it.key())] = it.key();
    for (auto it = b.begin(); it != b.end(); ++it) {
        const nlohmann::json& bo = it.value();
        auto l = lower.find(sa::Lower(it.key()));
        if (l == lower.end()) { c[it.key()] = bo; lower[sa::Lower(it.key())] = it.key(); if (earned(bo)) added++; continue; }
        nlohmann::json& co = c[l->second];
        bool be = earned(bo), ce = earned(co);
        if (be && !ce) {
            nlohmann::json was = co; co = bo; added++;
            for (const char* k : {"progress"}) if (was.contains(k) && was[k].is_number() && co.contains(k) && co[k].is_number() && was[k].get<double>() > co[k].get<double>()) co[k] = was[k];
            continue;
        }
        if (be && ce) for (const char* k : {"earned_time", "unlock_time", "time"})
            if (bo.contains(k) && co.contains(k) && bo[k].is_number() && co[k].is_number() && bo[k].get<double>() > 0 && (co[k].get<double>() <= 0 || bo[k].get<double>() < co[k].get<double>())) co[k] = bo[k];
        for (const char* k : {"progress"})
            if (bo.contains(k) && co.contains(k) && bo[k].is_number() && co[k].is_number() && bo[k].get<double>() > co[k].get<double>()) co[k] = bo[k];
    }
    if (c != orig) cur = c.dump(4);
    return true;
}
// One section per achievement with an Achieved key (CODEX, RUNE, CreamAPI, Online-Fix, SKIDROW...). False = not this shape.
static bool MergeRecordIni(std::string& cur, const std::string& bak, int& added) {
    if (cur.find('\0') != std::string::npos || bak.find('\0') != std::string::npos) return false;      // UTF-16: leave it
    struct Sec { std::string name; std::vector<std::string> lines; };
    auto trim = [](std::string s) { size_t a = s.find_first_not_of(" \t\r"), z = s.find_last_not_of(" \t\r"); return a == std::string::npos ? std::string() : s.substr(a, z - a + 1); };
    auto parse = [&](const std::string& t) {
        std::vector<Sec> v(1); size_t i = 0;
        if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF) i = 3;
        while (i <= t.size()) {
            size_t e = t.find('\n', i); if (e == std::string::npos) e = t.size();
            std::string line = t.substr(i, e - i); if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string tl = trim(line);
            if (tl.size() > 2 && tl[0] == '[' && tl.find(']') != std::string::npos) v.push_back({tl.substr(1, tl.find(']') - 1), {}});
            else v.back().lines.push_back(line);
            i = e + 1;
        }
        return v;
    };
    auto keyIdx = [&](const Sec& s, const char* key) {
        for (size_t i = 0; i < s.lines.size(); i++) { size_t eq = s.lines[i].find('='); if (eq != std::string::npos && sa::Lower(trim(s.lines[i].substr(0, eq))) == key) return (int)i; }
        return -1;
    };
    auto val = [&](const Sec& s, const char* key) { int i = keyIdx(s, key); return i < 0 ? std::string() : trim(s.lines[i].substr(s.lines[i].find('=') + 1)); };
    auto num = [&](const Sec& s, const char* key, double& out) { std::string v = val(s, key); if (v.empty() || v.find_first_not_of("0123456789.") != std::string::npos) return false; out = atof(v.c_str()); return true; };
    auto setv = [&](Sec& s, const char* key, const std::string& v) { int i = keyIdx(s, key); if (i >= 0) s.lines[i] = s.lines[i].substr(0, s.lines[i].find('=') + 1) + v; };
    std::vector<Sec> C = parse(cur), B = parse(bak);
    bool shape = false;
    for (auto& s : C) if (!s.name.empty() && keyIdx(s, "achieved") >= 0) shape = true;
    for (auto& s : B) if (!s.name.empty() && keyIdx(s, "achieved") >= 0) shape = true;
    if (!shape) return false;
    bool changed = false;
    for (auto& b : B) {
        if (b.name.empty() || keyIdx(b, "achieved") < 0) continue;
        Sec* c = nullptr; for (auto& x : C) if (sa::Lower(x.name) == sa::Lower(b.name)) { c = &x; break; }
        bool be = sa::Truthy(val(b, "achieved"));
        if (!c) {
            if (!C.back().lines.empty() && !trim(C.back().lines.back()).empty()) C.back().lines.push_back("");
            C.push_back(b); changed = true; if (be) added++; continue;
        }
        bool ce = keyIdx(*c, "achieved") >= 0 && sa::Truthy(val(*c, "achieved"));
        double bv, cv;
        if (be && !ce) { std::string keepP = (num(*c, "curprogress", cv) && num(b, "curprogress", bv) && cv > bv) ? val(*c, "curprogress") : std::string();
                         c->lines = b.lines; if (!keepP.empty()) setv(*c, "curprogress", keepP); added++; changed = true; continue; }
        if (be && ce && num(b, "unlocktime", bv) && num(*c, "unlocktime", cv) && bv > 0 && (cv <= 0 || bv < cv)) { setv(*c, "unlocktime", val(b, "unlocktime")); changed = true; }
        if (num(b, "curprogress", bv) && num(*c, "curprogress", cv) && bv > cv) { setv(*c, "curprogress", val(b, "curprogress")); changed = true; }
    }
    if (!changed) return true;
    std::string eol = cur.find("\r\n") != std::string::npos ? "\r\n" : "\n", out;
    if (cur.size() >= 3 && (unsigned char)cur[0] == 0xEF && (unsigned char)cur[1] == 0xBB) out = "\xEF\xBB\xBF";
    for (size_t i = 0; i < C.size(); i++) {
        if (i) out += "[" + C[i].name + "]" + eol;
        for (auto& l : C[i].lines) out += l + eol;
    }
    while (out.size() > eol.size() && out.compare(out.size() - 2 * eol.size(), 2 * eol.size(), eol + eol) == 0) out.resize(out.size() - eol.size());
    cur = out;
    return true;
}
static void SetFileTimeUnix(const fs::path& p, int64_t t);
struct AchPutBack { int added = 0; int stats = 0; bool wrote = false; int notMerged = 0; };
// Put a backup's achievement record back at `to`, by mode (0 add, 1 replace, 2 leave alone)
static AchPutBack PutBackAchRecord(const fs::path& to, const std::string& bak, int64_t bakTime, int mode) {
    AchPutBack r; std::error_code ec;
    if (mode == 2 || to.empty()) return r;
    std::string cur;
    bool haveCur = fs::is_regular_file(to, ec) && ReadWholeShared(to, cur, 64ull << 20) && !cur.empty();
    std::string fname = W2U(to.filename().wstring());
    if (mode == 1 || !haveCur) {                     // replace - or there's nothing here to lose
        if (haveCur && cur == bak) return r;
        fs::create_directories(to.parent_path(), ec);
        if (WriteFileAtomic(to, bak)) { SetFileTimeUnix(to, bakTime); r.wrote = true;
            std::map<std::string, sa::Rec> m; if (sa::ParseRecord(bak, m, fname)) for (auto& [k, v] : m) if (v.unlocked) r.added++; }
        return r;
    }
    std::string merged = cur; int added = 0;
    bool ok = MergeRecordJson(merged, bak, added);
    if (!ok) { added = 0; merged = cur; ok = MergeRecordIni(merged, bak, added); }
    if (ok) {
        if (merged != cur && WriteFileAtomic(to, merged)) { r.wrote = true; r.added = added; }
        return r;
    }
    // a format ANTI OCD can't write into: keep this PC's, and say what the backup has that it doesn't
    std::map<std::string, sa::Rec> mc, mb;
    sa::ParseRecord(cur, mc, fname); sa::ParseRecord(bak, mb, fname);
    std::set<std::string> have; for (auto& [k, v] : mc) if (v.unlocked) have.insert(sa::Lower(k));
    for (auto& [k, v] : mb) if (v.unlocked && !have.count(sa::Lower(k))) r.notMerged++;
    return r;
}
// The stats files: add keeps the higher number (both counters and floats compare right as int32 when not negative)
static int PutBackStats(const fs::path& dir, const std::vector<std::pair<std::string, std::string>>& files, int mode) {
    int n = 0; std::error_code ec;
    if (mode == 2 || dir.empty()) return 0;
    for (auto& [rel, data] : files) {
        if (rel.empty() || rel.find("..") != std::string::npos) continue;
        fs::path out = dir / U2W(rel);
        std::string cur;
        bool have = fs::is_regular_file(out, ec) && ReadWholeShared(out, cur, 16ull << 20);
        if (have && cur == data) continue;
        if (have && mode == 0) {
            if (cur.size() != 4 || data.size() != 4) continue;
            int32_t a, b; memcpy(&a, cur.data(), 4); memcpy(&b, data.data(), 4);
            if (a < 0 || b < 0 || b <= a) continue;
        }
        fs::create_directories(out.parent_path(), ec);
        if (WriteFileAtomic(out, data)) n++;
    }
    return n;
}

// Zip the save folder (+ the emulator's achievement record) to dst. Written to dst.part, tested, then moved over dst -
// a backup that fails never replaces a good one.
static bool ZipSaveFolder(const fs::path& src, const fs::path& dst, const fs::path& ach, const std::string& achLabel, int& files, std::string& why, const std::string& reg = "") {
    std::error_code ec;
    fs::path tmp = dst; tmp += L".part";
    mz_zip_archive zip{};
    files = 0;
    bool ok = mz_zip_writer_init_file(&zip, W2U(tmp.wstring()).c_str(), 0);
    if (!ok) { why = "couldn't create the zip"; return false; }
    std::string root = W2U(src.filename().wstring());
    if (root.empty()) root = "Save";
    if (!reg.empty()) {                       // the registry key, as a .reg file
        std::string data;
        if (RegExport(reg, data)) { if (mz_zip_writer_add_mem(&zip, "Registry/saves.reg", data.data(), data.size(), MZ_BEST_COMPRESSION)) files++; }
        else { why = "couldn't export the registry key " + reg; mz_zip_writer_end(&zip); DeleteFileW(tmp.c_str()); return false; }
    }
    if (!src.empty()) for (auto it = fs::recursive_directory_iterator(src, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        const auto& e = *it;
        std::string rel = W2U(fs::relative(e.path(), src, ec).generic_wstring());
        if (ec || rel.empty()) { ec.clear(); continue; }
        std::string arcName = root + "/" + rel;
        if (e.is_directory(ec)) {
            arcName += "/";
            mz_zip_writer_add_mem(&zip, arcName.c_str(), nullptr, 0, MZ_NO_COMPRESSION);
        } else if (e.is_regular_file(ec)) {
            std::string full = W2U(e.path().wstring());
            if (mz_zip_writer_add_file(&zip, arcName.c_str(), full.c_str(), nullptr, 0, MZ_BEST_COMPRESSION)) files++;
            else {
                // locked by the game? read it shared and add it from memory (keeps its date)
                std::string data;
                if (ReadWholeShared(e.path(), data, 4ull << 30)) {
                    time_t t = (time_t)FileWriteUnix(e.path());
                    if (mz_zip_writer_add_mem_ex_v2(&zip, arcName.c_str(), data.data(), data.size(), nullptr, 0, MZ_BEST_COMPRESSION, 0, 0, &t, nullptr, 0, nullptr, 0)) { files++; continue; }
                }
                ok = false; why = "couldn't read " + rel; break;
            }
        }
    }
    if (ok && !ach.empty()) {
        std::string text;
        if (ReadWholeShared(ach, text, 64ull << 20)) {          // shared read: the game may have it open
            std::string dir = "Achievements (" + achLabel + ")/";
            std::string where = "This is the " + achLabel + " achievement record that was next to this save.\r\n"
                                "It came from:\r\n" + W2U(ach.wstring()) + "\r\n\r\n"
                                "To put it back, copy " + W2U(ach.filename().wstring()) + " into that folder.\r\n"
                                "A stats folder here (GSE / Goldberg) goes next to it, as stats.\r\n";
            time_t t = (time_t)FileWriteUnix(ach);
            if (mz_zip_writer_add_mem_ex_v2(&zip, (dir + W2U(ach.filename().wstring())).c_str(), text.data(), text.size(), nullptr, 0, MZ_BEST_COMPRESSION, 0, 0, &t, nullptr, 0, nullptr, 0)) files++;
            else { ok = false; why = "couldn't add the achievement record"; }
            if (ok) mz_zip_writer_add_mem(&zip, (dir + "Where this goes.txt").c_str(), where.data(), where.size(), MZ_BEST_COMPRESSION);
        }
        // GSE / Goldberg keep the stats that progress achievements count ("63 / 100 kills") in a stats folder next to it
        fs::path sdir = AchStatsDirFor(ach);
        if (ok && !sdir.empty()) for (auto it = fs::recursive_directory_iterator(sdir, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (!it->is_regular_file(ec)) continue;
            std::string rel = W2U(fs::relative(it->path(), sdir, ec).generic_wstring());
            std::string data;
            if (ec || rel.empty() || !ReadWholeShared(it->path(), data, 16ull << 20)) { ec.clear(); continue; }
            time_t t = (time_t)FileWriteUnix(it->path());
            std::string arc = "Achievements (" + achLabel + ")/stats/" + rel;
            if (mz_zip_writer_add_mem_ex_v2(&zip, arc.c_str(), data.data(), data.size(), nullptr, 0, MZ_BEST_COMPRESSION, 0, 0, &t, nullptr, 0, nullptr, 0)) files++;
        }
    }
    if (ok) ok = mz_zip_writer_finalize_archive(&zip);
    mz_zip_writer_end(&zip);
    if (ok && S.backupVerify && !ZipIsGood(tmp)) { ok = false; why = "the new zip failed its test (the old backup was kept)"; }
    if (ok) ok = MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) { DeleteFileW(tmp.c_str()); if (why.empty()) why = "is a save file locked by the game?"; }
    return ok;
}

// mode: 0 you pressed Back up, 1 automatic after playing
static void BackupSavesEx(const Game& g, int mode) {
    fs::path src;
    if (!ResolveSaveDir(g, src)) {
        if (g.saveReg.empty()) { if (mode == 0) PushToast("Set a valid save folder for " + g.name + " first (Edit).", 2); return; }
        src.clear();                          // registry-only game
    }
    std::string reg = g.saveReg;
    std::string achLabel; fs::path ach = AchRecordFileFor(g, achLabel);
    {
        std::wstring a = LowerW(ach.wstring()), s = LowerW(src.wstring());
        if (!s.empty() && s.back() != L'\\') s += L'\\';
        if (ach.empty() || a.rfind(s, 0) == 0) ach.clear();
    }
    std::string base = BackupBase(g.name);
    if (S.backupTimestamp) base += " (" + FmtDate(NowUnix(), "%Y-%m-%d %H-%M-%S") + ")";
    fs::path dst = BackupDir() / U2W(base + ".zip");
    std::string name = g.name;
    uint64_t maxBytes = (uint64_t)S.autoBackupMaxMB << 20;
    g_backupsRunning++;
    std::thread([src, dst, name, ach, achLabel, mode, maxBytes, reg]() {
        if (mode == 1 && !src.empty() && FolderBytes(src, maxBytes) > maxBytes) {
            PushToast("Didn't back up " + name + " automatically - its save folder is bigger than " + FmtSize(maxBytes) + " (Settings > Backups)", 0);
            g_backupsRunning--; return;
        }
        int files = 0; std::string why;
        bool ok = ZipSaveFolder(src, dst, ach, achLabel, files, why, reg);
        if (ok) {
            PruneBackups(name);
            if (mode == 0) PushToast(Fmt("Backed up %d file%s  ->  %s", files, files == 1 ? "" : "s", W2U(dst.filename().wstring()).c_str()), 1);
            else PushToast("Saves of " + name + " backed up", 1);
        } else PushToast("Backup failed for " + name + " (" + why + ")", 2);
        g_backupsRunning--;
    }).detach();
}
static void BackupSaves(const Game& g) { BackupSavesEx(g, 0); }
// A game's session ended normally (it was closed)
static void AfterSessionScripts(Game& g);
static void SessionSummary(const Game& g) {
    if (!S.sessionSummary || g.sessions.empty() || g.sessions.back().start != g.sessionStart) return;
    const Session& s = g.sessions.back();
    std::string line = FmtDuration(s.seconds);
    const json& p = s.perf;
    if (p.is_object()) {
        if (p.contains("fps")) line += Fmt("  -  %.0f FPS avg", p["fps"].get<double>());
        if (p.contains("low1")) line += Fmt(", 1%% low %.0f", p["low1"].get<double>());
        if (p.contains("gpuTempMax")) line += Fmt("  -  GPU hottest %.0f °C", p["gpuTempMax"].get<double>());
    }
    // played today, all games
    int64_t today = 0, mid = LocalMidnight(NowUnix());
    for (auto& x : G) for (auto& ss : x.sessions) if (ss.start >= mid) today += ss.seconds;
    std::string sub = line + (today > s.seconds ? "  -  " + FmtDuration(today) + " today" : std::string());
    OvlNotice("SESSION OVER", g.name, sub, 1);
    PushToast(g.name + ": " + line, 1);
}
static void AfterSessionEnded(Game& g) {
    SessionSummary(g);
    AfterSessionScripts(g);
    if (S.autoBackupOnExit && g.hasSaves && (!g.saveDir.empty() || !g.saveReg.empty()) && !g.noAutoBackup) BackupSavesEx(g, 1);
}

// ---- what's inside a backup
struct ZipInfo { int64_t newest = 0; int files = 0; std::string root; bool hasAch = false, hasReg = false; };
static bool IsAchEntry(const std::string& n) { return n.rfind("Achievements (", 0) == 0; }
static bool IsRegEntry(const std::string& n) { return n.rfind("Registry/", 0) == 0; }
static ZipInfo ReadZipInfo(const fs::path& p) {
    ZipInfo z; mz_zip_archive a{};
    if (!mz_zip_reader_init_file(&a, W2U(p.wstring()).c_str(), 0)) return z;
    mz_uint n = mz_zip_reader_get_num_files(&a);
    for (mz_uint i = 0; i < n; i++) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&a, i, &st)) continue;
        std::string name = st.m_filename;
        if (IsAchEntry(name)) { z.hasAch = true; continue; }
        if (IsRegEntry(name)) { z.hasReg = true; continue; }
        if (z.root.empty()) { size_t sl = name.find('/'); if (sl != std::string::npos) z.root = name.substr(0, sl); }
        if (st.m_is_directory) continue;
        z.files++;
        z.newest = std::max<int64_t>(z.newest, (int64_t)st.m_time);
    }
    mz_zip_reader_end(&a);
    return z;
}
static int64_t NewestFileIn(const fs::path& dir, int* count = nullptr) {
    int64_t best = 0; int n = 0; std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        best = std::max(best, FileWriteUnix(it->path()));
        if (++n > 20000) break;
    }
    if (count) *count = n;
    return best;
}

// ---- restore
static std::atomic<int> g_restoreState{0};      // 0 idle, 1 working, 2 done ok, 3 failed
static std::string g_restoreMsg, g_launchAfterRestore;
static std::mutex g_restoreMx;
static void SetFileTimeUnix(const fs::path& p, int64_t t) {
    if (t <= 0) return;
    HANDLE h = CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    ULONGLONG v = ((ULONGLONG)t + 11644473600ULL) * 10000000ULL;
    FILETIME ft{(DWORD)v, (DWORD)(v >> 32)};
    SetFileTime(h, nullptr, nullptr, &ft);
    CloseHandle(h);
}
// Puts a backup back into the save folder. First zips what's there now ("Before Restore - ..."), so nothing is lost.
// Files that aren't in the backup are left alone.
static void RestoreBackup(const Game& g, const fs::path& zipPath, bool safety, int achMode, bool withReg = true) {
    if (g_restoreState == 1) return;
    fs::path dst;
    if (g.saveDir.empty() && g.saveReg.empty()) { PushToast("Set the save folder first", 2); return; }
    if (!g.saveDir.empty()) dst = fs::path(ExpandEnv(U2W(g.saveDir)));
    std::string reg = g.saveReg;
    std::string achLabel; fs::path achNow = AchRecordFileFor(g, achLabel);
    std::string name = g.name, gid = g.id;
    fs::path safetyZip = BackupDir() / U2W("Before Restore - " + SanitizeFileName(g.name) + " (" + FmtDate(NowUnix(), "%Y-%m-%d %H-%M-%S") + ").zip");
    g_restoreState = 1;
    std::thread([=]() {
        auto fail = [&](const std::string& m) { { std::lock_guard<std::mutex> lk(g_restoreMx); g_restoreMsg = m; } g_restoreState = 3; PushToast(m, 2); };
        std::error_code ec;
        bool haveDir = !dst.empty() && fs::is_directory(dst, ec) && !fs::is_empty(dst, ec);
        if (safety && (haveDir || !reg.empty())) {
            int files = 0; std::string why;
            fs::path achS = achNow;
            { std::wstring a = LowerW(achS.wstring()), s = LowerW(dst.wstring()); if (!s.empty() && s.back() != L'\\') s += L'\\'; if (a.rfind(s, 0) == 0) achS.clear(); }
            if (!ZipSaveFolder(haveDir ? dst : fs::path(), safetyZip, achS, achLabel, files, why, reg)) { fail("Restore stopped: couldn't back up the current saves first (" + why + ")"); return; }
        }
        mz_zip_archive a{};
        if (!mz_zip_reader_init_file(&a, W2U(zipPath.wstring()).c_str(), 0)) { fail("Couldn't open " + W2U(zipPath.filename().wstring())); return; }
        ZipInfo zi = ReadZipInfo(zipPath);
        std::string prefix = zi.root.empty() ? std::string() : zi.root + "/";
        if (!dst.empty()) fs::create_directories(dst, ec);
        int done = 0; bool ok = true; std::string achWhere; int achIdx = -1, regIdx = -1;
        std::vector<std::pair<std::string, std::string>> statFiles;
        mz_uint n = mz_zip_reader_get_num_files(&a);
        for (mz_uint i = 0; i < n && ok; i++) {
            mz_zip_archive_file_stat st;
            if (!mz_zip_reader_file_stat(&a, i, &st)) continue;
            std::string nm = st.m_filename;
            if (IsAchEntry(nm)) {
                size_t sl = nm.find('/'); std::string rest = sl == std::string::npos ? std::string() : nm.substr(sl + 1);
                if (rest == "Where this goes.txt") {
                    size_t sz = 0; char* p = (char*)mz_zip_reader_extract_to_heap(&a, i, &sz, 0);
                    if (p) { std::string t(p, sz); mz_free(p); size_t k = t.find("It came from:\r\n"); if (k != std::string::npos) { k += 15; achWhere = t.substr(k, t.find("\r\n", k) - k); } }
                } else if (rest.rfind("stats/", 0) == 0) {
                    if (!st.m_is_directory && achMode != 2) { size_t sz = 0; void* p = mz_zip_reader_extract_to_heap(&a, i, &sz, 0);
                        if (p) { statFiles.push_back({rest.substr(6), std::string((const char*)p, sz)}); mz_free(p); } }
                } else if (!st.m_is_directory && !rest.empty() && rest.find('/') == std::string::npos) achIdx = (int)i;
                continue;
            }
            if (IsRegEntry(nm)) { if (!st.m_is_directory) regIdx = (int)i; continue; }
            if (dst.empty()) continue;
            if (!prefix.empty()) { if (nm.rfind(prefix, 0) != 0) continue; nm = nm.substr(prefix.size()); }
            if (nm.empty() || nm.find("..") != std::string::npos) continue;
            fs::path out = dst / U2W(nm);
            if (st.m_is_directory) { fs::create_directories(out, ec); continue; }
            fs::create_directories(out.parent_path(), ec);
            size_t sz = 0; void* p = mz_zip_reader_extract_to_heap(&a, i, &sz, 0);
            if (!p) { ok = false; fail("Couldn't unpack " + nm); break; }
            std::string data((const char*)p, sz); mz_free(p);
            if (!WriteFileAtomic(out, data)) { ok = false; fail("Couldn't write " + nm + " (is the game running?)"); break; }
            SetFileTimeUnix(out, (int64_t)st.m_time);
            done++;
        }
        std::string achNote;
        if (ok && achMode != 2 && achIdx >= 0) {
            fs::path to = !achNow.empty() ? achNow : (achWhere.empty() ? fs::path() : fs::path(U2W(achWhere)));
            mz_zip_archive_file_stat st; mz_zip_reader_file_stat(&a, achIdx, &st);
            size_t sz = 0; void* p = mz_zip_reader_extract_to_heap(&a, achIdx, &sz, 0);
            if (p && !to.empty()) {
                AchPutBack r = PutBackAchRecord(to, std::string((const char*)p, sz), (int64_t)st.m_time, achMode);
                if (!statFiles.empty()) { fs::path sd = to.parent_path() / L"stats"; r.stats = PutBackStats(sd, statFiles, achMode); }
                if (r.wrote || r.stats) { done++; std::lock_guard<std::mutex> lk(g_achQuietMx); g_achQuiet.insert(gid); }
                if (achMode == 0 && r.added) achNote = Fmt(" - %d achievement%s from the backup added", r.added, r.added == 1 ? "" : "s");
                else if (achMode == 1 && r.wrote) achNote = " - achievements replaced with the backup's";
                if (r.notMerged) achNote = Fmt(" - the backup has %d achievement%s this PC's record doesn't, but ANTI OCD can't add into this kind of record, so it was kept as it is (pick \"Replace\" to take the backup's)", r.notMerged, r.notMerged == 1 ? "" : "s");
            }
            if (p) mz_free(p);
        }
        if (ok && withReg && regIdx >= 0) {
            size_t sz = 0; void* p = mz_zip_reader_extract_to_heap(&a, regIdx, &sz, 0);
            if (p) { std::string data((const char*)p, sz); mz_free(p); if (RegImport(data)) done++; else PushToast("Couldn't put back the registry saves", 2); }
        }
        mz_zip_reader_end(&a);
        if (!ok) return;
        { std::lock_guard<std::mutex> lk(g_restoreMx); g_restoreMsg = Fmt("Restored %d file%s of %s", done, done == 1 ? "" : "s", name.c_str()) + achNote; }
        PushToast(Fmt("Restored %d file%s of %s from %s", done, done == 1 ? "" : "s", name.c_str(), W2U(zipPath.filename().wstring()).c_str()) + achNote, 1);
        g_restoreState = 2;
    }).detach();
}

static std::string g_restoreGameId; static bool g_openRestoreSaves = false;
static void AskRestore(const Game& g) { g_restoreGameId = g.id; g_openRestoreSaves = true; }
static void DrawRestoreSaves() {
    static int achMode = 0;
    if (g_openRestoreSaves) { ImGui::OpenPopup("Restore saves"); g_openRestoreSaves = false; achMode = S.achRestore; }
    BeginModalCentered(Sc(620));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (!ImGui::BeginPopupModal("Restore saves", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    Game* g = FindGame(g_restoreGameId);
    static int sel = 0; static bool safety = true, withReg = true;
    static std::vector<BackupFile> list; static std::string listFor; static ULONGLONG listAt = 0;
    if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    if (listFor != g->id || GetTickCount64() - listAt > 3000) { list = BackupsOf(*g); listFor = g->id; listAt = GetTickCount64(); if (sel >= (int)list.size()) sel = 0; }
    ImGui::PushTextWrapPos(Sc(576));
    ImGui::TextWrapped("Put a backup of %s back into its save folder:", g->name.c_str());
    ImGui::PushFont(F_Small); ImGui::TextDisabled("%s", g->saveDir.c_str()); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    if (list.empty()) ImGui::TextDisabled("No backups of this game in %s yet.", W2U(BackupDir().wstring()).c_str());
    else if (ImGui::BeginChild("##rlist", ImVec2(Sc(576), Sc(std::min(8, (int)list.size()) * 26 + 8)), true)) {
        for (int i = 0; i < (int)list.size(); i++) {
            auto& b = list[i];
            std::string label = FmtDate(b.when, "%d %b %Y, %H:%M") + "   " + FmtSize(b.size) + (b.beforeRestore ? "   (made before a restore)" : "") + "##r" + std::to_string(i);
            if (ImGui::Selectable(label.c_str(), sel == i)) sel = i;
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", W2U(b.path.filename().wstring()).c_str());
        }
    }
    if (!list.empty()) ImGui::EndChild();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImGui::Checkbox("First back up the saves that are there now (recommended)", &safety);
    static fs::path infoFor; static bool selHasAch = false;
    if (!list.empty() && sel < (int)list.size() && list[sel].path != infoFor) { infoFor = list[sel].path; selHasAch = ReadZipInfo(infoFor).hasAch; }
    if (!list.empty() && selHasAch) {
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Achievements in the backup:"); ImGui::SameLine();
        ImGui::SetNextItemWidth(Sc(330)); ImGui::Combo("##achmode", &achMode, kAchRestoreModes, 3);
        HelpTip("Add: anything unlocked in either stays unlocked, so an older save never takes an achievement away.\n"
                "Replace: the backup's record and stats go back exactly as they were.\n"
                "The default is in Settings > Backups.");
    }
    if (!g->saveReg.empty()) ImGui::Checkbox("Also put back the registry saves, if the backup has them", &withReg);
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("Files in the backup replace the ones with the same name. Files that aren't in the backup are left alone.");
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    int st = g_restoreState;
    if (st == 1) ImGui::TextColored(V4(S.accent), "Restoring...");
    else if (st >= 2) { std::lock_guard<std::mutex> lk(g_restoreMx); ImGui::TextColored(st == 2 ? ImVec4(0.45f, 0.85f, 0.55f, 1) : ImVec4(0.95f, 0.45f, 0.40f, 1), "%s", g_restoreMsg.c_str()); }
    ImGui::Dummy(ImVec2(0, Sc(6)));
    bool running = g->running;
    ImGui::BeginDisabled(list.empty() || st == 1 || running);
    if (AccentButton(g_launchAfterRestore == g->id ? "Restore, then play" : "Restore")) RestoreBackup(*g, list[sel].path, safety, achMode, withReg);
    ImGui::EndDisabled();
    if (running) { ImGui::SameLine(); ImGui::TextDisabled("Close the game first"); }
    ImGui::SameLine();
    if (ImGui::Button(st == 2 ? "Close" : "Cancel") || (st != 1 && ImGui::IsKeyPressed(ImGuiKey_Escape))) {
        if (st != 1) {
            if (st == 2 && g_launchAfterRestore == g->id) { g->conflictOkAt = GetTickCount64(); RequestLaunch(*g); }
            g_launchAfterRestore.clear(); g_restoreState = 0; ImGui::CloseCurrentPopup();
        }
    }
    if (st == 2 && g_launchAfterRestore == g->id) {            // restored: go on to play
        g->conflictOkAt = GetTickCount64(); g_launchAfterRestore.clear(); g_restoreState = 0;
        ImGui::CloseCurrentPopup(); RequestLaunch(*g);
    }
    ImGui::EndPopup();
}

// ---- before playing: does a backup have newer saves than this PC? (played on another PC, Drive synced the backup)
static std::string g_conflictId; static bool g_openConflict = false; static int g_conflictMode = 0;   // 0 before playing, 1 game is back
static ZipInfo g_conflictZip; static fs::path g_conflictPath; static int64_t g_conflictLocal = 0;
static bool ConflictBeforeLaunch(Game& g) {
    if (!S.conflictCheck || !g.hasSaves || g.saveDir.empty() || g.noAutoBackup) return false;
    if (g.conflictOkAt && GetTickCount64() - g.conflictOkAt < 120000) return false;
    auto list = BackupsOf(g, false);
    if (list.empty()) return false;
    if (g.conflictSkipZip && list[0].when == g.conflictSkipZip) return false;      // you said "play with this PC's saves" for this backup
    ZipInfo zi = ReadZipInfo(list[0].path);
    if (zi.files == 0) return false;
    fs::path dir = fs::path(ExpandEnv(U2W(g.saveDir)));
    std::error_code ec;
    int64_t local = fs::is_directory(dir, ec) ? NewestFileIn(dir) : 0;
    if (zi.newest <= local + 120) return false;
    g_conflictId = g.id; g_conflictZip = zi; g_conflictPath = list[0].path; g_conflictLocal = local; g_openConflict = true; g_conflictMode = 0;
    ShowMainWindow();
    return true;
}
// A game came back (restored from Archived / Removed, reinstalled) or was added on a PC that has its backups (Drive):
// if its newest backup has saves this PC doesn't, offer to put them back. Never restores without you saying so.
static void OfferBackupRestore(Game& g) {
    if (!S.offerRestore || g_openConflict || !g_conflictId.empty()) return;
    if (g.saveDir.empty() && g.saveReg.empty()) return;
    auto list = BackupsOf(g, false);
    if (list.empty() || (g.conflictSkipZip && list[0].when == g.conflictSkipZip)) return;
    ZipInfo zi = ReadZipInfo(list[0].path);
    if (zi.files == 0 && !zi.hasReg) return;
    int64_t local = 0; std::error_code ec;
    if (!g.saveDir.empty()) { fs::path dir = fs::path(ExpandEnv(U2W(g.saveDir))); if (fs::is_directory(dir, ec)) local = NewestFileIn(dir); }
    if (local && zi.newest <= local + 120) return;      // what's here is as new as the backup (or newer)
    g_conflictId = g.id; g_conflictZip = zi; g_conflictPath = list[0].path; g_conflictLocal = local; g_openConflict = true; g_conflictMode = 1;
    ShowMainWindow();
}
static void DrawBackBack(Game* g);
static void DrawConflict() {
    // a game just came back / got its save folder: offer its backup once no other window is open
    if (!g_offerRestoreId.empty() && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
        std::string id; id.swap(g_offerRestoreId);
        if (Game* g = FindGame(id)) OfferBackupRestore(*g);
    }
    if (g_openConflict && g_conflictMode == 1) { ImGui::OpenPopup("Saves in a backup"); g_openConflict = false; }
    if (g_openConflict) { ImGui::OpenPopup("Newer saves in a backup"); g_openConflict = false; }
    BeginModalCentered(Sc(580));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (ImGui::BeginPopupModal("Saves in a backup", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        DrawBackBack(FindGame(g_conflictId));
        ImGui::EndPopup();
        return;
    }
    if (!ImGui::BeginPopupModal("Newer saves in a backup", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    Game* g = FindGame(g_conflictId);
    if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    ImGui::PushTextWrapPos(Sc(536));
    ImGui::TextWrapped("The newest backup of %s has saves from %s.", g->name.c_str(), FmtDate(g_conflictZip.newest, "%d %b %Y, %H:%M").c_str());
    if (g_conflictLocal) ImGui::TextWrapped("The saves on this PC are older - last changed %s.", FmtDate(g_conflictLocal, "%d %b %Y, %H:%M").c_str());
    else ImGui::TextWrapped("There are no saves on this PC yet.");
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("This happens when you played on another PC and the backup came over through Google Drive. "
                        "Restoring first zips the saves that are here now, so nothing is lost.");
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    if (AccentButton("Restore the backup, then play")) {
        g_launchAfterRestore = g->id; g_restoreGameId = g->id;
        RestoreBackup(*g, g_conflictPath, true, S.achRestore);
        g_openRestoreSaves = true;           // shows progress, then plays
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Play with this PC's saves")) {
        auto list = BackupsOf(*g, false);
        if (!list.empty()) { g->conflictSkipZip = list[0].when; SaveLibrary(); }
        g->conflictOkAt = GetTickCount64(); ImGui::CloseCurrentPopup(); RequestLaunch(*g);
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImGui::PushFont(F_Small);
    if (ImGui::Checkbox("Check for newer backups before playing", &S.conflictCheck)) SaveSettings();
    ImGui::PopFont();
    ImGui::EndPopup();
}


// ================================================================ batch 2: per-game display, scripts, performance
// ---- screen resolution / refresh rate / HDR while a game runs (put back when it closes)
struct DispChange { std::string gameId; bool res = false; std::vector<std::pair<DISPLAYCONFIG_DEVICE_INFO_HEADER, bool>> hdr; };
static DispChange g_disp;
// want: 1 on, 0 off. Records what each screen had so it can be put back.
static void SetHdrAll(bool want, std::vector<std::pair<DISPLAYCONFIG_DEVICE_INFO_HEADER, bool>>& was) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np); std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS) return;
    for (UINT32 i = 0; i < np; i++) {
        DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO info{};
        info.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_ADVANCED_COLOR_INFO; info.header.size = sizeof(info);
        info.header.adapterId = paths[i].targetInfo.adapterId; info.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&info.header) != ERROR_SUCCESS || !info.advancedColorSupported) continue;
        bool on = info.advancedColorEnabled;
        if (on == want) continue;
        DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE st{};
        st.header.type = DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE; st.header.size = sizeof(st);
        st.header.adapterId = info.header.adapterId; st.header.id = info.header.id; st.enableAdvancedColor = want ? 1 : 0;
        if (DisplayConfigSetDeviceInfo(&st.header) == ERROR_SUCCESS) was.push_back({info.header, on});
    }
}
static void RevertDisplay() {
    if (g_disp.gameId.empty()) return;
    if (g_disp.res) ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);       // back to the saved mode
    for (auto& [h, on] : g_disp.hdr) {
        DISPLAYCONFIG_SET_ADVANCED_COLOR_STATE st{};
        st.header.type = DISPLAYCONFIG_DEVICE_INFO_SET_ADVANCED_COLOR_STATE; st.header.size = sizeof(st);
        st.header.adapterId = h.adapterId; st.header.id = h.id; st.enableAdvancedColor = on ? 1 : 0;
        DisplayConfigSetDeviceInfo(&st.header);
    }
    g_disp = DispChange();
}
static void ApplyDisplay(Game& g) {
    if (!S.displayOn || g_disp.gameId == g.id) return;
    if (g.hdrMode == 0 && !g.resW) return;
    RevertDisplay();
    g_disp.gameId = g.id;
    if (g.resW && g.resH) {
        DEVMODEW dm{}; dm.dmSize = sizeof(dm);
        dm.dmPelsWidth = g.resW; dm.dmPelsHeight = g.resH; dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
        if (g.resHz) { dm.dmDisplayFrequency = g.resHz; dm.dmFields |= DM_DISPLAYFREQUENCY; }
        if (ChangeDisplaySettingsExW(nullptr, &dm, nullptr, CDS_TEST, nullptr) == DISP_CHANGE_SUCCESSFUL &&
            ChangeDisplaySettingsExW(nullptr, &dm, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL) g_disp.res = true;
        else PushToast(Fmt("Your screen can't do %dx%d%s", g.resW, g.resH, g.resHz ? Fmt(" at %d Hz", g.resHz).c_str() : ""), 2);
    }
    if (g.hdrMode) SetHdrAll(g.hdrMode == 1, g_disp.hdr);
}
// The screen modes the main monitor can do: "1920 x 1080 @ 144 Hz"
struct ScrMode { int w, h, hz; };
static const std::vector<ScrMode>& ScreenModes() {
    static std::vector<ScrMode> v;
    if (!v.empty()) return v;
    DEVMODEW dm{}; dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(nullptr, i, &dm); i++) {
        if (dm.dmBitsPerPel < 24 || dm.dmPelsWidth < 640) continue;
        ScrMode m{(int)dm.dmPelsWidth, (int)dm.dmPelsHeight, (int)dm.dmDisplayFrequency};
        if (std::none_of(v.begin(), v.end(), [&](const ScrMode& x) { return x.w == m.w && x.h == m.h && x.hz == m.hz; })) v.push_back(m);
    }
    std::sort(v.begin(), v.end(), [](const ScrMode& a, const ScrMode& b) { return a.w != b.w ? a.w > b.w : a.h != b.h ? a.h > b.h : a.hz > b.hz; });
    return v;
}

// ---- scripts before / after a game (yours, for all games and per game)
static std::vector<std::string> g_launchAfterScript;      // games whose "before" script finished: launch them now
static std::mutex g_scriptMx;
static void ScriptEnv(const Game& g) {
    SetEnvironmentVariableW(L"AOCD_GAME", U2W(g.name).c_str());
    SetEnvironmentVariableW(L"AOCD_EXE", ExpandEnv(U2W(g.exe)).c_str());
    SetEnvironmentVariableW(L"AOCD_SAVEDIR", ExpandEnv(U2W(g.saveDir)).c_str());
    SetEnvironmentVariableW(L"AOCD_PLAYED_SECONDS", std::to_wstring(g.sessionSecs).c_str());
}
static void RunScript(const Game& g, const std::string& script, const std::string& what, bool wait, std::function<void(bool)> done = nullptr) {
    if (script.empty()) { if (done) done(true); return; }
    ScriptEnv(g);
    wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\cmd.exe\" /c \"" + U2W(script) + L"\"";
    std::string name = g.name;
    std::thread([cmd, what, name, wait, done]() {
        DWORD code = 0;
        bool ok = RunHidden(cmd, wait ? 120000 : 600000, &code);
        if (!ok) PushToast(Fmt("%s script for %s %s", what.c_str(), name.c_str(), code == STILL_ACTIVE ? "is still running (didn't wait any longer)" : Fmt("ended with error %lu", code).c_str()), 2);
        if (done) done(ok);
    }).detach();
}
// Called by LaunchGame: true = it's taken care of (the script runs first, the game starts after it)
static bool BeforeLaunch(Game& g) {
    ApplyDisplay(g);
    if (!S.scriptsOn) return false;
    if (g.scriptBeforeDone) { g.scriptBeforeDone = false; return false; }
    std::string all = S.scriptBeforeAll, mine = g.scriptBefore;
    if (all.empty() && mine.empty()) return false;
    bool wait = g.scriptWait;
    std::string id = g.id;
    auto runMine = [&g, mine, wait, id]() {
        RunScript(g, mine, "Before-game", wait, wait ? std::function<void(bool)>([id](bool) { std::lock_guard<std::mutex> lk(g_scriptMx); g_launchAfterScript.push_back(id); }) : nullptr);
    };
    RunScript(g, all, "Before-game", false);
    if (mine.empty() && wait) { std::lock_guard<std::mutex> lk(g_scriptMx); g_launchAfterScript.push_back(id); return true; }
    runMine();
    if (wait) { PushToast("Running " + g.name + "'s before-game script...", 0); return true; }
    return false;
}
static void LaunchGame(Game& g);
static void TickScripts() {
    std::vector<std::string> ids;
    { std::lock_guard<std::mutex> lk(g_scriptMx); ids.swap(g_launchAfterScript); }
    for (auto& id : ids) if (Game* g = FindGame(id)) { g->scriptBeforeDone = true; LaunchGame(*g); }
}

#include <psapi.h>
static void PerfSessionEnded(Game& g); static void TickPerf();   // perf.inc
static int64_t LocalMidnight(int64_t t);
// ---- session start / end hooks
static void OnSessionStart(Game& g) { ApplyDisplay(g); }
static void OnSessionEnd(Game& g) {
    PerfSessionEnded(g);
    if (g_disp.gameId == g.id) RevertDisplay();
}
static void AfterSessionScripts(Game& g) {
    if (!S.scriptsOn) return;
    RunScript(g, g.scriptAfter, "After-game", false);
    RunScript(g, S.scriptAfterAll, "After-game", false);
}

// "Saves in a backup": the game is back or new here, and a backup has saves this PC doesn't
static void DrawBackBack(Game* g) {
    if (!g) { ImGui::CloseCurrentPopup(); g_conflictId.clear(); return; }
    ImGui::PushTextWrapPos(Sc(536));
    ImGui::PushFont(F_Bold); ImGui::TextWrapped("You have a backup of %s's saves", g->name.c_str()); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImGui::TextWrapped("The newest one has %d file%s, last saved %s.", g_conflictZip.files, g_conflictZip.files == 1 ? "" : "s",
                       g_conflictZip.newest ? FmtDate(g_conflictZip.newest, "%d %b %Y, %H:%M").c_str() : "(registry only)");
    if (g_conflictLocal) ImGui::TextWrapped("The saves on this PC are older - last changed %s.", FmtDate(g_conflictLocal, "%d %b %Y, %H:%M").c_str());
    else ImGui::TextWrapped("There are no saves for it on this PC yet.");
    ImGui::TextDisabled("Save folder: %s", g->saveDir.empty() ? "(registry)" : g->saveDir.c_str());
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("Putting it back first zips whatever is in the save folder now (\"Before Restore - ...\"), so nothing is lost.");
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    bool running = g->running;
    ImGui::BeginDisabled(running || g_restoreState == 1);
    if (AccentButton("Put the backup back")) {
        g_restoreGameId = g->id;
        RestoreBackup(*g, g_conflictPath, true, S.achRestore);
        g_openRestoreSaves = true;              // shows how it went
        g_conflictId.clear(); ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Pick another backup...")) { AskRestore(*g); g_conflictId.clear(); ImGui::CloseCurrentPopup(); }
    ImGui::SameLine();
    if (ImGui::Button("Keep what's here") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        auto list = BackupsOf(*g, false);
        if (!list.empty()) { g->conflictSkipZip = list[0].when; SaveLibrary(); }    // not asked again for this backup
        g_conflictId.clear(); ImGui::CloseCurrentPopup();
    }
    if (running) { ImGui::PushFont(F_Small); ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "Close the game first - its saves can't be replaced while it runs."); ImGui::PopFont(); }
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImGui::PushFont(F_Small);
    if (ImGui::Checkbox("Offer this when a game comes back or is added", &S.offerRestore)) SaveSettings();
    ImGui::PopFont();
}

static void TickExtras() {
    TickPause();
    TickKeepAwake();
    TickScripts();
    TickPerf();
}

// ---- the per-game part in Edit
static void DrawGameRunOptions(Game& d) {
    ImGui::PushFont(F_Small);
    if (!S.displayOn) ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "Screen switching is off in Settings > Behavior.");
    ImGui::PopFont();
    SectionLabel("SCREEN");
    {
        const auto& modes = ScreenModes();
        std::string cur = d.resW ? Fmt("%d x %d", d.resW, d.resH) + (d.resHz ? Fmt(" @ %d Hz", d.resHz) : std::string()) : std::string("Leave it as it is");
        ImGui::SetNextItemWidth(Sc(260));
        if (ImGui::BeginCombo("Screen mode", cur.c_str())) {
            if (ImGui::Selectable("Leave it as it is", d.resW == 0)) { d.resW = d.resH = d.resHz = 0; }
            for (auto& m : modes) {
                std::string l = Fmt("%d x %d @ %d Hz", m.w, m.h, m.hz);
                if (ImGui::Selectable(l.c_str(), d.resW == m.w && d.resH == m.h && d.resHz == m.hz)) { d.resW = m.w; d.resH = m.h; d.resHz = m.hz; }
            }
            ImGui::EndCombo();
        }
        static const char* hdr[] = {"Leave HDR as it is", "Turn HDR on", "Turn HDR off"};
        ImGui::SetNextItemWidth(Sc(260)); ImGui::Combo("HDR", &d.hdrMode, hdr, 3);
        ImGui::PushFont(F_Small);
        ImGui::TextDisabled("Switched when the game starts, put back when it closes. HDR only changes on screens that support it.");
        ImGui::PopFont();
    }
    SectionLabel("SCRIPTS");
    ImGui::PushFont(F_Small);
    if (!S.scriptsOn) ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "Scripts are off in Settings > Behavior.");
    ImGui::PopFont();
    ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputTextWithHint("##sbef", "Before it starts, e.g. \"C:\\Tools\\trainer.exe\" or mount.bat", &d.scriptBefore);
    ImGui::Checkbox("Wait for it to finish before starting the game (up to 2 minutes)", &d.scriptWait);
    ImGui::SetNextItemWidth(-FLT_MIN); ImGui::InputTextWithHint("##saft", "After it closes, e.g. a backup to your NAS", &d.scriptAfter);
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("Run hidden with cmd /c. \"Before\" runs when you start the game from ANTI OCD; \"after\" when it closes.");
    ImGui::PopFont();
}

// ---- "Your week" > All time: the whole library
static std::string ShortDur(int64_t s);
static void DrawAllTimeStats() {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float width = Sc(572);
    int64_t total = 0, longest = 0, sessions = 0; std::string longestGame;
    int64_t byMonth[12] = {}, byDow[7] = {}, byHour[24] = {};
    std::map<std::string, int64_t> byGenre;
    std::vector<std::pair<int64_t, std::string>> top;
    std::set<int64_t> days;
    int64_t now = NowUnix();
    std::tm nt = LocalTm(now);
    int curMonthIdx = nt.tm_year * 12 + nt.tm_mon;
    for (auto& g : G) {
        if (g.totalSeconds <= 0) continue;
        total += g.totalSeconds;
        top.push_back({g.totalSeconds, g.name + (g.archivedAt ? "  (archived)" : "")});
        int64_t share = g.genres.empty() ? 0 : g.totalSeconds / (int64_t)g.genres.size();
        for (auto& ge : g.genres) byGenre[ge] += share;
        if (g.genres.empty()) byGenre["(no genre)"] += g.totalSeconds;
        for (auto& x : g.sessions) {
            sessions++;
            if (x.seconds > longest) { longest = x.seconds; longestGame = g.name; }
            days.insert(LocalMidnight(x.start));
            std::tm t = LocalTm(x.start);
            int mi = curMonthIdx - (t.tm_year * 12 + t.tm_mon);
            if (mi >= 0 && mi < 12) byMonth[11 - mi] += x.seconds;
            byDow[(t.tm_wday + 6) % 7] += x.seconds;
            // spread the session over the hours it covered
            int64_t s = x.start, left = x.seconds;
            for (int guard = 0; left > 0 && guard < 48; guard++) {
                std::tm h = LocalTm(s);
                int64_t inHour = std::min<int64_t>(left, 3600 - (h.tm_min * 60 + h.tm_sec));
                byHour[h.tm_hour] += inHour; left -= inHour; s += inHour;
            }
        }
    }
    // streak: most days in a row with any play
    int best = 0, run = 0; int64_t prev = 0;
    for (int64_t d : days) { run = (prev && d - prev <= 90000 && d - prev >= 82800) ? run + 1 : 1; best = std::max(best, run); prev = d; }
    std::sort(top.rbegin(), top.rend());

    ImGui::PushFont(F_Title); ImGui::TextUnformatted(ShortDur(total).c_str()); ImGui::PopFont();
    ImGui::SameLine(0, Sc(12)); ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("in %lld sessions on %d days", (long long)sessions, (int)days.size());
    ImGui::TextDisabled("Longest session: %s (%s)   -   Longest streak: %d day%s in a row", ShortDur(longest).c_str(), longestGame.empty() ? "-" : longestGame.c_str(), best, best == 1 ? "" : "s");
    ImGui::Dummy(ImVec2(0, Sc(6)));

    auto bars = [&](const char* label, const int64_t* v, int n, const char* const* names, int labelEvery) {
        SectionLabel(label);
        int64_t mx = 1; for (int i = 0; i < n; i++) mx = std::max(mx, v[i]);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float colW = width / n, chartH = Sc(54);
        for (int i = 0; i < n; i++) {
            float x0 = p.x + i * colW + colW * 0.18f, x1 = p.x + (i + 1) * colW - colW * 0.18f;
            float hh = chartH * (float)v[i] / (float)mx;
            dl->AddRectFilled(ImVec2(x0, p.y + chartH - std::max(hh, Sc(2))), ImVec2(x1, p.y + chartH), U32(v[i] ? V4(S.accent, 0.8f) : V4(S.panel2)), Ink() ? 0.0f : Sc(2));
            if (i % labelEvery == 0) {
                ImVec2 ts = ImGui::CalcTextSize(names[i]);
                dl->AddText(F_Small, F_Small->FontSize, ImVec2((x0 + x1 - ts.x * 0.85f) * 0.5f, p.y + chartH + Sc(4)), U32(V4(S.dim)), names[i]);
            }
            ImGui::SetCursorScreenPos(ImVec2(p.x + i * colW, p.y));
            ImGui::InvisibleButton(Fmt("##b%s%d", label, i).c_str(), ImVec2(colW, chartH));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s: %s", names[i], ShortDur(v[i]).c_str());
        }
        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(width, chartH + Sc(22)));
    };
    static std::string monthNames[12]; static const char* mn[12];
    for (int i = 0; i < 12; i++) {
        int idx = curMonthIdx - (11 - i);
        std::tm t{}; t.tm_year = idx / 12; t.tm_mon = idx % 12; t.tm_mday = 1;
        char b[16]; strftime(b, sizeof(b), "%b", &t); monthNames[i] = b; mn[i] = monthNames[i].c_str();
    }
    bars("LAST 12 MONTHS", byMonth, 12, mn, 1);
    static const char* dn[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    bars("DAY OF THE WEEK", byDow, 7, dn, 1);
    static const char* hn[24] = {"0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20", "21", "22", "23"};
    bars("TIME OF DAY", byHour, 24, hn, 3);

    auto list = [&](const char* label, std::vector<std::pair<int64_t, std::string>> v) {
        SectionLabel(label);
        int64_t mx = v.empty() ? 1 : std::max<int64_t>(1, v[0].first);
        float nameW = Sc(270), barW = width - nameW - Sc(80);
        for (size_t i = 0; i < v.size() && i < 8; i++) {
            ImVec2 p = ImGui::GetCursorScreenPos(); float h = ImGui::GetTextLineHeight();
            ImGui::PushClipRect(p, ImVec2(p.x + nameW - Sc(6), p.y + h + Sc(4)), true);
            dl->AddText(p, U32(V4(S.text)), v[i].second.c_str());
            ImGui::PopClipRect();
            float bx = p.x + nameW, by = p.y + h * 0.25f, bh = h * 0.6f;
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + barW, by + bh), U32(V4(S.panel2)), bh * 0.5f);
            dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + std::max(bh, barW * (float)v[i].first / (float)mx), by + bh), U32(V4(S.accent)), bh * 0.5f);
            dl->AddText(ImVec2(bx + barW + Sc(10), p.y), U32(V4(S.dim)), ShortDur(v[i].first).c_str());
            ImGui::Dummy(ImVec2(width, h + Sc(5)));
        }
    };
    list("MOST PLAYED", top);
    std::vector<std::pair<int64_t, std::string>> gv;
    for (auto& [k, v] : byGenre) if (v > 0) gv.push_back({v, k});
    std::sort(gv.rbegin(), gv.rend());
    if (!gv.empty()) list("BY GENRE", gv);
}

// ================================================================ scan this PC for games
struct ScanHit { std::string name, exe, why; bool pick = true; };
static std::vector<ScanHit> g_scanHits;
static std::atomic<int> g_scanState{0};       // 0 idle, 1 scanning, 2 done
static std::string g_scanStatus;
static std::mutex g_scanMx;
static bool ExeLooksLikeTool(const std::wstring& lowerName) {
    static const wchar_t* bad[] = {L"unins", L"setup", L"install", L"crash", L"report", L"redist", L"vcredist", L"dxsetup", L"dotnet", L"prereq",
                                   L"easyanticheat", L"battleye", L"helper", L"update", L"patch", L"config", L"settings", L"cef", L"server",
                                   L"dedicated", L"benchmark", L"editor", L"touchup", L"cleanup", L"dxweb", L"vc_", L"oalinst", L"physx", L"launcherpatcher", L"7z", L"python"};
    for (auto* b : bad) if (lowerName.find(b) != std::wstring::npos) return true;
    return false;
}
// The main .exe of a game folder: named like the folder / the game, big, not too deep
static std::wstring BestExeIn(const fs::path& dir, const std::string& gameName) {
    std::wstring best; double bestScore = -1e9; std::error_code ec;
    std::string nDir = sf::Norm(W2U(dir.filename().wstring())), nGame = sf::Norm(gameName);
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it.depth() > 4) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::wstring ext = LowerW(it->path().extension().wstring());
        if (ext != L".exe") continue;
        std::wstring ln = LowerW(it->path().filename().wstring());
        if (ExeLooksLikeTool(ln)) continue;
        double sc = std::log((double)std::max<uintmax_t>(1, it->file_size(ec))) - it.depth() * 1.5;
        std::string ns = sf::Norm(W2U(it->path().stem().wstring()));
        if (!ns.empty() && (ns == nDir || ns == nGame)) sc += 8;
        else if (ns.size() >= 3 && (nDir.find(ns) != std::string::npos || nGame.find(ns) != std::string::npos || ns.find(nDir) != std::string::npos)) sc += 4;
        if (ln.find(L"shipping") != std::wstring::npos) sc -= 2;        // Unreal: the small launcher next to it starts this one
        if (ln.find(L"launcher") != std::wstring::npos) sc -= 1;
        if (sc > bestScore) { bestScore = sc; best = it->path().wstring(); }
    }
    return best;
}
static void ScanThread(std::string testBase, std::set<std::wstring> known) {
    std::vector<ScanHit> hits;
    std::string err;
    bool haveManifest = sf::EnsureManifest(testBase, err);
    // places games live
    std::vector<std::pair<fs::path, bool>> roots;            // folder, "anything in here is a game"
    DWORD drives = GetLogicalDrives();
    for (int d = 0; d < 26; d++) {
        if (!(drives & (1u << d))) continue;
        std::wstring r = std::wstring(1, (wchar_t)(L'A' + d)) + L":\\";
        if (GetDriveTypeW(r.c_str()) != DRIVE_FIXED) continue;
        for (const wchar_t* sub : {L"Games", L"SteamLibrary\\steamapps\\common", L"Steam\\steamapps\\common", L"Program Files (x86)\\Steam\\steamapps\\common",
                                   L"Program Files\\Steam\\steamapps\\common", L"Epic Games", L"Program Files\\Epic Games", L"GOG Games", L"GOG Galaxy\\Games",
                                   L"Program Files (x86)\\GOG Galaxy\\Games", L"XboxGames", L"Program Files\\EA Games", L"Program Files (x86)\\Ubisoft\\Ubisoft Game Launcher\\games",
                                   L"Riot Games", L"Program Files\\Rockstar Games", L"Games\\AnkerGames\\Games"})
            roots.push_back({fs::path(r) / sub, true});
        roots.push_back({fs::path(r) / L"Program Files", false});
        roots.push_back({fs::path(r) / L"Program Files (x86)", false});
    }
    // Steam's other libraries
    {
        HKEY h; wchar_t b[MAX_PATH] = {}; DWORD bl = sizeof(b);
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", 0, KEY_READ, &h) == ERROR_SUCCESS) { RegQueryValueExW(h, L"SteamPath", nullptr, nullptr, (BYTE*)b, &bl); RegCloseKey(h); }
        std::string vdf;
        if (b[0] && ReadFileAll(fs::path(b) / L"steamapps" / L"libraryfolders.vdf", vdf)) {
            for (size_t p = 0; (p = vdf.find("\"path\"", p)) != std::string::npos; p += 6) {
                size_t a = vdf.find('"', p + 6); if (a == std::string::npos) break;
                size_t e = vdf.find('"', a + 1); if (e == std::string::npos) break;
                std::string path = vdf.substr(a + 1, e - a - 1);
                for (size_t k; (k = path.find("\\\\")) != std::string::npos;) path.erase(k, 1);
                roots.push_back({fs::path(U2W(path)) / L"steamapps" / L"common", true});
            }
        }
    }
    std::set<std::wstring> seenDirs;
    int looked = 0;
    for (auto& [root, allGames] : roots) {
        std::error_code ec;
        if (!fs::is_directory(root, ec)) continue;
        std::wstring rl = LowerW(fs::weakly_canonical(root, ec).wstring());
        for (auto& e : fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec)) {
            if (!e.is_directory(ec)) continue;
            std::wstring dl = LowerW(e.path().wstring());
            if (!seenDirs.insert(dl).second) continue;
            looked++;
            { std::lock_guard<std::mutex> lk(g_scanMx); g_scanStatus = Fmt("Looking at %d folders... %s", looked, W2U(e.path().filename().wstring()).c_str()); }
            // already in the library?
            bool have = false;
            for (auto& k : known) if (k.rfind(dl + L"\\", 0) == 0) { have = true; break; }
            if (have) continue;
            std::string folder = W2U(e.path().filename().wstring()), n = sf::Norm(folder), name, why;
            bool inManifest = false;
            if (haveManifest && n.size() >= 3 && !sf::kGeneric.count(n)) {
                std::lock_guard<std::mutex> lk(sf::mx);
                size_t blk = (size_t)-1;
                auto it = sf::byDir.find(n);
                if (it != sf::byDir.end()) blk = it->second;
                else { auto it2 = sf::byName.find(n); if (it2 != sf::byName.end()) blk = it2->second; }
                if (blk != (size_t)-1) { inManifest = true; name = sf::ParseBlock(blk).name; why = "PCGamingWiki: " + name; }
            }
            if (!inManifest && !allGames) continue;
            if (name.empty()) { name = folder; why = "in " + W2U(root.wstring()); }
            std::wstring exe = BestExeIn(e.path(), name);
            if (exe.empty() || known.count(LowerW(exe))) continue;
            hits.push_back({name, W2U(exe), why, true});
        }
    }
    std::sort(hits.begin(), hits.end(), [](const ScanHit& a, const ScanHit& b) { return LowerU(a.name) < LowerU(b.name); });
    std::lock_guard<std::mutex> lk(g_scanMx);
    g_scanHits = hits;
    g_scanStatus = Fmt("Looked at %d folders%s", looked, haveManifest ? "" : " (PCGamingWiki's list couldn't be downloaded - only game folders were checked)");
    g_scanState = 2;
}
static void DrawScan() {
    if (g_openScan) {
        ImGui::OpenPopup("Scan this PC for games"); g_openScan = false;
        if (g_scanState != 1) {
            g_scanState = 1; g_scanHits.clear();
            std::set<std::wstring> known;
            for (auto* list : {&G, &R}) for (auto& g : *list) {
                if (!g.exe.empty()) known.insert(LowerW(FullPathW(ExpandEnv(U2W(g.exe)))));
                if (g.trackProc.find_first_of("\\/") != std::string::npos) known.insert(LowerW(FullPathW(ExpandEnv(U2W(g.trackProc)))));
            }
            std::thread(ScanThread, S.metaTestBase, known).detach();
        }
    }
    BeginModalCentered(Sc(720));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (!ImGui::BeginPopupModal("Scan this PC for games", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    std::lock_guard<std::mutex> lk(g_scanMx);
    ImGui::PushTextWrapPos(Sc(676));
    ImGui::TextDisabled("Looks in your game folders (Games, Steam libraries, Epic, GOG, Xbox...) on every drive, and in Program Files "
                        "for games on PCGamingWiki's list. Games already in ANTI OCD are skipped.");
    ImGui::PopTextWrapPos();
    if (g_scanState == 1) { ImGui::TextColored(V4(S.accent), "%s", g_scanStatus.c_str()); }
    else {
        ImGui::TextDisabled("%s - found %d game%s", g_scanStatus.c_str(), (int)g_scanHits.size(), g_scanHits.size() == 1 ? "" : "s");
        if (!g_scanHits.empty()) {
            if (ImGui::SmallButton("All")) for (auto& h : g_scanHits) h.pick = true;
            ImGui::SameLine(); if (ImGui::SmallButton("None")) for (auto& h : g_scanHits) h.pick = false;
            if (ImGui::BeginChild("##scanlist", ImVec2(Sc(676), Sc(std::min(14, (int)g_scanHits.size()) * 44 + 8)), true)) {
                for (size_t i = 0; i < g_scanHits.size(); i++) {
                    auto& h = g_scanHits[i];
                    ImGui::PushID((int)i);
                    ImGui::Checkbox("##p", &h.pick); ImGui::SameLine();
                    ImGui::BeginGroup();
                    ImGui::SetNextItemWidth(Sc(250)); ImGui::InputText("##n", &h.name);
                    ImGui::SameLine(); ImGui::TextDisabled("%s", h.why.c_str());
                    ImGui::PushFont(F_Small); ImGui::TextDisabled("%s", h.exe.c_str()); ImGui::PopFont();
                    ImGui::EndGroup();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Other exe...")) { std::string e = PickFileOpen(g_hwnd, L"Programs (*.exe)\0*.exe\0", L"Pick the game's .exe"); if (!e.empty()) h.exe = e; }
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
        }
    }
    ImGui::Dummy(ImVec2(0, Sc(6)));
    int n = 0; for (auto& h : g_scanHits) n += h.pick;
    ImGui::BeginDisabled(g_scanState != 2 || n == 0);
    if (AccentButton(Fmt("Add %d game%s", n, n == 1 ? "" : "s").c_str())) {
        for (auto& h : g_scanHits) if (h.pick) AddGameFromExe(h.exe, false, h.name);
        g_scanHits.clear(); g_scanState = 0;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button(g_scanState == 1 ? "Close (keeps looking)" : "Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) { if (g_scanState == 2) g_scanState = 0; ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

// ================================================================ random game
static void DrawRandom() {
    static std::string pickId; static bool skipBeaten = true, onlyInstalled = true, onlyBacklog = false, neverPlayed = false;
    auto roll = [&]() {
        std::vector<Game*> pool;
        for (auto& g : G) {
            if (g.archivedAt || g.running) continue;
            bool beaten = std::find(g.shelves.begin(), g.shelves.end(), "Beaten") != g.shelves.end();
            bool backlog = std::find(g.shelves.begin(), g.shelves.end(), "Backlog") != g.shelves.end();
            if (skipBeaten && beaten) continue;
            if (onlyBacklog && !backlog) continue;
            if (neverPlayed && g.totalSeconds > 0) continue;
            if (onlyInstalled) { std::error_code ec; if (!fs::exists(fs::path(ExpandEnv(U2W(g.exe))), ec)) continue; }
            if (g.id == pickId && pool.size() > 0) continue;
            pool.push_back(&g);
        }
        static std::mt19937_64 r{std::random_device{}()};
        pickId = pool.empty() ? std::string() : pool[r() % pool.size()]->id;
    };
    if (g_openRandom) { ImGui::OpenPopup("Random game"); g_openRandom = false; roll(); }
    BeginModalCentered(Sc(520));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (!ImGui::BeginPopupModal("Random game", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    Game* g = FindGame(pickId);
    if (!g) ImGui::TextDisabled("No game fits - loosen the filters below.");
    else {
        ImGui::PushFont(F_Title); ImGui::TextUnformatted(g->name.c_str()); ImGui::PopFont();
        ImGui::TextDisabled("%s played%s", g->totalSeconds ? FmtDuration(g->totalSeconds).c_str() : "Never", g->lastPlayed ? (" - last " + FmtAgo(g->lastPlayed)).c_str() : "");
        if (!g->shelves.empty()) { std::string sh; for (auto& x : g->shelves) sh += (sh.empty() ? "" : ", ") + x; ImGui::TextDisabled("%s", sh.c_str()); }
    }
    ImGui::Dummy(ImVec2(0, Sc(6)));
    bool ch = false;
    ch |= ImGui::Checkbox("Skip games on the Beaten shelf", &skipBeaten);
    ch |= ImGui::Checkbox("Only games that are installed", &onlyInstalled);
    ch |= ImGui::Checkbox("Only games on the Backlog shelf", &onlyBacklog);
    ch |= ImGui::Checkbox("Only games I've never played", &neverPlayed);
    if (ch) roll();
    ImGui::Dummy(ImVec2(0, Sc(6)));
    ImGui::BeginDisabled(!g);
    if (AccentButton("Play")) { ImGui::CloseCurrentPopup(); g_selectedId = g->id; RequestLaunch(*g); }
    ImGui::SameLine();
    if (ImGui::Button("Show its page")) { g_selectedId = g->id; g_showHome = false; ImGui::CloseCurrentPopup(); }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Roll again")) roll();
    ImGui::SameLine();
    if (ImGui::Button("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ================================================================ duplicates
static void DrawDupes() {
    static std::vector<std::vector<std::string>> groups;
    if (g_openDupes) {
        ImGui::OpenPopup("Duplicates"); g_openDupes = false;
        groups.clear();
        std::map<std::string, std::vector<std::string>> by;
        for (auto& g : G) {
            std::string n = sf::Norm(g.name);
            if (!n.empty()) by["n:" + n].push_back(g.id);
            if (!g.exe.empty()) by["e:" + W2U(LowerW(FullPathW(ExpandEnv(U2W(g.exe)))))].push_back(g.id);
            if (g.steamAppId) by["s:" + std::to_string(g.steamAppId)].push_back(g.id);
        }
        std::set<std::string> used;
        for (auto& [k, ids] : by) {
            if (ids.size() < 2) continue;
            std::vector<std::string> grp;
            for (auto& id : ids) if (!used.count(id)) { grp.push_back(id); used.insert(id); }
            if (grp.size() >= 2) groups.push_back(grp);
        }
    }
    BeginModalCentered(Sc(640));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (!ImGui::BeginPopupModal("Duplicates", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    ImGui::PushTextWrapPos(Sc(596));
    ImGui::TextDisabled("Games in your library with the same name, the same .exe or the same Steam id. \"Keep this one\" moves the other "
                        "copy's sessions into it and puts the copy in Removed games (Settings) - nothing is deleted.");
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    if (groups.empty()) ImGui::TextUnformatted("No duplicates.");
    for (size_t gi = 0; gi < groups.size(); gi++) {
        auto& grp = groups[gi];
        grp.erase(std::remove_if(grp.begin(), grp.end(), [](const std::string& id) { return !FindGame(id); }), grp.end());
        if (grp.size() < 2) continue;
        ImGui::Separator();
        for (auto& id : grp) {
            Game* g = FindGame(id); if (!g) continue;
            ImGui::PushID(id.c_str());
            ImGui::TextUnformatted(g->name.c_str());
            ImGui::SameLine(); ImGui::TextDisabled("%s, %d sessions%s", FmtDuration(g->totalSeconds).c_str(), (int)g->sessions.size(), g->archivedAt ? ", archived" : "");
            ImGui::PushFont(F_Small); ImGui::TextDisabled("%s", g->exe.c_str()); ImGui::PopFont();
            if (ImGui::SmallButton("Keep this one")) {
                std::string keepId = id;
                for (auto& other : std::vector<std::string>(grp)) {
                    if (other == keepId) continue;
                    Game* o = FindGame(other); Game* k = FindGame(keepId);
                    if (!o || !k || o->running) continue;
                    for (auto& x : o->sessions) k->sessions.push_back(x);
                    std::sort(k->sessions.begin(), k->sessions.end(), [](const Session& a, const Session& b) { return a.start < b.start; });
                    k->totalSeconds += o->totalSeconds;
                    if (o->firstPlayed && (!k->firstPlayed || o->firstPlayed < k->firstPlayed)) k->firstPlayed = o->firstPlayed;
                    k->lastPlayed = std::max(k->lastPlayed, o->lastPlayed);
                    if (k->saveDir.empty() && !o->saveDir.empty()) { k->saveDir = o->saveDir; k->hasSaves = true; }
                    if (k->notes.empty()) k->notes = o->notes;
                    o->notes = "(merged into " + k->name + " on " + FmtDate(NowUnix()) + ")\n" + o->notes;
                    o->totalSeconds = 0; o->sessions.clear();          // its time now lives in the one you kept
                    Game moved = *o; moved.removedAt = NowUnix(); moved.icon = nullptr; moved.coverTex = moved.bannerTex = nullptr;
                    ReleaseIcon(*o);
                    R.push_back(moved);
                    G.erase(std::remove_if(G.begin(), G.end(), [&](const Game& x) { return x.id == other; }), G.end());
                }
                SaveLibrary();
                PushToast("Merged the duplicates", 1);
                ImGui::PopID();
                break;
            }
            ImGui::SameLine(); if (ImGui::SmallButton("Show")) { g_selectedId = id; g_showHome = false; }
            ImGui::PopID();
        }
    }
    ImGui::Dummy(ImVec2(0, Sc(6)));
    if (AccentButton("Close") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
