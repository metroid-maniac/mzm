#!/usr/bin/env python3
"""
Extend Norfair room BG1 tilemaps into the newly visible 256x192 NDS top/bottom
border rows (y=1 and y=h-2) using only existing tiles from each room's tileset.

On GBA (240x160), rows y=1 and y=h-2 were off-screen and left as flat solid fill
(0x005F), causing ceiling/floor overhangs, bricks, pipes, and support columns to
abruptly terminate at the original GBA screen margins on NDS.

Reads untouched source binaries from data/rooms/norfair/ so this
script is idempotent. Updates the corresponding .gfx.inc files and array sizes in
src/data/rooms/norfair/norfair_*.c and include/data/rooms/norfair_rooms_data.h.
"""

import os
import re

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MZM = ROOT


def rle_decompress(raw: bytes) -> tuple[int, int, list[int]]:
    w, h = raw[0], raw[1]
    out = [0] * (w * h)
    pos = 2
    for shift in (0, 8):
        num_bytes = raw[pos]
        pos += 1
        idx = 0
        while True:
            if num_bytes == 1:
                val = raw[pos]
                pos += 1
                if val == 0:
                    break
                if val & 0x80:
                    cnt = val & 0x7F
                    b = raw[pos]
                    pos += 1
                    if b:
                        for _ in range(cnt):
                            out[idx] |= b << shift
                            idx += 1
                    else:
                        idx += cnt
                else:
                    for _ in range(val):
                        b = raw[pos]
                        pos += 1
                        out[idx] |= b << shift
                        idx += 1
            else:
                val = (raw[pos] << 8) | raw[pos + 1]
                pos += 2
                if val == 0:
                    break
                if val & 0x8000:
                    cnt = val & 0x7FFF
                    b = raw[pos]
                    pos += 1
                    if b:
                        for _ in range(cnt):
                            out[idx] |= b << shift
                            idx += 1
                    else:
                        idx += cnt
                else:
                    for _ in range(val):
                        b = raw[pos]
                        pos += 1
                        out[idx] |= b << shift
                        idx += 1
    return w, h, out


def _rle_encode_pass(data: list[int], num_bytes: int) -> bytes:
    max_run = 0x7F if num_bytes == 1 else 0x7FFF
    rle_flag = 0x80 if num_bytes == 1 else 0x8000
    min_run = 3 if num_bytes == 1 else 4
    out = bytearray([num_bytes])
    n = len(data)
    i = 0

    def emit_count(val: int) -> None:
        if num_bytes == 1:
            out.append(val)
        else:
            out.append((val >> 8) & 0xFF)
            out.append(val & 0xFF)

    while i < n:
        # Check run length of data[i]
        run_len = 1
        while i + run_len < n and run_len < max_run and data[i + run_len] == data[i]:
            run_len += 1
        if run_len >= min_run:
            emit_count(rle_flag | run_len)
            out.append(data[i])
            i += run_len
        else:
            # Collect literals until a worthwhile run starts
            lit_start = i
            while i < n and (i - lit_start) < max_run:
                rl = 1
                while i + rl < n and rl < min_run and data[i + rl] == data[i]:
                    rl += 1
                if rl >= min_run and i > lit_start:
                    break
                i += 1
            lit_len = i - lit_start
            emit_count(lit_len)
            out.extend(data[lit_start:i])

    # Pass terminator
    emit_count(0)
    return bytes(out)


def rle_compress(w: int, h: int, tiles: list[int]) -> bytes:
    out = bytearray([w, h])
    for shift in (0, 8):
        plane = [(t >> shift) & 0xFF for t in tiles]
        p1 = _rle_encode_pass(plane, 1)
        p2 = _rle_encode_pass(plane, 2)
        out.extend(p1 if len(p1) <= len(p2) else p2)
    return bytes(out)


def parse_norfair_tilesets() -> dict[int, int]:
    rooms_c = open(os.path.join(MZM, "src/data/rooms_data.c")).read()
    m = re.search(
        r"const struct RoomEntryRom sNorfairRoomEntries\[\d+\]\s*=\s*\{(.*?)\n\};",
        rooms_c,
        re.S,
    )
    assert m, "Could not locate sNorfairRoomEntries"
    res = {}
    for idx_s, body in re.findall(r"\[(\d+)\]\s*=\s*\{([^}]+)\}", m.group(1)):
        ts = int(re.search(r"\.tileset\s*=\s*(\d+)", body).group(1))
        res[int(idx_s)] = ts
    return res


