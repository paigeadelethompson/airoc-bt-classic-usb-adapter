#!/usr/bin/env python3
"""Generate a bootloadable PSoC 5LP .cyacd from Intel HEX.

Layout sourced from the stock KitProg3 firmware image
(kp-firmware/kitprog3.cyacd in Infineon's fw-loader package) and the
Bootloader/Bootloadable component datasheet (001-88758):

  flash        CY8C5868: 256 KiB, 1024 rows x 256 B, 4 arrays x 256
               rows; each .cyacd row carries 256 B data + 32 B ECC
               (all zero in the stock image).
  bootloader   rows 0-49   (0x00000-0x031FF) -- never emitted here.
  app1 slot    rows 50-535 (0x03200-0x217FF), 486 rows = 0x1E600 B.
               Stock app starts at row 50 with SP/reset vectors;
               metadata "last bootloader row" = 49, app length =
               0x1E600 (full slot).  Dual-app layout: app2 slot
               rows 536-1021, metadata rows 1022 (app2) / 1023 (app1).
  metadata     last 64 B of flash (0x3FFC0, offset 192 in row 1023):
               [0] app checksum = two's complement of the 8-bit sum
               of the app image bytes, [1:5] start routine address
               (reset vector, LE), [5:7] last bootloader row (LE),
               [9:13] app length bytes (LE), rest informational.

Header (silicon ID/rev/checksum type) is inherited from --stock;
stock header is 2E1270690000.  This tool refuses to emit an image
that overlaps the bootloader rows, exceeds the app slot, touches
the metadata rows, or lacks a sane vector table at the app start --
a .cyacd targeting row 0 would overwrite the bootloader and brick
the board (SWD recovery only).
"""
import argparse
import struct
import sys

FLASH_SIZE = 256 * 1024
ROW = 256
ECC = 32
META_ROW = FLASH_SIZE // ROW - 1          # 1023
META_OFF = ROW - 64                        # 192
DEFAULT_APP_START = 0x3200                 # row 50, stock image
DEFAULT_APP_MAX_LEN = 0x1E600              # 486 rows, stock app1 slot


def parse_hex(path):
    mem, base = {}, 0
    for line in open(path):
        line = line.strip()
        if not line.startswith(':'):
            continue
        b = bytes.fromhex(line[1:])
        n, addr, typ = b[0], (b[1] << 8) | b[2], b[3]
        if typ == 0:
            for i in range(n):
                mem[base + addr + i] = b[4 + i]
        elif typ == 4:
            base = ((b[4] << 8) | b[5]) << 16
        elif typ == 2:
            base = ((b[4] << 8) | b[5]) << 4
    return mem


def parse_cyacd(path):
    """Return (header, {abs_row: data}) from a stock .cyacd."""
    lines = [ln.strip() for ln in open(path) if ln.strip()]
    header, rows = lines[0], {}
    for ln in lines[1:]:
        if not ln.startswith(':'):
            raise ValueError('stock cyacd: record without leading colon')
        b = bytes.fromhex(ln[1:])
        array, row, length = b[0], (b[1] << 8) | b[2], (b[3] << 8) | b[4]
        if len(b) != 5 + length + 1:
            raise ValueError('stock cyacd: bad record length')
        if (-sum(b[:-1])) & 0xFF != b[-1]:
            raise ValueError('stock cyacd: bad row checksum')
        rows[array * 256 + row] = b[5:5 + length]
    return header, rows


