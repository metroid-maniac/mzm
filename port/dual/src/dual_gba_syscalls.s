/*
 * GBA BIOS SWI wrappers for Dual-Mode (called only when !gIsNds)
 */
    .include "asm/macros.inc"
    .include "asm/constants.inc"

    .syntax unified

    thumb_func_start gba_CpuFastSet
gba_CpuFastSet:
    swi SYSCALL_CpuSetFast
    bx lr

    thumb_func_start gba_CpuSet
gba_CpuSet:
    swi SYSCALL_CpuSet
    bx lr

    thumb_func_start gba_DivarmDiv
gba_DivarmDiv:
    swi SYSCALL_DivArm
    bx lr

    thumb_func_start gba_DivarmMod
gba_DivarmMod:
    swi SYSCALL_DivArm
    adds r0, r1, #0
    bx lr

    thumb_func_start gba_LZ77UncompVram
gba_LZ77UncompVram:
    swi SYSCALL_LZ77UnCompVram
    bx lr

    thumb_func_start gba_LZ77UncompWram
gba_LZ77UncompWram:
    swi SYSCALL_LZ77UnCompWram
    bx lr

    thumb_func_start gba_MidiKey2Freq
gba_MidiKey2Freq:
    swi SYSCALL_MidiKey2Freq
    bx lr

    thumb_func_start gba_Multiboot
gba_Multiboot:
    movs r1, #1
    swi SYSCALL_MultiBoot
    bx lr

    thumb_func_start gba_SoundBias0
gba_SoundBias0:
    movs r0, #0
    swi SYSCALL_SoundBiasChange
    bx lr

    thumb_func_start gba_SoundBias200
gba_SoundBias200:
    movs r0, #1
    swi SYSCALL_SoundBiasChange
    bx lr

    thumb_func_start gba_Sqrt
gba_Sqrt:
    swi SYSCALL_Sqrt
    bx lr

    thumb_func_start gba_VBlankIntrWait
gba_VBlankIntrWait:
    movs r2, #0
    swi SYSCALL_VBlankIntrWait
    bx lr

    thumb_func_start gba_SoftReset
gba_SoftReset:
    swi SYSCALL_SoftReset
    bx lr

    thumb_func_start gba_Halt
gba_Halt:
    swi SYSCALL_Halt
    bx lr

    thumb_func_start gba_Stop
gba_Stop:
    swi SYSCALL_Stop
    bx lr

    thumb_func_start gba_UploadSampleToWaveRam
gba_UploadSampleToWaveRam:
    ldr r3, .Lgba_sound3cnt_l
    movs r2, #0x40
    strb r2, [r3]
    ldr r1, .Lgba_wave_ram0_l
    ldr r2, [r0]
    str r2, [r1]
    adds r0, #4
    adds r1, #4
    ldr r2, [r0]
    str r2, [r1]
    adds r0, #4
    adds r1, #4
    ldr r2, [r0]
    str r2, [r1]
    adds r0, #4
    adds r1, #4
    ldr r2, [r0]
    str r2, [r1]
    movs r2, #0
    strb r2, [r3]
    bx lr
    .align 2
.Lgba_sound3cnt_l: .4byte REG_SOUND3CNT_L
.Lgba_wave_ram0_l: .4byte REG_WAVE_RAM0_L
