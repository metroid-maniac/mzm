#include <stddef.h>
#include "nds_hal.h"

extern void agbmain(void);

int main(int argc, char **argv)
{
    const char *romPath = (argc > 0 && argv != NULL && argv[0] != NULL) ? argv[0] : NULL;
    nds_hal_init(romPath);

    while (1)
    {
        agbmain();
    }

    return 0;
}
