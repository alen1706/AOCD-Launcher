// ------------------------------------------------------------ looks: Original, Steam, Epic, Console, Ledger
// A look is more than colours: each one has its own way of showing the library and the game page.
// "Original" is ANTI OCD as you set it up yourself (Appearance + Layout). Picking another look keeps your own colours
// and style aside and brings them back when you return to Original.
// (included from main.cpp, before DrawMain)

enum { LOOK_ORIGINAL = 0, LOOK_STEAM = 1, LOOK_EPIC = 2, LOOK_REMOVED_3 = 3 /* was Bookshelf */, LOOK_CONSOLE = 4, LOOK_LEDGER = 5, LOOK_COUNT = 6 };
struct LookDef { const char* name; const char* blurb; float accent[3], bg[3], panel[3], panel2[3], text[3], dim[3]; int uiStyle; float rounding; int font; bool autoAccent; };
static const LookDef kLooks[LOOK_COUNT] = {
    {"Original look", "Your own colours, fonts and layout (Appearance + Layout)", {}, {}, {}, {}, {}, {}, 0, 2, 0, true},
    {"Steam", "Blue-grey, game list on the left, big art and a green Play bar", RGBF(102,192,244), RGBF(27,40,56),  RGBF(23,29,37),  RGBF(42,71,94),  RGBF(220,222,223), RGBF(143,152,160), 1, 2, 1, false},
    {"Epic", "Near-black, a slim menu rail, big rounded covers", RGBF(38,187,255),  RGBF(16,16,20),  RGBF(24,24,28),  RGBF(40,40,44),  RGBF(255,255,255), RGBF(166,166,170), 1, 8, 1, false},
    {"", "", {}, {}, {}, {}, {}, {}, 0, 2, 0, true},     // 3: the Bookshelf look, removed (number kept so saved settings stay right)
    {"Console", "Big-screen home: the game's art fills the screen, arrow keys to browse", RGBF(61,139,255), RGBF(11,13,18), RGBF(18,21,28), RGBF(27,31,41), RGBF(244,246,251), RGBF(154,163,181), 1, 16, 0, true},
    {"Ledger", "Every game in one sortable table - hours, sessions, achievements", RGBF(242,193,78), RGBF(14,14,13), RGBF(20,20,19), RGBF(30,30,28), RGBF(236,234,228), RGBF(141,138,130), 0, 0, 2, false},
};

static bool LookExists(int i) { return i >= 0 && i < LOOK_COUNT && i != LOOK_REMOVED_3; }
static void ApplyLookPalette(int idx) {
    if (idx <= 0 || !LookExists(idx)) return;
    const LookDef& L = kLooks[idx];
    memcpy(S.accent, L.accent, 12); memcpy(S.bg, L.bg, 12); memcpy(S.panel, L.panel, 12);
    memcpy(S.panel2, L.panel2, 12); memcpy(S.text, L.text, 12); memcpy(S.dim, L.dim, 12);
    S.uiStyle = L.uiStyle; S.rounding = L.rounding; S.fontChoice = L.font; S.autoAccent = L.autoAccent;
    g_accentOverridden = false;
    g_styleDirty = true; g_fontsDirty = true;
}
static void ApplyLook(int idx) {
    if (!LookExists(idx)) idx = LOOK_ORIGINAL;
    if (idx == S.look) return;
    if (S.look == LOOK_ORIGINAL) {          // keep yours aside
        memcpy(S.stAccent, UserAccent(), 12); memcpy(S.stBg, S.bg, 12); memcpy(S.stPanel, S.panel, 12);
        memcpy(S.stPanel2, S.panel2, 12); memcpy(S.stText, S.text, 12); memcpy(S.stDim, S.dim, 12);
        S.stUiStyle = S.uiStyle; S.stFont = S.fontChoice; S.stTheme = S.theme; S.stRounding = S.rounding; S.stAutoAccent = S.autoAccent;
        S.lookStash = true;
    }
    if (idx == LOOK_ORIGINAL) {
        if (S.lookStash) {
            memcpy(S.accent, S.stAccent, 12); memcpy(S.bg, S.stBg, 12); memcpy(S.panel, S.stPanel, 12);
            memcpy(S.panel2, S.stPanel2, 12); memcpy(S.text, S.stText, 12); memcpy(S.dim, S.stDim, 12);
            S.uiStyle = S.stUiStyle; S.fontChoice = S.stFont; S.theme = S.stTheme; S.rounding = S.stRounding; S.autoAccent = S.stAutoAccent;
        } else {                     // nothing kept aside: the default Ink look
            ApplyTheme(kInkThemeFirst); S.uiStyle = 0; S.rounding = 2.0f; S.fontChoice = 0; S.autoAccent = true;
        }
        g_accentOverridden = false; g_styleDirty = true; g_fontsDirty = true;
        g_showHome = S.gridView;
    } else {
        ApplyLookPalette(idx);
        g_showHome = true;
    }
    S.look = idx;
    SaveSettings();
}
static bool LookHasHome() { return S.look != LOOK_ORIGINAL || S.gridView; }

// ---- small drawing helpers
static ImU32 RGBA8(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
static void FitImage(ImDrawList* dl, ID3D11ShaderResourceView* tex, int tw, int th, ImVec2 a, ImVec2 b, float rounding = 0, ImU32 tint = IM_COL32_WHITE, float yBias = 0.5f, ImDrawFlags fl = 0) {
    if (!tex || tw <= 0 || th <= 0) return;
    float ar = (float)tw / th, box = (b.x - a.x) / std::max(1.0f, b.y - a.y);
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (ar > box) { float u = box / ar; uv0.x = (1 - u) * 0.5f; uv1.x = uv0.x + u; }
    else { float v = ar / box; uv0.y = (1 - v) * yBias; uv1.y = uv0.y + v; }
    if (rounding > 0) dl->AddImageRounded((ImTextureID)(intptr_t)tex, a, b, uv0, uv1, tint, rounding, fl);
    else dl->AddImage((ImTextureID)(intptr_t)tex, a, b, uv0, uv1, tint);
}
static void ShadowText(ImDrawList* dl, ImFont* f, ImVec2 p, ImU32 col, const char* t, float wrap = 0) {
    dl->AddText(f, f->FontSize, ImVec2(p.x + 1, p.y + 2), IM_COL32(0, 0, 0, 150), t, nullptr, wrap);
    dl->AddText(f, f->FontSize, p, col, t, nullptr, wrap);
}
static std::string Ellipsize(ImFont* f, float size, const std::string& s, float maxW) {
    if (f->CalcTextSizeA(size, FLT_MAX, 0, s.c_str()).x <= maxW) return s;
    std::string t = s;
    while (!t.empty()) {
        do { t.pop_back(); } while (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0x80);
        if (f->CalcTextSizeA(size, FLT_MAX, 0, (t + "...").c_str()).x <= maxW) return t + "...";
    }
    return "";
}
// simple line icons for menus
enum { GLY_GRID, GLY_BOX, GLY_WEEK, GLY_GEAR, GLY_TAG, GLY_PLUS, GLY_SEARCH, GLY_FOLDER, GLY_STAR, GLY_PLAY, GLY_DOTS };
static void Glyph(ImDrawList* dl, int k, ImVec2 c, float s, ImU32 col, float th = 0) {
    if (th <= 0) th = std::max(1.0f, s * 0.11f);
    float h = s * 0.5f;
    switch (k) {
    case GLY_GRID: { float g = s * 0.12f, q = (s - g) * 0.5f;
        for (int i = 0; i < 4; i++) { float x = c.x - h + (i % 2) * (q + g), y = c.y - h + (i / 2) * (q + g); dl->AddRect(ImVec2(x, y), ImVec2(x + q, y + q), col, s * 0.08f, 0, th); } break; }
    case GLY_BOX: dl->AddRect(ImVec2(c.x - h, c.y - h * 0.55f), ImVec2(c.x + h, c.y + h), col, s * 0.06f, 0, th);
        dl->AddRect(ImVec2(c.x - h * 1.1f, c.y - h), ImVec2(c.x + h * 1.1f, c.y - h * 0.55f), col, s * 0.06f, 0, th);
        dl->AddLine(ImVec2(c.x - h * 0.3f, c.y), ImVec2(c.x + h * 0.3f, c.y), col, th); break;
    case GLY_WEEK: dl->AddRect(ImVec2(c.x - h, c.y - h * 0.8f), ImVec2(c.x + h, c.y + h), col, s * 0.08f, 0, th);
        dl->AddLine(ImVec2(c.x - h, c.y - h * 0.3f), ImVec2(c.x + h, c.y - h * 0.3f), col, th);
        for (int i = 0; i < 3; i++) dl->AddRectFilled(ImVec2(c.x - h * 0.6f + i * h * 0.5f, c.y + h * 0.05f), ImVec2(c.x - h * 0.4f + i * h * 0.5f, c.y + h * 0.6f - (i == 1 ? h * 0.3f : 0)), col); break;
    case GLY_GEAR: dl->AddCircle(c, h * 0.62f, col, 0, th); dl->AddCircle(c, h * 0.22f, col, 0, th);
        for (int i = 0; i < 8; i++) { float a = i * IM_PI / 4; dl->AddLine(ImVec2(c.x + cosf(a) * h * 0.62f, c.y + sinf(a) * h * 0.62f), ImVec2(c.x + cosf(a) * h * 0.95f, c.y + sinf(a) * h * 0.95f), col, th * 1.4f); } break;
    case GLY_TAG: { ImVec2 p[5] = {ImVec2(c.x - h, c.y - h * 0.6f), ImVec2(c.x + h * 0.35f, c.y - h * 0.6f), ImVec2(c.x + h, c.y), ImVec2(c.x + h * 0.35f, c.y + h * 0.6f), ImVec2(c.x - h, c.y + h * 0.6f)};
        dl->AddPolyline(p, 5, col, ImDrawFlags_Closed, th); dl->AddCircleFilled(ImVec2(c.x - h * 0.45f, c.y), s * 0.07f, col); break; }
    case GLY_PLUS: dl->AddLine(ImVec2(c.x - h * 0.7f, c.y), ImVec2(c.x + h * 0.7f, c.y), col, th * 1.3f); dl->AddLine(ImVec2(c.x, c.y - h * 0.7f), ImVec2(c.x, c.y + h * 0.7f), col, th * 1.3f); break;
    case GLY_SEARCH: dl->AddCircle(ImVec2(c.x - h * 0.15f, c.y - h * 0.15f), h * 0.55f, col, 0, th); dl->AddLine(ImVec2(c.x + h * 0.25f, c.y + h * 0.25f), ImVec2(c.x + h * 0.8f, c.y + h * 0.8f), col, th * 1.3f); break;
    case GLY_FOLDER: { ImVec2 p[6] = {ImVec2(c.x - h, c.y - h * 0.6f), ImVec2(c.x - h * 0.2f, c.y - h * 0.6f), ImVec2(c.x, c.y - h * 0.35f), ImVec2(c.x + h, c.y - h * 0.35f), ImVec2(c.x + h, c.y + h * 0.7f), ImVec2(c.x - h, c.y + h * 0.7f)};
        dl->AddPolyline(p, 6, col, ImDrawFlags_Closed, th); break; }
    case GLY_STAR: case GLY_PLAY: case GLY_DOTS: default:
        if (k == GLY_PLAY) dl->AddTriangleFilled(ImVec2(c.x - h * 0.45f, c.y - h * 0.6f), ImVec2(c.x - h * 0.45f, c.y + h * 0.6f), ImVec2(c.x + h * 0.6f, c.y), col);
        else if (k == GLY_DOTS) for (int i = -1; i <= 1; i++) dl->AddCircleFilled(ImVec2(c.x + i * h * 0.55f, c.y), s * 0.08f, col);
        else { ImVec2 pts[10]; for (int i = 0; i < 10; i++) { float a = -IM_PI / 2 + i * IM_PI / 5, r = (i % 2) ? h * 0.42f : h; pts[i] = ImVec2(c.x + cosf(a) * r, c.y + sinf(a) * r + h * 0.08f); }
            for (int i = 0; i < 10; i += 2) dl->AddTriangleFilled(c, pts[i], pts[(i + 1) % 10], col), dl->AddTriangleFilled(c, pts[i], pts[(i + 9) % 10], col); }
        break;
    }
}
static ImVec4 CoverTone(Game& g) {         // the cover's strongest colour, else a colour from the name
    EnsureArt(g);
    if (g.hasCoverAccent) return ImVec4(g.coverAccent[0], g.coverAccent[1], g.coverAccent[2], 1);
    return ImGui::ColorConvertU32ToFloat4(NameColor(g.name));
}
static std::string AchLine(const Game& g) { return g.achTotal ? Fmt("%d / %d achievements", g.achUnlocked, g.achTotal) : std::string(); }

// The play button every look draws its own way.  style: LOOK_STEAM green bar, LOOK_EPIC cyan, LOOK_CONSOLE white pill, else accent
static void LookPlayButton(Game& g, ImVec2 size, int style, const char* id = "##lookplay") {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + size.x, p.y + size.y);
    bool gone = !g.running && ExeGone(g);
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (clicked && !g.running) { if (gone) { g_draft = g; g_editorIsNew = false; g_openEditor = true; } else RequestLaunch(g); }
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const char* lbl = g.running ? (style == LOOK_STEAM ? "RUNNING" : style == LOOK_EPIC ? "Running" : style == LOOK_CONSOLE ? "Playing now" : "RUNNING")
                    : gone ? (style == LOOK_EPIC || style == LOOK_CONSOLE ? "Find game" : "DELETED")
                    : (style == LOOK_EPIC ? "Launch" : style == LOOK_CONSOLE ? "Play" : "PLAY");
    ImU32 tc = IM_COL32_WHITE;
    float r = style == LOOK_STEAM ? Sc(2) : style == LOOK_EPIC ? Sc(8) : style == LOOK_CONSOLE ? size.y * 0.5f : S.rounding;
    if (gone) { ImVec4 red = DeletedRed(); if (hov) red = Mix(red, ImVec4(1, 1, 1, 1), 0.12f); dl->AddRectFilled(p, q, U32(red), r); }
    else if (style == LOOK_STEAM) {
        ImU32 t0 = g.running ? RGBA8(71, 191, 255) : hov ? RGBA8(142, 214, 41) : RGBA8(117, 176, 34);
        ImU32 t1 = g.running ? RGBA8(26, 68, 194) : hov ? RGBA8(106, 166, 33) : RGBA8(88, 138, 27);
        if (act) { t0 = RGBA8(88, 138, 27); }
        dl->AddRectFilledMultiColor(p, q, t0, t1, t1, t0);
        dl->AddRect(p, q, RGBA8(255, 255, 255, 25), r);
    } else if (style == LOOK_EPIC) {
        ImVec4 c = g.running ? GreenCol() : V4(S.accent);
        if (hov) c = Mix(c, ImVec4(1, 1, 1, 1), 0.15f);
        dl->AddRectFilled(p, q, U32(c), r);
        tc = RGBA8(16, 16, 20);
    } else if (style == LOOK_CONSOLE) {
        ImVec4 c = g.running ? GreenCol() : ImVec4(1, 1, 1, hov ? 1.0f : 0.94f);
        dl->AddRectFilled(p, q, U32(c), r);
        tc = RGBA8(14, 16, 22);
    } else {
        ImVec4 c = g.running ? ImVec4(0.18f, 0.62f, 0.34f, 1) : V4(S.accent);
        if (hov) c = Mix(c, ImVec4(1, 1, 1, 1), 0.12f);
        dl->AddRectFilled(p, q, U32(c), r);
        tc = g.running ? IM_COL32_WHITE : U32(OnAccent());
    }
    ImFont* f = F_Bold;
    ImVec2 ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0, lbl);
    bool tri = !g.running && !gone;
    float tw = ts.x + (tri ? Sc(18) : 0), x = p.x + (size.x - tw) * 0.5f, cy = p.y + size.y * 0.5f;
    if (tri) { float t = Sc(8); dl->AddTriangleFilled(ImVec2(x, cy - t * 0.65f), ImVec2(x, cy + t * 0.65f), ImVec2(x + t, cy), tc); x += Sc(18); }
    dl->AddText(f, f->FontSize, ImVec2(x, cy - ts.y * 0.5f), tc, lbl);
    if (gone) HelpTip(("The game's .exe isn't there any more:\n" + g.exe + "\n\nClick to choose where it is now.").c_str());
}

