"""S9-style menu tab icons, redrawn as NOVA's own vector art (pass eveS9UI).

Drawn on a 45 x 38 design grid (the grid of the S9 manual's tab pictograms, refs/s9man/img/icon_*.png were the model for
proportions only; nothing is traced or copied) with PIL primitives at 16x supersampling, then reduced to the target size.
Solid filled shapes, rounded joints, the visual weight of the S9 set. Used by mkassets.py (icons_S9[] / S9I_* enum)."""
from PIL import Image, ImageDraw
import math
SS = 16
GW, GH = 45, 38


class Pen:
    def __init__(self):
        self.im = Image.new('L', (GW * SS, GH * SS), 0); self.d = ImageDraw.Draw(self.im)
    def P(self, pts): return [(x * SS, y * SS) for x, y in pts]
    def poly(self, pts, v=255): self.d.polygon(self.P(pts), fill=v)
    def rect(self, x0, y0, x1, y1, r=0, v=255):
        if r: self.d.rounded_rectangle((x0 * SS, y0 * SS, x1 * SS, y1 * SS), radius=r * SS, fill=v)
        else: self.d.rectangle((x0 * SS, y0 * SS, x1 * SS, y1 * SS), fill=v)
    def frame(self, x0, y0, x1, y1, t, r=0, v=255):
        self.rect(x0, y0, x1, y1, r, v); self.rect(x0 + t, y0 + t, x1 - t, y1 - t, max(0, r - t), 0 if v else 255)
    def disc(self, cx, cy, r, v=255): self.d.ellipse(((cx - r) * SS, (cy - r) * SS, (cx + r) * SS, (cy + r) * SS), fill=v)
    def ring(self, cx, cy, r, t, v=255): self.disc(cx, cy, r, v); self.disc(cx, cy, r - t, 0)
    def line(self, x0, y0, x1, y1, w, v=255):
        self.d.line(self.P([(x0, y0), (x1, y1)]), fill=v, width=int(w * SS)); self.disc(x0, y0, w / 2, v); self.disc(x1, y1, w / 2, v)
    def arc(self, cx, cy, r, a0, a1, w, v=255):
        self.d.arc(((cx - r) * SS, (cy - r) * SS, (cx + r) * SS, (cy + r) * SS), a0, a1, fill=v, width=int(w * SS))
    def text(self, x, y, s, size, v=255, font='/usr/share/fonts/noto/NotoSans-Bold.ttf', sx=1.0):
        from PIL import ImageFont
        f = ImageFont.truetype(font, int(size * SS))
        bb = f.getbbox(s); t = Image.new('L', (bb[2] - bb[0] + 4, bb[3] - bb[1] + 4), 0)
        ImageDraw.Draw(t).text((-bb[0] + 2, -bb[1] + 2), s, font=f, fill=v)
        if sx != 1.0: t = t.resize((max(1, int(t.width * sx)), t.height), Image.LANCZOS)
        self.im.paste(255, (int(x * SS - t.width / 2), int(y * SS - t.height / 2)), t)
    def dots3(self, y=33, r=3.3):
        for x in (11.5, 22.5, 33.5): self.disc(x, y, r)
    def out(self, w, h):
        return self.im.resize((w, h), Image.LANCZOS)


def camera(p, x0=2, y0=2, x1=43, y1=36, hole=True):
    w = x1 - x0; h = y1 - y0
    p.poly([(x0 + w * .30, y0 + h * .20), (x0 + w * .37, y0), (x0 + w * .63, y0), (x0 + w * .70, y0 + h * .20)])
    p.rect(x0, y0 + h * .17, x1, y1, r=w * .09)
    if hole:
        cx, cy = x0 + w / 2, y0 + h * .58; r = min(w, h) * .28
        p.disc(cx, cy, r, 0)


def movie(p, x0=2, y0=1, x1=43, y1=37, dots=False):
    w = x1 - x0; h = y1 - y0
    p.disc(x0 + w * .36, y0 + h * .22, h * .20); p.disc(x0 + w * .70, y0 + h * .22, h * .20)
    p.rect(x0 + w * .22, y0 + h * .48, x0 + w * .88, y1, r=1.5)
    p.poly([(x0, y0 + h * .55), (x0 + w * .24, y0 + h * .66), (x0 + w * .24, y0 + h * .86), (x0, y0 + h * .97)])


