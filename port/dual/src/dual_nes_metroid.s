    .section .nes_metroid, "a", %progbits
    .align 2
    .global sNesMetroid
sNesMetroid:
    .incbin "mzm_eu_baserom.gba", 0x7D8000, 0x1F734