// small round icon button
static bool RoundIconButton(const char* id, int glyph, float d, ImVec4 bg, ImVec4 fg, const char* tip, bool on = false) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool c = ImGui::InvisibleButton(id, ImVec2(d, d));
    bool h = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 ctr(p.x + d * 0.5f, p.y + d * 0.5f);
    dl->AddCircleFilled(ctr, d * 0.5f, U32(h ? Mix(bg, ImVec4(1, 1, 1, 1), 0.12f) : bg));
    Glyph(dl, glyph, ctr, d * 0.42f, U32(on ? ImVec4(0.98f, 0.78f, 0.20f, 1) : fg));
    if (tip) HelpTip(tip);
    return c;
}

// The secondary buttons on a game page (shared by the Steam and Epic pages)
static void PageSecondaryButtons(Game& g, ImVec4 bg, ImVec4 hov, float rounding, float h) {
    ImGui::PushStyleColor(ImGuiCol_Button, bg); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hov); ImGui::PushStyleColor(ImGuiCol_ButtonActive, Mix(hov, ImVec4(1, 1, 1, 1), 0.08f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, rounding);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(14), (h - ImGui::GetFontSize()) * 0.5f));
    {
        std::error_code ec;
        ImGui::BeginDisabled(g.archivedAt && !fs::exists(ExpandEnv(U2W(g.exe)), ec));
        if (ImGui::Button("Game folder")) SelectInExplorer(ExpandEnv(U2W(g.exe)));
        ImGui::EndDisabled();
    }
    if (g.hasSaves) {
        ImGui::SameLine(0, Sc(6));
        bool hasSave = !g.saveDir.empty();
        if (ImGui::Button(hasSave ? "Save folder" : "Set save folder...")) {
            fs::path sp;
            if (!hasSave) AskSaveFolder(g);
            else if (ResolveSaveDir(g, sp)) OpenInExplorer(sp.wstring());
        }
        ImGui::SameLine(0, Sc(6));
        ImGui::BeginDisabled(!hasSave && g.saveReg.empty());
        if (ImGui::Button(g_backupsRunning > 0 ? "Zipping..." : "Back up saves")) BackupSaves(g);
        ImGui::EndDisabled();
    }
    if (g.hasRecordings && !g.recordingsDir.empty()) { ImGui::SameLine(0, Sc(6)); if (ImGui::Button("Recordings")) OpenRecordings(g); }
    ImGui::SameLine(0, Sc(6));
    if (g.archivedAt) { if (ImGui::Button("Move to library")) SetArchived(g, false); }
    else { if (ImGui::Button("Archive")) RequestArchive(g); HelpTip("Beaten it, or deleted it? Archive keeps all its history"); }
    ImGui::SameLine(0, Sc(6));
    if (ImGui::Button("Edit")) { g_draft = g; g_editorIsNew = false; g_openEditor = true; }
    ImGui::PopStyleVar(2); ImGui::PopStyleColor(4);
}

static void LookStatBlock(const char* label, const std::string& value, float w, float barFrac = -1, ImVec4 barCol = ImVec4()) {
    ImGui::BeginGroup();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddText(F_Small, F_Small->FontSize, p, U32(V4(S.dim)), label);
    dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x, p.y + F_Small->FontSize + Sc(3)), U32(V4(S.text)), value.c_str());
    float h = F_Small->FontSize + F_Bold->FontSize + Sc(5);
    if (barFrac >= 0) {
        float vw = F_Bold->CalcTextSizeA(F_Bold->FontSize, FLT_MAX, 0, value.c_str()).x;
        float bx = p.x + vw + Sc(10), by = p.y + F_Small->FontSize + Sc(3) + F_Bold->FontSize * 0.5f, bw = std::max(Sc(30), w - vw - Sc(20));
        dl->AddRectFilled(ImVec2(bx, by - Sc(3)), ImVec2(bx + bw, by + Sc(3)), U32(V4(S.text, 0.12f)), Sc(3));
        dl->AddRectFilled(ImVec2(bx, by - Sc(3)), ImVec2(bx + bw * barFrac, by + Sc(3)), U32(barCol), Sc(3));
    }
    ImGui::Dummy(ImVec2(w, h));
    ImGui::EndGroup();
}

