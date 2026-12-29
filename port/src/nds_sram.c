#include <nds/card.h>
#include <nds/memory.h>
#include <nds/system.h>
#include <nds/arm9/cache.h>
#include <fat.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MZM_SRAM_SIZE (32 * 1024)
#define SRAM_SETTLE_FRAMES 2u
#define SRAM_SPI_PAGES_PER_FRAME 4u
#define SRAM_DLDI_CHUNK_SIZE 4096u
#define SRAM_BUSY_TIMEOUT_FRAMES 20u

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

static u8 sBusyFrames = 0;
static u8 sFlushState = SRAM_FLUSH_IDLE;
static u32 sFlushOffset = 0;
static u32 sFlushEnd = 0;
static int sSavFd = -1;

static int sram_chip_busy(u8 status)
{
    if ((status & 1u) == 0u)
    {
        sBusyFrames = 0;
        return 0;
    }
    if (sBusyFrames >= SRAM_BUSY_TIMEOUT_FRAMES)
        return 0;
    sBusyFrames++;
    return 1;
}

int nds_sram_get_type(void) { return sEepromType; }
unsigned int nds_sram_get_size(void) { return (unsigned int)sEepromSize; }
unsigned int nds_sram_is_dldi(void) { return (unsigned int)sUseDldiSav; }

unsigned int nds_sram_is_busy(void)
{
    return (sSramDirty != 0 || sFlushState != SRAM_FLUSH_IDLE) ? 1u : 0u;
}

/*
 * Direct Slot-1 SPI backup helpers.
 *
 * NOTE: We intentionally avoid libnds's cardEepromGetType(), cardEepromGetSize(),
 * and cardReadEeprom(). Those libnds routines keep CARD_SPI_HOLD (bit 6 of
 * REG_AUXSPICNT) set while clocking the final byte of a transfer and then write
 * REG_AUXSPICNT = CARD_SPI_HOLD (0x0040). Emulators that follow GBATEK's
 * "Bit 6: 0 = Deselect after transfer, 1 = Keep selected" rule when clocking
 * REG_AUXSPIDATA (such as DraStic) never deassert /CS after libnds's first RDSR
 * command, causing subsequent RDID and READ commands to read the status byte
 * continuously instead of save data.
 *
 * Every helper below clears CARD_SPI_HOLD before writing the final byte of each
 * SPI transaction to REG_AUXSPIDATA so /CS always deasserts cleanly on real
 * hardware, melonDS, DeSmuME, and DraStic alike.
 */

static void spi_release_cs(void)
{
    /*
     * Clock a 1-byte Write Disable (0x04) with CARD_SPI_HOLD = 0.
     * On normal boot (/CS high), this executes a harmless WRDI and deselects /CS.
     * After a soft-reset where /CS may still be held low mid-transfer, clocking
     * one byte with CARD_SPI_HOLD = 0 forces /CS to deassert cleanly.
     */
    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE;
    REG_AUXSPIDATA = SPI_EEPROM_WRDI;
    eepromWaitBusy();
    REG_AUXSPICNT = 0;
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

static u32 spi_read_id(void)
{
    u32 id = 0;
    u32 i;

    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;
    REG_AUXSPIDATA = SPI_EEPROM_RDID;
    eepromWaitBusy();
    for (i = 0; i < 3; i++)
    {
        if (i == 2)
            REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE;
        REG_AUXSPIDATA = 0;
        eepromWaitBusy();
        id = (id << 8) | REG_AUXSPIDATA;
    }
    REG_AUXSPICNT = 0;
    return id;
}

static void spi_read_bytes(u32 address, u8 *dst, u32 len, int type)
{
    u32 i;

    if (len == 0)
        return;

    REG_AUXSPICNT = CARD_ENABLE | CARD_SPI_ENABLE | CARD_SPI_HOLD;

    if (type == 1)
    {
        REG_AUXSPIDATA = (u8)(SPI_EEPROM_READ | ((address >> 5) & 0x08u));
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)(address & 0xFFu);
        eepromWaitBusy();
    }
    else if (type == 2)
    {
        REG_AUXSPIDATA = SPI_EEPROM_READ;
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)((address >> 8) & 0xFFu);
        eepromWaitBusy();
        REG_AUXSPIDATA = (u8)(address & 0xFFu);
        eepromWaitBusy();
    }
    else /* type == 3 */
    {
        REG_AUXSPIDATA = SPI_EEPROM_READ;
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
        REG_AUXSPIDATA = 0;
        eepromWaitBusy();
        dst[i] = REG_AUXSPIDATA;
    }

    REG_AUXSPICNT = 0;
}

