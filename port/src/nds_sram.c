#include <nds/card.h>
#include <nds/memory.h>
#include <fat.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MZM_SRAM_SIZE (32 * 1024)
#define SRAM_SETTLE_FRAMES 2u
#define SRAM_SPI_PAGES_PER_FRAME 4u
#define SRAM_DLDI_CHUNK_SIZE 4096u

extern u8 gNdsSram[MZM_SRAM_SIZE];
extern unsigned int nds_audio_pump(void);
extern volatile u8 gNdsIoBusy;

static inline void sram_io_enter(void)
{
    gNdsIoBusy++;
    __asm__ volatile("" ::: "memory");
}

static inline void sram_io_leave(void)
{
    __asm__ volatile("" ::: "memory");
    gNdsIoBusy--;
}

enum SramFlushState {
    SRAM_FLUSH_IDLE = 0,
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
static int sSavFd = -1;

#if NDS_DIAGNOSTIC && !NDS_DIAGNOSTIC_NO_IO
void nds_diagnostic_checkpoint(u32 checkpoint)
{
    char path[sizeof(sSavPath) + 6];
    FILE *fp;

    if (!sUseDldiSav)
        return;

    snprintf(path, sizeof(path), "%s.diag", sSavPath);
    fp = fopen(path, "wb");
    if (fp != NULL)
    {
        (void)fwrite(&checkpoint, sizeof(checkpoint), 1, fp);
        fclose(fp);
    }
}
#else
void nds_diagnostic_checkpoint(u32 checkpoint)
{
    (void)checkpoint;
}
#endif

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
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE;
    REG_AUXSPIDATA = 0;
    eepromWaitBusy();
    status = REG_AUXSPIDATA;
    REG_AUXSPICNT = 0;
    return status;
}

static void spi_send_wren(void)
{
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE;
    REG_AUXSPIDATA = SPI_EEPROM_WREN;
    eepromWaitBusy();
    REG_AUXSPICNT = 0;
}

static int spi_probe_type3_flash(void)
{
    u8 r[4];
    u32 i;

    /*
     * Probe SPI Flash Fast Read (0x0B):
     * - On melonDS Type 3 Flash (where 0x9F RDID returns 0xFF causing cardEepromGetType()
     *   to return 2), 0x0B returns 0x00 for the 3 address bytes + 1 dummy byte regardless
     *   of the data currently stored in Flash.
     * - On Type 2 EEPROM (which does not support 0x0B), all 4 bytes return 0xFF.
     */
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;
    REG_AUXSPIDATA = SPI_EEPROM_FAST;
    eepromWaitBusy();
    for (i = 0; i < 4; i++)
    {
        if (i == 3)
            REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE;
        REG_AUXSPIDATA = 0;
        eepromWaitBusy();
        r[i] = REG_AUXSPIDATA;
    }
    REG_AUXSPICNT = 0;

    return (r[0] == 0x00 && r[1] == 0x00 && r[2] == 0x00 && r[3] == 0x00) ? 1 : 0;
}