// =========================================================================== STEAM
static ImU32 kSteamTop = IM_COL32(23, 26, 33, 255);
static void LookTopBar(float H) {
    int L = S.look;
    ImVec4 bgc = L == LOOK_STEAM ? ImVec4(23 / 255.f, 26 / 255.f, 33 / 255.f, 1) : V4(S.panel);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bgc);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##topbar", ImVec2(0, H), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    dl->AddLine(ImVec2(wp.x, wp.y + ws.y - 1), ImVec2(wp.x + ws.x, wp.y + ws.y - 1), U32(Mix(bgc, V4(S.text), 0.10f)));
    float x = wp.x + Sc(22), cy = wp.y + ws.y * 0.5f;
    // brand
    {
        const char* brand = L == LOOK_LEDGER ? "ANTI OCD / LEDGER" : "ANTI OCD";
        ImFont* bf = F_Bold;
        ImVec2 ts = bf->CalcTextSizeA(bf->FontSize, FLT_MAX, 0, brand);
        if (L == LOOK_STEAM) { dl->AddCircleFilled(ImVec2(x + Sc(10), cy), Sc(10), U32(V4(S.accent))); dl->AddCircleFilled(ImVec2(x + Sc(10), cy), Sc(4.5f), kSteamTop); x += Sc(28); }
        dl->AddText(bf, bf->FontSize, ImVec2(x, cy - ts.y * 0.5f), U32(V4(S.text)), brand);
        x += ts.x + Sc(36);
    }
    // nav
    struct Nav { const char* label; bool active; int act; };
    bool steam = L == LOOK_STEAM;
    Nav items[] = {
        {steam ? "LIBRARY" : "LIBRARY", g_view == 0, 0},
        {steam ? "ARCHIVED" : "ARCHIVED", g_view == 2, 1},
        {steam ? "YOUR WEEK" : "WEEK", false, 2},
        {steam ? "SETTINGS" : "SETTINGS", false, 3},
    };
    ImFont* nf = steam ? F_Title : F_Small;
    float navSize = steam ? nf->FontSize * 0.62f : nf->FontSize;
    for (auto& n : items) {
        if (n.act == 1 && S.oneList) continue;              // one list: archived is a mark, not a place
        ImVec2 ts = nf->CalcTextSizeA(navSize, FLT_MAX, 0, n.label);
        ImGui::SetCursorScreenPos(ImVec2(x - Sc(8), wp.y));
        ImGui::PushID(n.label);
        bool c = ImGui::InvisibleButton("##nav", ImVec2(ts.x + Sc(16), ws.y));
        bool h = ImGui::IsItemHovered();
        ImGui::PopID();
        ImU32 col = U32(n.active ? (steam ? V4(S.accent) : V4(S.text)) : h ? V4(S.text) : V4(S.dim));
        dl->AddText(nf, navSize, ImVec2(x, cy - ts.y * 0.5f), col, n.label);
        if (n.active && !steam) dl->AddRectFilled(ImVec2(x, wp.y + ws.y - Sc(3)), ImVec2(x + ts.x, wp.y + ws.y - Sc(1)), U32(V4(S.accent)));
        if (c) {
            if (n.act == 0) { ShowView(0); g_showHome = true; }
            else if (n.act == 1) { ShowView(2); g_showHome = true; }
            else if (n.act == 2) g_openWeekly = true;
            else g_openSettings = true;
        }
        x += ts.x + Sc(26);
    }
    // right: search (the ledger has no sidebar) + add
    float right = wp.x + ws.x - Sc(18);
    {
        const char* lbl = "+  ADD A GAME";
        ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, lbl);
        float bw = ts.x + Sc(24), bh = Sc(30);
        ImGui::SetCursorScreenPos(ImVec2(right - bw, cy - bh * 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, L == LOOK_STEAM ? Sc(2) : S.rounding);
        ImGui::PushStyleColor(ImGuiCol_Button, steam ? ImVec4(61 / 255.f, 68 / 255.f, 80 / 255.f, 1) : V4(S.panel2));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(V4(S.panel2), V4(S.accent), 0.35f));
        ImGui::PushFont(F_Small);
        if (ImGui::Button(lbl, ImVec2(bw, bh))) ImGui::OpenPopup("##addmenu_top");
        ImGui::PopFont();
        ImGui::PopStyleColor(2); ImGui::PopStyleVar();
        AddGameMenu("##addmenu_top");
        right -= bw + Sc(12);
    }
    if (L != LOOK_STEAM) {
        float sw = Sc(240);
        ImGui::SetCursorScreenPos(ImVec2(right - sw, cy - ImGui::GetFrameHeight() * 0.5f));
        ImGui::SetNextItemWidth(sw);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
        ImGui::InputTextWithHint("##topsearch", g_view == 2 ? "Search archived..." : "Search your games...", &g_search);
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

static std::string RecentGroup(int64_t t) {
    int64_t now = NowUnix(), today = LocalMidnight(now);
    if (t >= today) return "Today";
    if (t >= today - 86400) return "Yesterday";
    if (t >= today - 6 * 86400) return "This week";
    if (t >= today - 30 * 86400) return "This month";
    return FmtDate(t, "%B %Y");
}

// a Steam library capsule (portrait art, no caption)
static bool SteamCapsule(Game& g, float w, float h) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(g.id.c_str());
    bool clicked = ImGui::InvisibleButton("##cap", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    if (hov && ImGui::IsMouseDoubleClicked(0)) RequestLaunch(g);
    if (ImGui::BeginPopupContextItem("##capctx")) { GameContextMenu(g); ImGui::EndPopup(); }
    float a = Anim(ImGui::GetItemID(), hov);
    float grow = Sc(5) * a;
    ImVec2 c0(p.x - grow, p.y - grow), c1(p.x + w + grow, p.y + h + grow);
    EnsureArt(g);
    if (a > 0.01f) dl->AddRectFilled(ImVec2(c0.x + Sc(2), c0.y + Sc(10)), ImVec2(c1.x + Sc(2), c1.y + Sc(12)), IM_COL32(0, 0, 0, (int)(110 * a)), Sc(3));
    if (S.showCovers && g.coverTex) FitImage(dl, g.coverTex, g.coverW, g.coverH, c0, c1, Sc(2));
    else {
        dl->AddRectFilledMultiColor(c0, c1, RGBA8(48, 62, 80), RGBA8(48, 62, 80), RGBA8(24, 32, 44), RGBA8(24, 32, 44));
        ImGui::PushClipRect(c0, c1, true);
        float pad = Sc(10);
        dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(c0.x + pad, c0.y + pad), U32(V4(S.text)), g.name.c_str(), nullptr, (c1.x - c0.x) - pad * 2);
        ImGui::PopClipRect();
    }
    if (a > 0.01f) dl->AddRect(c0, c1, U32(ImVec4(0.75f, 0.88f, 1.0f, 0.55f * a)), Sc(2), 0, Sc(1.5f));
    if (g.running) {
        const char* t = "PLAYING"; ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, t);
        dl->AddRectFilled(ImVec2(c0.x, c1.y - ts.y - Sc(8)), ImVec2(c1.x, c1.y), RGBA8(88, 138, 27, 235), Sc(2), ImDrawFlags_RoundCornersBottom);
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(c0.x + (c1.x - c0.x - ts.x) * 0.5f, c1.y - ts.y - Sc(4)), IM_COL32_WHITE, t);
    }
    if (hov) ImGui::SetTooltip("%s\n%s", g.name.c_str(), GameSubline(g).c_str());
    ImGui::PopID();
    return clicked;
}

static void SteamHome() {
    auto list = SortedFiltered();
    ImGui::BeginChild("##steamhome", ImVec2(0, 0), ImGuiChildFlags_None);
    float avail = ImGui::GetContentRegionAvail().x;
    auto shelfLabel = [&](const char* t, const char* extra = nullptr) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::PushFont(F_Small);
        ImGui::TextColored(V4(S.dim), "%s", t);
        if (extra) { ImGui::SameLine(0, Sc(6)); ImGui::TextColored(V4(S.dim, 0.7f), "%s", extra); }
        ImGui::PopFont();
        float y = p.y + F_Small->FontSize * 0.5f + Sc(1);
        float tx = p.x + ImGui::GetItemRectMax().x - p.x + Sc(12);
        dl->AddLine(ImVec2(tx, y), ImVec2(p.x + avail, y), U32(V4(S.text, 0.10f)));
        ImGui::Dummy(ImVec2(0, Sc(6)));
    };
    // recent games
    std::vector<Game*> recent;
    if (g_view == 0 && g_search.empty() && g_shelfFilter.empty() && g_genreFilter.empty()) {
        for (auto& g : G) if (!g.archivedAt && (g.lastPlayed || g.running)) recent.push_back(&g);
        std::sort(recent.begin(), recent.end(), [](Game* a, Game* b) { if (a->running != b->running) return a->running; return a->lastPlayed > b->lastPlayed; });
    }
    if (!recent.empty()) {
        ImGui::Dummy(ImVec2(0, Sc(6)));
        shelfLabel("RECENT GAMES");
        float h = Sc(250), w = h / 1.5f, gap = Sc(16);
        int fit = std::max(1, (int)((avail + gap) / (w + gap)));
        if ((int)recent.size() > fit) recent.resize(fit);
        std::string lastGroup;
        ImVec2 start = ImGui::GetCursorScreenPos();
        for (int i = 0; i < (int)recent.size(); i++) {
            Game& g = *recent[i];
            std::string grp = g.running ? "Playing now" : RecentGroup(g.lastPlayed);
            ImVec2 p(start.x + i * (w + gap), start.y);
            if (grp != lastGroup) { ImGui::GetWindowDrawList()->AddText(F_Small, F_Small->FontSize, p, U32(V4(S.text, 0.85f)), grp.c_str()); lastGroup = grp; }
            ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + F_Small->FontSize + Sc(8)));
            if (SteamCapsule(g, w, h)) { g_selectedId = g.id; g_showHome = false; }
        }
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + F_Small->FontSize + Sc(8) + h + Sc(22)));
    }
    // all games
    {
        std::string extra = Fmt("(%d)", (int)list.size());
        shelfLabel(g_view == 2 ? "ARCHIVED" : (g_shelfFilter.empty() ? "ALL GAMES" : g_shelfFilter.c_str()), extra.c_str());
        ImGui::PushFont(F_Small);
        static const char* sorts[] = {"Alphabetical", "Last played", "Hours played", "Recently added", "Your rating", "Achievements %"};
        ImGui::TextColored(V4(S.dim), "SORT BY"); ImGui::SameLine();
        ImGui::SetNextItemWidth(Sc(170));
        if (ImGui::Combo("##steamsort", &S.sortMode, sorts, IM_ARRAYSIZE(sorts))) SaveSettings();
        ImGui::SameLine(0, Sc(18));
        ImGui::SetNextItemWidth(Sc(160));
        if (ImGui::SliderFloat("##capsz", &S.gridCardW, 110.0f, 260.0f, "Size")) {}
        if (ImGui::IsItemDeactivatedAfterEdit()) SaveSettings();
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, Sc(8)));
        float w = Sc(S.gridCardW) * 0.82f, h = w * 1.5f, gap = Sc(14);
        int cols = std::max(1, (int)((avail + gap) / (w + gap)));
        w = (avail - gap * (cols - 1)) / cols; h = w * 1.5f;
        for (int i = 0; i < (int)list.size(); i++) {
            if (i % cols) ImGui::SameLine(0, gap);
            if (SteamCapsule(*list[i], w, h)) { g_selectedId = list[i]->id; g_showHome = false; }
            if (i % cols == cols - 1) ImGui::Dummy(ImVec2(0, Sc(4)));
        }
        if (list.empty()) ImGui::TextDisabled("No games here.");
    }
    ImGui::Dummy(ImVec2(0, Sc(30)));
    ImGui::EndChild();
}

