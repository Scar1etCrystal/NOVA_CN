#!/usr/bin/env python3
"""Generate src/filmdb.c + src/filmdb.h: what the film shelf shows for every NOVA look, in the order of src/looks.c.

The shelf is a port of the M-Film film OS (github HNGSeries/mfilm-canon-film-simulation, ml-dev/filmos): canisters with
procedural labels. Labels use M-Film's vocabulary (tools/catalog.py): a style (BAND, CAP, STRIPES), five inks as
(ramp, level) on M-Film's palette ramps, the small line on top, the name, the big number, the line under it. The
eight films M-Film paints by hand (fos_film.c paint_label) keep their own painter (painter 1..8). Looks inspired by a
film M-Film knows take its label and description; the rest (Lumix styles, cinema stocks, recipes) get labels in the
same vocabulary designed here.

Ratings (1..5 dots, 0 = not applicable, as M-Film's grain / punch / colour / warmth):
  grain  from the box speed with M-Film's rule (genfilms.py), 1 for the camera's own styles
  punch  from the tone curve: output range across the two stops around middle grey, against the camera's Standard
  colour from saturation x mean sector saturation; 0 for monochrome
  warmth from the sector gains of the warm axes (red .. yellow) against the cool ones (teal .. sky); 0 for monochrome
  M-Film's own eight films keep M-Film's numbers.
Also writes the canister shading profiles (fos_film.c build_profiles, evaluated here so the camera needs no floats).

Build 2: reads the look list from gen/mklooks.py (all_looks) and the LUTs from out/NOVALUTS.BIN; ratings of LUT films
(punch / colour / warmth) are computed from the 9^3 table as the camera applies it (lut_metrics); kind is LUT / Recipe
for films, Camera / Formula for the Lumix styles.
"""
import math, os, re, sys
HERE = os.path.dirname(os.path.abspath(__file__)); SRC = os.path.join(HERE, '..', 'src')
sys.path.insert(0, HERE)
import looks_lib as LL

GRAY, METAL, AMBER, RED, ORANGE, CRIMSON, GREEN, VIOLET, BLUE, LEADER = range(10)
BAND, CAP, STRIPES = range(3)
SHELVES = ['FAVS', 'COLOUR', 'SLIDE', 'B&W', 'CINE', 'LUMIX', 'CREATIVE', 'CARD']
SH = {n: i for i, n in enumerate(SHELVES)}
W, K = (GRAY, 238), (GRAY, 22); YEL, KRED = (AMBER, 190), (RED, 150)


def L(style, bg, band, accent, text, num, top, word, num_s, sub='', leader=0):
    return dict(style=style, bg=bg, band=band, accent=accent, text=text, num=num, top=top, word=word, num_s=num_s, sub=sub, leader=leader)


# ---- M-Film's catalog (tools/catalog.py), verbatim ----
def portra(num, sub=''): return L(CAP, (GRAY, 226), YEL, KRED, K, K, 'KODAK PROFESSIONAL', 'PORTRA', num, sub)
def superia(num, band, word='SUPERIA', sub=''): return L(BAND, (GREEN, 140), band, W, W, W, 'FUJIFILM', word, num, sub)
def ilford(word, num, accent, sub=''): return L(BAND, (GRAY, 236), (GRAY, 20), accent, W, (GRAY, 20), 'ILFORD', word, num, sub, leader=52)
def rollei(word, num, band, sub=''): return L(BAND, K, band, (GRAY, 230), W, (GRAY, 230), 'ROLLEI', word, num, sub, leader=50)
def provia(num, bg, sub): return L(STRIPES, bg, bg, (GREEN, 170), W, (GREEN, 190), 'FUJICHROME', 'PROVIA', num, sub)


