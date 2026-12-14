// ------------------------------------------------------------ while recording: REC badge over the game + red tray icon
// The badge is a small always-on-top window in a corner of the screen the game is on: a red dot, REC and the time.
// Click it to stop. It is kept out of every recording (Windows' "exclude from capture"), so it's never in the video -
// not in ANTI OCD's own, not in OBS. It never takes focus. Like the achievement popup it shows over windowed and
// borderless games; games in old exclusive fullscreen draw over everything, so there Ctrl+Alt+R is the way to stop.
// (included from main.cpp, after overlay.inc)

static HWND g_badge = nullptr;
static HDC g_bdDC = nullptr; static HBITMAP g_bdBmp = nullptr, g_bdOld = nullptr; static void* g_bdBits = nullptr;
static int g_bdW = 0, g_bdH = 0;
static bool g_bdHover = false;
static std::wstring g_bdLastKey;           // what was drawn last (redraw only when it changes)

static LRESULT CALLBACK BadgeProc(HWND h, UINT m, WPARAM w, LPARAM l);
static void BadgeEnsure() {
    if (g_badge) return;
    if (!g_gdipToken) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr); }
    WNDCLASSEXW wc{sizeof(wc)}; wc.lpfnWndProc = BadgeProc; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"ANTIOCD_RecBadge";
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    RegisterClassExW(&wc);
    g_badge = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              wc.lpszClassName, L"ANTI OCD recording", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, wc.hInstance, nullptr);
    if (g_badge) SetWindowDisplayAffinity(g_badge, WDA_EXCLUDEFROMCAPTURE);   // never in a recording (Windows 10 2004+)
}

// mode: 1 waiting for the game, 2 recording, 3 paused, 4 just stopped
static void BadgeRender(int mode, const std::wstring& big, const std::wstring& small, bool dotOn) {
    float s = g_dpiScale;
    Gdiplus::FontFamily ff(L"Segoe UI");
    Gdiplus::FontFamily* fam = ff.GetLastStatus() == Gdiplus::Ok ? &ff : nullptr;
    std::unique_ptr<Gdiplus::FontFamily> fallback;
    if (!fam) { fallback.reset(Gdiplus::FontFamily::GenericSansSerif()->Clone()); fam = fallback.get(); }
    Gdiplus::Font fBig(fam, 15.0f * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font fSmall(fam, 12.0f * s, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    // measure
    float bigW = 0, smallW = 0;
    {
        HDC sc = GetDC(nullptr);
        Gdiplus::Graphics mg(sc);
        Gdiplus::RectF r;
        mg.MeasureString(big.c_str(), -1, &fBig, Gdiplus::PointF(0, 0), &r); bigW = r.Width;
        if (!small.empty()) { mg.MeasureString(small.c_str(), -1, &fSmall, Gdiplus::PointF(0, 0), &r); smallW = r.Width; }
        ReleaseDC(nullptr, sc);
    }
    float pad = 4 * s, h = 34 * s, dotD = 12 * s;
    float W = 12 * s + dotD + 9 * s + bigW + (smallW > 0 ? 10 * s + smallW : 0) + 12 * s;
    int bw = (int)(W + pad * 2), bh = (int)(h + pad * 2);
    if (bw != g_bdW || bh != g_bdH || !g_bdDC) {
        if (g_bdDC) { SelectObject(g_bdDC, g_bdOld); DeleteObject(g_bdBmp); DeleteDC(g_bdDC); g_bdDC = nullptr; }
        g_bdW = bw; g_bdH = bh;
        BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(bi.bmiHeader); bi.bmiHeader.biWidth = g_bdW; bi.bmiHeader.biHeight = -g_bdH;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        HDC screen = GetDC(nullptr);
        g_bdDC = CreateCompatibleDC(screen);
        g_bdBmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &g_bdBits, nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!g_bdBmp) { DeleteDC(g_bdDC); g_bdDC = nullptr; return; }
        g_bdOld = (HBITMAP)SelectObject(g_bdDC, g_bdBmp);
    }
    memset(g_bdBits, 0, (size_t)g_bdW * g_bdH * 4);
    Gdiplus::Bitmap canvas(g_bdW, g_bdH, g_bdW * 4, PixelFormat32bppPARGB, (BYTE*)g_bdBits);
    Gdiplus::Graphics gr(&canvas);
    gr.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    gr.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
    Gdiplus::GraphicsPath body;
    float R = h / 2;
    body.AddArc(pad, pad, R * 2, R * 2, 90, 180); body.AddArc(pad + W - R * 2, pad, R * 2, R * 2, 270, 180); body.CloseFigure();
    BYTE bgA = g_bdHover ? 235 : 205;
    Gdiplus::SolidBrush bg(mode == 4 ? Gdiplus::Color(bgA, 24, 44, 30) : Gdiplus::Color(bgA, 18, 18, 20));
    gr.FillPath(&bg, &body);
    Gdiplus::Color edge = mode == 2 ? Gdiplus::Color(g_bdHover ? 255 : 150, 235, 64, 52) : Gdiplus::Color(90, 255, 255, 255);
    Gdiplus::Pen pen(edge, std::max(1.0f, (g_bdHover ? 2.0f : 1.2f) * s)); gr.DrawPath(&pen, &body);
    // dot (a square when stopped)
    float dx = pad + 12 * s, dy = pad + (h - dotD) / 2;
    Gdiplus::Color dc = mode == 2 ? Gdiplus::Color(dotOn ? 255 : 90, 235, 64, 52) : mode == 3 ? Gdiplus::Color(255, 245, 190, 60)
                       : mode == 4 ? Gdiplus::Color(255, 90, 200, 120) : Gdiplus::Color(dotOn ? 230 : 120, 160, 160, 160);
    Gdiplus::SolidBrush db(dc);
    if (mode == 4) gr.FillRectangle(&db, dx + 1 * s, dy + 1 * s, dotD - 2 * s, dotD - 2 * s);
    else if (mode == 3) { gr.FillRectangle(&db, dx + 1 * s, dy, 3.5f * s, dotD); gr.FillRectangle(&db, dx + dotD - 4.5f * s, dy, 3.5f * s, dotD); }
    else gr.FillEllipse(&db, dx, dy, dotD, dotD);
    // text
    Gdiplus::StringFormat sf; sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap); sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    Gdiplus::SolidBrush tb(Gdiplus::Color(255, 245, 245, 245)), sb(Gdiplus::Color(255, 175, 175, 180));
    float tx = dx + dotD + 9 * s;
    gr.DrawString(big.c_str(), -1, &fBig, Gdiplus::RectF(tx, pad, bigW + 4 * s, h), &sf, &tb);
    if (smallW > 0) gr.DrawString(small.c_str(), -1, &fSmall, Gdiplus::RectF(tx + bigW + 10 * s, pad, smallW + 4 * s, h), &sf, &sb);
    gr.Flush(Gdiplus::FlushIntentionSync);
}

