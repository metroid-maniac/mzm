#!/usr/bin/env python3
"""
Quantize outpainted 256x192 / 256x392 pixel-art margins to each screen's exact
original 4bpp GBA palettes, pack them into verified free VRAM tile slots (keeping
the centered 240x160 / 240x360 original artwork 100% untouched), and emit updated
LZ77 .gfx.lz.inc and .tt.inc files.

Screens handled:
  1. Chozo Statue Hint Mural (pause_screen/chozo_hint_background)
  2. File Select & Erase SRAM (file_select/chozo_background, erase_sram/background)
  3. Title Screen Starfield & Ground (title_screen/space_background*)

All generated tiles and extended tilemaps are recorded in docs/VIEWPORT_256x192.md.
"""

import os
import struct
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
ART_DIR = "/home/jaime/.gemini/antigravity-cli/brain/47dc708f-4715-4771-9b39-42f5de7f1b87"

IMG_TITLE = os.path.join(ART_DIR, "out_title_256x392_1796210887520.jpg")
IMG_FILE_SELECT = os.path.join(ART_DIR, "out_file_select_256x192_v2_1796210936291.jpg")
IMG_CHOZO_HINT = os.path.join(ART_DIR, "out_chozo_hint_256x192_v2_1796210902038.jpg")

HFLIP = 0x0400
VFLIP = 0x0800


def decompress_lz77(data: bytes) -> bytes:
    assert data[0] == 0x10
    size = data[1] | (data[2] << 8) | (data[3] << 16)
    out = bytearray()
    pos = 4
    while len(out) < size and pos < len(data):
        flags = data[pos]
        pos += 1
        for bit in range(7, -1, -1):
            if len(out) >= size:
                break
            if flags & (1 << bit):
                b1, b2 = data[pos], data[pos + 1]
                pos += 2
                length = ((b1 >> 4) & 0xF) + 3
                disp = (((b1 & 0xF) << 8) | b2) + 1
                for _ in range(length):
                    out.append(out[-disp])
            else:
                out.append(data[pos])
                pos += 1
    assert len(out) == size
    return bytes(out)


def compress_lz77(data: bytes) -> bytes:
    n = len(data)
    out = bytearray([0x10, n & 0xFF, (n >> 8) & 0xFF, (n >> 16) & 0xFF])
    pos = 0
    while pos < n:
        flag_pos = len(out)
        out.append(0)
        flags = 0
        for bit in range(7, -1, -1):
            if pos >= n:
                break
            best_len = 0
            best_disp = 0
            max_disp = min(pos, 4096)
            max_len = min(18, n - pos)
            if max_len >= 3 and max_disp >= 2:
                window_start = pos - max_disp
                target = data[pos : pos + 3]
                idx = data.rfind(target, window_start, pos - 1)
                while idx != -1:
                    disp = pos - idx
                    if disp >= 2:
                        l = 3
                        while l < max_len and data[idx + l] == data[pos + l]:
                            l += 1
                        if l > best_len:
                            best_len = l
                            best_disp = disp
                            if best_len == max_len:
                                break
                    if idx == window_start:
                        break
                    idx = data.rfind(target, window_start, idx)
            if best_len >= 3:
                flags |= 1 << bit
                d = best_disp - 1
                out.append(((best_len - 3) << 4) | ((d >> 8) & 0xF))
                out.append(d & 0xFF)
                pos += best_len
            else:
                out.append(data[pos])
                pos += 1
        out[flag_pos] = flags
    while len(out) % 4 != 0:
        out.append(0)
    return bytes(out)


def write_u32_inc(path: str, payload: bytes) -> int:
    assert len(payload) % 4 == 0
    u32s = struct.unpack(f"<{len(payload) // 4}I", payload)
    with open(path, "w") as f:
        f.write(",".join(f"{v}u" for v in u32s))
    return len(u32s)


def load_pal(path: str):
    raw = open(path, "rb").read()
    p16 = struct.unpack(f"<{len(raw) // 2}H", raw)
    return [((c & 0x1F) << 3, ((c >> 5) & 0x1F) << 3, ((c >> 10) & 0x1F) << 3) for c in p16]