LABELS = {
    'cinestill400t': L(STRIPES, (GRAY, 20), (GRAY, 20), KRED, W, W, '', 'CINESTILL', '400T', 'CINE'),
    'portra160': portra('160'), 'portra800': portra('800'), 'portra160nc': portra('160', 'NC'), 'portra160vc': portra('160', 'VC'),
    'portra400nc': portra('400', 'NC'), 'portra400vc': portra('400', 'VC'), 'portra400uc': portra('400', 'UC'),
    'elite200': L(BAND, YEL, (RED, 148), (RED, 148), W, K, 'KODAK', 'ELITE', '200', 'COLOR'),
    'elite400': L(BAND, YEL, (RED, 148), (RED, 148), W, K, 'KODAK', 'ELITE', '400', 'COLOR'),
    'pro160c': L(BAND, (GRAY, 236), (GREEN, 110), (GREEN, 110), W, (GREEN, 90), 'FUJICOLOR', 'PRO', '160', '160C'),
    'pro400h': L(BAND, (GRAY, 236), (GREEN, 110), (GREEN, 110), W, (GREEN, 90), 'FUJICOLOR', 'PRO', '400', '400H'),
    'pro800z': L(BAND, (GRAY, 236), (GREEN, 110), (GREEN, 110), W, (GREEN, 90), 'FUJICOLOR', 'PRO', '800', '800Z'),
    'reala100': L(STRIPES, (BLUE, 110), (BLUE, 110), (GREEN, 150), W, W, 'FUJICOLOR', 'REALA', '100'),
    'superia100': superia('100', (RED, 140)), 'superia200': superia('200', (GREEN, 70)), 'superia800': superia('800', (VIOLET, 100)),
    'superia1600': superia('1600', (GRAY, 24)), 'xtra800': superia('800', (VIOLET, 100), 'X-TRA', 'SUPERIA'),
    'vista200': L(BAND, (RED, 150), (ORANGE, 175), W, K, W, 'AGFA', 'VISTA', '200'),
    'ultra100': L(BAND, (CRIMSON, 120), (ORANGE, 175), W, K, W, 'AGFA', 'ULTRA', '100', 'COLOR'),
    'redscale100': L(BAND, (RED, 150), K, (ORANGE, 185), W, K, 'LOMOGRAPHY', 'REDSCALE', '100'),
    'velvia100': L(STRIPES, (VIOLET, 140), (VIOLET, 140), (VIOLET, 225), W, (VIOLET, 225), 'FUJICHROME', 'VELVIA', '100', 'RVP 100'),
    'provia100f': provia('100', (BLUE, 140), 'RDP III'), 'provia400f': provia('400', (BLUE, 110), 'RHP III'), 'provia400x': provia('400', (BLUE, 80), 'RXP'),
    'astia100f': L(STRIPES, (ORANGE, 150), (ORANGE, 150), (AMBER, 215), W, (AMBER, 215), 'FUJICHROME', 'ASTIA', '100', 'RAP F'),
    'sensia100': L(STRIPES, (GREEN, 110), (GREEN, 110), (AMBER, 200), W, (AMBER, 200), 'FUJICHROME', 'SENSIA', '100'),
    'kodachrome25': L(BAND, YEL, (RED, 148), (RED, 148), W, K, 'KODAK', 'KODACHROME', '25', 'KM'),
    'kodachrome64': L(BAND, YEL, (RED, 148), (RED, 148), W, K, 'KODAK', 'KODACHROME', '64', 'KR'),
    'kodachrome200': L(BAND, YEL, (RED, 148), (RED, 148), W, K, 'KODAK', 'KODACHROME', '200', 'KL'),
    'e100gx': L(STRIPES, K, K, YEL, W, W, 'KODAK PROFESSIONAL', 'EKTACHROME', '100', 'E100GX'),
    'e100vs': L(STRIPES, K, K, (RED, 160), W, W, 'KODAK PROFESSIONAL', 'EKTACHROME', '100', 'E100VS'),
    'elitechrome200': L(STRIPES, (BLUE, 120), (BLUE, 120), YEL, W, YEL, 'KODAK', 'ELITE', '200', 'CHROME'),
    'elitechrome400': L(STRIPES, (BLUE, 95), (BLUE, 95), YEL, W, YEL, 'KODAK', 'ELITE', '400', 'CHROME'),
    'extracolor100': L(STRIPES, (BLUE, 120), (BLUE, 120), YEL, W, W, 'KODAK ELITE', 'EXTRACOLOR', '100'),
    'precisa100': L(STRIPES, (BLUE, 100), (BLUE, 100), (ORANGE, 180), W, (ORANGE, 190), 'AGFA', 'PRECISA', '100', 'CT'),
    'elite100xpro': L(BAND, K, (CRIMSON, 120), KRED, W, W, 'KODAK', 'ELITE', '100', 'X-PRO'),
    'superia200xpro': L(BAND, (GREEN, 70), (CRIMSON, 120), W, W, W, 'FUJIFILM', 'SUPERIA', '200', 'X-PRO'),
    'xproslide200': L(STRIPES, K, K, (VIOLET, 170), W, (VIOLET, 190), 'LOMOGRAPHY', 'X-PRO', '200', 'SLIDE'),
    'tmax100': L(BAND, YEL, K, K, YEL, K, 'KODAK PROFESSIONAL', 'T-MAX', '100', 'TMX', leader=50),
    'tmax400': L(BAND, YEL, K, K, YEL, K, 'KODAK PROFESSIONAL', 'T-MAX', '400', 'TMY', leader=50),
    'tmax3200': L(BAND, YEL, K, K, YEL, K, 'KODAK PROFESSIONAL', 'T-MAX', '3200', 'P3200', leader=50),
    'bw400cn': L(STRIPES, (GRAY, 232), (GRAY, 232), YEL, K, K, 'KODAK PROFESSIONAL', 'BW400CN', '400', 'C-41', leader=50),
    'hie': L(STRIPES, (GRAY, 20), (GRAY, 20), KRED, W, (RED, 160), 'KODAK', 'INFRARED', '400', 'HIE', leader=50),
    'delta100': ilford('DELTA', '100', (BLUE, 160), 'PROFESSIONAL'), 'delta400': ilford('DELTA', '400', (GREEN, 150), 'PROFESSIONAL'),
    'delta3200': ilford('DELTA', '3200', (VIOLET, 150), 'PROFESSIONAL'), 'fp4': ilford('FP4', '125', KRED, 'PLUS'),
    'panf50': ilford('PAN F', '50', (BLUE, 200), 'PLUS'), 'hps800': ilford('HPS', '800', (ORANGE, 170)), 'xp2': ilford('XP2', '400', YEL, 'SUPER'),
    'acros100': L(STRIPES, K, K, (GRAY, 200), W, W, 'FUJIFILM', 'ACROS', '100', 'NEOPAN', leader=50),
    'neopan1600': L(BAND, (GRAY, 236), K, K, W, K, 'FUJIFILM', 'NEOPAN', '1600', 'SUPER PRESTO', leader=50),
    'apx25': L(BAND, (GRAY, 236), (RED, 140), (RED, 140), W, K, 'AGFA', 'APX', '25', leader=50),
    'apx100': L(BAND, (GRAY, 236), (BLUE, 110), (BLUE, 110), W, K, 'AGFA', 'APX', '100', leader=50),
    'retro80s': rollei('RETRO', '80', (RED, 150), '80S'), 'retro100': rollei('RETRO', '100', (AMBER, 180), 'TONAL'),
    'ortho25': rollei('ORTHO', '25', (BLUE, 130), 'PLUS'), 'ir400': rollei('INFRARED', '400', (CRIMSON, 110), 'IR'),
}
DESC = {   # catalog.py DESC + fos_film.c built-ins
    'portra400': 'Soft warm skin, gentle highlights', 'cinestill800t': 'Tungsten cine film, night goes blue', 'ektar100': 'Punchy colour, ultra fine grain',
    'gold200': 'Golden hour, all day long', 'superia400': 'Green shadows, everyday snaps', 'velvia50': 'Vivid slide film, hard contrast',
    'hp5': 'Classic B&W, forgiving latitude', 'trix400': 'Gritty contrast, street classic',
    'cinestill400t': "M-Film's own cine look, cool shadows", 'portra160': 'Fine grain, natural skin tones', 'portra800': 'Low light portraits, warm grain',
    'portra160nc': 'Natural colour, soft contrast', 'portra160vc': 'Vivid colour for portraits', 'portra400nc': 'Neutral skin, quiet colour',
    'portra400vc': 'More colour, same skin tones', 'portra400uc': 'Ultra colour, punchy everyday', 'elite200': 'Bright consumer colour',
    'elite400': 'Everyday colour, more speed', 'pro160c': 'Crisp colour, cool and clean', 'pro400h': 'Airy pastels, fourth colour layer',
    'pro800z': 'Night portraits, soft palette', 'reala100': 'Natural colour, fine grain', 'superia100': 'Clean daylight colour',
    'superia200': 'Fuji greens, everyday snaps', 'superia800': 'Indoor speed, Fuji colour', 'superia1600': 'Night snaps, bold grain',
    'xtra800': 'Fast all-rounder, cool shadows', 'vista200': 'Warm reds, holiday colour', 'ultra100': 'Saturated, punchy Agfa colour',
    'redscale100': 'Shot through the back: red-orange', 'velvia100': 'Rich colour, softer than the 50', 'provia100f': 'Neutral slide, balanced colour',
    'provia400f': 'Fast slide, clean colour', 'provia400x': 'Fast slide, finer grain', 'astia100f': 'Soft slide film for skin',
    'sensia100': 'Bright consumer slide', 'kodachrome25': 'Legendary fine grain, deep reds', 'kodachrome64': 'Magazine colour of the 70s',
    'kodachrome200': 'Faster Kodachrome, warm grain', 'e100gx': 'Warm, gentle Ektachrome', 'e100vs': 'Very saturated Ektachrome',
    'elitechrome200': 'Everyday Kodak slide', 'elitechrome400': 'Fast Kodak slide, more grain', 'extracolor100': 'Extra saturated Kodak slide',
    'precisa100': 'Cool, crisp Agfa slide', 'elite100xpro': 'Slide in C-41: wild contrast', 'superia200xpro': 'Cross-processed, yellow highlights',
    'xproslide200': 'Cross-process blues and yellows', 'tmax100': 'Ultra fine grain, smooth tones', 'tmax400': 'Sharp, modern B&W',
    'tmax3200': 'Push-ready, grainy nights', 'bw400cn': 'Chromogenic B&W, smooth grain', 'hie': 'Infrared impression, white leaves',
    'delta100': 'Fine, sharp modern B&W', 'delta400': 'Smooth grain at 400', 'delta3200': 'Pushes into the dark', 'fp4': 'Classic medium speed B&W',
    'panf50': 'Slow, super fine grain', 'hps800': 'Fast classic Ilford', 'xp2': 'C-41 B&W, smooth tones', 'acros100': 'Fine grain, deep blacks',
    'neopan1600': 'Fast and contrasty B&W', 'apx25': 'Very fine, slow Agfa B&W', 'apx100': 'Classic Agfa B&W', 'retro80s': 'Extended red, dark skies',
    'retro100': 'Soft tonal B&W', 'ortho25': 'Orthochromatic: reds go dark', 'ir400': 'Infrared impression, bright leaves',
}
BUILTIN = {   # fos_film.c: painter number, brand, name, process, iso, grain, punch, colour, warmth, shelf
    'portra400': (1, 'KODAK', 'Portra 400', 'C-41', 400, 2, 2, 2, 4, 'COLOUR'), 'cinestill800t': (2, 'CINESTILL', '800T', 'C-41', 800, 4, 3, 3, 1, 'CINE'),
    'ektar100': (3, 'KODAK', 'Ektar 100', 'C-41', 100, 1, 4, 5, 3, 'COLOUR'), 'gold200': (4, 'KODAK', 'Gold 200', 'C-41', 200, 3, 3, 4, 5, 'COLOUR'),
    'superia400': (5, 'FUJIFILM', 'Superia 400', 'C-41', 400, 3, 3, 3, 2, 'COLOUR'), 'velvia50': (6, 'FUJIFILM', 'Velvia 50', 'E-6', 50, 1, 5, 5, 3, 'SLIDE'),
    'hp5': (7, 'ILFORD', 'HP5 Plus', 'B&W', 400, 4, 2, 0, 0, 'B&W'), 'trix400': (8, 'KODAK', 'Tri-X 400', 'B&W', 400, 5, 4, 0, 0, 'B&W'),
}
# M-Film's film list (ml-dev/films/films.py): key -> (name, box speed, kind)
MF_TABLE = {'portra400': ('Kodak Portra 400', 400, 'neg'), 'cinestill800t': ('CineStill 800T', 800, 'cine'), 'ektar100': ('Kodak Ektar 100', 100, 'neg'), 'gold200': ('Kodak Gold 200', 200, 'neg'), 'superia400': ('Fujicolor Superia 400', 400, 'neg'), 'velvia50': ('Fujichrome Velvia 50', 50, 'slide'), 'hp5': ('Ilford HP5 Plus 400', 400, 'bw'), 'trix400': ('Kodak Tri-X 400', 400, 'bw'), 'cinestill400t': ('CineStill 400T', 400, 'cine'), 'portra160': ('Kodak Portra 160', 160, 'neg'), 'portra800': ('Kodak Portra 800', 800, 'neg'), 'portra160nc': ('Kodak Portra 160NC', 160, 'neg'), 'portra160vc': ('Kodak Portra 160VC', 160, 'neg'), 'portra400nc': ('Kodak Portra 400NC', 400, 'neg'), 'portra400vc': ('Kodak Portra 400VC', 400, 'neg'), 'portra400uc': ('Kodak Portra 400UC', 400, 'neg'), 'elite200': ('Kodak Elite Color 200', 200, 'neg'), 'elite400': ('Kodak Elite Color 400', 400, 'neg'), 'pro160c': ('Fujifilm Pro 160C', 160, 'neg'), 'pro400h': ('Fujifilm Pro 400H', 400, 'neg'), 'pro800z': ('Fujifilm Pro 800Z', 800, 'neg'), 'reala100': ('Fujifilm Reala 100', 100, 'neg'), 'superia100': ('Fujifilm Superia 100', 100, 'neg'), 'superia200': ('Fujifilm Superia 200', 200, 'neg'), 'superia800': ('Fujifilm Superia 800', 800, 'neg'), 'superia1600': ('Fujifilm Superia 1600', 1600, 'neg'), 'xtra800': ('Fujifilm X-TRA 800', 800, 'neg'), 'vista200': ('Agfa Vista 200', 200, 'neg'), 'ultra100': ('Agfa Ultra 100', 100, 'neg'), 'redscale100': ('Lomography Redscale 100', 100, 'neg'), 'velvia100': ('Fujifilm Velvia 100', 100, 'slide'), 'provia100f': ('Fujifilm Provia 100F', 100, 'slide'), 'provia400f': ('Fujifilm Provia 400F', 400, 'slide'), 'provia400x': ('Fujifilm Provia 400X', 400, 'slide'), 'astia100f': ('Fujifilm Astia 100F', 100, 'slide'), 'sensia100': ('Fujifilm Sensia 100', 100, 'slide'), 'kodachrome25': ('Kodak Kodachrome 25', 25, 'slide'), 'kodachrome64': ('Kodak Kodachrome 64', 64, 'slide'), 'kodachrome200': ('Kodak Kodachrome 200', 200, 'slide'), 'e100gx': ('Kodak Ektachrome E100GX', 100, 'slide'), 'e100vs': ('Kodak Ektachrome E100VS', 100, 'slide'), 'elitechrome200': ('Kodak Elite Chrome 200', 200, 'slide'), 'elitechrome400': ('Kodak Elite Chrome 400', 400, 'slide'), 'extracolor100': ('Kodak ExtraColor 100', 100, 'slide'), 'precisa100': ('Agfa Precisa 100', 100, 'slide'), 'elite100xpro': ('Kodak Elite 100 X-Pro', 100, 'xpro'), 'superia200xpro': ('Fujifilm Superia 200 X-Pro', 200, 'xpro'), 'xproslide200': ('Lomography X-Pro Slide 200', 200, 'xpro'), 'tmax100': ('Kodak T-MAX 100', 100, 'bw'), 'tmax400': ('Kodak T-MAX 400', 400, 'bw'), 'tmax3200': ('Kodak T-MAX P3200', 3200, 'bw'), 'bw400cn': ('Kodak BW400CN', 400, 'bw'), 'hie': ('Kodak HIE Infrared', 400, 'bw'), 'delta100': ('Ilford Delta 100', 100, 'bw'), 'delta400': ('Ilford Delta 400', 400, 'bw'), 'delta3200': ('Ilford Delta 3200', 3200, 'bw'), 'fp4': ('Ilford FP4 Plus', 125, 'bw'), 'panf50': ('Ilford Pan F Plus', 50, 'bw'), 'hps800': ('Ilford HPS 800', 800, 'bw'), 'xp2': ('Ilford XP2 Super', 400, 'bw'), 'acros100': ('Fujifilm Acros 100', 100, 'bw'), 'neopan1600': ('Fujifilm Neopan 1600', 1600, 'bw'), 'apx25': ('Agfa APX 25', 25, 'bw'), 'apx100': ('Agfa APX 100', 100, 'bw'), 'retro80s': ('Rollei Retro 80S', 80, 'bw'), 'retro100': ('Rollei Retro 100 Tonal', 100, 'bw'), 'ortho25': ('Rollei Ortho 25', 25, 'bw'), 'ir400': ('Rollei Infrared 400', 400, 'bw')}
MF = {k: dict(name=v[0], iso=v[1], kind=v[2]) for k, v in MF_TABLE.items()}

