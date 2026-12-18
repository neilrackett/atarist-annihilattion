var e=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Unpacks the Total Annihilation CDs (1997) for the converter, and those of
its expansions, The Core Contingency and Battle Tactics (1998).

usage: cd_extract.py DISC1 DISC2 OUT_DIR
       cd_extract.py EXPANSION OUT_DIR

DISC1 and DISC2 are the two discs' images, in either order: a CUE sheet
with its BIN or IMG (raw 2352-byte sectors), the IMG alone (its CUE beside
it gives the audio tracks), or an ISO. Nothing on them runs. OUT_DIR
receives:

  data/     every file of the game's archives: totala1.hpi (which the
            installer copies from TOTALA3.HPI), then TOTALA2.HPI and
            TOTALA4.HPI over it; lower-case names, like the demo's
  music/    the first disc's audio tracks as WAV, track02.wav ..
  video/    the Smacker films, DATA/1.ZRB .. as 1.smk ..

An expansion's disc goes into a folder of its own beside data/, which the
converter reads over it: cc/ The Core Contingency's archives (its units,
maps and missions), bt/ Battle Tactics' (its units, maps and the TACTICS
missions), each in the order the game reads them.
"""
import os, re, struct, sys, wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hpi_extract import Hpi

SYNC = b'\\x00' + b'\\xff' * 10 + b'\\x00'


class Disc:
    """A CD image: its ISO 9660 files, and its audio tracks when a CUE sheet
    gives them."""

    def __init__(self, path):
        cue = None
        if path.lower().endswith('.cue'):
            cue = path
            path = self._cue_file(cue)
        else:
            base = os.path.splitext(path)[0]
            for ext in ('.cue', '.CUE'):
                if os.path.exists(base + ext):
                    cue = base + ext
        self.h = open(path, 'rb')
        self.size = os.path.getsize(path)
        head = self.h.read(16)
        if head[:12] == SYNC:
            self.ss = 2352
            self.off = 24 if head[15] == 2 else 16   # mode 2 sectors have a subheader
        else:
            self.ss, self.off = 2048, 0
        self.tracks = self._tracks(cue) if cue else []
        self.files = {}
        pvd = self.sectors(16, 1)
        if pvd[1:6] != b'CD001':
            raise ValueError('%s holds no ISO 9660 file system' % path)
        root = pvd[156:190]
        self._walk(struct.unpack_from('<I', root, 2)[0], struct.unpack_from('<I', root, 10)[0], '')

    @staticmethod
    def _cue_file(cue):
        for line in open(cue, encoding='latin-1'):
            m = re.match(r'\\s*FILE\\s+"([^"]+)"', line) or re.match(r'\\s*FILE\\s+(\\S+)', line)
            if m:
                return os.path.join(os.path.dirname(cue), m.group(1))
        raise ValueError('%s names no file' % cue)

    def _tracks(self, cue):
        """[(number, audio, first sector, end sector)]: a track ends where the
        next one's pregap (INDEX 00) or start begins."""
        t = []
        for line in open(cue, encoding='latin-1'):
            m = re.match(r'\\s*TRACK\\s+(\\d+)\\s+(\\S+)', line)
            if m:
                t.append([int(m.group(1)), m.group(2).upper() == 'AUDIO', None, None])
            m = re.match(r'\\s*INDEX\\s+(\\d+)\\s+(\\d+):(\\d+):(\\d+)', line)
            if m and t:
                s = (int(m.group(2)) * 60 + int(m.group(3))) * 75 + int(m.group(4))
                t[-1][2 if int(m.group(1)) == 1 else 3] = s
        out = []
        for i, (n, audio, start, _) in enumerate(t):
            nxt = t[i + 1] if i + 1 < len(t) else None
            end = (nxt[3] if nxt[3] is not None else nxt[2]) if nxt else self.size // 2352
            out.append((n, audio, start, end))
        return out

    def sectors(self, n, count):
        out = bytearray()
        for i in range(count):
            self.h.seek((n + i) * self.ss + self.off)
            out += self.h.read(2048)
        return bytes(out)

    def _walk(self, extent, length, prefix):
        data = self.sectors(extent, (length + 2047) // 2048)
        i = 0
        while i < length:
            n = data[i]
            if n == 0:                  # records never cross a sector: on to the next
                i = (i // 2048 + 1) * 2048
                continue
            rec = data[i:i + n]
            i += n
            name = rec[33:33 + rec[32]]
            if name in (b'\\x00', b'\\x01'):
                continue
            name = name.decode('latin-1').split(';')[0]
            ext, ln = struct.unpack_from('<I', rec, 2)[0], struct.unpack_from('<I', rec, 10)[0]
            if rec[25] & 2:
                self._walk(ext, ln, prefix + name + '/')
            else:
                self.files[(prefix + name).upper()] = (ext, ln)

    def read(self, name):
        ext, ln = self.files[name.upper()]
        if self.ss == 2048:
            self.h.seek(ext * 2048)
            return self.h.read(ln)
        return self.sectors(ext, (ln + 2047) // 2048)[:ln]

    def audio(self, number):
        """A track's samples: 44100 Hz, 16-bit little-endian stereo."""
        for n, audio, start, end in self.tracks:
            if n == number and audio:
                self.h.seek(start * 2352)
                return self.h.read((end - start) * 2352)
        return None


# An expansion's disc: its folder beside data/, and its archives, each over
# the last; the first tells which disc it is
EXPANSIONS = [
    ('cc', ['CC/CCDATA.CCX', 'CC/CCMAPS.CCX', 'CC/CCMISS.CCX']),
    ('bt', ['BT/BTDATA.CCX', 'BT/BTMAPS.CCX'] + ['BT/TACTICS%d.HPI' % i for i in range(1, 9)]),
]


def expansion(disc, out):
    d = Disc(disc)
    for folder, archives in EXPANSIONS:
        if archives[0] in d.files:
            break
    else:
        sys.exit('%s is neither The Core Contingency nor Battle Tactics' % disc)
    dst = os.path.join(out, folder)
    for a in archives:
        print(a, Hpi(d.read(a)).extract(dst), 'files')


def main():
    if len(sys.argv) == 3:
        expansion(sys.argv[1], sys.argv[2])
        return
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    discs = [Disc(sys.argv[1]), Disc(sys.argv[2])]
    if 'TOTALA4.HPI' in discs[0].files:
        discs.reverse()
    d1, d2 = discs
    for d, f, which in ((d1, 'TOTALA3.HPI', 'first'), (d2, 'TOTALA4.HPI', 'second')):
        if f not in d.files:
            sys.exit('The %s disc has no %s: are these the Total Annihilation CDs?' % (which, f))
    out = sys.argv[3]
    data = os.path.join(out, 'data')
    os.makedirs(data, exist_ok=True)
    # the installed archive first, then the discs' over it, as the game reads them
    archives = [('totala1.hpi', Hpi(Hpi(d1.read('TOTALA3.HPI')).read('install/totala1.hpi'))),
                ('TOTALA2.HPI', Hpi(d1.read('TOTALA2.HPI'))),
                ('TOTALA4.HPI', Hpi(d2.read('TOTALA4.HPI')))]
    for name, a in archives:
        print(name, a.extract(data), 'files')
    music = os.path.join(out, 'music')
    os.makedirs(music, exist_ok=True)
    n = 0
    for num, audio, _, _ in d1.tracks:
        if audio:
            w = wave.open(os.path.join(music, 'track%02d.wav' % num), 'wb')
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(44100)
            w.writeframes(d1.audio(num))
            w.close()
            n += 1
    print(n, 'music tracks' if n else 'music tracks: give the first disc as a CUE sheet, or its CUE beside it')
    video = os.path.join(out, 'video')
    os.makedirs(video, exist_ok=True)
    films = sorted(f for f in d1.files if f.startswith('DATA/') and f.endswith('.ZRB'))
    for f in films:
        with open(os.path.join(video, os.path.basename(f)[:-4].lower() + '.smk'), 'wb') as h:
            h.write(d1.read(f))
    print(len(films), 'films')


if __name__ == '__main__':
    main()
`,t=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Converts Total Annihilation's game data for AnnihilaTTion on the Atari
TT, or with --st for Total NihiliST on the Atari ST, STE and Mega STE: the
demo's, or the full game's with its expansions'.

usage: convert.py [--st] DATA_DIR OUT_DIR [PREVIEW_DIR]

DATA_DIR is the demo's TADemo.hpi unpacked by hpi_extract.py, or the full
game's data unpacked from its CDs by cd_extract.py, whose music/ and video/
folders beside it are converted too. The missions are those the campaigns
in camps/ list and whose maps are there. Each world (an OTA's planet) has a
palette of its own.

For the ST everything is drawn at half the size it is in the game, for a
320x200 screen. The game's coordinates stay as TA's: a pixel of the art is
two of the battlefield's, so the simulation and everything it reads
(ranges, speeds, sizes) are as on the TT, and only the drawing is halved.

OUT_DIR receives the files the program reads, all big-endian:

  GAME.DAT      the campaigns, their missions and the music
  UNITS.DAT     the weapon and unit tables, and the units' wrecks
  COMMON.DAT    the font and the fog's edges (the ST's: the fog's alone,
                as its text is its own 6x6 font)
  SOUNDS.DAT    sound effects, signed 8-bit at 12517 or 6258 Hz (the ST's
                all at 6258 Hz), and a YM effect for each, for a plain ST
  WORLDn.DAT    world n's palette, effects, cursors and titles
  WORLDn.SPR    every unit's sprites, wreck and build picture in world n's
                colours, which the game reads as it needs them
  PANELnA.DAT, PANELnC.DAT  the panels round the battlefield and the order
                buttons in world n's colours, Arm's and Core's
  AC01.DAT ..   each mission's map, features, objectives, scripts and units
  AC01.TXT, AC01.SND, AC01.IMG  its briefing's text, narration (signed
                8-bit at 12517 Hz, the ST's at 6258 Hz) and loading picture
  TITLE.IMG, SINGLE.IMG, BRIEFARM.IMG, BRIEFCOR.IMG  full-screen pictures
                with their own palettes (TA's 640x480 made 320x200 for the
                ST)
  MUSIC02.SND ..  the CD's music, signed 8-bit at 12517 Hz (the ST's at
                6258 Hz; the full game)
  FILM1.DAT, FILM1.SND ..  the films, for TT low resolution, and their
                sound (the full game, with ffmpeg to decode them): 1 the
                Cavedog logo, 2 the introduction, 3 Arm's victory, 4
                Core's, 5 the credits

Pictures of the converted art for checking go to PREVIEW_DIR, or previews/
beside OUT_DIR.

For trying things out, OA_ONLY=ac05,cc12 converts only those missions and
their worlds, and leaves the music and the films out.

The layouts are mirrored in ../src/data.h; change both together.
"""
import math, os, shutil, struct, subprocess, sys, wave
import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import ta, quant, render3do

TICKS = 15                  # simulation ticks a second
TA_FRAMES = 30              # the original's ticks a second
DIRS = 16                   # directions a mobile unit is drawn in
MAX_UNITTYPES = 320         # data.h's limit, and the bits of a mission's allowed list
NO_TYPE = 0xFFFF            # data.h's: no unit type
MAX_BUILD = 32              # build options a unit's record holds
MAX_WEAPONS = 255           # a shot's weapon is a byte
ENGINE_ANIMS = ['explode5']  # effects the engine shows by number (data.h, ANIM_*)
# The memory a mission's map may take: its tiles, its cells, and what the
# engine keeps for each cell (map_memory()); the TT's here, the ST's in
# set_target()
MISSION_BUDGET = 1900 * 1024
# and what its whole file and the engine's arrays may: as much as the full
# game's largest (a skirmish on Pincushion, 2157.4 KB) takes, so that the
# expansions' missions leave the sprites as much room
MISSION_TOTAL = 2158 * 1024
SKIRMISH_TILES = 1000       # the fewest tiles a skirmish map may be cut to
MIN_TILES = 300             # and a campaign mission's
FEAT_NONE, FEAT_WRECK = 0xFFFFFFFF, 0xFFFFFFFE      # data.h's: a feature with no sprite, a unit's wreck
MAX_TILES = 2600            # the most a mission's tile map may name
TILE = 32                   # a tile's pixels across and down
PIC = 64                    # a build picture's
BF_SCALE = 1                # TA's pixels a battlefield pixel, as data.h's BF() and WORLD()
TILE_BYTES = TILE * TILE // 2
STREAM_RATE = 12517         # what the mixer streams from the disk: the narration, the music and the films' sound
ST = False                  # converting for the ST (set_target())


def set_target(st):
    """The sizes and limits for the TT, or with st for the ST: the
    battlefield at half TA's scale, the sounds at the ST's rate, and the
    maps in less memory, though room enough for the largest the TT plays
    (The Core Contingency's 480x480, whose cells and the engine's arrays
    for them take 1628 KB) with their tiles a quarter of the TT's size."""
    global ST, MISSION_BUDGET, MISSION_TOTAL, MAX_TILES, TILE, PIC, BF_SCALE, TILE_BYTES, STREAM_RATE
    global FILM_LINES, FILM_PLANES, FILM_MAGIC, FILM_FRAME_BYTES, FILM_BANK
    ST = st
    if st:
        MISSION_BUDGET, MISSION_TOTAL, MAX_TILES = 1700 * 1024, 1800 * 1024, 4096
        TILE, PIC, BF_SCALE = 16, 32, 2
        STREAM_RATE = SOUND_RATE_ST
        # the films in ST low, and less of them a frame, as its disk is slower
        FILM_LINES, FILM_PLANES, FILM_MAGIC = 200, 4, b'NHF1'
        FILM_FRAME_BYTES, FILM_BANK = 12 * 1024, 1024 * 1024
    TILE_BYTES = TILE * TILE // 2

# ------------------------------------------------------------------ helpers


def be(fmt, *v):
    return struct.pack('>' + fmt, *v)


def cstr(s, n):
    b = s.encode('latin-1', 'replace')[:n - 1]
    return b + b'\\0' * (n - len(b))


def pad4(b):
    b = bytearray(b)
    while len(b) & 3:
        b.append(0)
    return bytes(b)


class Bank:
    """A blob that sprites and other records are appended to; offsets are 4-aligned."""

    def __init__(self, start=0):
        self.data = bytearray()
        self.start = start

    def add(self, b):
        while len(self.data) & 3:
            self.data.append(0)
        o = len(self.data)
        self.data += b
        return o + self.start

    def blob(self):
        """The bank as a file ends with it: its length, then its data."""
        return be('I', len(self.data)) + bytes(self.data)


BITS = 1 << (15 - np.arange(16))     # a 16-pixel group's pixels as a word's bits


def plane_words(idx, opaque=None, planes=4):
    """Palette indices (h, w; w a multiple of 16) as words (h, w / 16, n): for
    each 16-pixel group, its planes, after its mask when opaque is given."""
    h, w = idx.shape
    g = w // 16
    ix = idx.reshape(h, g, 16).astype(np.int32)
    words = [((ix >> p) & 1) @ BITS for p in range(planes)]   # (h, g) each
    if opaque is not None:
        words.insert(0, opaque.reshape(h, g, 16).astype(np.int32) @ BITS)
    return np.stack(words, axis=-1)


def planar_rows(idx, opaque=None):
    """Palette indices as interleaved planes: every 16-pixel group is mask,
    p0, p1, p2, p3 with opaque, p0..p3 without."""
    return plane_words(idx, opaque).astype('>u2').tobytes()


def sprite(idx, opaque, ox, oy):
    """A masked sprite: i16 groups G, height, origin x, origin y, then for each
    row five runs (mask, planes 0-3) of G + 2 words: a zero, the row's G
    words, a zero. A long read at word g then holds groups g-1 and g, so a
    shift right by x & 15 gives screen group g's word with no carry.

    The image is trimmed to its opaque pixels and padded to whole groups;
    (ox, oy) is where the anchor point falls in the untrimmed image.
    """
    ys, xs = np.nonzero(opaque)
    if len(xs) == 0:
        return be('hhhh', 0, 0, 0, 0)
    x0, x1, y0, y1 = xs.min(), xs.max() + 1, ys.min(), ys.max() + 1
    idx = idx[y0:y1, x0:x1]
    opaque = opaque[y0:y1, x0:x1]
    h, w = idx.shape
    gw = (w + 15) // 16 * 16
    G = gw // 16
    pi = np.zeros((h, gw), np.uint8); pi[:, :w] = idx
    po = np.zeros((h, gw), bool); po[:, :w] = opaque
    pi[~po] = 0
    arr = np.zeros((h, 5, G + 2), np.int32)
    arr[:, :, 1:G + 1] = plane_words(pi, po).transpose(0, 2, 1)
    return be('hhhh', G, h, ox - x0, oy - y0) + arr.astype('>u2').tobytes()


def image_planar(idx):
    """A full-width picture with no mask (width a multiple of 16)."""
    return planar_rows(idx)


def rgb_word(c):
    """A colour as 0x0RGB, 16 levels a gun (quant.to_levels()), which STDL
    makes the machine's own."""
    return ((c[0] // 17) << 8) | ((c[1] // 17) << 4) | (c[2] // 17)


def palette_bytes(pal):
    """A palette's colours as rgb_word()s, big-endian."""
    return b''.join(be('H', rgb_word(c)) for c in pal)


def blit_rgba(dst, rgba, x, y, shade=None):
    """Puts rgba's opaque pixels into dst (h, w, 3) with its top left at x, y,
    clipped; with shade, darkens dst under them by that factor instead."""
    h, w = rgba.shape[:2]
    x0, y0 = max(0, x), max(0, y)
    x1, y1 = min(dst.shape[1], x + w), min(dst.shape[0], y + h)
    if x0 >= x1 or y0 >= y1:
        return
    sub = rgba[y0 - y:y1 - y, x0 - x:x1 - x]
    m = sub[..., 3] > 0
    if shade is None:
        dst[y0:y1, x0:x1][m] = sub[..., :3][m]
    else:
        dst[y0:y1, x0:x1][m] *= shade


_gafs = {}


def gaf(name):
    """anims/NAME.gaf's sequences ({} when there is none), read once."""
    if name not in _gafs:
        p = ta.path('anims/%s.gaf' % name)
        _gafs[name] = ta.read_gaf(p) if p else {}
    return _gafs[name]


def gaf_rgba(frame, pal):
    w, h, x, y, pix, tr = frame
    a = np.array(pix, np.uint8).reshape(h, w)
    rgb = np.array(pal, np.uint8)[a]
    alpha = (a != tr).astype(np.uint8) * 255
    return np.dstack([rgb, alpha]), x, y


def half(img, ox, oy):
    """An RGBA image at half its size, each 2x2 block averaged with its
    colours weighted by their cover, and where its origin falls: the image
    is padded first so that the origin stays on a block's corner."""
    px, py = ox & 1, oy & 1
    h, w = img.shape[:2]
    H, W = (h + py + 1) // 2 * 2, (w + px + 1) // 2 * 2
    a = np.zeros((H, W, 4), np.float32)
    a[py:py + h, px:px + w] = img
    al = a[..., 3:4] / 255.0
    rgb = (a[..., :3] * al).reshape(H // 2, 2, W // 2, 2, 3).sum((1, 3))
    cov = al.reshape(H // 2, 2, W // 2, 2, 1).sum((1, 3))
    out = np.zeros((H // 2, W // 2, 4), np.uint8)
    out[..., :3] = np.where(cov > 0, rgb / np.maximum(cov, 1e-6), 0).clip(0, 255).astype(np.uint8)
    out[..., 3] = (cov[..., 0] / 4 * 255).clip(0, 255).astype(np.uint8)
    return out, (ox + px) // 2, (oy + py) // 2


def gaf_scaled(frame, pal):
    """A GAF frame as an RGBA image at the battlefield's scale (halved for
    the ST), and its origin."""
    return half(*gaf_rgba(frame, pal)) if ST else gaf_rgba(frame, pal)


def scaled_image(img):
    """An RGBA image drawn from its top left at the battlefield's scale."""
    return half(img, 0, 0)[0] if ST else img


def rgba_sprite(img, ox, oy, mapper):
    opaque = img[..., 3] > 110
    idx = mapper.dither(img[..., :3].astype(np.float32), 0, 0) if opaque.any() else np.zeros(opaque.shape, np.uint8)
    return sprite(idx, opaque, ox, oy)


# ------------------------------------------------------------------ the game: campaigns and missions


class Mission:
    pass


class Campaign:
    def __init__(self, name, side, game, missions):
        self.name, self.side, self.game, self.missions = name, side, game, missions


# The expansions, as cd_extract.py unpacks them beside the data: their
# folders, each over the last, which also start their missions' files'
# names, and their games' names; their games' numbers (data.h's GAME_*) are
# their places here, after the original's 0
EXPANSIONS = [('cc', 'core contingency'), ('bt', 'battle tactics')]
LENGTHS = ['very short', 'short', 'medium', 'long']     # Battle Tactics' campaigns, in turn


def find_missions():
    """The campaigns in camps/, each game's in turn (the original's, then
    the expansions'), Arm's first, and each one's missions whose maps are
    there, then the skirmishes: [Campaign]."""
    camps = []
    for f in ta.listdir('camps'):
        if not f.lower().endswith('.tdf'):
            continue
        c = ta.read_tdf(ta.path('camps', f))
        side = c.get('header', {}).get('campaignside', 'ARM').upper()
        sd = 0 if side == 'ARM' else 1
        folder = os.path.basename(ta.lowest('camps', f))
        game = next((i + 1 for i, (e, _) in enumerate(EXPANSIONS) if e == folder), 0)
        ms = []
        for k in sorted((k for k in c if k.startswith('mission')), key=lambda k: int(k[7:])):
            base = c[k].get('missionfile', '').lower().replace('.ota', '')
            if not ta.path('maps/%s.ota' % base) or not ta.path('maps/%s.tnt' % base):
                continue
            if not fits(base, MIN_TILES):
                print('  mission left out, its map too large for the %s:' % ('ST' if ST else 'TT'), base)
                continue
            m = Mission()
            m.base = base
            m.map = base
            m.side = sd
            m.ota = ta.read_tdf(ta.path('maps/%s.ota' % base))['globalheader']
            m.name = c[k].get('missionname') or m.ota.get('missionname', base)
            m.planet = m.ota.get('planet', '').strip().lower() or 'green planet'
            ms.append(m)
        if not ms:
            continue
        # the original's are named by side; the expansions' by their files,
        # less the game's name: KROGOTH ENCOUNTER, ARM VERY SHORT
        own = EXPANSIONS[game - 1][1] if game else None
        stem = ' - '.join(w for w in (w.strip() for w in f[:-4].lower().split(' - ')) if w != own)
        name = '%s CAMPAIGN' % side if game == 0 else stem.upper()
        length = next((i for i, w in enumerate(LENGTHS) if stem.endswith(w)), 0)
        bonus = game and not stem.startswith(('arm', 'core'))
        camps.append(((game, 2 if bonus else sd, length), Campaign(name, sd, game, ms)))
    camps = [c for _, c in sorted(camps, key=lambda e: e[0])]
    # the files' names: the original's maps' (AC01), the expansions' numbered
    # (CC001, BT001), as their maps' names are long or could be any file's
    files = [0] * (len(EXPANSIONS) + 1)
    for c in camps:
        for m in c.missions:
            files[c.game] += 1
            m.file = '%s%03d' % (EXPANSIONS[c.game - 1][0], files[c.game]) if c.game else m.base
    sk = find_skirmish(set(m.map for c in camps for m in c.missions))
    if sk:
        camps.append(Campaign('SKIRMISH', 2, 0, sk))
    return camps


def engine_memory(w, h, nclasses):
    """What the engine keeps for a map of w x h cells, beside its file:
    sim.c's map_alloc(), 6 bytes a 32-pixel path cell, its rows a power of
    two long, and one a move class; game.c's ex_alloc(), about 2 more for
    the explored map. Returns (bytes, path cells)."""
    stride = 1
    while stride < (w + 1) // 2:
        stride *= 2
    pcells = stride * ((h + 1) // 2)
    return pcells * (8 + nclasses), pcells


def map_memory(w, h, nclasses):
    """What a map of w x h cells takes on the machine beside its tiles: its
    cells' heights, flags and metal and its tile map, in its file, and the
    engine's arrays for it (engine_memory()). Returns (bytes, path cells)."""
    eng, pcells = engine_memory(w, h, nclasses)
    return w * h * 3 + (w // 2) * (h // 2) * 2 + eng, pcells


def tile_room(mem):
    """The tiles (TILE_BYTES each) that MISSION_BUDGET leaves beside a map
    that takes mem bytes (map_memory())."""
    return (MISSION_BUDGET - mem) // TILE_BYTES


def fits(stem, tiles):
    """Whether a map fits the machine: room beside it for so many tiles, and
    path cells the engine's 16-bit indices reach."""
    mem, pcells = map_memory(*ta.tnt_size(ta.path('maps/%s.tnt' % stem)), 6)
    return tile_room(mem) >= tiles and pcells <= 65535


def find_skirmish(campaign_maps):
    """The multiplayer maps that fit the machine, for skirmishes: an Arm Commander
    at the map's first start and a Core one at its second, 1000 metal and
    energy each, and the enemy's Commander to kill. [Mission]."""
    out = []
    for f in ta.listdir('maps'):
        stem = f[:-4].lower()
        if not f.lower().endswith('.ota') or stem in campaign_maps or not ta.path('maps/%s.tnt' % stem):
            continue
        gh = ta.read_tdf(ta.path('maps', f)).get('globalheader', {})
        s0 = gh.get('schema 0', {})
        starts = {}
        for sp in s0.get('specials', {}).values():
            what = sp.get('specialwhat', '').lower()
            if what.startswith('startpos'):
                starts[what] = (int(ta.num(sp, 'xpos')), int(ta.num(sp, 'zpos')))
        if 'startpos1' not in starts or 'startpos2' not in starts:
            continue
        if not fits(stem, SKIRMISH_TILES):
            print('  skirmish map left out, too large for the %s:' % ('ST' if ST else 'TT'), stem)
            continue
        m = Mission()
        m.base = m.file = 'sk%02d' % (len(out) + 1)
        m.map = stem
        m.side = 0
        m.name = gh.get('missionname', stem)
        m.planet = gh.get('planet', '').strip().lower() or 'green planet'
        ota = {k: v for k, v in gh.items() if k not in COND}
        (x1, z1), (x2, z2) = starts['startpos1'], starts['startpos2']
        ota.update({'schemacount': '1', 'killenemycommander': '1', 'commanderkilled': '1',
                    'schema 0': {'surfacemetal': s0.get('surfacemetal', '3'), 'humanmetal': '1000',
                                 'humanenergy': '1000', 'computermetal': '1000', 'computerenergy': '1000',
                                 'units': {'unit0': {'unitname': 'ARMCOM', 'player': '1', 'xpos': str(x1),
                                                     'zpos': str(z1)},
                                           'unit1': {'unitname': 'CORCOM', 'player': '2', 'xpos': str(x2),
                                                     'zpos': str(z2)}}}})
        m.ota = ota
        m.brief = ('A skirmish on %s: one Commander against another, from nothing.\\n\\n%s\\n\\n'
                   '&GDestroy the enemy Commander&. Lose yours and the battle is lost.'
                   % (m.name, gh.get('missiondescription', '')))
        out.append(m)
    return out


# ------------------------------------------------------------------ palette

def gather_palette(maps):
    pal = np.array(ta.palette(), np.uint8)
    samples = []
    for t in maps:
        used = sorted(set(t.tilemap))
        px = np.frombuffer(b''.join(t.tiles[i] for i in used), np.uint8)
        samples.append(pal[px[::5]])
    # units and the interface weigh in too
    for n in ['armpw', 'armcom', 'armstump', 'armlab', 'corak', 'corthud', 'corlab', 'armsolar']:
        img, _, _ = render3do.render(render3do.model(n), 0.5, team=0 if n.startswith('arm') else 1)
        rgb = img[..., :3][img[..., 3] > 128]
        samples += [rgb] * 6
    side = gaf('armint')['panelside'][0]
    samples.append(pal[np.array(side[4], np.uint8)][::3])
    return quant.build(np.concatenate(samples))


# ------------------------------------------------------------------ units

def load_defs():
    units = {}
    for f in ta.listdir('units'):
        if f.endswith('.fbi'):
            d = ta.read_tdf(ta.path('units', f))['unitinfo']
            units[d['unitname'].lower()] = d
    weapons = {}
    for f in ta.listdir('weapons'):
        for k, v in ta.read_tdf(ta.path('weapons', f)).items():
            weapons[k] = v
    return units, weapons


DOWNLOADS = None


def downloads():
    """{builder: [unit]}: what download/*.tdf adds to builders' menus, as the
    expansions add their units to the game's builders, by menu and button."""
    global DOWNLOADS
    if DOWNLOADS is None:
        entries = []
        for f in ta.listdir('download'):
            for v in ta.read_tdf(ta.path('download', f)).values():
                if isinstance(v, dict) and v.get('unitmenu') and v.get('unitname'):
                    entries.append((v['unitmenu'].lower(), int(ta.num(v, 'menu')), int(ta.num(v, 'button')),
                                    v['unitname'].lower()))
        DOWNLOADS = {}
        for b, _, _, n in sorted(entries):
            DOWNLOADS.setdefault(b, []).append(n)
    return DOWNLOADS


def build_options(name, units):
    """The units on a builder's menu pages (guis/<name>1.gui, <name>2.gui...),
    then those download/ adds."""
    names = []
    for page in range(1, 6):
        p = ta.path('guis/%s%d.gui' % (name, page))
        if not p:
            break
        for v in ta.read_tdf(p).values():
            names += [vv.get('name', '').lower() for vv in v.values() if isinstance(vv, dict)]
    out = []
    for nm in names + downloads().get(name, []):
        if nm in units and nm not in out:
            out.append(nm)
    return out


class Sounds:
    """Sound effects, gathered by name as the tables refer to them."""

    def __init__(self):
        self.names = []

    def ref(self, name):
        if not name:
            return -1
        name = name.lower().replace('.wav', '')
        if not ta.path('sounds/%s.wav' % name):
            return -1
        if name not in self.names:
            self.names.append(name)
        return self.names.index(name)


def low_pass_taps(cut, n=127):
    """A windowed-sinc low-pass filter passing below cut (a fraction of the
    sample rate), as integers summing to about 65536."""
    k = np.arange(n, dtype=np.float64) - (n - 1) / 2
    h = np.sinc(2 * cut * k) * np.kaiser(n, 8.0)
    return np.round(h / h.sum() * 65536).astype(np.int64)


def resample(a, fr, rate, scale):
    """Integer samples a (int64, mono) at fr as signed 8-bit at rate: filtered
    first when rate is lower than fr, so that what rate can't hold doesn't
    fold back as hiss, then resampled linearly; scale brings a to 8 bits."""
    if rate < fr:
        h = low_pass_taps(0.45 * rate / fr)
        a = np.convolve(a, h)[len(h) // 2:len(h) // 2 + len(a)]
        scale *= int(h.sum())
    a = a / float(scale)
    m = int(len(a) * rate / fr)
    # positions as floats: integers would be 32-bit where numpy's are (the
    # web converter's), and a long briefing times 22050 overflows them
    a = np.interp(np.arange(m, dtype=np.float64) * fr / rate, np.arange(len(a)), a)
    return np.clip(np.round(a), -128, 127).astype(np.int8).tobytes()


def wav_samples(p):
    """A WAV file's samples as 16-bit-scaled integers, its channels summed:
    (samples, rate, channels). Integers until after the filter, so that
    every platform sums alike."""
    w = wave.open(p)
    n, sw, ch, fr = w.getnframes(), w.getsampwidth(), w.getnchannels(), w.getframerate()
    raw = w.readframes(n)
    if sw == 1:
        a = (np.frombuffer(raw, np.uint8).astype(np.int64) - 128) * 256
    else:
        a = np.frombuffer(raw, '<i2').astype(np.int64)
    return a.reshape(-1, ch).sum(1), fr, ch


def read_wav(p, rate):
    """Signed 8-bit mono at rate (see resample())."""
    a, fr, ch = wav_samples(p)
    return resample(a, fr, rate, 256 * ch)


WEAPON_KIND = {'beam': 0, 'cannon': 1, 'rocket': 2, 'shot': 3, 'dgun': 4, 'bomb': 5, 'torpedo': 6}
# WeaponType.flags and flags2 (data.h's WF_*, WF2_*)
WF_PARALYZE, WF_MANUAL, WF_BALLISTIC, WF_TRACKS, WF_AIR, WF_WATER, WF_STOCKPILE, WF_INTERCEPT = \\
    1, 2, 4, 8, 16, 32, 64, 128
WF2_NUKE, WF2_FLAME = 1, 2
ANIMS = []          # explosion animation names, in the worlds' order


def anim_ref(name):
    name = (name or '').lower()
    if not name:
        return -1
    if name not in ANIMS:
        ANIMS.append(name)
    return ANIMS.index(name)


def weapon_kind(w):
    rt = int(ta.num(w, 'rendertype'))
    if w.get('name', '').lower().startswith('disintegrator') or 'disintegrator' in w.get('_key', ''):
        return 'dgun'
    if int(ta.num(w, 'dropped')):
        return 'bomb'
    if int(ta.num(w, 'waterweapon')):
        return 'torpedo'
    if int(ta.num(w, 'paralyzer')) or int(ta.num(w, 'beamweapon')) or (rt == 0 and int(ta.num(w, 'lineofsight'))):
        return 'beam'
    if int(ta.num(w, 'ballistic')):
        return 'cannon'
    if rt == 1 or w.get('model'):
        return 'rocket'
    return 'shot'


def weapon_record(w, sounds, units):
    """A weapon: kind is how it reaches its target, the flags what else it does
    (a mapper's colour is filled in per world: the beams' colours are kept as
    the game palette's index, 0-255)."""
    kind = weapon_kind(w)
    paralyzer = int(ta.num(w, 'paralyzer'))
    col = 255 if paralyzer else int(ta.num(w, 'color', 208)) & 255
    dmg = w.get('damage', {})
    damage = int(ta.num(dmg, 'default', 10)) if isinstance(dmg, dict) else 10
    # what it does to aircraft, where the table says
    air = [int(ta.num(dmg, k)) for k in (dmg if isinstance(dmg, dict) else {})
           if k in units and int(ta.num(units[k], 'canfly'))]
    damage_air = max(air) if air else damage
    flags = 0
    if paralyzer:
        flags |= WF_PARALYZE
    if int(ta.num(w, 'commandfire')):
        flags |= WF_MANUAL
    if int(ta.num(w, 'ballistic')):
        flags |= WF_BALLISTIC
    if int(ta.num(w, 'tracks')):
        flags |= WF_TRACKS
    # what can reach an aircraft: shots that go in a straight line or steer
    if kind in ('beam', 'rocket', 'shot') and not int(ta.num(w, 'ballistic')) and \\
            (int(ta.num(w, 'lineofsight')) or int(ta.num(w, 'tracks'))):
        flags |= WF_AIR
    if kind == 'torpedo':
        flags |= WF_WATER
    if int(ta.num(w, 'stockpile')):
        flags |= WF_STOCKPILE
    if int(ta.num(w, 'interceptor')):
        flags |= WF_INTERCEPT
    flags2 = 0
    if int(ta.num(w, 'targetable')):
        flags2 |= WF2_NUKE
    if int(ta.num(w, 'rendertype')) == 5:
        flags2 |= WF2_FLAME
    reload = max(1, int(round(ta.num(w, 'reloadtime', 1) * TICKS)))
    speed = int(round(ta.num(w, 'weaponvelocity', 300) / TICKS * 256))
    burst = max(1, int(ta.num(w, 'burst', 1)))
    gap = max(1, int(round(ta.num(w, 'burstrate', 0.1) * TICKS)))
    rng = int(ta.num(w, 'range', 200))
    if kind == 'bomb':
        rng = 48                # a bomb falls where it is let go
    return be('HHHHHHBBBBhhhBBHH',
              min(rng, 65535), min(reload, 65535), min(damage, 65535), min(damage_air, 65535),
              min(speed, 65535), int(ta.num(w, 'areaofeffect', 16)),
              WEAPON_KIND[kind], col, min(burst, 255), min(gap, 255),
              sounds.ref(w.get('soundstart')), sounds.ref(w.get('soundhit')),
              anim_ref(w.get('explosionart')), flags, flags2,
              min(65535, int(ta.num(w, 'energypershot'))), min(65535, int(ta.num(w, 'metalpershot')))) + \\
        cstr(w.get('_key', ''), 12)


MOVEINFO = None


def move_class(u):
    """(max slope, max water depth, min water depth) of a unit's movement
    class, one of six, as a map cell has six bits for them: tanks, KBots
    (which climb more), amphibious units, spiders (which climb anything),
    and ships for shallow and for deep water. Aircraft have none (None)."""
    global MOVEINFO
    if int(ta.num(u, 'canfly')):
        return None
    if MOVEINFO is None:
        MOVEINFO = {v.get('name', '').lower(): v for v in ta.read_tdf(ta.path('gamedata/moveinfo.tdf')).values()}
    c = MOVEINFO.get(u.get('movementclass', '').lower(), u)
    slope, maxd, mind = ta.num(c, 'maxslope', 255), ta.num(c, 'maxwaterdepth', 255), ta.num(c, 'minwaterdepth', 0)
    if mind > 0:
        return (255, 255, 15 if mind >= 10 else 3)
    if maxd >= 100:
        return (32, 100, 0)
    if slope >= 200:
        return (255, 16, 0)
    return (32, 12, 0) if slope >= 25 else (15, 12, 0)


def yard_bits(u):
    """Eight bytes, a row each: bit 7 is the left cell, set where units may pass."""
    fx, fz = int(ta.num(u, 'footprintx', 1)), int(ta.num(u, 'footprintz', 1))
    ym = u.get('yardmap', '').replace(' ', '').lower()
    rows = []
    for z in range(8):
        b = 0
        for x in range(8):
            i = z * fx + x
            if x < fx and z < fz and i < len(ym) and ym[i] in 'cy':
                b |= 0x80 >> x
        rows.append(b)
    return bytes(rows)


def per_tick(v):
    """A per-second amount as 1/256ths a tick."""
    return int(round(v * 256 / TICKS))


# UnitType.flags (data.h's UF_*)
UF = dict(BUILDER=1, COMMANDER=2, ARMED=4, WIND=8, PATROL=16, MEX=32, FLY=64, SHIP=128, SUB=256,
          CAPTURE=512, TIDAL=1024, MAKER=2048, GEO=4096, KAMIKAZE=8192, TRANSPORT=16384,
          AIRPREF=32768, NOAIR=65536, BOMBER=1 << 17, ANTINUKE=1 << 18, STOCKPILE=1 << 19,
          PHIB=1 << 20, ONOFF=1 << 21, WATERBLD=1 << 22, RADAR=1 << 23, SONAR=1 << 24,
          JAMMER=1 << 25, REPAIR=1 << 26, ACTIVE=1 << 27, HOVER=1 << 28)


def unit_flags(u, opts, weapons):
    cat = u.get('category', '').upper().split()
    builder = int(ta.num(u, 'builder'))
    f = 0
    if builder and opts:
        f |= UF['BUILDER']
    if 'commander' in u.get('category', '').lower():
        f |= UF['COMMANDER']
    wl = [u.get(k, '').lower() for k in ('weapon1', 'weapon2', 'weapon3')]
    wl = [w for w in wl if w in weapons]
    if int(ta.num(u, 'canattack', 1)) and wl:
        f |= UF['ARMED']
    if int(ta.num(u, 'windgenerator')):
        f |= UF['WIND']
    if int(ta.num(u, 'canpatrol', 0)):
        f |= UF['PATROL']
    if float(ta.num(u, 'extractsmetal')) > 0:
        f |= UF['MEX']
    if int(ta.num(u, 'canfly')):
        f |= UF['FLY']
    if 'SHIP' in cat or int(ta.num(u, 'floater')) or (int(ta.num(u, 'bmcode')) == 0 and int(ta.num(u, 'minwaterdepth')) > 0):
        f |= UF['SHIP']
    if 'UNDERWATER' in cat:
        f |= UF['SUB']
    if int(ta.num(u, 'cancapture')) or 'commander' in u.get('category', '').lower():
        f |= UF['CAPTURE']
    if int(ta.num(u, 'tidalgenerator')):
        f |= UF['TIDAL']
    if int(ta.num(u, 'makesmetal')):
        f |= UF['MAKER']
    if 'G' in u.get('yardmap', ''):
        f |= UF['GEO']
    if int(ta.num(u, 'kamikaze')):
        f |= UF['KAMIKAZE']
    if int(ta.num(u, 'transportcapacity')) or int(ta.num(u, 'canload')) or 'TPORT' in cat:
        f |= UF['TRANSPORT']
    bad = u.get('badtargetcategory', '').upper()
    if bad == 'NOTAIR' or u.get('wpri_badtargetcategory', '').upper() == 'NOTAIR':
        f |= UF['AIRPREF']
    if 'VTOL' in bad:
        f |= UF['NOAIR']
    if any(int(ta.num(weapons[w], 'dropped')) for w in wl):
        f |= UF['BOMBER']
    if int(ta.num(u, 'antiweapons')) or any(int(ta.num(weapons[w], 'interceptor')) for w in wl):
        f |= UF['ANTINUKE']
    if any(int(ta.num(weapons[w], 'stockpile')) for w in wl):
        f |= UF['STOCKPILE']
    if 'PHIB' in cat:
        f |= UF['PHIB']
    if int(ta.num(u, 'onoffable')):
        f |= UF['ONOFF']
    if int(ta.num(u, 'bmcode')) == 0 and int(ta.num(u, 'minwaterdepth')) > 0:
        f |= UF['WATERBLD']
    if int(ta.num(u, 'radardistance')) > 0:
        f |= UF['RADAR']
    if int(ta.num(u, 'sonardistance')) > 0:
        f |= UF['SONAR']
    if int(ta.num(u, 'radardistancejam')) > 0 or int(ta.num(u, 'sonardistancejam')) > 0:
        f |= UF['JAMMER']
    if builder and int(ta.num(u, 'bmcode')) == 1:
        f |= UF['REPAIR']
    if int(ta.num(u, 'activatewhenbuilt')):
        f |= UF['ACTIVE']
    if int(ta.num(u, 'canhover')):
        f |= UF['HOVER']
    return f


SOUND_TABLE = None


def sounds_for(u):
    global SOUND_TABLE
    if SOUND_TABLE is None:
        SOUND_TABLE = ta.read_tdf(ta.path('gamedata/sound.tdf'))
    cat = SOUND_TABLE.get(u.get('soundcategory', '').lower(), {})
    return SOUNDS.ref(cat.get('select1')), SOUNDS.ref(cat.get('ok1'))


FF_RECLAIM, FF_INDESTRUCT, FF_BAKED, FF_GEO = 1, 4, 8, 16      # data.h's FF_*


def baked(name, d):
    """Rocks and dragon's teeth are drawn into the map's tiles, not on their own."""
    return (d.get('category', '').lower() in ('rocks', 'dragonteeth') or 'rock' in name or
            name == 'dragonsteeth')


def feature_record(n, d, sprite_ofs):
    flags = ((FF_RECLAIM if int(ta.num(d, 'reclaimable', 0)) else 0) |
             (FF_INDESTRUCT if int(ta.num(d, 'indestructible', 0)) else 0) |
             (FF_BAKED if baked(n, d) else 0) |
             (FF_GEO if int(ta.num(d, 'geothermal', 0)) else 0))
    return cstr(n, 16) + be('HIIIBBBBI', flags, int(ta.num(d, 'metal')), int(ta.num(d, 'energy')),
                            int(ta.num(d, 'damage', 100)), int(ta.num(d, 'footprintx', 1)),
                            int(ta.num(d, 'footprintz', 1)), int(ta.num(d, 'height', 0)) & 255, 0,
                            sprite_ofs)


def unit_side(u):
    """0 for Arm, 1 for Core."""
    return 0 if u.get('side', '').upper() == 'ARM' else 1


def object_art(name, team):
    """A feature or wreck drawn as TA shows it, from objects3d/<name>.3do, at
    the battlefield's scale: (RGBA, origin x, origin y), or None without the
    object."""
    polys = render3do.model(name)
    return render3do.render(polys, 0.3, team=team, scale=1 / BF_SCALE) if polys else None


class UnitArt:
    """A unit's art drawn once, as RGBA, for every world to map onto its colours."""
    pass


def render_unit(name, u, team, dirs, feat_defs):
    polys = render3do.model(name)
    art = UnitArt()
    art.frames = []
    for d in range(dirs):
        art.frames.append(render3do.render(polys, 2 * math.pi * d / dirs, team=team, scale=1 / BF_SCALE))
    # the unit's size on the battlefield facing down it, for picking and
    # selection brackets: in TA's pixels, on the ST twice the sprite's
    img, ox, oy = art.frames[0]
    ys, xs = np.nonzero(img[..., 3] > 128)
    art.radius = BF_SCALE * int(max(abs(xs - ox).max(), 4 // BF_SCALE)) if len(xs) else 8
    art.top = BF_SCALE * int(max(oy - ys.min(), 4 // BF_SCALE)) if len(ys) else 8
    # its wreck
    d = feat_defs.get(u.get('corpse', '').lower())
    art.wreck = object_art(d['object'].lower(), team) if d and d.get('object') else None
    # its build picture
    p = ta.path('unitpics/%s.pcx' % u['unitname'].lower())
    art.pic = np.array(Image.open(p).convert('RGB').resize((PIC, PIC), Image.LANCZOS), np.float32) if p else None
    return art


def write_units(out, names, units, weapons, sounds, feat_defs, arts):
    """UNITS.DAT: the tables, without sprites (WORLDn.SPR holds those)."""
    assert len(names) <= MAX_UNITTYPES, len(names)
    wnames = []
    for n in names:
        for k in ('weapon1', 'weapon2', 'weapon3', 'explodeas', 'selfdestructas'):
            w = units[n].get(k, '').lower()
            if w and w in weapons and w not in wnames:
                wnames.append(w)
    assert len(wnames) <= MAX_WEAPONS, len(wnames)
    for w in wnames:
        weapons[w]['_key'] = w
    classes = []
    for n in names:
        if int(ta.num(units[n], 'bmcode')):
            c = move_class(units[n])
            if c and c not in classes:
                classes.append(c)
    assert len(classes) <= 6, classes
    recs = []
    wrecks = []
    for i, n in enumerate(names):
        u = units[n]
        art = arts[n]
        side = unit_side(u)
        mobile = int(ta.num(u, 'bmcode')) == 1
        builder = int(ta.num(u, 'builder'))
        opts = build_options(n, units)
        opts = [o for o in opts if o in names]
        kind = 0 if mobile else (2 if builder and opts else 1)
        flags = unit_flags(u, opts, weapons)
        wl = [wnames.index(u[k].lower()) if u.get(k, '').lower() in wnames else -1
              for k in ('weapon1', 'weapon2', 'weapon3')]
        dirs = DIRS if mobile else 1
        mc = classes.index(move_class(u)) if mobile and move_class(u) else 255
        cat = sounds_for(u)
        explode = wnames.index(u['explodeas'].lower()) if u.get('explodeas', '').lower() in wnames else -1
        selfd = wnames.index(u['selfdestructas'].lower()) if u.get('selfdestructas', '').lower() in wnames else -1
        opts_idx = [names.index(o) for o in opts][:MAX_BUILD]
        c = u.get('corpse', '').lower()
        has_wreck = c in feat_defs and art.wreck is not None
        wrecks.append(feature_record(c, feat_defs[c], FEAT_WRECK) if has_wreck else feature_record('', {}, FEAT_NONE))
        rec = (cstr(n.upper(), 10) + cstr(u.get('name', n), 20) + cstr(u.get('description', ''), 32) +
               be('BBBBBB', side, kind, int(ta.num(u, 'footprintx', 1)), int(ta.num(u, 'footprintz', 1)),
                  mc, len(opts_idx)) +
               be('hhhh', wl[0], wl[1], wl[2], explode) +
               be('I', flags) +
               be('HHHHHHHHH',
                  min(65535, int(ta.num(u, 'maxdamage', 100))),
                  int(round(ta.num(u, 'maxvelocity') * TA_FRAMES / TICKS * 256)),
                  int(round(ta.num(u, 'acceleration', 0.1) * (TA_FRAMES / TICKS) ** 2 * 256)),
                  min(65535, int(ta.num(u, 'turnrate', 500) * TA_FRAMES / TICKS)),
                  int(ta.num(u, 'sightdistance', 200)),
                  int(ta.num(u, 'builddistance', 60) or 60),
                  int(ta.num(u, 'workertime')),
                  int(ta.num(u, 'cruisealt')),
                  min(65535, int(ta.num(u, 'radardistance')) or int(ta.num(u, 'sonardistance')))) +
               be('III', int(ta.num(u, 'buildcostmetal')), int(ta.num(u, 'buildcostenergy')),
                  int(ta.num(u, 'buildtime', 100))) +
               be('iiiiiii',
                  per_tick(ta.num(u, 'energymake')), per_tick(ta.num(u, 'metalmake')),
                  per_tick(ta.num(u, 'energyuse')),
                  int(round(ta.num(u, 'extractsmetal') * 1e6)),
                  int(ta.num(u, 'windgenerator')),
                  int(ta.num(u, 'metalstorage')), int(ta.num(u, 'energystorage'))) +
               be('BB', dirs, min(255, art.radius)) +
               be('hhhh', art.top, cat[0], cat[1], i if has_wreck else -1) +
               be('hBBBB', selfd, min(255, int(ta.num(u, 'minwaterdepth'))),
                  min(255, int(ta.num(u, 'maxwaterdepth', 255))), min(255, int(ta.num(u, 'maxslope', 255))), 0) +
               be('%dH' % MAX_BUILD, *(opts_idx + [NO_TYPE] * MAX_BUILD)[:MAX_BUILD]) + yard_bits(u) +
               be('H', 0))
        assert len(rec) == 228, len(rec)
        recs.append(rec)
    wrecs = [weapon_record(weapons[w], sounds, units) for w in wnames]
    body = (b'OAU4' + be('HHH', len(wrecs), len(recs), len(classes)) +
            b''.join(be('BBB', *c) for c in classes))
    if len(body) & 1:
        body += b'\\0'
    body += b''.join(wrecs) + b''.join(recs) + b''.join(wrecks)
    open(os.path.join(out, 'UNITS.DAT'), 'wb').write(body)
    print('UNITS.DAT', len(body), 'bytes;', len(wrecs), 'weapons,', len(recs), 'units, classes', classes)
    return classes


def write_sprites(out, num, names, arts, mapper):
    """WORLDn.SPR: for each unit type its build picture, and its sprites with
    its wreck's, in the world's colours."""
    index = bytearray()
    data = Bank(8 + 12 * len(names))       # offsets from the file's start
    for n in names:
        art = arts[n]
        pic_ofs = data.add(image_planar(mapper.dither(art.pic))) if art.pic is not None else 0
        blob = Bank()
        frames = [rgba_sprite(img, ox, oy, mapper) for img, ox, oy in art.frames]
        table = bytearray(4 * (len(frames) + 1))
        blob.add(bytes(table))
        offs = [blob.add(f) for f in frames]
        wreck = blob.add(rgba_sprite(*art.wreck, mapper)) if art.wreck is not None else 0
        blob.data[0:4 * (len(frames) + 1)] = b''.join(be('I', o) for o in offs + [wreck])
        index += be('III', pic_ofs, data.add(bytes(blob.data)), len(blob.data))
    body = b'OAS3' + be('HH', len(names), 0) + bytes(index) + bytes(data.data)
    open(os.path.join(out, 'WORLD%d.SPR' % num), 'wb').write(body)
    print('WORLD%d.SPR' % num, len(body), 'bytes')


# ------------------------------------------------------------------ a world's art

def load_features():
    feats = {}
    # in name order, so that the result is the same whatever order the
    # filesystem lists them in (the web converter's is not the Mac's)
    for f in ta.walk('features'):
        if f.endswith('.tdf'):
            for k, v in ta.read_tdf(f).items():
                feats[k] = v
    return feats


BUTTONS = ['move', 'attack', 'stop', 'patrol', 'defend', 'blast', 'reclaim', 'repair', 'orders', 'build',
           'prev', 'next', 'fireord', 'moveord', 'capture', 'onoff']     # data.h's BTN_*


def write_panel(out, num, side, game_pal, mapper):
    """PANELnA.DAT or PANELnC.DAT: the panels round the battlefield, as TA lays
    them out at 640x480, and that side's order buttons. The ST's are half the
    size, 320x240, and its screen has 200 rows: the battlefield is 40
    shorter, so the bottom bar moves up from row 224 to 184 (the engine's
    VIEW_Y + VIEW_H)."""
    pal = ta.palette()
    panel = np.zeros((480, 640, 3), np.uint8)
    pre = 'arm' if side == 0 else 'cor'
    gui = gaf('armint' if side == 0 else 'corint') or gaf('armint')
    common = gaf('commongui')
    for fr, x, y in ((gui['panelside'][0], 0, 0), (gui['paneltop'][0], 128, 0),
                     (gui['panelbot'][0], 128, 447), ((common.get(pre + 'pan') or common['armpan'])[0], 0, 128)):
        blit_rgba(panel, gaf_rgba(fr, pal)[0], x, y)
    if ST:
        small = np.array(Image.fromarray(panel).resize((320, 240), Image.BOX))
        panel = np.concatenate([small[:184], small[224:240]])
    pidx = quant.Mapper(game_pal, spread=20).dither(panel.astype(np.float32))
    Image.fromarray(np.array(game_pal, np.uint8)[pidx]).save(
        os.path.join(PREVIEWS, 'panel%d%s.png' % (num, 'ac'[side])))
    # -- order buttons (each with its frames: up, down, lit)
    bank = Bank()
    brecs = []
    for b in BUTTONS:
        frs = common.get(pre + b) or common.get('arm' + b, [])
        offs = []
        for fr in frs[:6]:
            img = scaled_image(gaf_rgba(fr, pal)[0])
            offs.append(bank.add(rgba_sprite(img, 0, 0, mapper)))
        brecs.append(be('H', len(offs)) + b''.join(be('I', o) for o in (offs + [0] * 6)[:6]))
    body = pad4(image_planar(pidx) + be('H', len(BUTTONS)) + b''.join(brecs))
    body += bank.blob()
    open(os.path.join(out, 'PANEL%d%s.DAT' % (num, 'AC'[side])), 'wb').write(body)


def write_world(out, num, game_pal, mapper):
    """WORLDn.DAT: the palette, effects, cursors and titles, and the beams'
    colours."""
    pal = ta.palette()
    bank = Bank()
    # -- explosion and other effect animations
    fx = dict(gaf('fx'))
    fx.update(gaf('exp1'))
    arecs = []
    for a in ANIMS:
        seq = fx.get(a, [])
        offs = []
        if len(seq) > 12:
            seq = seq[::2]          # long animations at half their frames: the machines show fewer anyway
        for fr in seq[:16]:
            img, ox, oy = gaf_scaled(fr, pal)
            offs.append(bank.add(rgba_sprite(img, ox, oy, mapper)))
        tab = b''.join(be('I', o) for o in offs)
        arecs.append(be('HHI', len(offs), 0, bank.add(tab) if offs else 0))

    # -- cursors: normal, select, move, attack, build, patrol, cant, reclaim, guard, repair, capture
    cur = gaf('cursors')
    cnames = ['cursornormal', 'cursorselect', 'cursormove', 'cursorattack', 'cursorfindsite',
              'cursorpatrol', 'cursortoofar', 'cursorreclamate', 'cursordefend', 'cursorrepair',
              'cursorcapture']
    crecs = []
    for c in cnames:
        fr = (cur.get(c) or cur['cursornormal'])[0]
        img, ox, oy = gaf_scaled(fr, pal)
        crecs.append(be('I', bank.add(rgba_sprite(img, ox, oy, mapper))))

    # -- victory, defeat and paused titles
    ig = gaf('igtitles')
    trecs = []
    for t in ('igvictory', 'igdefeat', 'igpaused'):
        img = scaled_image(gaf_rgba(ig[t][0], pal)[0])
        trecs.append(be('I', bank.add(rgba_sprite(img, 0, 0, mapper))))

    # -- beams' colours: the game palette's 256 mapped onto this world's 16
    beams = mapper.nearest(np.array([pal], np.float32))[0]
    beams[255] = quant.WHITE        # the paralyzer's, whatever the colour there
    head = (b'OAW3' + palette_bytes(game_pal) +
            be('HHH', len(arecs), len(crecs), len(trecs)) + bytes(beams.astype(np.uint8)))
    body = head + b''.join(arecs) + b''.join(crecs) + b''.join(trecs)
    body = pad4(body)
    data = body + bank.blob()
    open(os.path.join(out, 'WORLD%d.DAT' % num), 'wb').write(data)
    print('WORLD%d.DAT' % num, len(data), 'bytes')


def fog_edges():
    """The fog over what is unexplored: fog.gaf's edge tiles, TILE pixels
    across (TA's 32, the ST's 16). A tile lies across the corner of four
    sight cells, a quarter on each; frame n of a set blacks out the quarters
    in the bits of n + 1 (1 top left, 2 top right, 4 bottom left, 8 bottom
    right) with an uneven edge. Black is solid; gray, a little larger, a
    fringe of every other pixel. For each of the four sets, each of the 16
    patterns, each quarter and each of its rows: the pixels left drawn, a
    word each, or on the ST a byte."""
    fog = gaf('fog')
    n, q = TILE, TILE // 2
    yy, xx = np.mgrid[0:n, 0:n]
    every_other = ((xx + yy) & 1) == 0

    def fog_mask(fr):
        """A frame's pixels as a 32x32 mask, halved on the ST: a pixel where
        at least two of its four are."""
        w, h, x, y, pix, tr = fr
        a = np.array(pix, np.uint8).reshape(h, w) != tr
        m = np.zeros((32, 32), bool)
        ys, xs = np.nonzero(a)
        X, Y = xs - x, ys - y
        ok = (X >= 0) & (X < 32) & (Y >= 0) & (Y < 32)
        m[Y[ok], X[ok]] = True
        return m.reshape(n, 32 // n, n, 32 // n).sum((1, 3)) >= 2 if n < 32 else m

    edges = bytearray()
    for v in range(1, 5):
        for pat in range(16):
            if pat == 0:
                dark = np.zeros((n, n), bool)
            elif pat == 15:
                dark = np.ones((n, n), bool)
            else:
                black = fog_mask(fog['black%d' % v][pat - 1])
                dark = black | (fog_mask(fog['gray%d' % v][pat - 1]) & every_other)
            for qy in range(2):
                for qx in range(2):
                    left = ~dark[qy * q:qy * q + q, qx * q:qx * q + q]
                    edges += (left @ BITS[16 - q:]).astype('>u2' if q == 16 else np.uint8).tobytes()
    return bytes(edges)


def write_common(out):
    """COMMON.DAT: the font and the fog's edges, the same in every world; on
    the ST, whose font is its own, the fog's alone."""
    bank = Bank()
    if ST:
        data = b'NHC1' + be('I', bank.add(fog_edges())) + bank.blob()
    else:
        pal = ta.palette()
        # -- the font: hattfont12, as 1-bit glyphs up to 16 wide
        font = gaf('hattfont12')
        seq = list(font.values())[0]
        base = seq[0x49][1]
        # The glyphs are shaded greys: the bright ones are the letter, and the
        # dark ones its outline, shadow and counters (the hole in a 0)
        bright = np.array(pal, np.uint8).max(axis=1) >= 147
        glyphs = bytearray()
        gofs = []
        for c in range(256):
            w, h, x, y, pix, tr = seq[c] if c < len(seq) else seq[0]
            px = np.array(pix, np.uint8).reshape(h, w)
            body = (px != tr) & bright[px]
            line = (px != tr) & ~bright[px]
            w2 = min(w, 16)
            # each row: the letter's word, then its outline's
            rows = np.stack([body[:, :w2] @ BITS[:w2], line[:, :w2] @ BITS[:w2]], axis=1)
            gofs.append(len(glyphs))
            glyphs += be('bbbb', w, h, x, y - base) + rows.astype('>u2').tobytes()
        font_ofs = bank.add(be('HH', base + 2, 0) + b''.join(be('H', o) for o in gofs) + bytes(glyphs))

        fog_ofs = bank.add(fog_edges())
        data = b'OAC3' + be('II', font_ofs, fog_ofs) + bank.blob()
    open(os.path.join(out, 'COMMON.DAT'), 'wb').write(data)
    print('COMMON.DAT', len(data), 'bytes')


# ------------------------------------------------------------------ missions

# data.h's COND_*: what wins, and what loses
COND = {'moveunittoradius': 1, 'killunittype': 2, 'destroyallunits': 3, 'captureunittype': 4,
        'buildunittype': 5, 'killenemycommander': 6, 'killalloftype': 7, 'unittypepassesz': 8,
        'commanderkilled': 10, 'allunitskilled': 11, 'allunitskilledoftype': 12,
        'unittypekilled': 13, 'anyunitpassesz': 14, 'deathtimerrunsout': 15,
        # the expansions': every enemy mobile unit destroyed, and holding out for a time
        'killallmobileunits': 9, 'victorytimerrunsout': 16}


def compile_script(text, unit_names, idents, size):
    """InitialMission text -> ops: (op, a, b, c) as i16s.

    1 move x z, 2 patrol x z, 3 wait ticks, 4 wait-for-attack [ident], 5
    attack-type t, 6 orders move fire, 7 build t count, 8 guard ident, 9
    attack x z, 10 self-destruct. 's' (make selectable) and 'u' (unload)
    give none: every unit is selectable, and transports carry nothing.
    """
    ops = []
    for tok in text.split(','):
        tok = tok.strip()
        if not tok:
            continue
        c, args = tok[0].lower(), tok[1:].split()
        try:
            if c == 'm':
                ops.append((1, int(float(args[0])), int(float(args[1])), 0))
            elif c == 'p':
                ops.append((2, int(float(args[0])), int(float(args[1])), 0))
            elif c == 'w':
                if tok[1:2].lower() == 'a':
                    who = tok[2:].split()
                    ops.append((4, idents.get(who[0], -1) if who else -1, 0, 0))
                else:
                    ops.append((3, min(32767, int(float(args[0]) * TICKS)), 0, 0))
            elif c == 'a':
                if len(args) >= 2 and args[0].lstrip('-').isdigit():
                    ops.append((9, int(args[0]), int(args[1]), 0))
                elif args and args[0].lower() in unit_names:
                    ops.append((5, unit_names.index(args[0].lower()), 0, 0))
            elif c == 'o':
                ops.append((6, int(args[0]) if args else 1, int(args[1]) if len(args) > 1 else 2, 0))
            elif c == 'b':
                if args and args[0].lower() in unit_names:
                    ops.append((7, unit_names.index(args[0].lower()), int(args[1]) if len(args) > 1 else 1, 0))
            elif c == 'g':
                if args and args[0] in idents:
                    ops.append((8, idents[args[0]], 0, 0))
            elif c == 'd' and not args:
                ops.append((10, 0, 0, 0))
        except (ValueError, IndexError):
            print('  script token skipped:', tok)
    # places kept on the map (a full game's mission has a move to x 81200),
    # and every value to 16 bits
    w, h = size
    out = []
    for op in ops:
        a, b, c = op[1], op[2], op[3]
        if op[0] in (1, 2, 9):
            a, b = min(max(a, 0), w - 1), min(max(b, 0), h - 1)
        out.append((op[0],) + tuple(min(max(v, -32768), 32767) for v in (a, b, c)))
    return out


def merge_tiles(thumbs, uses, tilemap, tile_bytes, limit):
    """Fits a map into limit tiles by drawing tiles that look nearly alike
    with one of them: each tile's 8x8 colour thumbnail is compared, the most
    used tiles are kept first, and the threshold rises until the rest fit."""
    n = len(thumbs)
    order = np.argsort(-np.array(uses), kind='stable')
    rep_idx = np.zeros(limit + 1, np.int64)                     # the representatives so far
    rep_thumbs = np.zeros((limit + 1, thumbs.shape[1]), np.float32)
    if n <= 4000:
        # every pair of thumbnails' distance, worked out once for all the passes
        dist = np.empty((n, n), np.float32)
        for s in range(0, n, 16):
            dist[s:s + 16] = np.sqrt(((thumbs[s:s + 16, None, :] - thumbs[None, :, :]) ** 2).mean(2))

        def dist_to(i, nreps):
            return dist[i, rep_idx[:nreps]]
    else:
        def dist_to(i, nreps):
            return np.sqrt(((rep_thumbs[:nreps] - thumbs[i]) ** 2).mean(1))
    lo, hi = 0.0, 64.0
    best = None
    for _ in range(14 if n <= 4000 else 9):
        t = (lo + hi) / 2
        nreps = 0
        assign = np.zeros(n, np.int32)
        for i in order:
            if nreps:
                d = dist_to(i, nreps)
                k = int(d.argmin())
                if d[k] < t:
                    assign[i] = k
                    continue
            if nreps == limit:
                nreps += 1          # one more than fits: a higher threshold, then
                break
            assign[i] = nreps
            rep_idx[nreps] = i
            rep_thumbs[nreps] = thumbs[i]
            nreps += 1
        if nreps <= limit:
            best = (t, [int(r) for r in rep_idx[:nreps]], assign.copy())
            hi = t
        else:
            lo = t
    t, reps, assign = best
    print('  merged %d tiles into %d (threshold %.1f)' % (n, len(reps), t))
    return [int(assign[v]) for v in tilemap], [tile_bytes[i] for i in reps]


BAND = 256          # map rows drawn at a time


def write_mission(out, m, t, mapper, game_pal, unit_names, classes, feat_defs):
    gh = m.ota
    pal = ta.palette()
    npal = np.array(pal, np.uint8)
    W, H = t.w, t.h
    tw, th = W // 2, H // 2
    # features: rocks and every shadow baked into the picture; the rest placed
    bakes = []          # (rgba, x, y, shade)
    placed = []
    ftypes = []         # names of the features placed, the mission's own
    metal = np.zeros((H, W), np.int32)
    blocked_feat = np.zeros((H, W), bool)
    geo = []
    for cz in range(H):
        for cx in range(W):
            f = t.feature[cz * W + cx]
            if f >= len(t.features):
                continue
            name = t.features[f].lower()
            d = feat_defs.get(name)
            if not d:
                continue
            fx, fz = int(ta.num(d, 'footprintx', 1)), int(ta.num(d, 'footprintz', 1))
            if int(ta.num(d, 'metal')) and 'rock' in name:
                metal[cz:cz + fz, cx:cx + fx] = int(ta.num(d, 'metal'))
            px, pz = cx * 16 + fx * 8, cz * 16 + fz * 8
            py = pz - t.height[min(cz, H - 1) * W + min(cx, W - 1)] // 2
            fn = d.get('filename', '').lower()
            g = gaf(fn) if fn else {}
            shad = g.get(d.get('seqnameshad', '').lower())
            if shad:
                s, sx, sy = gaf_rgba(shad[0], pal)
                bakes.append((s, px - sx, py - sy, 0.55))
            if baked(name, d):
                seq = g.get(d.get('seqname', '').lower())
                if seq:
                    s, sx, sy = gaf_rgba(seq[0], pal)
                    bakes.append((s, px - sx, py - sy, None))
                # metal deposits are built on, not walked round
                if int(ta.num(d, 'blocking', 1)) and not int(ta.num(d, 'metal')):
                    blocked_feat[cz:cz + fz, cx:cx + fx] = True
            else:
                if name not in ftypes:
                    ftypes.append(name)
                placed.append((ftypes.index(name), px, pz))
    # the picture a band at a time: TA's tiles and bakes at their own size,
    # halved for the ST, dithered, then cut into tiles of TILE pixels
    tiles_src = [npal[np.frombuffer(b, np.uint8).reshape(32, 32)] for b in t.tiles]
    tiles = {}
    tilemap = []
    tile_bytes = []
    thumbs = []
    uses = []
    T, S = TILE, BF_SCALE
    preview = np.zeros((th * 8, tw * 8), np.uint8)       # a quarter of TA's size
    for b0 in range(0, th * 32, BAND):
        rows = min(BAND, th * 32 - b0)
        img = np.zeros((rows, tw * 32, 3), np.float32)
        for ty in range(b0 // 32, (b0 + rows) // 32):
            for tx in range(tw):
                img[ty * 32 - b0:ty * 32 - b0 + 32, tx * 32:tx * 32 + 32] = tiles_src[t.tilemap[ty * tw + tx]]
        for s, x, y, shade in bakes:
            if y < b0 + rows and y + s.shape[0] > b0:
                blit_rgba(img, s, x, y - b0, shade)
        if S > 1:
            img = img.reshape(rows // 2, 2, tw * T, 2, 3).mean((1, 3))
        h0 = b0 // S
        q = mapper.dither(img, 0, h0)
        preview[h0 * S // 4:(h0 + rows // S) * S // 4] = q[::4 // S, ::4 // S]
        for ty in range(b0 // 32, (b0 + rows) // 32):
            for tx in range(tw):
                tq = q[ty * T - h0:ty * T - h0 + T, tx * T:tx * T + T]
                key = tq.tobytes()
                if key not in tiles:
                    tiles[key] = len(tile_bytes)
                    tile_bytes.append(planar_rows(tq))
                    sub = img[ty * T - h0:ty * T - h0 + T, tx * T:tx * T + T]
                    thumbs.append(sub.reshape(8, T // 8, 8, T // 8, 3).mean((1, 3)).ravel())
                    uses.append(0)
                uses[tiles[key]] += 1
                tilemap.append(tiles[key])
    Image.fromarray(np.array(game_pal, np.uint8)[preview]).save(os.path.join(PREVIEWS, m.file + '.png'))
    # passability for each movement class; a cell's slope is its corner spread
    hgt = np.array(t.height, np.int32).reshape(H, W)
    hp = np.pad(hgt, ((0, 1), (0, 1)), mode='edge')
    corners = np.stack([hp[:-1, :-1], hp[1:, :-1], hp[:-1, 1:], hp[1:, 1:]])
    slope = corners.max(0) - corners.min(0)
    depth = t.sealevel - hgt
    flags = np.zeros((H, W), np.uint8)
    for i, (ms, maxd, mind) in enumerate(classes):
        bad = (slope > ms) | (depth > maxd) | ((depth < mind) if mind > 0 else False) | blocked_feat
        flags |= (bad.astype(np.uint8) << i)
    flags |= (depth > 0).astype(np.uint8) << 6          # water
    flags |= blocked_feat.astype(np.uint8) << 7
    # the minimap: TA's own, fitted into 128x128, the ST's 64x64
    mw0, mh0, mpx = t.minimap
    mimg = npal[np.frombuffer(mpx, np.uint8).reshape(mh0, mw0)]
    # TA's minimaps are padded past the map's shape: keep the part it covers
    fit = min(mw0 / float(W), mh0 / float(H))
    keep_w, keep_h = max(1, min(mw0, int(round(W * fit)))), max(1, min(mh0, int(round(H * fit))))
    mimg = mimg[:keep_h, :keep_w]
    sc = (128.0 / BF_SCALE) / max(W * 16, H * 16)
    mw, mh = max(16, int(W * 16 * sc) // 16 * 16), max(1, int(H * 16 * sc))
    mm = Image.fromarray(mimg).resize((mw, mh), Image.BOX)
    mmi = mapper.dither(np.array(mm, np.float32))
    # objectives
    conds = []
    for k, v in gh.items():
        if k not in COND or isinstance(v, dict):
            continue
        parts = [p.strip() for p in v.split(',')]
        typ = -1
        args = [0, 0, 0]

        def typeof(p):
            return unit_names.index(p.lower()) if p.lower() in unit_names else -1

        def number(i):
            return int(ta.number(parts[i]))
        if k == 'moveunittoradius':
            typ = typeof(parts[0])
            args = [number(1), number(2), number(3)]
        elif k in ('killunittype', 'unittypekilled'):
            typ = typeof(parts[0])
            args = [number(1) if len(parts) > 1 and parts[1] else 1, 0, 0]
        elif k in ('allunitskilledoftype', 'captureunittype', 'buildunittype', 'killalloftype'):
            typ = typeof(parts[0])
        elif k == 'unittypepassesz':
            typ = typeof(parts[0])
            args = [number(1), 0, 0]
        elif k == 'anyunitpassesz':
            args = [number(0), 0, 0]
        elif k in ('deathtimerrunsout', 'victorytimerrunsout'):
            # seconds, as the briefings say: 1202 is "twenty minutes", 3600 "60 minutes"
            args = [number(0), 0, 0]
        elif v.strip() in ('0', ''):
            continue
        conds.append(be('hhhhh', COND[k], typ, *args))
    # schemas: units and their scripts
    schemas = []
    scripts = bytearray()
    need = []
    for si in range(int(ta.num(gh, 'schemacount', 1))):
        sch = gh.get('schema %d' % si)
        if not sch:
            continue
        ulist = []
        idents = {}
        entries = [v for k, v in sorted(sch.get('units', {}).items(), key=lambda kv: int(kv[0][4:].split('#')[0]))]
        # idents name a unit by its place among those placed: the known ones
        entries = [u for u in entries if u.get('unitname', '').lower() in unit_names]
        for i, u in enumerate(entries):
            if u.get('ident'):
                idents.setdefault(u['ident'], i)
        for u in entries:
            n = u.get('unitname', '').lower()
            if n not in unit_names:
                print('  unknown unit', n)
                continue
            if unit_names.index(n) not in need:
                need.append(unit_names.index(n))
            ops = compile_script(u.get('initialmission', ''), unit_names, idents, (W * 16, H * 16))
            so = len(scripts) // 8
            for op in ops:
                scripts += be('hhhh', *op)
            ang = int(ta.num(u, 'angle', 0))
            ulist.append(be('HBBhhHHH', unit_names.index(n), int(ta.num(u, 'player', 1)) - 1,
                            int(ta.num(u, 'healthpercentage', 100)), int(ta.num(u, 'xpos')),
                            int(ta.num(u, 'zpos')), ang & 0xffff, so, len(ops)))
        schemas.append(be('iiiiHH', int(ta.num(sch, 'humanmetal', 1000)), int(ta.num(sch, 'humanenergy', 1000)),
                          int(ta.num(sch, 'computermetal', 1000)), int(ta.num(sch, 'computerenergy', 1000)),
                          int(ta.num(sch, 'surfacemetal', 3)), len(ulist)) + b''.join(ulist))
    assert len(conds) <= 8 and len(schemas) <= 3, (len(conds), len(schemas))   # data.h's Mission
    # the features' sprites, in the world's colours
    bank = Bank()
    frecs = []
    for n in ftypes:
        d = feat_defs[n]
        spr = b''
        if d.get('object'):
            art = object_art(d['object'].lower(), 1 if n.startswith('cor') else 0)
            if art:
                spr = rgba_sprite(*art, mapper)
        elif d.get('filename') and d.get('seqname'):
            g = gaf(d['filename'].lower())
            seq = g.get(d['seqname'].lower())
            if seq:
                img, ox, oy = gaf_scaled(seq[0], pal)
                spr = rgba_sprite(img, ox, oy, mapper)
        frecs.append(feature_record(n, d, bank.add(spr) if spr else FEAT_NONE))
    # base metal everywhere else
    sm = int(ta.num(gh.get('schema 0', {}), 'surfacemetal', 3))
    metal[metal == 0] = sm
    # what the player may build: the mission's useonly list, or everything
    uo = ta.path('camps/useonly/%s.tdf' % m.base) if m.base == m.map else None
    allowed = set(k.lower().split('#')[0] for k in ta.read_tdf(uo)) if uo else set(unit_names)
    bits = np.zeros(MAX_UNITTYPES, np.uint8)
    for i, n in enumerate(unit_names):
        bits[i] = n in allowed

    def assemble(tilemap, tile_bytes):
        head = (b'OAM4' + cstr(m.name, 40) +
                be('HHHHHHHHHHHHHHHHHHHH', W, H, tw, th, len(tile_bytes), t.sealevel, mw, mh, len(ftypes),
                   len(placed), len(conds), int(ta.num(gh, 'solarstrength')), int(ta.num(gh, 'minwindspeed')),
                   int(ta.num(gh, 'maxwindspeed')), len(schemas), int(ta.num(gh, 'tidalstrength')), m.world,
                   m.side, int(ta.num(gh, 'lavaworld')), len(need)))
        body = head + b''.join(conds) + b''.join(be('H', n) for n in need) + np.packbits(bits).tobytes()
        body += b''.join(frecs)
        body += b''.join(be('HHH', *p) for p in placed)
        body += be('I', len(scripts) // 8) + bytes(scripts)
        for s in schemas:
            body += s
        body += b''.join(be('H', v) for v in tilemap)
        body += hgt.astype(np.uint8).tobytes() + flags.tobytes() + np.clip(metal, 0, 255).astype(np.uint8).tobytes()
        body += image_planar(mmi)
        body = pad4(body)
        body += b''.join(tile_bytes)
        return body + bank.blob()
    # the tiles: what MISSION_BUDGET leaves beside the map and what the engine
    # keeps for it, and what MISSION_TOTAL leaves beside the whole file and
    # those arrays (the expansions' features can take a megabyte)
    mem = map_memory(W, H, len(classes))[0]
    rest = len(assemble(tilemap, [])) + engine_memory(W, H, len(classes))[0]
    limit = min(MAX_TILES, tile_room(mem), (MISSION_TOTAL - rest) // TILE_BYTES)
    if limit < MIN_TILES:
        print('  mission left out, too little room for its tiles:', m.base, limit)
        return False
    if len(tile_bytes) > limit:
        tilemap, tile_bytes = merge_tiles(np.array(thumbs, np.float32), uses, tilemap, tile_bytes, limit)
    body = assemble(tilemap, tile_bytes)
    open(os.path.join(out, m.file.upper() + '.DAT'), 'wb').write(body)
    print(m.file.upper() + '.DAT', len(body), 'bytes,', len(tile_bytes), 'tiles,', len(placed), 'features,',
          len(ftypes), 'kinds')
    return True


# ------------------------------------------------------------------ pictures and sound

def write_picture(src, dst):
    """A full-screen picture with its own 16-colour palette, error-diffused:
    TA's 640x480, or for the ST made 320x200, a fifth flatter than half its
    size, which an ST's taller pixels make up for on its monitor."""
    im = Image.open(src).convert('RGB').resize((640, 480))
    if ST:
        im = im.resize((320, 200), Image.LANCZOS)
    a = np.array(im, np.float32)
    pal = quant.build_picture(a.reshape(-1, 3)[::3])
    q = quant.diffuse(a, pal)
    Image.fromarray(np.array(pal, np.uint8)[q]).save(os.path.join(PREVIEWS, os.path.basename(dst) + '.png'))
    open(dst, 'wb').write(palette_bytes(pal) + image_planar(q))


# What a plain ST, which has no DMA sound, plays on its YM chip for a sound:
# data.h's YM_* kinds, in order, and the first kind whose part a sound's
# name contains; a selection's sound ends in "sel", and the rest are devices
YM_NAMES = ('none', 'click', 'select', 'move', 'device', 'cantdo', 'warning', 'done', 'nano',
            'laser', 'hit', 'gun', 'rocket', 'small', 'medium', 'large', 'nuke')
YM_KINDS = (('xplonuk', 'nuke'), ('xplolrg', 'large'), ('xplobld', 'large'), ('xplomas', 'large'),
            ('xplomed', 'medium'), ('xplosml', 'small'), ('lasrhit', 'hit'), ('lashit', 'hit'),
            ('lasr', 'laser'), ('disigun', 'laser'), ('cannon', 'gun'), ('canlite', 'gun'),
            ('largegun', 'gun'), ('armsml', 'gun'), ('rock', 'rocket'), ('cantdo', 'cantdo'),
            ('metalno', 'cantdo'), ('warning', 'warning'), ('unitdone', 'done'), ('victory', 'done'),
            ('nanlath', 'nano'), ('beep', 'click'), ('button', 'click'), ('build', 'click'),
            ('mov', 'move'))


def ym_kind(name):
    kind = next((k for part, k in YM_KINDS if part in name), 'select' if name.endswith('sel') else 'device')
    return YM_NAMES.index(kind)


def write_sounds(out):
    """Short sounds at 12517 Hz, longer ones at 6258 Hz; none past MAX_SOUND
    seconds. They live in ST-RAM: past SOUND_BUDGET, as with the expansions'
    too, the long ones are cut shorter, and then more of them slower. The
    ST's are all at 6258 Hz, the rate its mixer plays at."""
    paths = [ta.path('sounds/%s.wav' % n) for n in SOUNDS.names]
    lens = []
    for p in paths:
        w = wave.open(p)
        lens.append(w.getnframes() / float(w.getframerate()))

    def rate(secs):
        return 12517 if secs <= short and not ST else 6258
    # the head (below): OAS2, a count and 12 bytes a sound (its samples'
    # offset and length, 1 for 12517 Hz, and the YM_ kind a plain ST plays
    # in its place); each sound's samples, a byte each, padded to an even
    # length
    for short, longest in SOUND_STEPS:
        if 6 + 12 * len(lens) + sum(min(secs, longest) * rate(secs) + 1 for secs in lens) <= SOUND_BUDGET:
            break
    else:
        sys.exit('The sounds take more than SOUND_BUDGET however short they are cut (SOUND_STEPS)')
    if (short, longest) != SOUND_STEPS[0]:
        print('  sounds over %d bytes: 12517 Hz up to %.1f s, none past %.1f s' % (SOUND_BUDGET, short, longest))
    data = bytearray()
    offs = []
    for n, p, secs in zip(SOUNDS.names, paths, lens):
        code = 1 if rate(secs) == 12517 else 0
        smp = np.frombuffer(read_wav(p, rate(secs)), np.int8).astype(np.float32)
        cap = int(longest * rate(secs))
        if len(smp) > cap:
            fade = int(0.25 * rate(secs))
            smp = smp[:cap]
            smp[-fade:] *= np.linspace(1, 0, fade)
        b = np.clip(np.round(smp), -128, 127).astype(np.int8).tobytes()
        if len(b) & 1:
            b += b'\\0'
        offs.append((len(data), len(b), code, ym_kind(n)))
        data += b
    head = b'OAS2' + be('H', len(offs)) + b''.join(be('IIHH', o, l, c, k) for o, l, c, k in offs)
    open(os.path.join(out, 'SOUNDS.DAT'), 'wb').write(head + bytes(data))
    print('SOUNDS.DAT', len(head) + len(data), 'bytes,', len(offs), 'sounds')


def music_tracks(out, folder):
    """The CD's tracks as signed 8-bit mono at STREAM_RATE, MUSICnn.SND; each one
    as calm (0) or loud (1), for the game to play the loud ones in battle:
    the busier half, by how much the sound changes from one moment to the
    next (drums and brass against strings and pads). Returns [(number,
    kind, samples)]."""
    tracks = []
    for f in sorted(os.listdir(folder)):
        if not (f.startswith('track') and f.endswith('.wav')):
            continue
        num = int(f[5:7])
        a, fr, ch = wav_samples(os.path.join(folder, f))
        busy = int(np.abs(np.diff(a[::4])).mean())
        s = resample(a, fr, STREAM_RATE, 256 * ch)
        open(os.path.join(out, 'MUSIC%02d.SND' % num), 'wb').write(s)
        tracks.append([num, busy, len(s)])
        print('MUSIC%02d.SND' % num, len(s), 'bytes, busy', busy)
    order = sorted(tracks, key=lambda t: (t[1], t[0]))
    for i, t in enumerate(order):
        t[1] = 1 if i >= len(order) // 2 else 0
    return [tuple(t) for t in tracks]


FILM_GROUPS = 20    # a film's picture's 16-pixel groups across its 320 pixels
# its rows and planes, TT low's 320x240 in 256 colours, and its file's mark
# (film.c's; the ST's in set_target())
FILM_LINES, FILM_PLANES, FILM_MAGIC = 240, 8, b'OAF3'
FILM_SAME = 8       # a group whose colours change less than this on average stays as it is
# A film's budget: a frame's share, a little less than a TT reads from
# GemDrive and draws in a frame's time (the splash film asks for more); what
# the player reads before the first frame (FILM_LEAD in film.c); and what
# quieter frames may save for busier ones, which a TT with 4 MB of TT-RAM
# has room to read ahead. An ST's frames are half the size, and it is
# given less of them (set_target()), as its disk is slower.
FILM_FRAME_BYTES = 26 * 1024
FILM_LEAD = 1024 * 1024
FILM_BANK = 2048 * 1024


def film_planes(idx, planes):
    """A 320-wide picture's palette indices as interleaved planes, TT low's 8
    or ST low's 4: (rows, 20, planes * 2) bytes, a group's plane words."""
    words = plane_words(idx, planes=planes)
    return words.astype('>u2').view(np.uint8).reshape(idx.shape[0], FILM_GROUPS, planes * 2)


def film_kmeans(x, cent, iters):
    """k-means of the colours x (n x 3, weighted as quant's) from the centres
    cent (16 x 3), deterministic: returns the centres. A centre no colour
    is nearest moves to the colour served worst, as one left from another
    scene would stay unused."""
    cent = cent.copy()
    for _ in range(iters):
        d = ((x[:, None, :] - cent[None, :, :]) ** 2).sum(-1)
        lab = d.argmin(1)
        worst = d.min(1)
        for k in range(len(cent)):
            m = lab == k
            if m.any():
                cent[k] = x[m].mean(0)
            else:
                i = int(worst.argmax())
                cent[k] = x[i]
                worst[i] = 0
    return cent


def film_error(x, pal):
    """How far the colours x (weighted) lie from a palette (weighted), on average."""
    return float(np.sqrt(((x[:, None, :] - pal[None, :, :]) ** 2).sum(-1).min(1)).mean())


def st_film_palette(rgb, pal):
    """An ST film frame's 16 colours: the last frame's, pal, while they serve
    it about as well as colours chosen for it, else those (k-means from the
    last frame's, so that the colours change as little as they can). rgb is
    the frame (h, w, 3); returns 16 (r, g, b), STE levels."""
    x = rgb[::4, ::4].reshape(-1, 3).astype(np.float32) * quant.WEIGHT
    if pal is None:
        # seeded from colours spread through the frame, darkest to lightest
        order = np.argsort(x @ np.array([0.3, 0.59, 0.11], np.float32), kind='stable')
        cent = film_kmeans(x, x[order[np.linspace(0, len(x) - 1, 16).astype(np.int64)]], 10)
    else:
        old = np.array(pal, np.float32) * quant.WEIGHT
        cent = film_kmeans(x, old, 4)
    new = [quant.to_levels(np.clip(c / quant.WEIGHT, 0, 255)) for c in cent]
    if pal is None or film_error(x, old) > 1.15 * film_error(x, np.array(new, np.float32) * quant.WEIGHT) + 2:
        return new
    return pal


def write_films(out, folder):
    """FILMn.DAT: a film at 15 frames a second. For the TT, in TT low
    resolution: each frame its palette when it changed (256 TT colours),
    then a bit for each 16-pixel group of its 320x240 picture that looks
    different from what is shown (by FILM_SAME), then those groups. For the
    ST, the same in ST low: 320x200, the 16 colours chosen for the frame
    (st_film_palette()) and the picture dithered onto them, and a group
    redrawn where its colours on average differ from what is shown. A frame
    over its budget (by FILM_FRAME_BYTES and FILM_BANK) is left out,
    changing nothing, and the next one shows what it would have. FILMn.SND:
    its sound. ffmpeg decodes the films' Smacker; without it there are
    none."""
    ffmpeg = shutil.which('ffmpeg')
    if not ffmpeg:
        print('no ffmpeg: the films are left out')
        return
    for num in range(1, 6):
        src = os.path.join(folder, '%d.smk' % num)
        if not os.path.exists(src):
            continue
        head = open(src, 'rb').read(12)
        w, h = struct.unpack_from('<II', head, 4)
        size = w * h + 1024
        proc = subprocess.Popen([ffmpeg, '-v', 'error', '-i', src, '-f', 'rawvideo', '-pix_fmt', 'pal8', '-'],
                                stdout=subprocess.PIPE)
        rows = np.arange(FILM_LINES) * h // FILM_LINES
        recs = []
        prev_pal = None
        st_pal = None
        shown = np.zeros((FILM_LINES, FILM_GROUPS * 16), np.uint8)
        bank = FILM_LEAD
        k = 0
        while True:
            b = proc.stdout.read(size)
            if len(b) < size:
                break
            k += 1
            if (k - 1) & 1:
                continue            # 30 frames a second, shown at 15
            src_idx = np.frombuffer(b, np.uint8, w * h).reshape(h, w)[rows]
            argb = np.frombuffer(b, '<u4', 256, w * h).astype(np.int64)
            rgb = np.stack([(argb >> 16) & 255, (argb >> 8) & 255, argb & 255], axis=1)
            if ST:
                # each pair of pixels' colours, on the 16 chosen for the frame
                img = (rgb[src_idx[:, ::2]] + rgb[src_idx[:, 1::2]]).astype(np.float32) / 2
                st_pal = st_film_palette(img, st_pal)
                idx = quant.Mapper(st_pal).dither(img)
                pal = palette_bytes(st_pal)
                # what is shown, in this frame's colours, against the frame:
                # each group's colours on average, as the dither's speckle
                # differs from frame to frame where the picture does not
                pal_rgb = np.array(st_pal, np.float32)
                means = img.reshape(FILM_LINES, FILM_GROUPS, 16, 3).mean(axis=2)
                diff = np.abs(pal_rgb[shown].reshape(FILM_LINES, FILM_GROUPS, 16, 3).mean(axis=2) - means).sum(axis=2)
                same = FILM_SAME * 3
            else:
                idx = src_idx[:, ::2]
                tt = (rgb * 15 + 127) // 255
                pal = ((tt[:, 0] << 8) | (tt[:, 1] << 4) | tt[:, 2]).astype('>u2').tobytes()
                # what is shown, through this frame's palette, against the frame
                diff = np.abs(rgb[idx] - rgb[shown]).reshape(FILM_LINES, FILM_GROUPS, 16 * 3).sum(axis=2)
                same = FILM_SAME * 16 * 3
            changed = diff >= same if recs else np.ones((FILM_LINES, FILM_GROUPS), bool)
            body = b''
            flags = 0
            bank = min(bank + FILM_FRAME_BYTES, FILM_BANK)
            if recs and 6 + (pal != prev_pal) * len(pal) + FILM_LINES * FILM_GROUPS // 8 + \\
                    changed.sum() * FILM_PLANES * 2 > bank:
                changed[:] = False      # over the budget: the frame is left out
            elif pal != prev_pal:
                body += pal
                flags |= 1
                prev_pal = pal
            shown[np.repeat(changed, 16, axis=1)] = idx[np.repeat(changed, 16, axis=1)]
            groups = film_planes(shown, FILM_PLANES)
            body += np.packbits(changed.ravel()).tobytes() + groups[changed].tobytes()
            bank -= 6 + len(body)
            recs.append(be('IH', len(body), flags) + body)
        proc.wait()
        data = FILM_MAGIC + be('HHH', len(recs), 15, FILM_LINES) + b''.join(recs)
        open(os.path.join(out, 'FILM%d.DAT' % num), 'wb').write(data)
        # its sound, mono 22050 Hz from ffmpeg, then the converter's own resampling
        a = subprocess.run([ffmpeg, '-v', 'error', '-i', src, '-vn', '-f', 's16le', '-ac', '1', '-ar', '22050', '-'],
                           stdout=subprocess.PIPE, check=True).stdout
        snd = resample(np.frombuffer(a, '<i2').astype(np.int64), 22050, STREAM_RATE, 256)
        open(os.path.join(out, 'FILM%d.SND' % num), 'wb').write(snd)
        print('FILM%d.DAT' % num, len(data), 'bytes,', len(recs), 'frames;', 'FILM%d.SND' % num, len(snd), 'bytes')


def write_game(out, camps, worlds, tracks):
    """GAME.DAT: the campaigns, their missions, and the music."""
    body = b'OAG3'
    missions = [m for c in camps for m in c.missions]
    body += be('HHHHHH', len(camps), len(missions), len(worlds), len(tracks), 0, 0)
    first = 0
    for c in camps:
        body += cstr(c.name, 24) + be('BBHH', c.side, c.game, first, len(c.missions))
        first += len(c.missions)
    for m in missions:
        body += cstr(m.name, 40) + cstr(m.file.upper(), 10) + be('BBH', m.world, m.side, 0)
    for num, kind, n in tracks:
        body += be('BBI', num, kind, n)
    open(os.path.join(out, 'GAME.DAT'), 'wb').write(body)
    print('GAME.DAT', len(body), 'bytes:', len(camps), 'campaigns,', len(missions), 'missions,', len(tracks), 'tracks')


MAX_SOUND = 1.6
SOUND_RATE_ST = 6258            # the ST's mixer's rate, its effects' and its narration's
SOUND_BUDGET = 1100 * 1024      # SOUNDS.DAT's bytes, to leave ST-RAM free as the full game does
# (the longest at 12517 Hz, the longest at all), in turn until the sounds fit
SOUND_STEPS = [(0.5, MAX_SOUND), (0.5, 1.4), (0.5, 1.2), (0.5, 1.0), (0.4, 1.0), (0.3, 1.0), (0.2, 1.0),
               (0.0, 1.0), (0.0, 0.8)]
SOUNDS = Sounds()

PREVIEWS = None     # where pictures of the converted art go


def main():
    global PREVIEWS
    args = sys.argv[1:]
    set_target(bool(args) and args[0] == '--st')
    if ST:
        args = args[1:]
    ta.ROOT = args[0]
    # the expansions beside the data, those OA_EXPANSIONS names (both unless
    # it says)
    here = os.path.dirname(os.path.abspath(ta.ROOT))
    want = os.environ.get('OA_EXPANSIONS', 'cc,bt').lower().split(',')
    ta.OVER = [os.path.join(here, e) for e, _ in EXPANSIONS if e in want and os.path.isdir(os.path.join(here, e))]
    print('expansions', [os.path.basename(e) for e in ta.OVER])
    out = args[1]
    os.makedirs(out, exist_ok=True)
    PREVIEWS = args[2] if len(args) > 2 else os.path.join(os.path.dirname(os.path.abspath(out)), 'previews')
    os.makedirs(PREVIEWS, exist_ok=True)
    camps = find_missions()
    missions = [m for c in camps for m in c.missions]
    only = [b for b in os.environ.get('OA_ONLY', '').lower().split(',') if b]
    for m in missions:
        if m.file in only and m.base not in only:
            only.append(m.base)
    # the worlds, in the order their first missions come
    worlds = []
    for m in missions:
        if m.planet not in worlds:
            worlds.append(m.planet)
        m.world = worlds.index(m.planet)
    print('worlds', worlds)
    units, weapons = load_defs()
    feat_defs = load_features()
    names = sorted(units)
    for i, n in enumerate(ENGINE_ANIMS):
        assert anim_ref(n) == i, n
    # interface sounds the engine plays by number (see data.h, SND_*)
    for i, n in enumerate(('beep2', 'beep4', 'button9', 'cantdo4', 'xplomed2', 'xplosml3', 'xplolrg3',
                           'twractv1', 'unitdone', 'build1', 'metalno1', 'warning1', 'nanlath1',
                           'victory2', 'xplobld1')):
        assert SOUNDS.ref(n) == i, n
    # every unit drawn once
    arts = {}
    for n in names:
        u = units[n]
        dirs = DIRS if int(ta.num(u, 'bmcode')) == 1 else 1
        arts[n] = render_unit(u.get('objectname', n).lower(), u, unit_side(u), dirs, feat_defs)
    print('units drawn:', len(arts))
    classes = write_units(out, names, units, weapons, SOUNDS, feat_defs, arts)
    for extra in ('explode2', 'explode3', 'explode4', 'explode5', 'explosion', 'smoke 1', 'nuke1'):
        anim_ref(extra)
    write_common(out)
    left_out = []
    for num, planet in enumerate(worlds):
        wm = [m for m in missions if m.world == num]
        if only and not any(m.base in only for m in wm):
            continue
        # a world's maps at a time: all of them at once fill a computer's memory
        maps = {m.base: ta.read_tnt(ta.path('maps/%s.tnt' % m.map)) for m in wm}
        game_pal = gather_palette([maps[m.base] for m in wm])
        print('world', num + 1, planet, 'palette', game_pal)
        mapper = quant.Mapper(game_pal, spread=30)
        write_world(out, num + 1, game_pal, mapper)
        for side in (0, 1):
            write_panel(out, num + 1, side, game_pal, mapper)
        write_sprites(out, num + 1, names, arts, mapper)
        for m in wm:
            if (not only or m.base in only) and not write_mission(out, m, maps[m.base], mapper, game_pal,
                                                                  names, classes, feat_defs):
                left_out.append(m)
        # before the next world's are read
        del maps, game_pal, mapper
    write_sounds(out)
    for c in camps:
        c.missions = [m for m in c.missions if m not in left_out]
    camps = [c for c in camps if c.missions]
    missions = [m for m in missions if m not in left_out]
    # each mission's briefing, narration and loading picture
    last_glam = None
    for m in missions:
        if only and m.base not in only:
            continue
        brief = m.ota.get('brief', '')
        p = ta.path('camps/briefs/%s.txt' % brief.lower()) if brief else None
        txt = open(p, 'rb').read() if p else getattr(m, 'brief', '').encode('latin-1')
        # its first line ("MISSION n...") and the closing END left out; the
        # line break that ends the first line stays, a blank line under the
        # mission's name
        if txt.startswith(b'MISSION'):
            txt = txt[txt.index(b'\\n'):] if b'\\n' in txt else b''
        txt = txt.rstrip()
        if txt.endswith(b'END'):
            txt = txt[:-3]
        open(os.path.join(out, m.file.upper() + '.TXT'), 'wb').write(txt)
        nar = ta.path('camps/briefs/%s.wav' % m.ota.get('narration', '').lower())
        open(os.path.join(out, m.file.upper() + '.SND'), 'wb').write(read_wav(nar, STREAM_RATE) if nar else b'')
        g = ta.path('bitmaps/glamour/%s.pcx' % m.ota.get('glamour', '').lower())
        dst = os.path.join(out, m.file.upper() + '.IMG')
        if g:
            write_picture(g, dst)
            last_glam = dst
        elif last_glam:
            shutil.copyfile(last_glam, dst)      # the demo has two of its three
    write_picture(ta.path('bitmaps/frontendx.pcx'), os.path.join(out, 'TITLE.IMG'))
    write_picture(ta.path('bitmaps/singlebg.pcx'), os.path.join(out, 'SINGLE.IMG'))
    write_picture(ta.path('bitmaps/mbriefarm.pcx'), os.path.join(out, 'BRIEFARM.IMG'))
    write_picture(ta.path('bitmaps/mbriefcor.pcx') or ta.path('bitmaps/mbriefarm.pcx'),
                  os.path.join(out, 'BRIEFCOR.IMG'))
    tracks = []
    music = os.path.join(here, 'music')
    if os.path.isdir(music) and not only:
        tracks = music_tracks(out, music)
    video = os.path.join(here, 'video')
    if os.path.isdir(video) and not only:
        write_films(out, video)
    write_game(out, camps, worlds, tracks)


if __name__ == '__main__':
    main()
`,n=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Unpacks a Total Annihilation HPI archive into a folder.

usage: hpi_extract.py archive.hpi outdir

Hpi reads an archive held in memory, for other tools: its files by path,
lower case.
"""
import os, struct, sys, zlib
import numpy as np


def lz77(src, size):
    out = bytearray()
    win = bytearray(4096)
    w = 1
    i = 0
    n = len(src)
    while i < n:
        flags = src[i]; i += 1
        for b in range(8):
            if not (flags >> b) & 1:
                c = src[i]; i += 1
                out.append(c); win[w] = c; w = (w + 1) & 0xfff
            else:
                v = src[i] | (src[i + 1] << 8); i += 2
                p = v >> 4
                if p == 0:
                    return bytes(out)
                for _ in range((v & 15) + 2):
                    c = win[p]; out.append(c); win[w] = c
                    w = (w + 1) & 0xfff; p = (p + 1) & 0xfff
    return bytes(out)


class Hpi:
    """An HPI archive's bytes: files lists its paths, read() unpacks one."""

    def __init__(self, data):
        raw = np.frombuffer(data, dtype=np.uint8)
        magic, ver, dsize, hkey, start = struct.unpack_from('<5I', data[:20])
        assert magic == 0x49504148 and ver == 0x10000, 'not an HPI archive'
        k = hkey & 0xff
        if k:
            key = (~((k >> 6) | (k << 2))) & 0xff
            pos = (np.arange(len(raw), dtype=np.uint32) & 0xff).astype(np.uint8)
            dec = pos ^ (~raw) ^ np.uint8(key)
            dec[:20] = raw[:20]
            self.d = dec.tobytes()
        else:
            self.d = bytes(data)
        self.files = {}         # path -> its entry's offset, in the archive's order
        self.dirs = []          # every folder's path, empty ones too
        self._walk(start, '')

    def _cstr(self, o):
        return self.d[o:self.d.index(b'\\0', o)].decode('latin-1')

    def _walk(self, o, path):
        n, lst = struct.unpack_from('<II', self.d, o)
        for e in range(n):
            no, do, isdir = struct.unpack_from('<IIB', self.d, lst + 9 * e)
            p = path + self._cstr(no).lower()
            if isdir:
                self.dirs.append(p)
                self._walk(do, p + '/')
            else:
                self.files[p] = do

    def read(self, p):
        d = self.d
        off, size, comp = struct.unpack_from('<IIB', d, self.files[p])
        if comp == 0:
            return d[off:off + size]
        nchunks = (size + 65535) // 65536
        q = off + 4 * nchunks
        out = bytearray()
        for c in range(nchunks):
            csz = struct.unpack_from('<I', d, off + 4 * c)[0]
            _, _, ctype, enc, comp_sz, dec_sz, _ = struct.unpack('<IBBBIII', d[q:q + 19])
            payload = d[q + 19:q + 19 + comp_sz]
            if enc:
                a = np.frombuffer(payload, dtype=np.uint8)
                idx = (np.arange(len(a)) & 0xff).astype(np.uint8)
                payload = ((a - idx) ^ idx).astype(np.uint8).tobytes()
            if ctype == 1:
                out += lz77(payload, dec_sz)
            elif ctype == 2:
                out += zlib.decompress(payload)
            else:
                out += payload
            q += csz
        return bytes(out[:size])

    def extract(self, outdir):
        """Writes every file under outdir; returns how many."""
        for p in self.dirs:
            os.makedirs(os.path.join(outdir, *p.split('/')), exist_ok=True)
        for p in self.files:
            dst = os.path.join(outdir, *p.split('/'))
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            with open(dst, 'wb') as f:
                f.write(self.read(p))
        return len(self.files)


def main():
    src, outdir = sys.argv[1], sys.argv[2]
    os.makedirs(outdir, exist_ok=True)
    with open(src, 'rb') as f:
        n = Hpi(f.read()).extract(outdir)
    print(n, 'files')


if __name__ == '__main__':
    main()
`,r=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Writes one resource of a Windows program file (PE) to a file.

usage: pe_resource.py installer.exe TYPE ID LANG out
"""
import struct, sys

def main():
    path, rtype, rid, lang, out = sys.argv[1:6]
    rid, lang = int(rid), int(lang)
    d = open(path, 'rb').read()
    pe = struct.unpack_from('<I', d, 0x3c)[0]
    nsec = struct.unpack_from('<H', d, pe + 6)[0]
    optsz = struct.unpack_from('<H', d, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from('<H', d, opt)[0]
    ddir = opt + (96 if magic == 0x10b else 112)
    rsrc_rva = struct.unpack_from('<I', d, ddir + 2 * 8)[0]
    secs = []
    for i in range(nsec):
        s = opt + optsz + i * 40
        vsz, va, rawsz, rawp = struct.unpack_from('<IIII', d, s + 8)
        secs.append((va, max(vsz, rawsz), rawp))
    def off(rva):
        for va, sz, rp in secs:
            if va <= rva < va + sz:
                return rva - va + rp
        raise ValueError(rva)
    base = off(rsrc_rva)
    def entries(o):
        nn, ni = struct.unpack_from('<HH', d, o + 12)
        for i in range(nn + ni):
            name, tgt = struct.unpack_from('<II', d, o + 16 + i * 8)
            if name & 0x80000000:
                p = base + (name & 0x7fffffff)
                n = struct.unpack_from('<H', d, p)[0]
                key = d[p + 2:p + 2 + 2 * n].decode('utf-16le')
            else:
                key = name
            yield key, tgt
    def find(o, key):
        for k, t in entries(o):
            if k == key:
                return t
        raise KeyError(key)
    t = find(base, rtype)
    t = find(base + (t & 0x7fffffff), rid)
    t = find(base + (t & 0x7fffffff), lang)
    rva, size = struct.unpack_from('<II', d, base + t)
    o = off(rva)
    open(out, 'wb').write(d[o:o + size])
    print(out, size)

main()
`,i=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Sums a Hatari profile.txt's call graph per function: exclusive and
inclusive cycles, largest first."""
import re, sys
tot = {}
for line in open(sys.argv[1], errors='replace'):
    if not line.startswith('0x'):
        continue
    name = line.rsplit(',', 1)[-1].strip()
    ex = inc = calls = 0
    for m in re.finditer(r'= (\\d+) \\w+ (\\d+)/(\\d+)/(\\d+)/\\d+/\\d+ (\\d+)/(\\d+)/(\\d+)/\\d+/\\d+', line):
        calls += int(m.group(1)); inc += int(m.group(4)); ex += int(m.group(7))
    a = tot.setdefault(name, [0, 0, 0])
    a[0] += ex; a[1] += inc; a[2] += calls
allc = sum(v[0] for v in tot.values()) or 1
for n, (ex, inc, calls) in sorted(tot.items(), key=lambda kv: -kv[1][0])[:int(sys.argv[2]) if len(sys.argv) > 2 else 25]:
    print('%-28s excl %5.1f%% %11d  incl %11d  calls %d' % (n, 100.0 * ex / allc, ex, inc, calls))
`,a=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""The 16-colour palette and the ordered dither that maps art onto it.

An STE's palette has 4 bits per gun, so every entry is a multiple of 17.
"""
import numpy as np

BAYER4 = (np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]], np.float32) + 0.5) / 16 - 0.5

