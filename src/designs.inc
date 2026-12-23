// =========================================================================== GAME DESIGNS (beta)
// Open a game and ANTI OCD turns into that game: its own typefaces, buttons that behave like that game's
// menus, a background effect, and its colours. Well-known series get a design of their own (found from the
// game's name); everything else gets one from what kind of game it is, coloured from its art.
// (included from main.cpp before BuildStyle; the colours glide in TickAccent)

// typefaces bundled in the exe (open-licence, see THIRD_PARTY_NOTICES) - 1/2: Tahoma from Windows
enum {
    DF_USER = 0, DF_TAHOMA = 1, DF_TAHOMA_B = 2,
    DF_BOOK = 3200, DF_BOOK_SEMI, DF_CLASSIC, DF_COMIC, DF_COND, DF_COND_SEMI, DF_GARAMOND, DF_GARAMOND_B,
    DF_GEO, DF_GEO_LIGHT, DF_GEO_SEMI, DF_GOTHIC, DF_GOTHIC_SEMI, DF_GROTESK, DF_GROTESK_SEMI, DF_HEAVY,
    DF_OLD, DF_OLD_SEMI, DF_PIXEL, DF_POSTER, DF_ROMAN, DF_SQUARE, DF_TECH, DF_TECH_B, DF_TECH_SEMI, DF_TERMINAL, DF_WESTERN
};
// how buttons are drawn
enum { DB_NONE, DB_HORROR, DB_SOULS, DB_HERO, DB_BATTLE, DB_AGENT, DB_VGUI, DB_DOOM, DB_COMIC, DB_WESTERN,
       DB_BLOCKS, DB_CRYSTAL, DB_FACTORY, DB_PIXEL, DB_SPY, DB_INK, DB_HUD };
// what's drawn behind everything
enum { FX_NONE, FX_HORROR, FX_SOULS, FX_HERO, FX_BATTLE, FX_AGENT, FX_DOOM, FX_COMIC, FX_WESTERN, FX_BLOCKS,
       FX_CRYSTAL, FX_FACTORY, FX_PIXEL, FX_SPY, FX_INK, FX_GRID };

struct Design {
    const char* name;
    int fBody, fBold, fDisplay;          // typefaces (DF_USER = yours)
    float bodyK, displayK;               // size factors: text stays 1.0 (so nothing moves when the design changes), titles may differ
    bool upper; float spacing, slant;    // buttons: CAPITALS, letter spacing (px), italic slant
    int btn, fx;
    bool fixedPal; float pal[6][3];      // accent, bg, panel, panel2, text, dim (else from the game's art)
    float round, border;                 // corners and frame lines of inputs, menus, panels
    bool shadow;                         // text shadow on buttons
};
#define C3(r, g, b) {r / 255.f, g / 255.f, b / 255.f}
static const Design kDesigns[] = {
    {"Your own"},
    {"Survival horror", DF_GROTESK, DF_GROTESK_SEMI, DF_GARAMOND_B, 1.0f, 1.05f, true, 1.6f, 0, DB_HORROR, FX_HORROR,
        true, {C3(200, 24, 32), C3(11, 11, 12), C3(18, 17, 18), C3(28, 26, 27), C3(232, 226, 218), C3(140, 132, 126)}, 0, 1, false},
    {"Dark fantasy", DF_OLD, DF_OLD_SEMI, DF_ROMAN, 1.0f, 0.9f, true, 1.2f, 0, DB_SOULS, FX_SOULS,
        false, {}, 0, 1, false},
    {"Web-slinger", DF_GROTESK, DF_COND_SEMI, DF_POSTER, 1.0f, 1.15f, true, 1.0f, 0, DB_HERO, FX_HERO,
        true, {C3(230, 34, 52), C3(9, 14, 28), C3(14, 21, 40), C3(22, 31, 56), C3(244, 246, 250), C3(146, 158, 184)}, 0, 1, false},
    {"Battle royale", DF_GROTESK, DF_GROTESK_SEMI, DF_HEAVY, 1.0f, 1.0f, true, 0.6f, 0.20f, DB_BATTLE, FX_BATTLE,
        true, {C3(255, 216, 52), C3(8, 26, 72), C3(12, 38, 96), C3(20, 54, 128), C3(255, 255, 255), C3(168, 192, 236)}, 6, 0, false},
    {"Agent", DF_GROTESK, DF_GOTHIC, DF_GOTHIC_SEMI, 1.0f, 1.1f, true, 2.2f, 0, DB_AGENT, FX_AGENT,
        true, {C3(255, 70, 85), C3(15, 25, 35), C3(21, 33, 45), C3(31, 45, 58), C3(236, 232, 225), C3(140, 152, 162)}, 0, 1, false},
    {"Classic shooter", DF_TAHOMA, DF_TAHOMA_B, DF_TAHOMA_B, 1.0f, 0.8f, false, 0, 0, DB_VGUI, FX_NONE,
        true, {C3(196, 181, 80), C3(76, 88, 68), C3(62, 70, 55), C3(90, 102, 80), C3(218, 224, 210), C3(160, 168, 150)}, 0, 1, false},
    {"Hellfire", DF_GROTESK, DF_GOTHIC_SEMI, DF_SQUARE, 1.0f, 1.0f, true, 1.6f, 0, DB_DOOM, FX_DOOM,
        true, {C3(255, 92, 26), C3(13, 9, 8), C3(21, 13, 11), C3(34, 21, 16), C3(242, 230, 218), C3(160, 132, 118)}, 0, 1, false},
    {"Comic book", DF_GROTESK_SEMI, DF_COMIC, DF_COMIC, 1.0f, 1.1f, true, 1.0f, 0.14f, DB_COMIC, FX_COMIC,
        true, {C3(255, 210, 26), C3(15, 15, 22), C3(24, 24, 34), C3(38, 38, 52), C3(255, 255, 255), C3(170, 170, 188)}, 0, 2, false},
    {"Frontier", DF_BOOK, DF_BOOK_SEMI, DF_WESTERN, 1.0f, 0.95f, false, 0.6f, 0, DB_WESTERN, FX_WESTERN,
        true, {C3(180, 32, 26), C3(19, 15, 12), C3(28, 23, 19), C3(41, 33, 26), C3(238, 228, 206), C3(162, 148, 128)}, 0, 1, false},
    {"Blocks", DF_TERMINAL, DF_TERMINAL, DF_PIXEL, 1.0f, 0.55f, false, 0, 0, DB_BLOCKS, FX_BLOCKS,
        true, {C3(128, 204, 84), C3(38, 30, 23), C3(48, 38, 29), C3(64, 52, 40), C3(255, 255, 255), C3(178, 178, 178)}, 0, 2, true},
    {"Crystal", DF_CLASSIC, DF_CLASSIC, DF_CLASSIC, 1.0f, 1.0f, false, 0.5f, 0, DB_CRYSTAL, FX_CRYSTAL,
        true, {C3(140, 192, 255), C3(6, 12, 36), C3(12, 20, 58), C3(26, 40, 104), C3(255, 255, 255), C3(180, 194, 230)}, 6, 1, true},
    {"Factory", DF_TECH, DF_TECH_SEMI, DF_TECH_B, 1.0f, 1.0f, false, 0, 0, DB_FACTORY, FX_FACTORY,
        true, {C3(255, 166, 38), C3(36, 36, 35), C3(49, 48, 46), C3(62, 61, 58), C3(238, 232, 224), C3(160, 156, 148)}, 0, 1, false},
    {"Arcade pixels", DF_TERMINAL, DF_TERMINAL, DF_PIXEL, 1.0f, 0.55f, true, 0.5f, 0, DB_PIXEL, FX_PIXEL,
        false, {}, 0, 2, true},
    {"Secret agent", DF_GEO, DF_GEO_SEMI, DF_GEO_LIGHT, 1.0f, 1.0f, true, 2.8f, 0, DB_SPY, FX_SPY,
        true, {C3(212, 176, 98), C3(8, 8, 9), C3(15, 15, 16), C3(25, 25, 27), C3(242, 240, 234), C3(152, 150, 142)}, 0, 1, false},
    {"Ink and blade", DF_BOOK, DF_BOOK_SEMI, DF_GARAMOND_B, 1.0f, 1.1f, false, 0.8f, 0, DB_INK, FX_INK,
        true, {C3(204, 30, 30), C3(15, 15, 15), C3(23, 23, 23), C3(34, 34, 33), C3(236, 230, 220), C3(150, 144, 136)}, 0, 1, false},
    {"Sci-fi HUD", DF_TECH, DF_TECH_SEMI, DF_TECH_B, 1.0f, 1.0f, true, 1.4f, 0, DB_HUD, FX_GRID,
        false, {}, 0, 1, false},
};
#undef C3
static const int kDesignCount = (int)(sizeof(kDesigns) / sizeof(kDesigns[0]));
enum { DS_HORROR = 1, DS_SOULS, DS_HERO, DS_BATTLE, DS_AGENT, DS_VGUI, DS_DOOM, DS_COMIC, DS_WESTERN, DS_BLOCKS,
       DS_CRYSTAL, DS_FACTORY, DS_PIXEL, DS_SPY, DS_INK, DS_HUD };