# ---- labels designed here for the looks M-Film has no film for ----
LUMIX = lambda word, num, sub='PHOTO STYLE', bg=(GRAY, 26), acc=KRED, txt=W: L(STRIPES, bg, bg, acc, txt, txt, 'LUMIX', word, num, sub)
NOVA = lambda word, num, bg, band, acc, sub='': L(BAND, bg, band, acc, W, W, 'NOVA LAB', word, num, sub)
CUSTOM = {   # look name -> (brand, stock name, process, iso, shelf, label)
    'Doc Chrome': ('FUJIFILM', 'Classic Chrome', 'E-6', 200, 'SLIDE', L(STRIPES, (GREEN, 62), (GREEN, 62), (AMBER, 170), W, (AMBER, 175), 'FUJIFILM', 'CLASSIC', 'CC', 'CHROME')),
    'Retro Neg': ('FUJIFILM', 'Classic Neg', 'C-41', 400, 'COLOUR', L(BAND, (GREEN, 120), (CRIMSON, 118), W, W, W, 'FUJIFILM', 'CLASSIC', 'NC', 'NEGATIVE')),
    'Cine Flat': ('FUJIFILM', 'Eterna 250D', 'ECN-2', 250, 'CINE', L(STRIPES, (GRAY, 30), (GRAY, 30), (GREEN, 150), W, (GREEN, 175), 'FUJIFILM', 'ETERNA', '250D', 'CINEMA')),
    'Bleach Bypass': ('NOVA LAB', 'Bleach Bypass', 'ECN-2', 500, 'CINE', L(BAND, (METAL, 150), (GRAY, 30), (GRAY, 30), W, (GRAY, 26), 'NOVA LAB', 'BLEACH', 'BB', 'BYPASS', leader=60)),
    'Faux IR': ('KODAK', 'Aerochrome', 'E-6', 400, 'CREATIVE', L(BAND, (CRIMSON, 110), (ORANGE, 175), (ORANGE, 190), W, W, 'KODAK', 'AEROCHROME', 'IR', 'INFRARED')),
    'Colour 200': ('FUJIFILM', 'C200', 'C-41', 200, 'COLOUR', L(BAND, (GREEN, 140), (BLUE, 110), W, W, W, 'FUJIFILM', 'FUJICOLOR', '200', 'C200')),
    'Cuban Neg': ('NOVA LAB', 'Cuban Neg', 'C-41', 400, 'COLOUR', NOVA('CUBAN', 'CN', (ORANGE, 130), (GREEN, 90), (AMBER, 200), 'RECIPE')),
    'Dye Print': ('ILFORD', 'Ilfochrome', 'P-30', 100, 'SLIDE', L(STRIPES, (GRAY, 236), (GRAY, 236), (CRIMSON, 130), K, (CRIMSON, 130), 'ILFORD', 'ILFOCHROME', 'CP', 'PRINT')),
    'Max 400': ('KODAK', 'UltraMax 400', 'C-41', 400, 'COLOUR', L(BAND, YEL, (BLUE, 110), (RED, 148), W, K, 'KODAK', 'ULTRAMAX', '400', 'COLOR')),
    'Daylight 50': ('CINESTILL', '50D', 'C-41', 50, 'CINE', L(STRIPES, (GRAY, 20), (GRAY, 20), (BLUE, 160), W, W, '', 'CINESTILL', '50D', 'DAYLIGHT')),
    'Cine 250D': ('KODAK', 'Vision3 250D', 'ECN-2', 250, 'CINE', L(STRIPES, (GRAY, 18), (GRAY, 18), YEL, W, YEL, 'KODAK', 'VISION3', '250D', '5207')),
    'Cine 500T': ('KODAK', 'Vision3 500T', 'ECN-2', 500, 'CINE', L(STRIPES, (GRAY, 18), (GRAY, 18), (ORANGE, 175), W, (ORANGE, 185), 'KODAK', 'VISION3', '500T', '5219')),
    'Instant': ('POLAROID', '600 (PX-680)', '600', 640, 'CREATIVE', L(CAP, (GRAY, 236), (GRAY, 22), (BLUE, 150), K, K, 'POLAROID', 'INSTANT', '600', 'COLOR')),
    'Cross Process': ('NOVA LAB', 'Cross Process', 'X-PRO', 100, 'CREATIVE', NOVA('X-PRO', 'E6', (GREEN, 150), (VIOLET, 110), (AMBER, 210), 'E-6 IN C-41')),
    'Atrophy': ('NOVA LAB', 'Atrophy', 'C-41', 400, 'CREATIVE', NOVA('ATROPHY', 'AT', (GRAY, 60), (CRIMSON, 100), (AMBER, 190), 'RECIPE')),
    'Linear': ('NOVA LAB', 'Linear', 'RAW', 200, 'CREATIVE', NOVA('LINEAR', 'LIN', (BLUE, 70), (GRAY, 24), (BLUE, 200), 'NO CURVE')),
    'Print 2383': ('KODAK', 'Vision 2383', 'ECP-2', 500, 'CINE', L(STRIPES, (GRAY, 18), (GRAY, 18), (RED, 150), W, (RED, 160), 'KODAK', 'VISION', '2383', 'PRINT FILM')),
    'Print 3513': ('FUJIFILM', 'Eterna-CP 3513', 'ECP-2', 500, 'CINE', L(STRIPES, (GRAY, 30), (GRAY, 30), (GREEN, 150), W, (GREEN, 175), 'FUJIFILM', 'ETERNA-CP', '3513', 'PRINT FILM')),
    'L.Monochrome D': ('LUMIX', 'L.Monochrome D', 'DIGITAL', 200, 'B&W', L(STRIPES, (GRAY, 232), (GRAY, 232), KRED, K, K, 'LUMIX', 'MONOCHROME', 'D', 'L.MONOCHROME D')),
    'Night': ('NOVA LAB', 'Night', 'PUSH', 3200, 'CREATIVE', NOVA('NIGHT', 'N', (VIOLET, 60), (GRAY, 18), (AMBER, 200), 'OPEN SHADOWS')),
    'Standard': ('LUMIX', 'Standard', 'DIGITAL', 200, 'LUMIX', LUMIX('STANDARD', 'STD')), 'Vivid': ('LUMIX', 'Vivid', 'DIGITAL', 200, 'LUMIX', LUMIX('VIVID', 'VIV')),
    'Natural': ('LUMIX', 'Natural', 'DIGITAL', 200, 'LUMIX', LUMIX('NATURAL', 'NAT')), 'Scenery': ('LUMIX', 'Scenery', 'DIGITAL', 200, 'LUMIX', LUMIX('SCENERY', 'SCN')),
    'Portrait': ('LUMIX', 'Portrait', 'DIGITAL', 200, 'LUMIX', LUMIX('PORTRAIT', 'POR')),
    'Monochrome': ('LUMIX', 'Monochrome', 'DIGITAL', 200, 'LUMIX', LUMIX('MONOCHROME', 'MONO', bg=(GRAY, 232), txt=K)),
    'L.Monochrome': ('LUMIX', 'L.Monochrome', 'DIGITAL', 200, 'LUMIX', LUMIX('MONOCHROME', 'L', bg=(GRAY, 232), txt=K, sub='L.MONOCHROME')),
    'Cinelike D': ('LUMIX', 'Cinelike D', 'DIGITAL', 200, 'LUMIX', LUMIX('CINELIKE', 'D', sub='HIDDEN STYLE 8', acc=YEL)),
    'Cinelike V': ('LUMIX', 'Cinelike V', 'DIGITAL', 200, 'LUMIX', LUMIX('CINELIKE', 'V', sub='HIDDEN STYLE 9', acc=YEL)),
    'Like709 BT709': ('LUMIX', 'Like709', 'BT.709', 200, 'LUMIX', LUMIX('LIKE709', '709', sub='BT.709', acc=(BLUE, 170))),
    'HLG BT2100': ('LUMIX', 'HLG', 'BT.2100', 200, 'LUMIX', LUMIX('HYBRID LOG', 'HLG', sub='BT.2100', acc=(BLUE, 170))),
    'V-709': ('LUMIX', 'V-709', 'V-LOG', 400, 'LUMIX', LUMIX('V-LOG', '709', sub='VARICAM LUT', acc=(GREEN, 160))),
    'V-Log L': ('LUMIX', 'V-Log L', 'V-LOG', 400, 'LUMIX', LUMIX('V-LOG L', 'VL', sub='V-GAMUT  -1 2/3 EV', acc=(GREEN, 160))),
    'V-Log L (709 colour)': ('LUMIX', 'V-Log L 709', 'V-LOG', 400, 'LUMIX', LUMIX('V-LOG L', 'VL', sub='709  -1 2/3 EV', acc=(GREEN, 160))),
}
# build 3: shelf text (<= 48) for the films that now come from t3mujinpack instead of a NOVA recipe
SHORT_DESC = {'Golden 200': 'Golden hour, all day long (t3mujinpack)', 'Max 400': 'Punchy consumer colour (t3mujinpack)',
              'Tungsten 800': 'Cine film look, soft lifted colour (t3mujinpack)', 'Daylight 50': 'Crisp daylight cine colour (t3mujinpack)'}
