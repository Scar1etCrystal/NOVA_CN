#!/usr/bin/env python3
"""mk_shutter_wav.py -- Convert any WAV (or ffmpeg-supported audio) into a:\SHUTTER.WAV for GX85 NOVA.

Usage:
  python mk_shutter_wav.py input.wav -o SHUTTER.WAV [--max-ms 680] [--gain-db -1.0] [--no-trim]
  python mk_shutter_wav.py --demo -o SHUTTER.WAV

Output format (camera DMA exact match):
  48,000 Hz, 16-bit signed LE, mono uncompressed PCM WAV (max 65,536 B / 682.67 ms PCM payload).
"""
import argparse
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import wave
import numpy as np

MAX_PCM_BYTES = 78 * 1024  # 79872 B (matches SHUTSND_PCM_MAX in src/shutsnd.c)
TARGET_RATE = 48000


def read_wav_mono_float(path: str) -> tuple[np.ndarray, int]:
    with open(path, "rb") as f:
        raw = f.read()
    if len(raw) < 12 or raw[:4] != b"RIFF" or raw[8:12] != b"WAVE":
        raise ValueError("Not a RIFF/WAVE file")

    pos = 12
    fmt = None
    data = None
    while pos + 8 <= len(raw):
        cid = raw[pos : pos + 4]
        csz = struct.unpack_from("<I", raw, pos + 4)[0]
        pos += 8
        chunk = raw[pos : pos + csz]
        if cid == b"fmt ":
            fmt = chunk
        elif cid == b"data":
            data = chunk
        pos += csz + (csz & 1)

    if fmt is None or data is None or len(fmt) < 16:
        raise ValueError("Missing fmt/data chunk in WAV")

    audio_fmt, ch, rate, _, block_align, bits = struct.unpack_from("<HHIIHH", fmt, 0)
    if audio_fmt == 0xFFFE and len(fmt) >= 40:  # WAVE_FORMAT_EXTENSIBLE
        subfmt = struct.unpack_from("<H", fmt, 24)[0]
        audio_fmt = subfmt

    if audio_fmt == 1:
        if bits == 8:
            arr = (np.frombuffer(data, dtype=np.uint8).astype(np.float64) - 128.0) / 128.0
        elif bits == 16:
            n = (len(data) // 2) * 2
            arr = np.frombuffer(data[:n], dtype="<i2").astype(np.float64) / 32768.0
        elif bits == 24:
            n = len(data) // 3
            b = np.frombuffer(data[: n * 3], dtype=np.uint8).reshape(n, 3).astype(np.int32)
            v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
            v = np.where(v & 0x800000, v - 0x1000000, v)
            arr = v.astype(np.float64) / 8388608.0
        elif bits == 32:
            n = (len(data) // 4) * 4
            arr = np.frombuffer(data[:n], dtype="<i4").astype(np.float64) / 2147483648.0
        else:
            raise ValueError(f"Unsupported PCM bit depth: {bits}")
    elif audio_fmt == 3 and bits == 32:
        n = (len(data) // 4) * 4
        arr = np.frombuffer(data[:n], dtype="<f4").astype(np.float64)
    else:
        raise ValueError(f"Unsupported WAV encoding fmt={audio_fmt} bits={bits}")

    frames = len(arr) // ch
    arr = arr[: frames * ch].reshape(frames, ch)
    mono = arr.mean(axis=1)
    return mono, rate


def _win_to_wsl_path(p: str) -> str:
    ap = os.path.abspath(p)
    if len(ap) >= 2 and ap[1] == ":":
        drv = ap[0].lower()
        rest = ap[2:].replace("\\", "/")
        return f"/mnt/{drv}{rest}"
    return ap.replace("\\", "/")


def load_audio(path: str) -> tuple[np.ndarray, int]:
    if path.lower().endswith(".wav"):
        try:
            return read_wav_mono_float(path)
        except ValueError:
            pass
    ff = shutil.which("ffmpeg")
    if ff:
        with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
            tmp_wav = tf.name
        try:
            subprocess.run(
                [ff, "-y", "-i", path, "-ac", "1", "-ar", str(TARGET_RATE), "-c:a", "pcm_s16le", tmp_wav],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            return read_wav_mono_float(tmp_wav)
        finally:
            if os.path.exists(tmp_wav):
                os.remove(tmp_wav)
    wsl = shutil.which("wsl")
    if wsl:
        with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
            tmp_wav = tf.name
        try:
            subprocess.run(
                [wsl, "ffmpeg", "-y", "-i", _win_to_wsl_path(path), "-ac", "1", "-ar", str(TARGET_RATE), "-c:a", "pcm_s16le", _win_to_wsl_path(tmp_wav)],
                check=True,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
            )
            return read_wav_mono_float(tmp_wav)
        finally:
            if os.path.exists(tmp_wav):
                os.remove(tmp_wav)
    return read_wav_mono_float(path)


def make_demo_shutter() -> tuple[np.ndarray, int]:
    """Synthesize a crisp dual-curtain mechanical SLR shutter sound (~145 ms at 48 kHz)."""
    dur = 0.145
    n = int(TARGET_RATE * dur)
    t = np.arange(n, dtype=np.float64) / TARGET_RATE
    rng = np.random.default_rng(42)
    noise = rng.standard_normal(n)

    # First curtain release: sharp high-mid click + body resonance
    c1 = np.exp(-t / 0.0055) * (0.65 * noise + 0.35 * np.sin(2 * np.pi * 1350 * t))
    body = np.exp(-t / 0.024) * 0.40 * np.sin(2 * np.pi * 240 * t)
    # Second curtain stop at 42 ms
    t2 = np.maximum(0.0, t - 0.042)
    m2 = (t >= 0.042).astype(np.float64)
    c2 = m2 * np.exp(-t2 / 0.009) * (0.55 * noise + 0.30 * np.sin(2 * np.pi * 880 * t2))
    sig = c1 + body + 0.85 * c2
    return sig, TARGET_RATE


def process_shutter(mono: np.ndarray, src_rate: int, max_ms: float, gain_db: float, trim: bool) -> bytes:
    if src_rate != TARGET_RATE:
        new_n = max(1, int(round(len(mono) * TARGET_RATE / src_rate)))
        x_old = np.linspace(0.0, 1.0, len(mono), endpoint=False)
        x_new = np.linspace(0.0, 1.0, new_n, endpoint=False)
        mono = np.interp(x_new, x_old, mono)

    # DC removal
    mono = mono - np.mean(mono)

    if trim and len(mono) > 0:
        peak = np.max(np.abs(mono))
        thresh = max(1e-4, peak * (10.0 ** (-48.0 / 20.0)))
        idx = np.flatnonzero(np.abs(mono) >= thresh)
        if len(idx) > 0:
            pre = max(0, idx[0] - int(0.002 * TARGET_RATE))
            post = min(len(mono), idx[-1] + int(0.008 * TARGET_RATE))
            mono = mono[pre:post]

    max_samples = min(MAX_PCM_BYTES // 2, max(960, int(round(max_ms * TARGET_RATE / 1000.0))))
    if len(mono) > max_samples:
        mono = mono[:max_samples]
    elif len(mono) < 960:
        mono = np.pad(mono, (0, 960 - len(mono)))

    # Align length to 32-sample (64-byte) multiple without exceeding MAX_PCM_BYTES // 2
    aligned_n = min(MAX_PCM_BYTES // 2, ((len(mono) + 31) // 32) * 32)
    if aligned_n > len(mono):
        mono = np.pad(mono, (0, aligned_n - len(mono)))
    else:
        mono = mono[:aligned_n]

    # Peak normalize + smooth 2 ms fade-in / 8 ms fade-out to avoid DAC pops
    peak = np.max(np.abs(mono))
    if peak > 0:
        mono = mono * ((10.0 ** (gain_db / 20.0)) / peak)

    fin = min(len(mono), int(0.002 * TARGET_RATE))
    fout = min(len(mono), int(0.008 * TARGET_RATE))
    if fin > 1:
        mono[:fin] *= np.linspace(0.0, 1.0, fin)
    if fout > 1:
        mono[-fout:] *= np.linspace(1.0, 0.0, fout)

    pcm16 = np.clip(np.round(mono * 32767.0), -32768, 32767).astype("<i2")
    return pcm16.tobytes()


def main() -> int:
    ap = argparse.ArgumentParser(description="Convert audio to GX85 NOVA SHUTTER.WAV (48kHz 16-bit mono PCM)")
    ap.add_argument("input", nargs="?", help="Input audio file (.wav, or .mp3/.m4a/.ogg with ffmpeg)")
    ap.add_argument("-o", "--out", default="SHUTTER.WAV", help="Output SHUTTER.WAV path")
    ap.add_argument("--max-ms", type=float, default=830.0, help="Maximum duration in ms (max 832.0 ms, default 830)")
    ap.add_argument("--gain-db", type=float, default=-1.0, help="Normalized peak level dBFS (default -1.0)")
    ap.add_argument("--no-trim", action="store_true", help="Disable leading/trailing silence trimming")
    ap.add_argument("--demo", action="store_true", help="Synthesize a demo mechanical shutter click SHUTTER.WAV")
    args = ap.parse_args()

    if args.demo:
        mono, rate = make_demo_shutter()
    elif args.input:
        mono, rate = load_audio(args.input)
    else:
        ap.error("Provide an input file or --demo")

    pcm = process_shutter(mono, rate, min(args.max_ms, 832.0), args.gain_db, not args.no_trim)
    assert len(pcm) <= MAX_PCM_BYTES and len(pcm) >= 1920

    os.makedirs(os.path.dirname(os.path.abspath(args.out)) or ".", exist_ok=True)
    with wave.open(args.out, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(TARGET_RATE)
        wf.writeframes(pcm)

    dur_ms = (len(pcm) / (TARGET_RATE * 2)) * 1000.0
    print(f"Wrote {args.out}: 48000 Hz 16-bit mono PCM, {len(pcm)} B / {MAX_PCM_BYTES} B budget ({dur_ms:.2f} ms)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