# Per-tileset mappings from inner border metatile -> outer border metatile (when outer == 0x5F)
# Also tracks which outer metatiles should propagate into y=0 / y=h-1 (vertical structures).
TOP_RULES: dict[int, dict[int, object]] = {
    13: {
        0xBA: 0x85,
        0xBB: 0x85,
        0xBC: 0x86,
        0xBD: 0x87,
        0xBE: 0x85,
        0xED: 0xDD,
        0xEE: 0xDE,
        0x8B: 0x7B,
        0xF0: 0x100,
    },
    14: {
        0x6C: [0x77, 0x78, 0x79, 0x7A],
        0x6D: [0x77, 0x78, 0x79, 0x7A],
        0x6E: [0x77, 0x78, 0x79, 0x7A],
        0x6F: [0x77, 0x78, 0x79, 0x7A],
        0x10C: 0xFC,
        0x10D: 0xFD,
        0x10E: 0xFE,
        0x10F: 0xFF,
        0xF0: 0x100,
        0x60: 0x80,
        0x70: 0x80,
        0x80: 0x80,
        0x90: 0x80,
        0xA0: 0x80,
        0x64: 0x84,
        0x74: 0x84,
        0x84: 0x84,
        0x94: 0x84,
        0xA4: 0x84,
        0x65: 0x85,
        0x75: 0x85,
        0x85: 0x85,
        0x95: 0x85,
        0xA5: 0x85,
        0x66: 0x86,
        0x76: 0x86,
        0x86: 0x86,
        0x96: 0x86,
        0xA6: 0x86,
    },
    16: {
        0xBA: 0xA5,
        0xBB: 0xA6,
        0xBC: 0xA7,
        0xBD: 0xA8,
        0xBE: 0xA9,
        0xA2: 0x92,
        0xA0: 0x80,
        0xA4: 0x84,
        0x1AA: 0xA6,
    },
    19: {
        0xBA: 0xA1,
        0xBB: 0xA2,
        0xBC: 0xA3,
        0xBD: 0xA2,
        0xBE: 0xA1,
        0x106: 0xF6,
        0x80: 0x80,
        0x90: 0x80,
        0xA0: 0x80,
        0x84: 0x84,
        0x94: 0x84,
        0xA4: 0x84,
    },
}

BOT_RULES: dict[int, dict[int, object]] = {
    12: {
        0x61: 0x61,
        0xF1: 0xF1,
        0xD0: 0xD0,
        0x8B: 0x8B,
    },
    13: {
        0xCA: 0x12F,
        0xCB: 0x75,
        0xCC: 0x76,
        0xCD: 0x77,
        0xCE: 0x12F,
        0xF0: 0x100,
        0x70: 0x80,
        0x80: 0x80,
        0x74: 0x84,
        0x84: 0x84,
        0x1AF: 0x1DF,
        0x18E: 0x1DE,
    },
    14: {
        0x7C: [0x67, 0x68, 0x69, 0x6A],
        0x7D: [0x67, 0x68, 0x69, 0x6A],
        0x7E: [0x67, 0x68, 0x69, 0x6A],
        0x7F: [0x67, 0x68, 0x69, 0x6A],
        0xB0: 0xC0,
        0xB1: 0xC1,
        0xB2: 0xC2,
        0xB3: 0xC3,
        0xF0: 0x100,
        0x60: 0x80,
        0x70: 0x80,
        0x80: 0x80,
        0x90: 0x80,
        0xA0: 0x80,
        0x64: 0x84,
        0x74: 0x84,
        0x84: 0x84,
        0x94: 0x84,
        0xA4: 0x84,
        0x65: 0x85,
        0x75: 0x85,
        0x85: 0x85,
        0x95: 0x85,
        0xA5: 0x85,
        0x66: 0x86,
        0x76: 0x86,
        0x86: 0x86,
        0x96: 0x86,
        0xA6: 0x86,
    },
    16: {
        0xCA: 0x75,
        0xCB: 0x76,
        0xCC: 0x77,
        0xCD: 0x78,
        0xCE: 0x79,
        0x80: 0x71,
        0x16C: 0x17C,
        0x18F: 0x73,
        0x71: 0x81,
        0x73: 0x83,
        0x75: 0x85,
        0x76: 0x86,
        0x77: 0x87,
        0x78: 0x88,
        0x79: 0x89,
    },
    19: {
        0xCA: 0x61,
        0xCB: 0x62,
        0xCC: 0x63,
        0xCD: 0x62,
        0xCE: 0x61,
        0x70: 0x80,
        0x80: 0x80,
        0x90: 0x80,
        0x74: 0x84,
        0x84: 0x84,
        0x94: 0x84,
        0xF0: 0x100,
    },
}