# Entries the engine names: everything else is chosen from the art.
BLACK, WHITE, ARMBLUE, CORERED, YELLOW, NANOGREEN = 0, 15, 1, 2, 3, 4
FIXED = {
    BLACK: (0, 0, 0),
    WHITE: (255, 255, 255),
    ARMBLUE: (34, 85, 221),
    CORERED: (204, 34, 17),
    YELLOW: (255, 221, 68),
    NANOGREEN: (102, 238, 85),
    13: (119, 119, 119),
    14: (187, 187, 187),
}
WEIGHT = np.array([0.30, 0.59, 0.11], np.float32) ** 0.5 * 1.7


def to_levels(c):
    """Rounds 8-bit guns to 16 levels (multiples of 17), an STE's."""
    return tuple(int(round(v / 17.0)) * 17 for v in c)


FREE = [i for i in range(16) if i not in FIXED]


def _kmeans(samples, iters, seed):
    """Centres for the free entries, beside the fixed ones: k-means over the
    sample colours (N x 3), weighted, seeded from samples chosen at random."""
    rng = np.random.default_rng(seed)
    fixed = np.array([FIXED[i] for i in sorted(FIXED)], np.float32) * WEIGHT
    x = samples.astype(np.float32) * WEIGHT
    cent = x[rng.choice(len(x), len(FREE), replace=False)]
    for _ in range(iters):
        allc = np.concatenate([fixed, cent])
        lab = ((x[:, None, :] - allc[None, :, :]) ** 2).sum(-1).argmin(1)
        for k in range(len(FREE)):
            m = lab == len(fixed) + k
            if m.any():
                cent[k] = x[m].mean(0)
    return cent


