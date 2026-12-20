import cairocffi as cairo, math, random
from PIL import Image, ImageFilter, ImageChops
import numpy as np

S = 2                      # pixel scale
W, H = 960, 600            # logical canvas
REM = 'mascot.png'      # your own character picture (only the mockups need it)
ICON = 'icon.jpg'       # any achievement icon (only the mockups need it)

def hexc(h, a=1.0):
    h = h.lstrip('#'); return (int(h[0:2], 16) / 255, int(h[2:4], 16) / 255, int(h[4:6], 16) / 255, a)

def new_canvas():
    sf = cairo.ImageSurface(cairo.FORMAT_ARGB32, W * S, H * S)
    c = cairo.Context(sf); c.scale(S, S)
    return sf, c

def scene(c, seed=3):
    """A dark, out-of-focus 'game' behind the popup."""
    g = cairo.LinearGradient(0, 0, W, H)
    g.add_color_stop_rgb(0, .07, .09, .14); g.add_color_stop_rgb(.55, .10, .14, .19); g.add_color_stop_rgb(1, .05, .06, .09)
    c.set_source(g); c.paint()
    rnd = random.Random(seed)
    for _ in range(26):
        x, y, r = rnd.uniform(0, W), rnd.uniform(0, H * .8), rnd.uniform(12, 70)
        col = rnd.choice([(.95, .75, .45), (.55, .75, .95), (.85, .55, .65), (.6, .9, .8)])
        rg = cairo.RadialGradient(x, y, 0, x, y, r)
        rg.add_color_stop_rgba(0, *col, rnd.uniform(.08, .22)); rg.add_color_stop_rgba(1, *col, 0)
        c.set_source(rg); c.arc(x, y, r, 0, 2 * math.pi); c.fill()
    # floor silhouette
    c.move_to(0, H); c.curve_to(W * .3, H * .78, W * .6, H * .86, W, H * .74); c.line_to(W, H); c.close_path()
    c.set_source_rgba(0, 0, 0, .35); c.fill()

def rrect(c, x, y, w, h, r):
    r = min(r, w / 2, h / 2)
    c.new_sub_path(); c.arc(x + w - r, y + r, r, -math.pi / 2, 0); c.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    c.arc(x + r, y + h - r, r, math.pi / 2, math.pi); c.arc(x + r, y + r, r, math.pi, 1.5 * math.pi); c.close_path()

def font(c, fam, size, bold=False):
    c.select_font_face(fam, cairo.FONT_SLANT_NORMAL, cairo.FONT_WEIGHT_BOLD if bold else cairo.FONT_WEIGHT_NORMAL)
    c.set_font_size(size)

def text(c, x, y, s, fam, size, col, bold=False, stroke=None, sw=0, anchor='l', spacing=0.0, shadow=None):
    font(c, fam, size, bold)
    if spacing:
        widths = [c.text_extents(ch)[4] + spacing for ch in s]; tw = sum(widths) - spacing
    else:
        tw = c.text_extents(s)[4]
    if anchor == 'c': x -= tw / 2
    elif anchor == 'r': x -= tw
    def path():
        c.new_path()
        if spacing:
            xx = x
            for ch, wd in zip(s, widths): c.move_to(xx, y); c.text_path(ch); xx += wd
        else:
            c.move_to(x, y); c.text_path(s)
    if shadow:
        dx, dy, sc = shadow
        c.save(); c.translate(dx, dy); path()
        if stroke: c.set_line_width(sw); c.set_line_join(cairo.LINE_JOIN_ROUND); c.set_source_rgba(*sc); c.stroke_preserve()
        c.set_source_rgba(*sc); c.fill(); c.restore()
    if stroke:
        path(); c.set_line_width(sw); c.set_line_join(cairo.LINE_JOIN_ROUND); c.set_source_rgba(*stroke); c.stroke()
    path(); c.set_source_rgba(*col); c.fill()
    return tw

def star(c, cx, cy, r1, r2, n=5, rot=-math.pi / 2):
    for i in range(n * 2):
        a = rot + i * math.pi / n; r = r1 if i % 2 == 0 else r2
        (c.move_to if i == 0 else c.line_to)(cx + math.cos(a) * r, cy + math.sin(a) * r)
    c.close_path()

def sparkle(c, cx, cy, r, col, outline=None, lw=1.2):
    """four-point glint"""
    k = r * .22
    c.move_to(cx, cy - r); c.curve_to(cx + k * .3, cy - k, cx + k, cy - k * .3, cx + r, cy)
    c.curve_to(cx + k, cy + k * .3, cx + k * .3, cy + k, cx, cy + r)
    c.curve_to(cx - k * .3, cy + k, cx - k, cy + k * .3, cx - r, cy)
    c.curve_to(cx - k, cy - k * .3, cx - k * .3, cy - k, cx, cy - r); c.close_path()
    if outline: c.set_source_rgba(*outline); c.set_line_width(lw); c.stroke_preserve()
    c.set_source_rgba(*col); c.fill()

