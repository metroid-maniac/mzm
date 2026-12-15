#include "soft_reset_input.h"
#include "gba.h"
#include "macros.h"
#include "menus/boot_debug.h"

#include "constants/game_state.h"
#include "structs/audio.h"
#include "structs/game_state.h"

#include "data/menus/language_select_data.h"

#define SOFT_RESET_KEYS (KEY_A | KEY_B | KEY_START | KEY_SELECT)

/**
 * @brief 7c4 | c | Removed code for V-Blank during soft reset
 * 
 */
void SoftResetVBlankCallback(void)
{
    /* probably left over from some debugging code */
    volatile u8 c = 0;
}

/**
 * @brief 7d0 | 34 | Checks for soft reset conditions
 * 
 */
void SoftResetCheck(void)
{
    if (gMainGameMode == GM_START_SOFT_RESET)
        return;

    if (gDisableSoftReset)
        return;
#if defined(NDS) || defined(DUAL_MODE)
    if (IS_NDS() && nds_sram_is_busy())
        return;
#endif

    if ((gButtonInput & SOFT_RESET_KEYS) == SOFT_RESET_KEYS)
        gMainGameMode = GM_START_SOFT_RESET;
}

/**
 * @brief 804 | 108 | Prepares game and register states for a soft reset
 * 
 */
void SoftReset(void)
{
#ifdef REGION_EU
    s32 tmp;
#endif // REGION_EU

    HazeTransferAndDeactivate();
    RestartSound();

    WRITE_16(REG_IME, FALSE);
    WRITE_16(REG_IE, 0);
    WRITE_16(REG_DISPSTAT, 0);
    SET_BACKDROP_COLOR(COLOR_BLACK);
    WRITE_16(REG_DISPCNT, 0);
    WRITE_16(REG_BLDY, BLDY_MAX_VALUE);
    WRITE_16(REG_BLDCNT, BLDCNT_SCREEN_FIRST_TARGET | BLDCNT_BRIGHTNESS_DECREASE_EFFECT);

    DMA3_FILL_32(0, EWRAM_BASE, EWRAM_SIZE);
#ifdef DUAL_MODE
    {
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

#ifdef DEBUG
    BootDebugReadSram();
    gMainGameMode = gDebugMode ? GM_DEBUG_MENU : GM_INTRO;
#else // !DEBUG
    gMainGameMode = GM_INTRO;
#endif // DEBUG

    gSubGameMode1 = 0;
    gSubGameMode2 = 0;
    gResetGame = FALSE;
#ifndef BUGFIX
    gStereoFlag = FALSE;
#endif // !BUGFIX

#ifdef REGION_EU
#ifdef DEBUG
    if (gMainGameMode == GM_INTRO)
#endif // DEBUG
    {
        if (INVALID_EU_LANGUAGE(gLanguage))
        {
            gMainGameMode = GM_SOFT_RESET;
            gSubGameMode1 = sLanguageSelectGameModeSub1Values[1];
        }
    }
#endif // REGION_EU

    gButtonInput = KEY_NONE;
    gPreviousButtonInput = KEY_NONE;
    gChangedInput = KEY_NONE;
#if defined(NDS) || defined(DUAL_MODE)
    gNdsYButtonInput = 0;
    gNdsPreviousYButtonInput = 0;
    gNdsYChangedInput = 0;
#endif

    WRITE_16(REG_IF, USHORT_MAX);
    // TODO: Find a better way to get a match here
#if defined(REGION_EU) && !defined(REGION_EU_BETA)
    // Written this way to produce matching ASM
    tmp = TRUE;
    WRITE_16(REG_IME, tmp);
#else // !REGION_EU || REGION_EU_BETA
    WRITE_16(REG_IME, TRUE);
#endif // REGION_EU && !REGION_EU_BETA
}
