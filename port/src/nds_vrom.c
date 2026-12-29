#include <nds/card.h>
#include <nds/memory.h>
#include <nds/system.h>
#include <nds/arm9/cache.h>
#include <nds/arm9/dldi.h>
#include <dirent.h>
#include <fat.h>
#include <fcntl.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

extern const u8 __vrom_start[];
extern const u8 __vrom_end[];

#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

/*
 * Virtual ROM (0x08000000+) NitroFS 4-Way Set-Associative LRU Page Cache.
 * Primary: Standard retail Slot-1 0xB7 ROM reads (4 KB aligned single-command reads).
 * Fallback: Standard libnds DLDI / libfat via raw POSIX fd (avoids stdio fseek thrash).
 * 32 sets * 4 ways = 128 pages * 4 KB = 512 KB RAM cache (metadata in DTCM, hot paths in ITCM).
 */
#define VROM_PAGE_SHIFT 12
#define VROM_PAGE_SIZE  (1u << VROM_PAGE_SHIFT)
#define VROM_PAGE_MASK  (VROM_PAGE_SIZE - 1u)
#define VROM_NUM_SETS   32
#define VROM_SET_MASK   (VROM_NUM_SETS - 1u)
#define VROM_NUM_WAYS   3
#define VROM_NUM_PAGES  (VROM_NUM_SETS * VROM_NUM_WAYS)

#define NDS_CARD_READ_FLAGS (CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(1) | CARD_DELAY1(0x18) | CARD_DELAY2(0x10))

static u32 sCardReadFlags __attribute__((section(".dtcm"))) = NDS_CARD_READ_FLAGS;
static u32 sCardReadFlags4k __attribute__((section(".dtcm"))) =
    (NDS_CARD_READ_FLAGS & ~CARD_BLK_SIZE(7)) | CARD_BLK_SIZE(4);
static u32 sVromRomOffset __attribute__((section(".dtcm"))) = 0;
static u32 sVromRomSize __attribute__((section(".dtcm"))) = 0;
/* Physical 4 KB-aligned base in ROM so every cache page miss is a single 4 KB card read */
static u32 sVromAlignedBase __attribute__((section(".dtcm"))) = 0;
static u32 sVromBaseLead __attribute__((section(".dtcm"))) = 0;
static int sVromFd __attribute__((section(".dtcm"))) = -1;
static u32 sDebugFatOff = 0;
static u32 sDebugFat0 = 0;
static u32 sDebugFat1 = 0;

unsigned int nds_vrom_get_debug_off(void) { return (unsigned int)sDebugFatOff; }
unsigned int nds_vrom_get_debug_f0(void)  { return (unsigned int)sDebugFat0; }
unsigned int nds_vrom_get_debug_f1(void)  { return (unsigned int)sDebugFat1; }
unsigned int nds_vrom_is_dldi(void)       { return (sVromFd >= 0) ? 1u : 0u; }

static u8 sVromCacheData[VROM_NUM_PAGES][VROM_PAGE_SIZE] __attribute__((aligned(32)));
static u8 sVromProbeBuf[512] __attribute__((aligned(32)));
static char sVromRomPath[256];
static u32 sVromPageTag[VROM_NUM_PAGES] __attribute__((section(".sbss")));
static u32 sVromPageStamp[VROM_NUM_PAGES] __attribute__((section(".sbss")));
static u32 sVromClock __attribute__((section(".dtcm"))) = 1;

const char *nds_vrom_get_rom_path(void)
{
    return (sVromRomPath[0] != '\0') ? sVromRomPath : NULL;
}

unsigned int nds_vrom_dldi_patched(void)
{
    if (io_dldi_data == NULL || !dldiIsValid(io_dldi_data))
        return 0u;
    /* Unpatched libnds default stub has ioType == "DLDI" (0x49444C44) and features == 0 */
    return (io_dldi_data->ioInterface.ioType != 0x49444C44u &&
            io_dldi_data->ioInterface.features != 0u) ? 1u : 0u;
}

extern volatile u8 gNdsIoBusy;

static inline void vrom_io_enter(void)
{
    gNdsIoBusy++;
    __asm__ volatile("" ::: "memory");
}

static inline void vrom_io_leave(void)
{
    __asm__ volatile("" ::: "memory");
    gNdsIoBusy--;
}

