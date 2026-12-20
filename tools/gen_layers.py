# Static layers of the four character popups, for ANTI OCD to composite at runtime.
# Canvas: the mockups' crop (440,230)-(940,590) = 500 x 360 logical, rendered at 2x.
# Layers: back (behind the character), card (the card, below icon & text), cardtop (labels/decor over the card),
#         bubble (speech bubble, no text), front (sparkles/confetti on top). The character, icon, title, subtitle
#         and bubble text are drawn by ANTI OCD.
from lib import *
import os, sys
OX, OY, CW_, CH_ = 440, 230, 500, 360
OUT = sys.argv[1] if len(sys.argv) > 1 else 'layers'
os.makedirs(OUT, exist_ok=True)

def layer(name, fn):
    sf = cairo.ImageSurface(cairo.FORMAT_ARGB32, CW_ * S, CH_ * S); c = cairo.Context(sf)
    c.scale(S, S); c.translate(-OX, -OY); fn(c)
    to_pil(sf).save(f'{OUT}/{name}.png', optimize=False)

def blur_shadow2(c, pathfn, blur, col, offset):
    # same as lib.blur_shadow but on this canvas
    sf = cairo.ImageSurface(cairo.FORMAT_ARGB32, CW_ * S, CH_ * S); cc = cairo.Context(sf); cc.scale(S, S); cc.translate(-OX, -OY)
    cc.translate(*offset); pathfn(cc); cc.set_source_rgba(*col); cc.fill()
    im = to_pil(sf).convert('RGBa').filter(ImageFilter.GaussianBlur(blur * S)).convert('RGBA')   # blur premultiplied: no dark fringe
    s2 = pil_to_surface(im)
    c.save(); c.identity_matrix(); c.set_source_surface(s2, 0, 0); c.paint(); c.restore()

# ------------------------------------------------------------------ 1 sticker
PINK, HOT, PLUM, MINT, BUT, LAV = hexc('#FFD3E6'), hexc('#FF4F9A'), hexc('#5A2346'), hexc('#9FE6D2'), hexc('#FFE27A'), hexc('#CDB8FF')
def st_card(c):
    cx, cy, cw, ch = 520, 462, 392, 108
    blur_shadow2(c, lambda cc: rrect(cc, cx, cy, cw, ch, 26), 10, (0, 0, 0, .45), (0, 8))
    rrect(c, cx, cy + 6, cw, ch, 26); c.set_source_rgba(*hexc('#E98DB6')); c.fill()
    rrect(c, cx, cy, cw, ch, 26); c.set_source_rgba(1, 1, 1, 1); c.fill()
    rrect(c, cx + 7, cy + 7, cw - 14, ch - 14, 20)
    g = cairo.LinearGradient(0, cy, 0, cy + ch); g.add_color_stop_rgba(0, *hexc('#FFE3EF')); g.add_color_stop_rgba(1, *PINK)
    c.set_source(g); c.fill()
    c.save(); rrect(c, cx + 7, cy + 7, cw - 14, ch - 14, 20); c.clip()
    for i in range(30):
        for j in range(8):
            c.arc(cx + 10 + i * 16 + (8 if j % 2 else 0), cy + 10 + j * 14, 2.2, 0, 2 * math.pi); c.set_source_rgba(1, 1, 1, .55); c.fill()
    c.restore()
    # icon frame (white polaroid edge), tilted like the icon
    s = 64; c.save(); c.translate(cx + 26 + s / 2, cy + 22 + s / 2); c.rotate(math.radians(-6))
    blur_shadow_local = None
    rrect(c, -s / 2 - 4, -s / 2 - 4, s + 8, s + 8, 16); c.set_source_rgba(1, 1, 1, 1); c.fill(); c.restore()
def st_cardtop(c):
    cx, cy, cw, ch = 520, 462, 392, 108
    c.save(); c.translate(cx + 14, cy + 4); c.rotate(math.radians(-28))
    c.rectangle(-34, -11, 92, 22); c.clip(); c.set_source_rgba(*hexc('#9FE6D2', .92)); c.paint()
    for k in range(-6, 12):
        c.move_to(-40 + k * 12, -12); c.line_to(-34 + k * 12, -12); c.line_to(-46 + k * 12, 12); c.line_to(-52 + k * 12, 12); c.close_path()
        c.set_source_rgba(1, 1, 1, .55); c.fill()
    c.restore()
    heart(c, cx + 88, cy + 26, 7); c.set_source_rgba(*HOT); c.fill()
    tx = cx + 112
    text(c, tx, cy + 33, 'ACHIEVEMENT GET', 'Fredoka', 12, HOT, bold=True, spacing=1.6)
    heart(c, tx + 138, cy + 28, 4.6); c.set_source_rgba(*HOT); c.fill()
