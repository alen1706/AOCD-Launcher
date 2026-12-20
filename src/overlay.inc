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
// The achievement popup as the built-in recorder draws it into the video (it records only the game's window)
static struct { std::mutex mx; std::vector<uint32_t> px; int w = 0, h = 0; float k = 0; int corner = 0, margin = 0; uint64_t serial = 0; bool on = false; } g_ovlRec;
static bool OvlForRecording(rec::OvlShot& o) {
    if (!S.recPopups) return false;
    std::lock_guard<std::mutex> lk(g_ovlRec.mx);
    if (!g_ovlRec.on || g_ovlRec.k <= 0) return false;
    if (o.serial != g_ovlRec.serial) { o.px = g_ovlRec.px; o.w = g_ovlRec.w; o.h = g_ovlRec.h; o.serial = g_ovlRec.serial; }
    o.k = g_ovlRec.k; o.corner = g_ovlRec.corner; o.margin = g_ovlRec.margin;
    return true;
}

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
// .wav through PlaySound, anything else Windows can play (.mp3, .wma, .m4a) through MCI
static bool PlaySoundFile(const std::wstring& f) {
    std::error_code ec;
    if (f.empty() || !fs::exists(f, ec)) return false;
    std::wstring ext = LowerW(fs::path(f).extension().wstring());
    if (ext == L".wav") return PlaySoundW(f.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT) != 0;
    mciSendStringW(L"close aocdsnd", nullptr, 0, nullptr);
    if (mciSendStringW((L"open \"" + f + L"\" type mpegvideo alias aocdsnd").c_str(), nullptr, 0, nullptr) != 0) return false;
    return mciSendStringW(L"play aocdsnd from 0", nullptr, 0, nullptr) == 0;
}
static std::wstring MascotSoundPath() {
    if (!S.mascotSound.empty()) return ExpandEnv(U2W(S.mascotSound));
    std::error_code ec;
    for (const wchar_t* n : {L"mascot.wav", L"mascot.mp3", L"mascot.m4a", L"mascot.wma"})
        if (fs::exists(DataDir() / n, ec)) return (DataDir() / n).wstring();
    return L"";
}
static void PlayChime() {
    if (!S.achSound) return;
    if (S.popupStyle >= 1 && PlaySoundFile(MascotSoundPath())) return;      // the character's voice
    if (!S.achSoundFile.empty() && PlaySoundFile(ExpandEnv(U2W(S.achSoundFile)))) return;     // your own sound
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

static void OvlDrawCard(Gdiplus::Graphics& gr, const OvlLook& L, float s);
static void OvlDrawMascot(Gdiplus::Graphics& gr, const OvlLook& L, float s);
static void OvlDrawDecorated(Gdiplus::Graphics& gr, const OvlLook& L, float s, int style);
static Gdiplus::Bitmap* MascotImage();
static void OvlRender() {
    float s = g_dpiScale;
    bool mascot = S.popupStyle == 1 && g_ovlCur.glyph == 0 && MascotImage();
    int deco = (S.popupStyle >= 2 && S.popupStyle <= 5 && g_ovlCur.glyph == 0) ? S.popupStyle - 2 : -1;   // 0 sticker .. 3 maid
    g_ovlW = (int)((deco >= 0 ? 500 : mascot ? 400 : 372) * s); g_ovlH = (int)((deco >= 0 ? 360 : mascot ? 296 : 92) * s);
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
    if (deco >= 0) OvlDrawDecorated(gr, L, s, deco);
    else if (mascot) OvlDrawMascot(gr, L, s);
    else OvlDrawCard(gr, L, s);
    gr.Flush(Gdiplus::FlushIntentionSync);
    if (GetEnvironmentVariableW(L"AOCD_DUMP_POPUP", nullptr, 0)) {      // debugging: the popup's pixels as a raw file
        FILE* f = _wfopen((DataDir() / L"popup_dump.raw").c_str(), L"wb");
        if (f) { int wh[2] = {g_ovlW, g_ovlH}; fwrite(wh, 4, 2, f); fwrite(g_ovlBits, 4, (size_t)g_ovlW * g_ovlH, f); fclose(f); }
    }
}

// The usual popup: a 372 x 92 card at the graphics origin
static void OvlDrawCard(Gdiplus::Graphics& gr, const OvlLook& L, float s) {
    float pad = 3 * s, W = 372 * s - pad * 2, H = 92 * s - pad * 2, R = std::max(0.5f, L.radius * s);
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
}


// ---- the decorated popups: Sticker, Manga panel, Dreamy pastel, Maid cafe ----
// Their fixed parts are pictures built into the exe (res/pop, 2x, on a 500 x 360 canvas): back (behind the character),
// card, cardtop (labels over the card), bubble, front (sparkles). The character, icon, title, game line and bubble
// text are drawn here. In a left corner the whole thing is mirrored - except the card, which just moves across.
static Gdiplus::Bitmap* PopRes(int id) {
    static std::map<int, std::unique_ptr<Gdiplus::Bitmap>> cache;
    auto it = cache.find(id); if (it != cache.end()) return it->second.get();
    std::unique_ptr<Gdiplus::Bitmap>& out = cache[id];
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
    if (!r) return nullptr;
    HGLOBAL h = LoadResource(nullptr, r); DWORD n = SizeofResource(nullptr, r); const void* d = h ? LockResource(h) : nullptr;
    if (!d || !n) return nullptr;
    IStream* st = SHCreateMemStream((const BYTE*)d, n);
    if (!st) return nullptr;
    std::unique_ptr<Gdiplus::Bitmap> b(Gdiplus::Bitmap::FromStream(st));
    if (b && b->GetLastStatus() == Gdiplus::Ok) {           // a copy that doesn't need the stream
        out.reset(new Gdiplus::Bitmap(b->GetWidth(), b->GetHeight(), PixelFormat32bppPARGB));
        Gdiplus::Graphics g(out.get()); g.DrawImage(b.get(), 0, 0, (INT)b->GetWidth(), (INT)b->GetHeight());
    }
    b.reset(); st->Release();
    return out.get();
}
static Gdiplus::FontFamily* PopFamily(const wchar_t* name) {
    static Gdiplus::PrivateFontCollection* pfc = nullptr;
    static std::map<std::wstring, std::unique_ptr<Gdiplus::FontFamily>> fams;
    if (!pfc) {
        pfc = new Gdiplus::PrivateFontCollection();
        for (int id = 3100; id <= 3106; id++) {
            HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), (LPCWSTR)RT_RCDATA);
            HGLOBAL h = r ? LoadResource(nullptr, r) : nullptr;
            if (h) pfc->AddMemoryFont(LockResource(h), SizeofResource(nullptr, r));
        }
        int n = pfc->GetFamilyCount();
        std::vector<Gdiplus::FontFamily> v(n); int got = 0; pfc->GetFamilies(n, v.data(), &got);
        for (int i = 0; i < got; i++) { WCHAR nm[LF_FACESIZE] = {}; v[i].GetFamilyName(nm); fams[nm].reset(v[i].Clone()); }
    }
    auto it = fams.find(name);
    return it == fams.end() ? nullptr : it->second.get();
}
struct PopFont { const wchar_t* fam; float size; Gdiplus::Color fill, stroke; float sw; float shx, shy; Gdiplus::Color shadow; };
// The built-in fonts only have Latin letters: anything else (Japanese, Cyrillic...) is drawn in Segoe UI
static bool PopLatin(const std::wstring& t) { for (wchar_t ch : t) if (ch > 0x24F && !(ch >= 0x2000 && ch < 0x2070) && ch != 0x2665) return false; return true; }
// Draw text with its baseline at y; anchor 0 left, 1 centre. Shrinks (to 70%) then shortens with ... to fit maxW.
static float PopText(Gdiplus::Graphics& gr, std::wstring t, float x, float y, const PopFont& f, int anchor, float maxW, float s, bool draw = true) {
    std::unique_ptr<Gdiplus::FontFamily> sys;
    Gdiplus::FontFamily* fam = PopLatin(t) ? PopFamily(f.fam) : nullptr;
    int style = Gdiplus::FontStyleRegular;
    if (!fam) { sys.reset(new Gdiplus::FontFamily(L"Segoe UI")); if (sys->GetLastStatus() != Gdiplus::Ok) sys.reset(Gdiplus::FontFamily::GenericSansSerif()->Clone()); fam = sys.get(); style = Gdiplus::FontStyleBold; }
    Gdiplus::StringFormat fmt(Gdiplus::StringFormat::GenericTypographic());
    fmt.SetFormatFlags(fmt.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap | Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
    float em = f.size * s;
    auto width = [&](const std::wstring& str, float e) {
        Gdiplus::GraphicsPath p; p.AddString(str.c_str(), -1, fam, style, e, Gdiplus::PointF(0, 0), &fmt);
        Gdiplus::RectF b; p.GetBounds(&b); return str.empty() ? 0.f : b.X + b.Width;
    };
    float w = width(t, em);
    if (maxW > 0) {
        while (w > maxW && em > f.size * s * 0.7f) { em *= 0.94f; w = width(t, em); }
        while (w > maxW && t.size() > 2) { t.pop_back(); while (!t.empty() && t.back() == L' ') t.pop_back(); w = width(t + L"\u2026", em); if (w <= maxW) { t += L"\u2026"; break; } }
    }
    if (!draw) return w;
    float asc = em * fam->GetCellAscent(style) / (float)fam->GetEmHeight(style);
    float ox = anchor == 1 ? x - w / 2 : x;
    Gdiplus::GraphicsPath path; path.AddString(t.c_str(), -1, fam, style, em, Gdiplus::PointF(ox, y - asc), &fmt);
    if (f.shadow.GetA()) {
        Gdiplus::Matrix m(1, 0, 0, 1, f.shx * s, f.shy * s);
        std::unique_ptr<Gdiplus::GraphicsPath> sp(path.Clone()); sp->Transform(&m);
        Gdiplus::SolidBrush sb(f.shadow);
        if (f.sw > 0) { Gdiplus::Pen pn(f.shadow, f.sw * s); pn.SetLineJoin(Gdiplus::LineJoinRound); gr.DrawPath(&pn, sp.get()); }
        gr.FillPath(&sb, sp.get());
    }
    if (f.sw > 0) { Gdiplus::Pen pn(f.stroke, f.sw * s); pn.SetLineJoin(Gdiplus::LineJoinRound); gr.DrawPath(&pn, &path); }
    Gdiplus::SolidBrush fb(f.fill); gr.FillPath(&fb, &path);
    return w;
}
// The character as a die-cut sticker: a white edge `outline` px wide around the picture (chamfer distance, soft edge)
static std::unique_ptr<Gdiplus::Bitmap> PopSticker(Gdiplus::Bitmap* src, int hPx, float outline) {
    int pad = (int)ceilf(outline) + 3;
    int ih = std::max(8, hPx - pad * 2), iw = std::max(8, (int)(ih * (float)src->GetWidth() / src->GetHeight()));
    int W = iw + pad * 2, H = ih + pad * 2;
    Gdiplus::Bitmap pic(W, H, PixelFormat32bppARGB);
    { Gdiplus::Graphics g(&pic); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic); g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
      g.DrawImage(src, Gdiplus::RectF((float)pad, (float)pad, (float)iw, (float)ih)); }
    std::unique_ptr<Gdiplus::Bitmap> out(new Gdiplus::Bitmap(W, H, PixelFormat32bppARGB));
    Gdiplus::BitmapData a{}, b{}; Gdiplus::Rect all(0, 0, W, H);
    if (outline > 0 && pic.LockBits(&all, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &a) == Gdiplus::Ok) {
        std::vector<int> d((size_t)W * H);
        const int INF = 1 << 28;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++)
            d[(size_t)y * W + x] = (((const uint32_t*)((const BYTE*)a.Scan0 + (size_t)y * a.Stride))[x] >> 24) > 40 ? 0 : INF;
        pic.UnlockBits(&a);
        auto at = [&](int x, int y) -> int& { return d[(size_t)y * W + x]; };
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {          // 3-4 chamfer, two passes
            int& v = at(x, y);
            if (x > 0) v = std::min(v, at(x - 1, y) + 3);
            if (y > 0) { v = std::min(v, at(x, y - 1) + 3); if (x > 0) v = std::min(v, at(x - 1, y - 1) + 4); if (x < W - 1) v = std::min(v, at(x + 1, y - 1) + 4); }
        }
        for (int y = H - 1; y >= 0; y--) for (int x = W - 1; x >= 0; x--) {
            int& v = at(x, y);
            if (x < W - 1) v = std::min(v, at(x + 1, y) + 3);
            if (y < H - 1) { v = std::min(v, at(x, y + 1) + 3); if (x < W - 1) v = std::min(v, at(x + 1, y + 1) + 4); if (x > 0) v = std::min(v, at(x - 1, y + 1) + 4); }
        }
        if (out->LockBits(&all, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &b) == Gdiplus::Ok) {
            for (int y = 0; y < H; y++) {
                uint32_t* row = (uint32_t*)((BYTE*)b.Scan0 + (size_t)y * b.Stride);
                for (int x = 0; x < W; x++) {
                    float dist = at(x, y) / 3.0f;
                    float al = std::clamp((outline + 0.8f - dist) / 1.4f, 0.0f, 1.0f);
                    row[x] = ((uint32_t)(al * 255) << 24) | 0xFFFFFF;
                }
            }
            out->UnlockBits(&b);
        }
    }
    Gdiplus::Graphics g(out.get()); g.DrawImage(&pic, 0, 0, W, H);
    return out;
}
struct PopStyle {
    float cardX, cardY, cardW, cardH;
    float remX, remY, remH, remRot, outline; Gdiplus::Color remShadow; float rshx, rshy;
    float iconX, iconY, iconSize, iconR, iconRot; bool iconRound;
    float tx, titleY, subY, titleMax;
    PopFont title, sub;
    float bubX, bubY, bubMax; PopFont bub; const wchar_t* say;
    Gdiplus::Color heart;            // dreamy: a heart between game and rarity
};
static const PopStyle& PopStyleFor(int i) {
    using C = Gdiplus::Color;
    static const PopStyle st[4] = {
        // Sticker
        {80, 232, 392, 108,  312, 142, 113, 5, 2.4f, C(90, 0, 0, 0), 2, 3,  106, 254, 64, 12, -6, false,
         192, 298, 320, 262,
         {L"AOCD Rounded Bold", 29, C(255, 90, 35, 70), C(255, 255, 255, 255), 5, 0, 0, C(0, 0, 0, 0)},
         {L"AOCD Rounded", 12.5f, C(255, 155, 92, 128), C(0, 0, 0, 0), 0, 0, 0, C(0, 0, 0, 0)},
         212, 138, 150, {L"AOCD Rounded Bold", 25, C(255, 255, 79, 154), C(0, 0, 0, 0), 0, 0, 0, C(0, 0, 0, 0)}, L"good job!!", C(0, 0, 0, 0)},
        // Manga panel
        {60, 240, 412, 104,  306, 148, 112, -3, 1.8f, C(0, 0, 0, 0), 0, 0,  78, 258, 66, 4, 0, false,
         160, 306, 328, 288,
         {L"AOCD Shout", 28, C(255, 23, 18, 26), C(255, 255, 255, 255), 6, 3, 3, C(255, 255, 62, 142)},
         {L"AOCD Soft Bold", 12.5f, C(255, 23, 18, 26), C(0, 0, 0, 0), 0, 0, 0, C(0, 0, 0, 0)},
         200, 170, 160, {L"AOCD Shout", 19, C(255, 23, 18, 26), C(0, 0, 0, 0), 0, 2, 2, C(255, 255, 62, 142)}, L"GOOD JOB!!", C(0, 0, 0, 0)},
        // Dreamy pastel
        {66, 246, 400, 96,  310, 155, 113, 2, 1.6f, C(90, 89, 51, 153), 0, 3,  82, 258, 72, 0, 0, true,
         172, 310, 331, 254,
         {L"AOCD Bubble Heavy", 32, C(255, 255, 255, 255), C(255, 106, 79, 184), 4.2f, 0, 3, C(153, 142, 107, 224)},
         {L"AOCD Bubble Bold", 12.5f, C(255, 75, 58, 140), C(0, 0, 0, 0), 0, 0, 0, C(0, 0, 0, 0)},
         219, 187, 112, {L"AOCD Bubble Heavy", 21, C(255, 106, 79, 184), C(0, 0, 0, 0), 0, 0, 0, C(0, 0, 0, 0)}, L"good job~", C(255, 255, 127, 191)},
        // Maid cafe
        {72, 238, 398, 104,  312, 148, 112, 3, 1.6f, C(90, 0, 0, 0), 0, 3,  94, 256, 68, 0, 0, true,
         180, 304, 326, 266,
         {L"AOCD Soft Bold", 27, C(255, 43, 58, 103), C(0, 0, 0, 0), 0, 0, 0, C(0, 0, 0, 0)},
         {L"AOCD Soft Bold", 12.5f, C(255, 86, 100, 143), C(0, 0, 0, 0), 0, 0, 0, C(0, 0, 0, 0)},
         205, 182, 150, {L"AOCD Script", 20, C(255, 255, 255, 255), C(0, 0, 0, 0), 0, 0, 2, C(255, 43, 58, 103)}, L"Good job!", C(0, 0, 0, 0)},
    };
    return st[std::clamp(i, 0, 3)];
}
static void PopHeart(Gdiplus::Graphics& gr, float cx, float cy, float sz, Gdiplus::Color col) {
    Gdiplus::GraphicsPath p;
    p.AddBezier(cx, cy + sz * .9f, cx - sz * 1.3f, cy + sz * .05f, cx - sz * .75f, cy - sz * 1.05f, cx, cy - sz * .35f);
    p.AddBezier(cx, cy - sz * .35f, cx + sz * .75f, cy - sz * 1.05f, cx + sz * 1.3f, cy + sz * .05f, cx, cy + sz * .9f);
    p.CloseFigure(); Gdiplus::SolidBrush b(col); gr.FillPath(&b, &p);
}
static void OvlDrawDecorated(Gdiplus::Graphics& gr, const OvlLook& L, float s, int style) {
    const PopStyle& P = PopStyleFor(style);
    const float CW = 500;
    int corner = std::clamp(S.popupCorner, 0, 3);
    bool left = corner == 1 || corner == 3;
    gr.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
    Gdiplus::RectF full(0, 0, CW * s, 360 * s);
    auto layer = [&](int part) { if (Gdiplus::Bitmap* b = PopRes(3000 + style * 10 + part)) gr.DrawImage(b, full); };
    auto mirror = [&](bool on) {
        if (on) { Gdiplus::Matrix m(-1, 0, 0, 1, CW * s, 0); gr.SetTransform(&m); } else gr.ResetTransform();
    };
    // behind her
    mirror(left); layer(0);
    // her
    if (Gdiplus::Bitmap* img = MascotImage()) {
        int hPx = (int)(P.remH * s);
        auto stk = PopSticker(img, hPx, P.outline * s);
        float w = (float)stk->GetWidth(), h = (float)stk->GetHeight();
        if (w > 270 * s) { h *= 270 * s / w; w = 270 * s; }
        float cx = P.remX * s + w / 2, cy = P.remY * s + h / 2;
        bool selfFlip = left && !S.mascotFlip;          // she keeps facing her own way
        auto put = [&](float dx, float dy, Gdiplus::ImageAttributes* ia) {
            Gdiplus::Matrix m; gr.GetTransform(&m);
            gr.TranslateTransform(cx + dx, cy + dy); gr.RotateTransform(P.remRot);
            if (selfFlip) gr.ScaleTransform(-1, 1);
            gr.DrawImage(stk.get(), Gdiplus::RectF(-w / 2, -h / 2, w, h), 0, 0, (float)stk->GetWidth(), (float)stk->GetHeight(), Gdiplus::UnitPixel, ia);
            gr.SetTransform(&m);
        };
        if (P.remShadow.GetA()) {
            Gdiplus::ColorMatrix cm = {{{0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}, {0, 0, 0, 0, 0}, {0, 0, 0, P.remShadow.GetA() / 255.f, 0},
                                        {P.remShadow.GetR() / 255.f, P.remShadow.GetG() / 255.f, P.remShadow.GetB() / 255.f, 0, 1}}};
            Gdiplus::ImageAttributes ia; ia.SetColorMatrix(&cm);
            put(P.rshx * s, P.rshy * s, &ia);
        }
        put(0, 0, nullptr);
    }
    mirror(false);
    // the card - not mirrored, just moved to the other side
    float dx = left ? (CW - 2 * P.cardX - P.cardW) * s : 0;
    gr.TranslateTransform(dx, 0);
    layer(1);
    {   // the icon
        float isz = P.iconSize * s, ix = P.iconX * s, iy = P.iconY * s;
        Gdiplus::Matrix keep; gr.GetTransform(&keep);
        gr.TranslateTransform(ix + isz / 2, iy + isz / 2); gr.RotateTransform(P.iconRot);
        Gdiplus::GraphicsPath clip;
        if (P.iconRound) clip.AddEllipse(-isz / 2, -isz / 2, isz, isz);
        else { float r = std::max(1.f, P.iconR * s), d = r * 2, x0 = -isz / 2, y0 = -isz / 2;
               clip.AddArc(x0, y0, d, d, 180, 90); clip.AddArc(x0 + isz - d, y0, d, d, 270, 90);
               clip.AddArc(x0 + isz - d, y0 + isz - d, d, d, 0, 90); clip.AddArc(x0, y0 + isz - d, d, d, 90, 90); clip.CloseFigure(); }
        std::error_code ec; bool drew = false;
        if (!g_ovlCur.icon.empty() && fs::exists(g_ovlCur.icon, ec)) {
            Gdiplus::Bitmap img(g_ovlCur.icon.c_str());
            if (img.GetLastStatus() == Gdiplus::Ok && img.GetWidth() > 0) {
                gr.SetClip(&clip); gr.DrawImage(&img, Gdiplus::RectF(-isz / 2, -isz / 2, isz, isz)); gr.ResetClip(); drew = true;
            }
        }
        if (!drew) {
            Gdiplus::SolidBrush ab(P.title.fill.GetValue() == Gdiplus::Color(255, 255, 255, 255).GetValue() ? P.title.stroke : P.title.fill); gr.FillPath(&ab, &clip);
            Gdiplus::PointF pts[10];
            for (int i = 0; i < 10; i++) { float a = -3.14159f / 2 + i * 3.14159f / 5, r = (i % 2 ? 0.17f : 0.36f) * isz; pts[i] = {cosf(a) * r, sinf(a) * r}; }
            Gdiplus::SolidBrush wb(Gdiplus::Color(240, 255, 255, 255)); gr.FillPolygon(&wb, pts, 10);
        }
        gr.SetTransform(&keep);
    }
    layer(2);
    // title + game line
    PopText(gr, g_ovlCur.title, P.tx * s, P.titleY * s, P.title, 0, P.titleMax * s, s);
    std::wstring sub = g_ovlCur.sub;
    float subMax = (P.cardX + P.cardW - 22 - P.tx) * s;
    size_t dot = sub.find(L'\u00B7');
    if (P.heart.GetA() && dot != std::wstring::npos) {
        auto trim = [](std::wstring t) { size_t a = t.find_first_not_of(L' '), b = t.find_last_not_of(L' '); return a == std::wstring::npos ? std::wstring() : t.substr(a, b - a + 1); };
        std::wstring g1 = trim(sub.substr(0, dot)), g2 = trim(sub.substr(dot + 1));
        float w2 = PopText(gr, g2, 0, 0, P.sub, 0, 0, s, false);
        float w1 = PopText(gr, g1, P.tx * s, P.subY * s, P.sub, 0, std::max(40 * s, subMax - w2 - 22 * s), s);
        PopHeart(gr, P.tx * s + w1 + 11 * s, P.subY * s - 5 * s, 4.5f * s, P.heart);
        PopText(gr, g2, P.tx * s + w1 + 22 * s, P.subY * s, P.sub, 0, 0, s);
    } else PopText(gr, sub, P.tx * s, P.subY * s, P.sub, 0, subMax, s);
    gr.ResetTransform();
    // speech bubble and what she says
    mirror(left); layer(3); mirror(false);
    {   // writing that belongs to the bubble: moved across with it, never mirrored
        float tdx = left ? (CW - 2 * P.bubX) * s : 0;
        gr.TranslateTransform(tdx, 0); layer(5); gr.ResetTransform();
    }
    std::string said = S.mascotText;
    std::wstring say = (said.empty() || said == "Good job!") ? std::wstring(P.say) : U2W(said);
    float bx = left ? (CW - P.bubX) * s : P.bubX * s;
    PopText(gr, say, bx, P.bubY * s, P.bub, 1, P.bubMax * s, s);
    // sparkles on top
    mirror(left); layer(4); mirror(false);
}