assert all(len(v) <= 48 for v in SHORT_DESC.values())
# inspired_by -> M-Film key (the rest are matched by name against M-Film's film list)
INSPIRED = {'Fujichrome Velvia': 'velvia50', 'Fujichrome Astia': 'astia100f', 'Fujichrome Provia 400X': 'provia400x', 'Fujicolor Reala Ace': 'reala100',
            'Kodak Kodachrome 64': 'kodachrome64', 'Kodak Kodachrome 25': 'kodachrome25', 'Kodak Ektachrome': 'e100gx', 'Fujifilm Neopan Acros 100': 'acros100',
            'Ilford HP5 Plus': 'hp5', 'Ilford HP5 Plus 400': 'hp5', 'Fujicolor Superia 400': 'superia400', 'Fujichrome Velvia 50': 'velvia50',
            'CineStill 400T (M-Film\'s own film)': 'cinestill400t', 'Agfa Vista 200': 'vista200'}
MF_NAMES = {}
if MF:
    for k, f in MF.items(): MF_NAMES[f['name'].lower()] = k
KIND_OF = {}   # key -> kind, from M-Film when present, else from the label / name
for k in list(LABELS) + list(BUILTIN):
    if k in MF: KIND_OF[k] = MF[k]['kind']


def key_of(lk):
    ib = lk.get('inspired_by') or ''
    if ib in INSPIRED: return INSPIRED[ib]
    sk = lk.get('src_key') or ''
    if ':' in sk:
        k = sk.split(':', 1)[1]
        if k in LABELS or k in BUILTIN: return k
    if ib.lower() in MF_NAMES: return MF_NAMES[ib.lower()]
    return None


