#include <nds/card.h>
#include <nds/memory.h>
#include <fat.h>
#include <stdio.h>
#include <string.h>

#define MZM_SRAM_SIZE (32 * 1024)
#define SRAM_SETTLE_FRAMES 2u
#define SRAM_SPI_PAGES_PER_FRAME 4u
#define SRAM_DLDI_CHUNK_SIZE 4096u

extern u8 gNdsSram[MZM_SRAM_SIZE];
extern unsigned int nds_audio_pump(void);

enum SramFlushState {
    SRAM_FLUSH_IDLE = 0,
    SRAM_FLUSH_FLASH_ERASE_WAIT,
    SRAM_FLUSH_SPI_WRITE,
    SRAM_FLUSH_SPI_FINAL_WAIT,
    SRAM_FLUSH_DLDI_WRITE,
    SRAM_FLUSH_DLDI_CLOSE
};

static int sEepromType = 0;
static u32 sEepromSize = 0;
static u8 sUseDldiSav = 0;
static char sSavPath[256];
static volatile u8 sSramDirty = 0;
static u8 sDirtySettleFrames = 0;
static u32 sDirtyMin = MZM_SRAM_SIZE;
static u32 sDirtyMax = 0;

static u8 sFlushState = SRAM_FLUSH_IDLE;
static u32 sFlushOffset = 0;
static u32 sFlushEnd = 0;
static FILE *sSavFp = NULL;

int nds_sram_get_type(void) { return sEepromType; }
unsigned int nds_sram_get_size(void) { return (unsigned int)sEepromSize; }
unsigned int nds_sram_is_dldi(void) { return (unsigned int)sUseDldiSav; }

unsigned int nds_sram_is_busy(void)
{
    return (sSramDirty != 0 || sFlushState != SRAM_FLUSH_IDLE) ? 1u : 0u;
}

static u8 spi_read_status(void)
{
    u8 status;

    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;
    REG_AUXSPIDATA = SPI_EEPROM_RDSR;
    eepromWaitBusy();
    REG_AUXSPIDATA = 0;
    eepromWaitBusy();
    status = REG_AUXSPIDATA;
    REG_AUXSPICNT = CARD_SPI_HOLD;
    return status;
}

static void spi_send_wren(void)
{
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;
    REG_AUXSPIDATA = SPI_EEPROM_WREN;
    eepromWaitBusy();
    REG_AUXSPICNT = CARD_SPI_HOLD;
}

static void spi_start_sector_erase(u32 address)
{
    spi_send_wren();
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;
    REG_AUXSPIDATA = 0xD8; /* SPI Flash 64 KB Sector Erase */
    eepromWaitBusy();
    REG_AUXSPIDATA = (u8)((address >> 16) & 0xFFu);
    eepromWaitBusy();
    REG_AUXSPIDATA = (u8)((address >> 8) & 0xFFu);
    eepromWaitBusy();
    REG_AUXSPIDATA = (u8)(address & 0xFFu);
    eepromWaitBusy();
    REG_AUXSPICNT = CARD_SPI_HOLD;
}

static u32 spi_start_page_program(u32 address, const u8 *data, u32 maxLen, int type)
{
    u32 pageSize = (type == 3) ? 256u : (type == 2) ? 32u : 16u;
    u32 pageOff = address & (pageSize - 1u);
    u32 len = pageSize - pageOff;
    u32 i;

    if (len > maxLen)
        len = maxLen;

    spi_send_wren();
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;

    if (type == 1)
    {
        REG_AUXSPIDATA = (u8)(SPI_EEPROM_PP | ((address >> 5) & 0x08u));
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)(address & 0xFFu);
        eepromWaitBusy();
    }
    else if (type == 2)
    {
        REG_AUXSPIDATA = SPI_EEPROM_PP;
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)((address >> 8) & 0xFFu);
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)(address & 0xFFu);
        eepromWaitBusy();
    }
    else /* type == 3 */
    {
        REG_AUXSPIDATA = SPI_EEPROM_PP;
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)((address >> 16) & 0xFFu);
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)((address >> 8) & 0xFFu);
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)(address & 0xFFu);
        eepromWaitBusy();
    }

    for (i = 0; i < len; i++)
    {
        REG_AUXSPIDATA = data[i];
        eepromWaitBusy();
    }

    REG_AUXSPICNT = CARD_SPI_HOLD;
    return len;
}

static int page_is_all_ff(const u8 *data, u32 len)
{
    u32 i;
    for (i = 0; i < len; i++)
    {
        if (data[i] != 0xFFu)
            return 0;
    }
    return 1;
}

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
    sFlushState = SRAM_FLUSH_IDLE;
    sFlushOffset = 0;
    sFlushEnd = 0;
    sSavFp = NULL;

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
    sDirtySettleFrames = 0;
    sDirtyMin = MZM_SRAM_SIZE;
    sDirtyMax = 0;
}

/*
 * Non-blocking per-frame SRAM flush state machine.
 * Coalesces multi-frame writes (e.g. MZM's 512-byte/frame unk_fbc save loop) into
 * a single incremental write so neither audio nor save animations ever stutter.
 */
