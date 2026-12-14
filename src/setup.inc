// ------------------------------------------------------------ first-start guide
// Shown once, the first time ANTI OCD starts with no data (and again from Settings > Behavior). Five short steps:
// used ANTI OCD before? (restore a backup / an old data folder) -> pick a look -> record your gameplay? -> everyday
// options -> add your first game. Every answer is a normal setting, so all of it can be changed later in Settings.
// (included from main.cpp, before DrawSettings)

static bool g_openSetup = false;
static int  g_setupStep = 0;
static int  g_setupRec = -1;                 // 0 no, 1 built-in, 2 OBS, 3 my own recorder
static std::vector<fs::path> g_setupDriveBackups;   // backups found in Google Drive (newest first)
static bool g_setupLooked = false;

static void FindDriveBackups() {
    g_setupDriveBackups.clear();
    fs::path d = DriveBackupDir();
    std::error_code ec;
    if (d.empty() || !fs::is_directory(d, ec)) return;
    std::vector<std::pair<int64_t, fs::path>> z;
    for (auto& e : fs::directory_iterator(d, fs::directory_options::skip_permission_denied, ec))
        if (e.is_regular_file(ec) && LowerW(e.path().extension().wstring()) == L".zip") z.push_back({FileWriteUnix(e.path()), e.path()});
    std::sort(z.begin(), z.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (auto& [t, p] : z) g_setupDriveBackups.push_back(p);
}

// An old data folder (e.g. %APPDATA%\ANTI OCD copied from another PC): its library.json + settings.json (+ art)
static void PickOldDataFolder() {
    for (auto& g : G) if (g.running) { PushToast("Close " + g.name + " first - restoring restarts ANTI OCD", 2); return; }
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"ANTI OCD library (library.json)\0library.json\0All files\0*.*\0";
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrTitle = L"Find library.json in your old ANTI OCD folder";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return;
    fs::path lib(file), dir = lib.parent_path();
    PendingRestore pr;
    if (!ReadFileAll(lib, pr.library)) { PushToast("Couldn't read that file", 2); return; }
    ReadFileAll(dir / L"settings.json", pr.settings);
    try {
        auto j = nlohmann::json::parse(pr.library);
        if (!j.contains("games") || !j["games"].is_array()) { PushToast("That isn't an ANTI OCD library.json", 2); return; }
        pr.games = (int)j["games"].size();
        for (auto& g : j["games"]) pr.seconds += g.value("totalSeconds", (int64_t)0);
        if (!pr.settings.empty()) { auto chk = nlohmann::json::parse(pr.settings); (void)chk; }
    } catch (...) { PushToast("That file is damaged or isn't an ANTI OCD library", 2); return; }
    std::error_code ec;
    if (fs::is_directory(dir / L"art", ec)) pr.artDir = (dir / L"art").wstring();
    pr.from = W2U(dir.wstring());
    pr.armed = true;
    g_restore = pr;
}

// A big clickable choice: title + a line of explanation
static bool SetupCard(const char* id, const char* title, const char* desc, bool on, float w, float h) {
    ImGui::PushID(id);
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton("##card", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float r = std::max(Sc(4), S.rounding);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(on ? Mix(V4(S.panel2), V4(S.accent), 0.14f) : V4(S.panel2, hov ? 1.0f : 0.7f)), r);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), U32(on ? V4(S.accent) : Mix(V4(S.bg), V4(S.text), hov ? 0.35f : 0.14f)), r, 0, on ? Sc(2) : Sc(1));
    float pad = Sc(14);
    if (on) dl->AddCircleFilled(ImVec2(p.x + w - pad, p.y + pad + Sc(2)), Sc(5), U32(V4(S.accent)));
    dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + pad, p.y + pad - Sc(2)), U32(V4(S.text)), title, nullptr, w - pad * 2 - Sc(10));
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + pad, p.y + pad + F_Bold->FontSize + Sc(4)), U32(V4(S.dim)), desc, nullptr, w - pad * 2);
    ImGui::PopID();
    return clicked;
}