def build(samples, iters=25, seed=1):
    """The battle palette: the fixed entries, and the rest from the sample
    colours (N x 3), darkest first."""
    cent = _kmeans(samples, iters, seed)
    pal = [None] * 16
    for i, c in FIXED.items():
        pal[i] = to_levels(c)
    order = np.argsort((cent / WEIGHT) @ np.array([0.3, 0.59, 0.11]))
    for slot, k in zip(FREE, order):
        c = to_levels(cent[k] / WEIGHT)
        step = 0
        while c in pal:          # two clusters rounded to one colour
            step += 1
            c = to_levels((cent[k] / WEIGHT) + (17 * step, -17 * step if step % 2 else 17 * step, 0))
            c = tuple(min(255, max(0, v)) for v in c)
        pal[slot] = c
    return pal


class Mapper:
    def __init__(self, pal, spread=34.0):
        self.pal = np.array(pal, np.float32)
        self.pw = self.pal * WEIGHT
        self.spread = spread

    def nearest(self, rgb):
        """rgb: (..., 3) float -> palette index array."""
        flat = rgb.reshape(-1, 3) * WEIGHT
        out = np.empty(len(flat), np.uint8)
        for s in range(0, len(flat), 65536):
            d = ((flat[s:s + 65536, None, :] - self.pw[None]) ** 2).sum(-1)
            out[s:s + 65536] = d.argmin(1)
        return out.reshape(rgb.shape[:-1])

    def dither(self, rgb, x0=0, y0=0):
        """Ordered dither of an (h, w, 3) image whose top left sits at (x0, y0)."""
        h, w = rgb.shape[:2]
        ys = (np.arange(h) + y0) & 3
        xs = (np.arange(w) + x0) & 3
        t = BAYER4[ys][:, xs][..., None] * self.spread
        return self.nearest(np.clip(rgb.astype(np.float32) + t, 0, 255))