def gear(p, cx=22.5, cy=19, ro=18.5, ri=13, hole=6.2, teeth=8):
    pts = []
    n = teeth * 10
    for k in range(n):
        a = 2 * math.pi * k / n - math.pi / 2
        ph = k % 10
        r = ro if 3 <= ph <= 8 else ri
        pts.append((cx + r * math.cos(a), cy + r * math.sin(a)))
    p.poly(pts); p.disc(cx, cy, ri - .5); p.disc(cx, cy, hole, 0)


def wrench(p, sx=0, sy=0, s=1.0):
    def T(x, y): return (sx + x * s, sy + y * s)
    # handle from lower left to the head at upper right
    ang = math.radians(-45); hw = 3.4 * s
    ax, ay = T(6, 33); bx, by = T(29, 10)
    dx, dy = math.cos(ang), math.sin(ang); nx, ny = -dy, dx
    p.poly([(ax + nx * hw, ay + ny * hw), (bx + nx * hw, by + ny * hw), (bx - nx * hw, by - ny * hw), (ax - nx * hw, ay - ny * hw)])
    p.disc(ax, ay, hw)
    hx, hy = T(32, 8.5); p.disc(hx, hy, 8.6 * s)
    # open jaw: a slot from the centre out to the upper right
    w = 3.1 * s; e = 12 * s; ox, oy = hx - 0.5 * s, hy + 0.5 * s
    ux, uy = 0.7071, -0.7071; vx, vy = 0.7071, 0.7071
    p.poly([(ox - vx * w, oy - vy * w), (ox + ux * e - vx * w, oy + uy * e - vy * w), (ox + ux * e + vx * w, oy + uy * e + vy * w), (ox + vx * w, oy + vy * w)], 0)
    p.disc(ox, oy, w, 0)


def person(p, cx=22.5, s=1.0, dx=0):
    p.disc(cx + dx, 10.5, 8.6 * s)
    p.d.pieslice(((cx + dx - 17 * s) * SS, 21 * SS, (cx + dx + 17 * s) * SS, (21 + 32 * s) * SS), 180, 360, fill=255)


def play_rect(p, x0=3, y0=4, x1=42, y1=34, t=2.6):
    p.frame(x0, y0, x1, y1, t)
    cy = (y0 + y1) / 2; h = (y1 - y0) * .30
    p.poly([(x0 + (x1 - x0) * .38, cy - h), (x0 + (x1 - x0) * .38, cy + h), (x0 + (x1 - x0) * .66, cy)])


def brackets(p, x0=3, y0=5, x1=42, y1=33, L=6, t=2.2):
    for (x, y, sx, sy) in ((x0, y0, 1, 1), (x1, y0, -1, 1), (x0, y1, 1, -1), (x1, y1, -1, -1)):
        p.rect(min(x, x + sx * L), min(y, y + sy * t), max(x, x + sx * L), max(y, y + sy * t))
        p.rect(min(x, x + sx * t), min(y, y + sy * L), max(x, x + sx * t), max(y, y + sy * L))


def iq(p):      # "image quality": arrow head with a dot grid fading to the right
    p.poly([(3, 19), (16, 4.5), (16, 33.5)])
    for i, (x, n) in enumerate(((17.5, 5), (24.5, 3), (31.5, 1))):
        s = 4.8; st = 6.0
        for k in range(n):
            y = 19 - (n * st - (st - s)) / 2 + k * st
            p.rect(x, y, x + s, y + s)


def wifi(p, x0, y1, r0=7, step=7, n=3, t=3.2):
    for k in range(n):
        r = r0 + k * step
        p.arc(x0, y1, r, 270, 360, t)


ICONS = {}
def icon(name):
    def deco(f): ICONS[name] = f; return f
    return deco

@icon('photo')
def _(p): camera(p)
@icon('video')
def _(p): movie(p)
@icon('custom')
def _(p): gear(p)
@icon('setup')
def _(p): wrench(p, 1, 1, 1.0)
@icon('mymenu')
def _(p): person(p)
@icon('playback')
def _(p): play_rect(p)
@icon('nova')                       # NOVA: four-point star with a small companion (not an S9 tab; drawn in the same weight)
def _(p):
    def star(cx, cy, r, w):
        p.poly([(cx, cy - r), (cx + w, cy - w), (cx + r, cy), (cx + w, cy + w), (cx, cy + r), (cx - w, cy + w), (cx - r, cy), (cx - w, cy - w)])
    star(19, 21, 16, 4.2); star(36, 8, 6.5, 1.8)