static int  g_design = 0;              // the design showing now (0 = yours)

// Which design a game gets by itself: its series first, then what kind of game it is.
static int AutoDesign(const Game& g, bool* fromArt) {
    std::string n = LowerU(g.name);
    auto in = [&](std::initializer_list<const char*> w) { for (auto x : w) if (n.find(x) != std::string::npos) return true; return false; };
    *fromArt = false;
    if (in({"resident evil", "biohazard", "silent hill", "outlast", "7 days to die", "evil within", "dead space", "alan wake", "the callisto"})) return DS_HORROR;
    if (in({"spider-man", "spiderman", "spider man"})) return DS_HERO;
    if (in({"elden ring", "dark souls", "bloodborne", "sekiro", "lies of p", "witchfire", "lords of the fallen", "demon's souls", "nioh", "the first berserker"})) return DS_SOULS;
    if (in({"fortnite"})) return DS_BATTLE;
    if (in({"valorant"})) return DS_AGENT;
    if (in({"counter strike", "counter-strike", "half-life", "half life", "condition zero"})) return DS_VGUI;
    if (in({"doom", "quake", "wolfenstein", "heretic"})) return DS_DOOM;
    if (in({"marvel", "batman", "suicide squad"})) return DS_COMIC;
    if (in({"red dead", "western", "call of juarez", "hunt: showdown"})) return DS_WESTERN;
    if (in({"minecraft"})) return DS_BLOCKS;
    if (in({"final fantasy", "dragon quest", "kingdom hearts", "octopath"})) return DS_CRYSTAL;
    if (in({"factorio", "satisfactory", "dyson sphere", "shapez"})) return DS_FACTORY;
    if (in({"gravity circuit", "celeste", "shovel knight", "terraria", "undertale", "stardew", "dead cells", "blasphemous"})) return DS_PIXEL;
    if (in({"007", "james bond", "hitman"})) return DS_SPY;
    if (in({"phantom blade", "ghost of tsushima", "black myth", "wo long", "sifu"})) return DS_INK;
    // not a series it knows: by kind of game, in the game's own colours
    *fromArt = true;
    std::string k;
    for (auto& x : g.genres) k += " " + x;
    if (g.meta.is_object()) for (const char* f : {"themes", "genres"}) if (g.meta.contains(f) && g.meta[f].is_string()) k += " " + g.meta[f].get<std::string>();
    k = LowerU(k);
    auto has = [&](std::initializer_list<const char*> w) { for (auto x : w) if (k.find(x) != std::string::npos) return true; return false; };
    if (has({"horror"})) return DS_HORROR;
    if (has({"souls", "hack and slash"}) || (has({"fantasy"}) && has({"rpg", "role-playing"}))) return DS_SOULS;
    if (has({"platform", "arcade", "pixel"})) return DS_PIXEL;
    if (has({"western"})) return DS_WESTERN;
    if (has({"stealth", "spy"})) return DS_SPY;
    if (has({"science fiction", "sci-fi"})) return DS_HUD;
    if (has({"shooter", "warfare", "tactical"})) return DS_AGENT;
    if (has({"fantasy"})) return DS_SOULS;
    return DS_HUD;
}