def parse_looks_c():
    s = open(os.path.join(SRC, 'looks.c')).read()
    out = []
    for m in re.finditer(r'^ \{"((?:[^"\\]|\\.)*)","((?:[^"\\]|\\.)*)",\{([0-9,]+)\},\{([0-9,]+)\},(\d+),(-?\d+),(\d+),(\d+)\},$', s, re.M):
        out.append(dict(name=m.group(1), desc=m.group(2), rec=[int(x) for x in m.group(3).split(',')], group=int(m.group(7)), mono=int(m.group(8))))
    groups = re.search(r'look_groups\[\]=\{(.*)\};', s).group(1)
    return out, [g.strip('"') for g in groups.split(',')]


def decode(rec):
    nib = []
    for b in rec[:14]: nib += [b & 15, b >> 4]
    xs = [0]; ys = [0]
    for n, d in zip(nib, rec[14:42]): xs.append(xs[-1] + (1 << n)); ys.append(ys[-1] + 32 * d)
    return xs, ys


def at(c, x):
    xs, ys = c; x *= 16384
    for i in range(len(xs) - 1):
        if xs[i] <= x <= xs[i + 1]: return (ys[i] + (ys[i + 1] - ys[i]) * (x - xs[i]) / max(1, xs[i + 1] - xs[i])) / 16384
    return ys[-1] / 16384