// ---- the character popup: your picture in the corner, a speech bubble, the achievement card in front
static fs::path MascotPath() {
    if (!S.mascotImage.empty()) return fs::path(ExpandEnv(U2W(S.mascotImage)));
    return DataDir() / L"mascot.png";                       // drop a picture here and it's used
}
static Gdiplus::Bitmap* MascotImage() {
    static std::unique_ptr<Gdiplus::Bitmap> img; static std::wstring forPath; static int64_t forTime = -1;
    if (!g_gdipToken) { Gdiplus::GdiplusStartupInput in; Gdiplus::GdiplusStartup(&g_gdipToken, &in, nullptr); }
    fs::path p = MascotPath(); std::error_code ec;
    if (!fs::exists(p, ec)) { img.reset(); forPath.clear(); return nullptr; }
    int64_t t = FileWriteUnix(p);
    if (p.wstring() != forPath || t != forTime) {
        forPath = p.wstring(); forTime = t;
        // a copy in memory, so the file isn't kept locked
        std::string bytes; img.reset();
        if (ReadWholeShared(p, bytes, 32ull << 20)) {
            IStream* st = SHCreateMemStream((const BYTE*)bytes.data(), (UINT)bytes.size());
            if (st) { auto* b = Gdiplus::Bitmap::FromStream(st); st->Release();
                if (b && b->GetLastStatus() == Gdiplus::Ok && b->GetWidth() > 0) img.reset(b); else delete b; }
        }
    }
    return img.get();
}
static void OvlDrawMascot(Gdiplus::Graphics& gr, const OvlLook& L, float s) {
    Gdiplus::Bitmap* img = MascotImage();
    float W = (float)g_ovlW, H = (float)g_ovlH, cardW = 372 * s, cardH = 92 * s;
    int corner = std::clamp(S.popupCorner, 0, 3);
    bool right = corner == 0 || corner == 2;
    bool flip = !right && S.mascotFlip;                     // on the left side she faces the screen too
    // the picture: stands behind the card, its bottom edge hidden by it
    float gh = 228 * s, gw = gh * img->GetWidth() / (float)img->GetHeight();
    if (gw > 260 * s) { gw = 260 * s; gh = gw * img->GetHeight() / (float)img->GetWidth(); }
    float gx = right ? W - gw - 6 * s : 6 * s, gy = H - cardH + 40 * s - gh;
    if (flip) {
        Gdiplus::Matrix m(-1, 0, 0, 1, gx * 2 + gw, 0); gr.SetTransform(&m);
        gr.DrawImage(img, Gdiplus::RectF(gx, gy, gw, gh));
        gr.ResetTransform();
    } else gr.DrawImage(img, Gdiplus::RectF(gx, gy, gw, gh));
    // speech bubble beside her head
    std::wstring say = U2W(S.mascotText.empty() ? std::string("Good job!") : S.mascotText);
    Gdiplus::FontFamily ff(L"Segoe UI Black");
    Gdiplus::FontFamily ff2(L"Segoe UI");
    Gdiplus::FontFamily* fam = ff.GetLastStatus() == Gdiplus::Ok ? &ff : (ff2.GetLastStatus() == Gdiplus::Ok ? &ff2 : nullptr);
    std::unique_ptr<Gdiplus::FontFamily> fallback;
    if (!fam) { fallback.reset(Gdiplus::FontFamily::GenericSansSerif()->Clone()); fam = fallback.get(); }
    Gdiplus::Font fSay(fam, 22 * s, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::RectF meas; gr.MeasureString(say.c_str(), -1, &fSay, Gdiplus::PointF(0, 0), &meas);
    float bw = std::min(meas.Width + 30 * s, W - gw - 30 * s), bh = 50 * s;
    float bx = right ? gx - bw + 6 * s : gx + gw - 6 * s, by = gy + 30 * s;
    bx = std::clamp(bx, 4 * s, W - bw - 4 * s);
    Gdiplus::GraphicsPath bub;
    { float r = 18 * s, d = r * 2;
      bub.AddArc(bx, by, d, d, 180, 90); bub.AddArc(bx + bw - d, by, d, d, 270, 90);
      bub.AddArc(bx + bw - d, by + bh - d, d, d, 0, 90); bub.AddArc(bx, by + bh - d, d, d, 90, 90); bub.CloseFigure(); }
    float tipX = right ? bx + bw + 16 * s : bx - 16 * s, baseX = right ? bx + bw - 4 * s : bx + 4 * s;
    Gdiplus::PointF tail[3] = {{baseX, by + bh * 0.38f}, {tipX, by + bh * 0.80f}, {baseX, by + bh * 0.72f}};
    Gdiplus::GraphicsPath tp; tp.AddPolygon(tail, 3);
    Gdiplus::SolidBrush shadow(Gdiplus::Color(60, 0, 0, 0));
    gr.TranslateTransform(0, 3 * s); gr.FillPath(&shadow, &bub); gr.FillPath(&shadow, &tp); gr.ResetTransform();
    Gdiplus::SolidBrush white(Gdiplus::Color(250, 255, 255, 255));
    gr.FillPath(&white, &bub); gr.FillPath(&white, &tp);
    Gdiplus::Pen edge(L.accent, 2.5f * s); edge.SetLineJoin(Gdiplus::LineJoinRound);
    gr.DrawPath(&edge, &bub);
    gr.DrawLine(&edge, tail[0], tail[1]); gr.DrawLine(&edge, tail[1], tail[2]);
    Gdiplus::SolidBrush covr(Gdiplus::Color(250, 255, 255, 255));
    gr.FillRectangle(&covr, std::min(tail[0].X, tail[2].X) - (right ? 2.5f * s : 0), tail[0].Y + 1.5f * s, 3.5f * s, tail[2].Y - tail[0].Y - 3 * s);
    Gdiplus::StringFormat cf; cf.SetAlignment(Gdiplus::StringAlignmentCenter); cf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
    cf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter); cf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::SolidBrush ink(Gdiplus::Color(255, 40, 32, 48));
    gr.DrawString(say.c_str(), -1, &fSay, Gdiplus::RectF(bx, by, bw, bh), &cf, &ink);
    // the achievement, in front
    gr.TranslateTransform(right ? W - cardW : 0, H - cardH);
    OvlDrawCard(gr, L, s);
    gr.ResetTransform();
}

static void OvlNext() {
    if (g_ovlQ.empty()) {
        { std::lock_guard<std::mutex> lk(g_ovlRec.mx); g_ovlRec.on = false; g_ovlRec.k = 0; }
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
    {   // only achievements go into recordings - not "recording started" and the like
        std::lock_guard<std::mutex> lk(g_ovlRec.mx);
        g_ovlRec.on = g_ovlCur.glyph == 0 && g_ovlBits && g_ovlDC;
        if (g_ovlRec.on) { g_ovlRec.w = g_ovlW; g_ovlRec.h = g_ovlH; g_ovlRec.px.assign((const uint32_t*)g_ovlBits, (const uint32_t*)g_ovlBits + (size_t)g_ovlW * g_ovlH); g_ovlRec.serial++; }
        g_ovlRec.k = 0; g_ovlRec.corner = std::clamp(S.popupCorner, 0, 3); g_ovlRec.margin = (int)(22 * g_dpiScale);
    }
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
    { std::lock_guard<std::mutex> lk(g_ovlRec.mx); g_ovlRec.k = k; }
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