static void card_read_sector_512(u32 romAddrAligned, u32 *dst128Words)
{
    /* Clear any leftover SPI EEPROM hold/enable bits before ROM command */
    REG_AUXSPICNT = CARD_ENABLE;
    cardParamCommand(CARD_CMD_DATA_READ, romAddrAligned, sCardReadFlags, dst128Words, 128);
}

static void card_read_block_4k(u32 romAddr4kAligned, u32 *dst1024Words)
{
    REG_AUXSPICNT = CARD_ENABLE;
    cardParamCommand(CARD_CMD_DATA_READ, romAddr4kAligned, sCardReadFlags4k, dst1024Words, 1024);
}

static void card_read_bytes(u32 romAddr, u8 *dst, u32 len)
{
    u32 sectorBuf[128];

    while (len > 0)
    {
        if ((romAddr & 0xFFFu) == 0 && len >= 4096u && (((u32)dst & 3u) == 0))
        {
            card_read_block_4k(romAddr, (u32 *)dst);
            romAddr += 4096u;
            dst += 4096u;
            len -= 4096u;
            continue;
        }

        u32 aligned = romAddr & ~511u;
        u32 off = romAddr & 511u;
        u32 chunk = 512u - off;
        if (chunk > len)
            chunk = len;

        if (off == 0 && chunk == 512u && (((u32)dst & 3u) == 0))
        {
            card_read_sector_512(aligned, (u32 *)dst);
        }
        else
        {
            card_read_sector_512(aligned, sectorBuf);
            memcpy(dst, (const u8 *)sectorBuf + off, chunk);
        }

        romAddr += chunk;
        dst += chunk;
        len -= chunk;
    }
}

static void dldi_read_bytes(u32 fileOffset, u8 *dst, u32 len)
{
    if (lseek(sVromFd, (off_t)fileOffset, SEEK_SET) == (off_t)fileOffset)
    {
        /* Clean+invalidate DCache before read so both DMA- and CPU-based DLDI drivers stay coherent */
        if ((((u32)dst & 31u) == 0) && ((len & 31u) == 0))
            DC_FlushRange(dst, len);
        while (len > 0)
        {
            ssize_t got = read(sVromFd, dst, len);
            if (got <= 0)
            {
                memset(dst, 0, len);
                return;
            }
            dst += (u32)got;
            len -= (u32)got;
        }
    }
    else
    {
        memset(dst, 0, len);
    }
}

static u32 read_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int try_open_vrom_file(const char *path, u32 expectedVromSize)
{
    int fd;
    u32 fileFatOff;
    u32 fileFatSize;
    u32 fatStart;
    u32 fatEnd;

    if (path == NULL || path[0] == '\0')
        return 0;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return 0;

    /* Read the .nds file's own 512-byte header into 32-byte-aligned Main RAM (never DTCM stack!) */
    DC_FlushRange(sVromProbeBuf, sizeof(sVromProbeBuf));
    if (read(fd, sVromProbeBuf, 512) != 512)
    {
        close(fd);
        return 0;
    }

    if (memcmp(sVromProbeBuf, "METROID ZM", 10) != 0)
    {
        close(fd);
        return 0;
    }

    fileFatOff  = read_le32(sVromProbeBuf + 0x48u);
    fileFatSize = read_le32(sVromProbeBuf + 0x4Cu);
    sDebugFatOff = fileFatOff;
    if (fileFatOff < 0x200u || fileFatSize < 8u)
    {
        close(fd);
        return 0;
    }

    if (lseek(fd, (off_t)fileFatOff, SEEK_SET) != (off_t)fileFatOff)
    {
        close(fd);
        return 0;
    }

    DC_FlushRange(sVromProbeBuf, 32);
    if (read(fd, sVromProbeBuf, 8) != 8)
    {
        close(fd);
        return 0;
    }

    fatStart = read_le32(sVromProbeBuf + 0u);
    fatEnd   = read_le32(sVromProbeBuf + 4u);
    sDebugFat0 = fatStart;
    sDebugFat1 = fatEnd;

    if (fatStart >= 0x4000u && fatEnd > fatStart && (fatEnd - fatStart) == expectedVromSize)
    {
        size_t plen = strlen(path);
        if (plen >= sizeof(sVromRomPath))
            plen = sizeof(sVromRomPath) - 1u;
        memcpy(sVromRomPath, path, plen);
        sVromRomPath[plen] = '\0';

        sVromFd          = fd;
        sVromRomOffset   = fatStart;
        sVromRomSize     = fatEnd - fatStart;
        sVromAlignedBase = sVromRomOffset & ~VROM_PAGE_MASK;
        sVromBaseLead    = sVromRomOffset & VROM_PAGE_MASK;
        return 1;
    }

    close(fd);
    return 0;
}

