#!/usr/bin/env python3
"""
Export transparent-border placeholder PNGs and untouched original reference PNGs
into port/assets/viewport_256x192/ for manual pixel-art completion by the user:

  - title_screen_bg3_256x392.png     (256x392 RGBA, 240x360 centered at (8,16), transparent margins)
  - title_screen_bg3_orig_240x360.png (240x360 original reference)
  - file_select_chozo_256x192.png    (256x192 RGBA, 240x160 centered at (8,16), transparent margins)
  - file_select_chozo_orig_240x160.png (240x160 original reference)
  - chozo_hint_mural_256x192.png     (256x192 RGBA, 240x160 centered at (8,16), transparent margins)
  - chozo_hint_mural_orig_240x160.png (240x160 original reference)
"""

import os
import struct
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
OUT_DIR = os.path.join(ROOT, "port/assets/viewport_256x192")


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


def load_pal(path: str):
    raw = open(path, "rb").read()
    p16 = struct.unpack(f"<{len(raw) // 2}H", raw)
    return [((c & 0x1F) << 3, ((c >> 5) & 0x1F) << 3, ((c >> 10) & 0x1F) << 3, 255) for c in p16]


def render_region_rgba(tt, gfx, pal256, w_tiles, h_tiles, row_start=0):
    img = Image.new("RGBA", (w_tiles * 8, h_tiles * 8), pal256[0])
    for ty in range(h_tiles):
        for tx in range(w_tiles):
            e = tt[(row_start + ty) * 32 + tx]
            tid = e & 0x3FF
            hf = bool(e & 0x400)
            vf = bool(e & 0x800)
            pbank = (e >> 12) & 0xF
            if (tid + 1) * 32 > len(gfx):
                continue
            t = gfx[tid * 32 : (tid + 1) * 32]
            for py in range(8):
                sy = 7 - py if vf else py
                for px in range(8):
                    sx = 7 - px if hf else px
                    b = t[sy * 4 + sx // 2]
                    ci = (b >> 4) if (sx & 1) else (b & 0xF)
                    pidx = (pbank * 16 + ci) if ci != 0 else 0
                    img.putpixel((tx * 8 + px, ty * 8 + py), pal256[pidx])
    return img


def save_pair(orig_img: Image.Image, base_name: str):
    ow, oh = orig_img.size
    pw, ph = ow + 16, oh + 32
    orig_path = os.path.join(OUT_DIR, f"{base_name}_orig_{ow}x{oh}.png")
    orig_img.save(orig_path)

    placeholder = Image.new("RGBA", (pw, ph), (0, 0, 0, 0))
    placeholder.paste(orig_img, (8, 16))
    ph_path = os.path.join(OUT_DIR, f"{base_name}_{pw}x{ph}.png")
    placeholder.save(ph_path)
    print(f"Saved {os.path.relpath(ph_path, ROOT)} + {os.path.relpath(orig_path, ROOT)}")


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    dat = os.path.join(ROOT, "upstream/mzm/data/menus")

    # 1. Title Screen BG3 (240x360 -> 256x392)
    tt_ts = struct.unpack("<2048H", decompress_lz77(open(f"{dat}/title_screen/space_background.tt", "rb").read()))
    gfx_top = (
        decompress_lz77(open(f"{dat}/title_screen/space_background.gfx.lz", "rb").read())
        + decompress_lz77(open(f"{dat}/title_screen/space_background_decoration.gfx.lz", "rb").read())
    )
    gfx_gnd = decompress_lz77(open(f"{dat}/title_screen/space_and_ground_background.gfx.lz", "rb").read())
    gfx_bot = gfx_gnd + gfx_top[len(gfx_gnd) :]
    pal_ts = load_pal(f"{dat}/title_screen/palette.pal")
    img_ts = Image.new("RGBA", (240, 360), pal_ts[0x81])
    img_ts.paste(render_region_rgba(tt_ts, gfx_top, pal_ts, 30, 25, 0), (0, 0))
    img_ts.paste(render_region_rgba(tt_ts, gfx_bot, pal_ts, 30, 20, 25), (0, 200))
    save_pair(img_ts, "title_screen_bg3")

    # 2. File Select & Erase SRAM Chozo Background (240x160 -> 256x192)
    tt_fs = struct.unpack("<1024H", decompress_lz77(open(f"{dat}/file_select/chozo_background.tt", "rb").read()))
    gfx_fs = decompress_lz77(open(f"{dat}/file_select/chozo_background.gfx.lz", "rb").read())
    pal_fs = load_pal(f"{dat}/file_select/palette.pal")
    img_fs = render_region_rgba(tt_fs, gfx_fs, pal_fs, 30, 20, 0)
    save_pair(img_fs, "file_select_chozo")

    # 3. Chozo Statue Hint Mural (240x160 -> 256x192)
    tt_ch = struct.unpack("<1024H", decompress_lz77(open(f"{dat}/pause_screen/chozo_hint_background.tt", "rb").read()))
    gfx_ch = decompress_lz77(open(f"{dat}/pause_screen/chozo_hint_background.gfx.lz", "rb").read())
    pal_ch_raw = load_pal(f"{dat}/pause_screen/3fcef0.pal")
    pal_ch = [(0, 0, 0, 255)] * 256
    pal_ch[0] = pal_ch_raw[0]
    for i in range(16):
        pal_ch[0x50 + i] = pal_ch_raw[i]
    img_ch = render_region_rgba(tt_ch, gfx_ch, pal_ch, 30, 20, 0)
    save_pair(img_ch, "chozo_hint_mural")


if __name__ == "__main__":
    main()
