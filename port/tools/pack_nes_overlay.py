#!/usr/bin/env python3
"""
Pack linked nes_emu_nds.elf loadable sections into a compact overlay binary
(nes_emu_nds.bin) for embedding in both mzm_nds.nds and mzm_dual.gba.

Header layout (little-endian):
  u32 magic        = 0x4F53454E ('NESO')
  u32 num_segs     = 6
  u32 entry_addr   = 0x06006558 (sub_06006558)
  u32 reserved     = 0
  struct { u32 vma; u32 size; u32 offset; } segs[6]
  <raw segment bytes, 4-byte aligned>
"""
import struct
import subprocess
import sys
import tempfile
import os

SECTIONS = [
    ".vram_text_1",
    ".iwram_text",
    ".vram_text_2",
    ".vram_text_3",
    ".vram_text_4",
    ".ewram_text",
]


def get_section_vmas(readelf_bin, elf_path):
    out = subprocess.check_output([readelf_bin, "-S", "-W", elf_path], text=True)
    vmas = {}
    for line in out.splitlines():
        parts = line.split()
        for i, p in enumerate(parts):
            if p in SECTIONS and i + 2 < len(parts):
                vmas[p] = int(parts[i + 2], 16)
                break
    return vmas


def get_symbol_addr(nm_bin, elf_path, sym_name):
    out = subprocess.check_output([nm_bin, elf_path], text=True)
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[2] == sym_name:
            return int(parts[0], 16)
    raise RuntimeError(f"Symbol {sym_name} not found in {elf_path}")


def main():
    if len(sys.argv) != 4:
        print(f"Usage: {sys.argv[0]} <toolchain-prefix> <input.elf> <output.bin>", file=sys.stderr)
        sys.exit(1)

    prefix, elf_path, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
    objcopy_bin = prefix + "objcopy"
    readelf_bin = prefix + "readelf"
    nm_bin = prefix + "nm"

    vmas = get_section_vmas(readelf_bin, elf_path)
    entry_addr = get_symbol_addr(nm_bin, elf_path, "sub_06006558")

    seg_blobs = []
    with tempfile.TemporaryDirectory() as tmpdir:
        for sec in SECTIONS:
            if sec not in vmas:
                raise RuntimeError(f"Section {sec} not found in {elf_path}")
            tmp_bin = os.path.join(tmpdir, sec.lstrip(".") + ".bin")
            subprocess.check_call([objcopy_bin, "-O", "binary", "-j", sec, elf_path, tmp_bin])
            with open(tmp_bin, "rb") as f:
                data = f.read()
            # Pad to 4 bytes
            if len(data) & 3:
                data += b"\x00" * (4 - (len(data) & 3))
            seg_blobs.append((vmas[sec], data))

    header_size = 16 + len(seg_blobs) * 12
    offset = header_size
    header = bytearray(struct.pack("<4I", 0x4F53454E, len(seg_blobs), entry_addr, 0))
    payload = bytearray()
    for vma, data in seg_blobs:
        header += struct.pack("<3I", vma, len(data), offset)
        payload += data
        offset += len(data)

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header)
        f.write(payload)

    print(f"Packed {out_path}: {len(header) + len(payload)} bytes ({len(seg_blobs)} segments, entry=0x{entry_addr:08X})")


if __name__ == "__main__":
    main()