static int has_nds_ext(const char *name)
{
    size_t len = strlen(name);
    if (len < 4u)
        return 0;
    return (name[len - 4u] == '.' &&
            (name[len - 3u] == 'n' || name[len - 3u] == 'N') &&
            (name[len - 2u] == 'd' || name[len - 2u] == 'D') &&
            (name[len - 1u] == 's' || name[len - 1u] == 'S'));
}

static int build_child_path(char *out, size_t outSize, const char *dirPath, const char *name)
{
    size_t dlen = strlen(dirPath);
    size_t nlen = strlen(name);
    if (dlen == 1u && dirPath[0] == '/')
    {
        if (1u + nlen >= outSize)
            return 0;
        out[0] = '/';
        memcpy(out + 1u, name, nlen + 1u);
        return 1;
    }
    if (dlen + 1u + nlen >= outSize)
        return 0;
    memcpy(out, dirPath, dlen);
    out[dlen] = '/';
    memcpy(out + dlen + 1u, name, nlen + 1u);
    return 1;
}

static int scan_dir_for_vrom(const char *dirPath, int depth, u32 expectedVromSize)
{
    DIR *dir;
    struct dirent *ent;
    char childPath[256];

    if (depth > 3)
        return 0;

    dir = opendir(dirPath);
    if (dir == NULL)
        return 0;

    /* Pass 1: check .nds files in this directory */
    while ((ent = readdir(dir)) != NULL)
    {
        const char *name = ent->d_name;
        if (name[0] == '.')
            continue;
        if (ent->d_type != DT_DIR && has_nds_ext(name))
        {
            if (build_child_path(childPath, sizeof(childPath), dirPath, name) &&
                try_open_vrom_file(childPath, expectedVromSize))
            {
                closedir(dir);
                return 1;
            }
        }
    }

    /* Pass 2: recurse into subdirectories (skip flashcart system folders) */
    if (depth < 3)
    {
        rewinddir(dir);
        while ((ent = readdir(dir)) != NULL)
        {
            const char *name = ent->d_name;
            if (name[0] == '.' || name[0] == '_')
                continue;
            if (ent->d_type == DT_DIR)
            {
                if (strcasecmp(name, "TTMenu") == 0 ||
                    strcasecmp(name, "System Volume Information") == 0)
                    continue;
                if (build_child_path(childPath, sizeof(childPath), dirPath, name) &&
                    scan_dir_for_vrom(childPath, depth + 1, expectedVromSize))
                {
                    closedir(dir);
                    return 1;
                }
            }
        }
    }

    closedir(dir);
    return 0;
}

static u8 vrom_try_dldi(const char *romPath, u32 expectedVromSize)
{
    const char *candidates[5];
    u32 c = 0;
    u32 i;

    if (!fatInit(4, true))
        return 0;

    if (romPath != NULL && romPath[0] != '\0')
        candidates[c++] = romPath;
    candidates[c++] = "mzm_nds.nds";
    candidates[c++] = "/mzm_nds.nds";
    candidates[c++] = "fat:/mzm_nds.nds";
    candidates[c++] = "sd:/mzm_nds.nds";

    for (i = 0; i < c; i++)
    {
        if (try_open_vrom_file(candidates[i], expectedVromSize))
            return 1;
    }

    /* YSMenu / legacy loaders omit argv[0]: scan SD card for this exact .nds build */
    if (scan_dir_for_vrom("/", 0, expectedVromSize))
        return 1;

    return 0;
}