static void SteamPageHeader(Game& g) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    float heroH = std::clamp(ws.y * 0.40f, Sc(230), Sc(380));
    ImVec2 h1(wp.x + ws.x, wp.y + heroH);
    EnsureArt(g);
    if (S.showCovers && g.bannerTex) FitImage(dl, g.bannerTex, g.bannerW, g.bannerH, wp, h1, 0, IM_COL32_WHITE, 0.30f);
    else if (S.showCovers && g.coverTex) { FitImage(dl, g.coverTex, g.coverW, g.coverH, wp, h1, 0, IM_COL32(255, 255, 255, 90), 0.3f); }
    else { ImVec4 t = CoverTone(g); dl->AddRectFilledMultiColor(wp, h1, U32(Mix(t, V4(S.bg), 0.55f)), U32(Mix(t, V4(S.bg), 0.75f)), U32(V4(S.bg)), U32(V4(S.bg))); }
    dl->AddRectFilledMultiColor(ImVec2(wp.x, wp.y + heroH * 0.45f), h1, U32(V4(S.bg, 0)), U32(V4(S.bg, 0)), U32(V4(S.bg, 0.92f)), U32(V4(S.bg, 0.92f)));
    // the title where Steam puts the game's logo
    {
        ImFont* tf = F_Display;
        float room = ws.x - Sc(80);
        if (tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, g.name.c_str()).x > room) tf = F_Huge;
        ImVec2 ts = tf->CalcTextSizeA(tf->FontSize, FLT_MAX, room, g.name.c_str());
        ShadowText(dl, tf, ImVec2(wp.x + Sc(36), wp.y + heroH - ts.y - Sc(26)), IM_COL32_WHITE, g.name.c_str(), room);
    }
    // the play bar
    float barH = Sc(84);
    ImVec2 b0(wp.x, wp.y + heroH), b1(wp.x + ws.x, wp.y + heroH + barH);
    dl->AddRectFilledMultiColor(b0, b1, RGBA8(14, 20, 27, 235), RGBA8(14, 20, 27, 200), RGBA8(14, 20, 27, 200), RGBA8(14, 20, 27, 235));
    ImGui::SetCursorScreenPos(ImVec2(wp.x + Sc(36), b0.y + (barH - Sc(50)) * 0.5f));
    LookPlayButton(g, ImVec2(Sc(178), Sc(50)), LOOK_STEAM);
    ImGui::SameLine(0, Sc(30));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Sc(6));
    std::string lp = g.running ? "Now" : (g.lastPlayed ? FmtDate(g.lastPlayed, "%b %d") : "Never");
    LookStatBlock("LAST PLAYED", lp, Sc(120));
    ImGui::SameLine(0, Sc(16));
    LookStatBlock("PLAY TIME", g.totalSeconds >= 3600 ? Fmt("%.1f hours", g.totalSeconds / 3600.0) : FmtDuration(g.totalSeconds), Sc(120));
    if (g.achTotal) {
        ImGui::SameLine(0, Sc(16));
        float fr = (float)g.achUnlocked / g.achTotal;
        LookStatBlock("ACHIEVEMENTS", Fmt("%d/%d", g.achUnlocked, g.achTotal), Sc(190), fr, fr >= 1 ? GreenCol() : V4(S.accent));
        if (ImGui::IsItemClicked()) g_selectTab = 5;
        HelpTip("Open the achievements");
    }
    // right: favourite, folder, settings
    float d = Sc(38);
    ImGui::SetCursorScreenPos(ImVec2(b1.x - Sc(36) - d * 3 - Sc(16), b0.y + (barH - d) * 0.5f));
    ImVec4 ib(61 / 255.f, 68 / 255.f, 80 / 255.f, 1);
    if (RoundIconButton("##sfav", GLY_STAR, d, ib, V4(S.text), g.favorite ? "Remove from favorites" : "Add to favorites", g.favorite)) { g.favorite = !g.favorite; SaveLibrary(); }
    ImGui::SameLine(0, Sc(8));
    if (RoundIconButton("##sdir", GLY_FOLDER, d, ib, V4(S.text), "Open the game's folder")) SelectInExplorer(ExpandEnv(U2W(g.exe)));
    ImGui::SameLine(0, Sc(8));
    if (RoundIconButton("##sedit", GLY_GEAR, d, ib, V4(S.text), "Edit")) { g_draft = g; g_editorIsNew = false; g_openEditor = true; }
    ImGui::SetCursorScreenPos(ImVec2(wp.x + Sc(36), b1.y + Sc(14)));
    ImGui::BeginGroup();
    PageSecondaryButtons(g, ImVec4(42 / 255.f, 71 / 255.f, 94 / 255.f, 0.55f), ImVec4(42 / 255.f, 71 / 255.f, 94 / 255.f, 1), Sc(2), Sc(30));
    ImGui::Dummy(ImVec2(0, Sc(4)));
    DrawRatingBar(g);
    if (!g.genres.empty() || !g.shelves.empty()) {
        ImGui::PushFont(F_Small);
        std::string line;
        for (auto& x : g.genres) { if (!line.empty()) line += "   "; line += x; }
        for (auto& x : g.shelves) { if (!line.empty()) line += "   "; line += "# " + x; }
        ImGui::TextColored(V4(S.dim), "%s", line.c_str());
        ImGui::PopFont();
    }
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(0, Sc(6)));
    ImGui::SetCursorPosX(ImGui::GetStyle().WindowPadding.x);
}

// =========================================================================== EPIC
static bool RailItem(const char* label, int glyph, bool active, float w) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float h = Sc(42);
    ImGui::PushID(label);
    bool c = ImGui::InvisibleButton("##rail", ImVec2(w, h));
    bool hov = ImGui::IsItemHovered();
    ImGui::PopID();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (active) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(Mix(V4(S.panel), ImVec4(1, 1, 1, 1), 0.09f)), Sc(8));
    else if (hov) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(Mix(V4(S.panel), ImVec4(1, 1, 1, 1), 0.05f)), Sc(8));
    ImU32 col = U32(active || hov ? V4(S.text) : V4(S.dim));
    Glyph(dl, glyph, ImVec2(p.x + Sc(20), p.y + h * 0.5f), Sc(16), col);
    dl->AddText(F_Body, F_Body->FontSize, ImVec2(p.x + Sc(42), p.y + (h - F_Body->FontSize) * 0.5f), col, label);
    return c;
}
static void EpicRail(float W) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(S.panel));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(14), Sc(18)));
    ImGui::BeginChild("##rail", ImVec2(W, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float w = ImGui::GetContentRegionAvail().x;
    {   // brand
        ImVec2 p = ImGui::GetCursorScreenPos();
        float b = Sc(34);
        dl->AddRectFilled(p, ImVec2(p.x + b, p.y + b), IM_COL32_WHITE, Sc(7));
        ImVec2 ts = F_Bold->CalcTextSizeA(F_Bold->FontSize, FLT_MAX, 0, "A");
        dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + (b - ts.x) * 0.5f, p.y + (b - ts.y) * 0.5f), RGBA8(16, 16, 20), "A");
        dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + b + Sc(12), p.y + (b - F_Bold->FontSize) * 0.5f), U32(V4(S.text)), "ANTI OCD");
        ImGui::Dummy(ImVec2(w, b));
    }
    ImGui::Dummy(ImVec2(0, Sc(18)));
    if (RailItem("Library", GLY_GRID, g_view == 0 && g_shelfFilter.empty(), w)) { ShowView(0); g_shelfFilter.clear(); g_showHome = true; }
    if (!S.oneList && RailItem("Archived", GLY_BOX, g_view == 2, w)) { ShowView(2); g_showHome = true; }
    if (!S.shelves.empty() || S.statusCats) {
        ImGui::Dummy(ImVec2(0, Sc(14)));
        ImGui::PushFont(F_Small); ImGui::TextColored(V4(S.dim), "   COLLECTIONS"); ImGui::PopFont();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        std::vector<std::string> names;
        if (S.statusCats) for (int k = 0; k < 3; k++) if (StatusShown(k)) names.push_back(kStatusCats[k]);
        for (auto& sh : S.shelves) if (StatusIndex(sh) < 0) names.push_back(sh);
        for (auto& sh : names) if (RailItem(sh.c_str(), GLY_TAG, g_shelfFilter == sh, w)) { g_shelfFilter = g_shelfFilter == sh ? std::string() : sh; g_showHome = true; }
    }
    float bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y - Sc(18);
    float need = Sc(42) * 2 + Sc(46) + Sc(14);
    if (ImGui::GetCursorScreenPos().y < bottom - need) ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, bottom - need));
    if (RailItem("Your week", GLY_WEEK, false, w)) g_openWeekly = true;
    if (RailItem("Settings", GLY_GEAR, false, w)) g_openSettings = true;
    ImGui::Dummy(ImVec2(0, Sc(10)));
    ImGui::PushStyleColor(ImGuiCol_Button, V4(S.accent)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(V4(S.accent), ImVec4(1, 1, 1, 1), 0.15f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4(S.accent)); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(16 / 255.f, 16 / 255.f, 20 / 255.f, 1));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Sc(8));
    ImGui::PushFont(F_Bold);
    if (ImGui::Button("+  Add a game", ImVec2(w, Sc(42)))) ImGui::OpenPopup("##addmenu_rail");
    ImGui::PopFont(); ImGui::PopStyleVar(); ImGui::PopStyleColor(4);
    AddGameMenu("##addmenu_rail");
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

