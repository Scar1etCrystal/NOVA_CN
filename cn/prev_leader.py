# b98 preview: orthographic front view of the 135 leader bake -- shape only
from PIL import Image, ImageDraw

LW, LH = 114, 132        # 1:1 with len=104, fw=120 px
LEND = 74                # the arc is over by here
DROP = 54                # the arc takes 49 rows: the head keeps 71 of 120 (59%)
CH = 5                   # snip off the head's far upper corner
PITCH, HW, HHT, HM = 18, 8, 10, 7    # 4.75 mm pitch, 1.98 x 2.79 mm hole, 2 mm margin

def lead_bot(u):
    if u >= LEND: return LH - 1 - DROP
    t = u * 4096 // LEND
    s = t * t >> 12
    f = 3*s - 2*(s*t >> 12)                        # smoothstep: tangent at both ends
    f += (t * (4096 - t) >> 12) * 3 // 10          # bow the ramp up a touch -- the real cut is an arc
    return LH - 1 - DROP * f // 4096

def lead_top(u):
    d = u - (LW - 1 - CH)
    return d if d > 0 else 0

def in_hole(u, v, brow):
    ph = u % PITCH
    if ph >= HW or u < 2 or u > LW - 4: return False
    if HM <= v < HM + HHT: y0, y1 = HM, HM + HHT - 1
    elif brow and LH - HM - HHT <= v < LH - HM: y0, y1 = LH - HM - HHT, LH - HM - 1
    else: return False
    return not (ph == 0 or ph == HW - 1) or (v != y0 and v != y1)

def bake():
    t = [[0]*LH for _ in range(LW)]
    for u in range(LW):
        tv, bv = lead_top(u), lead_bot(u)
        brow = bv >= LH - HM
        for v in range(tv, bv + 1):
            if u == LW - 1 and v > bv - 3: continue      # tip face, corner knocked off
            if in_hole(u, v, brow): continue
            lv = 11 - v * 4 // LH
            if v == tv or v == bv: lv -= 2
            t[u][v] = max(1, min(15, lv))
    return t

def strip_img(t, bg=(0, 0, 0, 0)):
    im = Image.new("RGBA", (LW, LH), bg)
    px = im.load()
    for u in range(LW):
        for v in range(LH):
            lv = t[u][v]
            if lv: px[u, v] = (64 + 58*lv//15, 30 + 38*lv//15, 22 + 30*lv//15, 255)
    return im

def compose(t):
    RIM, BODYH = 11, 150                     # b99: both rims carry the same thickness, as on a real cassette
    RS, HS = 21, 15                          # b101: the spool hub reaching out of the lid
    W, H = 106 + LW + 40, 12 + HS + 8 + RIM + BODYH + RIM + 12
    im = Image.new("RGBA", (W, H), (30, 32, 38, 255))
    cx, top = 20 + 53, 12 + HS + 8
    body = top + RIM
    im.alpha_composite(strip_img(t), (cx + 46, body + 4))
    d = ImageDraw.Draw(im)
    d.rectangle([cx-RS, top-HS, cx+RS, top-1], fill=(112, 114, 120, 255))             # hub barrel
    d.ellipse([cx-RS, top-HS-4, cx+RS, top-HS+4], fill=(150, 152, 158, 255))          # hub top face
    d.rectangle([cx-53, top, cx+53, top+RIM-1], fill=(96, 98, 104, 255))              # top rim
    d.rectangle([cx-53, body, cx+53, body+BODYH-1], fill=(24, 24, 26, 255))           # body
    d.rectangle([cx-50, body+2, cx-40, body+BODYH-3], fill=(214, 176, 58, 255))       # label band
    d.rectangle([cx-38, body+4, cx+50, body+BODYH-5], fill=(18, 18, 20, 255))
    d.rectangle([cx+47, body, cx+53, body+BODYH-1], fill=(150, 152, 158, 255))        # felt rail
    d.rectangle([cx-53, body+BODYH, cx+53, body+BODYH+RIM-1], fill=(96, 98, 104, 255))  # bottom rim, same as the top
    return im, (W, H)

t = bake()
im, (W, H) = compose(t)
im.resize((W*2, H*2), Image.NEAREST).save("cn/prev_leader2x.png")
strip_img(t, (24, 26, 30, 255)).resize((LW*3, LH*3), Image.NEAREST).save("cn/prev_strip.png")
print("head", LH - DROP, "/", LH, " len/width", round(LW/LH, 2))