def punch_of(rec, ref):
    g = LL.GREY_IN
    d = at(decode(rec), g * 2) - at(decode(rec), g / 2); r = at(decode(ref), g * 2) - at(decode(ref), g / 2)
    q = d / r if r else 1
    return 1 if q < 0.80 else 2 if q < 0.94 else 3 if q < 1.07 else 4 if q < 1.20 else 5


def colour_of(lk):
    if lk.get('mono'): return 0
    s = lk.get('sat', 100) * sum(lk.get('sector_sat', [1] * 16)) / 16
    return 1 if s < 70 else 2 if s < 88 else 3 if s < 105 else 4 if s < 120 else 5


def warmth_of(lk, name):
    if lk.get('mono'): return 0
    ss = lk.get('sector_sat', [1] * 16); sh = lk.get('sector_hue', [0] * 16)
    warm = sum(ss[4:9]) / 5; cool = sum(ss[11:16]) / 5
    w = warm / cool if cool else 1
    w += -0.04 if re.search(r'800T|500T|400T|Tungsten', name) else 0
    return 1 if w < 0.90 else 2 if w < 0.97 else 3 if w < 1.04 else 4 if w < 1.11 else 5


def grain_of(iso, shelf):
    if shelf == 'LUMIX': return 1
    return 1 if iso <= 64 else 2 if iso <= 160 else 3 if iso <= 400 else 4 if iso <= 800 else 5


def stock_name(key):
    if key in BUILTIN: return BUILTIN[key][1], BUILTIN[key][2]
    if key in MF:
        brand, name = MF[key]['name'].split(' ', 1); return brand.upper(), name
    lab = LABELS[key]; return (lab['top'].split(' ')[0] or 'FILM'), (lab['word'].title() + ' ' + lab['num_s'])