static bool EpicCard(Game& g, float w) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float h = w * 4.0f / 3.0f, textH = F_Bold->FontSize + F_Small->FontSize + Sc(22);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(g.id.c_str());
    bool clicked = ImGui::InvisibleButton("##ecard", ImVec2(w, h + textH));
    bool hov = ImGui::IsItemHovered();
    if (hov && ImGui::IsMouseDoubleClicked(0)) RequestLaunch(g);
    if (ImGui::BeginPopupContextItem("##ectx")) { GameContextMenu(g); ImGui::EndPopup(); }
    float a = Anim(ImGui::GetItemID(), hov);
    ImVec2 c0(p.x, p.y), c1(p.x + w, p.y + h);
    EnsureArt(g);
    if (S.showCovers && g.coverTex) FitImage(dl, g.coverTex, g.coverW, g.coverH, c0, c1, Sc(8));
    else {
        ImVec4 t = CoverTone(g);
        dl->AddRectFilledMultiColor(c0, c1, U32(Mix(t, V4(S.bg), 0.45f)), U32(Mix(t, V4(S.bg), 0.6f)), U32(Mix(t, V4(S.bg), 0.85f)), U32(Mix(t, V4(S.bg), 0.75f)));
        ImGui::PushClipRect(c0, c1, true);
        dl->AddText(F_Title, F_Title->FontSize, ImVec2(c0.x + Sc(14), c1.y - Sc(14) - F_Title->FontSize * 2.2f), IM_COL32_WHITE, g.name.c_str(), nullptr, w - Sc(28));
        ImGui::PopClipRect();
    }
    if (a > 0.01f) dl->AddRectFilled(c0, c1, IM_COL32(255, 255, 255, (int)(28 * a)), Sc(8));
    bool played = false;
    if (a > 0.3f && !g.running) {      // launch circle bottom-left, menu dots bottom-right
        float d = Sc(40);
        ImVec2 pc(c0.x + Sc(12) + d * 0.5f, c1.y - Sc(12) - d * 0.5f);
        bool overPlay = ImGui::IsMouseHoveringRect(ImVec2(pc.x - d / 2, pc.y - d / 2), ImVec2(pc.x + d / 2, pc.y + d / 2));
        bool gone = ExeGone(g);
        dl->AddCircleFilled(pc, d * 0.5f, U32(gone ? DeletedRed() : (overPlay ? Mix(V4(S.accent), ImVec4(1, 1, 1, 1), 0.15f) : V4(S.accent))));
        if (gone) Glyph(dl, GLY_FOLDER, pc, d * 0.42f, IM_COL32_WHITE); else Glyph(dl, GLY_PLAY, ImVec2(pc.x + Sc(1.5f), pc.y), d * 0.42f, RGBA8(16, 16, 20));
        if (clicked && overPlay) { played = true; if (gone) { g_draft = g; g_editorIsNew = false; g_openEditor = true; } else RequestLaunch(g); }
        ImVec2 mc(c1.x - Sc(12) - Sc(16), c1.y - Sc(12) - Sc(16));
        dl->AddCircleFilled(mc, Sc(16), RGBA8(16, 16, 20, 200));
        Glyph(dl, GLY_DOTS, mc, Sc(18), IM_COL32_WHITE);
        if (clicked && ImGui::IsMouseHoveringRect(ImVec2(mc.x - Sc(16), mc.y - Sc(16)), ImVec2(mc.x + Sc(16), mc.y + Sc(16)))) { played = true; ImGui::OpenPopup("##ectx"); }
    }
    if (g.running) {
        const char* t = "Playing";
        ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, t);
        ImVec2 b0(c0.x + Sc(10), c0.y + Sc(10));
        dl->AddRectFilled(b0, ImVec2(b0.x + ts.x + Sc(16), b0.y + ts.y + Sc(8)), U32(GreenCol()), Sc(12));
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(b0.x + Sc(8), b0.y + Sc(4)), RGBA8(16, 16, 20), t);
    }
    if (g.favorite) Glyph(dl, GLY_STAR, ImVec2(c1.x - Sc(18), c0.y + Sc(18)), Sc(16), RGBA8(250, 200, 50));
    {
        float tx = c0.x + Sc(8), ty = c1.y - Sc(8) - F_Small->FontSize - Sc(6);
        if (g.beatenAt) tx += DrawBeatenTag(dl, ImVec2(tx, ty), false, true) + Sc(5);
        if (g.archivedAt && S.oneList) DrawArchivedTag(dl, ImVec2(tx, ty), false, true);
    }
    ImGui::PushClipRect(ImVec2(p.x, c1.y), ImVec2(p.x + w, c1.y + textH), true);
    dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x, c1.y + Sc(10)), U32(V4(S.text)), g.name.c_str());
    float sy = c1.y + Sc(14) + F_Bold->FontSize;
    if (g.achTotal) {
        std::string t = Fmt("%d/%d", g.achUnlocked, g.achTotal);
        float fr = (float)g.achUnlocked / g.achTotal, tw = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, t.c_str()).x;
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x, sy), U32(V4(S.dim)), t.c_str());
        float bx = p.x + tw + Sc(8), by = sy + F_Small->FontSize * 0.5f, bw = w - tw - Sc(8);
        dl->AddRectFilled(ImVec2(bx, by - Sc(2)), ImVec2(bx + bw, by + Sc(2)), U32(V4(S.text, 0.15f)), Sc(2));
        dl->AddRectFilled(ImVec2(bx, by - Sc(2)), ImVec2(bx + bw * fr, by + Sc(2)), U32(fr >= 1 ? GreenCol() : V4(S.accent)), Sc(2));
    } else dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x, sy), U32(g.running ? GreenCol() : V4(S.dim)), GameSubline(g).c_str());
    ImGui::PopClipRect();
    ImGui::PopID();
    return clicked && !played;
}

static void EpicHome() {
    auto list = SortedFiltered();
    std::string title = g_view == 2 ? "Archived" : (g_shelfFilter.empty() ? "Library" : g_shelfFilter);
    ImGui::PushFont(F_Huge); ImGui::TextUnformatted(title.c_str()); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(6)));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Sc(8));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, V4(S.panel2));
    ImGui::PushFont(F_Small);
    static const char* sorts[] = {"Alphabetical A-Z", "Recently played", "Most played", "Recently added", "Your rating", "Achievements"};
    ImGui::AlignTextToFramePadding(); ImGui::TextColored(V4(S.dim), "Sort by"); ImGui::SameLine();
    ImGui::SetNextItemWidth(Sc(180));
    if (ImGui::Combo("##esort", &S.sortMode, sorts, IM_ARRAYSIZE(sorts))) SaveSettings();
    ImGui::SameLine(0, Sc(18));
    {
        std::map<std::string, int> cnt; for (auto& g : G) if (InView(g)) for (auto& ge : g.genres) cnt[ge]++;
        ImGui::SetNextItemWidth(Sc(170));
        if (ImGui::BeginCombo("##egenre", g_genreFilter.empty() ? "All genres" : g_genreFilter.c_str())) {
            if (ImGui::Selectable("All genres", g_genreFilter.empty())) g_genreFilter.clear();
            for (auto& [k, v] : cnt) if (ImGui::Selectable(Fmt("%s  (%d)", k.c_str(), v).c_str(), g_genreFilter == k)) g_genreFilter = k;
            ImGui::EndCombo();
        }
    }
    ImGui::SameLine(0, Sc(18));
    ImGui::TextColored(V4(S.dim), "%d game%s", (int)list.size(), list.size() == 1 ? "" : "s");
    float sw = Sc(260);
    ImGui::SameLine();
    ImGui::SetCursorPosX(ContentRightLocal() - sw);
    ImGui::SetNextItemWidth(sw);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Sc(18));
    ImGui::InputTextWithHint("##esearch", "Search", &g_search);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    ImGui::PopStyleColor(); ImGui::PopStyleVar();
    ImGui::Dummy(ImVec2(0, Sc(14)));
    ImGui::BeginChild("##egrid", ImVec2(0, 0), ImGuiChildFlags_None);
    float avail = ImGui::GetContentRegionAvail().x, gap = Sc(22), want = Sc(S.gridCardW) * 1.05f;
    int cols = std::max(1, (int)((avail + gap) / (want + gap)));
    float w = (avail - gap * (cols - 1)) / cols;
    for (int i = 0; i < (int)list.size(); i++) {
        if (i % cols) ImGui::SameLine(0, gap);
        if (EpicCard(*list[i], w)) { g_selectedId = list[i]->id; g_showHome = false; }
        if (i % cols == cols - 1) ImGui::Dummy(ImVec2(0, Sc(10)));
    }
    if (list.empty()) ImGui::TextDisabled("Nothing here yet.");
    ImGui::Dummy(ImVec2(0, Sc(30)));
    ImGui::EndChild();
}

static void EpicPageHeader(Game& g) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (ImGui::GetCursorPosY() < Sc(40)) {}
    float avail = ImGui::GetContentRegionAvail().x;
    ImGui::PushFont(F_Small);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0)); ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    if (ImGui::Button(g_view == 2 ? "<  Archived" : "<  Library")) g_showHome = true;
    ImGui::PopStyleColor(2); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImVec2 p = ImGui::GetCursorScreenPos();
    float heroH = std::clamp(ImGui::GetWindowSize().y * 0.42f, Sc(220), Sc(400));
    ImVec2 q(p.x + avail, p.y + heroH);
    EnsureArt(g);
    if (S.showCovers && g.bannerTex) FitImage(dl, g.bannerTex, g.bannerW, g.bannerH, p, q, Sc(12), IM_COL32_WHITE, 0.3f);
    else { ImVec4 t = CoverTone(g); dl->AddRectFilledMultiColor(p, q, U32(Mix(t, V4(S.bg), 0.35f)), U32(Mix(t, V4(S.bg), 0.65f)), U32(Mix(t, V4(S.bg), 0.9f)), U32(Mix(t, V4(S.bg), 0.7f))); }
    dl->AddRectFilledMultiColor(ImVec2(p.x, p.y + heroH * 0.40f), q, IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 200), IM_COL32(0, 0, 0, 200));
    dl->AddRect(p, q, IM_COL32(255, 255, 255, 18), Sc(12));
    {
        ImFont* tf = F_Display; float room = avail - Sc(60);
        if (tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, g.name.c_str()).x > room) tf = F_Huge;
        ImVec2 ts = tf->CalcTextSizeA(tf->FontSize, FLT_MAX, room, g.name.c_str());
        float ty = q.y - Sc(28) - ts.y;
        std::string meta;
        for (auto& x : g.genres) { if (!meta.empty()) meta += "  \xC2\xB7  "; meta += x; }
        if (!meta.empty()) { dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(28), q.y - Sc(22) - F_Small->FontSize), IM_COL32(255, 255, 255, 190), meta.c_str()); ty -= F_Small->FontSize + Sc(6); }
        ShadowText(dl, tf, ImVec2(p.x + Sc(28), ty), IM_COL32_WHITE, g.name.c_str(), room);
    }
    ImGui::Dummy(ImVec2(avail, heroH));
    ImGui::Dummy(ImVec2(0, Sc(14)));
    LookPlayButton(g, ImVec2(Sc(220), Sc(50)), LOOK_EPIC);
    ImGui::SameLine(0, Sc(12));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Sc(5));
    PageSecondaryButtons(g, V4(S.panel2), Mix(V4(S.panel2), ImVec4(1, 1, 1, 1), 0.10f), Sc(8), Sc(40));
    ImGui::SameLine(0, Sc(10));
    if (RoundIconButton("##efav", GLY_STAR, Sc(40), V4(S.panel2), V4(S.dim), g.favorite ? "Remove from favorites" : "Add to favorites", g.favorite)) { g.favorite = !g.favorite; SaveLibrary(); }
    ImGui::Dummy(ImVec2(0, Sc(10)));
    // stat tiles
    struct T { const char* l; std::string v; float frac; };
    std::vector<T> tiles = {
        {"PLAYTIME", FmtDuration(g.totalSeconds), -1},
        {"LAST PLAYED", g.running ? "Now" : (g.lastPlayed ? FmtAgo(g.lastPlayed) : "Never"), -1},
        {"SESSIONS", Fmt("%d", (int)g.sessions.size() + (g.running ? 1 : 0)), -1},
    };
    if (g.achTotal) tiles.push_back({"ACHIEVEMENTS", Fmt("%d / %d", g.achUnlocked, g.achTotal), (float)g.achUnlocked / g.achTotal});
    float gap = Sc(10), tw = std::min(Sc(220), (avail - gap * (tiles.size() - 1)) / tiles.size()), th = Sc(70);
    for (size_t i = 0; i < tiles.size(); i++) {
        if (i) ImGui::SameLine(0, gap);
        ImVec2 t0 = ImGui::GetCursorScreenPos();
        ImGui::PushID((int)i + 5100);
        if (ImGui::InvisibleButton("##tile", ImVec2(tw, th)) && tiles[i].frac >= 0) g_selectTab = 5;
        ImGui::PopID();
        dl->AddRectFilled(t0, ImVec2(t0.x + tw, t0.y + th), U32(V4(S.panel)), Sc(8));
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(t0.x + Sc(14), t0.y + Sc(12)), U32(V4(S.dim)), tiles[i].l);
        dl->AddText(F_Title, F_Title->FontSize * 0.8f, ImVec2(t0.x + Sc(14), t0.y + Sc(16) + F_Small->FontSize), U32(V4(S.text)), tiles[i].v.c_str());
        if (tiles[i].frac >= 0) {
            float y = t0.y + th - Sc(10);
            dl->AddRectFilled(ImVec2(t0.x + Sc(14), y), ImVec2(t0.x + tw - Sc(14), y + Sc(3)), U32(V4(S.text, 0.12f)), Sc(2));
            dl->AddRectFilled(ImVec2(t0.x + Sc(14), y), ImVec2(t0.x + Sc(14) + (tw - Sc(28)) * tiles[i].frac, y + Sc(3)), U32(tiles[i].frac >= 1 ? GreenCol() : V4(S.accent)), Sc(2));
        }
    }
    ImGui::Dummy(ImVec2(0, Sc(8)));
    DrawRatingBar(g);
    ImGui::Dummy(ImVec2(0, Sc(4)));
}

