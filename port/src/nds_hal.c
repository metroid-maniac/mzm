#include <nds.h>
#include <stdio.h>
#include <string.h>

/* Virtual GBA RAM buffers allocated in NDS Main RAM (gNdsIwram is placed by linker script) */
u8 gNdsEwram[256 * 1024] __attribute__((aligned(4)));
u8 gNdsSram[32 * 1024]   __attribute__((aligned(4)));

#define NDS_SCREEN_OFFSET_X 8
#define NDS_SCREEN_OFFSET_Y 16

/* Upstream MZM interrupt callbacks */
extern void CallbackCallVblank(void);
extern void CallbackCallHblank(void);
extern void CallbackCallVcount(void);

/* HBlank DMA hook in nds_dma.c */
extern void nds_hdma_vblank_reset(void);
extern void nds_hdma_hblank_step(u16 gba_line);
extern u8 nds_hdma_is_active(void);

void nds_hal_update_hblank_irq(void);

/* VROM, SRAM & Audio hooks */
extern u8 nds_vrom_init(const char *romPath);
extern unsigned int nds_vrom_get_debug_off(void);
extern unsigned int nds_vrom_get_debug_f0(void);
extern unsigned int nds_vrom_get_debug_f1(void);
extern unsigned int nds_vrom_is_dldi(void);
extern void nds_sram_init(const char *romPath, u8 useDldi);
extern void nds_sram_flush_pending(void);
extern int nds_sram_get_type(void);
extern unsigned int nds_sram_get_size(void);
extern unsigned int nds_sram_is_dldi(void);
extern void nds_audio_vblank_tick(void);
extern unsigned int nds_audio_pump(void);
extern unsigned int nds_audio_get_pump_count(void);
extern unsigned int nds_audio_get_max_lag(void);
extern void nds_audio_psg_write(u32 regAddr, u16 val, u8 is8Bit);

/* Shadowed GBA I/O registers (placed in DTCM for zero-wait-state HBlank/VBlank/IO access) */
static u16 sGbaDispcnt __attribute__((section(".dtcm"))) = 0;
static u16 sGbaDispstat __attribute__((section(".dtcm"))) = 0;
static u16 sGbaIe __attribute__((section(".dtcm"))) = 0;
static u16 sGbaIf __attribute__((section(".dtcm"))) = 0;
static u16 sGbaIme __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWaitcnt __attribute__((section(".dtcm"))) = 0;
static u16 sGbaBgHofs[4] __attribute__((section(".dtcm"))) = {0, 0, 0, 0};
static u16 sGbaBgVofs[4] __attribute__((section(".dtcm"))) = {0, 0, 0, 0};
static u16 sGbaWin0H __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWin1H __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWin0V __attribute__((section(".dtcm"))) = 0;
static u16 sGbaWin1V __attribute__((section(".dtcm"))) = 0;

volatile u8 gNdsInIrq __attribute__((section(".dtcm"))) = 0;
volatile u8 gNdsInVblankWait __attribute__((section(".dtcm"))) = 0;

static void __attribute__((section(".itcm"))) nds_vblank_isr(void)
{
    gNdsInIrq = 1;
    nds_hdma_vblank_reset();
    nds_audio_vblank_tick();

    if (sGbaIme && (sGbaIe & 0x0001u))
    {
        CallbackCallVblank();
    }
    gNdsInIrq = 0;
}

static void __attribute__((section(".itcm"))) nds_hblank_isr(void)
{
    u16 vcount = *(vu16 *)0x04000006;

    gNdsInIrq = 1;
    /* HBlank DMA0 loads the next scanline's value: NDS vcount 15..174 sets up GBA lines 0..159 (NDS 16..175) */
    if (vcount >= (NDS_SCREEN_OFFSET_Y - 1) && vcount < (NDS_SCREEN_OFFSET_Y - 1 + 160))
    {
        nds_hdma_hblank_step((u16)(vcount - (NDS_SCREEN_OFFSET_Y - 1)));
    }

    if (vcount >= NDS_SCREEN_OFFSET_Y && vcount < (NDS_SCREEN_OFFSET_Y + 160))
    {
        if (sGbaIme && (sGbaDispstat & (1u << 4)) && (sGbaIe & 0x0002u))
        {
            CallbackCallHblank();
        }
    }
    gNdsInIrq = 0;
}