@icon('iq')
def _(p): iq(p)
@icon('focus')
def _(p):
    brackets(p, 3, 5, 42, 33, 8, 3.0); p.text(22.5, 19, 'FOCUS', 10.5, sx=.80)
@icon('af')
def _(p):
    brackets(p, 3, 4, 42, 34, 8, 3.0); p.text(22.5, 19.5, 'AF', 18, font='/usr/share/fonts/noto/NotoSans-Bold.ttf')
@icon('flash')
def _(p): p.poly([(26, 2), (11, 21), (21, 21), (17, 36), (34, 15), (24, 15), (29, 2)])
@icon('photo_other')
def _(p): camera(p, 8, 1, 37, 25); p.dots3(32.5, 3.6)
@icon('film')
def _(p):
    p.rect(4, 2, 41, 36)
    p.rect(11, 6, 34, 32, v=0)
    for k in range(6):
        y = 3.5 + k * 5.5; p.rect(5.5, y, 8.6, y + 3, v=0); p.rect(36.4, y, 39.5, y + 3, v=0)
@icon('audio')
def _(p):
    p.rect(16.5, 1, 28.5, 24, r=6)
    p.arc(22.5, 15, 11, 0, 180, 2.6); p.rect(21.2, 26, 23.8, 33); p.rect(15, 33, 30, 35.6)
@icon('video_other')
def _(p):
    p.rect(4, 3, 31, 22, r=1.5); p.poly([(30, 9), (42, 3.5), (42, 21.5), (30, 16)]); p.dots3(32.5, 3.6)
@icon('operation')
def _(p):
    p.arc(22.5, 25, 17, 200, 340, 2.4)
    p.poly([(4.5, 19.5), (11, 15.5), (5, 13)])
    p.d.pieslice(((22.5 - 12) * SS, (34 - 12) * SS, (22.5 + 12) * SS, (34 + 12) * SS), 180, 360, fill=255)
    for k in range(9):
        a = math.radians(180 + 10 + k * 20)
        p.line(22.5 + 12 * math.cos(a), 34 + 12 * math.sin(a), 22.5 + 14.5 * math.cos(a), 34 + 14.5 * math.sin(a), 1.8)
    p.rect(8, 34, 37, 36.5)
@icon('monitor')
def _(p):
    p.poly([(14, 8), (17, 3), (28, 3), (31, 8)]); p.frame(3, 7, 42, 35, 3, r=2.5); p.rect(9, 12.5, 36, 29.5)
@icon('monitor_photo')
def _(p):
    p.poly([(14, 8), (17, 3), (28, 3), (31, 8)]); p.frame(3, 7, 42, 35, 3, r=2.5); p.rect(9, 12.5, 36, 29.5)
    p.rect(25, 19, 45, 38, v=0); camera(p, 27, 21, 45, 37)
@icon('monitor_video')
def _(p):
    p.poly([(14, 8), (17, 3), (28, 3), (31, 8)]); p.frame(3, 7, 42, 35, 3, r=2.5); p.rect(9, 12.5, 36, 29.5)
    p.rect(24, 19, 45, 38, v=0); movie(p, 26, 21, 45, 37)
@icon('inout')
def _(p): p.rect(3, 21, 17, 36); wifi(p, 3, 21, 9, 8, 3, 3.8)
@icon('lens')
def _(p): p.ring(22.5, 19, 17, 2.6); p.ring(22.5, 19, 12.5, 2.6); p.disc(16.5, 13, 3.6)
@icon('card')
def _(p):
    p.poly([(5, 2), (32, 2), (40, 10), (40, 36), (5, 36)]); p.poly([(8, 5), (31, 5), (37, 11), (37, 33), (8, 33)], 0)
    p.poly([(22.5, 4), (28, 11), (17, 11)])
@icon('setting')
def _(p):
    p.ring(22.5, 19, 10.5, 4.6)
    for k in range(8):
        a = math.radians(k * 45 - 90); p.line(22.5 + 10 * math.cos(a), 19 + 10 * math.sin(a), 22.5 + 17 * math.cos(a), 19 + 17 * math.sin(a), 4.6)