def heart(c, cx, cy, s):
    c.move_to(cx, cy + s * .9)
    c.curve_to(cx - s * 1.3, cy + s * .05, cx - s * .75, cy - s * 1.05, cx, cy - s * .35)
    c.curve_to(cx + s * .75, cy - s * 1.05, cx + s * 1.3, cy + s * .05, cx, cy + s * .9); c.close_path()

def pil_to_surface(im):
    im = im.convert('RGBA'); a = np.asarray(im).astype(np.uint16)
    al = a[..., 3:4]
    pm = (a[..., :3] * al // 255).astype(np.uint8)
    bgra = np.dstack([pm[..., 2], pm[..., 1], pm[..., 0], a[..., 3].astype(np.uint8)]).copy()
    h, w = bgra.shape[:2]
    return cairo.ImageSurface.create_for_data(bytearray(bgra.tobytes()), cairo.FORMAT_ARGB32, w, h, w * 4)

def rem_image(outline=0, outline_col=(255, 255, 255, 255), flip=False):
    im = Image.open(REM).convert('RGBA')
    if flip: im = im.transpose(Image.FLIP_LEFT_RIGHT)
    if outline:
        pad = outline * 2 + 4
        big = Image.new('RGBA', (im.width + pad * 2, im.height + pad * 2)); big.paste(im, (pad, pad))
        a = big.getchannel('A').point(lambda v: 255 if v > 40 else 0)
        d = a.filter(ImageFilter.MaxFilter(outline * 2 + 1)).filter(ImageFilter.GaussianBlur(1)).point(lambda v: 255 if v > 90 else 0)
        sticker = Image.new('RGBA', big.size, outline_col); sticker.putalpha(d)
        sticker.alpha_composite(big); im = sticker
    return im

def draw_image(c, im, x, y, h, rot=0, alpha=1.0, shadow=None):
    """draw PIL image with its height = h logical px, top-left at x,y (before rotation about its center)"""
    w = h * im.width / im.height
    sf = pil_to_surface(im)
    def put(dx=0, dy=0, col=None):
        c.save(); c.translate(x + w / 2 + dx, y + h / 2 + dy); c.rotate(rot); c.translate(-w / 2, -h / 2)
        c.scale(w / im.width, h / im.height)
        if col is None:
            c.set_source_surface(sf, 0, 0); c.paint_with_alpha(alpha)
        else:
            c.set_source_rgba(*col); c.mask_surface(sf, 0, 0)
        c.restore()
    if shadow:
        dx, dy, col = shadow; put(dx, dy, col)
    put()
    return w

def icon(c, x, y, s, r=10, rot=0, frame=None, fw=3):
    im = Image.open(ICON).convert('RGBA').resize((int(s * S * 2), int(s * S * 2)), Image.LANCZOS)
    sf = pil_to_surface(im)
    c.save(); c.translate(x + s / 2, y + s / 2); c.rotate(rot); c.translate(-s / 2, -s / 2)
    if frame:
        rrect(c, -fw, -fw, s + fw * 2, s + fw * 2, r + fw); c.set_source_rgba(*frame); c.fill()
    rrect(c, 0, 0, s, s, r); c.save(); c.clip(); c.scale(s / im.width, s / im.height); c.set_source_surface(sf, 0, 0); c.paint(); c.restore()
    c.restore()

def soft_shadow(c_surface_fn, blur, col, offset=(0, 6)):
    """render shape via fn on a separate surface, blur it, return PIL image to composite"""
    sf = cairo.ImageSurface(cairo.FORMAT_ARGB32, W * S, H * S); cc = cairo.Context(sf); cc.scale(S, S)
    cc.translate(*offset); c_surface_fn(cc); cc.set_source_rgba(*col); cc.fill()
    im = Image.frombuffer('RGBA', (W * S, H * S), bytes(sf.get_data()), 'raw', 'BGRA', 0, 1)
    return im.filter(ImageFilter.GaussianBlur(blur * S))

def to_pil(sf):
    sf.flush()
    a = np.frombuffer(bytes(sf.get_data()), np.uint8).reshape(sf.get_height(), sf.get_width(), 4).astype(np.float32)
    al = a[..., 3:4]; rgb = np.where(al > 0, a[..., :3] * 255.0 / np.maximum(al, 1), 0)
    out = np.dstack([rgb[..., 2], rgb[..., 1], rgb[..., 0], a[..., 3]]).clip(0, 255).astype(np.uint8)
    return Image.fromarray(out, 'RGBA')

def blur_shadow(c, pathfn, blur, col, offset=(0, 6)):
    im = soft_shadow(pathfn, blur, col, offset)
    sf = pil_to_surface(im)
    c.save(); c.identity_matrix(); c.set_source_surface(sf, 0, 0); c.paint(); c.restore()

def finish(sf, name, crop=None):
    im = to_pil(sf).convert('RGB')
    if crop: im = im.crop(tuple(v * S for v in crop))
    im.save(name, quality=92)
    return im
