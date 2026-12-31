from __future__ import annotations

import ctypes
import hashlib
import os
import struct
import tempfile
import unittest
from pathlib import Path

import test_coop_overlay as tov
import test_coop_overlay_hud as toh
from coop_native_support import native_test
from coop_page_support import LuaRuntime, PageEnv
from coop_session_support import Image
from test_coop_input_service import fresh_test_dll

u8, u16, u32, u64, f32 = ctypes.c_uint8, ctypes.c_uint16, ctypes.c_uint32, ctypes.c_uint64, ctypes.c_float
P, VP = ctypes.POINTER, ctypes.c_void_p
TEX2PACK = os.environ.get('ILC_TEX2PACK')

OK, NO_FILE, READ_FAILED, TOO_LARGE, BAD_HEADER, BAD_LEVELS, BAD_SIZES, BAD_RLE, BAD_DIGEST = range(9)
NO_MEMORY, NOT_LOADED, NOT_PARTYTOP, BAD_PICTURE, BAD_TABLE, BAD_PIXELS, NO_TEXTURE, UNCONFIRMED = range(9, 17)
SET_NONE, SET_VANILLA, SET_IMPROVED = 0, 1, 2
OURS, VANILLA, IMPROVED = 0, 1, 2
QM_SPRITE = 5
UI_ATLASES = 0x209AC30
LEVELS = (64, 32, 22, 18)

SIG = {
    'ILCT_IcHeader': ([ctypes.c_char_p, u32, P(u32), P(u16), P(u32)], u32),
    'ILCT_IcDecode': ([ctypes.c_char_p, u32, VP, u32, VP], u32),
    'ILCT_IcLayout': ([P(u16), u32, P(u32), P(u32), P(u16)], u32),
    'ILCT_IcDownsample': ([VP, u32, VP, u32], None),
    'ILCT_IcReadVanilla': ([u64, VP, P(u32)], u32),
    'ILCT_IcPublish': ([u32, P(u16), u32, u32], u32),
    'ILCT_IcCellUv': ([u32, u32, f32, P(f32)], u32),
    'ILCT_IcConfigure': ([u32], None),
    'ILCT_IcDefaultChoice': ([], u32),
    'ILCT_IcAttach': ([ctypes.c_wchar_p, u64], None),
    'ILCT_IcStep': ([u64], None),
    'ILCT_IcActive': ([], u32),
    'ILCT_IcChoice': ([], u32),
    'ILCT_IcReset': ([], None),
    'ILCT_IcTextureFailed': ([u32], None),
    'ILCT_IcLastRefusal': ([u32], u32),
    'ILCT_IcSetInfo': ([u32, P(u32), P(u32), P(u32), P(u32), VP, P(VP)], u32),
    'ILCT_HsIcons': ([u32, u32], None),
}


def declare(d):
    for name, (args, res) in SIG.items():
        fn = getattr(d, name)
        fn.argtypes, fn.restype = args, res
    return d


# ---- ILSI v1 writer (the spec's layout, independent of the module) -----------------------------------------------------
def rle(data: bytes) -> bytes:
    out, i, n = bytearray(), 0, len(data)
    while i < n:
        if data[i] == 0:
            j = i
            while j < n and data[j] == 0 and j - i < 255:
                j += 1
            out += bytes((0, j - i))
            i = j
        else:
            out.append(data[i])
            i += 1
    return bytes(out)


