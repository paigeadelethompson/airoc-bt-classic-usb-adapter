#!/usr/bin/env python3
"""Layout/refusal tests for tools/make_cyacd.py.  Run: python3 -m
unittest discover -s psoc5lp-bridge/tests -p 'test_*.py'"""
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', 'tools'))
import make_cyacd as mc

HDR = '2E1270690000'
START = mc.DEFAULT_APP_START
MAXLEN = mc.DEFAULT_APP_MAX_LEN


def image(size=0x1000, start=START):
    mem = {start + i: 0 for i in range(size)}
    for i, b in enumerate(struct.pack('<II', 0x20010000, start + 0x41)):
        mem[start + i] = b
    return mem


def rows_of(lines):
    out = {}
    for ln in lines[1:]:
        b = bytes.fromhex(ln[1:])
        assert (-sum(b[:-1])) & 0xFF == b[-1]
        out[b[0] * 256 + ((b[1] << 8) | b[2])] = b[5:5 + ((b[3] << 8) | b[4])]
    return out


class TestLayout(unittest.TestCase):
    def test_stock_numbers(self):
        self.assertEqual((START, MAXLEN), (0x3200, 0x1E600))
        self.assertEqual(START // 256, 50)          # first app row
        self.assertEqual((START + MAXLEN) // 256, 536)  # app2 slot start
        self.assertEqual(mc.META_ROW, 1023)

    def test_emit_rows_and_metadata(self):
        lines, length = mc.build_cyacd(image(), HDR, START, MAXLEN)
        self.assertEqual(lines[0], HDR)
        rows = rows_of(lines)
        self.assertEqual(sorted(rows), list(range(50, 66)) + [1023])
        self.assertTrue(all(len(d) == 288 for d in rows.values()))
        self.assertTrue(all(d[256:] == bytes(32) for d in rows.values()))
        meta = rows[1023][192:256]
        self.assertEqual(rows[1023][:192], bytes(192))
        app = b''.join(rows[r][:256] for r in range(50, 66))
        self.assertEqual((sum(app) + meta[0]) & 0xFF, 0)  # app checksum
        self.assertEqual(struct.unpack('<I', meta[1:5])[0], START + 0x41)
        self.assertEqual(struct.unpack('<H', meta[5:7])[0], 49)
        self.assertEqual(struct.unpack('<I', meta[9:13])[0], length)
        self.assertEqual(length, 0x1000)

    def test_no_bootloader_rows(self):
        lines, _ = mc.build_cyacd(image(MAXLEN), HDR, START, MAXLEN)
        rows = rows_of(lines)
        self.assertEqual(min(rows), 50)
        self.assertEqual(max(r for r in rows if r != 1023), 535)


class TestRefusals(unittest.TestCase):
    def refuse(self, mem, start=START, maxlen=MAXLEN):
        with self.assertRaises(ValueError):
            mc.build_cyacd(mem, HDR, start, maxlen)

    def test_row_zero_image(self):
        self.refuse(image(start=0))

    def test_below_app_start(self):
        mem = image()
        mem[0x3100] = 1
        self.refuse(mem)

    def test_exceeds_slot(self):
        self.refuse(image(MAXLEN + 256))

    def test_metadata_row_in_image(self):
        mem = image()
        mem[0x3FFC0] = 1
        self.refuse(mem)

    def test_unaligned(self):
        self.refuse(image(), start=START + 1)
        self.refuse(image(), maxlen=MAXLEN + 1)

    def test_slot_overlaps_metadata(self):
        self.refuse(image(), maxlen=0x40000)

    def test_bad_vectors(self):
        mem = image()
        mem[START + 3] = 0x00          # SP not in SRAM
        self.refuse(mem)
        mem = image()
        mem[START + 4] = 0x40          # reset not Thumb
        self.refuse(mem)

    def test_empty_and_offset_start(self):
        self.refuse({})
        self.refuse(image(start=START + 256))


if __name__ == '__main__':
    unittest.main()