// =========================================================================== CONSOLE
static int g_conSel = 0; static float g_conScroll = 0; static std::string g_conPrevId; static float g_conFade = 1;
static std::vector<Game*> ConsoleList() {
    std::vector<Game*> v;
    for (auto& g : G) if (InView(g) && MatchQuery(g, g_search)) v.push_back(&g);
    std::stable_sort(v.begin(), v.end(), [](Game* a, Game* b) {
        if (a->running != b->running) return a->running;
        int64_t x = a->lastPlayed ? a->lastPlayed : a->added, y = b->lastPlayed ? b->lastPlayed : b->added;
        return x > y;
    });
    return v;
}
static void ConsoleScreen() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::BeginChild("##console", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
    auto list = ConsoleList();
    if (list.empty()) {
        dl->AddText(F_Huge, F_Huge->FontSize, ImVec2(wp.x + Sc(80), wp.y + ws.y * 0.4f), U32(V4(S.text)), g_view == 2 ? "Nothing archived" : "Add your first game");
        ImGui::SetCursorScreenPos(ImVec2(wp.x + Sc(80), wp.y + ws.y * 0.4f + F_Huge->FontSize + Sc(20)));
        if (ImGui::Button("+  Add a game")) ImGui::OpenPopup("##addmenu_con");
        AddGameMenu("##addmenu_con");
        ImGui::EndChild(); return;
    }
    // keep the selection on the game you picked elsewhere
    for (int i = 0; i < (int)list.size(); i++) if (list[i]->id == g_selectedId) { g_conSel = i; break; }
    g_conSel = std::clamp(g_conSel, 0, (int)list.size() - 1);
    bool typing = ImGui::IsAnyItemActive() || ImGui::GetTopMostPopupModal();
    if (!typing && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight)) g_conSel = std::min(g_conSel + 1, (int)list.size() - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft)) g_conSel = std::max(g_conSel - 1, 0);
        if (ImGui::IsKeyPressed(ImGuiKey_Home)) g_conSel = 0;
        if (ImGui::IsKeyPressed(ImGuiKey_End)) g_conSel = (int)list.size() - 1;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false)) { Game& gg = *list[g_conSel]; if (!gg.running && !ExeGone(gg)) RequestLaunch(gg); }
        if (ImGui::IsKeyPressed(ImGuiKey_D, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceUp, false)) { g_selectedId = list[g_conSel]->id; g_showHome = false; }
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1)) g_conSel = std::min(g_conSel + 5, (int)list.size() - 1);
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1)) g_conSel = std::max(g_conSel - 5, 0);
        if (ImGui::IsKeyPressed(ImGuiKey_GamepadFaceLeft, false)) g_openRandom = true;      // X: pick a random game
    }
    Game& g = *list[g_conSel];
    g_selectedId = g.id;
    // background: the game's art, cross-faded when the selection moves
    float dt = ImGui::GetIO().DeltaTime;
    if (g_conPrevId != g.id) { g_conFade = 0; }
    g_conFade = std::min(1.0f, g_conFade + dt * 3.0f);
    auto drawBg = [&](Game& x, float alpha) {
        EnsureArt(x);
        ImU32 tint = IM_COL32(255, 255, 255, (int)(255 * alpha));
        if (S.showCovers && x.bannerTex) FitImage(dl, x.bannerTex, x.bannerW, x.bannerH, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), 0, tint, 0.25f);
        else if (S.showCovers && x.coverTex) FitImage(dl, x.coverTex, x.coverW, x.coverH, wp, ImVec2(wp.x + ws.x, wp.y + ws.y), 0, IM_COL32(255, 255, 255, (int)(120 * alpha)), 0.3f);
        else { ImVec4 t = CoverTone(x); t.w = alpha; dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + ws.y), U32(Mix(t, V4(S.bg, alpha), 0.5f)), U32(Mix(t, V4(S.bg, alpha), 0.8f)), U32(V4(S.bg, alpha)), U32(V4(S.bg, alpha))); }
    };
    if (Game* pg = FindGame(g_conPrevId); pg && g_conFade < 1) drawBg(*pg, 1 - g_conFade);
    drawBg(g, g_conFade);
    if (g_conFade >= 1) g_conPrevId = g.id;
    ImVec2 e(wp.x + ws.x, wp.y + ws.y);
    dl->AddRectFilledMultiColor(wp, e, U32(V4(S.bg, 0.92f)), U32(V4(S.bg, 0.10f)), U32(V4(S.bg, 0.10f)), U32(V4(S.bg, 0.92f)));
    dl->AddRectFilledMultiColor(ImVec2(wp.x, wp.y + ws.y * 0.45f), e, U32(V4(S.bg, 0)), U32(V4(S.bg, 0)), U32(V4(S.bg, 0.97f)), U32(V4(S.bg, 0.97f)));
    dl->AddRectFilledMultiColor(wp, ImVec2(e.x, wp.y + Sc(140)), U32(V4(S.bg, 0.75f)), U32(V4(S.bg, 0.75f)), U32(V4(S.bg, 0)), U32(V4(S.bg, 0)));
    // top bar: name, clock, buttons
    float m = Sc(56);
    dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(wp.x + m, wp.y + Sc(26)), U32(V4(S.text, 0.9f)), g_view == 2 ? "ANTI OCD  -  Archived" : "ANTI OCD");
    float rx = e.x - m;
    if (S.consoleClock) {
        time_t now = time(nullptr); struct tm lt; localtime_s(&lt, &now);
        char buf[16]; strftime(buf, sizeof buf, "%H:%M", &lt);
        ImVec2 ts = F_Title->CalcTextSizeA(F_Title->FontSize * 0.8f, FLT_MAX, 0, buf);
        dl->AddText(F_Title, F_Title->FontSize * 0.8f, ImVec2(rx - ts.x, wp.y + Sc(22)), U32(V4(S.text)), buf);
        rx -= ts.x + Sc(22);
    }
    ImVec4 ib(1, 1, 1, 0.10f);
    float d = Sc(38);
    ImGui::SetCursorScreenPos(ImVec2(rx - d, wp.y + Sc(18)));
    if (RoundIconButton("##cset", GLY_GEAR, d, ib, V4(S.text), "Settings")) g_openSettings = true;
    ImGui::SetCursorScreenPos(ImVec2(rx - d * 2 - Sc(10), wp.y + Sc(18)));
    if (RoundIconButton("##cweek", GLY_WEEK, d, ib, V4(S.text), "Your week")) g_openWeekly = true;
    ImGui::SetCursorScreenPos(ImVec2(rx - d * 3 - Sc(20), wp.y + Sc(18)));
    if (!S.oneList && RoundIconButton("##carch", GLY_BOX, d, g_view == 2 ? V4(S.accent, 0.6f) : ib, V4(S.text), g_view == 2 ? "Back to your library" : "Archived games")) { ShowView(g_view == 2 ? 0 : 2); g_conSel = 0; }
    ImGui::SetCursorScreenPos(ImVec2(rx - d * 4 - Sc(30), wp.y + Sc(18)));
    if (RoundIconButton("##cadd", GLY_PLUS, d, ib, V4(S.text), "Add a game")) ImGui::OpenPopup("##addmenu_con");
    AddGameMenu("##addmenu_con");
    ImGui::SetCursorScreenPos(ImVec2(rx - d * 5 - Sc(40), wp.y + Sc(18)));
    if (RoundIconButton("##csearch", GLY_SEARCH, d, ib, V4(S.text), "Find a game (Ctrl+K)")) g_openPalette = true;
    // the row of tiles
    float tile = Sc(116), big = Sc(152), gap = Sc(16), rowY = wp.y + Sc(92);
    float targetScroll = 0;
    { float x = 0; for (int i = 0; i < g_conSel; i++) x += tile + gap; targetScroll = x; }
    g_conScroll += (targetScroll - g_conScroll) * std::min(1.0f, dt * 12.0f);
    float x = wp.x + m - g_conScroll;
    ImGui::PushClipRect(wp, e, true);
    for (int i = 0; i < (int)list.size(); i++) {
        Game& t = *list[i];
        bool sel = i == g_conSel;
        float s = sel ? big : tile;
        if (x > e.x) break;
        if (x + s >= wp.x) {
            ImVec2 a(x, rowY + (sel ? 0 : (big - tile) * 0.5f)), b(a.x + s, a.y + s);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(i + 9900);
            if (ImGui::InvisibleButton("##tile", ImVec2(s, s))) g_conSel = i;
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) RequestLaunch(t);
            if (ImGui::BeginPopupContextItem("##tilectx")) { GameContextMenu(t); ImGui::EndPopup(); }
            ImGui::PopID();
            if (sel) dl->AddRectFilled(ImVec2(a.x + Sc(4), a.y + Sc(12)), ImVec2(b.x + Sc(4), b.y + Sc(14)), IM_COL32(0, 0, 0, 140), Sc(18));
            EnsureArt(t);
            float r = Sc(16);
            if (S.showCovers && t.coverTex) FitImage(dl, t.coverTex, t.coverW, t.coverH, a, b, r, sel ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 200), 0.18f);
            else {
                ImVec4 c = CoverTone(t);
                dl->AddRectFilledMultiColor(a, b, U32(c), U32(Mix(c, ImVec4(0, 0, 0, 1), 0.3f)), U32(Mix(c, ImVec4(0, 0, 0, 1), 0.6f)), U32(Mix(c, ImVec4(0, 0, 0, 1), 0.3f)));
                if (t.icon || t.iconTried) DrawGameIcon(dl, t, ImVec2(a.x + s * 0.25f, a.y + s * 0.25f), s * 0.5f, Sc(8));
            }
            if (sel) dl->AddRect(ImVec2(a.x - Sc(4), a.y - Sc(4)), ImVec2(b.x + Sc(4), b.y + Sc(4)), IM_COL32_WHITE, r + Sc(4), 0, Sc(3));
            if (t.running) dl->AddCircleFilled(ImVec2(b.x - Sc(14), a.y + Sc(14)), Sc(6), U32(GreenCol()));
        }
        x += s + gap;
    }
    ImGui::PopClipRect();
    // the selected game
    float iy = rowY + big + Sc(56);
    ImFont* tf = F_Display;
    float room = ws.x * 0.62f;
    if (tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, g.name.c_str()).x > room) tf = F_Huge;
    ImVec2 ts = tf->CalcTextSizeA(tf->FontSize, FLT_MAX, room, g.name.c_str());
    ShadowText(dl, tf, ImVec2(wp.x + m, iy), IM_COL32_WHITE, g.name.c_str(), room);
    iy += ts.y + Sc(8);
    {
        std::string meta;
        if (g.meta.is_object() && g.meta.contains("released")) meta = FmtDate(g.meta["released"].get<int64_t>(), "%Y");
        for (auto& x2 : g.genres) { if (!meta.empty()) meta += "   \xC2\xB7   "; meta += x2; }
        if (!meta.empty()) { dl->AddText(F_Body, F_Body->FontSize, ImVec2(wp.x + m, iy), U32(V4(S.text, 0.75f)), meta.c_str()); iy += F_Body->FontSize + Sc(14); }
    }
    {   // three big numbers
        struct N { std::string v, l; };
        std::vector<N> nums = {{FmtDuration(g.totalSeconds), "played"}, {g.running ? "now" : (g.lastPlayed ? FmtAgo(g.lastPlayed) : "never"), "last played"}};
        if (g.achTotal) nums.push_back({Fmt("%d/%d", g.achUnlocked, g.achTotal), "achievements"});
        float nx = wp.x + m;
        for (auto& n : nums) {
            ImVec2 vs = F_Num->CalcTextSizeA(F_Num->FontSize * 0.8f, FLT_MAX, 0, n.v.c_str());
            dl->AddText(F_Num, F_Num->FontSize * 0.8f, ImVec2(nx, iy), U32(V4(S.text)), n.v.c_str());
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(nx, iy + vs.y + Sc(2)), U32(V4(S.text, 0.6f)), n.l.c_str());
            nx += std::max(vs.x, F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, n.l.c_str()).x) + Sc(40);
        }
        iy += F_Num->FontSize * 0.8f + F_Small->FontSize + Sc(28);
    }
    ImGui::SetCursorScreenPos(ImVec2(wp.x + m, iy));
    LookPlayButton(g, ImVec2(Sc(210), Sc(54)), LOOK_CONSOLE, "##conplay");
    ImGui::SameLine(0, Sc(14));
    {
        ImVec2 p = ImGui::GetCursorScreenPos(); ImVec2 sz(Sc(150), Sc(54));
        bool c = ImGui::InvisibleButton("##condetails", sz);
        bool h = ImGui::IsItemHovered();
        dl->AddRectFilled(p, ImVec2(p.x + sz.x, p.y + sz.y), U32(ImVec4(1, 1, 1, h ? 0.22f : 0.13f)), sz.y * 0.5f);
        ImVec2 ls = F_Bold->CalcTextSizeA(F_Bold->FontSize, FLT_MAX, 0, "Details");
        dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + (sz.x - ls.x) * 0.5f, p.y + (sz.y - ls.y) * 0.5f), U32(V4(S.text)), "Details");
        if (c) g_showHome = false;
    }
    ImGui::SameLine(0, Sc(14));
    if (RoundIconButton("##confav", GLY_STAR, Sc(54), ImVec4(1, 1, 1, 0.13f), V4(S.text), g.favorite ? "Remove from favorites" : "Add to favorites", g.favorite)) { g.favorite = !g.favorite; SaveLibrary(); }
    iy += Sc(54) + Sc(30);
    {   // latest achievements
        auto it = g_ach.find(g.id);
        if (it != g_ach.end()) {
            std::vector<AchDef*> got;
            for (auto& a : it->second.list) if (a.unlocked) got.push_back(&a);
            std::sort(got.begin(), got.end(), [](AchDef* a, AchDef* b) { return a->unlockedAt > b->unlockedAt; });
            if (!got.empty()) {
                dl->AddText(F_Small, F_Small->FontSize, ImVec2(wp.x + m, iy), U32(V4(S.text, 0.6f)), "LATEST ACHIEVEMENTS");
                iy += F_Small->FontSize + Sc(8);
                float ax = wp.x + m, as = Sc(46);
                for (size_t i = 0; i < got.size() && i < 8; i++) {
                    AchDef& a = *got[i];
                    EnsureAchIcon(it->second.appid, a);
                    ImVec2 a0(ax, iy), a1(ax + as, iy + as);
                    if (a.tex) dl->AddImageRounded((ImTextureID)(intptr_t)a.tex, a0, a1, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, Sc(8));
                    else { dl->AddRectFilled(a0, a1, U32(ImVec4(1, 1, 1, 0.12f)), Sc(8)); Glyph(dl, GLY_STAR, ImVec2(ax + as / 2, iy + as / 2), as * 0.5f, U32(V4(S.accent))); }
                    if (ImGui::IsMouseHoveringRect(a0, a1)) ImGui::SetTooltip("%s\n%s", a.name.c_str(), a.desc.c_str());
                    ax += as + Sc(10);
                }
            }
        }
    }
    // hints
    const char* hint = "Left / Right  browse        Enter  play        D  details        Ctrl+K  find";
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(wp.x + m, e.y - Sc(36)), U32(V4(S.text, 0.45f)), hint);
    if (!typing && ImGui::IsWindowHovered()) {
        float wh = ImGui::GetIO().MouseWheel;
        if (wh != 0) g_conSel = std::clamp(g_conSel - (int)(wh > 0 ? 1 : -1), 0, (int)list.size() - 1);
    }
    (void)vp;
    ImGui::EndChild();
}