def process_of(key, kind):
    if key.startswith('kodachrome'): return 'K-14'
    if key in ('xp2', 'bw400cn'): return 'C-41'
    return {'neg': 'C-41', 'slide': 'E-6', 'xpro': 'X-PRO', 'bw': 'B&W', 'cine': 'C-41'}.get(kind, 'C-41')


def kind_guess(key):
    if key in KIND_OF: return KIND_OF[key]
    lab = LABELS.get(key, {})
    if lab.get('leader'): return 'bw'
    if lab.get('top', '').startswith('FUJICHROME') or key.startswith(('kodachrome', 'e100', 'elitechrome', 'extracolor', 'precisa')): return 'slide'
    if 'xpro' in key: return 'xpro'
    if key.startswith('cinestill'): return 'cine'
    return 'neg'


def iso_of(key):
    if key in BUILTIN: return BUILTIN[key][4]
    if key in MF: return MF[key]['iso']
    m = re.search(r'(\d+)', key); return int(m.group(1)) if m else 400


def source_kind(lk):
    s = lk.get('source', '')
    if 'caduceus' in s: return 'Recipe'
    if 'mfilm' in s and 'Pat David' not in s: return 'Model'
    if 'Pat David' in s: return 'Scan'
    if 'firmware' in s: return 'Camera'
    if 'LUT' in s or '.vlt' in s: return 'LUT'
    return 'Formula'


# ---- build 2: ratings for LUT films, computed from the 9^3 table as the camera applies it ----
_C = None
def _cube2gx3():
    global _C
    if _C is None:
        sys.path.insert(0, os.path.join(HERE, '..', 'tools')); import cube2gx3 as C; _C = C
    return _C


def lut_metrics(t):
    """punch q (luma slope across the two stops around mid grey, vs identity), colour = output / input chroma over
    in-gamut colours, warmth = mean delta b* + 0.3 delta a* (CIELAB) over greys and colours"""
    import numpy as np
    C = _cube2gx3()
    g = np.array([[84.0] * 3, [161.0] * 3])                      # sRGB codes of 9 % and 36 % linear grey
    yo = C.rgb_to_ycc(C.apply_table_rgb(t, g))[:, 0]
    q = (yo[1] - yo[0]) / (161.0 - 84.0)
    v = np.linspace(16, 240, 8); rgb = np.stack(np.meshgrid(v, v, v, indexing='ij'), -1).reshape(-1, 3)
    out = C.apply_table_rgb(t, rgb); yi = C.rgb_to_ycc(rgb); yo = C.rgb_to_ycc(np.clip(out, 0, 255))
    ci = np.hypot(yi[:, 1] - 128, yi[:, 2] - 128); co = np.hypot(yo[:, 1] - 128, yo[:, 2] - 128); m = ci > 12
    col = co[m].sum() / ci[m].sum()
    gr = np.repeat(np.linspace(48, 208, 6)[:, None], 3, 1); allp = np.concatenate([gr, gr, rgb])   # greys weighted x2
    li = C.srgb8_to_lab(allp); lo = C.srgb8_to_lab(np.clip(C.apply_table_rgb(t, allp), 0, 255))
    warm = float(np.mean((lo[:, 2] - li[:, 2]) + 0.3 * (lo[:, 1] - li[:, 1])))
    return float(q), float(col), warm


def rate_lut(t, mono):
    q, col, warm = lut_metrics(t)
    punch = 1 if q < 0.80 else 2 if q < 0.94 else 3 if q < 1.07 else 4 if q < 1.20 else 5
    if mono: return punch, 0, 0
    colour = 1 if col < 0.65 else 2 if col < 0.75 else 3 if col < 0.88 else 4 if col < 1.05 else 5   # Standard = 1.0 -> 4: film LUTs mostly lower chroma
    warmth = 1 if warm < -5 else 2 if warm < -1.5 else 3 if warm < 1.5 else 4 if warm < 5 else 5
    return punch, colour, warmth


def build():
    import mklooks, mkluts
    looks = mklooks.all_looks(); pack = mkluts.read_pack()
    assert [p[0] for p in pack] == [p[0] for p in mkluts.pack_plan()], 'out/NOVALUTS.BIN is stale: run gen/mkluts.py'
    lib = {lk['name'][:19]: lk for lk in LL.LIB}
    ref = bytes(mklooks.STD_REC)
    rows = []
    for l in looks:
        name = l['name']; shelf = l['shelf']
        key = l['key']
        if l['lut'] >= 0 and name not in CUSTOM and key:
            brand, stock = stock_name(key)
            kind = kind_guess(key); process = BUILTIN[key][3] if key in BUILTIN else process_of(key, kind)
            iso = iso_of(key)
            desc = DESC.get(key, l['desc'])
            painter = BUILTIN[key][0] if key in BUILTIN else 0
            lab = LABELS.get(key) or L(BAND, (GRAY, 30), (GRAY, 30), W, W, W, brand, stock.upper(), str(iso))
            if key == 'gold200' or key == 'cinestill800t': desc = DESC[key]
            if name in SHORT_DESC: desc = SHORT_DESC[name]
        elif name in CUSTOM:
            brand, stock, process, iso, _sh, lab = CUSTOM[name]; desc = SHORT_DESC.get(name) or l['desc'] or name; painter = 0
            if name == 'Doc Chrome': process = 'E-6'
        else:
            raise SystemExit('no label for ' + name)
        if l['lut'] >= 0:
            kindtxt = 'Recipe' if l['source'].startswith('recipe:') else 'LUT'
            if name == 'L.Monochrome D': kindtxt = 'Camera'
        else:
            kindtxt = source_kind(lib.get(name, {}));  kindtxt = 'Formula' if kindtxt == 'LUT' else kindtxt
        r = dict(name=name, brand=brand, stock=stock, desc=desc[:48], process=process, kind=kindtxt, iso=iso, shelf=SH[shelf], painter=painter, lab=lab)
        if l['lut'] >= 0:
            p, c, w = rate_lut(pack[l['lut']][2], l['mono'])
            if name == 'L.Monochrome D': p = punch_of(list(l['rec']), list(ref))
            r.update(grain=grain_of(iso, shelf), punch=p, colour=c, warmth=w)
        else:
            lk = lib.get(name, dict(name=name, mono=l['mono'], sat=100))
            r.update(grain=grain_of(iso, shelf), punch=punch_of(list(l['rec']), list(ref)), colour=colour_of(lk), warmth=warmth_of(lk, name + ' ' + stock))
            if name == 'Standard': r['punch'] = 3
        rows.append(r)
    return rows


