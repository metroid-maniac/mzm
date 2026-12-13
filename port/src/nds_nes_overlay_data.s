    .section .rodata.gNdsNesOverlayBin, "a", %progbits
    .align 2
    .global gNdsNesOverlayBin
gNdsNesOverlayBin:
    .incbin "build/nes_emu/nes_emu_nds.bin"
