# Metroid: Zero Mission NDS — 256×192 Viewport Conversion

## Creative Decisions & Principles

Recorded from user direction on **2026-12-02**:

1. **Centering Rule (Universal):** In all cases (gameplay, menus, title screen, intro, cutscenes, escapes, credits, galleries), the original `240×160` GBA image remains **centered** inside the `256×192` NDS viewport (`+8px` left/right, `+16px` top/bottom).
2. **Tilemap Extension:** Rather than letterboxing with black bars, extend tilemaps as necessary to fill the newly visible `8px` left/right (1 tile each side) and `16px` top/bottom (2 tiles each side) regions.
3. **New Tile Generation:** Generate new tiles if necessary where existing tilesets do not provide suitable border/edge artwork. All new background artwork remains constrained to the original **4bpp (16-color per bank) palettes** for visual consistency with the original art.
4. **NDS Extended BG Mode:** When GBA 4bpp tile-count limits cause scrolling/tile-swapping glitches (e.g., Title Screen BG3), switching to a native NDS Extended BG mode (such as Mode 3 8bpp bitmap using the original 4bpp palette indices) is approved.
5. **External PNG Workflow:** Store newly exposed border artwork as RGBA placeholder PNGs in `port/assets/viewport_256x192/` with the original GBA asset centered and newly exposed borders left fully transparent (`alpha = 0`) for manual completion by the user, with the untouched original PNG saved alongside (`*_orig_*.png`) as reference. Pack edited PNGs via `python3 port/tools/pack_menu_pngs.py && make`.
6. **Asset Record:** Maintain a complete, itemized log of all extended tilemaps and newly generated tiles in this document.

---

## Conversion Status by Game Mode

| Mode | Handler | Status | Notes |
|---|---|---|---|
| `GM_INGAME` / `GM_DEMO` | `InGameHandler` | Completed (Phase 1) | Native 256×192 gameplay viewport, centered 240×160 framing, widened streaming, decoupled 15×10 minimap math, 192-line HDMA, extended 3 BG3 maps |
| `GM_SOFT_RESET` (EU Language Select) | `SoftResetHandler` | Completed (Phase 2) | Extended `language_select/background.tt.inc` with solid black border |
| `GM_INTRO` | `IntroHandler` | Pending | Extend `view_of_zebes.tt` (vert), `mother_brain.tt` (horiz), text bar |
| `GM_TITLE` | `TitleScreenHandler` | Completed (Phase 2) | NDS Mode 3 `256×512` 8bpp bitmap BG3 in `VRAM_C` (4bpp-palette-exact from `port/assets/viewport_256x192/title_screen_bg3_256x392.png`); zero tile swapping |
| `GM_FILE_SELECT` | `FileSelectMenuHandler` | Completed (Phase 2) | Extended `file_select/chozo_background.tt.inc` & cleared off-screen staging rows 20–31 in VRAM |
| `GM_MAP_SCREEN` | `PauseScreenHandler` | Completed (Phase 2) | Extended `world_map_overlay.tt.inc` & filled/cleared VRAM margins on Map, Status, and Easy Sleep |
| `GM_GAMEOVER` | `GameOverHandler` | Completed (Phase 2) | Extended `game_over/background.tt.inc` rows 20–31 with pure black space tile |
| `GM_ERASE_SRAM` | `EraseSramHandler` | Completed (Phase 2) | Extended `erase_sram/background.tt.inc` Chozo wall margins |
| `GM_CHOZODIA_ESCAPE` | `ChozodiaEscapeHandler` | Pending | Extend 192-line HBlank shockwave & tilemaps |
| `GM_TOURIAN_ESCAPE` | `TourianEscapeHandler` | Pending | Extend cockpit/sky tilemaps & WIN0 ranges |
| `GM_CUTSCENE` (12 cutscenes) | `CutsceneHandler` | Pending | Extend tilemaps / generate border tiles per cutscene |
| `GM_CREDITS` / `GM_GALLERY` | `CreditsHandler` / `GalleryHandler` | Pending | Extend posing/credits/gallery borders |
| `GM_FUSION_GALLERY` | `FusionGalleryHandler` | Pending | Extend 240×416 gallery images to 256px width |

---

## Log of New & Extended Assets

All tilemaps extended and new tiles generated for the `256×192` viewport are recorded below.

