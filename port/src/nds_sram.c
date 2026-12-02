#include <nds/card.h>
#include <nds/memory.h>
#include <fat.h>
#include <stdio.h>
#include <string.h>

#define MZM_SRAM_SIZE (32 * 1024)
extern u8 gNdsSram[MZM_SRAM_SIZE];

static int sEepromType = 0;
static u32 sEepromSize = 0;
static u8 sUseDldiSav = 0;
static char sSavPath[256];
static volatile u8 sSramDirty = 0;
static u32 sDirtyMin = MZM_SRAM_SIZE;
static u32 sDirtyMax = 0;

int nds_sram_get_type(void) { return sEepromType; }
unsigned int nds_sram_get_size(void) { return (unsigned int)sEepromSize; }
unsigned int nds_sram_is_dldi(void) { return (unsigned int)sUseDldiSav; }

static void build_sav_path(const char *romPath)
{
    if (romPath != NULL && romPath[0] != '\0')
    {
        size_t len = strlen(romPath);
        if (len >= sizeof(sSavPath) - 5)
            len = sizeof(sSavPath) - 5;
        memcpy(sSavPath, romPath, len);
        sSavPath[len] = '\0';

        /* Replace .nds/.NDS extension with .sav, or append .sav */
        if (len >= 4 && sSavPath[len - 4] == '.' &&
            (sSavPath[len - 3] == 'n' || sSavPath[len - 3] == 'N') &&
            (sSavPath[len - 2] == 'd' || sSavPath[len - 2] == 'D') &&
            (sSavPath[len - 1] == 's' || sSavPath[len - 1] == 'S'))
        {
            sSavPath[len - 3] = 's';
            sSavPath[len - 2] = 'a';
            sSavPath[len - 1] = 'v';
        }
        else
        {
            memcpy(sSavPath + len, ".sav", 5);
        }
    }
    else
    {
        strcpy(sSavPath, "mzm_nds.sav");
    }
}

void nds_sram_init(const char *romPath, u8 useDldi)
{
    memset(gNdsSram, 0xFF, MZM_SRAM_SIZE);
    sUseDldiSav = 0;
    sEepromType = 0;
    sEepromSize = 0;

    if (useDldi)
    {
        /* Flashcart path (fatInitDefault already succeeded in nds_vrom_init) */
        build_sav_path(romPath);
        sUseDldiSav = 1;
        sEepromSize = MZM_SRAM_SIZE;

        FILE *fp = fopen(sSavPath, "rb");
        if (fp != NULL)
        {
            (void)fread(gNdsSram, 1, MZM_SRAM_SIZE, fp);
            fclose(fp);
        }
    }
    else
    {
        /* Emulator / retail cartridge SPI Flash/EEPROM path */
        sysSetBusOwners(true, true);

        sEepromType = cardEepromGetType();
        sEepromSize = cardEepromGetSize();

        /*
         * Probe if the chip is actually a 3-byte-address Type 3 Flash (256KB/512KB):
         * On Type 3 Flash, a 2-byte Type 2 read at addr 0 returns 0x00 on byte 0 (eaten as 3rd addr byte)
         * followed by 0xFF, whereas a 3-byte Type 3 read returns 0xFF on byte 0.
         */
        if (sEepromType != 3)
        {
            u8 probe2[2] = { 0xAA, 0xAA };
            u8 probe3[2] = { 0xAA, 0xAA };
            cardReadEeprom(0, probe2, 2, 2);
            cardReadEeprom(0, probe3, 2, 3);
            if (probe2[0] == 0x00 && probe2[1] == 0xFF && probe3[0] == 0xFF)
            {
                sEepromType = 3;
                sEepromSize = 256 * 1024;
            }
        }

        if (sEepromType > 0 && sEepromSize > 0)
        {
            u32 toRead = sEepromSize;
            if (toRead > MZM_SRAM_SIZE)
                toRead = MZM_SRAM_SIZE;
            cardReadEeprom(0, gNdsSram, toRead, sEepromType);
        }
    }

    sSramDirty = 0;
    sDirtyMin = MZM_SRAM_SIZE;
    sDirtyMax = 0;
}

void nds_sram_flush_pending(void)
{
    if (!sSramDirty)
        return;

    sSramDirty = 0;

    if (sUseDldiSav)
    {
        FILE *fp = fopen(sSavPath, "wb");
        if (fp != NULL)
        {
            (void)fwrite(gNdsSram, 1, MZM_SRAM_SIZE, fp);
            fclose(fp);
        }
    }
    else if (sEepromType > 0 && sEepromSize > 0)
    {
        sysSetBusOwners(true, true);

        if (sEepromType == 3)
        {
            /* Type 3 FLASH (256 KB / 512 KB): must erase 64 KB sector 0 before writing 32 KB SRAM */
            u32 toWrite = MZM_SRAM_SIZE;
            if (toWrite > sEepromSize)
                toWrite = sEepromSize;
            cardEepromSectorErase(0);
            cardWriteEeprom(0, gNdsSram, toWrite, 3);
        }
        else
        {
            /* Type 1 / Type 2 EEPROM: write dirty byte range directly */
            u32 start = sDirtyMin;
            u32 end = sDirtyMax;
            if (end > sEepromSize)
                end = sEepromSize;
            if (end > start)
                cardWriteEeprom(start, gNdsSram + start, end - start, sEepromType);
        }
    }

    sDirtyMin = MZM_SRAM_SIZE;
    sDirtyMax = 0;
}

void nds_sram_flush(unsigned int offset, unsigned int size)
{
    if (size == 0 || offset >= MZM_SRAM_SIZE)
        return;

    if (!sUseDldiSav)
    {
        if (sEepromType <= 0 || sEepromSize == 0 || offset >= sEepromSize)
            return;
        if (offset + size > sEepromSize)
            size = sEepromSize - offset;
    }

    if (offset + size > MZM_SRAM_SIZE)
        size = MZM_SRAM_SIZE - offset;

    if (offset < sDirtyMin)
        sDirtyMin = offset;
    if (offset + size > sDirtyMax)
        sDirtyMax = offset + size;
    sSramDirty = 1;
}

static void sram_copy_and_flush(u8 *src, u8 *dest, unsigned int size)
{
    u32 dAddr = (u32)dest;
    u32 base = (u32)gNdsSram;

    memcpy(dest, src, size);

    if (dAddr >= base && dAddr < base + MZM_SRAM_SIZE)
    {
        nds_sram_flush(dAddr - base, size);
    }
}

void SramWriteUnchecked(u8 *src, u8 *dest, unsigned int size)
{
    sram_copy_and_flush(src, dest, size);
}

void SramWrite(u8 *src, u8 *dest, unsigned int size)
{
    sram_copy_and_flush(src, dest, size);
}

u8 *SramCheck(u8 *src, u8 *dest, unsigned int size)
{
    while (size-- != 0)
    {
        if (*dest++ != *src++)
            return dest - 1;
    }
    return NULL;
}

u8 *SramWriteChecked(u8 *src, u8 *dest, unsigned int size)
{
    sram_copy_and_flush(src, dest, size);
    return SramCheck(src, dest, size);
}