def build_picture(samples, iters=20, seed=2):
    """A picture's palette: the battle palette's fixed entries, so text colours
    mean the same everywhere, and the rest from the picture."""
    cent = _kmeans(samples, iters, seed)
    pal = [None] * 16
    for i, c in FIXED.items():
        pal[i] = to_levels(c)
    for slot, c in zip(FREE, cent / WEIGHT):
        c = to_levels(c)
        # a colour taken already: a step brighter, or darker once at white
        step = 17
        while c in pal:
            n = tuple(min(255, max(0, v + step)) for v in c)
            if n == c:
                step = -17
                continue
            c = n
        pal[slot] = c
    return pal


def diffuse(rgb, pal):
    """Floyd-Steinberg error diffusion onto pal; returns indices."""
    h, w = rgb.shape[:2]
    p = np.array(pal, np.float32)
    pw = p * WEIGHT
    img = rgb.astype(np.float32).copy()
    out = np.zeros((h, w), np.uint8)
    for y in range(h):
        row = img[y]
        for x in range(w):
            c = np.clip(row[x], 0, 255)
            k = int((((c * WEIGHT) - pw) ** 2).sum(1).argmin())
            out[y, x] = k
            e = c - p[k]
            if x + 1 < w:
                row[x + 1] += e * 7 / 16
            if y + 1 < h:
                if x > 0:
                    img[y + 1, x - 1] += e * 3 / 16
                img[y + 1, x] += e * 5 / 16
                if x + 1 < w:
                    img[y + 1, x + 1] += e * 1 / 16
    return out