// ---------------------------------------------------------------- text helpers for the designs
static std::string DesignUpper(const char* s, const char* e) {      // CAPITALS for Latin letters (UTF-8 in, UTF-8 out)
    std::string o;
    while (s < e && *s) {
        unsigned int c = 0; int n = ImTextCharFromUtf8(&c, s, e);
        if (n <= 0) break;
        if (c < 0x250) c = (unsigned int)towupper((wint_t)c);
        char buf[5] = {}; ImTextCharToUtf8(buf, c);
        o.append(buf); s += n;
    }
    return o;
}
// ImGui asks this before sizing a button: CAPITALS + letter spacing. Returns 1 when it changed the label.
extern int (*GImButtonLabelHook)(const char*, char*, int, float*);
static int DesignButtonLabel(const char* label, char* out, int outSz, float* extraW) {
    const Design& D = kDesigns[g_design];
    if (!g_design || (!D.upper && D.spacing <= 0)) return 0;
    const char* end = label; while (*end && !(end[0] == '#' && end[1] == '#')) end++;
    std::string vis = D.upper ? DesignUpper(label, end) : std::string(label, end);
    int cps = 0; for (const char* p = vis.c_str(); *p;) { unsigned int c; int n = ImTextCharFromUtf8(&c, p, nullptr); if (n <= 0) break; p += n; cps++; }
    *extraW = cps > 1 ? Sc(D.spacing) * (cps - 1) + (D.slant > 0 ? ImGui::GetFontSize() * D.slant * 0.5f : 0) : 0;
    std::string full = vis + end;                                     // keep the hidden "##id" part
    if ((int)full.size() >= outSz) return 0;
    memcpy(out, full.c_str(), full.size() + 1);
    return 1;
}
// Text with letter spacing, an optional slant and shadow, in the current font
static void DesignText(ImDrawList* dl, ImVec2 pos, ImU32 col, const char* t, float spacing, float slant, ImU32 shadow = 0, ImVec2 shOff = ImVec2(0, 0)) {
    const char* te = t; while (*te && !(te[0] == '#' && te[1] == '#')) te++;
    ImFont* f = ImGui::GetFont(); float sz = ImGui::GetFontSize(), k = sz / f->FontSize;
    auto run = [&](ImVec2 p0, ImU32 c) {
        int v0 = dl->VtxBuffer.Size;
        if (spacing <= 0) dl->AddText(f, sz, p0, c, t, te);
        else {
            float x = p0.x;
            for (const char* p = t; p < te;) {
                unsigned int cp; int n = ImTextCharFromUtf8(&cp, p, te); if (n <= 0) break;
                dl->AddText(f, sz, ImVec2(x, p0.y), c, p, p + n);
                x += f->GetCharAdvance((ImWchar)cp) * k + spacing; p += n;
            }
        }
        if (slant != 0) { float base = p0.y + sz * 0.78f; for (int i = v0; i < dl->VtxBuffer.Size; i++) dl->VtxBuffer[i].pos.x += (base - dl->VtxBuffer[i].pos.y) * slant; }
    };
    if (shadow) run(ImVec2(pos.x + shOff.x, pos.y + shOff.y), shadow);
    run(pos, col);
}
static ImU32 WithAlpha(ImVec4 c, float a) { c.w *= a * ImGui::GetStyle().Alpha; return ImGui::ColorConvertFloat4ToU32(c); }
// a rough brush stroke behind a word (seeded by the label, so it doesn't wobble)
static void BrushStroke(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, uint32_t seed) {
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
    float h = b.y - a.y, w = b.x - a.x;
    for (int i = 0; i < 7; i++) {
        float y0 = a.y + h * (0.12f + rnd() * 0.15f), y1 = b.y - h * (0.10f + rnd() * 0.15f);
        float x0 = a.x - w * 0.03f + rnd() * w * 0.06f, x1 = b.x + w * 0.03f - rnd() * w * 0.08f;
        float sk = (rnd() - 0.5f) * h * 0.5f;
        dl->AddQuadFilled(ImVec2(x0 + sk, y0), ImVec2(x1 + sk * 0.5f, y0 + (rnd() - 0.5f) * h * 0.2f), ImVec2(x1 - sk, y1), ImVec2(x0 - sk * 0.5f, y1 + (rnd() - 0.5f) * h * 0.2f), col);
    }
    for (int i = 0; i < 5; i++) dl->AddCircleFilled(ImVec2(b.x + (rnd() * 0.45f - 0.2f) * h, a.y + rnd() * h), h * (0.03f + rnd() * 0.05f), col);   // splatter (not onto the next button)
}