@icon('setup_other')
def _(p): wrench(p, 6, -1, .72); p.dots3(32.5, 3.6)
def _page(p, digit):
    person(p, 19, .92, 0); p.text(38, 26, digit, 17, font='/usr/share/fonts/noto/NotoSans-Regular.ttf')
@icon('page1')
def _(p): _page(p, '1')
@icon('page2')
def _(p): _page(p, '2')
@icon('page3')
def _(p): _page(p, '3')
@icon('edit')
def _(p):
    p.poly([(9, 28), (31, 6), (37, 12), (15, 34)]); p.poly([(7, 30), (13, 36), (4, 38.5)]); p.poly([(33, 4), (36, 1), (42, 7), (39, 10)])
@icon('pb_mode')
def _(p):
    p.frame(10, 9, 42, 36, 2.2); p.rect(3, 2, 36, 29); p.rect(5.4, 4.4, 33.6, 26.6, v=0); p.poly([(15, 9), (15, 22), (25, 15.5)])
@icon('pb_process')
def _(p):
    p.frame(2, 9, 40, 36, 2.2); p.poly([(6, 32), (14, 22), (20, 28), (24, 25), (30, 32)]); p.disc(12, 16, 2.4)
    p.poly([(24, 24), (38, 6), (42, 10), (28, 28)]); p.poly([(23, 25), (27, 29), (21, 31)])
@icon('pb_info')
def _(p):
    p.frame(2, 8, 40, 36, 2.2); p.poly([(22, 24), (36, 6), (40, 10), (26, 28)]); p.poly([(21, 25), (25, 29), (19, 31)])
    for x in (8, 14, 20, 26, 32): p.rect(x, 30, x + 3.2, 33)
@icon('pb_edit')
def _(p):
    p.ring(12, 29, 5.6, 2.2); p.ring(23, 31, 5.6, 2.2); p.line(15, 25, 38, 2, 2.6); p.line(20, 26.5, 28, 1, 2.6)
@icon('pb_other')
def _(p): play_rect(p, 6, 1, 39, 24, 2.4); p.dots3(32.5, 3.6)
# NOVA sub-tabs (same weight)
@icon('n_film')                 # film canister
def _(p):
    p.rect(9, 1.5, 25, 5.5, r=1); p.rect(6, 5, 28, 33, r=3); p.rect(9, 32.5, 25, 36.5, r=1)
    p.rect(26, 10, 43, 28)
    for x in (29, 34, 39): p.rect(x, 11.5, x + 2.4, 14, v=0); p.rect(x, 24, x + 2.4, 26.5, v=0)
@icon('n_lut')
def _(p): p.frame(2, 7, 43, 31, 2.4, r=2); p.text(22.5, 19, 'LUT', 14, font='/usr/share/fonts/noto/NotoSans-Bold.ttf')
@icon('n_video')
def _(p): movie(p, 3, 4, 42, 34)
@icon('n_expo')
def _(p):
    p.frame(3, 3, 42, 35, 2.6, r=2); p.poly([(5.6, 32.4), (39.4, 5.6), (39.4, 32.4)])
    p.rect(9, 12, 21, 15); p.rect(13.5, 7.5, 16.5, 19.5); p.rect(26, 24, 37, 27, v=0)
@icon('n_overlay')
def _(p):
    brackets(p, 3, 4, 42, 34, 7, 2.4)
    for x in (16.5, 28.5): p.rect(x - .9, 9, x + .9, 29)
    for y in (14, 24): p.rect(9, y - .9, 36, y + .9)
@icon('n_interface')
def _(p):
    for k, (y, x) in enumerate(((8, 28), (19, 14), (30, 32))):
        p.rect(4, y - 1.4, 41, y + 1.4); p.disc(x, y, 4.6)
@icon('n_tools')
def _(p):
    wrench(p, 0, 0, 1.0)
@icon('back')                   # return arrow of the S9 soft key
def _(p):
    p.arc(26, 19, 11, 270, 450, 3.0); p.rect(12, 6.5, 26, 9.5); p.rect(12, 28.5, 26, 31.5)
    p.poly([(4, 8), (13, 1.5), (13, 14.5)])


def render(name, w, h):
    p = Pen(); ICONS[name](p); return p.out(w, h)