`,o=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Writes every SHOT*.RAW the program dumped (a 32-byte palette, 0x0RGB, then
a 4-plane screen: 640x480 from the TT's, 320x200 from the ST's) in a folder
as PNG files in another."""
import glob, os, sys
import numpy as np
from PIL import Image

src, dst = sys.argv[1], sys.argv[2]
for f in sorted(glob.glob(os.path.join(src, '*.RAW'))):
    d = open(f, 'rb').read()
    w, h = (640, 480) if len(d) >= 32 + 153600 else (320, 200)
    pal = np.frombuffer(d[:32], '>u2')
    rgb = np.stack([((pal >> 8) & 15) * 17, ((pal >> 4) & 15) * 17, (pal & 15) * 17], -1).astype(np.uint8)
    words = np.frombuffer(d[32:32 + w * h // 2], '>u2').reshape(h, w // 16, 4)
    bits = (words[..., None] >> (15 - np.arange(16))) & 1          # h, groups, 4, 16
    idx = (bits * (1 << np.arange(4))[None, None, :, None]).sum(2).reshape(h, w)
    Image.fromarray(rgb[idx]).save(os.path.join(dst, os.path.basename(f)[:-4] + '.png'))
    print('wrote', os.path.basename(f)[:-4] + '.png')
`,s=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Renders a 3DO model as the battlefield shows it, to an RGBA image.