static void BadgeHide() { if (g_badge && IsWindowVisible(g_badge)) ShowWindow(g_badge, SW_HIDE); g_bdLastKey.clear(); }

// Called often (timer): shows / updates / hides the badge
static void BadgeTick() {
    if (!S.recBadge) { BadgeHide(); return; }
    RecNow r = RecState();
    ULONGLONG now = GetTickCount64();
    int mode = r.state == 2 ? (r.paused ? 3 : 2) : r.state == 1 ? 1 : 0;
    if (mode == 0 && g_recStoppedAt && now - g_recStoppedAt < 2500) mode = 4;
    if (mode == 0) { BadgeHide(); return; }
    BadgeEnsure();
    if (!g_badge) return;
    // text
    std::wstring big, small;
    bool hk = S.recHotkey && g_hotkeyOk;
    if (mode == 4) { big = L"STOPPED"; small = L"saved - " + U2W(g_recStoppedName); }
    else if (mode == 1) { big = L"REC"; small = L"waiting for " + U2W(r.name.empty() ? std::string("the game") : r.name) + L"..."; }
    else {
        int64_t secs = (int64_t)((now - r.since) / 1000);
        big = (mode == 3 ? L"PAUSED  " : L"REC  ") + U2W(FmtClock(secs));
        if (g_bdHover) small = L"click to stop";
        else if (secs < 12) small = hk ? U2W(RecHk()) + L" or click to stop" : std::wstring(L"click to stop");
    }
    if (g_bdHover && mode != 4 && small.empty()) small = L"click to stop";
    bool dotOn = mode == 4 || (now / 700) % 2 == 0;
    std::wstring key = std::to_wstring(mode) + big + L"|" + small + (dotOn ? L"1" : L"0") + (g_bdHover ? L"h" : L"");
    if (key != g_bdLastKey) { g_bdLastKey = key; BadgeRender(mode, big, small, dotOn); }
    if (!g_bdDC) return;
    // where: the screen the game (the window in front) is on - over the game, not just above the taskbar
    HWND fg = GetForegroundWindow();
    HMONITOR mon = MonitorFromWindow(fg && fg != g_badge ? fg : g_hwnd, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(mon, &mi);
    RECT wr{}; bool full = fg && GetWindowRect(fg, &wr) && wr.left <= mi.rcMonitor.left && wr.top <= mi.rcMonitor.top && wr.right >= mi.rcMonitor.right && wr.bottom >= mi.rcMonitor.bottom;
    RECT a = full ? mi.rcMonitor : mi.rcWork;
    int m = (int)(16 * g_dpiScale);
    int c = std::clamp(S.recBadgeCorner, 0, 3);              // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    int x = (c == 1 || c == 3) ? a.right - m - g_bdW : a.left + m;
    int y = c >= 2 ? a.bottom - m - g_bdH : a.top + m;
    POINT pt{x, y}, src{0, 0}; SIZE sz{g_bdW, g_bdH};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    HDC screen = GetDC(nullptr);
    UpdateLayeredWindow(g_badge, screen, &pt, &sz, g_bdDC, &src, 0, &bf, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
    if (!IsWindowVisible(g_badge)) ShowWindow(g_badge, SW_SHOWNOACTIVATE);
    static ULONGLONG lastTop = 0;
    if (now - lastTop > 1000) { SetWindowPos(g_badge, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER); lastTop = now; }
}

static LRESULT CALLBACK BadgeProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
        if (!g_bdHover) {
            g_bdHover = true; g_bdLastKey.clear();
            TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
            BadgeTick();
        }
        return 0;
    case WM_MOUSELEAVE: g_bdHover = false; g_bdLastKey.clear(); BadgeTick(); return 0;
    case WM_LBUTTONUP: {
        RecNow r = RecState();
        if (r.state != 0) RecStopNow();
        g_bdHover = false; g_bdLastKey.clear(); BadgeTick();
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

// ---- tray: a red dot icon and the time while recording
static HICON g_trayNormal = nullptr, g_trayRec = nullptr;
static HICON MakeRecIcon() {
    if (!g_gdipToken) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr); }
    int n = GetSystemMetrics(SM_CXSMICON); if (n < 16) n = 16;
    Gdiplus::Bitmap bmp(n, n, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));
        float d = n - 2.0f;
        Gdiplus::SolidBrush ring(Gdiplus::Color(255, 255, 255, 255)); g.FillEllipse(&ring, 1.0f, 1.0f, d, d);
        Gdiplus::SolidBrush red(Gdiplus::Color(255, 230, 50, 45)); g.FillEllipse(&red, 1.0f + n * 0.12f, 1.0f + n * 0.12f, d - n * 0.24f, d - n * 0.24f);
    }
    HICON h = nullptr; bmp.GetHICON(&h);
    return h;
}
static void TrayTick() {
    if (!g_nid.hWnd) return;
    if (!g_trayNormal) g_trayNormal = g_nid.hIcon;
    RecNow r = RecState();
    static int lastState = -1; static int64_t lastSec = -1;
    int64_t sec = r.state == 2 ? (int64_t)((GetTickCount64() - r.since) / 1000) : -1;
    if (r.state == lastState && sec == lastSec) return;
    lastState = r.state; lastSec = sec;
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_ICON | NIF_TIP;
    if (r.state != 0) {
        if (!g_trayRec) g_trayRec = MakeRecIcon();
        n.hIcon = g_trayRec ? g_trayRec : g_trayNormal;
        std::wstring t = r.state == 1 ? L"ANTI OCD - waiting to record " + U2W(r.name)
                                      : L"ANTI OCD - RECORDING " + U2W(r.name) + L" (" + U2W(FmtClock(sec)) + L")" + (r.paused ? L" - paused" : L"");
        t += L"\nRight-click to stop";
        wcsncpy_s(n.szTip, t.c_str(), _TRUNCATE);
    } else {
        n.hIcon = g_trayNormal;
        wcscpy_s(n.szTip, L"ANTI OCD - tracking playtime");
    }
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