def level_pixels(px, ink=lambda i: True):
    rows = bytearray(4 * px * 8 * px * 4)
    pitch = 8 * px * 4
    for i in range(32):
        if not ink(i):
            continue
        x0, y0 = (i % 8) * px, (i // 8) * px
        for y in range(px):
            o = (y0 + y) * pitch + x0 * 4
            rows[o:o + px * 4] = bytes((i * 7 % 256 or 1, 255 - i, 3 * i, 255)) * px
    return bytes(rows)


def ilsi(levels=(16, 8), ink=lambda i: True, version=1, count=32, cols=8, rows=4, raw=None, tamper=None):
    raw = raw if raw is not None else b''.join(level_pixels(px, ink) for px in levels)
    packed = rle(raw)
    head = struct.pack('<4sHHHHH', b'ILSI', version, count, len(levels), cols, rows)
    head += b''.join(struct.pack('<H', px) for px in levels)
    head += struct.pack('<II', len(raw), len(packed)) + hashlib.sha256(raw).digest()
    data = bytearray(head + packed)
    if tamper:
        tamper(data, len(head))
    return bytes(data), raw


# ---- a synthetic partytop_4_c page ---------------------------------------------------------------------------------------
def tim2_picture(clut_type=0x83, img_type=5, w=1024, h=512, alpha=0x80, frame_w=52, bad_frame=None):
    frame_off, clutgrp_off = 0x24, 0x20
    ud = bytearray(0x24 + 32 * 8)
    ud[0:4] = b'eXt\0'
    struct.pack_into('<HH', ud, 0x10, frame_off, clutgrp_off)
    struct.pack_into('<5H', ud, 0x14, 4, 4, 4, 4, 0)          # pages 0..3 -> entry 4; A[4] = frame 0
    ud[clutgrp_off:clutgrp_off + 2] = bytes((0, 1))
    pixels = bytearray(w * h)
    for k in range(32):
        u, v = (k % 8) * 64, (k // 8) * 64
        fw, fh = (6, 6) if k == 29 else (frame_w, 64)
        pal = 0x00 if k % 2 == 0 else 0x11
        if bad_frame == k:
            u = w - 10
        struct.pack_into('<HHI', ud, frame_off + 8 * k, u, v, fw | fh << 12 | pal << 24)
        for y in range(min(fh, h - v)):
            for x in range(min(fw, w - u)):
                pixels[(v + y) * w + u + x] = (k % 200) + 1
    cluts = bytearray(3 * 1024)
    for e in range(256):
        struct.pack_into('4B', cluts, e * 4, e, 255 - e, 7, alpha)                 # CLUT 0
        struct.pack_into('4B', cluts, 2048 + e * 4, 10 + e % 50, 20, 30, 0x40)     # CLUT 2
    hdr_size = 0x30 + len(ud)
    head = struct.pack('<IIIHHBBBBHH', hdr_size + len(pixels) + len(cluts), len(cluts), len(pixels), hdr_size, 768, 0,
                       1, clut_type, img_type, w, h)
    head += bytes(0x30 - len(head))
    return bytes(head) + bytes(ud) + bytes(pixels) + bytes(cluts)


def place_page(img: Image, picture: bytes, name=b'partytop_4_c\0', table_ok=True):
    table = img.alloc(0x400)
    entry = img.alloc(0x40)
    pic = img.alloc(len(picture), page=True)
    img.put(pic, picture)
    img.put(entry, name)
    img.p64(entry + 0x20, pic)
    img.p64(table + 0x360, entry)
    img.put_global(UI_ATLASES, struct.pack('<Q', table if table_ok else 0))
    return pic


def expected_cell(k, linear=True):
    cell = bytearray(64 * 64 * 4)
    if k == 29:
        fw, fh = 6, 6
    else:
        fw, fh = 52, 64
    ox, oy = (64 - fw) // 2, (64 - fh) // 2
    idx = (k % 200) + 1
    if k % 2 == 0:
        r, g, b, a = idx, 255 - idx, 7, 0x80
    else:
        r, g, b, a = 10 + idx % 50, 20, 30, 0x40
    a2 = min(255, a * 2)
    px = bytes(((r * a2 + 127) // 255, (g * a2 + 127) // 255, (b * a2 + 127) // 255, a2))
    for y in range(fh):
        o = ((oy + y) * 64 + ox) * 4
        cell[o:o + fw * 4] = px * fw
    return bytes(cell)


@native_test
class IlsiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = declare(fresh_test_dll())

    def header(self, data):
        levels, raw = u32(), u32()
        px = (u16 * 8)()
        r = self.d.ILCT_IcHeader(data, len(data), ctypes.byref(levels), px, ctypes.byref(raw))
        return r, levels.value, list(px[:levels.value]), raw.value

    def decode(self, data, cap=None):
        r, _, _, size = self.header(data)
        buf = ctypes.create_string_buffer(max(cap if cap is not None else size, 1))
        dig = ctypes.create_string_buffer(32)
        return self.d.ILCT_IcDecode(data, len(data), buf, len(buf), dig), buf.raw[:size], dig.raw

    def test_a_good_file_decodes_to_its_digest(self):
        data, raw = ilsi(levels=LEVELS)
        self.assertEqual(self.header(data), (OK, 4, list(LEVELS), len(raw)))
        r, got, dig = self.decode(data)
        self.assertEqual((r, got == raw, dig), (OK, True, hashlib.sha256(raw).digest()))

    def test_every_refusal(self):
        good, raw = ilsi()
        hl = 14 + 2 * 2 + 8 + 32
        cases = {
            'magic': (ilsi(tamper=lambda d, h: d.__setitem__(0, ord('X')))[0], BAD_HEADER),
            'version': (ilsi(version=2)[0], BAD_HEADER),
            'count': (ilsi(count=31)[0], BAD_HEADER),
            'cols': (ilsi(cols=4)[0], BAD_HEADER),
            'rows': (ilsi(rows=8)[0], BAD_HEADER),
            'levels 0': (struct.pack('<4sHHHHH', b'ILSI', 1, 32, 0, 8, 4) + bytes(40), BAD_HEADER),
            'levels 9': (struct.pack('<4sHHHHH', b'ILSI', 1, 32, 9, 8, 4) + bytes(80), BAD_HEADER),
            'level too big': (ilsi(levels=(72, 8), raw=bytes(10))[0], BAD_LEVELS),
            'level too small': (ilsi(levels=(16, 4), raw=bytes(10))[0], BAD_LEVELS),
            'not decreasing': (ilsi(levels=(8, 16), raw=bytes(10))[0], BAD_LEVELS),
            'raw size': (ilsi(raw=raw[:-4])[0], BAD_SIZES),
            'trailing byte': (good + b'\x01', BAD_SIZES),
            'cut short': (good[:-1], BAD_SIZES),
            'header only': (good[:hl - 1], BAD_SIZES),
        }
        for name, (data, want) in cases.items():
            with self.subTest(name):
                self.assertEqual(self.header(data)[0], want)
                self.assertEqual(self.decode(data, cap=len(raw))[0], want)

    def test_the_rle_and_the_digest_are_checked(self):
        _, raw = ilsi()
        hl = 14 + 2 * 2 + 8 + 32

        def rebuild(packed, digest=None):
            head = struct.pack('<4sHHHHH', b'ILSI', 1, 32, 2, 8, 4) + struct.pack('<HH', 16, 8)
            head += struct.pack('<II', len(raw), len(packed)) + (digest or hashlib.sha256(raw).digest())
            return head + packed

        packed = rle(raw)
        self.assertEqual(self.decode(rebuild(packed))[0], OK)
        zero_run = packed.index(b'\x00')
        broken = bytearray(packed)
        broken[zero_run + 1] = 0
        self.assertEqual(self.decode(rebuild(bytes(broken)))[0], BAD_RLE, 'a run of 0')
        self.assertEqual(self.decode(rebuild(packed + b'\x05'))[0], BAD_RLE, 'more bytes than raw_size')
        self.assertEqual(self.decode(rebuild(packed[:-1] if packed[-2] != 0 else packed[:-2]))[0], BAD_RLE,
                         'fewer bytes than raw_size')
        self.assertEqual(self.decode(rebuild(packed + b'\x00'))[0], BAD_RLE, 'a run without its length')
        self.assertEqual(self.decode(rebuild(packed, digest=bytes(32)))[0], BAD_DIGEST)
        self.assertEqual(hl, 58)

    def test_the_layout_and_the_cell_for_a_box(self):
        px = (u16 * 4)(*LEVELS)
        w, h, y = u32(), u32(), (u16 * 8)()
        self.assertEqual(self.d.ILCT_IcLayout(px, 4, ctypes.byref(w), ctypes.byref(h), y), 1)
        self.assertEqual((w.value, h.value, list(y[:4])), (528, 576, [0, 264, 400, 496]),
                         'cells of px + 2 (a 1-pixel gutter), every level under the one before')
        self.assertEqual(self.d.ILCT_IcLayout((u16 * 1)(65), 1, ctypes.byref(w), ctypes.byref(h), y), 0)
        self.assertEqual(self.d.ILCT_IcPublish(SET_VANILLA, px, 4, 0xFFFFFFFF & ~(1 << 29)), 1)
        uv = (f32 * 4)()

        def level_of(box):
            self.assertEqual(self.d.ILCT_IcCellUv(SET_VANILLA, 0, box, uv), 1)
            return round((uv[2] - uv[0]) * 528)

        self.assertEqual([level_of(b) for b in (18, 22, 25, 33, 64, 90, 10)], [18, 22, 32, 64, 64, 64, 18],
                         'the smallest level that covers the box, else the largest')
        self.assertEqual(self.d.ILCT_IcCellUv(SET_VANILLA, 9, 22.0, uv), 1)
        self.assertAlmostEqual(uv[0] * 528, 1 * 24 + 1, places=3, msg='cell 9: column 1 of the 22 level, past its gutter')
        self.assertAlmostEqual(uv[1] * 576, 400 + 1 * 24 + 1, places=3)
        self.assertEqual(self.d.ILCT_IcCellUv(SET_VANILLA, 29, 22.0, uv), 0, 'no art: the token draws it')
        self.assertEqual(self.d.ILCT_IcCellUv(SET_VANILLA, 32, 22.0, uv), 0)

    def test_the_resample_keeps_a_flat_cell_flat_and_averages_by_area(self):
        src = bytes((200, 100, 50, 255)) * (64 * 64)
        for dp in (32, 22, 18):
            dst = ctypes.create_string_buffer(dp * dp * 4)
            self.d.ILCT_IcDownsample(src, 64, dst, dp)
            self.assertEqual(set(struct.iter_unpack('4B', dst.raw)), {(200, 100, 50, 255)}, dp)
        half = bytes((255, 255, 255, 255)) * (64 * 32) + bytes(64 * 32 * 4)   # top half white, bottom transparent
        dst = ctypes.create_string_buffer(22 * 22 * 4)
        self.d.ILCT_IcDownsample(half, 64, dst, 22)
        total = sum(dst.raw[3::4])
        self.assertAlmostEqual(total / (22 * 22 * 255), 0.5, delta=0.01, msg='alpha is conserved by area')


@native_test
class VanillaReadTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = declare(fresh_test_dll())

    def setUp(self):
        self.img = Image()

    def tearDown(self):
        self.img.close()

    def read(self):
        cells = ctypes.create_string_buffer(32 * 64 * 64 * 4)
        have = u32()
        r = self.d.ILCT_IcReadVanilla(self.img.base, cells, ctypes.byref(have))
        return r, cells.raw, have.value

    def test_the_page_decodes_into_centred_premultiplied_cells(self):
        place_page(self.img, tim2_picture())
        r, cells, have = self.read()
        self.assertEqual((r, have), (OK, 0xFFFFFFFF & ~(1 << 29)), 'every cell but the 6 x 6 one (HP Critical)')
        for k in (0, 1, 7, 29, 30):
            with self.subTest(k):
                self.assertEqual(cells[k * 16384:(k + 1) * 16384], expected_cell(k))

    def test_the_csm1_order(self):
        place_page(self.img, tim2_picture(clut_type=0x03))
        r, cells, _ = self.read()
        self.assertEqual(r, OK)
        # Cell 7 uses index 8 (k % 200 + 1), stored at CLUT slot 16 in the PS2 order: CLUT 2 there reads 10 + 16 % 50.
        a = 0x80
        want = bytes(((26 * a + 127) // 255, (20 * a + 127) // 255, (30 * a + 127) // 255, a))
        self.assertEqual(cells[7 * 16384 + (0 * 64 + 6) * 4:7 * 16384 + (0 * 64 + 7) * 4], want)

    def test_each_refusal(self):
        cases = [
            ('no table', dict(table_ok=False), tim2_picture(), NOT_LOADED),
            ('another texture', dict(name=b'battle_4_c\0\0\0'), tim2_picture(), NOT_PARTYTOP),
            ('4-bit picture', {}, tim2_picture(img_type=4), BAD_PICTURE),
            ('another size', {}, tim2_picture(w=512, h=512), BAD_PICTURE),
            ('a cell out of the page', {}, tim2_picture(bad_frame=5), BAD_TABLE),
            ('a frame wider than a cell', {}, tim2_picture(frame_w=70), BAD_TABLE),
            ('not a PS2 CLUT', {}, tim2_picture(alpha=0x90), BAD_PIXELS),
        ]
        for name, kw, picture, want in cases:
            with self.subTest(name):
                self.img.close()
                self.img = Image()
                place_page(self.img, picture, **kw)
                self.assertEqual(self.read()[0], want)
        self.img.close()
        self.img = Image()
        self.assertEqual(self.read()[0], NOT_LOADED, 'nothing mapped at all: a failed read, never a fault')

    @unittest.skipUnless(TEX2PACK, 'set ILC_TEX2PACK (the vanilla extract of tex2pack_ys.bin) for the real page')
    def test_the_real_page_matches_an_independent_decode(self):
        d = Path(TEX2PACK).read_bytes()
        first = struct.unpack_from('<I', d, 0)[0]
        offs = []
        for i in range(first // 4):
            o = struct.unpack_from('<I', d, 4 * i)[0]
            if o == 0xFFFFFFFF:
                break
            offs.append(o)
        o = offs[5]
        self.assertEqual(d[o:o + 4], b'TIM2')
        p = o + 16
        total = struct.unpack_from('<I', d, p)[0]
        place_page(self.img, d[p:p + total])
        r, cells, have = self.read()
        self.assertEqual(r, OK)
        self.assertEqual(have & (1 << 29), 0, 'HP Critical has no vanilla art')
        self.assertEqual(cells, reference_cells(d, p), 'the module and the Python reference decode agree')
        print('\nvanilla partytop_4_c cells sha256', hashlib.sha256(cells).hexdigest())


def reference_cells(d: bytes, p: int) -> bytes:
    total, clut_size, img_size, hdr_size, clut_colors, _, _, clut_type, img_type, w, h = struct.unpack_from(
        '<IIIHHBBBBHH', d, p)
    ud = p + 0x30
    foff, coff = struct.unpack_from('<HH', d, ud + 0x10)
    A = lambda i: struct.unpack_from('<H', d, ud + 0x14 + 2 * i)[0]
    first = A(A(3))
    out = bytearray()
    for k in range(32):
        u, v, packed = struct.unpack_from('<HHI', d, ud + foff + 8 * (first + k))
        fw, fh, pal = packed & 0xFFF, (packed >> 12) & 0xFFF, packed >> 24
        ci = d[ud + coff + (pal >> 4)] + (pal & 15)
        base = p + hdr_size + img_size + ci * 1024
        clut = [d[base + 4 * e:base + 4 * e + 4] for e in range(256)]
        if not clut_type & 0x80:
            c2 = list(clut)
            for blk in range(0, 256, 32):
                c2[blk + 8:blk + 16], c2[blk + 16:blk + 24] = clut[blk + 16:blk + 24], clut[blk + 8:blk + 16]
            clut = c2
        cell = bytearray(64 * 64 * 4)
        ox, oy = (64 - fw) // 2, (64 - fh) // 2
        for y in range(fh):
            for x in range(fw):
                r, g, b, a = clut[d[p + hdr_size + (v + y) * w + u + x]]
                a = min(255, a * 2)
                o = ((oy + y) * 64 + ox + x) * 4
                cell[o:o + 4] = bytes(((r * a + 127) // 255, (g * a + 127) // 255, (b * a + 127) // 255, a))
        out += cell
    return bytes(out)


@native_test
class ChainTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.d = declare(fresh_test_dll())

    def setUp(self):
        self.d.ILCT_IcReset()
        self.img = Image()
        self.d.ILCT_IcAttach(None, self.img.base)    # no package folder; the image has no sprite page

    def tearDown(self):
        self.img.close()

    def publish(self, sid):
        self.assertEqual(self.d.ILCT_IcPublish(sid, (u16 * 4)(*LEVELS), 4, 0xFFFFFFFF), 1)

    def test_the_default_is_vanilla(self):
        self.assertEqual(self.d.ILCT_IcDefaultChoice(), IMPROVED, 'Improved vanilla, shipped in the package')

    def test_the_chain(self):
        d = self.d
        d.ILCT_IcConfigure(OURS)
        d.ILCT_IcStep(1000)
        self.assertEqual(d.ILCT_IcActive(), SET_NONE, 'Our icons: the theme and the tokens')
        d.ILCT_IcConfigure(VANILLA)
        d.ILCT_IcStep(2000)
        self.assertEqual((d.ILCT_IcActive(), d.ILCT_IcLastRefusal(SET_VANILLA)), (SET_NONE, NOT_LOADED),
                         'no sprite page yet: tokens, and the read is retried')
        self.publish(SET_VANILLA)
        d.ILCT_IcStep(3000)
        self.assertEqual(d.ILCT_IcActive(), SET_VANILLA)
        d.ILCT_IcConfigure(IMPROVED)
        d.ILCT_IcStep(4000)
        self.assertEqual((d.ILCT_IcActive(), d.ILCT_IcLastRefusal(SET_IMPROVED)), (SET_VANILLA, NO_FILE),
                         'the improved set is not installed: the game\'s icons')
        self.publish(SET_IMPROVED)
        d.ILCT_IcStep(5000)
        self.assertEqual(d.ILCT_IcActive(), SET_IMPROVED)
        d.ILCT_IcTextureFailed(SET_IMPROVED)
        d.ILCT_IcStep(6000)
        self.assertEqual((d.ILCT_IcActive(), d.ILCT_IcLastRefusal(SET_IMPROVED)), (SET_VANILLA, NO_TEXTURE))
        d.ILCT_IcTextureFailed(SET_VANILLA)
        d.ILCT_IcStep(7000)
        self.assertEqual(d.ILCT_IcActive(), SET_NONE, 'and then the tokens')
        d.ILCT_IcConfigure(9)
        self.assertEqual(d.ILCT_IcChoice(), IMPROVED, 'an unknown choice reads as the default')

    def test_the_vanilla_set_is_read_from_the_game(self):
        place_page(self.img, tim2_picture())
        self.d.ILCT_IcConfigure(VANILLA)
        self.d.ILCT_IcStep(1000)
        self.assertEqual((self.d.ILCT_IcActive(), self.d.ILCT_IcLastRefusal(SET_VANILLA)), (SET_NONE, UNCONFIRMED),
                         'one good read is not enough')
        self.d.ILCT_IcStep(1100)
        self.assertEqual(self.d.ILCT_IcActive(), SET_NONE, 'the confirming read waits VANILLA_CONFIRM_MS')
        self.d.ILCT_IcStep(1250)
        self.assertEqual(self.d.ILCT_IcActive(), SET_VANILLA, 'two identical reads: published')
        w, h, lv, have, rgba = u32(), u32(), u32(), u32(), VP()
        dig = ctypes.create_string_buffer(32)
        self.assertEqual(self.d.ILCT_IcSetInfo(SET_VANILLA, ctypes.byref(w), ctypes.byref(h), ctypes.byref(lv),
                                               ctypes.byref(have), dig, ctypes.byref(rgba)), 1)
        self.assertEqual((w.value, h.value, lv.value, have.value), (528, 576, 4, 0xFFFFFFFF & ~(1 << 29)))
        cells = b''.join(expected_cell(k) for k in range(32))
        self.assertEqual(dig.raw, hashlib.sha256(cells).digest(), 'the logged digest is of the decoded 64-pixel cells')
        tex = ctypes.string_at(rgba.value, 528 * 576 * 4)
        row = tex[(0 + 1 + 10) * 528 * 4:(0 + 1 + 10) * 528 * 4 + 528 * 4]
        self.assertEqual(row[0:4], bytes(4), 'the gutter stays transparent')
        self.assertEqual(row[(1 + 6) * 4:(1 + 7) * 4], expected_cell(0)[(10 * 64 + 6) * 4:(10 * 64 + 7) * 4],
                         'cell 0 at the 64 level, past its gutter')

    def test_a_page_that_changes_between_reads_is_not_published(self):
        pic = place_page(self.img, tim2_picture())
        self.d.ILCT_IcConfigure(VANILLA)
        self.d.ILCT_IcStep(1000)
        cells_at = pic + 0x30 + 0x24 + 32 * 8           # the first pixel row of the page
        self.img.put(cells_at, bytes([9]) * 52)          # the game is still writing the page
        self.d.ILCT_IcStep(1250)
        self.assertEqual((self.d.ILCT_IcActive(), self.d.ILCT_IcLastRefusal(SET_VANILLA)), (SET_NONE, UNCONFIRMED))
        self.d.ILCT_IcStep(1500)
        self.assertEqual(self.d.ILCT_IcActive(), SET_VANILLA, 'the page settled: the next read agrees')

    def test_the_improved_set_is_read_from_the_package(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp) / 'scripts' / 'config' / 'IvaliceLegacy' / 'icons' / 'improved-vanilla'
            folder.mkdir(parents=True)
            data, raw = ilsi(levels=LEVELS, ink=lambda i: i != 3)
            (folder / 'status-icons.atlas').write_bytes(data)
            self.d.ILCT_IcAttach(tmp, self.img.base)
            self.d.ILCT_IcConfigure(IMPROVED)
            self.d.ILCT_IcStep(1000)
            self.assertEqual(self.d.ILCT_IcActive(), SET_IMPROVED)
            w, h, lv, have, rgba = u32(), u32(), u32(), u32(), VP()
            dig = ctypes.create_string_buffer(32)
            self.d.ILCT_IcSetInfo(SET_IMPROVED, ctypes.byref(w), ctypes.byref(h), ctypes.byref(lv), ctypes.byref(have),
                                  dig, ctypes.byref(rgba))
            self.assertEqual((w.value, h.value, lv.value, have.value, dig.raw),
                             (528, 576, 4, 0xFFFFFFFF & ~(1 << 3), hashlib.sha256(raw).digest()))
            # A broken file: refused, and the chain goes on to the game's icons (none here: tokens).
            self.d.ILCT_IcReset()
            self.d.ILCT_IcAttach(tmp, self.img.base)
            (folder / 'status-icons.atlas').write_bytes(data[:-40] + bytes(40))
            self.d.ILCT_IcConfigure(IMPROVED)
            self.d.ILCT_IcStep(1000)
            self.assertEqual((self.d.ILCT_IcActive(), self.d.ILCT_IcLastRefusal(SET_IMPROVED)), (SET_NONE, BAD_RLE))


PACKAGED_ATLAS = (Path(__file__).resolve().parents[1] / 'package' / 'x64' / 'scripts' / 'config' / 'IvaliceLegacy' /
                  'icons' / 'improved-vanilla' / 'status-icons.atlas')
PACKAGED_ATLAS_SHA256 = 'e2b70229fc165670c04eb6a3f7e5502ea6d2343576aaa35c8977e29fb5742056'   # the shipped set
PACKAGED_RAW_SHA256 = '7d9b1ece2e7296163cac2e0f98a1736c4afd07d1d2fa515d8e36b5df7ec544bb'


@native_test
@unittest.skipUnless(PACKAGED_ATLAS.is_file(), 'the improved-vanilla atlas is derived from game art and is not in the public repo')
class PackagedSetTest(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        cls.d = declare(fresh_test_dll())

    def test_the_packaged_atlas_is_the_reviewed_one(self):
        data = PACKAGED_ATLAS.read_bytes()
        self.assertEqual(hashlib.sha256(data).hexdigest(), PACKAGED_ATLAS_SHA256, 'a changed atlas needs a new review')
        levels, raw = u32(), u32()
        px = (u16 * 8)()
        self.assertEqual(self.d.ILCT_IcHeader(data, len(data), ctypes.byref(levels), px, ctypes.byref(raw)), OK)
        self.assertEqual(list(px[:levels.value]), list(LEVELS))
        buf = ctypes.create_string_buffer(raw.value)
        dig = ctypes.create_string_buffer(32)
        self.assertEqual(self.d.ILCT_IcDecode(data, len(data), buf, raw.value, dig), OK)
        self.assertEqual(dig.raw.hex(), PACKAGED_RAW_SHA256)

    def test_only_the_atlas_is_packaged(self):
        folder = PACKAGED_ATLAS.parents[1]
        self.assertEqual(sorted(p.relative_to(folder).as_posix() for p in folder.rglob('*') if p.is_file()),
                         ['improved-vanilla/status-icons.atlas'], 'no draft 1, no vanilla reference art')


class SceneTest(toh.HudCase):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        declare(cls.d)

    def statuses(self, sid, theme_icons, have=0xFFFFFFFF):
        self.d.ILCT_IcReset()
        if sid:
            self.assertEqual(self.d.ILCT_IcPublish(sid, (u16 * 4)(*LEVELS), 4, have), 1)
        self.d.ILCT_HsIcons(sid, theme_icons)
        qs, o = self.element(toh.EL_TARGET, ti=toh.ti_view())
        self.d.ILCT_HsIcons(0, 1)
        self.assertTrue(o.drawn & 2)
        return qs

    def test_statuses_draw_from_the_set(self):
        qs = self.statuses(SET_VANILLA, 0)
        sprites = [q for q in qs if q.mode == QM_SPRITE]
        self.assertEqual(len(sprites), 2, 'Slow and Oil from the set')
        for q in sprites:
            self.assertAlmostEqual(q.x1 - q.x0, 22.0, places=3)
            self.assertAlmostEqual((q.u1 - q.u0) * 528, 22.0, delta=0.01, msg='the 22-pixel level at scale 1')
            self.assertTrue(0.0 <= q.u0 < q.u1 <= 1.0 and 0.0 <= q.v0 < q.v1 <= 1.0)
        tokens = self.statuses(SET_VANILLA, 0, have=0xFFFFFFFF & ~(1 << 15))
        self.assertEqual(len([q for q in tokens if q.mode == QM_SPRITE]), 1, 'Slow has no art in this set: its token')
        none = self.statuses(0, 0)
        self.assertEqual([q for q in none if q.mode == QM_SPRITE], [], 'no set drawn: tokens, never the theme\'s icons')
        glass = lambda qs: len([q for q in qs if q.mode in (tov.QM_GLASS, tov.QM_GLASS_CHAMFER)])
        self.assertEqual(glass(none) - glass(qs), 2, 'the two statuses as tokens (a glass square each)')


class ShaderTest(unittest.TestCase):
    def test_mode_5_samples_the_icon_texture(self):
        hlsl = (tov.OV_SRC / 'overlay.hlsl').read_text(encoding='utf-8')
        self.assertIn('Texture2D icons : register(t1);', hlsl)
        body = hlsl[hlsl.index('float4 ps_main('):]
        self.assertIn('if (base > 5.5) {', body)
        self.assertIn('icons.Sample(linear_clamp, i.uv)', body)
        gpu = (tov.OV_SRC / 'gpu.cpp').read_text(encoding='utf-8')
        self.assertIn('"PS.srv1"', gpu)
        self.assertIn('PSGetShaderResources(0, 2, s.ps_srv)', gpu)
        self.assertIn('PSSetShaderResources(0, 2, s.ps_srv)', gpu)


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class LuaRowTest(unittest.TestCase):
    def test_the_row_and_its_record_field(self):
        env = PageEnv()
        st = env.store
        self.assertEqual(st.state.battleHud.statusIcons, 'IMPROVED', 'the default (native defaults)')
        decode = env.lua.eval("""function(C, T) return C.decode('ilc_settings', T.encode(T.state, 1)).hud_status_icons end""")
        seen = []
        for v, name in ((0, 'OURS'), (1, 'VANILLA'), (2, 'IMPROVED')):
            env.P.onChange('IvaliceLegacyCoop', 'hudStatusIcons', v)
            seen.append((st.state.battleHud.statusIcons, decode(env.C, st)))
        self.assertEqual(seen, [('OURS', 0), ('VANILLA', 1), ('IMPROVED', 2)])
        self.assertIn('Improved vanilla, then Vanilla, then the letters', env.row('hudStatusIcons').help)


if __name__ == '__main__':
    unittest.main()