The projection is the game's: screen x = x, screen y = -z - y/2, and what
is nearer the viewer along (0, 2, -1) hides what is behind. Faces are lit
from the game's light direction (-0.8, 1, 0.25). Rendering is done at
SS times the size and averaged down, so the edges stay smooth.
"""
import math
import numpy as np
import ta

SS = 3
LIGHT = np.array([-0.8, 1.0, 0.25]); LIGHT /= np.linalg.norm(LIGHT)
VIEW = np.array([0.0, 2.0, -1.0]); VIEW /= np.linalg.norm(VIEW)

_textures = None


def textures():
    """Every texture of textures/*.gaf: name -> list of frames as RGB arrays."""
    global _textures
    if _textures is None:
        pal = np.array(ta.palette(), dtype=np.float32)
        _textures = {}
        for f in ta.listdir('textures'):
            if f.lower().endswith('.gaf'):
                for name, frames in ta.read_gaf(ta.path('textures', f)).items():
                    _textures[name] = [pal[np.array(fr[4], dtype=np.int32).reshape(fr[1], fr[0])] for fr in frames]
    return _textures


HIDDEN = ('fire', 'flare', 'flash', 'muzzle', 'emit', 'beam', 'sfx', 'smoke', 'exhaust', 'wake', 'dust')


def model(name):
    """A unit's or feature's polygons from objects3d/<name>.3do (collect()),
    or None when there is no such object."""
    p = ta.path('objects3d/%s.3do' % name)
    return collect(ta.read_3do(p)) if p else None


def collect(ob, origin=(0, 0, 0), out=None):
    """Flattens the piece tree into world-space polygons, leaving out pieces
    whose names say they are effects (HIDDEN)."""
    if out is None:
        out = []
    o = (origin[0] + ob.off[0], origin[1] + ob.off[1], origin[2] + ob.off[2])
    if not any(h in ob.name for h in HIDDEN):
        for col, idx, tex, sel in ob.prims:
            if sel or len(idx) < 3:
                continue
            pts = [(ob.verts[i][0] + o[0], ob.verts[i][1] + o[1], ob.verts[i][2] + o[2]) for i in idx]
            # the ground plate: some models (armham_dead, corak_dead,
            # corthud_dead) don't mark it as the selection shape, and it
            # would draw as a square, black or coloured (the Swatter's,
            # The Core Contingency's Pyro wreck)
            if not tex and all(abs(p[1]) < 0.01 for p in pts):
                continue
            out.append((pts, col, tex))
    for c in ob.children:
        collect(c, o, out)
    return out


def render(polys, heading, team=0, pad=2, scale=1.0):
    """Draws polygons turned by heading (radians, 0 = facing down-screen).

    Returns (rgba uint8 array, ox, oy): the image and where the model's
    origin falls in it.
    """
    pal = ta.palette()
    tex = textures()
    c, s = math.cos(heading), math.sin(heading)
    tris = []
    for pts, col, tname in polys:
        P = np.array([(p[0] * c + p[2] * s, p[1], -p[0] * s + p[2] * c) for p in pts]) * scale
        n = np.cross(P[1] - P[0], P[2] - P[0])
        ln = np.linalg.norm(n)
        if ln < 1e-9:
            continue
        n /= ln
        if np.dot(n, VIEW) < 0:
            n = -n
        shade = 0.45 + 0.75 * max(0.0, float(np.dot(n, LIGHT)))
        t = tex.get(tname)
        if t:
            img = t[min(team, len(t) - 1)]
        else:
            img = None
            flat = np.array(pal[col & 255], dtype=np.float32)
        uv = [(0, 0), (1, 0), (1, 1), (0, 1)]
        for k in range(1, len(P) - 1):
            a, b, d = 0, k, k + 1
            tris.append((P[[a, b, d]], [uv[min(a, 3)], uv[min(b, 3)], uv[min(d, 3)]], img,
                         None if img is not None else flat, shade))
    if not tris:
        return np.zeros((1, 1, 4), np.uint8), 0, 0
    allp = np.concatenate([t[0] for t in tris])
    sx = allp[:, 0]
    sy = -allp[:, 2] - allp[:, 1] / 2
    x0 = math.floor(sx.min()) - pad; x1 = math.ceil(sx.max()) + pad
    y0 = math.floor(sy.min()) - pad; y1 = math.ceil(sy.max()) + pad
    W, H = (x1 - x0) * SS, (y1 - y0) * SS
    rgb = np.zeros((H, W, 3), np.float32)
    zb = np.full((H, W), -1e9, np.float32)
    cov = np.zeros((H, W), bool)
    for P, uv, img, flat, shade in tris:
        X = (P[:, 0] - x0) * SS
        Y = (-P[:, 2] - P[:, 1] / 2 - y0) * SS
        Z = P[:, 1] * 2 - P[:, 2]
        bx0 = max(int(math.floor(X.min())), 0); bx1 = min(int(math.ceil(X.max())), W - 1)
        by0 = max(int(math.floor(Y.min())), 0); by1 = min(int(math.ceil(Y.max())), H - 1)
        if bx1 < bx0 or by1 < by0:
            continue
        gx, gy = np.meshgrid(np.arange(bx0, bx1 + 1) + 0.5, np.arange(by0, by1 + 1) + 0.5)
        den = (Y[1] - Y[2]) * (X[0] - X[2]) + (X[2] - X[1]) * (Y[0] - Y[2])
        if abs(den) < 1e-9:
            continue
        l0 = ((Y[1] - Y[2]) * (gx - X[2]) + (X[2] - X[1]) * (gy - Y[2])) / den
        l1 = ((Y[2] - Y[0]) * (gx - X[2]) + (X[0] - X[2]) * (gy - Y[2])) / den
        l2 = 1 - l0 - l1
        e = -1e-4
        inside = (l0 >= e) & (l1 >= e) & (l2 >= e)
        if not inside.any():
            continue
        z = l0 * Z[0] + l1 * Z[1] + l2 * Z[2]
        sub_z = zb[by0:by1 + 1, bx0:bx1 + 1]
        win = inside & (z > sub_z)
        if not win.any():
            continue
        if img is not None:
            u = l0 * uv[0][0] + l1 * uv[1][0] + l2 * uv[2][0]
            v = l0 * uv[0][1] + l1 * uv[1][1] + l2 * uv[2][1]
            th, tw = img.shape[:2]
            tx = np.clip((u * tw).astype(int), 0, tw - 1)
            ty = np.clip((v * th).astype(int), 0, th - 1)
            col = img[ty, tx]
        else:
            col = np.broadcast_to(flat, win.shape + (3,))
        col = np.clip(col * shade, 0, 255)
        sub_rgb = rgb[by0:by1 + 1, bx0:bx1 + 1]
        sub_rgb[win] = col[win]
        sub_z[win] = z[win]
        cov[by0:by1 + 1, bx0:bx1 + 1] |= win
    # average SS x SS blocks
    h, w = H // SS, W // SS
    c4 = cov.reshape(h, SS, w, SS).astype(np.float32)
    a = c4.mean(axis=(1, 3))
    rs = (rgb * cov[..., None]).reshape(h, SS, w, SS, 3).sum(axis=(1, 3))
    cnt = c4.sum(axis=(1, 3))[..., None]
    out = np.zeros((h, w, 4), np.uint8)
    out[..., :3] = np.where(cnt > 0, rs / np.maximum(cnt, 1), 0).astype(np.uint8)
    out[..., 3] = (a * 255).astype(np.uint8)
    return out, -x0, -y0
`,c=`# Copyright (C) 2026 Neil Rackett
# SPDX-License-Identifier: GPL-3.0-or-later

"""Readers for Total Annihilation's file formats, for the converter.

Each reader returns plain Python values: TDF sections as nested dicts with
lower-case keys, GAF frames as (width, height, x, y, pixels) with palette
indices, 3DO objects as trees of vertices and primitives.
"""
import functools, os, re, struct

ROOT = None  # folder the game's archives were unpacked into
OVER = []    # folders unpacked over it, as the expansions' are: the last one wins


def _roots():
    """The folders to look in, as they lie: ROOT, then each of OVER over it."""
    return [ROOT] + OVER


@functools.lru_cache(maxsize=None)
def _names(folder):
    """A folder's names, by their lower case."""
    return {n.lower(): n for n in os.listdir(folder)}


def _find(root, parts):
    p = root
    for part in parts:
        name = _names(p).get(part.lower()) if os.path.isdir(p) else None
        if name is None:
            return None
        p = os.path.join(p, name)
    return p


def path(*parts):
    """Finds a file under ROOT, or a folder over it, whatever the case of its
    name; the last of OVER that has it wins."""
    parts = '/'.join(parts).split('/')
    for r in reversed(_roots()):
        p = _find(r, parts)
        if p:
            return p
    return None


def lowest(*parts):
    """The first folder, ROOT or else the first of OVER, that has a file:
    where it came from, before anything over it replaced it."""
    parts = '/'.join(parts).split('/')
    for r in _roots():
        if _find(r, parts):
            return r
    return None


def _merged(folder):
    """{lower-case name: full path} in folder, every root's, the winner's
    where two have the same name."""
    parts = folder.split('/')
    out = {}
    for r in _roots():
        p = _find(r, parts)
        if p and os.path.isdir(p):
            out.update((low, os.path.join(p, n)) for low, n in _names(p).items())
    return out


def listdir(folder):
    """The names in folder in every root, sorted."""
    return sorted(os.path.basename(p) for p in _merged(folder).values())


def walk(folder):
    """Every file under folder in every root: [full path], each folder's files
    before its folders', all in name order, as os.walk with sorted lists."""
    entries = sorted(_merged(folder).values(), key=os.path.basename)
    return ([p for p in entries if not os.path.isdir(p)] +
            [f for p in entries if os.path.isdir(p) for f in walk(folder + '/' + os.path.basename(p))])


# ---------------------------------------------------------------- TDF text

def parse_tdf(text):
    """Parses TDF/FBI/OTA/GUI text into nested dicts; keys are lower case.

    Repeated section names at one level become numbered with '#n'.
    """
    text = re.sub(r'//[^\\n]*', '', text)
    text = re.sub(r'/\\*.*?\\*/', '', text, flags=re.S)
    root = {}
    stack = [root]
    pending = None
    i = 0
    toks = re.finditer(r'\\[([^\\]]*)\\]|\\{|\\}|([^;{}\\[\\]=]+)=([^;]*);', text)
    for m in toks:
        s = m.group(0)
        if m.group(1) is not None:
            pending = m.group(1).strip().lower()
        elif s == '{':
            d = {}
            name = pending or ''
            key = name
            n = 1
            while key in stack[-1]:
                n += 1
                key = '%s#%d' % (name, n)
            stack[-1][key] = d
            stack.append(d)
            pending = None
        elif s == '}':
            if len(stack) > 1:
                stack.pop()
        else:
            stack[-1][m.group(2).strip().lower()] = m.group(3).strip()
    return root


