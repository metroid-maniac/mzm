#!/usr/bin/env python3
"""
Align an outpainted image from image-generator to the exact pixel grid of an
original GBA canvas, quantize each 8x8 margin tile to its optimal single 4bpp
palette bank (respecting strict GBA/NDS 4bpp per-tile palette limits),
composite the 100% untouched original center, and save 1x + 4x preview PNGs.
"""

import os
import sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, ROOT)
from port.tools.export_expansion_canvases import load_pal


def align_and_quantize_4bpp(
    gen_path: str,
    orig_path: str,
    out_path: str,
    pal_rel: str,
    allowed_banks: list,
    target_w: int,
    target_h: int,
    pad_l: int,
    pad_t: int,
    pal_offset: int = 0,
    preview_4x_path: str = None,
):
    orig = Image.open(orig_path).convert("RGB")
    ow, oh = orig.size
    orig_arr = np.array(orig, dtype=np.float32)

    gen = Image.open(gen_path).convert("RGB")
    gw, gh = gen.size
    gen_arr = np.array(gen, dtype=np.float32)

    # Coarse + fine alignment search against untouched interior
    best = (1e18, None)
    sx0, sy0 = gw / float(target_w), gh / float(target_h)
    for dsx in np.linspace(-0.03, 0.03, 7):
        for dsy in np.linspace(-0.03, 0.03, 7):
            sx, sy = sx0 + dsx, sy0 + dsy
            for ox in np.linspace(-5, 5, 11):
                for oy in np.linspace(-5, 5, 11):
                    xs_o = np.arange(8, ow - 8, 8)
                    ys_o = np.arange(8, oh - 8, 8)
                    xs_g = np.round((xs_o + pad_l + 0.5) * sx + ox).astype(int)
                    ys_g = np.round((ys_o + pad_t + 0.5) * sy + oy).astype(int)
                    if xs_g.min() < 0 or xs_g.max() >= gw or ys_g.min() < 0 or ys_g.max() >= gh:
                        continue
                    err = float(np.mean((gen_arr[np.ix_(ys_g, xs_g)] - orig_arr[np.ix_(ys_o, xs_o)]) ** 2))
                    if err < best[0]:
                        best = (err, (sx, sy, ox, oy))
    _, (bsx, bsy, box, boy) = best
    for dsx in np.linspace(-0.01, 0.01, 9):
        for dsy in np.linspace(-0.01, 0.01, 9):
            sx, sy = bsx + dsx, bsy + dsy
            for dx in np.linspace(-1.5, 1.5, 13):
                for dy in np.linspace(-1.5, 1.5, 13):
                    ox, oy = box + dx, boy + dy
                    xs_o = np.arange(4, ow - 4, 6)
                    ys_o = np.arange(4, oh - 4, 6)
                    xs_g = np.round((xs_o + pad_l + 0.5) * sx + ox).astype(int)
                    ys_g = np.round((ys_o + pad_t + 0.5) * sy + oy).astype(int)
                    if xs_g.min() < 0 or xs_g.max() >= gw or ys_g.min() < 0 or ys_g.max() >= gh:
                        continue
                    err = float(np.mean((gen_arr[np.ix_(ys_g, xs_g)] - orig_arr[np.ix_(ys_o, xs_o)]) ** 2))
                    if err < best[0]:
                        best = (err, (sx, sy, ox, oy))
    _, (sx, sy, ox, oy) = best
    print(f"Aligned {os.path.basename(gen_path)} ({gw}x{gh}) -> {target_w}x{target_h}: MSE={best[0]:.2f}, sx={sx:.4f}, sy={sy:.4f}, ox={ox:.1f}, oy={oy:.1f}")

    # Sample raw RGB at target resolution (median of inner 50% of each pixel block)
    sampled = np.zeros((target_h, target_w, 3), dtype=np.float32)
    for y in range(target_h):
        y0 = max(0, min(gh - 1, int(round((y + 0.25) * sy + oy))))
        y1 = max(y0 + 1, min(gh, int(round((y + 0.75) * sy + oy))))
        for x in range(target_w):
            x0 = max(0, min(gw - 1, int(round((x + 0.25) * sx + ox))))
            x1 = max(x0 + 1, min(gw, int(round((x + 0.75) * sx + ox))))
            sampled[y, x] = np.median(gen_arr[y0:y1, x0:x1].reshape(-1, 3), axis=0)

    # Load full 256-color palette and build per-bank 16-color arrays (index 0 = pal256[0])
    pal256 = [c[:3] for c in load_pal(pal_rel, pal_offset)]
    bank_pals = {}
    for b in allowed_banks:
        cols = [pal256[0]] + [pal256[b * 16 + i] for i in range(1, 16)]
        bank_pals[b] = np.array(cols, dtype=np.float32)

    # Quantize each 8x8 tile to the single best palette bank in allowed_banks
    out_rgb = np.zeros((target_h, target_w, 3), dtype=np.uint8)
    for ty in range(target_h // 8):
        for tx in range(target_w // 8):
            tile_f = sampled[ty * 8 : (ty + 1) * 8, tx * 8 : (tx + 1) * 8].reshape(64, 3)
            best_b = allowed_banks[0]
            best_err = 1e18
            best_q = None
            for b in allowed_banks:
                bp = bank_pals[b] # (16, 3)
                diff = tile_f[:, None, :] - bp[None, :, :] # (64, 16, 3)
                dists = 2.0 * diff[:, :, 0] ** 2 + 4.0 * diff[:, :, 1] ** 2 + 3.0 * diff[:, :, 2] ** 2
                idx = np.argmin(dists, axis=1)
                err = float(np.sum(dists[np.arange(64), idx]))
                if err < best_err:
                    best_err = err
                    best_b = b
                    best_q = bp[idx].astype(np.uint8)
            out_rgb[ty * 8 : (ty + 1) * 8, tx * 8 : (tx + 1) * 8] = best_q.reshape(8, 8, 3)

    # Composite 100% untouched original center
    out_rgb[pad_t : pad_t + oh, pad_l : pad_l + ow] = np.array(orig, dtype=np.uint8)

    out_img = Image.fromarray(out_rgb, mode="RGB")
    out_img.save(out_path)
    if preview_4x_path:
        out_img.resize((target_w * 4, target_h * 4), Image.NEAREST).save(preview_4x_path)
    return out_img
