// ------------------------------------------------------------ in-game achievement popup
// A small always-on-top window in a corner of the screen the game is on - like Steam's. It never takes focus and
// mouse clicks go straight through it, so the game keeps running exactly as before. It's drawn with GDI+ into a
// per-pixel-alpha layered window (no hooking into the game), which shows over windowed and borderless games -
// the way almost every modern game runs. Games in old-style exclusive fullscreen draw over everything, so there
// the tray notification is what you get.
// (included from main.cpp)

struct OvlItem { std::wstring head, title, sub, icon; int glyph = 0; };   // glyph: 0 star, 1 play, 2 pause, 3 camera
static HWND g_ovl = nullptr;
static std::deque<OvlItem> g_ovlQ;
static OvlItem g_ovlCur;
static bool g_ovlShowing = false;
static ULONGLONG g_ovlStart = 0;
static int g_ovlW = 0, g_ovlH = 0;
static RECT g_ovlArea{};
static HDC g_ovlDC = nullptr; static HBITMAP g_ovlBmp = nullptr, g_ovlOld = nullptr; static void* g_ovlBits = nullptr;
static ULONG_PTR g_gdipToken = 0;
static std::string g_chime;          // the unlock sound (a small WAV made once)

static const std::string& ChimeWav() {
    if (!g_chime.empty()) return g_chime;
    const int rate = 44100; const float dur = 0.85f;
    int n = (int)(rate * dur);
    std::vector<int16_t> pcm(n);
    struct Note { float f, start, amp; } notes[] = {{1318.5f, 0.0f, 0.42f}, {1975.5f, 0.085f, 0.36f}, {2637.0f, 0.085f, 0.07f}};
    for (int i = 0; i < n; i++) {
        float t = (float)i / rate, v = 0;
        for (auto& nt : notes) {
            float u = t - nt.start; if (u < 0) continue;
            float env = (1.0f - expf(-u * 220.0f)) * expf(-u * 6.5f);
            v += nt.amp * env * sinf(2 * 3.14159265f * nt.f * u);
        }
        pcm[i] = (int16_t)std::clamp(v * 32767.0f * 0.55f, -32767.0f, 32767.0f);
    }
    auto put32 = [](std::string& s, uint32_t x) { s.append((const char*)&x, 4); };
    auto put16 = [](std::string& s, uint16_t x) { s.append((const char*)&x, 2); };
    std::string w = "RIFF"; put32(w, 36 + n * 2); w += "WAVEfmt "; put32(w, 16); put16(w, 1); put16(w, 1);
    put32(w, rate); put32(w, rate * 2); put16(w, 2); put16(w, 16); w += "data"; put32(w, n * 2);
    w.append((const char*)pcm.data(), n * 2);
    g_chime = w;
    return g_chime;
}
static void PlayChime() {
    if (!S.achSound) return;
    if (!S.achSoundFile.empty()) {          // your own sound
        std::wstring f = ExpandEnv(U2W(S.achSoundFile)); std::error_code ec;
        if (fs::exists(f, ec) && PlaySoundW(f.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT)) return;
    }
    PlaySoundW((LPCWSTR)ChimeWav().data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

static LRESULT CALLBACK OvlProc(HWND h, UINT m, WPARAM w, LPARAM l);
static void OvlEnsure() {
    if (g_ovl) return;
    if (!g_gdipToken) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr); }
    WNDCLASSEXW wc{sizeof(wc)}; wc.lpfnWndProc = OvlProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"ANTIOCD_AchPopup";
    RegisterClassExW(&wc);
    g_ovl = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                            wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
}

// The popup's colours follow the look you picked
struct OvlLook { Gdiplus::Color top, bottom, border, accent, title, sub; float radius; bool bar; };
static Gdiplus::Color GC(const float* c, float a = 1) { return Gdiplus::Color((BYTE)(a * 255), (BYTE)(c[0] * 255), (BYTE)(c[1] * 255), (BYTE)(c[2] * 255)); }
static Gdiplus::Color GCm(const float* a, const float* b, float t, float al = 1) { float c[3]; for (int i = 0; i < 3; i++) c[i] = a[i] + (b[i] - a[i]) * t; return GC(c, al); }
static OvlLook CurrentOvlLook();      // defined with the looks

