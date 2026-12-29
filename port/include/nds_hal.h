#ifndef NDS_HAL_H
#define NDS_HAL_H

#include "types.h"
#include <nds_vrom.h>

/* Virtual GBA RAM buffers allocated in NDS Main RAM */
extern u8 gNdsEwram[256 * 1024];
extern u8 gNdsIwram[32 * 1024];
extern u8 gNdsSram[32 * 1024];

/* Display centering offsets for 240x160 GBA inside 256x192 NDS (used by non-native modes) */
#define NDS_SCREEN_OFFSET_X 8
#define NDS_SCREEN_OFFSET_Y 16

/* Native NDS screen dimensions */
#define NDS_SCREEN_WIDTH  256
#define NDS_SCREEN_HEIGHT 192

/* Number of high-priority bitmap OAM sprites used to mask 256x192 -> centered 240x160 */
#define NDS_BORDER_OAM_COUNT        14u
#define NDS_CUSTOM_BORDER_OAM_COUNT 26u

/* Target 2D engine for HAL I/O, VRAM, PalRAM, and OAM translation */
#define NDS_ENGINE_MAIN 0
#define NDS_ENGINE_SUB  1

void nds_hal_set_engine(u8 engine);
u8 nds_hal_get_engine(void);

/* Per-screen GBA/Custom (240x160 masked) vs NDS (256x192 wide) viewport helpers */
u8 nds_hal_is_engine_gba(u8 engine);
u8 nds_hal_is_engine_custom(u8 engine);
u32 nds_border_oam_count(u8 engine);
u8 nds_hal_is_vram_d_claimed(void);
void nds_border_write_oam(vu16 *oamDst, u8 isSub, u8 hideGameSprites);
void nds_hal_refresh_border(u8 engine);
#if defined(NDS) && !defined(DUAL_MODE)
u8 nds_custom_border_is_loaded(u8 engine);
void nds_custom_border_render_sub_bg3(u16 *vramDst);
#endif
#ifdef DUAL_MODE
u8 nds_hal_is_current_engine_wide_impl(void);
static inline u8 nds_hal_is_current_engine_wide(void) { return IS_NDS() ? nds_hal_is_current_engine_wide_impl() : 0; }
#else
u8 nds_hal_is_current_engine_wide(void);
#endif
#define IS_NDS_WIDE() nds_hal_is_current_engine_wide()

/* Bottom (Sub) screen power/visibility control and Top (Main) screen pause dimming */
void nds_sub_screen_prepare_vram(void);
void nds_sub_screen_set_enabled(u8 enabled);
void nds_sub_screen_set_enabled_bg_only(u8 enabled);
void nds_sub_screen_set_enabled_immediate(u8 enabled);
void nds_sub_screen_enable_keep_dim(void);
void nds_sub_screen_enable_bg_only_keep_dim(void);
void nds_sub_screen_set_dim_immediate(u8 level);
void nds_sub_screen_queue_dim_vblank(u8 level);
void nds_sub_screen_queue_off_vblank(void);
u8 nds_sub_screen_get_dim(void);
u8 nds_sub_screen_is_enabled(void);
u8 nds_sub_screen_is_fading_out(void);
void nds_hal_claim_vram_d_for_title(void);
void nds_hal_release_vram_d_to_sub_sprite(void);
void nds_main_screen_set_dim(u8 level); /* 0 = normal, 1..16 = darker */
void nds_main_screen_set_dim_immediate(u8 level);
void nds_main_title_set_fade(u8 level); /* Custom-border-safe fade for dual-screen title/file-select */
void nds_main_screen_set_undim_scanline(u16 y); /* 0..191 = undim from scanline y downward, >=192 = disabled */

/* Returns 1 when current game mode uses native 256x192 viewport (no 8,16 offset) */
u8 nds_hal_is_native_viewport(void);