def st_bubble(c):
    bx, by = 612, 350
    c.new_path()
    for (dx, dy, r) in [(0, 0, 30), (34, -10, 32), (70, -2, 30), (98, 10, 24), (18, 20, 24), (56, 22, 26), (88, 26, 20), (-16, 14, 20)]:
        c.new_sub_path(); c.arc(bx + dx, by + dy, r, 0, 2 * math.pi)
    c.set_source_rgba(*HOT); c.set_line_width(6); c.stroke_preserve(); c.set_source_rgba(1, 1, 1, 1); c.fill()
    for (dx, dy, r) in [(112, 44, 7), (124, 58, 4.5)]:
        c.arc(bx + dx, by + dy, r, 0, 2 * math.pi); c.set_source_rgba(*HOT); c.set_line_width(3); c.stroke_preserve(); c.set_source_rgba(1, 1, 1, 1); c.fill()
    heart(c, bx + 104, by + 2, 6); c.set_source_rgba(*HOT); c.fill()
def st_front(c):
    cx, cy, cw, ch = 520, 462, 392, 108
    rnd = random.Random(7)
    for _ in range(16):
        x, y = rnd.uniform(500, 930), rnd.uniform(250, 590)
        if cx - 6 < x < cx + cw + 6 and cy - 6 < y < cy + ch + 10: continue
        if 740 < x < 870 and 360 < y < 470: continue          # not on her
        if 570 < x < 770 and 315 < y < 410: continue          # not on the bubble
        k = rnd.randrange(3); col = rnd.choice([HOT, MINT, BUT, LAV, (1, 1, 1, 1)])
        if k == 0: star(c, x, y, 6, 2.6)
        elif k == 1: heart(c, x, y, 5)
        else: c.arc(x, y, 2.6, 0, 2 * math.pi)
        c.set_source_rgba(*col); c.fill()

# ------------------------------------------------------------------ 2 manga
INK, MPINK, MHOT = (0.09, 0.07, 0.10, 1), hexc('#FFB3D1'), hexc('#FF3E8E')
def mg_back(c):
    fx, fy = 800, 414
    c.save(); c.arc(fx, fy, 80, 0, 2 * math.pi); c.clip()
    c.arc(fx, fy, 80, 0, 2 * math.pi); c.set_source_rgba(1, 1, 1, 1); c.fill()
    rnd = random.Random(2)
    for i in range(110):
        a = i / 110 * 2 * math.pi + rnd.uniform(-.02, .02); w = rnd.uniform(.006, .02); r0 = rnd.uniform(34, 52)
        c.move_to(fx + math.cos(a) * 86, fy + math.sin(a) * 86)
        c.line_to(fx + math.cos(a + w) * r0, fy + math.sin(a + w) * r0); c.line_to(fx + math.cos(a - w) * r0, fy + math.sin(a - w) * r0)
        c.close_path(); c.set_source_rgba(*INK); c.fill()
    c.restore()
    c.arc(fx, fy, 80, 0, 2 * math.pi); c.set_source_rgba(*INK); c.set_line_width(2.6); c.stroke()
def mg_panel(cc, cx=500, cy=470, cw=412, ch=104):
    cc.move_to(cx + 22, cy); cc.line_to(cx + cw, cy); cc.line_to(cx + cw, cy + ch - 18); cc.line_to(cx + cw - 18, cy + ch)
    cc.line_to(cx, cy + ch); cc.line_to(cx, cy + 22); cc.close_path()
def mg_card(c):
    cx, cy, cw, ch = 500, 470, 412, 104
    blur_shadow2(c, mg_panel, 8, (0, 0, 0, .5), (6, 8))
    mg_panel(c); c.set_source_rgba(1, 1, 1, 1); c.fill()
    c.save(); mg_panel(c); c.clip()
    for j in range(40):
        for i in range(90):
            x = cx + i * 5.2 + (2.6 if j % 2 else 0); y = cy + j * 4.5
            t = (x - cx) / cw; r = 0.2 + 1.5 * t * t
            if r > .3: c.arc(x, y, r, 0, 2 * math.pi); c.set_source_rgba(*MPINK); c.fill()
    c.restore()
    mg_panel(c); c.set_source_rgba(*INK); c.set_line_width(3.2); c.set_line_join(cairo.LINE_JOIN_MITER); c.stroke()
    c.move_to(cx + 12, cy + ch - 8); c.line_to(cx + 220, cy + ch - 8); c.set_line_width(1.2); c.stroke()
    rrect(c, cx + 18 - 2.5, cy + 18 - 2.5, 66 + 5, 66 + 5, 6.5); c.set_source_rgba(*INK); c.fill()