def tile_to_4bpp(indices) -> bytes:
    out = bytearray(32)
    for py in range(8):
        for px_pair in range(4):
            lo = indices[py * 8 + px_pair * 2] & 0xF
            hi = indices[py * 8 + px_pair * 2 + 1] & 0xF
            out[py * 4 + px_pair] = lo | (hi << 4)
    return bytes(out)


def quantize_tile(rgb_pixels, pal_banks, allowed_banks, bg0_rgb):
    """Quantize an 8x8 RGB tile against allowed 16-color palette banks.
    Returns (best_bank, indices_64, rgb_64, err)."""
    best = None
    for bank in allowed_banks:
        colors = [bg0_rgb] + pal_banks[bank][1:16]
        indices = []
        qrgb = []
        total_err = 0
        for r, g, b in rgb_pixels:
            best_c = 0
            best_d = 10**9
            for ci, (cr, cg, cb) in enumerate(colors):
                d = (r - cr) * (r - cr) + (g - cg) * (g - cg) + (b - cb) * (b - cb)
                if d < best_d:
                    best_d = d
                    best_c = ci
            indices.append(best_c)
            qrgb.append(colors[best_c])
            total_err += best_d
        if best is None or total_err < best[3]:
            best = (bank, indices, qrgb, total_err)
    return best


def flip_rgb(rgb64, hf, vf):
    out = [None] * 64
    for y in range(8):
        sy = 7 - y if vf else y
        for x in range(8):
            sx = 7 - x if hf else x
            out[y * 8 + x] = rgb64[sy * 8 + sx]
    return out


def rgb_mse(a, b):
    s = 0
    for (r1, g1, b1), (r2, g2, b2) in zip(a, b):
        dr, dg, db = r1 - r2, g1 - g2, b1 - b2
        s += dr * dr + dg * dg + db * db
    return s


def cluster_tiles(tile_records, max_unique):
    """
    tile_records: list of (key, bank, indices, qrgb)
    Deduplicate exact matches first, then greedily merge closest pair (with H/V flip)
    until len(unique) <= max_unique.
    Returns:
      unique_tiles: list of (bank, indices, qrgb)
      mapping: dict[key] -> (unique_idx, flip_bits)
    """
    # Exact deduplication first (with H/V flip)
    unique = []  # list of [bank, indices, qrgb, members]
    mapping = {}

    for key, bank, indices, qrgb in tile_records:
        found = None
        for ui, (ub, uind, urgb, _) in enumerate(unique):
            if ub != bank:
                continue
            for hf, vf, fb in ((False, False, 0), (True, False, HFLIP), (False, True, VFLIP), (True, True, HFLIP | VFLIP)):
                if flip_rgb(urgb, hf, vf) == qrgb:
                    found = (ui, fb)
                    break
            if found is not None:
                break
        if found is not None:
            mapping[key] = found
            unique[found[0]][3].append((key, found[1]))
        else:
            ui = len(unique)
            unique.append([bank, indices, qrgb, [(key, 0)]])
            mapping[key] = (ui, 0)

    if len(unique) <= max_unique:
        return [(u[0], u[1], u[2]) for u in unique], mapping

    # Precompute flipped RGBs for active clusters
    active = list(range(len(unique)))
    flips_cache = {}
    for ui in active:
        urgb = unique[ui][2]
        flips_cache[ui] = [
            (0, urgb),
            (HFLIP, flip_rgb(urgb, True, False)),
            (VFLIP, flip_rgb(urgb, False, True)),
            (HFLIP | VFLIP, flip_rgb(urgb, True, True)),
        ]

    # Pairwise distance cache for same-bank clusters
    def pair_dist(i, j):
        if unique[i][0] != unique[j][0]:
            return 10**12, 0
        urgb_i = unique[i][2]
        best_d = 10**12
        best_fb = 0
        for fb, rg in flips_cache[j]:
            d = rgb_mse(urgb_i, rg)
            if d < best_d:
                best_d = d
                best_fb = fb
        return best_d, best_fb

    dist_map = {}
    for idx_a in range(len(active)):
        a = active[idx_a]
        for idx_b in range(idx_a + 1, len(active)):
            b = active[idx_b]
            d, fb = pair_dist(a, b)
            dist_map[(a, b)] = (d, fb)

    while len(active) > max_unique:
        # Find closest pair among active
        best_pair = min(dist_map.items(), key=lambda kv: kv[1][0])
        (a, b), (d, fb) = best_pair
        # Keep the cluster with more members as representative
        if len(unique[b][3]) > len(unique[a][3]):
            keep, drop = b, a
            # flip is symmetric (self-inverse)
        else:
            keep, drop = a, b
        # Reassign all members of drop -> keep (XOR flip bits)
        for key, old_fb in unique[drop][3]:
            new_fb = old_fb ^ fb
            mapping[key] = (keep, new_fb)
            unique[keep][3].append((key, new_fb))
        unique[drop][3] = []
        active.remove(drop)
        # Remove all dist_map entries involving drop
        dist_map = {k: v for k, v in dist_map.items() if drop not in k}

    # Compact unique indices
    remap = {old_i: new_i for new_i, old_i in enumerate(active)}
    final_unique = [(unique[i][0], unique[i][1], unique[i][2]) for i in active]
    final_mapping = {k: (remap[ui], fb) for k, (ui, fb) in mapping.items()}
    return final_unique, final_mapping


