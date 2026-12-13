#include "update_input.h"
#include "gba.h"
#include "structs/game_state.h"
#include "types.h"

/**
 * @brief 968 | 38 | Updates the input
 * 
 */
void UpdateInput(void)
{
    u16 keys;
#if defined(NDS) || defined(DUAL_MODE)
    u8 yPressed;
#endif

    keys = KEY_MASK & ~READ_16(REG_KEY_INPUT);
    gChangedInput = keys & ~gPreviousButtonInput;
    gButtonInput = keys;
    gPreviousButtonInput = keys;

#if defined(NDS) || defined(DUAL_MODE)
    yPressed = IS_NDS() ? nds_hal_is_y_pressed() : 0;
    gNdsYChangedInput = yPressed & ~gNdsPreviousYButtonInput;
    gNdsYButtonInput = yPressed;
    gNdsPreviousYButtonInput = yPressed;
#endif
}