static u8 vrom_try_slot1_b7(u32 expectedVromSize)
{
    u32 fatOffset = *(const vu32 *)0x027FFE48u;
    u32 fatSize   = *(const vu32 *)0x027FFE4Cu;
    u32 hdrCtrl   = *(const vu32 *)0x027FFE60u;
    u32 hdrBase;
    u32 tryFlags[3];
    u32 attempt;

    sDebugFatOff = fatOffset;
    if (fatOffset < 0x200u || fatSize < 8u)
        return 0;

    hdrBase = (hdrCtrl & ~(CARD_WR | CARD_SEC_SEED | CARD_BLK_SIZE(7)))
            | CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(1);
    tryFlags[0] = hdrBase;
    tryFlags[1] = CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(1) | CARD_DELAY2(0x18) | CARD_DELAY1(0x8F8);
    tryFlags[2] = NDS_CARD_READ_FLAGS;

    for (attempt = 0; attempt < 3; attempt++)
    {
        u32 fatStart;
        u32 fatEnd;

        sCardReadFlags = tryFlags[attempt];
        sCardReadFlags4k = (sCardReadFlags & ~CARD_BLK_SIZE(7)) | CARD_BLK_SIZE(4);
        memset(sVromProbeBuf, 0, 8);
        /* File ID 0 in our NitroFS is nitrofiles/mzm_vrom.bin */
        card_read_bytes(fatOffset, sVromProbeBuf, 8);
        fatStart = read_le32(sVromProbeBuf + 0u);
        fatEnd   = read_le32(sVromProbeBuf + 4u);
        sDebugFat0 = fatStart;
        sDebugFat1 = fatEnd;
        if (fatStart >= 0x4000u && fatEnd > fatStart && (fatEnd - fatStart) == expectedVromSize)
        {
            sVromRomOffset   = fatStart;
            sVromRomSize     = fatEnd - fatStart;
            sVromAlignedBase = sVromRomOffset & ~VROM_PAGE_MASK;
            sVromBaseLead    = sVromRomOffset & VROM_PAGE_MASK;
            return 1;
        }
    }

    return 0;
}

u8 nds_vrom_init(const char *romPath)
{
    u32 i;
    u32 expectedVromSize = (u32)(__vrom_end - __vrom_start);

    for (i = 0; i < VROM_NUM_PAGES; i++)
    {
        sVromPageTag[i] = 0xFFFFFFFFu;
        sVromPageStamp[i] = 0;
    }

    sVromFd = -1;
    sVromRomPath[0] = '\0';
    sysSetBusOwners(true, true);

    /*
     * If a flashcart loader patched a real DLDI driver into our binary (e.g. TTDS/YSMenu
     * TTIO, R4, Acekard, DSPico homebrew), initialize DLDI FIRST without sending raw retail
     * 0xB7 Slot-1 commands that can desync flashcart FPGAs or return false positives.
     * On emulators / retail Slot-1 cards (unpatched DLDI stub), use 0xB7 directly first.
     */
    if (nds_vrom_dldi_patched())
    {
        if (vrom_try_dldi(romPath, expectedVromSize))
            return 1;
        if (vrom_try_slot1_b7(expectedVromSize))
            return 1;
    }
    else
    {
        if (vrom_try_slot1_b7(expectedVromSize))
            return 1;
        if (vrom_try_dldi(romPath, expectedVromSize))
            return 1;
    }

    return 0;
}

static const u8 * __attribute__((section(".itcm"), long_call)) vrom_fetch_page(u32 page_idx)
{
    u32 base = (page_idx & VROM_SET_MASK) * VROM_NUM_WAYS;
    u32 end = base + VROM_NUM_WAYS;
    u32 i;
    u32 lru_slot = base;
    u32 min_stamp = 0xFFFFFFFFu;

    vrom_io_enter();

    for (i = base; i < end; i++)
    {
        if (sVromPageTag[i] == page_idx)
        {
            sVromPageStamp[i] = ++sVromClock;
            vrom_io_leave();
            return sVromCacheData[i];
        }
        if (sVromPageStamp[i] < min_stamp)
        {
            min_stamp = sVromPageStamp[i];
            lru_slot = i;
        }
    }

    sVromPageTag[lru_slot] = 0xFFFFFFFFu;
    sVromPageStamp[lru_slot] = ++sVromClock;

    if (sVromRomSize > 0)
    {
        u32 physOff = page_idx << VROM_PAGE_SHIFT;
        if (physOff < (sVromBaseLead + sVromRomSize))
        {
            u32 romAddr = sVromAlignedBase + physOff;
            if (sVromFd >= 0)
            {
                dldi_read_bytes(romAddr, sVromCacheData[lru_slot], VROM_PAGE_SIZE);
            }
            else
            {
                /* romAddr is always 4 KB aligned -> single 0xB7 CARD_BLK_SIZE(4) read */
                card_read_block_4k(romAddr, (u32 *)sVromCacheData[lru_slot]);
            }
        }
        else
        {
            memset(sVromCacheData[lru_slot], 0, VROM_PAGE_SIZE);
        }
    }
    else
    {
        memset(sVromCacheData[lru_slot], 0, VROM_PAGE_SIZE);
    }

    sVromPageTag[lru_slot] = page_idx;
    vrom_io_leave();
    return sVromCacheData[lru_slot];
}