static void OvlRender() {
    float s = g_dpiScale;
    g_ovlW = (int)(372 * s); g_ovlH = (int)(92 * s);
    if (g_ovlDC) { SelectObject(g_ovlDC, g_ovlOld); DeleteObject(g_ovlBmp); DeleteDC(g_ovlDC); g_ovlDC = nullptr; }
    BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = g_ovlW; bi.bmiHeader.biHeight = -g_ovlH;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    HDC screen = GetDC(nullptr);
    g_ovlDC = CreateCompatibleDC(screen);
    g_ovlBmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &g_ovlBits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!g_ovlBmp) return;
    g_ovlOld = (HBITMAP)SelectObject(g_ovlDC, g_ovlBmp);
    memset(g_ovlBits, 0, (size_t)g_ovlW * g_ovlH * 4);
    OvlLook L = CurrentOvlLook();
    Gdiplus::Bitmap canvas(g_ovlW, g_ovlH, g_ovlW * 4, PixelFormat32bppPARGB, (BYTE*)g_ovlBits);
    Gdiplus::Graphics gr(&canvas);
    gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    gr.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    gr.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    float pad = 3 * s, W = g_ovlW - pad * 2, H = g_ovlH - pad * 2, R = std::max(0.5f, L.radius * s);
    auto rounded = [&](Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
        float d = r * 2;
        p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
        p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90); p.CloseFigure();
    };
    // soft shadow
    for (int i = 3; i >= 1; i--) {
        Gdiplus::GraphicsPath sp; rounded(sp, pad - i, pad - i + 1.5f * s, W + i * 2, H + i * 2, R + i);
        Gdiplus::SolidBrush sb(Gdiplus::Color((BYTE)(18 * (4 - i)), 0, 0, 0)); gr.FillPath(&sb, &sp);
    }
    Gdiplus::GraphicsPath body; rounded(body, pad, pad, W, H, R);
    Gdiplus::LinearGradientBrush bg(Gdiplus::PointF(0, pad), Gdiplus::PointF(0, pad + H), L.top, L.bottom);
    gr.FillPath(&bg, &body);
    Gdiplus::Pen border(L.border, std::max(1.0f, s)); gr.DrawPath(&border, &body);
    if (L.bar) {
        Gdiplus::GraphicsPath bar; rounded(bar, pad, pad, 4 * s, H, std::min(R, 2 * s));
        Gdiplus::SolidBrush ab(L.accent); gr.FillPath(&ab, &bar);
    }
    // icon
    float ic = 64 * s, ix = pad + 14 * s, iy = pad + (H - ic) * 0.5f;
    bool drew = false;
    std::error_code ec;
    if (!g_ovlCur.icon.empty() && fs::exists(g_ovlCur.icon, ec)) {
        Gdiplus::Bitmap img(g_ovlCur.icon.c_str());
        if (img.GetLastStatus() == Gdiplus::Ok && img.GetWidth() > 0) {
            Gdiplus::GraphicsPath clip; rounded(clip, ix, iy, ic, ic, std::min(R, 6 * s));
            gr.SetClip(&clip);
            gr.DrawImage(&img, Gdiplus::RectF(ix, iy, ic, ic));
            gr.ResetClip();
            drew = true;
        }
    }
    if (!drew) {      // a trophy-ish badge when there's no picture
        Gdiplus::GraphicsPath ph; rounded(ph, ix, iy, ic, ic, std::min(R, 6 * s));
        Gdiplus::SolidBrush ab(L.accent); gr.FillPath(&ab, &ph);
        Gdiplus::SolidBrush wb(Gdiplus::Color(235, 255, 255, 255));
        float cx = ix + ic / 2, cy = iy + ic / 2;
        if (g_ovlCur.glyph == 1) {              // play
            Gdiplus::PointF tri[3] = {{cx - ic * 0.16f, cy - ic * 0.22f}, {cx - ic * 0.16f, cy + ic * 0.22f}, {cx + ic * 0.22f, cy}};
            gr.FillPolygon(&wb, tri, 3);
        } else if (g_ovlCur.glyph == 2) {       // pause
            gr.FillRectangle(&wb, cx - ic * 0.17f, cy - ic * 0.21f, ic * 0.12f, ic * 0.42f);
            gr.FillRectangle(&wb, cx + ic * 0.05f, cy - ic * 0.21f, ic * 0.12f, ic * 0.42f);
        } else if (g_ovlCur.glyph == 3) {       // camera
            gr.FillRectangle(&wb, cx - ic * 0.27f, cy - ic * 0.15f, ic * 0.54f, ic * 0.34f);
            gr.FillRectangle(&wb, cx - ic * 0.09f, cy - ic * 0.22f, ic * 0.18f, ic * 0.08f);
            Gdiplus::SolidBrush ab2(L.accent);
            gr.FillEllipse(&ab2, cx - ic * 0.10f, cy - ic * 0.08f, ic * 0.20f, ic * 0.20f);
        } else {
            Gdiplus::PointF star[10];
            for (int i = 0; i < 10; i++) {
                float a = -3.14159265f / 2 + i * 3.14159265f / 5, rr = (i % 2) ? ic * 0.14f : ic * 0.32f;
                star[i] = Gdiplus::PointF(cx + cosf(a) * rr, cy + sinf(a) * rr + ic * 0.03f);
            }
            gr.FillPolygon(&wb, star, 10);
        }
    }
    // text
    float tx = ix + ic + 14 * s, tw = pad + W - tx - 12 * s;
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::FontFamily* fam = ff.GetLastStatus() == Gdiplus::Ok ? &ff : nullptr;
    std::unique_ptr<Gdiplus::FontFamily> fallback;
    if (!fam) { fallback.reset(Gdiplus::FontFamily::GenericSansSerif()->Clone()); fam = fallback.get(); }
    Gdiplus::Font fHead(fam, 10.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fTitle(fam, 16.5f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fSub(fam, 12.5f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::StringFormat sf; sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter); sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::SolidBrush bHead(L.accent), bTitle(L.title), bSub(L.sub);
    float y = pad + 14 * s;
    gr.DrawString(g_ovlCur.head.c_str(), -1, &fHead, Gdiplus::RectF(tx, y, tw, 16 * s), &sf, &bHead);
    gr.DrawString(g_ovlCur.title.c_str(), -1, &fTitle, Gdiplus::RectF(tx, y + 16 * s, tw, 24 * s), &sf, &bTitle);
    gr.DrawString(g_ovlCur.sub.c_str(), -1, &fSub, Gdiplus::RectF(tx, y + 41 * s, tw, 19 * s), &sf, &bSub);
    gr.Flush(Gdiplus::FlushIntentionSync);
}

static void OvlNext() {
    if (g_ovlQ.empty()) {
        g_ovlShowing = false;
        if (g_ovl) { KillTimer(g_ovl, 1); ShowWindow(g_ovl, SW_HIDE); }
        return;
    }
    g_ovlCur = g_ovlQ.front(); g_ovlQ.pop_front();
    g_ovlShowing = true; g_ovlStart = GetTickCount64();
    // the screen the game is on (the window in front), or the main screen
    HWND fg = GetForegroundWindow();
    HMONITOR mon = MonitorFromWindow(fg ? fg : g_hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(mon, &mi);
    RECT wr{}; bool full = fg && GetWindowRect(fg, &wr) && wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top && wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
    g_ovlArea = full ? mi.rcMonitor : mi.rcWork;
    OvlRender();
    SetTimer(g_ovl, 1, 15, nullptr);
}

static void OvlStep() {
    if (!g_ovlShowing || !g_ovlDC) { OvlNext(); return; }
    float hold = (float)std::clamp(S.popupSecs, 2, 15);
    if (g_ovlQ.size() >= 2) hold = std::min(hold, 3.0f);          // a burst: keep them moving
    float t = (GetTickCount64() - g_ovlStart) / 1000.0f, in = 0.32f, out = 0.30f;
    float k;
    if (t < in) { float u = t / in; k = 1 - (1 - u) * (1 - u) * (1 - u); }
    else if (t < in + hold) k = 1;
    else if (t < in + hold + out) { float u = (t - in - hold) / out; k = 1 - u * u; }
    else { OvlNext(); return; }
    float s = g_dpiScale, m = 22 * s;
    int corner = std::clamp(S.popupCorner, 0, 3);           // 0 bottom right, 1 bottom left, 2 top right, 3 top left
    bool right = corner == 0 || corner == 2, bottom = corner < 2;
    int x = right ? g_ovlArea.right - (int)m - g_ovlW : g_ovlArea.left + (int)m;
    int yRest = bottom ? g_ovlArea.bottom - (int)m - g_ovlH : g_ovlArea.top + (int)m;
    int yOff = bottom ? g_ovlArea.bottom : g_ovlArea.top - g_ovlH;
    int y = (int)(yOff + (yRest - yOff) * k);
    POINT pt{x, y}, src{0, 0}; SIZE sz{g_ovlW, g_ovlH};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, (BYTE)(255 * std::min(1.0f, k * 1.4f)), AC_SRC_ALPHA};
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(g_ovl, screen, &pt, &sz, g_ovlDC, &src, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
    if (!IsWindowVisible(g_ovl)) ShowWindow(g_ovl, SW_SHOWNOACTIVATE);
    static ULONGLONG lastTop = 0;
    if (GetTickCount64() - lastTop > 400) { SetWindowPos(g_ovl, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER); lastTop = GetTickCount64(); }
}

static LRESULT CALLBACK OvlProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TIMER) { OvlStep(); return 0; }
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, w, l);
}

// Show one achievement in the corner of the screen (and play the chime)
static void AchPopup(const std::string& game, const std::string& title, const std::string& desc, const std::wstring& icon, float rarity = -1, bool sound = true) {
    if (sound) PlayChime();
    if (!S.popupOn) return;
    OvlEnsure();
    if (!g_ovl) return;
    OvlItem it;
    it.head = L"ACHIEVEMENT UNLOCKED";
    it.title = U2W(title);
    std::string sub = game;
    if (rarity >= 0) sub += Fmt("   \xC2\xB7   %.1f%% of players", rarity);
    else if (!desc.empty() && sub.empty()) sub = desc;
    it.sub = U2W(sub);
    it.icon = icon;
    if (g_ovlQ.size() > 20) g_ovlQ.pop_front();
    g_ovlQ.push_back(it);
    if (!g_ovlShowing) OvlNext();
}
