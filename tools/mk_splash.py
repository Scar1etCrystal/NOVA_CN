#!/usr/bin/env python3
"""mk_splash.py -- Convert an image into a:\SPLASH.BIN ("SPL1") for Lumix GX85/GX80 NOVA.

Usage:
  python mk_splash.py input.png -o SPLASH.BIN [--size 480x320] [--fit cover|contain|stretch]
                      [--mode fullscreen|centered] [--bg #000000] [--keep-alpha]
                      [--crop-alpha] [--crisp-alpha] [--frame 0|last|-1]
                      [--max-bytes 38912] [--preview preview.png]
  python mk_splash.py --demo -o SPLASH.BIN [--preview preview.png]

Encodes the image using Panasonic's hardware-native type=7 8-bit paletted RLE format
(256 x premultiplied 0xRRGGBBAA palette + 0x80 row-copy / repeat / literal stream),
verified bit-exact against postboot1 @ 0x00963238 before saving.
"""
import argparse
import os
import struct
import sys
from typing import List, Tuple
from PIL import Image, ImageDraw

MAGIC = b"SPL1"
MAX_BYTES_DEFAULT = 38 * 1024  # 38912 B (matches SPLASH_BUF_MAX in src/splash.c)


def parse_size(s: str) -> Tuple[int, int]:
    parts = s.lower().split("x")
    if len(parts) != 2:
        raise argparse.ArgumentTypeError(f"Invalid size {s!r}, expected WxH")
    w, h = int(parts[0]), int(parts[1])
    w = max(2, min(720, (w // 2) * 2))
    h = max(2, min(480, (h // 2) * 2))
    return w, h


def parse_color(s: str) -> Tuple[int, int, int]:
    s = s.lstrip("#")
    if len(s) != 6:
        raise argparse.ArgumentTypeError(f"Invalid hex color {s!r}, expected #RRGGBB")
    return int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16)


def fit_image(
    im: Image.Image,
    target_w: int,
    target_h: int,
    fit: str,
    bg: Tuple[int, int, int],
    keep_alpha: bool,
    crop_alpha: bool = False,
    crisp_alpha: bool = False,
) -> Image.Image:
    im = im.convert("RGBA")
    if crop_alpha:
        bbox = im.getbbox()
        if bbox:
            im = im.crop(bbox)
    if fit == "stretch":
        resized = im.resize((target_w, target_h), Image.Resampling.LANCZOS)
        canvas = resized
    elif fit == "cover":
        scale = max(target_w / im.width, target_h / im.height)
        nw = max(target_w, int(round(im.width * scale)))
        nh = max(target_h, int(round(im.height * scale)))
        resized = im.resize((nw, nh), Image.Resampling.LANCZOS)
        x0 = (nw - target_w) // 2
        y0 = (nh - target_h) // 2
        canvas = resized.crop((x0, y0, x0 + target_w, y0 + target_h))
    else:  # contain
        scale = min(target_w / im.width, target_h / im.height)
        nw = max(1, int(round(im.width * scale)))
        nh = max(1, int(round(im.height * scale)))
        resized = im.resize((nw, nh), Image.Resampling.LANCZOS)
        canvas = Image.new("RGBA", (target_w, target_h), (0, 0, 0, 0) if keep_alpha else (*bg, 255))
        canvas.paste(resized, ((target_w - nw) // 2, (target_h - nh) // 2), resized)

    if keep_alpha and crisp_alpha:
        px = canvas.load()
        for y in range(target_h):
            for x in range(target_w):
                r, g, b, a = px[x, y]
                px[x, y] = (r, g, b, 255) if a >= 128 else (0, 0, 0, 0)
    elif not keep_alpha:
        opaque = Image.new("RGBA", (target_w, target_h), (*bg, 255))
        canvas = Image.alpha_composite(opaque, canvas)
    return canvas


def encode_type7_rle(indices: bytes, w: int, h: int) -> bytes:
    """Encode pixel palette indices using Panasonic type=7 RLE (verified against 0x00963238)."""
    total = w * h
    assert len(indices) == total
    out = bytearray()
    lit = bytearray()

    def flush_lit():
        n = len(lit)
        i = 0
        while i < n:
            chunk = min(n - i, 65535 + 127)
            if chunk <= 126:
                out.append(chunk)
            else:
                out.append(0x7F)
                out.extend(struct.pack("<H", chunk - 127))
            out.extend(lit[i : i + chunk])
            i += chunk
        lit.clear()

    pos = 0
    while pos < total:
        # Check row copy match length
        copy_run = 0
        if pos >= w:
            limit = min(total - pos, 65535 + 255)
            p = pos
            while copy_run < limit and indices[p] == indices[p - w]:
                copy_run += 1
                p += 1

        # Check horizontal repeat length
        val = indices[pos]
        rep_limit = min(total - pos, 65535 + 127)
        rep_run = 1
        while rep_run < rep_limit and indices[pos + rep_run] == val:
            rep_run += 1

        # Choose row-copy or repeat when profitable (>= 3 pixels save bytes cleanly)
        if copy_run >= 3 and copy_run >= rep_run:
            flush_lit()
            out.append(0x80)
            if copy_run <= 254:
                out.append(copy_run)
            else:
                out.append(0xFF)
                out.extend(struct.pack("<H", copy_run - 255))
            pos += copy_run
        elif rep_run >= 3:
            flush_lit()
            if rep_run <= 126:
                out.append(0x80 | rep_run)
            else:
                out.append(0xFF)
                out.extend(struct.pack("<H", rep_run - 127))
            out.append(val)
            pos += rep_run
        else:
            lit.append(val)
            pos += 1

    flush_lit()
    return bytes(out)


def decode_type7_rle(rle: bytes, w: int, h: int) -> bytes:
    """Bit-exact replica of firmware 0x00963238 type=7 RLE decoder for self-verification."""
    total = w * h
    out = bytearray(total)
    pos = 0
    si = 0
    while pos < total:
        b = rle[si]
        si += 1
        if b == 0x80:
            cnt = rle[si]
            si += 1
            if cnt == 0xFF:
                cnt = struct.unpack_from("<H", rle, si)[0] + 255
                si += 2
            assert cnt > 0
            for _ in range(cnt):
                out[pos] = out[pos - w] if pos >= w else 0
                pos += 1
        elif b > 0x80:
            if b == 0xFF:
                cnt = struct.unpack_from("<H", rle, si)[0] + 127
                si += 2
            else:
                cnt = b & 0x7F
            val = rle[si]
            si += 1
            for _ in range(cnt):
                out[pos] = val
                pos += 1
        else:
            if b == 0x7F:
                cnt = struct.unpack_from("<H", rle, si)[0] + 127
                si += 2
            else:
                cnt = b
            assert cnt > 0
            for _ in range(cnt):
                out[pos] = rle[si]
                si += 1
                pos += 1
    assert pos == total and si == len(rle), f"pos={pos}/{total} si={si}/{len(rle)}"
    return bytes(out)


def encode_rgba_to_spl1(im: Image.Image, ncolors: int, dither: bool, mode_val: int) -> Tuple[bytes, Image.Image]:
    w, h = im.size
    assert w % 2 == 0 and h % 2 == 0
    dith = Image.Dither.FLOYDSTEINBERG if dither else Image.Dither.NONE
    alpha_extrema = im.getchannel("A").getextrema()
    if alpha_extrema[0] < 255:
        q = im.quantize(colors=ncolors, method=Image.Quantize.FASTOCTREE, dither=dith)
        raw_pal = q.getpalette("RGBA")
    else:
        q = im.convert("RGB").quantize(colors=ncolors, method=Image.Quantize.MEDIANCUT, dither=dith)
        rgb_pal = q.getpalette("RGB")
        raw_pal = []
        for i in range(len(rgb_pal) // 3):
            raw_pal.extend((rgb_pal[3 * i], rgb_pal[3 * i + 1], rgb_pal[3 * i + 2], 255))
    if len(raw_pal) < 256 * 4:
        raw_pal = raw_pal + [0] * (256 * 4 - len(raw_pal))

    # Build premultiplied 0xRRGGBBAA u32 palette (exact GX85 OSD format)
    pal_bytes = bytearray(1024)
    prev_rgba = bytearray(w * h * 4)
    for i in range(256):
        r, g, b, a = raw_pal[4 * i : 4 * i + 4]
        if a < 255:
            rp = (r * a + 127) // 255
            gp = (g * a + 127) // 255
            bp = (b * a + 127) // 255
        else:
            rp, gp, bp = r, g, b
        word = ((rp & 0xFF) << 24) | ((gp & 0xFF) << 16) | ((bp & 0xFF) << 8) | (a & 0xFF)
        struct.pack_into("<I", pal_bytes, i * 4, word)

    indices = q.tobytes()
    rle = encode_type7_rle(indices, w, h)
    # Self-verify against exact firmware decoder
    dec = decode_type7_rle(rle, w, h)
    assert dec == indices, "Self-check failed: RLE round-trip mismatch"

    # Build straight RGBA preview from decoded indices & palette
    for idx_i, pi in enumerate(dec):
        word = struct.unpack_from("<I", pal_bytes, pi * 4)[0]
        r = (word >> 24) & 0xFF
        g = (word >> 16) & 0xFF
        b = (word >> 8) & 0xFF
        a = word & 0xFF
        if 0 < a < 255:
            r = min(255, (r * 255 + a // 2) // a)
            g = min(255, (g * 255 + a // 2) // a)
            b = min(255, (b * 255 + a // 2) // a)
        elif a == 0:
            r = g = b = 0
        j = idx_i * 4
        prev_rgba[j : j + 4] = bytes((r, g, b, a))
    prev_im = Image.frombytes("RGBA", (w, h), bytes(prev_rgba))

    rle_padded = rle + b"\x00" * ((-len(rle)) % 4)
    pal_off = 24
    data_off = pal_off + 1024
    hdr = struct.pack("<4sHHHHIII", MAGIC, 7, w // 2, h // 2, mode_val, pal_off, data_off, len(rle))
    return hdr + bytes(pal_bytes) + rle_padded, prev_im


def build_demo_image(w: int, h: int) -> Image.Image:
    im = Image.new("RGBA", (w, h), (12, 13, 16, 255))
    dr = ImageDraw.Draw(im)
    for y in range(h):
        v = int(16 + 22 * (1.0 - abs((y / max(1, h - 1)) * 2.0 - 1.0)))
        dr.line([(0, y), (w - 1, y)], fill=(v, v, v + 6, 255))
    # Amber accent bar + frame
    dr.rounded_rectangle([24, 24, w - 25, h - 25], radius=18, outline=(255, 196, 0, 255), width=3)
    dr.rectangle([w // 2 - 90, h // 2 - 44, w // 2 + 90, h // 2 - 39], fill=(255, 196, 0, 255))
    dr.text((w // 2, h // 2 - 8), "LUMIX GX85  |  NOVA", fill=(245, 245, 248, 255), anchor="mm")
    dr.text((w // 2, h // 2 + 22), "SEE YOU NEXT SHOT", fill=(180, 185, 196, 255), anchor="mm")
    return im


def main() -> int:
    ap = argparse.ArgumentParser(description="Convert image to GX85 NOVA SPLASH.BIN")
    ap.add_argument("input", nargs="?", help="Input image path (png/jpg/bmp/webp)")
    ap.add_argument("-o", "--out", default="SPLASH.BIN", help="Output SPLASH.BIN path")
    ap.add_argument("--size", type=parse_size, default=(480, 320), help="Target sprite WxH (even, default 480x320)")
    ap.add_argument("--fit", choices=["cover", "contain", "stretch"], default="contain", help="Aspect resize mode")
    ap.add_argument("--mode", choices=["fullscreen", "centered"], default="fullscreen", help="On-screen display scaling")
    ap.add_argument("--bg", type=parse_color, default=(0, 0, 0), help="Background color #RRGGBB")
    ap.add_argument("--keep-alpha", action="store_true", help="Preserve transparent background instead of flattening onto --bg")
    ap.add_argument("--crop-alpha", action="store_true", help="Trim transparent outer margins before resizing")
    ap.add_argument("--crisp-alpha", action="store_true", help="Threshold resized alpha to 0/255 when --keep-alpha is set")
    ap.add_argument("--frame", default="0", help="Animated image frame index (e.g. 0, -1) or 'last' (default 0)")
    ap.add_argument("--max-bytes", type=int, default=MAX_BYTES_DEFAULT, help="Max SPLASH.BIN byte budget (default 38912)")
    ap.add_argument("--preview", help="Optional PNG path showing decoded result")
    ap.add_argument("--demo", action="store_true", help="Generate a clean demo NOVA splash image")
    args = ap.parse_args()

    if args.demo:
        src = build_demo_image(args.size[0], args.size[1])
    elif args.input:
        src = Image.open(args.input)
        n_frames = getattr(src, "n_frames", 1)
        spec = args.frame.strip().lower()
        if spec == "last":
            fidx = n_frames - 1
        else:
            try:
                fidx = int(spec, 10)
            except ValueError:
                ap.error(f"Invalid --frame value {args.frame!r}; expected integer index or 'last'")
            if fidx < 0:
                fidx += n_frames
        if fidx < 0 or fidx >= n_frames:
            ap.error(f"Frame index {args.frame!r} out of range for image with {n_frames} frame(s)")
        if n_frames > 1:
            src.seek(fidx)
    else:
        ap.error("Provide an input image or --demo")

    mode_val = 0 if args.mode == "fullscreen" else 1
    tw, th = args.size

    # Progressive search: keep full requested size without dithering first, then lower palette / scale to fit max_bytes
    candidates = []
    for scale in (1.0, 0.85, 0.72, 0.60, 0.50):
        cw = max(32, (int(round(tw * scale)) // 2) * 2)
        ch = max(32, (int(round(th * scale)) // 2) * 2)
        for dither in ([False] if args.crisp_alpha else [True, False] if scale == 1.0 else [False]):
            for ncol in (256, 160, 96, 64, 32):
                candidates.append((cw, ch, ncol, dither))

    best = None
    for cw, ch, ncol, dither in candidates:
        im = fit_image(src, cw, ch, args.fit, args.bg, args.keep_alpha, args.crop_alpha, args.crisp_alpha)
        blob, prev = encode_rgba_to_spl1(im, ncol, dither, mode_val)
        if best is None or len(blob) < len(best[0]):
            best = (blob, prev, cw, ch, ncol, dither)
        if len(blob) <= args.max_bytes:
            best = (blob, prev, cw, ch, ncol, dither)
            break

    blob, prev, cw, ch, ncol, dither = best
    if len(blob) > args.max_bytes:
        print(f"ERROR: Could not fit under {args.max_bytes} B (smallest: {len(blob)} B)", file=sys.stderr)
        return 2

    os.makedirs(os.path.dirname(os.path.abspath(args.out)) or ".", exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(blob)
    if args.preview:
        os.makedirs(os.path.dirname(os.path.abspath(args.preview)) or ".", exist_ok=True)
        prev.save(args.preview)

    print(f"Wrote {args.out}: {len(blob)} B / {args.max_bytes} B budget | {cw}x{ch} type=7 {ncol} colors dither={dither} mode={args.mode}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