def mg_cardtop(c):
    cx, cy = 500, 470; tx = cx + 100
    text(c, tx, cy + 31, '実績解除!', 'Mochiy Pop One', 14, MHOT)
    text(c, tx + 74, cy + 31, 'ACHIEVEMENT UNLOCKED', 'Dela Gothic One', 10.5, INK, spacing=1.2)
def mg_bubble(c):
    bx, by = 640, 398
    rnd = random.Random(9); pts = []
    for i in range(22):
        a = i / 22 * 2 * math.pi; r = (78 if i % 2 == 0 else 58) + rnd.uniform(-5, 5)
        pts.append((bx + math.cos(a) * r * 1.22, by + math.sin(a) * r * .58))
    c.move_to(*pts[0]); [c.line_to(*p) for p in pts[1:]]; c.close_path()
    c.set_source_rgba(1, 1, 1, 1); c.fill_preserve(); c.set_source_rgba(*INK); c.set_line_width(3); c.set_line_join(cairo.LINE_JOIN_MITER); c.stroke()
def mg_bubbletext(c):        # not mirrored in left corners
    bx, by = 640, 398
    text(c, bx, by + 20, 'よくできました', 'Mochiy Pop One', 10.5, MHOT, anchor='c')
def mg_front(c):
    for (x, y, r) in [(720, 340, 11), (888, 352, 8), (900, 440, 6), (556, 330, 8), (478, 452, 7)]:
        sparkle(c, x, y, r, (1, 1, 1, 1), outline=INK, lw=1.6)

# ------------------------------------------------------------------ 3 dreamy
DLAV, DSKY, DPNK, DEEP = hexc('#C7B3FF'), hexc('#A9E4FF'), hexc('#FFC2E3'), hexc('#6A4FB8')
def dr_back(c):
    hx, hy, hs = 802, 432, 60
    blur_shadow2(c, lambda cc: heart(cc, hx, hy, hs), 9, (0.45, 0.25, 0.75, .55), (0, 4))
    heart(c, hx, hy, hs)
    g = cairo.LinearGradient(hx - hs, hy - hs, hx + hs, hy + hs)
    g.add_color_stop_rgba(0, *DPNK); g.add_color_stop_rgba(.5, *DLAV); g.add_color_stop_rgba(1, *DSKY)
    c.set_source(g); c.fill_preserve(); c.set_source_rgba(1, 1, 1, .95); c.set_line_width(5); c.stroke()
    heart(c, hx, hy, hs - 7); c.set_source_rgba(1, 1, 1, .5); c.set_line_width(1.5); c.set_dash([2, 5]); c.stroke(); c.set_dash([])
def dr_card(c):
    cx, cy, cw, ch = 506, 476, 400, 96
    card = lambda cc: rrect(cc, cx, cy, cw, ch, ch / 2)
    blur_shadow2(c, card, 16, (0.55, 0.35, 0.95, .6), (0, 6))
    card(c)
    g = cairo.LinearGradient(cx, 0, cx + cw, 0)
    g.add_color_stop_rgba(0, *DSKY); g.add_color_stop_rgba(.45, *DLAV); g.add_color_stop_rgba(1, *DPNK)
    c.set_source(g); c.fill()
    c.save(); card(c); c.clip()
    gl = cairo.LinearGradient(0, cy, 0, cy + ch * .55); gl.add_color_stop_rgba(0, 1, 1, 1, .75); gl.add_color_stop_rgba(1, 1, 1, 1, .05)
    rrect(c, cx + 10, cy + 5, cw - 20, ch * .5, ch * .25); c.set_source(gl); c.fill()
    for k in range(5):
        x0 = cx + 120 + k * 58
        c.move_to(x0, cy + ch); c.line_to(x0 + 22, cy); c.line_to(x0 + 30, cy); c.line_to(x0 + 8, cy + ch); c.close_path()
        c.set_source_rgba(1, 1, 1, .13); c.fill()
    c.restore()
    card(c); c.set_source_rgba(1, 1, 1, .95); c.set_line_width(3); c.stroke()
    ix, iy, isz = cx + 16, cy + 12, 72
    c.arc(ix + isz / 2, iy + isz / 2, isz / 2 + 4, 0, 2 * math.pi); c.set_source_rgba(1, 1, 1, 1); c.fill()
