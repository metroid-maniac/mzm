#include "syscalls.h"
#include "data/generic_data.h"
#include "data/menus/language_select_data.h"

#include "gba.h"
#include "audio/track_internal.h"
#include "constants/demo.h"
#include "constants/game_state.h"

#include "structs/cutscene.h"
#include "structs/demo.h"
#include "structs/game_state.h"
#include "structs/display.h"
#if defined(NDS) || defined(DUAL_MODE)
#include "menus/title_screen.h"
#endif

/**
 * @brief 23c | 464 | Main loop of the game
 *  
 */
void agbmain(void)
{
    InitializeGame();

    while (TRUE)
    {
        gVblankActive = FALSE;
#ifdef REGION_EU
        if (gMainGameMode == GM_INGAME || gMainGameMode == GM_DEMO)
            InGameIoWriteRegisters();
#endif // REGION_EU
#if defined(NDS) || defined(DUAL_MODE)
        {
            extern unsigned char nds_audio_should_update(void);
            if (!IS_NDS() || nds_audio_should_update())
                UpdateAudio();
        }
#else
        UpdateAudio();
#endif

        if (gResetGame)
            break;

        UpdateInput();
        SoftResetCheck();
        // Increment frame counters
        APPLY_DELTA_TIME_INC(gFrameCounter8Bit);
        APPLY_DELTA_TIME_INC(gFrameCounter16Bit);

#if defined(NDS) || defined(DUAL_MODE)
        if (IS_NDS())
            nds_sub_map_on_mode_change(gMainGameMode);
#endif

        switch (gMainGameMode)
        {
            case GM_SOFT_RESET:
                if (SoftResetHandler())
                {
                    gMainGameMode = GM_INTRO;
                    gSubGameMode1 = 0;
                }
                break;

            case GM_INTRO:
#ifdef DEBUG
                if (gChangedInput & KEY_R)
                {
                    gSubGameMode1 = 0;
                    gMainGameMode = GM_DEBUG_MENU;
                }
                else
#endif // DEBUG
                if (IntroHandler())
                {
                    gMainGameMode = GM_TITLE;
                    gSubGameMode1 = 0;
                }
                break;

            case GM_TITLE:
#ifdef DEBUG
                if (gChangedInput & KEY_R)
                {
                    gSubGameMode1 = 0;
                    gPauseScreenFlag = 0;
                    gSubGameMode2 = 0;
                    gMainGameMode = GM_DEBUG_MENU;
                }
                else
#endif // DEBUG
                if (TitleScreenHandler())
                {
#ifdef REGION_EU
                    gSubGameMode1 = 0;
#endif // REGION_EU
                    if (gSubGameMode2 == 1)
                    {
                        gMainGameMode = GM_FILE_SELECT;
                    }
                    else if (gSubGameMode2 == 2)
                    {
                        DemoStart();
                        gMainGameMode = GM_DEMO;
                    }
#ifdef REGION_EU
                    else if (gSubGameMode2 == 3)
                    {
                        gMainGameMode = GM_SOFT_RESET;
                        gSubGameMode1 = sLanguageSelectGameModeSub1Values[1];
                    }
#endif // REGION_EU
                    else
                    {
#ifdef DEBUG
                        gMainGameMode = GM_DEBUG_MENU;
#else // !DEBUG
                        gMainGameMode = GM_INTRO;
#endif // DEBUG
                    }

#ifndef REGION_EU
                    gSubGameMode1 = 0;
#endif // !REGION_EU
                    gPauseScreenFlag = 0;
                    gSubGameMode2 = 0;
                }
                break;

            case GM_FILE_SELECT:
#if defined(NDS) || defined(DUAL_MODE)
                if (IS_NDS() && gSubGameMode1 == 0)
                    gNdsFileSelectOnSub = NDS_TOUCH_ENABLED() ? 1 : 0;
                if (IS_NDS() && gNdsFileSelectOnSub)
                    nds_hal_set_engine(NDS_ENGINE_SUB);
                if (FileSelectMenuHandler())
                {
                    u8 wasOnSub = IS_NDS() ? gNdsFileSelectOnSub : 0;
                    if (IS_NDS())
                        nds_hal_set_engine(NDS_ENGINE_MAIN);
                    if (wasOnSub)
                    {
                        gNdsFileSelectOnSub = 0;
                        if (gSubGameMode2 == 4 || gSubGameMode2 == 5)
                        {
                            if (NDS_TOUCH_ENABLED())
                                nds_sub_chozo_bg_mark_active();
                            else
                                nds_sub_chozo_bg_clear_flag();
                            WRITE_16(REG_DISPCNT, 0);
                            SET_BACKDROP_COLOR(COLOR_BLACK);
                            nds_main_screen_set_dim_immediate(0u);
                        }
                        else
                        {
                            WRITE_16(REG_DISPCNT, 0);
                            SET_BACKDROP_COLOR(COLOR_BLACK);
                            nds_main_screen_set_dim_immediate(0u);
                        }
                    }

                    if (gSubGameMode2 == 1) // If continuing file
                        gMainGameMode = GM_INGAME;
                    else if (gSubGameMode2 == 2) // If starting new file
                        gMainGameMode = GM_INGAME;
                    else if (gSubGameMode2 == 4)
                        gMainGameMode = GM_FUSION_GALLERY;
                    else if (gSubGameMode2 == 5)
                        gMainGameMode = GM_GALLERY;
                    else
                        gMainGameMode = GM_INTRO;

                    gSubGameMode1 = 0;
                    gSubGameMode3 = 0;
                    gSubGameMode2 = 0;
                }
                else if (IS_NDS() && gNdsFileSelectOnSub)
                {
                    nds_hal_set_engine(NDS_ENGINE_MAIN);
                    TitleScreenTickDualBackground();
                }
#else
                if (FileSelectMenuHandler())
                {
                    if (gSubGameMode2 == 1) // If continuing file
                        gMainGameMode = GM_INGAME;
                    else if (gSubGameMode2 == 2) // If starting new file
                        gMainGameMode = GM_INGAME;
                    else if (gSubGameMode2 == 4)
                        gMainGameMode = GM_FUSION_GALLERY;
                    else if (gSubGameMode2 == 5)
                        gMainGameMode = GM_GALLERY;
                    else
                        gMainGameMode = GM_INTRO;

                    gSubGameMode1 = 0;
                    gSubGameMode3 = 0;
                    gSubGameMode2 = 0;
                }
#endif
                break;

            case GM_INGAME:
                if (InGameHandler()) 
                {
                    if (gPauseScreenFlag == PAUSE_SCREEN_NONE)
                    {
                        if (gCurrentCutscene != 0)
                        {
                            gMainGameMode = GM_CUTSCENE;
                        }
                        else if (gTourianEscapeCutsceneStage != 0)
                        {
                            gMainGameMode = GM_TOURIAN_ESCAPE;
                        }
                        else
                        {
#ifdef DEBUG
                            gMainGameMode = GM_DEBUG_MENU;
#else // !DEBUG
                            gMainGameMode = GM_TITLE;
#endif // DEBUG
                            gSubGameMode1 = 0;
                        }
                    }
                    else
                    {
                        gMainGameMode = GM_MAP_SCREEN;
                    }
                }
#if defined(NDS) || defined(DUAL_MODE)
                else if (IS_NDS() && NDS_TOUCH_ENABLED() && gMainGameMode == GM_INGAME)
                {
                    nds_sub_map_update_live();
                }
#endif
                break;

            case GM_MAP_SCREEN:
#if defined(NDS) || defined(DUAL_MODE)
                if (IS_NDS() && NDS_TOUCH_ENABLED() && gDemoState == DEMO_STATE_NONE && gPauseScreenFlag != PAUSE_SCREEN_UNKNOWN_9)
                    nds_hal_set_engine(NDS_ENGINE_SUB);
                if (PauseScreenHandler())
                {
                    if (IS_NDS())
                        nds_hal_set_engine(NDS_ENGINE_MAIN);
                    if (IS_NDS() && nds_sub_map_is_seamless_pause())
                    {
                        u8 prevFlag = gPauseScreenFlag;
                        gSubGameMode2 = 0;
                        nds_sub_map_exit_pause(prevFlag);
                    }
                    else
                    {
                        gMainGameMode = gSubGameMode2;
                        gSubGameMode2 = 0;

                        switch (gPauseScreenFlag)
                        {
                            case PAUSE_SCREEN_UNKNOWN_1:
                                gSubGameMode3 = 0;

                            case PAUSE_SCREEN_SUITLESS_ITEMS:
                                gPauseScreenFlag = PAUSE_SCREEN_NONE;
                                break;

                            case PAUSE_SCREEN_UNKNOWN_9:
                                gPauseScreenFlag = PAUSE_SCREEN_NONE;
                                gSubGameMode2 = 1;
                                break;

                            case PAUSE_SCREEN_PAUSE_OR_CUTSCENE:
                            case PAUSE_SCREEN_UNKNOWN_3:
                            case PAUSE_SCREEN_CHOZO_HINT:
                            case PAUSE_SCREEN_MAP_DOWNLOAD:
                            case PAUSE_SCREEN_FULLY_POWERED_SUIT_ITEMS:
                                break;
                        }

                        gSubGameMode1 = 0;
                    }
                }
                else
                {
                    if (IS_NDS())
                        nds_hal_set_engine(NDS_ENGINE_MAIN);
                }
#else
                if (PauseScreenHandler())
                {
                    gMainGameMode = gSubGameMode2;
                    gSubGameMode2 = 0;

                    switch (gPauseScreenFlag)
                    {
                        case PAUSE_SCREEN_UNKNOWN_1:
                            gSubGameMode3 = 0;

                        case PAUSE_SCREEN_SUITLESS_ITEMS:
                            gPauseScreenFlag = PAUSE_SCREEN_NONE;
                            break;

                        case PAUSE_SCREEN_UNKNOWN_9:
                            gPauseScreenFlag = PAUSE_SCREEN_NONE;
                            gSubGameMode2 = 1;
                            break;

                        case PAUSE_SCREEN_PAUSE_OR_CUTSCENE:
                        case PAUSE_SCREEN_UNKNOWN_3:
                        case PAUSE_SCREEN_CHOZO_HINT:
                        case PAUSE_SCREEN_MAP_DOWNLOAD:
                        case PAUSE_SCREEN_FULLY_POWERED_SUIT_ITEMS:
                            break;
                    }

                    gSubGameMode1 = 0;
                }
#endif
                break;

            case GM_GAMEOVER:
                if (GameOverHandler())
                {
                    gMainGameMode = gSubGameMode2;
                    gSubGameMode1 = 0;
                    gSubGameMode2 = 0;
                }
                break;

            case GM_CHOZODIA_ESCAPE:
                if (ChozodiaEscapeHandler())
                {
                    gSubGameMode1 = 0;
                    gMainGameMode = GM_CREDITS;
                }
                break;

            case GM_CREDITS:
                if (CreditsHandler())
                {
                    gSubGameMode1 = 0;
                    gMainGameMode = GM_INTRO;
#ifdef DEBUG
                    if (gBootDebugActive || gDebugMode)
                        gMainGameMode = GM_DEBUG_MENU;
#endif // DEBUG
                }
                break;

            case GM_TOURIAN_ESCAPE:
                if (TourianEscapeHandler())
                {
                    gSubGameMode1 = 0;
                    gMainGameMode = gSubGameMode2;
#ifdef DEBUG
                    if (gBootDebugActive)
                        gMainGameMode = GM_DEBUG_MENU;
#endif // DEBUG
                }
                break;

            case GM_CUTSCENE:
                if (CutsceneHandler())
                {
                    gSubGameMode1 = 0;

                    if (gPauseScreenFlag == PAUSE_SCREEN_SUITLESS_ITEMS || gPauseScreenFlag == PAUSE_SCREEN_FULLY_POWERED_SUIT_ITEMS)
                    {
                        gMainGameMode = GM_MAP_SCREEN;
                    }
                    else
                    {
                        gMainGameMode = GM_INGAME;
#ifdef DEBUG
                        if (gBootDebugActive)
                            gMainGameMode = gBootDebugActive;
#endif // DEBUG
                    }
                }
                break;

            case GM_DEMO:
                if (InGameHandler())
                {
                    if (gPauseScreenFlag == PAUSE_SCREEN_PAUSE_OR_CUTSCENE)
                    {
                        gPauseScreenFlag = PAUSE_SCREEN_NONE;
                        gSubGameMode3 = 0;
                        gSubGameMode1 = 0;
                        if (gDemoState == 0)
                        {
                            gMainGameMode = gSubGameMode2;
                            gSubGameMode2 = gCurrentDemo.endedWithInput;
                        }
                        else {
                            DemoStart();
                            gMainGameMode = GM_DEMO;
                        }
                    }
                    else
                        gMainGameMode = GM_MAP_SCREEN;
                }
                break;

            case GM_GALLERY:
                if (GalleryHandler())
                {
                    gSubGameMode1 = 0;
                    gMainGameMode = GM_FILE_SELECT;
                }
                break;

            case GM_FUSION_GALLERY:
                if (FusionGalleryHandler())
                {
                    gSubGameMode1 = 0;
                    gMainGameMode = GM_FILE_SELECT;
                }
                break;

            case GM_START_SOFT_RESET:
                SoftReset();
                break;

            case GM_ERASE_SRAM:
                if (EraseSramHandler())
                {
                    if (gSubGameMode2 == 1)
                    {
                        gResetGame = TRUE;
                    }
                    else
                    {
                        gMainGameMode = GM_SOFT_RESET;
#ifdef DEBUG
                        if (gDebugMode)
                            gMainGameMode = GM_DEBUG_MENU;
#endif // DEBUG
                    }

                    gSubGameMode1 = 0;
                    gSubGameMode2 = 0;
                }
                break;

            case GM_DEBUG_MENU:
#ifdef DEBUG
                if (BootDebugHandler())
                {
                    gSubGameMode1 = 0;

                    switch (gSubGameMode2)
                    {
                        case 1:
                            gMainGameMode = GM_INGAME;
                            break;
                        case 2:
#ifdef REGION_EU
                            if (INVALID_EU_LANGUAGE(gLanguage))
                            {
                                gMainGameMode = GM_SOFT_RESET;
                                gSubGameMode1 = sLanguageSelectGameModeSub1Values[2];
                            }
                            else
#endif // REGION_EU
                            {
                                gMainGameMode = GM_INTRO;
                            }
                            break;
                        case 3:
                            gMainGameMode = GM_MAP_SCREEN;
                            break;
                        case 6:
                            gMainGameMode = GM_DEMO;
                            break;
                        case 8:
                            gMainGameMode = GM_CUTSCENE;
                            gSubGameMode2 = 0x10;
                            break;
                        case 7:
                            gMainGameMode = GM_TOURIAN_ESCAPE;
                            gSubGameMode2 = 0x10;
                            break;
                        case 5:
                            gMainGameMode = GM_CREDITS;
                            break;
                        case 4:
                            gMainGameMode = GM_CHOZODIA_ESCAPE;
                            break;
                        default:
                            gMainGameMode = GM_DEBUG_MENU;
                            gWrittenToBldy_NonGameplay = 0;
                            break;
                    }
                }
#else // !DEBUG
                while (TRUE);
#endif // DEBUG
                break;
        }
        

        gVBlankRequestFlag &= ~TRUE;
        gVblankActive = TRUE;

        do {
            SYSCALL(2); /* SYS_Halt */
        } while (!(gVBlankRequestFlag & 1));
    }
}