const u8 * __attribute__((section(".itcm"))) nds_vrom_get_page_ptr(unsigned int vrom_addr, unsigned int *avail_out)
{
    u32 phys = (vrom_addr - NDS_VROM_BASE) + sVromBaseLead;
    u32 page_idx = phys >> VROM_PAGE_SHIFT;
    u32 page_off = phys & VROM_PAGE_MASK;
    const u8 *page = vrom_fetch_page(page_idx);
    if (avail_out != NULL)
        *avail_out = VROM_PAGE_SIZE - page_off;
    return page + page_off;
}

void __attribute__((section(".itcm"))) nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len)
{
    u32 phys = (vrom_addr - NDS_VROM_BASE) + sVromBaseLead;
    u8 *out = (u8 *)dst;

    while (len > 0)
    {
        u32 page_idx = phys >> VROM_PAGE_SHIFT;
        u32 page_off = phys & VROM_PAGE_MASK;
        u32 chunk = VROM_PAGE_SIZE - page_off;
        const u8 *page;

        if (chunk > len)
            chunk = len;

        vrom_io_enter();
        page = vrom_fetch_page(page_idx);
        memcpy(out, page + page_off, chunk);
        vrom_io_leave();

        out += chunk;
        phys += chunk;
        len -= chunk;
    }
}

void nds_vrom_read_uncached(unsigned int vrom_addr, void *dst, unsigned int len)
{
    u32 offset = vrom_addr - NDS_VROM_BASE;
    u8 *out = (u8 *)dst;

    if (sVromRomSize == 0 || offset >= sVromRomSize)
    {
        memset(out, 0, len);
        return;
    }

    u32 toRead = sVromRomSize - offset;
    if (toRead > len)
        toRead = len;

    vrom_io_enter();
    if (sVromFd >= 0)
    {
        /* Stream through 32-byte-aligned Main RAM bounce buffer so DTCM/unaligned dst is DMA-safe */
        u32 rem = toRead;
        u32 pos = sVromRomOffset + offset;
        u8 *cur = out;
        while (rem > 0)
        {
            u32 chunk = (rem > sizeof(sVromProbeBuf)) ? (u32)sizeof(sVromProbeBuf) : rem;
            dldi_read_bytes(pos, sVromProbeBuf, chunk);
            memcpy(cur, sVromProbeBuf, chunk);
            pos += chunk;
            cur += chunk;
            rem -= chunk;
        }
    }
    else
    {
        card_read_bytes(sVromRomOffset + offset, out, toRead);
    }
    vrom_io_leave();

    if (toRead < len)
        memset(out + toRead, 0, len - toRead);
}

u8 __attribute__((section(".itcm"))) nds_vrom_read8(unsigned int vrom_addr)
{
    u32 phys = (vrom_addr - NDS_VROM_BASE) + sVromBaseLead;
    u8 val;
    vrom_io_enter();
    const u8 *page = vrom_fetch_page(phys >> VROM_PAGE_SHIFT);
    val = page[phys & VROM_PAGE_MASK];
    vrom_io_leave();
    return val;
}

u16 __attribute__((section(".itcm"))) nds_vrom_read16(unsigned int vrom_addr)
{
    u8 buf[2];
    nds_vrom_read(vrom_addr, buf, 2);
    return (u16)buf[0] | ((u16)buf[1] << 8);
}

unsigned int __attribute__((section(".itcm"))) nds_vrom_read32(unsigned int vrom_addr)
{
    u8 buf[4];
    nds_vrom_read(vrom_addr, buf, 4);
    return (unsigned int)buf[0] | ((unsigned int)buf[1] << 8)
         | ((unsigned int)buf[2] << 16) | ((unsigned int)buf[3] << 24);
}

u8 __attribute__((section(".itcm"))) nds_read_rom_u8(const void *ptr, unsigned int offset)
{
    const u8 *p = (const u8 *)ptr + offset;
    u32 addr = (u32)p;
    if (addr >= NDS_VROM_BASE && addr < NDS_VROM_END)
        return nds_vrom_read8(addr);
    return *p;
}

unsigned int __attribute__((section(".itcm"))) nds_read_rom_u32(const void *ptr, unsigned int offset)
{
    const u8 *p = (const u8 *)ptr + offset;
    u32 addr = (u32)p;
    if (addr >= NDS_VROM_BASE && addr < NDS_VROM_END)
        return nds_vrom_read32(addr);
    return *(const u32 *)p;
}