void nds_sram_flush_pending(void)
{
    if (sFlushState == SRAM_FLUSH_IDLE)
    {
        if (!sSramDirty)
            return;

        if (sDirtySettleFrames > 0)
        {
            sDirtySettleFrames--;
            return;
        }

        sSramDirty = 0;

        if (sUseDldiSav)
        {
            sDirtyMin = MZM_SRAM_SIZE;
            sDirtyMax = 0;
            sSavFp = fopen(sSavPath, "wb");
            nds_audio_pump();
            if (sSavFp != NULL)
            {
                sFlushOffset = 0;
                sFlushEnd = MZM_SRAM_SIZE;
                sFlushState = SRAM_FLUSH_DLDI_WRITE;
            }
            return;
        }

        if (sEepromType > 0 && sEepromSize > 0)
        {
            sysSetBusOwners(true, true);

            if (sEepromType == 3)
            {
                u32 toWrite = MZM_SRAM_SIZE;
                if (toWrite > sEepromSize)
                    toWrite = sEepromSize;
                sDirtyMin = MZM_SRAM_SIZE;
                sDirtyMax = 0;

                if (spi_read_status() & 1u)
                {
                    /* Chip somehow busy: retry next frame */
                    sSramDirty = 1;
                    return;
                }

                /* Type 3 FLASH: start non-blocking 64 KB sector 0 erase */
                spi_start_sector_erase(0);
                sFlushOffset = 0;
                sFlushEnd = toWrite;
                sFlushState = SRAM_FLUSH_FLASH_ERASE_WAIT;
            }
            else
            {
                /* Type 1 / Type 2 EEPROM: write dirty byte range incrementally */
                u32 start = sDirtyMin;
                u32 end = sDirtyMax;
                sDirtyMin = MZM_SRAM_SIZE;
                sDirtyMax = 0;

                if (end > sEepromSize)
                    end = sEepromSize;
                if (end > start)
                {
                    sFlushOffset = start;
                    sFlushEnd = end;
                    sFlushState = SRAM_FLUSH_SPI_WRITE;
                }
            }
        }
        else
        {
            sDirtyMin = MZM_SRAM_SIZE;
            sDirtyMax = 0;
        }
        return;
    }

    switch (sFlushState)
    {
        case SRAM_FLUSH_FLASH_ERASE_WAIT:
            sysSetBusOwners(true, true);
            if ((spi_read_status() & 1u) == 0u)
                sFlushState = SRAM_FLUSH_SPI_WRITE;
            break;

        case SRAM_FLUSH_SPI_WRITE:
        {
            u32 pages = 0;
            sysSetBusOwners(true, true);

            while (sFlushOffset < sFlushEnd && pages < SRAM_SPI_PAGES_PER_FRAME)
            {
                if (spi_read_status() & 1u)
                    break;

                if (sEepromType == 3)
                {
                    u32 pageOff = sFlushOffset & 255u;
                    u32 chunk = 256u - pageOff;
                    if (chunk > sFlushEnd - sFlushOffset)
                        chunk = sFlushEnd - sFlushOffset;

                    /* Erased Flash is already 0xFF; skip blank pages */
                    if (page_is_all_ff(gNdsSram + sFlushOffset, chunk))
                    {
                        sFlushOffset += chunk;
                        continue;
                    }
                }

                sFlushOffset += spi_start_page_program(
                    sFlushOffset, gNdsSram + sFlushOffset, sFlushEnd - sFlushOffset, sEepromType);
                pages++;
            }

            if (sFlushOffset >= sFlushEnd)
                sFlushState = SRAM_FLUSH_SPI_FINAL_WAIT;
            break;
        }

        case SRAM_FLUSH_SPI_FINAL_WAIT:
            sysSetBusOwners(true, true);
            if ((spi_read_status() & 1u) == 0u)
                sFlushState = SRAM_FLUSH_IDLE;
            break;

        case SRAM_FLUSH_DLDI_WRITE:
            if (sSavFp != NULL)
            {
                u32 chunk = sFlushEnd - sFlushOffset;
                if (chunk > SRAM_DLDI_CHUNK_SIZE)
                    chunk = SRAM_DLDI_CHUNK_SIZE;
                (void)fwrite(gNdsSram + sFlushOffset, 1, chunk, sSavFp);
                sFlushOffset += chunk;
                nds_audio_pump();
                if (sFlushOffset >= sFlushEnd)
                    sFlushState = SRAM_FLUSH_DLDI_CLOSE;
            }
            else
            {
                sFlushState = SRAM_FLUSH_IDLE;
            }
            break;

        case SRAM_FLUSH_DLDI_CLOSE:
            if (sSavFp != NULL)
            {
                fclose(sSavFp);
                sSavFp = NULL;
                nds_audio_pump();
            }
            sFlushState = SRAM_FLUSH_IDLE;
            break;

        default:
            sFlushState = SRAM_FLUSH_IDLE;
            break;
    }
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
    sDirtySettleFrames = SRAM_SETTLE_FRAMES;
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
