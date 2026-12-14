"""Layout preview of NOVA's peek strip with the b108 On/Off pill (720x480, 1:1 with the firmware).

Coordinates are copied from menu.c draw_peek(): strip 16,388 688x80; arrows 24..120 / 600..696;
pill 496,404 88x48; name centred on 304 (width 348). Pure layout check -- colours are approximations.
"""
from PIL import Image, ImageDraw, ImageFont

W, H = 720, 480
BG = (58, 60, 64)          # stand-in for the live view
ACC = (232, 176, 64)       # C_ACCENT (amber)
TXT = (238, 240, 242)

def font(sz):
    for p in ("C:/Windows/Fonts/arialbd.ttf", "C:/Windows/Fonts/arial.ttf"):
        try:
            return ImageFont.truetype(p, sz)
        except OSError:
            pass
    return ImageFont.load_default()

def ctext(d, cx, y, s, f, fill):
    w = d.textlength(s, font=f)
    d.text((cx - w / 2, y), s, font=f, fill=fill)

def strip(on=True, lab="LIVE LUT", val="5207", left="<", right=">", mode="touch"):
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    y, x0, w, h = 388, 16, 688, 80
    d.rounded_rectangle((x0, y, x0 + w, y + h), 22, fill=(48, 48, 48))
    d.rounded_rectangle((x0 + 1, y + 1, x0 + w - 1, y + h - 1), 21, fill=(20, 20, 20))
    for i, bx in enumerate((x0 + 8, x0 + w - 104)):
        d.rounded_rectangle((bx, y + 8, bx + 96, y + 72), 16, fill=(30, 30, 30))
        cx, cy = bx + 48, y + 40
        if i == 0:
            d.line((cx + 5, cy - 12, cx - 7, cy), fill=TXT, width=4)
            d.line((cx - 7, cy, cx + 5, cy + 12), fill=TXT, width=4)
        else:
            d.line((cx - 5, cy - 12, cx + 7, cy), fill=TXT, width=4)
            d.line((cx + 7, cy, cx - 5, cy + 12), fill=TXT, width=4)
    ctext(d, 304, 402, lab, font(15), ACC)
    ctext(d, 304, 424, val, font(30), TXT)
    d.rounded_rectangle((496, y + 16, 584, y + 64), 16, fill=ACC if on else (34, 34, 34))
    ctext(d, 540, y + 25, "ON" if on else "OFF", font(20), (14, 14, 14) if on else TXT)
    # no DISP hint on these pages: the firmware only draws it when there is no On/Off pill
    return im

strip(on=True).save("prev_peek_on.png")
strip(on=False, lab="KODAK", val="Portra 400", mode="keys").save("prev_peek_off.png")
print("ok")