def profiles():
    """fos_film.c build_profiles, evaluated: angle (1/65536 turn), label light and gloss (0..256), steel and black
    plastic (12-bit levels), across the cylinder from -1 to +1 radius."""
    deg = math.pi / 180; N = 256; ang = []; light = []; spec = []; metal = []; dark = []
    smooth = lambda a, b, x: (lambda t: t * t * (3 - 2 * t))(min(1, max(0, (x - a) / (b - a))))
    lobe = lambda th, c, w: math.exp(-((th - c) / w) ** 2)
    for i in range(N):
        xn = (i + 0.5) / N * 2 - 1; th = math.asin(xn)
        ang.append(int(th / (2 * math.pi) * 65536))
        key = max(0, (math.cos(th + 38 * deg) + 0.35) / 1.35); rim = smooth(55 * deg, 86 * deg, th) * 0.55; edge = 0.62 + 0.38 * math.sqrt(math.cos(th))
        light.append(int(((0.16 + 0.84 * key) * edge + rim) * 256))
        spec.append(int((lobe(th, -24 * deg, 16 * deg) * 0.22 + lobe(th, -21 * deg, 3.0 * deg) * 0.55 + lobe(th, 74 * deg, 6 * deg) * 0.25) * 256))
        m = (0.24 + 0.30 * key + 0.55 * lobe(th, -22 * deg, 9 * deg) + 0.30 * lobe(th, -55 * deg, 14 * deg) + 0.18 * lobe(th, 30 * deg, 18 * deg) + 0.45 * lobe(th, 80 * deg, 7 * deg)) * edge
        metal.append(max(0, min(4095, int(m * 4095))))
        p = 0.06 + 0.10 * key + 0.22 * lobe(th, -25 * deg, 8 * deg) + 0.12 * lobe(th, 78 * deg, 8 * deg)
        dark.append(max(0, min(4095, int(p * 4095))))
    return ang, light, spec, metal, dark


def cstr(s): return '"%s"' % s.replace('\\', '\\\\').replace('"', '\\"')


if __name__ == '__main__':
    rows = build()
    out = ['/* generated by gen/mkfilms.py: the film shelf (port of the M-Film film OS shelf; labels after its tools/catalog.py) */',
           '#include "filmdb.h"', 'const filmspec filmdb[] = {']
    for r in rows:
        lab = r['lab']; inks = ','.join('{%d,%d}' % tuple(lab[k]) for k in ('bg', 'band', 'accent', 'text', 'num'))
        out.append(' {%s,%s,%s,%s,%s,%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,{%s},%s,%s,%s,%s},' % (
            cstr(r['name']), cstr(r['brand']), cstr(r['stock']), cstr(r['desc']), cstr(r['process']), cstr(r['kind']), r['iso'], r['shelf'],
            r['grain'], r['punch'], r['colour'], r['warmth'], r['painter'], lab['style'], lab['leader'], inks,
            cstr(lab['top']), cstr(lab['word']), cstr(lab['num_s']), cstr(lab['sub'])))
    out.append('};'); out.append('const int n_filmdb = %d;' % len(rows))
    out.append('const char *const shelf_names[] = {%s};' % ','.join(cstr(s) for s in SHELVES))
    for nm, arr in zip(('prof_ang', 'prof_light', 'prof_spec', 'prof_metal', 'prof_dark'), profiles()):
        out.append('const short %s[256] = {%s};' % (nm, ','.join(map(str, arr))))
    open(os.path.join(SRC, 'filmdb.c'), 'w').write('\n'.join(out) + '\n')
    open(os.path.join(SRC, 'filmdb.h'), 'w').write('''/* generated by gen/mkfilms.py */
#pragma once
typedef struct {
    const char *name;                 /* the look's name in looks.c (checked at start-up) */
    const char *brand, *stock, *desc, *process, *kind;   /* shelf text: KODAK / Portra 400 / description / C-41 / Recipe */
    unsigned short iso; unsigned char shelf;              /* SH_* */
    unsigned char grain, punch, colour, warmth;           /* 1..5, 0 = not applicable */
    unsigned char painter;            /* 0 = from the parts below; 1..8 = M-Film's hand-painted labels */
    unsigned char style, leader;      /* LS_BAND / LS_CAP / LS_STRIPES; leader grey level (0 = film base brown) */
    unsigned char ink[5][2];          /* bg, band, accent, text, number: (ramp, level) on the M-Film ramps */
    const char *top, *word, *num, *sub;
} filmspec;
enum { SH_FAV, SH_COLOUR, SH_SLIDE, SH_BW, SH_CINE, SH_LUMIX, SH_CREATIVE, SH_CARD, SH_COUNT };
enum { LS_BAND, LS_CAP, LS_STRIPES };
enum { R_GRAY, R_METAL, R_AMBER, R_RED, R_ORANGE, R_CRIMSON, R_GREEN, R_VIOLET, R_BLUE, R_LEADER, R_COUNT };
extern const filmspec filmdb[]; extern const int n_filmdb; extern const char *const shelf_names[];
extern const short prof_ang[256], prof_light[256], prof_spec[256], prof_metal[256], prof_dark[256];
''')
    import collections
    print(len(rows), 'films;', dict(collections.Counter(SHELVES[r['shelf']] for r in rows)))
    for r in rows: print('  %-16s %-10s %-16s sh=%-8s g%d p%d c%d w%d %s %s' % (r['name'], r['brand'], r['stock'], SHELVES[r['shelf']], r['grain'], r['punch'], r['colour'], r['warmth'], r['kind'], r['lab']['word']))
