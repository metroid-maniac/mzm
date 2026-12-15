# Project Rules

## Pure GBA Build Byte-Identity (`mzm_gba.gba`)

- **All changes MUST keep the pure GBA build (`make gba` -> `mzm_gba.gba`) byte-identical** to the baseline GBA build (unless the user explicitly requests a change to the pure GBA build).
- Guard all NDS and dual-mode changes (code, data, struct layout changes that affect GBA codegen, options, SRAM extensions, etc.) behind `#if defined(NDS) || defined(DUAL_MODE)` (or `#ifdef NDS` / `#ifdef DUAL_MODE` as appropriate).
- For `struct Sram` additions, carve space from unused padding without shifting any existing field offsets or changing `sizeof(struct Sram)`.
- Before finishing any change, verify that `mzm_gba.gba` builds cleanly and its SHA-256 hash matches the pre-change `mzm_gba.gba` hash (current reference: `76cc81452452c895bad811dbb24854a5eb201549e137d99142de7f7982039c36`), and also verify `mzm_nds.nds` (`make mzm_nds.nds`) and `mzm_dual.gba` (`make dual`) build cleanly.

## 8 Megabyte Limit

- All three builds must not exceed 8 megabytes in size. That is, 8388608 or 0x00800000 bytes.