def read_tdf(p):
    with open(p, 'rb') as f:
        return parse_tdf(f.read().decode('latin-1'))


def number(v, default=0.0):
    """A number as TA's files write it, forgivingly."""
    try:
        return float(v)
    except ValueError:
        # a number followed by something else, such as 3.6. (a full game's typo)
        m = re.match(r'\\s*-?(\\d+\\.?\\d*|\\.\\d+)', str(v))
        return float(m.group(0)) if m else default


def num(d, key, default=0.0):
    return number(d.get(key, default), default)


# ---------------------------------------------------------------- palette

@functools.lru_cache(maxsize=None)
def palette():
    """The game's 256 colours as (r, g, b); read once."""
    raw = open(path('palettes/palette.pal'), 'rb').read()
    return [(raw[i * 4], raw[i * 4 + 1], raw[i * 4 + 2]) for i in range(256)]


# ---------------------------------------------------------------- GAF

def _gaf_frame(d, p):
    w, h, x, y, trans, comp, sub, _, ptr, _ = struct.unpack_from('<HHhhBBHIII', d, p)
    if sub:
        # layered frame: composite the layers onto the first one's grid
        layers = [_gaf_frame(d, struct.unpack_from('<I', d, ptr + 4 * i)[0]) for i in range(sub)]
        pix = [trans] * (w * h)
        for lw, lh, lx, ly, lp, lt in layers:
            ox, oy = x - lx, y - ly
            for r in range(lh):
                for c in range(lw):
                    v = lp[r * lw + c]
                    if v != lt:
                        tx, ty = c + ox, r + oy
                        if 0 <= tx < w and 0 <= ty < h:
                            pix[ty * w + tx] = v
        return w, h, x, y, pix, trans
    if not comp:
        return w, h, x, y, list(d[ptr:ptr + w * h]), trans
    pix = []
    q = ptr
    for r in range(h):
        n = struct.unpack_from('<H', d, q)[0]
        q += 2
        row = []
        end = q + n
        while q < end and len(row) < w:
            m = d[q]; q += 1
            if m & 1:
                row += [trans] * (m >> 1)
            elif m & 2:
                row += [d[q]] * ((m >> 2) + 1); q += 1
            else:
                k = (m >> 2) + 1
                row += list(d[q:q + k]); q += k
        q = end
        row = (row + [trans] * w)[:w]
        pix += row
    return w, h, x, y, pix, trans