def build_cyacd(mem, header, app_start, app_max_len, meta_template=None):
    """Return (lines, app_length); raise ValueError on unsafe layout."""
    if app_start % ROW or app_max_len % ROW:
        raise ValueError('app start/max-len must be 256-byte row multiples')
    if app_start <= 0:
        raise ValueError('app start 0 would overwrite the bootloader')
    if app_start + app_max_len > META_ROW * ROW:
        raise ValueError('app slot overlaps metadata rows')
    if not mem:
        raise ValueError('empty image')
    lo, hi = min(mem), max(mem)
    if lo < app_start:
        raise ValueError(
            'image starts at 0x%x, below app start 0x%x: that is '
            'bootloader territory, refusing' % (lo, app_start))
    if hi >= app_start + app_max_len:
        raise ValueError(
            'image ends at 0x%x, beyond app slot end 0x%x, refusing'
            % (hi, app_start + app_max_len))
    if lo != app_start:
        raise ValueError('image must start exactly at app start 0x%x '
                         '(vector table), starts at 0x%x' % (app_start, lo))
    vec = bytes(mem.get(app_start + i, 0) for i in range(8))
    sp, reset = struct.unpack('<II', vec)
    if not (0x20000000 <= sp <= 0x20010000):
        raise ValueError('initial SP 0x%x not in SRAM' % sp)
    if not (reset & 1) or not (app_start <= (reset & ~1)
                                < app_start + app_max_len):
        raise ValueError('reset vector 0x%x not a Thumb address inside '
                         'the app slot' % reset)
    length = ((hi + 1 - app_start + ROW - 1) // ROW) * ROW
    image = bytes(mem.get(app_start + i, 0) for i in range(length))

    meta = bytearray(meta_template or bytes(64))
    if len(meta) != 64:
        raise ValueError('metadata template must be 64 bytes')
    meta[0] = (-sum(image)) & 0xFF
    struct.pack_into('<I', meta, 1, reset)
    struct.pack_into('<H', meta, 5, app_start // ROW - 1)
    struct.pack_into('<H', meta, 7, 0)
    struct.pack_into('<I', meta, 9, length)
    meta[13:16] = b'\0\0\0'
    meta[16] = 0   # active app: bootloader decides
    meta[17] = 0   # verification status: force checksum re-verify
    # [18:20] bootloader version: keep stock template value.
    struct.pack_into('<H', meta, 20, 0)   # app ID
    struct.pack_into('<H', meta, 22, 0)   # app version
    struct.pack_into('<I', meta, 24, 0)   # custom ID
    meta[28:64] = bytes(36)

    lines = [header]

    def emit(abs_row, data256):
        rec = bytes([abs_row // 256, (abs_row % 256) >> 8, abs_row & 0xFF,
                     (ROW + ECC) >> 8, (ROW + ECC) & 0xFF]) \
            + data256 + bytes(ECC)
        lines.append(':' + rec.hex().upper()
                     + '%02X' % ((-sum(rec)) & 0xFF))

    for off in range(0, length, ROW):
        emit((app_start + off) // ROW, image[off:off + ROW])
    emit(META_ROW, bytes(META_OFF) + bytes(meta))
    return lines, length


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('hex')
    ap.add_argument('out')
    ap.add_argument('--stock', help='stock KitProg3.cyacd: inherit header, '
                                    'app start, metadata template')
    ap.add_argument('--silicon-id', help='hex, if no --stock')
    ap.add_argument('--rev', default='00')
    ap.add_argument('--cksum-type', default='00')
    ap.add_argument('--app-start', type=lambda x: int(x, 0), default=None)
    ap.add_argument('--app-max-len', type=lambda x: int(x, 0), default=None)
    a = ap.parse_args()

    meta_template = None
    stock_start = None
    if a.stock:
        header, rows = parse_cyacd(a.stock)
        stock_start = min(rows) * ROW
        if META_ROW in rows:
            meta_template = rows[META_ROW][META_OFF:META_OFF + 64]
    elif a.silicon_id:
        header = a.silicon_id.upper() + a.rev.upper() + a.cksum_type.upper()
    else:
        sys.exit('need --stock or --silicon-id (copy from stock cyacd)')
    if len(header) != 12:
        sys.exit('bad cyacd header %r' % header)

    app_start = a.app_start if a.app_start is not None else \
        (stock_start if stock_start is not None else DEFAULT_APP_START)
    app_max_len = a.app_max_len if a.app_max_len is not None \
        else DEFAULT_APP_MAX_LEN
    if stock_start is not None and app_start != stock_start:
        sys.exit('app start 0x%x disagrees with stock image app start '
                 '0x%x; refusing' % (app_start, stock_start))

    try:
        lines, length = build_cyacd(parse_hex(a.hex), header, app_start,
                                    app_max_len, meta_template)
    except ValueError as e:
        sys.exit('make_cyacd: %s' % e)
    with open(a.out, 'w') as f:
        f.write('\n'.join(lines) + '\n')
    first = app_start // ROW
    print('%d app rows (%d-%d, 0x%x-0x%x) + metadata row %d -> %s'
          % (length // ROW, first, first + length // ROW - 1,
             app_start, app_start + length, META_ROW, a.out))


if __name__ == '__main__':
    main()