static void ApplySetupRecording(int c) {
    g_setupRec = c;
    switch (c) {
    case 0: S.obsEnabled = false; S.recBackend = 1; S.recordReminder = false; S.autoRecordNew = false; break;   // Ctrl+Alt+R still records, built-in
    case 1: S.obsEnabled = true; S.recBackend = 1; S.recordReminder = false; break;
    case 2: S.obsEnabled = true; S.recBackend = 0; S.recordReminder = false; break;
    case 3: S.obsEnabled = false; S.recBackend = 1; S.recordReminder = true; S.autoRecordNew = false; break;
    }
}

static void FinishSetup() {
    S.setupDone = true;
    SaveSettings();
    ImGui::CloseCurrentPopup();
}

static void DrawSetup() {
    if (g_openSetup) {
        ImGui::OpenPopup("Welcome to ANTI OCD###setup");
        g_openSetup = false; g_setupStep = 0; g_setupLooked = false;
        FindDriveBackups();
        if (g_setupRec < 0) g_setupRec = S.obsEnabled ? (S.recBackend == 1 ? 1 : 2) : (S.recordReminder && S.setupDone ? 3 : 0);
    }
    BeginModalCentered(Sc(760));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(26), Sc(22)));
    if (!ImGui::BeginPopupModal("Welcome to ANTI OCD###setup", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    const char* steps[] = {"Welcome", "Look", "Recording", "Everyday", "Your games"};
    const int N = 5;
    float W = ImGui::GetContentRegionAvail().x;
    // step header: 1 Welcome - 2 Look - ...
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float seg = W / N;
        for (int i = 0; i < N; i++) {
            float x = p.x + seg * i;
            bool done = i < g_setupStep, cur = i == g_setupStep;
            ImU32 c = U32(cur || done ? V4(S.accent) : Mix(V4(S.bg), V4(S.text), 0.25f));
            dl->AddRectFilled(ImVec2(x, p.y), ImVec2(x + seg - Sc(6), p.y + Sc(3)), c, Sc(2));
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(x, p.y + Sc(8)), U32(cur ? V4(S.text) : V4(S.dim)), Fmt("%d  %s", i + 1, steps[i]).c_str());
        }
        ImGui::Dummy(ImVec2(W, Sc(8) + F_Small->FontSize + Sc(14)));
    }
    float colW = (W - Sc(12)) * 0.5f;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + W);

    if (g_setupStep == 0) {
        ImGui::PushFont(F_Title); ImGui::TextUnformatted("Welcome to ANTI OCD"); ImGui::PopFont();
        ImGui::TextDisabled("It keeps track of your games for you - playtime, save backups, achievements and recordings. "
                            "This takes about a minute, and everything here can be changed later in Settings.");
        ImGui::Dummy(ImVec2(0, Sc(10)));
        ImGui::PushFont(F_Bold); ImGui::TextUnformatted("Have you used ANTI OCD before?"); ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        float cw = (W - Sc(24)) / 3, ch = Sc(92);
        bool restoring = g_restore.armed;
        if (SetupCard("new", "No, I'm new", "Start with an empty library - you'll add your games at the end.", !restoring, cw, ch)) g_restore = PendingRestore();
        ImGui::SameLine(0, Sc(12));
        if (SetupCard("zip", "I have a backup", "A .zip from Settings > Data (\"Back up\") - your library, playtime and settings.", restoring && g_restore.artDir.empty() && g_restore.from.find(".zip") != std::string::npos, cw, ch)) PickRestoreBackup();
        ImGui::SameLine(0, Sc(12));
        if (SetupCard("dir", "I have my old ANTI OCD folder", "Copied from another PC or a reinstall: pick the library.json inside it.", restoring && !g_restore.artDir.empty(), cw, ch)) PickOldDataFolder();
        if (!g_setupDriveBackups.empty() && !restoring) {
            ImGui::Dummy(ImVec2(0, Sc(8)));
            const fs::path& b = g_setupDriveBackups.front();
            ImGui::TextColored(V4(S.accent), "Found a backup in your Google Drive: %s (%s)", W2U(b.filename().wstring()).c_str(), FmtDate(FileWriteUnix(b), "%Y-%m-%d %H:%M").c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Use this backup")) {
                PendingRestore pr; std::string err;
                if (ReadDataBackup(b, pr, err)) g_restore = pr; else PushToast("Can't use that backup: " + err, 2);
            }
        }
        if (g_restore.armed) {
            ImGui::Dummy(ImVec2(0, Sc(10)));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(S.panel2));
            ImGui::BeginChild("##setuprestore", ImVec2(W, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextWrapped("Bring back %s?", g_restore.from.c_str());
            ImGui::TextDisabled("%d game%s with %s of playtime%s. ANTI OCD restarts with it - your games, looks and recording settings "
                                "come back as they were, so the rest of this guide isn't needed.",
                                g_restore.games, g_restore.games == 1 ? "" : "s", FmtDuration(g_restore.seconds).c_str(),
                                g_restore.artDir.empty() ? "" : " (and its cover art)");
            if (AccentButton("Restore and restart")) {
                bool busy = false;
                for (auto& g : G) if (g.running) { busy = true; PushToast("Close " + g.name + " first", 2); }
                if (!busy) { S.setupDone = true; SaveSettings(); g_restoreNow = true; g_quitRequested = true; PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel##setuprestore")) g_restore = PendingRestore();
            ImGui::PopTextWrapPos();
            ImGui::EndChild();
            ImGui::PopStyleColor();
        }
    }
    else if (g_setupStep == 1) {
        ImGui::PushFont(F_Title); ImGui::TextUnformatted("Pick a look"); ImGui::PopFont();
        ImGui::TextDisabled("How the whole app looks. Try them - it changes right away. Settings > Looks has them too.");
        ImGui::Dummy(ImVec2(0, Sc(8)));
        int shown = 0, count = 0;
        for (int i = 0; i < LOOK_COUNT; i++) if (LookExists(i)) count++;
        float cw = (W - Sc(12) * (count - 1)) / count, ch = cw * 0.62f;
        for (int i = 0; i < LOOK_COUNT; i++) {
            if (!LookExists(i)) continue;
            ImGui::PushID(2600 + i);
            if (shown++) ImGui::SameLine(0, Sc(12));
            ImGui::BeginGroup();
            ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##lk", ImVec2(cw, ch))) { ApplyLook(i); g_setupLooked = true; }
            bool hov = ImGui::IsItemHovered(), on = S.look == i;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            LookPreview(dl, i, p, ImVec2(p.x + cw, p.y + ch));
            dl->AddRect(p, ImVec2(p.x + cw, p.y + ch), on ? U32(V4(S.accent)) : U32(Mix(V4(S.bg), V4(S.text), hov ? 0.45f : 0.15f)), Sc(4), 0, on ? Sc(2.5f) : Sc(1));
            ImGui::PushFont(F_Bold); ImGui::TextUnformatted(i == 0 ? "Original" : kLooks[i].name); ImGui::PopFont();
            ImGui::EndGroup();
            ImGui::PopID();
        }
        ImGui::Dummy(ImVec2(0, Sc(4)));
        if (S.look >= 0 && S.look < LOOK_COUNT) { ImGui::PushFont(F_Small); ImGui::TextDisabled("%s", kLooks[S.look].blurb); ImGui::PopFont(); }
    }
    else if (g_setupStep == 2) {
        ImGui::PushFont(F_Title); ImGui::TextUnformatted("Do you want to record your gameplay?"); ImGui::PopFont();
        ImGui::TextDisabled("ANTI OCD can record by itself, drive OBS for you, or just remind you to start your own recorder.");
        ImGui::Dummy(ImVec2(0, Sc(8)));
        float ch = Sc(84);
        if (SetupCard("r0", "No, I don't record", "Just playtime, saves and achievements. You can still press Ctrl+Alt+R in a game to record it.", g_setupRec == 0, colW, ch)) ApplySetupRecording(0);
        ImGui::SameLine(0, Sc(12));
        if (SetupCard("r1", "Yes - ANTI OCD records it", "Nothing to install. Records the game's window with only its sound, on your graphics card. (beta)", g_setupRec == 1, colW, ch)) { if (g_setupRec != 1 && g_setupRec != 2) S.autoRecordNew = true; ApplySetupRecording(1); }
        if (SetupCard("r2", "Yes - I use OBS", "ANTI OCD starts and stops OBS's recording with your games and files each video under its game.", g_setupRec == 2, colW, ch)) { if (g_setupRec != 1 && g_setupRec != 2) S.autoRecordNew = true; ApplySetupRecording(2); }
        ImGui::SameLine(0, Sc(12));
        if (SetupCard("r3", "I use my own recorder", "ShadowPlay, AMD, Xbox Game Bar... ANTI OCD reminds you to start it before a game opens.", g_setupRec == 3, colW, ch)) ApplySetupRecording(3);
        ImGui::Dummy(ImVec2(0, Sc(8)));
        if (g_setupRec == 1) {
            SectionLabel("BUILT-IN RECORDER");
            const int hs[] = {0, 1440, 1080, 720};
            const char* hl[] = {"Monitor's own", "1440p", "1080p", "720p"};
            int cur = 2; for (int i = 0; i < 4; i++) if (hs[i] == S.recHeight) cur = i;
            ImGui::SetNextItemWidth(Sc(160));
            if (ImGui::Combo("##setres", &cur, hl, 4)) S.recHeight = hs[cur];
            ImGui::SameLine(0, Sc(10));
            int fi = S.recFps == 30 ? 0 : 1; const char* fl[] = {"30 fps", "60 fps"};
            ImGui::SetNextItemWidth(Sc(100));
            if (ImGui::Combo("##setfps", &fi, fl, 2)) S.recFps = fi ? 60 : 30;
            ImGui::SameLine(0, Sc(10));
            int q = (S.recCodec <= 0) ? 0 : 1; const char* ql[] = {"Plays everywhere (H.264)", "Smaller files (HEVC / AV1)"};
            ImGui::SetNextItemWidth(Sc(250));
            if (ImGui::Combo("##setq", &q, ql, 2)) {
                if (q == 0) { S.recCodec = -1; S.recRc = 1; S.recMbps = 20; }
                else { rec::HwInfo hw = rec::DetectHwEncoders(); S.recCodec = (hw.mask & 4) ? 2 : (hw.mask & 2) ? 1 : 0; S.recRc = 1; S.recMbps = S.recCodec ? 12 : 20; }
            }
            ImGui::Checkbox("The game's sound", &S.recGameAudio);
            ImGui::SameLine(0, Sc(20));
            ImGui::Checkbox("My microphone", &S.recMic);
        } else if (g_setupRec == 2) {
            SectionLabel("CONNECT TO OBS");
            ImGui::TextDisabled("In OBS: Tools > WebSocket Server Settings > tick \"Enable WebSocket server\", then \"Show Connect Info\" for the port and password.");
            ImGui::SetNextItemWidth(Sc(110));
            ImGui::InputInt("Port##setobsport", &S.obsPort, 0, 0);
            ImGui::SameLine(0, Sc(16));
            ImGui::SetNextItemWidth(Sc(220));
            ImGui::InputText("Password##setobspw", &S.obsPassword, ImGuiInputTextFlags_Password);
            ImGui::SameLine(0, Sc(16));
            if (ImGui::Button("Test connection##set")) { SaveSettings(); SetObsStatus("Testing..."); EnqueueObs(OBSJ_TEST, nullptr); }
            std::string st; { std::lock_guard<std::mutex> lk(g_obsMx); st = g_obsStatus; }
            if (!st.empty()) { ImGui::PushFont(F_Small); ImGui::TextDisabled("OBS: %s", st.c_str()); ImGui::PopFont(); }
        }
        if (g_setupRec == 1 || g_setupRec == 2) {
            ImGui::Checkbox("Record every game I add automatically", &S.autoRecordNew);
            HelpTip("Each new game gets \"Record automatically\" and a recordings folder (Videos\\ANTI OCD\\<game>). Change it per game in Edit.");
            ImGui::PushFont(F_Small);
            ImGui::TextDisabled("While it records, a red REC badge with the time shows over the game - click it, or press Ctrl+Alt+R, to stop. "
                                "The badge never ends up in the video.");
            ImGui::PopFont();
        }
    }
    else if (g_setupStep == 3) {
        ImGui::PushFont(F_Title); ImGui::TextUnformatted("Everyday"); ImGui::PopFont();
        ImGui::TextDisabled("Playtime is only counted while ANTI OCD runs, so it's best kept in the tray.");
        ImGui::Dummy(ImVec2(0, Sc(8)));
        if (ImGui::Checkbox("Start with Windows (quietly, in the tray)", &S.startWithWindows)) SetStartWithWindows(S.startWithWindows);
        ImGui::Checkbox("Closing the window keeps ANTI OCD running in the tray", &S.closeToTray);
        ImGui::Checkbox("Show an \"Achievement unlocked\" popup over the game", &S.popupOn);
        if (S.popupOn) { ImGui::SameLine(0, Sc(16)); ImGui::Checkbox("with a sound", &S.achSound); }
        ImGui::Checkbox("A summary of my week every Monday", &S.weeklySummary);
        bool drive = !DriveBackupDir().empty();
        ImGui::BeginDisabled(!drive);
        ImGui::Checkbox("Back up my ANTI OCD data to Google Drive once a day", &S.dataAutoBackup);
        ImGui::EndDisabled();
        if (!drive) { ImGui::SameLine(); ImGui::PushFont(F_Small); ImGui::TextDisabled("(needs Google Drive for desktop)"); ImGui::PopFont(); }
        ImGui::Dummy(ImVec2(0, Sc(8)));
        ImGui::PushFont(F_Small);
        ImGui::TextDisabled("Covers and game info (release year, developer, genres) come from IGDB - add your own free keys any time in "
                            "Settings > Game info. Achievements of games running through RUNE / CODEX / GSE / Goldberg show up by themselves "
                            "once a game has its save folder set.");
        ImGui::PopFont();
    }
    else {
        ImGui::PushFont(F_Title); ImGui::TextUnformatted("Add your first game"); ImGui::PopFont();
        ImGui::TextDisabled("Any game with an .exe - Steam, Epic, GOG, emulators, anything. You can also drag .exe files onto the window any time.");
        ImGui::Dummy(ImVec2(0, Sc(8)));
        float ch = Sc(76);
        if (SetupCard("a1", "Browse for the game's .exe", "Pick the file you start the game with. You then name it and set its save folder.", false, colW, ch)) {
            FinishSetup();
            std::string exe = PickExe(g_hwnd);
            if (!exe.empty()) AddGameFromExe(exe, true);
        }
        ImGui::SameLine(0, Sc(12));
        if (SetupCard("a2", "Pick a game that's running now", "Start the game first, then choose its window from the list - the .exe is found for you.", false, colW, ch)) {
            FinishSetup(); g_openRunning = true;
        }
        ImGui::Dummy(ImVec2(0, Sc(10)));
        SectionLabel("GOOD TO KNOW");
        ImGui::PushFont(F_Small);
        ImGui::BulletText("Playtime counts whenever a game runs - started from ANTI OCD or not.");
        ImGui::BulletText("Set a game's save folder (Edit) for one-click save backups and achievements from its saves.");
        ImGui::BulletText("Right-click a game for everything else: favourite, rate, back up saves, desktop shortcut...");
        if (S.obsEnabled) ImGui::BulletText("Ctrl+Alt+R stops or starts recording while you play.");
        ImGui::BulletText("This guide is in Settings > Behavior if you want it again.");
        ImGui::PopFont();
    }
    ImGui::PopTextWrapPos();

    // footer
    ImGui::Dummy(ImVec2(0, Sc(12)));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    if (g_setupStep < N - 1) { if (ImGui::Button("Skip setup")) { FinishSetup(); } }
    float bw = Sc(120);
    float right = ContentRightLocal();
    ImGui::SameLine(right - bw * 2 - Sc(8));
    ImGui::BeginDisabled(g_setupStep == 0);
    if (ImGui::Button("Back", ImVec2(bw, 0))) g_setupStep--;
    ImGui::EndDisabled();
    ImGui::SameLine(right - bw);
    bool restoringNow = g_setupStep == 0 && g_restore.armed;
    ImGui::BeginDisabled(restoringNow);
    if (g_setupStep < N - 1) { { if (AccentButton(g_setupStep == 0 ? "Get started" : "Next", ImVec2(bw, 0))) {
        if (g_setupStep == 2) ApplySetupRecording(g_setupRec);      // the choice shown counts, even if it wasn't clicked
        g_setupStep++; SaveSettings();
    } } }
    else if (AccentButton("Finish", ImVec2(bw, 0))) FinishSetup();
    ImGui::EndDisabled();
    ImGui::EndPopup();
}