// ---------------------------------------------------------------- buttons (ImGui calls this for every button)
// returns 0 = draw the usual button, 2 = drawn here (frame and text)
extern int (*GImButtonFrameHook)(ImDrawList*, ImVec2, ImVec2, ImU32, bool, bool, float, const char*, ImVec2);
static int DesignButton(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, bool hov, bool held, float, const char* text, ImVec2 tsz) {
    if (!g_design) return 0;
    const Design& D = kDesigns[g_design];
    ImGuiStyle& gs = ImGui::GetStyle();
    ImVec4 btn = ImGui::GetStyleColorVec4(ImGuiCol_Button);
    if (btn.w < 0.05f && (gs.FrameBorderSize <= 0 || ImGui::GetStyleColorVec4(ImGuiCol_Border).w < 0.05f)) return 0;   // see-through "link" buttons
    ImVec4 ac = V4(S.accent), tx = ImGui::GetStyleColorVec4(ImGuiCol_Text), bg = V4(S.bg), p2 = V4(S.panel2);
    float bh, bs, bv; ImGui::ColorConvertRGBtoHSV(btn.x, btn.y, btn.z, bh, bs, bv);
    bool primary = fabsf(btn.x - ac.x) + fabsf(btn.y - ac.y) + fabsf(btn.z - ac.z) < 0.2f && btn.w > 0.5f;   // AccentButton (Play, Done...)
    bool special = !primary && bs > 0.45f && bv > 0.35f && btn.w > 0.5f;                                      // a red "Deleted" etc.
    ImVec4 own = ImGui::ColorConvertU32ToFloat4(col);
    float h = b.y - a.y, w = b.x - a.x, t1 = std::max(1.0f, Sc(1));
    bool small = h < Sc(24);
    float al = gs.Alpha;
    // where the text goes (as ImGui would put it)
    ImVec2 pad = gs.FramePadding;
    float sp = Sc(D.spacing), sl = D.slant;
    {   // a button of fixed width: squeeze the letter spacing so the word still fits
        const char* te = text; while (*te && !(te[0] == '#' && te[1] == '#')) te++;
        float plain = ImGui::CalcTextSize(text, te).x;
        int cps = 0; for (const char* q = text; q < te;) { unsigned int c; int n = ImTextCharFromUtf8(&c, q, te); if (n <= 0) break; q += n; cps++; }
        float avail = w - pad.x * 2 - (sl > 0 ? ImGui::GetFontSize() * sl * 0.5f : 0);
        if (cps > 1 && plain + sp * (cps - 1) > avail) sp = std::max(0.0f, (avail - plain) / (cps - 1));
        tsz.x = plain + (cps > 1 ? sp * (cps - 1) : 0) + (sl > 0 ? ImGui::GetFontSize() * sl * 0.5f : 0);
    }
    ImVec2 tp(a.x + pad.x + std::max(0.0f, (w - pad.x * 2 - tsz.x) * gs.ButtonTextAlign.x),
              a.y + pad.y + std::max(0.0f, (h - pad.y * 2 - tsz.y) * gs.ButtonTextAlign.y));
    ImU32 txt = WithAlpha(tx, 1);
    ImU32 shadow = D.shadow ? WithAlpha(ImVec4(0, 0, 0, 1), 0.75f) : 0;
    ImVec2 shOff(Sc(1.5f), Sc(1.5f));
    auto fillOf = [&](float idle, float hovK) { ImVec4 f = special ? own : primary ? ac : Mix(p2, ac, hov ? (held ? hovK * 1.4f : hovK) : idle); return f; };
    switch (D.btn) {
    case DB_HORROR: {      // text on darkness; pointed at: a red band fading out, a marker, a thin rule
        ImVec4 f = special ? own : primary ? Mix(bg, ac, 0.55f) : Mix(p2, bg, 0.35f);
        dl->AddRectFilled(a, b, WithAlpha(f, primary || special ? 1.0f : 0.75f));
        if (hov || held) {
            dl->AddRectFilledMultiColor(a, ImVec2(a.x + w * 0.75f, b.y), WithAlpha(ac, 0.75f), WithAlpha(ac, 0.0f), WithAlpha(ac, 0.0f), WithAlpha(ac, 0.75f));
            dl->AddTriangleFilled(ImVec2(a.x + Sc(4), (a.y + b.y) * 0.5f - Sc(4)), ImVec2(a.x + Sc(9), (a.y + b.y) * 0.5f), ImVec2(a.x + Sc(4), (a.y + b.y) * 0.5f + Sc(4)), WithAlpha(ImVec4(1, 1, 1, 1), 0.9f));
        }
        dl->AddLine(ImVec2(a.x, b.y - t1 * 0.5f), ImVec2(b.x, b.y - t1 * 0.5f), WithAlpha(hov ? ac : Mix(bg, tx, 0.25f), 0.9f), t1);
        DesignText(dl, tp, txt, text, sp, sl);
        return 2; }
    case DB_SOULS: {       // no box; pointed at: a golden band of light, fading at both ends, between two thin lines
        ImVec4 gold = ac;
        float cx = (a.x + b.x) * 0.5f;
        if (primary || special) dl->AddRectFilled(a, b, WithAlpha(special ? own : Mix(bg, gold, 0.30f), 0.9f));
        if (hov || held) {
            dl->AddRectFilledMultiColor(a, ImVec2(cx, b.y), WithAlpha(gold, 0), WithAlpha(gold, 0.30f), WithAlpha(gold, 0.30f), WithAlpha(gold, 0));
            dl->AddRectFilledMultiColor(ImVec2(cx, a.y), b, WithAlpha(gold, 0.30f), WithAlpha(gold, 0), WithAlpha(gold, 0), WithAlpha(gold, 0.30f));
        }
        float la = hov ? 0.95f : 0.35f;
        for (float y : {a.y, b.y - t1}) {
            dl->AddRectFilledMultiColor(ImVec2(a.x, y), ImVec2(cx, y + t1), WithAlpha(gold, 0), WithAlpha(gold, la), WithAlpha(gold, la), WithAlpha(gold, 0));
            dl->AddRectFilledMultiColor(ImVec2(cx, y), ImVec2(b.x, y + t1), WithAlpha(gold, la), WithAlpha(gold, 0), WithAlpha(gold, 0), WithAlpha(gold, la));
        }
        DesignText(dl, tp, hov ? WithAlpha(Mix(tx, gold, 0.35f), 1) : txt, text, sp, sl);
        return 2; }
    case DB_HERO: {        // a thin white frame; pointed at: solid white with dark text and a red notch
        ImVec4 f = special ? own : primary ? ac : ImVec4(1, 1, 1, 1);
        if (hov || held || primary || special) {
            dl->AddRectFilled(a, b, WithAlpha(f, hov && !primary && !special ? 0.96f : 1));
            if (!small) dl->AddTriangleFilled(ImVec2(b.x - Sc(10), a.y), ImVec2(b.x, a.y), ImVec2(b.x, a.y + Sc(10)), WithAlpha(primary ? ImVec4(1, 1, 1, 1) : ac, 1));
            ImU32 dark = WithAlpha((primary || special) ? ImVec4(1, 1, 1, 1) : ImVec4(0.04f, 0.06f, 0.12f, 1), 1);
            DesignText(dl, tp, dark, text, sp, sl);
        } else {
            dl->AddRectFilled(a, b, WithAlpha(Mix(p2, bg, 0.3f), 0.7f));
            dl->AddRect(a, b, WithAlpha(ImVec4(1, 1, 1, 1), 0.55f), 0, 0, t1);
            DesignText(dl, tp, txt, text, sp, sl);
        }
        return 2; }
    case DB_BATTLE: {      // chunky slanted yellow buttons with dark italic capitals and a drop
        float k = std::min(h * 0.22f, w * 0.1f);
        ImVec4 f = special ? own : primary ? ac : hov ? ac : Mix(p2, ImVec4(1, 1, 1, 1), 0.10f);
        ImVec2 q[4] = {ImVec2(a.x + k, a.y), ImVec2(b.x, a.y), ImVec2(b.x - k, b.y), ImVec2(a.x, b.y)};
        if (!held && !small) { ImVec2 s4[4]; for (int i = 0; i < 4; i++) s4[i] = ImVec2(q[i].x, q[i].y + Sc(4)); dl->AddConvexPolyFilled(s4, 4, WithAlpha(ImVec4(0, 0, 0, 1), 0.45f)); }
        if (held) for (auto& p : q) p.y += Sc(2);
        dl->AddConvexPolyFilled(q, 4, WithAlpha(f, 1));
        if (!small) { ImVec2 top[4] = {q[0], q[1], ImVec2(q[1].x - k * 0.25f, q[1].y + h * 0.25f), ImVec2(q[0].x - k * 0.25f, q[0].y + h * 0.25f)}; dl->AddConvexPolyFilled(top, 4, WithAlpha(ImVec4(1, 1, 1, 1), 0.18f)); }
        if (hov) dl->AddPolyline(q, 4, WithAlpha(ImVec4(1, 1, 1, 1), 1), ImDrawFlags_Closed, Sc(2));
        bool lightFill = (f.x * 0.3f + f.y * 0.59f + f.z * 0.11f) > 0.55f;
        DesignText(dl, ImVec2(tp.x, tp.y + (held ? Sc(2) : 0)), WithAlpha(lightFill ? ImVec4(0.08f, 0.06f, 0.12f, 1) : ImVec4(1, 1, 1, 1), 1), text, sp, sl);
        return 2; }
    case DB_AGENT: {       // flat, sharp, off-white outline with corner marks; pointed at: solid red
        ImVec4 f = special ? own : (primary || hov) ? ac : ImVec4(1, 1, 1, 1);
        if (primary || hov || special) dl->AddRectFilled(a, b, WithAlpha(f, held ? 0.8f : 1));
        else { dl->AddRectFilled(a, b, WithAlpha(Mix(bg, tx, 0.04f), 0.9f)); dl->AddRect(a, b, WithAlpha(tx, 0.35f), 0, 0, t1); }
        float m = Sc(3);
        dl->AddRectFilled(ImVec2(a.x - m * 0.5f, a.y - m * 0.5f), ImVec2(a.x + m * 0.5f, a.y + m * 0.5f), WithAlpha(tx, 0.9f));
        dl->AddRectFilled(ImVec2(b.x - m * 0.5f, b.y - m * 0.5f), ImVec2(b.x + m * 0.5f, b.y + m * 0.5f), WithAlpha(tx, 0.9f));
        DesignText(dl, tp, txt, text, sp, sl);
        return 2; }
    case DB_VGUI: {        // the old olive console look: raised bevel, pressed in when held
        ImVec4 f = special ? own : primary ? Mix(p2, ac, 0.45f) : hov ? Mix(p2, ImVec4(1, 1, 1, 1), 0.08f) : p2;
        dl->AddRectFilled(a, b, WithAlpha(f, 1));
        ImU32 hi = WithAlpha(ImVec4(0.62f, 0.68f, 0.56f, 1), 1), lo = WithAlpha(ImVec4(0.16f, 0.18f, 0.13f, 1), 1);
        if (held) std::swap(hi, lo);
        dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x - 1, a.y), hi, t1); dl->AddLine(ImVec2(a.x, a.y), ImVec2(a.x, b.y - 1), hi, t1);
        dl->AddLine(ImVec2(a.x, b.y - 1), ImVec2(b.x, b.y - 1), lo, t1); dl->AddLine(ImVec2(b.x - 1, a.y), ImVec2(b.x - 1, b.y), lo, t1);
        DesignText(dl, ImVec2(tp.x + (held ? 1 : 0), tp.y + (held ? 1 : 0)), hov ? WithAlpha(ac, 1) : txt, text, 0, 0);
        return 2; }
    case DB_DOOM: {        // dark metal, two corners cut, a hot glowing edge when pointed at
        float c = std::min(h * 0.42f, Sc(12));
        ImVec2 p[6] = {ImVec2(a.x + c, a.y), ImVec2(b.x, a.y), ImVec2(b.x, b.y - c), ImVec2(b.x - c, b.y), ImVec2(a.x, b.y), ImVec2(a.x, a.y + c)};
        ImVec4 f = special ? own : primary ? Mix(bg, ac, 0.75f) : Mix(p2, ImVec4(0, 0, 0, 1), 0.2f);
        dl->AddConvexPolyFilled(p, 6, WithAlpha(f, 1));
        dl->AddRectFilledMultiColor(ImVec2(a.x + c, a.y + t1), ImVec2(b.x - t1, a.y + h * 0.45f), WithAlpha(ImVec4(1, 1, 1, 1), 0.07f), WithAlpha(ImVec4(1, 1, 1, 1), 0.07f), WithAlpha(ImVec4(1, 1, 1, 1), 0), WithAlpha(ImVec4(1, 1, 1, 1), 0));
        if (hov) for (int i = 3; i >= 1; i--) dl->AddPolyline(p, 6, WithAlpha(ac, 0.18f * (4 - i)), ImDrawFlags_Closed, Sc(1.0f + i * 1.5f));
        dl->AddPolyline(p, 6, WithAlpha(hov ? ImVec4(1, 0.8f, 0.5f, 1) : Mix(ac, bg, 0.45f), 1), ImDrawFlags_Closed, t1);
        DesignText(dl, tp, txt, text, sp, sl);
        return 2; }
    case DB_COMIC: {       // slanted panel, thick black outline, hard offset shadow, black capitals
        float k = std::min(h * 0.25f, w * 0.1f), o = Sc(small ? 2 : 4);
        ImVec4 f = special ? own : primary ? ac : hov ? ac : ImVec4(1, 1, 1, 1);
        ImVec2 q[4] = {ImVec2(a.x + k, a.y), ImVec2(b.x, a.y), ImVec2(b.x - k, b.y), ImVec2(a.x, b.y)};
        ImVec2 s4[4]; for (int i = 0; i < 4; i++) s4[i] = ImVec2(q[i].x + o, q[i].y + o);
        if (!held) dl->AddConvexPolyFilled(s4, 4, WithAlpha(ImVec4(0, 0, 0, 1), 1));
        if (held) for (auto& p : q) { p.x += o * 0.5f; p.y += o * 0.5f; }
        dl->AddConvexPolyFilled(q, 4, WithAlpha(f, 1));
        dl->AddPolyline(q, 4, WithAlpha(ImVec4(0, 0, 0, 1), 1), ImDrawFlags_Closed, Sc(small ? 1.5f : 2.5f));
        bool light = (f.x * 0.3f + f.y * 0.59f + f.z * 0.11f) > 0.5f;
        DesignText(dl, ImVec2(tp.x + (held ? o * 0.5f : 0), tp.y + (held ? o * 0.5f : 0)), WithAlpha(light ? ImVec4(0, 0, 0, 1) : ImVec4(1, 1, 1, 1), 1), text, sp, sl);
        return 2; }
    case DB_WESTERN: {     // words on old paper; pointed at: a red brush stroke behind them
        if (primary || special) BrushStroke(dl, a, b, WithAlpha(special ? own : ac, 0.95f), ImHashStr(text));
        else if (hov || held) BrushStroke(dl, a, b, WithAlpha(ac, held ? 1.0f : 0.85f), ImHashStr(text));
        else dl->AddLine(ImVec2(a.x + w * 0.15f, b.y - t1), ImVec2(b.x - w * 0.15f, b.y - t1), WithAlpha(tx, 0.25f), t1);
        DesignText(dl, tp, txt, text, sp, sl);
        return 2; }
    case DB_BLOCKS: {      // grey stone block: light top-left, dark bottom-right, black outline, white text with a shadow
        ImVec4 f = special ? own : primary ? Mix(ImVec4(0.42f, 0.42f, 0.42f, 1), ac, 0.6f) : hov ? ImVec4(0.49f, 0.53f, 0.72f, 1) : ImVec4(0.44f, 0.44f, 0.44f, 1);
        float e = Sc(2);
        dl->AddRectFilled(a, b, WithAlpha(ImVec4(0, 0, 0, 1), 1));
        ImVec2 ia(a.x + e, a.y + e), ib(b.x - e, b.y - e);
        dl->AddRectFilled(ia, ib, WithAlpha(f, 1));
        dl->AddRectFilled(ia, ImVec2(ib.x, ia.y + e), WithAlpha(ImVec4(1, 1, 1, 1), 0.35f));
        dl->AddRectFilled(ia, ImVec2(ia.x + e, ib.y), WithAlpha(ImVec4(1, 1, 1, 1), 0.25f));
        dl->AddRectFilled(ImVec2(ia.x, ib.y - e), ib, WithAlpha(ImVec4(0, 0, 0, 1), 0.35f));
        dl->AddRectFilled(ImVec2(ib.x - e, ia.y), ib, WithAlpha(ImVec4(0, 0, 0, 1), 0.25f));
        if (hov) dl->AddRect(a, b, WithAlpha(ImVec4(1, 1, 1, 1), 1), 0, 0, Sc(1.5f));
        DesignText(dl, tp, hov ? WithAlpha(ImVec4(1, 1, 0.63f, 1), 1) : WithAlpha(ImVec4(0.88f, 0.88f, 0.88f, 1), 1), text, 0, 0, WithAlpha(ImVec4(0.24f, 0.24f, 0.24f, 1), 1), ImVec2(Sc(2), Sc(2)));
        return 2; }
    case DB_CRYSTAL: {     // the classic blue window: a deep gradient, a silver frame, and a pointing hand
        float r = Sc(small ? 3 : 5);
        ImVec4 top = special ? own : primary ? Mix(ImVec4(0.24f, 0.36f, 0.78f, 1), ac, 0.35f) : ImVec4(0.20f, 0.30f, 0.70f, 1);
        ImVec4 bot = Mix(top, ImVec4(0.02f, 0.04f, 0.20f, 1), 0.75f);
        if (hov) { top = Mix(top, ImVec4(1, 1, 1, 1), 0.12f); bot = Mix(bot, ImVec4(1, 1, 1, 1), 0.08f); }
        dl->AddRectFilled(a, b, WithAlpha(bot, 1), r);
        dl->AddRectFilledMultiColor(ImVec2(a.x + r * 0.3f, a.y + r * 0.3f), ImVec2(b.x - r * 0.3f, b.y - r * 0.3f), WithAlpha(top, 1), WithAlpha(top, 1), WithAlpha(bot, 1), WithAlpha(bot, 1));
        dl->AddRect(a, b, WithAlpha(ImVec4(0.92f, 0.94f, 1, 1), 1), r, 0, Sc(1.5f));
        dl->AddRect(ImVec2(a.x + Sc(2), a.y + Sc(2)), ImVec2(b.x - Sc(2), b.y - Sc(2)), WithAlpha(ImVec4(0.55f, 0.62f, 0.85f, 1), 0.6f), r * 0.6f, 0, t1);
        if (hov && !small) {       // the pointing hand, just left of the button
            float hx = a.x - Sc(4), hy = (a.y + b.y) * 0.5f, s = Sc(5);
            ImU32 wcol = WithAlpha(ImVec4(1, 1, 1, 1), 1), ocol = WithAlpha(ImVec4(0.1f, 0.1f, 0.2f, 1), 1);
            dl->AddRectFilled(ImVec2(hx - s * 2.6f, hy - s * 0.9f), ImVec2(hx - s * 0.6f, hy + s * 1.1f), wcol, s * 0.5f);
            dl->AddRectFilled(ImVec2(hx - s * 0.9f, hy - s * 0.85f), ImVec2(hx + s * 0.6f, hy - s * 0.15f), wcol, s * 0.3f);
            dl->AddRect(ImVec2(hx - s * 2.6f, hy - s * 0.9f), ImVec2(hx - s * 0.6f, hy + s * 1.1f), ocol, s * 0.5f, 0, t1);
            dl->AddRect(ImVec2(hx - s * 0.9f, hy - s * 0.85f), ImVec2(hx + s * 0.6f, hy - s * 0.15f), ocol, s * 0.3f, 0, t1);
        }
        DesignText(dl, tp, WithAlpha(ImVec4(1, 1, 1, 1), 1), text, sp, sl, shadow, shOff);
        return 2; }
    case DB_FACTORY: {     // light grey bevelled buttons with dark text; pointed at: hazard orange
        ImVec4 f = special ? own : primary ? ac : hov ? ac : ImVec4(0.56f, 0.56f, 0.55f, 1);
        if (held) f = Mix(f, ImVec4(0, 0, 0, 1), 0.2f);
        dl->AddRectFilled(a, b, WithAlpha(f, 1), Sc(2));
        dl->AddLine(ImVec2(a.x + Sc(2), a.y + t1), ImVec2(b.x - Sc(2), a.y + t1), WithAlpha(ImVec4(1, 1, 1, 1), 0.45f), t1);
        dl->AddLine(ImVec2(a.x + Sc(2), b.y - t1), ImVec2(b.x - Sc(2), b.y - t1), WithAlpha(ImVec4(0, 0, 0, 1), 0.45f), t1);
        dl->AddRect(a, b, WithAlpha(ImVec4(0, 0, 0, 1), 0.65f), Sc(2), 0, t1);
        bool light = (f.x * 0.3f + f.y * 0.59f + f.z * 0.11f) > 0.45f;
        DesignText(dl, tp, WithAlpha(light ? ImVec4(0.05f, 0.05f, 0.05f, 1) : ImVec4(1, 1, 1, 1), 1), text, sp, sl);
        return 2; }
    case DB_PIXEL: {       // chunky pixel button: stepped corners, a hard bevel
        float px = Sc(3);
        ImVec4 f = fillOf(0.10f, 0.55f);
        if (!primary && !special && !hov) f = Mix(p2, ac, 0.15f);
        dl->AddRectFilled(ImVec2(a.x + px, a.y), ImVec2(b.x - px, b.y), WithAlpha(f, 1));
        dl->AddRectFilled(ImVec2(a.x, a.y + px), ImVec2(b.x, b.y - px), WithAlpha(f, 1));
        dl->AddRectFilled(ImVec2(a.x + px, a.y + px), ImVec2(b.x - px, a.y + px * 2), WithAlpha(ImVec4(1, 1, 1, 1), 0.30f));
        dl->AddRectFilled(ImVec2(a.x + px, b.y - px * 2), ImVec2(b.x - px, b.y - px), WithAlpha(ImVec4(0, 0, 0, 1), 0.35f));
        DesignText(dl, ImVec2(tp.x, tp.y + (held ? px : 0)), WithAlpha(ImVec4(1, 1, 1, 1), 1), text, sp, 0, shadow, ImVec2(px * 0.7f, px * 0.7f));
        return 2; }
    case DB_SPY: {         // hairline frame, wide-spaced capitals; pointed at: a gold sweep
        if (primary || special) dl->AddRectFilled(a, b, WithAlpha(special ? own : Mix(bg, ac, 0.85f), 1));
        else if (hov || held) dl->AddRectFilledMultiColor(a, b, WithAlpha(ac, 0.45f), WithAlpha(ac, 0.05f), WithAlpha(ac, 0.05f), WithAlpha(ac, 0.45f));
        dl->AddRect(a, b, WithAlpha(hov ? ac : tx, hov ? 1.0f : 0.40f), 0, 0, t1);
        DesignText(dl, tp, (primary || special) ? WithAlpha(ImVec4(0.05f, 0.05f, 0.05f, 1), 1) : hov ? WithAlpha(Mix(tx, ac, 0.5f), 1) : txt, text, sp, sl);
        return 2; }
    case DB_INK: {         // a black ink stroke with a small red seal; pointed at: the stroke turns red
        uint32_t seed = ImHashStr(text);
        if (primary || special) BrushStroke(dl, a, b, WithAlpha(special ? own : ac, 0.95f), seed);
        else BrushStroke(dl, a, b, WithAlpha(hov ? ac : ImVec4(0, 0, 0, 1), hov ? 0.85f : 0.70f), seed);
        if (!small) { float s = Sc(5); dl->AddRectFilled(ImVec2(b.x - s * 1.2f, a.y - s * 0.4f), ImVec2(b.x - s * 0.2f, a.y + s * 0.6f), WithAlpha(ac, 0.9f), Sc(1)); }
        DesignText(dl, tp, txt, text, sp, sl);
        return 2; }
    case DB_HUD: {         // cut corners, a bracket on each side; pointed at: a glow
        float c = std::min(h * 0.38f, Sc(10));
        ImVec2 p[6] = {ImVec2(a.x + c, a.y), ImVec2(b.x, a.y), ImVec2(b.x, b.y - c), ImVec2(b.x - c, b.y), ImVec2(a.x, b.y), ImVec2(a.x, a.y + c)};
        ImVec4 f = fillOf(0.08f, 0.30f);
        dl->AddConvexPolyFilled(p, 6, WithAlpha(f, 0.95f));
        if (hov) for (int i = 2; i >= 1; i--) dl->AddPolyline(p, 6, WithAlpha(ac, 0.2f * (3 - i)), ImDrawFlags_Closed, Sc(1.0f + i * 1.5f));
        dl->AddPolyline(p, 6, WithAlpha(ac, hov ? 1.0f : 0.5f), ImDrawFlags_Closed, t1);
        DesignText(dl, tp, primary ? WithAlpha(OnAccent(), 1) : txt, text, sp, sl);
        return 2; }
    }
    (void)al;
    return 0;
}