// =========================================================================== LEDGER
static void LedgerHome() {
    auto list = SortedFiltered();
    int64_t total = 0; int sess = 0, ach = 0, achT = 0;
    for (auto* g : list) { total += g->totalSeconds; sess += (int)g->sessions.size(); ach += g->achUnlocked; achT += g->achTotal; }
    ImGui::PushFont(F_Huge); ImGui::TextUnformatted(g_view == 2 ? "ARCHIVED" : "LEDGER"); ImGui::PopFont();
    ImGui::SameLine(0, Sc(18));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + F_Huge->FontSize - F_Body->FontSize - Sc(6));
    ImGui::TextColored(V4(S.dim), "%d games   %s played   %d sessions%s", (int)list.size(), FmtDuration(total).c_str(), sess,
                       achT ? Fmt("   %d/%d achievements", ach, achT).c_str() : "");
    ImGui::Dummy(ImVec2(0, Sc(10)));
    ImGuiTableFlags fl = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_ScrollY |
                         ImGuiTableFlags_Resizable | ImGuiTableFlags_Hideable | ImGuiTableFlags_Reorderable | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX;
    ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, V4(S.text, 0.03f));
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, V4(S.panel));
    if (ImGui::BeginTable("##ledger", 9, fl, ImVec2(0, 0))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("*", ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoSort | ImGuiTableColumnFlags_NoHide | ImGuiTableColumnFlags_NoReorder, Sc(24));
        ImGui::TableSetupColumn("GAME", ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide, 3.0f);
        ImGui::TableSetupColumn("PLAYED", ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
        ImGui::TableSetupColumn("LAST PLAYED", ImGuiTableColumnFlags_PreferSortDescending, 1.1f);
        ImGui::TableSetupColumn("SESSIONS", ImGuiTableColumnFlags_PreferSortDescending, 0.8f);
        ImGui::TableSetupColumn("AVG SESSION", ImGuiTableColumnFlags_PreferSortDescending, 0.9f);
        ImGui::TableSetupColumn("ACHIEVEMENTS", ImGuiTableColumnFlags_PreferSortDescending, 1.4f);
        ImGui::TableSetupColumn("RATING", ImGuiTableColumnFlags_PreferSortDescending, 0.6f);
        ImGui::TableSetupColumn("ADDED", ImGuiTableColumnFlags_PreferSortDescending, 0.9f);
        ImGui::TableHeadersRow();
        if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs()) {
            if (ss->SpecsCount > 0) {
                const ImGuiTableColumnSortSpecs& sp = ss->Specs[0];
                bool desc = sp.SortDirection == ImGuiSortDirection_Descending;
                auto avg = [](Game* g) { return g->sessions.empty() ? 0 : g->totalSeconds / (int64_t)g->sessions.size(); };
                auto pct = [](Game* g) { return g->achTotal ? (float)g->achUnlocked / g->achTotal : -1.0f; };
                std::stable_sort(list.begin(), list.end(), [&](Game* a, Game* b) {
                    int c = 0;
                    switch (sp.ColumnIndex) {
                    case 1: c = LowerU(a->name).compare(LowerU(b->name)); break;
                    case 2: c = (a->totalSeconds > b->totalSeconds) - (a->totalSeconds < b->totalSeconds); break;
                    case 3: c = (a->lastPlayed > b->lastPlayed) - (a->lastPlayed < b->lastPlayed); break;
                    case 4: c = (a->sessions.size() > b->sessions.size()) - (a->sessions.size() < b->sessions.size()); break;
                    case 5: c = (avg(a) > avg(b)) - (avg(a) < avg(b)); break;
                    case 6: c = (pct(a) > pct(b)) - (pct(a) < pct(b)); break;
                    case 7: c = (a->rating > b->rating) - (a->rating < b->rating); break;
                    case 8: c = (a->added > b->added) - (a->added < b->added); break;
                    }
                    return desc ? c > 0 : c < 0;
                });
            }
        }
        float rowH = Sc(34);
        ImGuiListClipper clip; clip.Begin((int)list.size(), rowH);
        while (clip.Step()) for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
            Game& g = *list[i];
            ImGui::PushID(g.id.c_str());
            ImGui::TableNextRow(ImGuiTableRowFlags_None, rowH);
            ImGui::TableSetColumnIndex(0);
            bool sel = g.id == g_selectedId;
            if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, rowH))) {
                g_selectedId = g.id;
                if (ImGui::IsMouseDoubleClicked(0)) RequestLaunch(g); else g_showHome = false;
            }
            if (ImGui::BeginPopupContextItem("##lctx")) { GameContextMenu(g); ImGui::EndPopup(); }
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 c = ImGui::GetItemRectMin();
            if (g.favorite) Glyph(dl, GLY_STAR, ImVec2(c.x + Sc(10), c.y + rowH * 0.5f), Sc(12), RGBA8(250, 200, 50));
            else if (g.running) dl->AddCircleFilled(ImVec2(c.x + Sc(10), c.y + rowH * 0.5f), Sc(4), U32(GreenCol()));
            {
                float rx = ImGui::GetItemRectMax().x - Sc(8), ty = c.y + (rowH - F_Small->FontSize * 0.92f - Sc(3)) * 0.5f;
                if (g.archivedAt && S.oneList) { rx -= DrawArchivedTag(nullptr, ImVec2(0, 0), true); DrawArchivedTag(dl, ImVec2(rx, ty), true); rx -= Sc(5); }
                if (g.beatenAt) { rx -= DrawBeatenTag(nullptr, ImVec2(0, 0), true); DrawBeatenTag(dl, ImVec2(rx, ty), true); }
            }
            auto cell = [&](int col, const std::string& t, ImVec4 tc) {
                ImGui::TableSetColumnIndex(col);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (rowH - ImGui::GetTextLineHeight()) * 0.5f);
                ImGui::TextColored(tc, "%s", t.c_str());
            };
            ImGui::TableSetColumnIndex(1);
            {
                ImVec2 p = ImGui::GetCursorScreenPos();
                float is = Sc(22);
                DrawGameIcon(dl, g, ImVec2(p.x, p.y + (rowH - is) * 0.5f), is, Sc(2));
                ImGui::SetCursorScreenPos(ImVec2(p.x + is + Sc(10), p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f));
                ImGui::TextColored(g.running ? GreenCol() : V4(S.text), "%s", g.name.c_str());
            }
            cell(2, FmtDuration(g.totalSeconds), V4(S.text));
            cell(3, g.running ? "now" : (g.lastPlayed ? FmtDate(g.lastPlayed, "%Y-%m-%d") : "-"), V4(S.dim));
            cell(4, Fmt("%d", (int)g.sessions.size()), V4(S.dim));
            cell(5, g.sessions.empty() ? "-" : FmtDuration(g.totalSeconds / (int64_t)g.sessions.size()), V4(S.dim));
            ImGui::TableSetColumnIndex(6);
            if (g.achTotal) {
                ImVec2 p = ImGui::GetCursorScreenPos();
                std::string t = Fmt("%3d/%-3d", g.achUnlocked, g.achTotal);
                float fr = (float)g.achUnlocked / g.achTotal;
                float tw = ImGui::CalcTextSize(t.c_str()).x, bw = ImGui::GetContentRegionAvail().x - tw - Sc(10);
                dl->AddText(ImVec2(p.x, p.y + (rowH - ImGui::GetTextLineHeight()) * 0.5f), U32(V4(S.text)), t.c_str());
                if (bw > Sc(20)) {
                    float by = p.y + rowH * 0.5f;
                    dl->AddRectFilled(ImVec2(p.x + tw + Sc(8), by - Sc(2)), ImVec2(p.x + tw + Sc(8) + bw, by + Sc(2)), U32(V4(S.text, 0.12f)));
                    dl->AddRectFilled(ImVec2(p.x + tw + Sc(8), by - Sc(2)), ImVec2(p.x + tw + Sc(8) + bw * fr, by + Sc(2)), U32(fr >= 1 ? GreenCol() : V4(S.accent)));
                }
            } else cell(6, "-", V4(S.dim));
            cell(7, g.rating ? Fmt("%d", g.rating) : "-", V4(S.dim));
            cell(8, g.added ? FmtDate(g.added, "%Y-%m-%d") : "-", V4(S.dim));
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopStyleColor(2);
}

