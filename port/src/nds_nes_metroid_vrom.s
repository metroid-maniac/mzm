/* Standalone mzm_nds.nds: store retail EU sNesMetroid blob in NitroFS .vrom */
    .section .vrom.sNesMetroid, "a", %progbits
    .align 2
    .global sNesMetroid
sNesMetroid:
    .incbin "upstream/mzm/mzm_eu_baserom.gba", 0x7D8000, 0x1F734