def read_gaf(p):
    """Returns {entry name lower: [frames]}; a frame is (w, h, x, y, pixels, transparent)."""
    d = open(p, 'rb').read()
    ver, n, _ = struct.unpack_from('<III', d, 0)
    out = {}
    for i in range(n):
        e = struct.unpack_from('<I', d, 12 + 4 * i)[0]
        nf, _, _ = struct.unpack_from('<HHI', d, e)
        name = d[e + 8:e + 40].split(b'\\0')[0].decode('latin-1').lower()
        frames = []
        for f in range(nf):
            fp = struct.unpack_from('<I', d, e + 40 + 8 * f)[0]
            frames.append(_gaf_frame(d, fp))
        out[name] = frames
    return out


# ---------------------------------------------------------------- 3DO

class Obj3do:
    pass


def read_3do(p):
    d = open(p, 'rb').read()

    def obj(o):
        (sig, nv, np_, sel, x, y, z, noff, _, voff, poff, sib, child) = struct.unpack_from('<13i', d, o)
        ob = Obj3do()
        ob.name = d[noff:d.index(b'\\0', noff)].decode('latin-1').lower()
        ob.off = (x / 65536.0, y / 65536.0, z / 65536.0)
        ob.verts = [tuple(v / 65536.0 for v in struct.unpack_from('<3i', d, voff + 12 * i)) for i in range(nv)]
        ob.prims = []
        for i in range(np_):
            col, nidx, _, ioff, toff, _, _, _ = struct.unpack_from('<8i', d, poff + 32 * i)
            idx = list(struct.unpack_from('<%dh' % nidx, d, ioff)) if nidx else []
            tex = d[toff:d.index(b'\\0', toff)].decode('latin-1').lower() if toff else ''
            ob.prims.append((col, idx, tex, i == sel))
        ob.children = []
        c = child
        while c:
            ch = obj(c)
            ob.children.append(ch)
            c = 0
        if child:
            # siblings hang off each child
            cur = ob.children[0]
            s = struct.unpack_from('<13i', d, child)[11]
            while s:
                nx = obj(s)
                ob.children.append(nx)
                s = struct.unpack_from('<13i', d, s)[11]
        return ob
    return obj(0)


# ---------------------------------------------------------------- TNT

class Tnt:
    pass


def tnt_size(p):
    """A TNT map's width and height in 16-pixel cells, from its header alone."""
    with open(p, 'rb') as f:
        return struct.unpack_from('<2I', f.read(12), 4)


def read_tnt(p):
    d = open(p, 'rb').read()
    h = struct.unpack_from('<16I', d, 0)
    t = Tnt()
    t.w, t.h = h[1], h[2]          # in 16-pixel cells
    tw, th = t.w // 2, t.h // 2
    t.tilemap = list(struct.unpack_from('<%dH' % (tw * th), d, h[3]))
    attr = d[h[4]:h[4] + 4 * t.w * t.h]
    t.height = [attr[i * 4] for i in range(t.w * t.h)]
    t.feature = [struct.unpack_from('<H', attr, i * 4 + 1)[0] for i in range(t.w * t.h)]
    t.ntiles = h[6]
    t.tiles = [d[h[5] + 1024 * i:h[5] + 1024 * (i + 1)] for i in range(t.ntiles)]
    t.features = [d[h[8] + i * 132 + 4:h[8] + i * 132 + 132].split(b'\\0')[0].decode('latin-1')
                  for i in range(h[7])]
    t.sealevel = h[9]
    mm = h[10]
    mw, mh = struct.unpack_from('<II', d, mm)
    t.minimap = (mw, mh, d[mm + 8:mm + 8 + mw * mh])
    return t
`;const l={tt:{id:`tt`,name:`AnnihilaTTion`,machine:`TT`,machines:`the Atari TT`,program:`ANNIHILA.TOS`,folder:`ANNIHILA`,favicon:`favicon.svg`,site:`https://neilrackett.com/atarist/ataritt-annihilattion`,args:[],takes:`a few minutes`},st:{id:`st`,name:`Total NihiliST`,machine:`ST`,machines:`the Atari ST, STE and Mega STE`,program:`NIHILIST.TOS`,folder:`NIHILIST`,favicon:`favicon-st.svg`,site:`https://neilrackett.com/atarist/atarist-nihilist`,args:[`--st`],takes:`a minute or two`}},u=`https://cdn.jsdelivr.net/pyodide/v314.0.7/full/`,d=[`pe_resource.py`,`hpi_extract.py`,`convert.py`,`ta.py`,`quant.py`,`render3do.py`];async function f(e,t,n,r,i,a=l.tt){let o=e.FS;o.mkdirTree(`/tools`);for(let e of d)o.writeFile(`/tools/${e}`,t[e]);o.mkdirTree(`/work`),o.writeFile(`/work/installer.exe`,n),e.setStdout({batched:i}),e.setStderr({batched:i});let s=(t,...n)=>{e.globals.set(`argv`,e.toPy([`/tools/${t}`,...n])),e.runPython(`import runpy, sys
sys.argv = list(argv)
runpy.run_path(sys.argv[0], run_name='__main__')`)};return r(`unpacking`),s(`pe_resource.py`,`/work/installer.exe`,`ADD`,`130`,`1033`,`/work/TADemo.hpi`),o.unlink(`/work/installer.exe`),s(`hpi_extract.py`,`/work/TADemo.hpi`,`/work/data`),o.unlink(`/work/TADemo.hpi`),r(`converting`),s(`convert.py`,...a.args,`/work/data`,`/work/out`,`/work/previews`),o.readdir(`/work/out`).filter(e=>e!==`.`&&e!==`..`).sort().map(e=>({name:e,bytes:o.readFile(`/work/out/${e}`)}))}const p=Object.fromEntries(Object.entries(/* @__PURE__ */ Object.assign({"../../tools/cd_extract.py":e,"../../tools/convert.py":t,"../../tools/hpi_extract.py":n,"../../tools/pe_resource.py":r,"../../tools/profsum.py":i,"../../tools/quant.py":a,"../../tools/raw2png.py":o,"../../tools/render3do.py":s,"../../tools/ta.py":c})).map(([e,t])=>[e.slice(e.lastIndexOf(`/`)+1),t])),m=(e,t=[])=>self.postMessage(e,t);self.onmessage=async e=>{try{for(let e of d)if(!(e in p))throw Error(`${e} is missing from this page`);m({type:`stage`,stage:`loading`});let{loadPyodide:t}=await import(
/* @vite-ignore */
`${u}pyodide.mjs`),n=await t({indexURL:u});await n.loadPackage([`numpy`,`pillow`],{messageCallback:()=>{}});let r=await f(n,p,new Uint8Array(e.data.installer),e=>m({type:`stage`,stage:e}),e=>m({type:`log`,line:e}),l[e.data.target]);m({type:`done`,files:r},r.map(e=>e.bytes.buffer))}catch(e){m({type:`error`,message:e.message})}};