// =========================================================================== shared
static void DrawLookHome() {
    switch (S.look) {
    case LOOK_STEAM: SteamHome(); break;
    case LOOK_EPIC: EpicHome(); break;
    case LOOK_LEDGER: LedgerHome(); break;
    default: DrawLibraryGrid(); break;
    }
}

// A preview card of each look for Settings
static void LookPreview(ImDrawList* dl, int i, ImVec2 a, ImVec2 b) {
    const LookDef& L = kLooks[i];
    const float* bg = i ? L.bg : S.stBg; const float* pn = i ? L.panel : S.stPanel; const float* p2 = i ? L.panel2 : S.stPanel2;
    const float* tx = i ? L.text : S.stText; const float* ac = i ? L.accent : S.stAccent;
    if (i == 0 && S.look == 0) { bg = S.bg; pn = S.panel; p2 = S.panel2; tx = S.text; ac = UserAccent(); }
    else if (i == 0 && !S.lookStash) { const ThemePreset& t = kThemes[kInkThemeFirst]; bg = t.bg; pn = t.panel; p2 = t.panel2; tx = t.text; ac = t.accent; }
    float W = b.x - a.x, H = b.y - a.y, r = Sc(4);
    dl->AddRectFilled(a, b, U32(V4(bg)), r);
    auto R = [&](float x0, float y0, float x1, float y1, ImU32 c, float rr = 0) { dl->AddRectFilled(ImVec2(a.x + W * x0, a.y + H * y0), ImVec2(a.x + W * x1, a.y + H * y1), c, rr); };
    switch (i) {
    case LOOK_STEAM:
        R(0, 0, 1, 0.12f, RGBA8(23, 26, 33)); R(0.04f, 0.04f, 0.10f, 0.08f, U32(V4(ac))); R(0.14f, 0.045f, 0.32f, 0.075f, U32(V4(tx, 0.7f)));
        R(0, 0.12f, 0.26f, 1, U32(V4(pn)));
        for (int k = 0; k < 6; k++) R(0.03f, 0.18f + k * 0.11f, 0.23f, 0.24f + k * 0.11f, U32(V4(tx, k == 1 ? 0.6f : 0.18f)));
        R(0.26f, 0.12f, 1, 0.55f, U32(Mix(V4(ac), V4(bg), 0.55f))); R(0.26f, 0.55f, 1, 0.70f, RGBA8(14, 20, 27, 230));
        R(0.30f, 0.585f, 0.46f, 0.665f, RGBA8(117, 176, 34)); R(0.50f, 0.6f, 0.62f, 0.64f, U32(V4(tx, 0.4f))); R(0.66f, 0.6f, 0.78f, 0.64f, U32(V4(tx, 0.4f)));
        break;
    case LOOK_EPIC:
        R(0, 0, 0.22f, 1, U32(V4(pn)));
        for (int k = 0; k < 4; k++) R(0.03f, 0.10f + k * 0.11f, 0.19f, 0.17f + k * 0.11f, U32(V4(tx, k == 0 ? 0.5f : 0.15f)), Sc(2));
        R(0.03f, 0.86f, 0.19f, 0.94f, U32(V4(ac)), Sc(2));
        R(0.28f, 0.07f, 0.48f, 0.13f, U32(V4(tx, 0.9f)));
        for (int k = 0; k < 4; k++) { R(0.28f + k * 0.18f, 0.22f, 0.43f + k * 0.18f, 0.70f, U32(Mix(V4(ac), V4(p2), 0.35f + k * 0.15f)), Sc(3)); R(0.28f + k * 0.18f, 0.74f, 0.40f + k * 0.18f, 0.78f, U32(V4(tx, 0.5f))); }
        break;
    case LOOK_CONSOLE:
        dl->AddRectFilledMultiColor(a, b, U32(Mix(V4(ac), V4(bg), 0.35f)), U32(Mix(V4(ac), V4(bg), 0.75f)), U32(V4(bg)), U32(V4(bg)));
        for (int k = 0; k < 6; k++) { float s = k == 0 ? 0.20f : 0.15f; R(0.06f + k * 0.17f - (k ? 0 : 0), 0.14f + (k ? 0.025f : 0), 0.06f + k * 0.17f + s * H / W * 0.9f, 0.14f + (k ? 0.025f : 0) + s, U32(k == 0 ? ImVec4(1, 1, 1, 0.9f) : V4(tx, 0.25f)), Sc(3)); }
        R(0.06f, 0.48f, 0.50f, 0.56f, U32(V4(tx, 0.95f))); R(0.06f, 0.60f, 0.32f, 0.64f, U32(V4(tx, 0.5f)));
        R(0.06f, 0.72f, 0.24f, 0.82f, IM_COL32_WHITE, Sc(6)); R(0.26f, 0.72f, 0.40f, 0.82f, U32(V4(tx, 0.18f)), Sc(6));
        break;
    case LOOK_LEDGER:
        R(0.05f, 0.08f, 0.32f, 0.16f, U32(V4(tx, 0.9f)));
        R(0.05f, 0.24f, 0.95f, 0.31f, U32(V4(pn)));
        for (int k = 0; k < 7; k++) { float y = 0.35f + k * 0.085f; R(0.05f, y, 0.40f, y + 0.035f, U32(V4(tx, 0.35f))); R(0.48f, y, 0.60f, y + 0.035f, U32(V4(tx, 0.25f))); R(0.68f, y + 0.012f, 0.68f + 0.25f * ((k * 29 % 10) / 10.0f), y + 0.024f, U32(V4(ac))); }
        break;
    default:
        R(0, 0, 0.27f, 1, U32(V4(pn)));
        for (int k = 0; k < 7; k++) R(0.03f, 0.14f + k * 0.11f, 0.24f, 0.20f + k * 0.11f, U32(V4(tx, k == 0 ? 0.55f : 0.16f)));
        R(0.34f, 0.10f, 0.48f, 0.34f, U32(V4(p2)), Sc(2)); R(0.52f, 0.14f, 0.92f, 0.22f, U32(V4(tx, 0.85f)));
        R(0.34f, 0.42f, 0.56f, 0.52f, U32(V4(ac)), Sc(2));
        for (int k = 0; k < 4; k++) R(0.34f + k * 0.15f, 0.60f, 0.47f + k * 0.15f, 0.76f, U32(V4(p2)), Sc(2));
        break;
    }
}

static OvlLook CurrentOvlLook() {
    OvlLook L;
    switch (S.look) {
    case LOOK_STEAM:
        L.top = Gdiplus::Color(250, 42, 71, 94); L.bottom = Gdiplus::Color(250, 23, 29, 37); L.border = Gdiplus::Color(255, 61, 90, 117);
        L.accent = Gdiplus::Color(255, 102, 192, 244); L.title = Gdiplus::Color(255, 255, 255, 255); L.sub = Gdiplus::Color(255, 143, 152, 160); L.radius = 3; L.bar = false; break;
    case LOOK_EPIC:
        L.top = Gdiplus::Color(250, 34, 34, 38); L.bottom = Gdiplus::Color(250, 28, 28, 32); L.border = Gdiplus::Color(255, 64, 64, 68);
        L.accent = Gdiplus::Color(255, 38, 187, 255); L.title = Gdiplus::Color(255, 255, 255, 255); L.sub = Gdiplus::Color(255, 166, 166, 170); L.radius = 10; L.bar = true; break;
    default: {
        float top[3]; for (int i = 0; i < 3; i++) top[i] = S.panel2[i] + (S.panel[i] - S.panel2[i]) * 0.4f;
        L.top = GC(top, 0.98f); L.bottom = GC(S.panel, 0.98f); L.border = GCm(S.panel, S.text, 0.16f);
        L.accent = GC(S.accent); L.title = GC(S.text); L.sub = GC(S.dim);
        L.radius = S.look == LOOK_CONSOLE ? 16 : S.look == LOOK_LEDGER ? 0 : std::max(2.0f, S.rounding * 0.8f);
        L.bar = S.look != LOOK_CONSOLE;
        break; }
    }
    return L;
}
