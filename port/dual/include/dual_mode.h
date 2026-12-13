#ifndef DUAL_MODE_H
#define DUAL_MODE_H

#include "types.h"

#if defined(DUAL_MODE)
extern volatile u8 gIsNds;
extern u16 gDualViewportSizeX;
extern u16 gDualViewportSizeY;
#define IS_NDS() (gIsNds)
#elif defined(NDS)
#define IS_NDS() (1)
#else
#define IS_NDS() (0)
#endif

#endif /* DUAL_MODE_H */