def extract_8x8_rgb(img: Image.Image, tx: int, ty: int):
    px = []
    for y in range(8):
        for x in range(8):
            r, g, b = img.getpixel((tx * 8 + x, ty * 8 + y))[:3]
            px.append((r, g, b))
    return px


def pack_chozo_hint():
    print("=== Packing Chozo Statue Hint Mural (256x192) ===")
    dat = os.path.join(ROOT, "upstream/mzm/data/menus/pause_screen")
    inc = os.path.join(ROOT, "upstream/mzm/include/extracted/data/menus/pause_screen")

    tt = list(struct.unpack("<1024H", decompress_lz77(open(f"{dat}/chozo_hint_background.tt", "rb").read())))
    gfx = bytearray(decompress_lz77(open(f"{dat}/chozo_hint_background.gfx.lz", "rb").read()))
    pal_raw = load_pal(f"{dat}/3fcef0.pal")
    pal_banks = {5: pal_raw[:16]}
    bg0 = pal_raw[0]

    img = Image.open(IMG_CHOZO_HINT).convert("RGB").resize((256, 192), Image.LANCZOS)

    # Margin tiles in NDS 256x192 (screen tile (sx, sy) maps to tilemap ((sy-2)%32, (sx-1)%32))
    # Original 30x20 occupies sx=1..30, sy=2..21 (tm cols 0..29, rows 0..19)
    records = []
    for sy in range(24):
        for sx in range(32):
            if 1 <= sx <= 30 and 2 <= sy <= 21:
                continue
            tm_x = (sx - 1) % 32
            tm_y = (sy - 2) % 32
            rgb = extract_8x8_rgb(img, sx, sy)
            bank, indices, qrgb, _ = quantize_tile(rgb, pal_banks, [5], bg0)
            records.append(((tm_x, tm_y), bank, indices, qrgb))

    # 384 free slots (640..1023) -> lossless!
    unique, mapping = cluster_tiles(records, 384)
    print(f"  Chozo Hint: {len(records)} margin tiles -> {len(unique)} unique new tiles (placed at 640..{640+len(unique)-1})")

    base_tid = len(gfx) // 32
    assert base_tid == 640
    for bank, indices, _ in unique:
        gfx.extend(tile_to_4bpp(indices))

    # Clear unused rows 22..29 to tile 0 (bank 5) just in case
    for r in range(22, 30):
        for c in range(32):
            tt[r * 32 + c] = 5 << 12

    for (tm_x, tm_y), (ui, fb) in mapping.items():
        tt[tm_y * 32 + tm_x] = (5 << 12) | fb | (base_tid + ui)

    gfx_comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(gfx_comp) == bytes(gfx)
    n_gfx = write_u32_inc(f"{inc}/chozo_hint_background.gfx.lz.inc", gfx_comp)

    tt_bytes = struct.pack("<1024H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt = write_u32_inc(f"{inc}/chozo_hint_background.tt.inc", tt_comp)
    print(f"  Wrote chozo_hint_background.gfx.lz.inc ({n_gfx} u32s) and .tt.inc ({n_tt} u32s)")


def pack_file_select():
    print("=== Packing File Select & Erase SRAM Chozo Background (256x192) ===")
    dat_fs = os.path.join(ROOT, "upstream/mzm/data/menus/file_select")
    inc_fs = os.path.join(ROOT, "upstream/mzm/include/extracted/data/menus/file_select")
    inc_es = os.path.join(ROOT, "upstream/mzm/include/extracted/data/menus/erase_sram")

    tt = list(struct.unpack("<1024H", decompress_lz77(open(f"{dat_fs}/chozo_background.tt", "rb").read())))
    gfx = bytearray(decompress_lz77(open(f"{dat_fs}/chozo_background.gfx.lz", "rb").read()))
    pal_all = load_pal(f"{dat_fs}/palette.pal")
    pal_banks = {b: pal_all[b * 16 : (b + 1) * 16] for b in range(len(pal_all) // 16)}
    bg0 = pal_all[0]

    used_banks = sorted(set((tt[r * 32 + c] >> 12) & 0xF for r in range(20) for c in range(30)))
    used_tids = set(tt[r * 32 + c] & 0x3FF for r in range(20) for c in range(30))
    free_slots = sorted(set(range(640)) - used_tids) + list(range(640, 704))
    print(f"  File Select: used banks={used_banks}, free slots={len(free_slots)} (40 internal + 64 appended)")

    img = Image.open(IMG_FILE_SELECT).convert("RGB").resize((256, 192), Image.LANCZOS)

    records = []
    for sy in range(24):
        for sx in range(32):
            if 1 <= sx <= 30 and 2 <= sy <= 21:
                continue
            tm_x = (sx - 1) % 32
            tm_y = (sy - 2) % 32
            rgb = extract_8x8_rgb(img, sx, sy)
            bank, indices, qrgb, _ = quantize_tile(rgb, pal_banks, used_banks, bg0)
            records.append(((tm_x, tm_y), bank, indices, qrgb))

    unique, mapping = cluster_tiles(records, len(free_slots))
    print(f"  File Select: {len(records)} margin tiles -> {len(unique)} unique new tiles")

    # Extend gfx to 704 tiles if needed
    max_slot_used = max(free_slots[: len(unique)])
    if (max_slot_used + 1) * 32 > len(gfx):
        gfx.extend(b"\x00" * ((max_slot_used + 1) * 32 - len(gfx)))

    for ui, (bank, indices, _) in enumerate(unique):
        tid = free_slots[ui]
        gfx[tid * 32 : (tid + 1) * 32] = tile_to_4bpp(indices)

    for (tm_x, tm_y), (ui, fb) in mapping.items():
        bank = unique[ui][0]
        tid = free_slots[ui]
        tt[tm_y * 32 + tm_x] = (bank << 12) | fb | tid

    gfx_comp = compress_lz77(bytes(gfx))
    assert decompress_lz77(gfx_comp) == bytes(gfx)
    n_gfx = write_u32_inc(f"{inc_fs}/chozo_background.gfx.lz.inc", gfx_comp)

    tt_bytes = struct.pack("<1024H", *tt)
    tt_comp = compress_lz77(tt_bytes)
    assert decompress_lz77(tt_comp) == tt_bytes
    n_tt_fs = write_u32_inc(f"{inc_fs}/chozo_background.tt.inc", tt_comp)
    n_tt_es = write_u32_inc(f"{inc_es}/background.tt.inc", tt_comp)
    print(f"  Wrote chozo_background.gfx.lz.inc ({n_gfx} u32s), file_select tt ({n_tt_fs}), erase_sram tt ({n_tt_es})")


def pack_title_screen():
    print("=== Packing Title Screen Starfield & Ground (256x392) ===")
    dat = os.path.join(ROOT, "upstream/mzm/data/menus/title_screen")
    inc = os.path.join(ROOT, "upstream/mzm/include/extracted/data/menus/title_screen")

    tt = list(struct.unpack("<2048H", decompress_lz77(open(f"{dat}/space_background.tt", "rb").read())))
    gfx_space = bytearray(decompress_lz77(open(f"{dat}/space_background.gfx.lz", "rb").read()))  # 800 tiles (0..799)
    gfx_decor = bytearray(decompress_lz77(open(f"{dat}/space_background_decoration.gfx.lz", "rb").read()))  # 224 tiles (800..1023)
    gfx_gnd = bytearray(decompress_lz77(open(f"{dat}/space_and_ground_background.gfx.lz", "rb").read()))  # 416 tiles (0..415 swapped)

    pal_all = load_pal(f"{dat}/palette.pal")
    pal_banks = {b: pal_all[b * 16 : (b + 1) * 16] for b in range(len(pal_all) // 16)}
    bg0 = pal_all[0]

    # Identify allowed banks for sky vs ground
    sky_banks = sorted(set((tt[r * 32 + c] >> 12) & 0xF for r in range(38) for c in range(30)))
    gnd_banks = sorted(set((tt[r * 32 + c] >> 12) & 0xF for r in range(38, 45) for c in range(30)))

    # Identify unused tile IDs across all 45x30 original tiles
    used_tids = set(tt[r * 32 + c] & 0x3FF for r in range(45) for c in range(30))
    unused_lo = sorted(t for t in range(416) if t not in used_tids)        # 26 slots (swapped sky <-> ground!)
    unused_hi = sorted(t for t in range(416, 1024) if t not in used_tids)  # 38 permanent slots
    print(f"  Title Screen: sky_banks={sky_banks}, gnd_banks={gnd_banks}, unused_lo={len(unused_lo)}, unused_hi={len(unused_hi)}")

    img = Image.open(IMG_TITLE).convert("RGB").resize((256, 392), Image.LANCZOS)
    # In img (256x392):
    #   sy = 0..1   -> tm rows 62..63 (top 16px sky, visible at VOFS=0 -> NDS VOFS=-16)
    #   sy = 2..46  -> tm rows 0..44  (original rows; cols 30..31 are sx=31 and sx=0!)
    #   sy = 47..48 -> tm rows 45..46 (bottom 16px ground, visible at VOFS=200 -> NDS VOFS=184)
    # Note:
    #   - Rows 62..63 and 0..24 are ONLY visible when sky tiles (<416) are loaded! -> can use unused_lo (sky)
    #   - Rows 25..38 are visible during BOTH sky & ground scroll! -> MUST use unused_hi (permanent >=416)
    #   - Rows 39..46 are ONLY visible when ground tiles (<416) are loaded! -> can use unused_lo (ground)!

    sky_top_recs = []    # uses unused_lo (26 slots) + some unused_hi if needed
    mid_recs = []        # MUST use unused_hi (permanent)
    gnd_bot_recs = []    # uses unused_lo (26 slots, in gfx_gnd!)

    for sy in range(49):
        tm_y = (sy - 2) % 64
        for sx in range(32):
            if 1 <= sx <= 30 and 2 <= sy <= 46:
                continue
            tm_x = (sx - 1) % 32
            rgb = extract_8x8_rgb(img, sx, sy)
            if sy <= 24:  # tm rows 62..63 and 0..22 (sky only; VOFS=200 starts at tm_y=23)
                bank, indices, qrgb, _ = quantize_tile(rgb, pal_banks, sky_banks, bg0)
                sky_top_recs.append(((tm_x, tm_y), bank, indices, qrgb))
            elif sy <= 40:  # tm rows 23..38 (visible in both sky & ground -> permanent >=416)
                bank, indices, qrgb, _ = quantize_tile(rgb, pal_banks, sky_banks, bg0)
                mid_recs.append(((tm_x, tm_y), bank, indices, qrgb))
            else:  # tm rows 39..46 (ground)
                bank, indices, qrgb, _ = quantize_tile(rgb, pal_banks, gnd_banks, bg0)
                gnd_bot_recs.append(((tm_x, tm_y), bank, indices, qrgb))

    # Budget:
    # - mid_recs: only 28 margin tiles (14 rows x 2 cols), fits in 20 permanent slots of unused_hi
    # - sky_top_recs: 114 margin tiles -> gets all 26 unused_lo + remaining 18 unused_hi = 44 slots!
    # - gnd_bot_recs: 76 margin tiles -> gets all 26 unused_lo (in gfx_gnd)!
    mid_slots = unused_hi[:20]
    sky_slots = unused_lo + unused_hi[20:]
    gnd_slots = unused_lo

    u_mid, m_mid = cluster_tiles(mid_recs, len(mid_slots))
    u_sky, m_sky = cluster_tiles(sky_top_recs, len(sky_slots))
    u_gnd, m_gnd = cluster_tiles(gnd_bot_recs, len(gnd_slots))
    print(f"  Title packed: sky={len(sky_top_recs)}->{len(u_sky)}/{len(sky_slots)}, mid={len(mid_recs)}->{len(u_mid)}/{len(mid_slots)}, gnd={len(gnd_bot_recs)}->{len(u_gnd)}/{len(gnd_slots)}")

    def write_title_tile(tid, data32, is_ground=False):
        if is_ground:
            assert tid < 416
            gfx_gnd[tid * 32 : (tid + 1) * 32] = data32
        elif tid < 800:
            gfx_space[tid * 32 : (tid + 1) * 32] = data32
        else:
            d_tid = tid - 800
            gfx_decor[d_tid * 32 : (d_tid + 1) * 32] = data32

    for ui, (bank, indices, _) in enumerate(u_mid):
        write_title_tile(mid_slots[ui], tile_to_4bpp(indices), is_ground=False)
    for (tm_x, tm_y), (ui, fb) in m_mid.items():
        tt[tm_y * 32 + tm_x] = (u_mid[ui][0] << 12) | fb | mid_slots[ui]

    for ui, (bank, indices, _) in enumerate(u_sky):
        write_title_tile(sky_slots[ui], tile_to_4bpp(indices), is_ground=False)
    for (tm_x, tm_y), (ui, fb) in m_sky.items():
        tt[tm_y * 32 + tm_x] = (u_sky[ui][0] << 12) | fb | sky_slots[ui]

    for ui, (bank, indices, _) in enumerate(u_gnd):
        write_title_tile(gnd_slots[ui], tile_to_4bpp(indices), is_ground=True)
    for (tm_x, tm_y), (ui, fb) in m_gnd.items():
        tt[tm_y * 32 + tm_x] = (u_gnd[ui][0] << 12) | fb | gnd_slots[ui]

    for fname, raw_buf in [
        ("space_background.gfx.lz.inc", bytes(gfx_space)),
        ("space_background_decoration.gfx.lz.inc", bytes(gfx_decor)),
        ("space_and_ground_background.gfx.lz.inc", bytes(gfx_gnd)),
        ("space_background.tt.inc", struct.pack("<2048H", *tt)),
    ]:
        comp = compress_lz77(raw_buf)
        assert decompress_lz77(comp) == raw_buf, f"Round-trip failed for {fname}"
        n = write_u32_inc(f"{inc}/{fname}", comp)
        print(f"  Wrote {fname}: {n} u32s ({len(comp)} bytes)")


def main():
    pack_chozo_hint()
    pack_file_select()
    pack_title_screen()


if __name__ == "__main__":
    main()
