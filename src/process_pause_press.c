#include "color_fading.h"

#include "constants/demo.h"
#include "constants/game_state.h"
#include "constants/color_fading.h"

#include "structs/demo.h"
#include "structs/game_state.h"
#include "structs/power_bomb_explosion.h"
#include "structs/samus.h"

/**
 * @brief 57c4c | b8 | Processes a pause button press
 * 
 * @return u32 bool, doing something
 */
boolu32 ProcessPauseButtonPress(void)
{
    boolu32 doingSomething;
    u32 fade;

    doingSomething = TRUE;
    if (gPauseScreenFlag != PAUSE_SCREEN_NONE)
    {
        if (gCurrentPowerBomb.animationState | gCurrentPowerBomb.powerBombPlaced)
            doingSomething = FALSE;

        if (doingSomething == TRUE)
        {
            UpdateMusicWhenPausing();
#if defined(NDS) || defined(DUAL_MODE)
            if (!IS_NDS() || gDemoState)
                ColorFadingStart(COLOR_FADING_CANCEL);
#else
            ColorFadingStart(COLOR_FADING_CANCEL);
#endif
            gSubGameModeStage = 0;
        }
    }
    else
    {
        if (gPreventMovementTimer || gDisablePause || gShipLandingFlag || gCurrentPowerBomb.animationState || gCurrentPowerBomb.powerBombPlaced)
            doingSomething = FALSE;

        if (doingSomething == TRUE)
        {
            gPauseScreenFlag = PAUSE_SCREEN_PAUSE_OR_CUTSCENE;
#if defined(NDS) || defined(DUAL_MODE)
            if (gDemoState)
            {
                if (gButtonInput)
                    fade = COLOR_FADING_DEMO_ENDING_AUTO;
                else
                    fade = COLOR_FADING_DEMO_ENDING_WITH_INPUT;
                ColorFadingStart(fade);
            }
            else
            {
                UpdateMusicWhenPausing();
#if !defined(NDS)
                if (!IS_NDS())
                {
                    fade = COLOR_FADING_CANCEL;
                    ColorFadingStart(fade);
                }
#endif
            }
#else
            if (gDemoState)
            {
                if (gButtonInput)
                    fade = COLOR_FADING_DEMO_ENDING_AUTO;
                else
                    fade = COLOR_FADING_DEMO_ENDING_WITH_INPUT;
            }
            else
            {
                UpdateMusicWhenPausing();
                fade = COLOR_FADING_CANCEL;
            }

            ColorFadingStart(fade);
#endif

            gSubGameModeStage = 0;
        }
    }

    return doingSomething;
}