def dr_cardtop(c):
    cx, cy = 506, 476; ix, iy, isz = cx + 16, cy + 12, 72
    c.arc(ix + isz * .3, iy + isz * .26, 7, 0, 2 * math.pi); c.set_source_rgba(1, 1, 1, .55); c.fill()
    tx = cx + 106
    tw = text(c, tx + 16, cy + 31, 'achievement unlocked', 'Baloo 2', 13, (1, 1, 1, 1), bold=True, stroke=DEEP, sw=3)
    sparkle(c, tx + 6, cy + 26, 6, (1, 1, 1, 1), outline=DEEP, lw=1.4); sparkle(c, tx + 26 + tw, cy + 26, 6, (1, 1, 1, 1), outline=DEEP, lw=1.4)
def dr_bubble(c):
    bx, by, bw, bh = 592, 386, 150, 46
    rrect(c, bx, by, bw, bh, 23); c.set_source_rgba(1, 1, 1, 1); c.fill()
    c.move_to(bx + bw - 30, by + bh - 2); c.line_to(bx + bw + 14, by + bh + 16); c.line_to(bx + bw - 10, by + bh - 6); c.close_path(); c.fill()
    rrect(c, bx, by, bw, bh, 23); c.set_source_rgba(*DLAV); c.set_line_width(2.5); c.stroke()
    heart(c, bx + bw - 24, by + 23, 7); c.set_source_rgba(*hexc('#FF7FBF')); c.fill()
def dr_front(c):
    rnd = random.Random(4)
    for _ in range(10):
        x, y = rnd.uniform(520, 930), rnd.uniform(330, 470); r = rnd.uniform(4, 10)
        if 730 < x < 880 and 350 < y < 475: x = rnd.uniform(480, 580)
        if 580 < x < 760 and 376 < y < 450: y = rnd.uniform(335, 372)
        sparkle(c, x, y, r, (1, 1, 1, rnd.uniform(.75, 1)))
    for _ in range(7):
        x, y, r = rnd.uniform(500, 930), rnd.uniform(340, 590), rnd.uniform(3, 6)
        c.arc(x, y, r, 0, 2 * math.pi); c.set_source_rgba(1, 1, 1, .35); c.set_line_width(1.2); c.stroke()

# ------------------------------------------------------------------ 4 maid
CREAM, NAVY, BLUE, LBLUE, GOLD, ROSE = hexc('#FFF7EC'), hexc('#2B3A67'), hexc('#5B8DEF'), hexc('#BFD7FF'), hexc('#E8B94A'), hexc('#F49AC1')
def md_card(c):
    cx, cy, cw, ch = 512, 468, 398, 104
    blur_shadow2(c, lambda cc: rrect(cc, cx - 8, cy - 8, cw + 16, ch + 16, 24), 12, (0, 0, 0, .5), (0, 7))
    n = 34
    for i in range(n + 1):
        x = cx + i * cw / n
        for y in (cy, cy + ch): c.new_sub_path(); c.arc(x, y, 7.5, 0, 2 * math.pi)
    for j in range(1, 9):
        y = cy + j * ch / 9
        for x in (cx, cx + cw): c.new_sub_path(); c.arc(x, y, 7.5, 0, 2 * math.pi)
    c.set_source_rgba(1, 1, 1, 1); c.fill()
    for i in range(n + 1):
        x = cx + i * cw / n
        for y in (cy - 3, cy + ch + 3): c.arc(x, y, 1.6, 0, 2 * math.pi); c.set_source_rgba(*LBLUE); c.fill()
    rrect(c, cx, cy, cw, ch, 14); c.set_source_rgba(*CREAM); c.fill()
    rrect(c, cx + 6, cy + 6, cw - 12, ch - 12, 10); c.set_source_rgba(*NAVY); c.set_line_width(1.2); c.set_dash([4, 3]); c.stroke(); c.set_dash([])
    c.save(); rrect(c, cx + 7, cy + 7, cw - 14, ch - 14, 9); c.clip()
    for k in range(40): c.rectangle(cx + k * 22, cy, 9, ch); c.set_source_rgba(*hexc('#DCE8FF', .45)); c.fill()
    c.restore()
    ix, iy, isz = cx + 22, cy + 18, 68
    c.arc(ix + isz / 2, iy + isz / 2, isz / 2 + 6, 0, 2 * math.pi); c.set_source_rgba(*GOLD); c.fill()
    c.arc(ix + isz / 2, iy + isz / 2, isz / 2 + 3, 0, 2 * math.pi); c.set_source_rgba(1, 1, 1, 1); c.fill()