static int spi_probe_type3_flash(void)
{
    u8 r[4];
    u32 i;

    /*
     * Probe SPI Flash Fast Read (0x0B):
     * - On melonDS Type 3 Flash (where 0x9F RDID returns 0xFFFFFF), 0x0B returns
     *   0x00 for the 3 address bytes + 1 dummy byte regardless of Flash contents.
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

static u32 spi_size_from_jedec_id(u32 id)
{
    u32 mfg = (id >> 16) & 0xFFu;
    u32 dev = id & 0xFFFFu;
    u32 cap = id & 0xFFu;

    if (mfg == 0x20u && cap >= 17u && cap <= 24u)
        return 1u << cap; /* ST M45PE10..M25P128 (128 KB .. 16 MB) */

    if (mfg == 0x62u)
        return (dev == 0x1100u) ? (512u * 1024u) : (256u * 1024u); /* Sanyo */

    return 256u * 1024u;
}

static u32 spi_detect_type2_size(void)
{
    u32 head = 0;
    u32 probe = 0;
    u32 size;

    spi_read_bytes(0, (u8 *)&head, 4, 2);
    if (head == 0xFFFFFFFFu || head == 0x00000000u)
        return 64u * 1024u;

    for (size = 8192u; size < 65536u; size += 8192u)
    {
        spi_read_bytes(size, (u8 *)&probe, 4, 2);
        if (probe == head)
            return size;
    }

    return 64u * 1024u;
}

static void spi_detect_backup(int *outType, u32 *outSize)
{
    u8 sr;
    u32 id;
    u32 spin;
    u8 t24[4];
    u8 t16[4];
    int t24IsZero;
    int t16IsZero;

    spi_release_cs();

    sr = spi_read_status();
    if (sr != 0xFFu && (sr & 1u))
    {
        for (spin = 0; spin < 200000u; spin++)
        {
            sr = spi_read_status();
            if ((sr & 1u) == 0u)
                break;
        }
    }

    id = spi_read_id();

    if ((sr == 0xFFu && id == 0xFFFFFFu) || (sr == 0x00u && id == 0x000000u))
    {
        *outType = -1;
        *outSize = 0;
        return;
    }

    if (sr == 0xF0u && id == 0xFFFFFFu)
    {
        *outType = 1;
        *outSize = 512u;
        return;
    }

    if (id != 0xFFFFFFu && id != 0x000000u)
    {
        *outType = 3;
        *outSize = spi_size_from_jedec_id(id);
        return;
    }

    /*
     * RDID returned 0xFFFFFF: either Type 2 (16-bit) EEPROM or an emulated
     * Type 3 (24-bit) SPI Flash that omits 0x9F RDID (e.g. melonDS or DraStic).
     */
    if (spi_probe_type3_flash())
    {
        *outType = 3;
        *outSize = 256u * 1024u;
        return;
    }

    /*
     * Read-only 24-bit vs 16-bit address width check using standard 0x03 READ
     * at offset 0x1C ("ZeroMission..." header magic):
     * - On 24-bit Flash, a 16-bit-addressed read clocks its first "data" byte
     *   during the 3rd address byte (0x00), whereas 24-bit read returns actual
     *   Flash contents (0xFF when blank, "Zero" when formatted).
     * - On 16-bit EEPROM, 16-bit read returns 0xFF when blank or "Zero" when
     *   formatted.
     */
    spi_read_bytes(0x00001Cu, t24, 4, 3);
    spi_read_bytes(0x001Cu, t16, 4, 2);
    t24IsZero = (t24[0] == 'Z' && t24[1] == 'e' && t24[2] == 'r' && t24[3] == 'o');
    t16IsZero = (t16[0] == 'Z' && t16[1] == 'e' && t16[2] == 'r' && t16[3] == 'o');

    if ((t24IsZero && !t16IsZero) || (t16[0] == 0x00u && t24[0] != 0x00u))
    {
        *outType = 3;
        *outSize = 256u * 1024u;
        return;
    }

    *outType = 2;
    *outSize = spi_detect_type2_size();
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
         * - Works properly in melonDS (whereas 0x02 Page Program writes 0x00 in melonDS),
         *   DeSmuME, and DraStic.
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
    sBusyFrames = 0;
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
            DC_FlushRange(gNdsSram, MZM_SRAM_SIZE);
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
        sram_io_enter();
        sysSetBusOwners(true, true);

        spi_detect_backup(&sEepromType, &sEepromSize);

        if (sEepromType > 0 && sEepromSize > 0)
        {
            u32 toRead = sEepromSize;
            if (toRead > MZM_SRAM_SIZE)
                toRead = MZM_SRAM_SIZE;
            spi_read_bytes(0, gNdsSram, toRead, sEepromType);
        }
        sram_io_leave();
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

            if (sram_chip_busy(status))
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
                if (sram_chip_busy(spi_read_status()))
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
            if (!sram_chip_busy(status))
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
                DC_FlushRange(gNdsSram + sFlushOffset, chunk);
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