// ---------------------------------------------------------------- what's drawn behind everything
static void DesignBackdrop(ImDrawList* dl, ImVec2 a, ImVec2 b) {
    if (!g_design) return;
    const Design& D = kDesigns[g_design];
    ImVec4 ac = V4(S.accent), bg = V4(S.bg);
    float W = b.x - a.x, H = b.y - a.y;
    uint32_t seed = 1234567u;
    auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
    auto C = [](ImVec4 c, float al) { c.w = al; return ImGui::ColorConvertFloat4ToU32(c); };
    auto vignette = [&](float k) {
        float e = std::min(W, H) * 0.35f; ImU32 d = C(ImVec4(0, 0, 0, 1), k), z = C(ImVec4(0, 0, 0, 1), 0);
        dl->AddRectFilledMultiColor(a, ImVec2(b.x, a.y + e), d, d, z, z);
        dl->AddRectFilledMultiColor(ImVec2(a.x, b.y - e), b, z, z, d, d);
        dl->AddRectFilledMultiColor(a, ImVec2(a.x + e, b.y), d, z, z, d);
        dl->AddRectFilledMultiColor(ImVec2(b.x - e, a.y), b, z, d, d, z);
    };
    auto glow = [&](ImVec2 c, float r, ImVec4 col, float al) { for (int i = 32; i >= 1; i--) dl->AddCircleFilled(c, r * i / 32.0f, C(col, al * 0.035f), 64); };
    switch (D.fx) {
    case FX_HORROR:
        glow(ImVec2(a.x + W * 0.15f, b.y), H * 0.7f, ac, 0.35f);
        for (int i = 0; i < 1400; i++) { float x = a.x + rnd() * W, y = a.y + rnd() * H, s = 1 + rnd() * 1.5f; dl->AddRectFilled(ImVec2(x, y), ImVec2(x + s, y + s), C(rnd() > 0.5f ? ImVec4(1, 1, 1, 1) : ImVec4(0, 0, 0, 1), 0.035f)); }
        vignette(0.75f);
        break;
    case FX_SOULS:
        glow(ImVec2(a.x + W * 0.55f, a.y - H * 0.1f), H * 0.9f, ac, 0.30f);
        for (int i = 0; i < 90; i++) { float x = a.x + rnd() * W, y = a.y + rnd() * H; dl->AddCircleFilled(ImVec2(x, y), 0.8f + rnd() * 1.6f, C(ac, 0.10f + rnd() * 0.25f)); }   // drifting embers
        vignette(0.65f);
        break;
    case FX_HERO:
        for (int i = 0; i < 26; i++) { float y = a.y + rnd() * H * 1.2f; dl->AddLine(ImVec2(b.x, y), ImVec2(b.x - W * (0.3f + rnd() * 0.5f), y + W * 0.25f), C(rnd() > 0.7f ? ac : ImVec4(1, 1, 1, 1), 0.05f), 1 + rnd() * 2); }
        glow(ImVec2(b.x, a.y), H * 0.8f, ac, 0.18f);
        vignette(0.5f);
        break;
    case FX_BATTLE: {
        ImVec2 c(a.x + W * 0.6f, a.y + H * 0.15f);
        for (int i = 0; i < 24; i += 2) { float a0 = i / 24.0f * 6.2832f, a1 = (i + 1) / 24.0f * 6.2832f, R = W * 1.3f;
            dl->AddTriangleFilled(c, ImVec2(c.x + cosf(a0) * R, c.y + sinf(a0) * R), ImVec2(c.x + cosf(a1) * R, c.y + sinf(a1) * R), C(ImVec4(1, 1, 1, 1), 0.035f)); }
        glow(c, H * 0.9f, ImVec4(0.3f, 0.6f, 1, 1), 0.35f);
        break; }
    case FX_AGENT: {
        float g = Sc(48);
        for (float x = a.x; x < b.x; x += g) dl->AddLine(ImVec2(x, a.y), ImVec2(x, b.y), C(ImVec4(1, 1, 1, 1), 0.025f));
        for (float y = a.y; y < b.y; y += g) dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), C(ImVec4(1, 1, 1, 1), 0.025f));
        dl->AddTriangleFilled(ImVec2(b.x, b.y - H * 0.55f), ImVec2(b.x, b.y), ImVec2(b.x - W * 0.35f, b.y), C(ac, 0.07f));
        dl->AddTriangleFilled(ImVec2(b.x, b.y - H * 0.40f), ImVec2(b.x, b.y), ImVec2(b.x - W * 0.22f, b.y), C(ac, 0.06f));
        break; }
    case FX_DOOM:
        dl->AddRectFilledMultiColor(ImVec2(a.x, b.y - H * 0.45f), b, C(ac, 0), C(ac, 0), C(ac, 0.22f), C(ac, 0.22f));
        for (int i = 0; i < 70; i++) { float x = a.x + rnd() * W, y = b.y - rnd() * H * 0.6f; dl->AddCircleFilled(ImVec2(x, y), 0.8f + rnd() * 1.4f, C(ImVec4(1, 0.6f, 0.2f, 1), 0.15f + rnd() * 0.3f)); }
        for (float y = a.y; y < b.y; y += Sc(3)) dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), C(ImVec4(0, 0, 0, 1), 0.18f));
        vignette(0.6f);
        break;
    case FX_COMIC: {
        float g = Sc(14);
        for (float y = a.y; y < a.y + H * 0.6f; y += g) for (float x = b.x - W * 0.5f; x < b.x; x += g) {
            float k = ((x - (b.x - W * 0.5f)) / (W * 0.5f)) * (1 - (y - a.y) / (H * 0.6f));
            if (k > 0.05f) dl->AddCircleFilled(ImVec2(x, y), g * 0.42f * k, C(ac, 0.10f), 10);
        }
        for (int i = 0; i < 16; i++) { float ang = rnd() * 6.2832f; ImVec2 c(a.x + W * 0.15f, b.y - H * 0.1f);
            dl->AddLine(ImVec2(c.x + cosf(ang) * H * 0.15f, c.y + sinf(ang) * H * 0.15f), ImVec2(c.x + cosf(ang) * H * 0.6f, c.y + sinf(ang) * H * 0.6f), C(ImVec4(1, 1, 1, 1), 0.04f), Sc(2)); }
        break; }
    case FX_WESTERN:
        for (int i = 0; i < 260; i++) { float x = a.x + rnd() * W, y = a.y + rnd() * H; dl->AddCircleFilled(ImVec2(x, y), 1 + rnd() * 5, C(ImVec4(0.55f, 0.40f, 0.25f, 1), 0.03f + rnd() * 0.04f)); }
        dl->AddRectFilled(a, ImVec2(b.x, a.y + Sc(4)), C(ImVec4(0, 0, 0, 1), 0.6f));
        vignette(0.85f);
        break;
    case FX_BLOCKS: {
        float g = Sc(32);
        for (float y = a.y; y < b.y; y += g) for (float x = a.x; x < b.x; x += g) {
            float r = rnd();
            dl->AddRectFilled(ImVec2(x, y), ImVec2(x + g, y + g), C(r > 0.5f ? ImVec4(0, 0, 0, 1) : ImVec4(0.6f, 0.45f, 0.3f, 1), 0.05f + r * 0.05f));
            for (int k = 0; k < 3; k++) { float px = x + floorf(rnd() * 8) * g / 8, py = y + floorf(rnd() * 8) * g / 8; dl->AddRectFilled(ImVec2(px, py), ImVec2(px + g / 8, py + g / 8), C(ImVec4(0, 0, 0, 1), 0.10f)); }
        }
        vignette(0.5f);
        break; }
    case FX_CRYSTAL:
        dl->AddRectFilledMultiColor(a, b, C(ImVec4(0.06f, 0.10f, 0.30f, 1), 0.6f), C(ImVec4(0.06f, 0.10f, 0.30f, 1), 0.6f), C(bg, 0), C(bg, 0));
        for (int i = 0; i < 60; i++) { float x = a.x + rnd() * W, y = a.y + rnd() * H, s = 1 + rnd() * 2.5f; ImU32 c = C(ImVec4(0.8f, 0.9f, 1, 1), 0.15f + rnd() * 0.35f);
            dl->AddLine(ImVec2(x - s * 2, y), ImVec2(x + s * 2, y), c); dl->AddLine(ImVec2(x, y - s * 2), ImVec2(x, y + s * 2), c); }
        break;
    case FX_FACTORY: {
        float hgt = Sc(7), st = Sc(14);
        dl->PushClipRect(a, ImVec2(b.x, a.y + hgt), true);
        dl->AddRectFilled(a, ImVec2(b.x, a.y + hgt), C(ImVec4(0.08f, 0.08f, 0.08f, 1), 0.9f));
        for (float x = a.x - hgt; x < b.x; x += st * 2) dl->AddQuadFilled(ImVec2(x, a.y + hgt), ImVec2(x + hgt, a.y), ImVec2(x + hgt + st, a.y), ImVec2(x + st, a.y + hgt), C(ac, 0.8f));
        dl->PopClipRect();
        float g = Sc(64);
        for (float x = a.x; x < b.x; x += g) dl->AddLine(ImVec2(x, a.y + hgt), ImVec2(x, b.y), C(ImVec4(0, 0, 0, 1), 0.15f));
        for (float y = a.y + hgt; y < b.y; y += g) dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), C(ImVec4(0, 0, 0, 1), 0.15f));
        break; }
    case FX_PIXEL: {
        float g = Sc(4);
        for (float y = a.y; y < b.y; y += g) dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), C(ImVec4(0, 0, 0, 1), 0.12f));
        for (int i = 0; i < 40; i++) { float x = a.x + floorf(rnd() * W / g) * g, y = a.y + floorf(rnd() * H / g) * g; dl->AddRectFilled(ImVec2(x, y), ImVec2(x + g, y + g), C(ac, 0.15f + rnd() * 0.25f)); }
        break; }
    case FX_SPY:
        for (int i = 0; i < 3; i++) { float y = a.y + H * (0.92f + i * 0.02f); dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), C(ac, 0.10f - i * 0.025f)); }
        glow(ImVec2(a.x + W * 0.5f, a.y + H * 0.5f), H * 0.6f, ImVec4(1, 1, 1, 1), 0.06f);
        vignette(0.8f);
        break;
    case FX_INK:
        for (int i = 0; i < 9; i++) { ImVec2 c(a.x + rnd() * W, a.y + rnd() * H); float r = H * (0.1f + rnd() * 0.3f);
            for (int k = 6; k >= 1; k--) dl->AddCircleFilled(ImVec2(c.x + (rnd() - 0.5f) * r * 0.3f, c.y + (rnd() - 0.5f) * r * 0.3f), r * k / 6.0f, C(ImVec4(0, 0, 0, 1), 0.05f), 40); }
        dl->AddRectFilled(ImVec2(b.x - Sc(70), b.y - Sc(70)), ImVec2(b.x - Sc(30), b.y - Sc(30)), C(ac, 0.12f), Sc(3));
        vignette(0.55f);
        break;
    case FX_GRID: {
        float g = Sc(40);
        for (float x = a.x; x < b.x; x += g) dl->AddLine(ImVec2(x, a.y), ImVec2(x, b.y), C(ac, 0.035f));
        for (float y = a.y; y < b.y; y += g) dl->AddLine(ImVec2(a.x, y), ImVec2(b.x, y), C(ac, 0.035f));
        vignette(0.5f);
        break; }
    }
}