void nds_hal_update_hblank_irq(void)
{
    if (nds_hdma_is_active() || ((sGbaDispstat & (1u << 4)) && (sGbaIe & 0x0002u)))
        irqEnable(IRQ_HBLANK);
    else
        irqDisable(IRQ_HBLANK);
}

/* Upstream MZM state for bottom-screen debug display */
extern u16 gMainGameMode;
extern u8 gSubGameMode1;
extern u16 gFrameCounter16Bit;

static u32 sNdsFrameCount __attribute__((section(".dtcm"))) = 0;

void nds_hal_init(const char *romPath)
{
    defaultExceptionHandler();

    /* Put Main 2D engine on Top screen, Sub engine on Bottom screen */
    lcdMainOnTop();

    /* Initialize bottom screen debug console (will be replaced by minimap/HUD later) */
    consoleDemoInit();
    iprintf("Metroid: Zero Mission NDS\n");
    iprintf("Setting bus owners...\n");
    sysSetBusOwners(true, true);

    /* Map VRAM_A (128 KB) to Main BG at 0x06000000, VRAM_B (128 KB) to Main OBJ at 0x06400000 */
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankB(VRAM_B_MAIN_SPRITE);

    /* Clear Main BG & OBJ VRAM, Palettes, OAM */
    memset((void *)0x06000000, 0, 0x10000);
    memset((void *)0x06400000, 0, 0x8000);
    memset((void *)0x05000000, 0, 0x400);
    memset((void *)0x07000000, 0, 0x400);

    /* Start with Main Engine blanked in 2D mode, normal brightness */
    *(vu32 *)0x04000000 = (1u << 16) | (1u << 7);
    *(vu16 *)0x0400006C = 0; /* Main Engine REG_MASTER_BRIGHT = 0 */

    /* Initialize NitroFS VROM (Slot-1 primary, automatic DLDI fallback on flashcarts) */
    iprintf("Initializing NitroFS VROM...\n");
    if (nds_vrom_init(romPath))
        iprintf("NitroFS VROM ready (%s)!\n", nds_vrom_is_dldi() ? "DLDI" : "Slot-1");
    else
        iprintf("WARN: VROM fail %X:%X/%X\n",
            nds_vrom_get_debug_off(), nds_vrom_get_debug_f0(), nds_vrom_get_debug_f1());

    /* Initialize Save Memory (Cartridge Flash/EEPROM on emulators, DLDI .sav on flashcarts) */
    iprintf("Initializing SRAM...\n");
    nds_sram_init(romPath, (u8)nds_vrom_is_dldi());
    if (nds_sram_is_dldi())
        iprintf("SRAM: DLDI (32 KB)\n");
    else
        iprintf("SRAM: Type %d (%u KB)\n", nds_sram_get_type(), nds_sram_get_size() / 1024u);
    iprintf("Booting MZM...\n");

    /* Install VBlank & HBlank handlers via libnds */
    irqSet(IRQ_VBLANK, nds_vblank_isr);
    irqSet(IRQ_HBLANK, nds_hblank_isr);
    irqEnable(IRQ_VBLANK);
}

void nds_halt_vblank(void)
{
    nds_audio_pump();
    nds_sram_flush_pending();
    nds_audio_pump();
    gNdsInVblankWait = 1;
    swiWaitForVBlank();
    gNdsInVblankWait = 0;
    sNdsFrameCount++;
    if ((sNdsFrameCount & 15u) == 0)
    {
        iprintf("\x1b[8;0HMode:%2u Sub1:%2u Frm:%5u\nDISPCNT:%04X IE:%04X IME:%u\nAudPmp:%5u MaxLag:%2u",
            (unsigned)gMainGameMode, (unsigned)gSubGameMode1,
            (unsigned)gFrameCounter16Bit, (unsigned)sGbaDispcnt,
            (unsigned)sGbaIe, (unsigned)sGbaIme,
            nds_audio_get_pump_count(), nds_audio_get_max_lag());
    }
}