def md_bow(c, x, y, s):
    for side in (-1, 1):
        c.move_to(x, y)
        c.curve_to(x + side * s * .9, y - s * .9, x + side * s * 1.5, y - s * .2, x + side * s * 1.2, y + s * .35)
        c.curve_to(x + side * s * .9, y + s * .7, x + side * s * .4, y + s * .3, x, y); c.close_path()
        g = cairo.LinearGradient(x, y - s, x, y + s); g.add_color_stop_rgba(0, *hexc('#7FA8FF')); g.add_color_stop_rgba(1, *hexc('#3F6FD8'))
        c.set_source(g); c.fill_preserve(); c.set_source_rgba(*NAVY); c.set_line_width(1.6); c.stroke()
        c.move_to(x + side * s * .2, y + s * .1); c.line_to(x + side * s * .55, y + s * 1.25); c.line_to(x + side * s * .3, y + s * 1.1); c.line_to(x + side * s * .08, y + s * 1.3); c.line_to(x - side * s * .02, y + s * .2); c.close_path()
        c.set_source(g); c.fill_preserve(); c.set_source_rgba(*NAVY); c.stroke()
    rrect(c, x - s * .22, y - s * .28, s * .44, s * .52, s * .12)
    c.set_source_rgba(*hexc('#4F7FE6')); c.fill_preserve(); c.set_source_rgba(*NAVY); c.stroke()
    c.move_to(x - s * .55, y - s * .45); c.curve_to(x - s * .4, y - s * .6, x - s * .2, y - s * .55, x - s * .15, y - s * .45)
    c.set_source_rgba(1, 1, 1, .7); c.set_line_width(1.4); c.stroke()
def md_cardtop(c):
    cx, cy = 512, 468; tx = cx + 108
    tw = text(c, tx, cy + 34, 'Achievement unlocked', 'Pacifico', 14, BLUE)
    heart(c, tx + tw + 10, cy + 27, 5); c.set_source_rgba(*ROSE); c.fill()
    md_bow(c, cx + 18, cy + 2, 26)
def md_bubble(c):
    bx, by, bw, bh = 560, 384, 170, 40
    c.move_to(bx - 18, by + 6); c.line_to(bx + 4, by + 6); c.line_to(bx + 4, by + bh + 8); c.line_to(bx - 18, by + bh + 8); c.line_to(bx - 8, by + bh / 2 + 7); c.close_path()
    c.set_source_rgba(*hexc('#3F6FD8')); c.fill()
    c.move_to(bx + bw + 18, by + 6); c.line_to(bx + bw - 4, by + 6); c.line_to(bx + bw - 4, by + bh + 8); c.line_to(bx + bw + 18, by + bh + 8); c.line_to(bx + bw + 8, by + bh / 2 + 7); c.close_path(); c.fill()
    rrect(c, bx, by, bw, bh, 6)
    g = cairo.LinearGradient(0, by, 0, by + bh); g.add_color_stop_rgba(0, *hexc('#7FA8FF')); g.add_color_stop_rgba(1, *hexc('#4F7FE6'))
    c.set_source(g); c.fill_preserve(); c.set_source_rgba(1, 1, 1, .9); c.set_line_width(2); c.stroke()
    rrect(c, bx + 5, by + 5, bw - 10, bh - 10, 4); c.set_source_rgba(1, 1, 1, .6); c.set_line_width(1); c.set_dash([3, 3]); c.stroke(); c.set_dash([])
    c.set_source_rgba(1, 1, 1, .5); c.set_line_width(1.4); c.set_dash([2, 4]); c.stroke(); c.set_dash([])
def md_front(c):
    rnd = random.Random(21)
    for _ in range(12):
        x, y = rnd.uniform(500, 930), rnd.uniform(340, 455); r = rnd.uniform(3, 6)
        if 740 < x < 880 and 365 < y < 465: x = rnd.uniform(890, 935)
        if 530 < x < 760 and 374 < y < 436: y = rnd.uniform(340, 372)            # off the banner
        star(c, x, y, r, r * .45); c.set_source_rgba(*rnd.choice([GOLD, (1, 1, 1, 1), LBLUE])); c.fill()

for name, parts in {
    'sticker': dict(card=st_card, cardtop=st_cardtop, bubble=st_bubble, front=st_front),
    'manga': dict(back=mg_back, card=mg_card, cardtop=mg_cardtop, bubble=mg_bubble, front=mg_front, bubbletext=mg_bubbletext),
    'dreamy': dict(back=dr_back, card=dr_card, cardtop=dr_cardtop, bubble=dr_bubble, front=dr_front),
    'maid': dict(card=md_card, cardtop=md_cardtop, bubble=md_bubble, front=md_front),
}.items():
    for part, fn in parts.items():
        layer(f'{name}_{part}', fn)
print('ok')