static u32 spi_start_page_program(u32 address, const u8 *data, u32 maxLen, int type)
{
    u32 pageSize = (type == 3) ? 256u : (type == 2) ? 32u : 16u;
    u32 pageOff = address & (pageSize - 1u);
    u32 len = pageSize - pageOff;
    u32 i;

    if (len > maxLen)
        len = maxLen;
    if (len == 0)
        return 0;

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
        /*
         * Use SPI_EEPROM_PW (0x0A, Page Write) for NDS Type 3 Flash (e.g. ST M45PE20):
         * - Atomically erases and programs a 256-byte page on real NDS Flash chips.
         * - Works properly in melonDS (whereas 0x02 Page Program writes 0x00 in melonDS)
         *   and in DeSmuME.
         */
        REG_AUXSPIDATA = SPI_EEPROM_PW;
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
        if (i + 1u == len)
            REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE;
        REG_AUXSPIDATA = data[i];
        eepromWaitBusy();
    }

    REG_AUXSPICNT = 0;
    return len;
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
    sSavFd = -1;

    if (useDldi)
    {
        /* Flashcart path (fatInit already succeeded in nds_vrom_init) */
        build_sav_path(romPath);
        sUseDldiSav = 1;
        sEepromSize = MZM_SRAM_SIZE;

        sram_io_enter();
        int fd = open(sSavPath, O_RDONLY);
        if (fd >= 0)
        {
            u32 total = 0;
            while (total < MZM_SRAM_SIZE)
            {
                ssize_t got = read(fd, gNdsSram + total, MZM_SRAM_SIZE - total);
                if (got <= 0)
                    break;
                total += (u32)got;
            }
            close(fd);
        }
        sram_io_leave();
    }
    else
    {
        /* Emulator / retail cartridge SPI Flash/EEPROM path */
        sysSetBusOwners(true, true);

        sEepromType = cardEepromGetType();
        if (sEepromType == 2 && spi_probe_type3_flash())
        {
            sEepromType = 3;
            sEepromSize = 256 * 1024;
        }
        else if (sEepromType > 0)
        {
            sEepromSize = cardEepromGetSize();
            if (sEepromType == 3 && sEepromSize == 0)
                sEepromSize = 256 * 1024;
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
            /*
             * Open in-place without O_TRUNC so existing 32 KB .sav files keep
             * their FAT cluster chain intact (faster and safer on SD cards) and
             * avoid stdio heap buffers. Guard with sram_io_enter() so VBlank
             * VROM reads can never re-enter libfat/DLDI mid-operation.
             */
            sram_io_enter();
            sSavFd = open(sSavPath, O_WRONLY | O_CREAT, 0666);
            sram_io_leave();
            nds_audio_pump();
            if (sSavFd >= 0)
            {
                sFlushOffset = 0;
                sFlushEnd = MZM_SRAM_SIZE;
                sFlushState = SRAM_FLUSH_DLDI_WRITE;
            }
            return;
        }

        if (sEepromType > 0 && sEepromSize > 0)
        {
            u32 start = sDirtyMin;
            u32 end = sDirtyMax;
            u8 status;

            sram_io_enter();
            sysSetBusOwners(true, true);
            status = spi_read_status();
            sram_io_leave();

            if (status & 1u)
            {
                /* Chip busy: retry next frame */
                sSramDirty = 1;
                return;
            }

            sDirtyMin = MZM_SRAM_SIZE;
            sDirtyMax = 0;

            if (sEepromType == 3 && end > start)
            {
                /*
                 * Align dirty range to 256-byte pages so every SPI_EEPROM_PW (0x0A)
                 * command writes a full page (required on real M45PE Flash chips where
                 * Page Write erases the entire 256-byte page before programming).
                 */
                start &= ~255u;
                end = (end + 255u) & ~255u;
                if (end > MZM_SRAM_SIZE)
                    end = MZM_SRAM_SIZE;
            }

            if (end > sEepromSize)
                end = sEepromSize;
            if (end > start)
            {
                sFlushOffset = start;
                sFlushEnd = end;
                sFlushState = SRAM_FLUSH_SPI_WRITE;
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
        case SRAM_FLUSH_SPI_WRITE:
        {
            u32 pages = 0;
            sram_io_enter();
            sysSetBusOwners(true, true);

            while (sFlushOffset < sFlushEnd && pages < SRAM_SPI_PAGES_PER_FRAME)
            {
                if (spi_read_status() & 1u)
                    break;

                sFlushOffset += spi_start_page_program(
                    sFlushOffset, gNdsSram + sFlushOffset, sFlushEnd - sFlushOffset, sEepromType);
                pages++;
            }
            sram_io_leave();

            if (sFlushOffset >= sFlushEnd)
                sFlushState = SRAM_FLUSH_SPI_FINAL_WAIT;
            break;
        }

        case SRAM_FLUSH_SPI_FINAL_WAIT:
        {
            u8 status;
            sram_io_enter();
            sysSetBusOwners(true, true);
            status = spi_read_status();
            sram_io_leave();
            if ((status & 1u) == 0u)
                sFlushState = SRAM_FLUSH_IDLE;
            break;
        }

        case SRAM_FLUSH_DLDI_WRITE:
            if (sSavFd >= 0)
            {
                u32 chunk = sFlushEnd - sFlushOffset;
                ssize_t written;
                if (chunk > SRAM_DLDI_CHUNK_SIZE)
                    chunk = SRAM_DLDI_CHUNK_SIZE;
                sram_io_enter();
                written = write(sSavFd, gNdsSram + sFlushOffset, chunk);
                sram_io_leave();
                if (written > 0)
                {
                    sFlushOffset += (u32)written;
                    if (sFlushOffset >= sFlushEnd)
                        sFlushState = SRAM_FLUSH_DLDI_CLOSE;
                }
                else
                {
                    sFlushState = SRAM_FLUSH_DLDI_CLOSE;
                }
                nds_audio_pump();
            }
            else
            {
                sFlushState = SRAM_FLUSH_IDLE;
            }
            break;

        case SRAM_FLUSH_DLDI_CLOSE:
            if (sSavFd >= 0)
            {
                sram_io_enter();
                close(sSavFd);
                sram_io_leave();
                sSavFd = -1;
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