void * __attribute__((section(".itcm"))) nds_translate_vram_ptr(void *ptr)
{
    u32 addr = (u32)ptr;
    if (addr >= 0x06010000u && addr < 0x06018000u)
        return (void *)(0x06400000u + (addr - 0x06010000u));
    return ptr;
}

const void * __attribute__((section(".itcm"))) nds_translate_vram_cptr(const void *ptr)
{
    u32 addr = (u32)ptr;
    if (addr >= 0x06010000u && addr < 0x06018000u)
        return (const void *)(0x06400000u + (addr - 0x06010000u));
    return ptr;
}

static u16 __attribute__((section(".itcm"))) offset_win_h(u16 val)
{
    if (val == 0)
        return 0;
    u32 left = ((val >> 8) & 0xFFu) + NDS_SCREEN_OFFSET_X;
    u32 right = val & 0xFFu;
    if (left > 255u)
        left = 255u;
    if (right == 0)
        right = 240u + NDS_SCREEN_OFFSET_X;
    else
    {
        right += NDS_SCREEN_OFFSET_X;
        if (right > 255u)
            right = 255u;
    }
    return (u16)((left << 8) | right);
}

static u16 __attribute__((section(".itcm"))) offset_win_v(u16 val)
{
    if (val == 0)
        return 0;
    u32 top = ((val >> 8) & 0xFFu) + NDS_SCREEN_OFFSET_Y;
    u32 bottom = (val & 0xFFu) + NDS_SCREEN_OFFSET_Y;
    if (top > 192) top = 192;
    if (bottom > 192) bottom = 192;
    return (u16)((top << 8) | bottom);
}

u16 __attribute__((section(".itcm"))) nds_io_write16(void *addr, u16 val)
{
    u32 a = (u32)addr;

    if (a < 0x04000000u || a >= 0x04000400u)
    {
        *(vu16 *)nds_translate_vram_ptr(addr) = val;
        return val;
    }

    switch (a)
    {
        case 0x04000000u: /* REG_DISPCNT */
        {
            sGbaDispcnt = val;
            u32 nds_cnt = ((u32)val & 0xFF87u) | (1u << 16);
            if (val & (1u << 6)) /* GBA DCNT_OBJ_1D -> NDS DISPLAY_SPR_1D (bit 4) */
                nds_cnt |= (1u << 4);
            *(vu32 *)0x04000000u = nds_cnt;
            break;
        }
        case 0x04000004u: /* REG_DISPSTAT */
            sGbaDispstat = val;
            nds_hal_update_hblank_irq();
            break;

        case 0x04000010u: sGbaBgHofs[0] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_X); break;
        case 0x04000012u: sGbaBgVofs[0] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_Y); break;
        case 0x04000014u: sGbaBgHofs[1] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_X); break;
        case 0x04000016u: sGbaBgVofs[1] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_Y); break;
        case 0x04000018u: sGbaBgHofs[2] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_X); break;
        case 0x0400001Au: sGbaBgVofs[2] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_Y); break;
        case 0x0400001Cu: sGbaBgHofs[3] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_X); break;
        case 0x0400001Eu: sGbaBgVofs[3] = val; *(vu16 *)a = (u16)(val - NDS_SCREEN_OFFSET_Y); break;

        case 0x04000040u: sGbaWin0H = val; *(vu16 *)a = offset_win_h(val); break;
        case 0x04000042u: sGbaWin1H = val; *(vu16 *)a = offset_win_h(val); break;
        case 0x04000044u: sGbaWin0V = val; *(vu16 *)a = offset_win_v(val); break;
        case 0x04000046u: sGbaWin1V = val; *(vu16 *)a = offset_win_v(val); break;

        case 0x04000200u: /* REG_IE */
            sGbaIe = val;
            nds_hal_update_hblank_irq();
            break;
        case 0x04000202u: /* REG_IF */
            sGbaIf &= (u16)~val;
            break;
        case 0x04000204u: /* REG_WAITCNT */
            sGbaWaitcnt = val;
            break;
        case 0x04000208u: /* REG_IME */
            sGbaIme = val & 1u;
            break;

        default:
            /* Pass through BGxCNT, BG2 affine, WININ/WINOUT, MOSAIC, BLDCNT/BLDALPHA/BLDY */
            if (a <= 0x04000056u)
            {
                *(vu16 *)a = val;
            }
            else if (a >= 0x04000060u && a <= 0x04000084u)
            {
                nds_audio_psg_write(a, val, 0);
            }
            /* Ignore other GBA-only DMA/timer/SIO registers to protect NDS hardware */
            break;
    }

    return val;
}

