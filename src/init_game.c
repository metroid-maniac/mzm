#include "init_game.h"

#include "callbacks.h"

#include "gba.h"
#include "io.h"
#include "soft_reset_input.h"
#include "types.h"
#include "menus/boot_debug.h"

#include "constants/game_state.h"
#include "structs/audio.h"
#include "structs/game_state.h"

void InitializeGame(void)
{
    WRITE_16(REG_DISPCNT, DCNT_BLANK);
    WRITE_16(REG_IME, FALSE);
    WRITE_16(REG_DISPSTAT, 0);

    DMA3_FILL_32(0, EWRAM_BASE, EWRAM_SIZE);
#ifdef DUAL_MODE
    {
        /* Clear only MZM's IWRAM globals, preserving dual-mode runtime state & NDS HAL .dtcm */
        extern u8 __iwram_lo_start[], __iwram_lo_end[];
        extern u8 __mzm_dtcm_start[], __mzm_dtcm_end[];
        DMA3_FILL_32(0, __iwram_lo_start, (u32)(__iwram_lo_end - __iwram_lo_start));
        DMA3_FILL_32(0, __mzm_dtcm_start, (u32)(__mzm_dtcm_end - __mzm_dtcm_start));
    }
#else
    DMA3_FILL_32(0, IWRAM_BASE, IWRAM_SIZE - 0x200);
#endif

    ClearGfxRam();
    LoadInterruptCode();
    CallbackSetVblank(SoftResetVBlankCallback);
    SramRead_All();
    InitializeAudio();
#ifdef BUGFIX
    SramRead_SoundMode();
#if defined(NDS) || defined(DUAL_MODE)
    SramRead_ControlScheme();
    SramRead_ScreenMode();
#endif
    FileSelectApplyStereo();
#endif // BUGFIX

    WRITE_16(REG_IE, IF_VBLANK | IF_DMA2 | IF_GAMEPAK);
    WRITE_16(REG_DISPSTAT, DSTAT_IF_VBLANK);
#if defined(NDS) || defined(DUAL_MODE)
    if (IS_NDS())
    {
        /* Match GBA 3-1 ROM waitstates on NDS (33.5 MHz = 2x GBA clock):
         * SRAM 18c, ROM N=8c (4 GBA cycles = 238 ns), S=4c (2 GBA cycles = 119 ns). */
        *(vu16 *)0x04000204u = (*(vu16 *)0x04000204u & (u16)~0x001Fu) | 0x0017u;
    }
    else
#endif
    {
        WRITE_16(REG_WAITCNT, WAIT_SRAM_4CYCLES | WAIT_BANK0_3CYCLES
            | WAIT_BANK0_SUBSEQUENT_1CYCLE
            | WAIT_BANK1_3CYCLES | WAIT_BANK1_SUBSEQUENT_1CYCLE
            | WAIT_BANK2_3CYCLES | WAIT_BANK2_SUBSEQUENT_1CYCLE
            | WAIT_GAMEPACK_CGB);
    }

    gSubGameMode1 = 0;
    gSubGameMode2 = 0;
    gDebugMode = FALSE;

    gButtonInput = KEY_NONE;
    gPreviousButtonInput = KEY_NONE;
    gChangedInput = KEY_NONE;
#if defined(NDS) || defined(DUAL_MODE)
    gNdsYButtonInput = 0;
    gNdsPreviousYButtonInput = 0;
    gNdsYChangedInput = 0;
#endif

    UpdateInput();

    if (gChangedInput == (KEY_L | KEY_R))
    {
        gMainGameMode = GM_ERASE_SRAM;
    }
    else
    {
#ifdef DEBUG
        BootDebugReadSram();
        gMainGameMode = gDebugMode ? GM_DEBUG_MENU : GM_SOFT_RESET;
#else // !DEBUG
        gMainGameMode = GM_SOFT_RESET;
#endif // DEBUG
    }

    gButtonInput = KEY_NONE;
    gPreviousButtonInput = KEY_NONE;
    gChangedInput = KEY_NONE;
#if defined(NDS) || defined(DUAL_MODE)
    gNdsYButtonInput = 0;
    gNdsPreviousYButtonInput = 0;
    gNdsYChangedInput = 0;
#endif

    gDisableSoftReset = FALSE;
#ifndef BUGFIX
    gStereoFlag = FALSE;
#endif // !BUGFIX

    WRITE_16(REG_IF, USHORT_MAX);
    WRITE_16(REG_IME, TRUE);
}