# Vertical structures whose y=1 / y=h-2 continuation should also extend into y=0 / y=h-1 (for screen shake)
PROPAGATE_OUTER = {
    12: {0x61, 0xF1, 0xD0, 0x8B},
    13: {0x100, 0x80, 0x84, 0x1DF, 0x1DE},
    14: {0x100, 0x80, 0x84, 0x85, 0x86},
    19: {0x100, 0x80, 0x84},
}


def resolve_tile(val: object, x: int) -> int:
    if isinstance(val, list):
        return val[x % len(val)]
    return int(val)


def find_c_file_for_sym(sym: str) -> str:
    norfair_dir = os.path.join(MZM, "src/data/rooms/norfair")
    pat = re.compile(rf"\b{re.escape(sym)}\[\d*\]")
    for fn in sorted(os.listdir(norfair_dir)):
        if not fn.endswith(".c"):
            continue
        p = os.path.join(norfair_dir, fn)
        if pat.search(open(p).read()):
            return p
    raise RuntimeError(f"Could not find C definition for {sym} in {norfair_dir}")


def make_unsized(file_path: str, sym: str) -> None:
    txt = open(file_path).read()
    new_txt, count = re.subn(
        rf"(\b{re.escape(sym)}\[)\d+(\])",
        r"\g<1>\g<2>",
        txt,
    )
    if new_txt != txt:
        with open(file_path, "w") as f:
            f.write(new_txt)


def write_inc(inc_path: str, payload: bytes) -> None:
    with open(inc_path, "w") as f:
        f.write(",".join(f"{b}u" for b in payload))


def main() -> None:
    room_ts = parse_norfair_tilesets()
    hdr_path = os.path.join(MZM, "include/data/rooms/norfair_rooms_data.h")
    modified_rooms = []

    for r in sorted(room_ts):
        ts = room_ts[r]
        top_r = TOP_RULES.get(ts)
        bot_r = BOT_RULES.get(ts)
        if not top_r and not bot_r:
            continue

        bin_path = os.path.join(MZM, f"data/rooms/norfair/norfair_{r}_bg1.gfx")
        raw = open(bin_path, "rb").read()
        w, h, bg1 = rle_decompress(raw)
        orig = list(bg1)
        prop = PROPAGATE_OUTER.get(ts, set())

        changed = 0
        for x in range(2, w - 2):
            if top_r and bg1[1 * w + x] == 0x5F:
                m2 = bg1[2 * w + x]
                if m2 in top_r:
                    nt = resolve_tile(top_r[m2], x)
                    bg1[1 * w + x] = nt
                    changed += 1
                    if nt in prop and bg1[0 * w + x] == 0x5F:
                        bg1[0 * w + x] = nt

            if bg1[(h - 2) * w + x] == 0x5F:
                m2 = bg1[(h - 3) * w + x]
                if m2 == 0x00:
                    bg1[(h - 2) * w + x] = 0x00
                    changed += 1
                    if bg1[(h - 1) * w + x] == 0x5F:
                        bg1[(h - 1) * w + x] = 0x00
                elif bot_r and m2 in bot_r:
                    nt = resolve_tile(bot_r[m2], x)
                    bg1[(h - 2) * w + x] = nt
                    changed += 1
                    if nt in prop and bg1[(h - 1) * w + x] == 0x5F:
                        bg1[(h - 1) * w + x] = nt

        if changed == 0:
            continue

        comp = rle_compress(w, h, bg1)
        dw, dh, dec = rle_decompress(comp)
        assert (dw, dh) == (w, h) and dec == bg1, f"RLE round-trip failed for room {r}!"

        inc_path = os.path.join(
            MZM, f"port/include/extracted/data/rooms/norfair/norfair_{r}_bg1.gfx.inc"
        )
        os.makedirs(os.path.dirname(inc_path), exist_ok=True)
        write_inc(inc_path, comp)

        sym = f"sNorfair_{r}_Bg1"
        c_path = find_c_file_for_sym(sym)
        make_unsized(c_path, sym)
        make_unsized(hdr_path, sym)

        modified_rooms.append((r, ts, changed, len(raw), len(comp)))
        print(f"Room {r:2d} (ts={ts:2d}): {changed:3d} border tiles extended ({len(raw)} -> {len(comp)} bytes)")

    print(f"\nTotal Norfair rooms updated: {len(modified_rooms)}")


if __name__ == "__main__":
    main()