u8 __attribute__((section(".itcm"))) nds_io_write8(void *addr, u8 val)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
    {
        *(vu8 *)nds_translate_vram_ptr(addr) = val;
        return val;
    }

    if (a <= 0x04000056u)
    {
        if (a == 0x04000000u)
            nds_io_write16((void *)0x04000000u, (sGbaDispcnt & 0xFF00u) | val);
        else if (a == 0x04000001u)
            nds_io_write16((void *)0x04000000u, (sGbaDispcnt & 0x00FFu) | ((u16)val << 8));
        else
            *(vu8 *)a = val;
    }
    else if (a >= 0x04000060u && a <= 0x04000084u)
    {
        nds_audio_psg_write(a, val, 1);
    }

    return val;
}

u32 __attribute__((section(".itcm"))) nds_io_write32(void *addr, u32 val)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
    {
        *(vu32 *)nds_translate_vram_ptr(addr) = val;
        return val;
    }

    nds_io_write16(addr, (u16)(val & 0xFFFFu));
    nds_io_write16((u8 *)addr + 2, (u16)(val >> 16));
    return val;
}

u64 __attribute__((section(".itcm"))) nds_io_write64(void *addr, u64 val)
{
    *(vu64 *)nds_translate_vram_ptr(addr) = val;
    return val;
}

u16 __attribute__((section(".itcm"))) nds_io_read16(const void *addr)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
        return *(const vu16 *)nds_translate_vram_cptr(addr);

    switch (a)
    {
        case 0x04000000u: return sGbaDispcnt;
        case 0x04000004u: return (sGbaDispstat & 0xFFF8u) | (*(vu16 *)0x04000004u & 0x0007u);
        case 0x04000006u:
        {
            if (!gNdsInIrq)
                nds_audio_pump();
            u16 v = *(vu16 *)0x04000006u;
            return (v < NDS_SCREEN_OFFSET_Y) ? 0 : (u16)(v - NDS_SCREEN_OFFSET_Y);
        }
        case 0x04000130u: /* REG_KEYINPUT: exact 1:1 match (active-low) */
        {
            u16 keys = *(vu16 *)0x04000130u;
#ifdef NDS_AUTOTEST
            /* Automated input script to navigate Language -> Intro -> Title -> File Select -> New Game */
            if (sNdsFrameCount > 30 && (sNdsFrameCount % 45u) < 4u)
                keys &= ~(1u << 0); /* KEY_A */
            else if (sNdsFrameCount > 90 && (sNdsFrameCount % 60u) < 4u)
                keys &= ~(1u << 3); /* KEY_START */
#endif
            return keys;
        }
        case 0x04000200u: return sGbaIe;
        case 0x04000202u: return sGbaIf;
        case 0x04000204u: return sGbaWaitcnt;
        case 0x04000208u: return sGbaIme;
        default:
            if (a <= 0x04000056u)
                return *(vu16 *)a;
            return 0;
    }
}

u8 __attribute__((section(".itcm"))) nds_io_read8(const void *addr)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
        return *(const vu8 *)nds_translate_vram_cptr(addr);

    if (a == 0x04000006u)
        return (u8)nds_io_read16(addr);

    if (a <= 0x04000056u)
        return *(vu8 *)a;
    return 0;
}

u32 __attribute__((section(".itcm"))) nds_io_read32(const void *addr)
{
    u32 a = (u32)addr;
    if (a < 0x04000000u || a >= 0x04000400u)
        return *(const vu32 *)nds_translate_vram_cptr(addr);

    return (u32)nds_io_read16(addr) | ((u32)nds_io_read16((const u8 *)addr + 2) << 16);
}

u64 __attribute__((section(".itcm"))) nds_io_read64(const void *addr)
{
    return *(const vu64 *)nds_translate_vram_cptr(addr);
}