/* Dual-screen live map & seamless pause interface (nds_sub_map.c) */
void nds_sub_map_on_mode_change(u16 mainGameMode);
void nds_sub_map_init_live(void);
void nds_sub_map_update_live(void);
void nds_sub_map_vblank(void);
void nds_sub_map_invalidate(void);
#ifdef DUAL_MODE
void nds_sub_map_invalidate_vram_impl(void);
void nds_sub_map_mark_vram_loaded_impl(void);
u8 nds_sub_map_is_seamless_pause_impl(void);
static inline void nds_sub_map_invalidate_vram(void) { if (IS_NDS()) nds_sub_map_invalidate_vram_impl(); }
static inline void nds_sub_map_mark_vram_loaded(void) { if (IS_NDS()) nds_sub_map_mark_vram_loaded_impl(); }
static inline u8 nds_sub_map_is_seamless_pause(void) { return IS_NDS() ? nds_sub_map_is_seamless_pause_impl() : 0; }
#else
void nds_sub_map_invalidate_vram(void);
void nds_sub_map_mark_vram_loaded(void);
u8 nds_sub_map_is_seamless_pause(void);
#endif
void nds_sub_map_enter_pause(void);
void nds_sub_map_exit_pause(u8 prevPauseFlag);
void nds_sub_chozo_bg_show(void);
u8 nds_sub_chozo_bg_is_active(void);
void nds_sub_chozo_bg_mark_active(void);
void nds_sub_chozo_bg_clear_flag(void);
void nds_sub_map_sync_color_fading(u8 useSecondColorSet, u8 stage, u8 color);
void nds_upload_visor_top_32x24(const u16 *top2rows);
void nds_upload_visor_bg1_32x24(const u16 *src30x20, const u16 *top2rows);
void nds_upload_visor_bg2_32x24(const u16 *src30x20, u8 isWorldMap);
void PauseScreenLoadStaticSubVram(void);

/* Load 256x392 8bpp (4bpp-palette) Title Screen bitmap into VRAM_D+B for Mode 3 BG3 */
void nds_title_load_bg3_bitmap(void);
void nds_title_snapshot_to_vram_b(u32 scrollY);
void nds_title_load_settled_vram_b(u32 scrollY);
void nds_mode3_set_active(u8 active);
void nds_mode3_load_bg3_bitmap(const u32 *lzData, u32 height);
void nds_credits_load_wall_bitmap(void);
void nds_ending_load_image_bitmap(u8 endingNbr);
void nds_fusion_load_image_bitmap(u8 imageId);

void nds_hal_init(const char *romPath);
void nds_halt_vblank(void);

/* GBA I/O register translation layer (return val to match assignment expression semantics) */
u8 nds_io_write8(void *addr, u8 val);
u16 nds_io_write16(void *addr, u16 val);
u32 nds_io_write32(void *addr, u32 val);
u64 nds_io_write64(void *addr, u64 val);

u8 nds_io_read8(const void *addr);
u16 nds_io_read16(const void *addr);
u32 nds_io_read32(const void *addr);
u64 nds_io_read64(const void *addr);

/* GBA DMA / OAM / VRAM translation */
void nds_dma_set(u8 channel, const void *src, void *dst, u32 cnt);
void nds_oam_copy(const void *src, u32 byteLen);
#ifdef DUAL_MODE
void *nds_translate_vram_ptr_impl(void *ptr);
const void *nds_translate_vram_cptr_impl(const void *ptr);
static inline void *nds_translate_vram_ptr(void *ptr) { return IS_NDS() ? nds_translate_vram_ptr_impl(ptr) : ptr; }
static inline const void *nds_translate_vram_cptr(const void *ptr) { return IS_NDS() ? nds_translate_vram_cptr_impl(ptr) : ptr; }
#else
void *nds_translate_vram_ptr(void *ptr);
const void *nds_translate_vram_cptr(const void *ptr);
#endif
boolu8 nds_hdma_is_active(void);
void nds_hal_update_hblank_irq(void);

/* NDS Cartridge / DLDI Save Memory */
void nds_sram_init(const char *romPath, u8 useDldi);
void nds_sram_flush(u32 offset, u32 size);
unsigned int nds_sram_is_busy(void);

/* Cooperative main-thread audio catch-up for missed VBlanks during long I/O / room loads */
unsigned int nds_audio_pump(void);

/* NDS Y-button query (used for optional B=Jump / Y=Shoot in-game controls) */
#ifdef DUAL_MODE
u8 nds_hal_is_y_pressed_impl(void);
static inline u8 nds_hal_is_y_pressed(void) { return IS_NDS() ? nds_hal_is_y_pressed_impl() : 0; }
#else
u8 nds_hal_is_y_pressed(void);
#endif

#endif /* NDS_HAL_H */