| Date | Area / Mode | File(s) | Change Type | Description |
|---|---|---|---|---|
| 2026-12-02 | Gameplay (`GM_INGAME` — Chozodia Ruins Test) | `include/extracted/data/rooms/chozodia/5_bg3.rle.inc` | Tilemap Extended | Filled unpopulated `0x03FF` border rows (20–31) and cols (30–31) with `0xE344` matching the existing solid background fill in rows 0–1 and 18–19 (generated via `port/tools/extend_bg3.py`). |
| 2026-12-02 | Gameplay (`GM_INGAME` — Crateria) | `include/extracted/data/rooms/crateria/crateria_bg3_4.gfx.inc` | Tilemap Extended | Extended unpopulated `0x03FF` rows (20–31) by continuing the exact 8-row repeating ruins/pillar pattern (rows 12–15 into 20–23, rows 0–7 into 24–31 with palette 9 on rows 28–31 to blend into row 0; generated via `port/tools/extend_bg3.py`). |
| 2026-12-02 | Gameplay (`GM_INGAME` — Save Rooms) | `include/extracted/data/rooms/save_room_bg3.rle.inc` | Tilemap Extended | Replaced wrong-palette (`0x025F`) tiles in cols 30–31 with the palette `0xF` checkerboard pattern (`0xF25F`/`0xF3D7`) matching cols 0–1 (generated via `port/tools/extend_bg3.py`). |
| 2026-12-02 | Gameplay (`GM_INGAME` — Dialogues / Message Banner) | `src/data/sprites/message_banner.c` | OAM Extended | Extended all full-width 1-line and 2-line message banner frames (`-120..+120` → `-128..+128`, 256px) using existing solid banner tile `0x21d` and moving rounded edge caps outward by 8px while keeping text centered. |
| 2026-12-02 | Gameplay (`GM_INGAME` — Area / Save / Map Banners) | `src/data/sprites/area_banner.c` | OAM Extended | Extended all full-width middle and bottom area banner frames (`-120..+120` → `-128..+128`, 256px) using existing solid banner tile `0x21f` and moving edge caps outward by 8px. |
| 2026-12-02 | Gameplay (`GM_INGAME` — Save Stations) | `src/data/sprites/save_platform.c`, `src/data/sprites/save_platform_chozodia.c`, `include/extracted/data/sprites/save_platform.gfx.lz.inc`, `include/extracted/data/sprites/save_platform_chozodia.gfx.lz.inc` | New Tiles Generated + OAM Extended | Generated 8 new phase-1 lower-column tiles in unused placeholder slots of each sprite sheet (`0x98..0x9b, 0xb8..0xbb` standard; `0x86..0x89, 0xa6..0xa9` Chozodia) via `port/tools/extend_save_platform_gfx.py`, keeping the bevelled outer green strut (`cols 0..8`) and center shaft (`cols 16..31`) static while scrolling the inner ribbed hose (`cols 9..15`) by +1px to match pedestal frames `0x248`/`0x24c` (and using `0x28e` for `0x208`/`0x20c` frames). Extended all 11 standard and 14 Chozodia save platform frames downward by 16px, and extended all 7 standard `Top*` frames upward by 32px (`0x28e` at `y-32`). |
| 2026-12-02 | Menu (`GM_SOFT_RESET` — EU Language Select) | `include/extracted/data/menus/language_select/background.tt.inc` | Tilemap Extended | Replaced unpopulated `0x03FF` border tiles (cols 30–31, rows 20–31) with the solid black background tile via `port/tools/extend_menus.py`. |
| 2026-12-02 | Menu (`GM_TITLE` — Title Screen) | `port/assets/viewport_256x192/title_screen_bg3_256x392.png` (+ `title_screen_bg3_orig_240x360.png`), `port/src/nds_title_bg.c`, `port/include/nds_title_bg_data.inc` | Transparent Placeholder PNG + NDS Mode 3 Bitmap | Transparent-border `256×392` RGBA placeholder PNG (original `240×360` centered at `(8,16)`) packed into an LZ77 `.vrom` 8bpp bitmap for NDS Mode 3 `512×512` BG3 (`VRAM_D + VRAM_B`, `0x06020000`, `BG3CNT = 0xE883`) via `port/tools/pack_menu_pngs.py`. Eliminates tile limits and mid-scroll tile swapping; ready for manual border art completion. |
| 2026-12-02 | Menu (`GM_GAMEOVER` — Game Over) | `include/extracted/data/menus/game_over/background.tt.inc` | Tilemap Extended | Filled unpopulated rows 20–31 with the pure black space tile (`r10, c15`) via `port/tools/extend_menus.py`. |
| 2026-12-02 | Menu (`GM_FILE_SELECT` & `GM_ERASE_SRAM`) | `port/assets/viewport_256x192/file_select_chozo_256x192.png` (+ `file_select_chozo_orig_240x160.png`), `include/extracted/data/menus/file_select/chozo_background.gfx.lz.inc`, `file_select/chozo_background.tt.inc`, `erase_sram/background.tt.inc` | Transparent Placeholder PNG + Tilemap | Transparent-border `256×192` RGBA placeholder PNG (original `240×160` centered at `(8,16)`) packed via `port/tools/pack_menu_pngs.py` (up to 104 free 4bpp tile slots); ready for manual border art completion. |
| 2026-12-02 | Menu (`GM_MAP_SCREEN` — Chozo Statue Hint Mural) | `port/assets/viewport_256x192/chozo_hint_mural_256x192.png` (+ `chozo_hint_mural_orig_240x160.png`), `include/extracted/data/menus/pause_screen/chozo_hint_background.gfx.lz.inc`, `chozo_hint_background.tt.inc` | Transparent Placeholder PNG + Tilemap | Transparent-border `256×192` RGBA placeholder PNG (original `240×160` centered at `(8,16)`) packed via `port/tools/pack_menu_pngs.py` (384 free 4bpp tile slots at `640..1023`, eliminating garbage out-of-bounds tiles); ready for manual border art completion. |
| 2026-12-02 | Menu (`GM_MAP_SCREEN` — World Map Overlay) | `include/extracted/data/menus/pause_screen/world_map_overlay.tt.inc` | Tilemap Extended | Filled unpopulated cols 30–31 and rows 20–31 with solid frame tile `0x90D0` via `port/tools/extend_menus.py`. |
| 2026-12-06 | Gameplay (`GM_INGAME` — Norfair BG3) | `include/extracted/data/rooms/norfair/norfair_bg3_{5,6,7}.gfx.inc`, `src/data/rooms/norfair/bg3.c`, `include/data/rooms/norfair_rooms_data.h` | Tilemap Extended | Extended `norfair_bg3_5` rows 27–31 (from `norfair_bg3_6` rows 32–36) and `norfair_bg3_6` rows 59–63 & 0–1 (from rows 2–8 shifted right by 1) to continue the repeating 7-row red pillar tiers above row 0 and eliminate top-of-screen lava wrap; cleared `norfair_bg3_7` rows 20–31 to solid black `0x82E9` to remove cut-off bubble clusters (via `port/tools/extend_bg3.py`). |
| 2026-12-06 | Gameplay (`GM_INGAME` — Norfair Room BG1) | `include/extracted/data/rooms/norfair/norfair_*_bg1.gfx.inc` (26 rooms), `src/data/rooms/norfair/*.c`, `include/data/rooms/norfair_rooms_data.h` | Tilemap Extended | Extended top (`y=1`) and bottom (`y=h-2`) `0x005F` border rows across 26 Norfair rooms (tilesets 13, 14, 16, 19) using existing ceiling/floor rock, golden brick, bubble-vine, pipe, and support-column metatiles so room art no longer terminates abruptly at the original GBA 240×160 margins (via `port/tools/extend_norfair_rooms.py`). |
| 2026-12-14 | Gameplay (`GM_INGAME` — Full-Game BG3) | `port/include/extracted/data/rooms/chozodia/chozodia_bg3_{9,10}.gfx.inc`, `crateria/crateria_bg3_{0,2}.gfx.inc`, `brinstar/map_room.rle.inc`, `src/data/rooms/{chozodia,crateria}/bg3.c`, `src/data/tilesets/tilesets_set1.c`, corresponding headers | Tilemap Extended | Eliminated sky-top ground wrap in `chozodia_bg3_10` (rows 30–31 → `0xC303`), `crateria_bg3_0` (rows 62–63 → `0x72D7`), and `chozodia_bg3_9` (rows 62–63 → `0xB2D7`); extended `crateria_bg3_2` floor row 19 into rows 20–21; replaced 424 unpopulated `0x03FF` border tiles in `map_room.rle` with `0xF344` (via `port/tools/extend_bg3.py`). |
| 2026-12-14 | Gameplay (`GM_INGAME` — All 7 Areas Room BG1/BG2) | `port/include/extracted/data/rooms/<area>/*_bg{1,2}.gfx.inc` (156 rooms across Brinstar, Kraid, Norfair, Ridley, Tourian, Crateria, Chozodia), `src/data/rooms/<area>/*.c`, `include/data/rooms/<area>_rooms_data.h` | Tilemap Extended | Full-game audit of all 315 rooms; extended 3,208 BG1 and 43 BG2 border tiles (outer borders and interior scroll lock borders, including Mother Brain's room ceiling/floor girders) outside the original 240×160 GBA viewport using existing tileset metatiles while strictly preserving every tile inside the original GBA viewport (via `port/tools/extend_rooms.py`). |
