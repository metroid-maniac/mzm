#include <nds/card.h>
#include <nds/memory.h>
#include <nds/system.h>
#include <fat.h>
#include <stdio.h>
#include <string.h>

#define NDS_VROM_BASE 0x08000000u
#define NDS_VROM_END  0x09000000u

/*
 * Virtual ROM (0x08000000+) NitroFS 4-Way Set-Associative LRU Page Cache.
 * Primary: Standard retail Slot-1 0xB7 ROM reads (works out of the box on emulators).
 * Fallback: Standard libnds DLDI / libfat (works on all DS flashcarts, e.g. DSPico/R4/Acekard).
 * 16 sets * 4 ways = 64 pages * 4 KB = 256 KB RAM cache (metadata in DTCM, hot paths in ITCM).
 */
#define VROM_PAGE_SHIFT 12
#define VROM_PAGE_SIZE  (1u << VROM_PAGE_SHIFT)
#define VROM_PAGE_MASK  (VROM_PAGE_SIZE - 1u)
#define VROM_NUM_SETS   16
#define VROM_SET_MASK   (VROM_NUM_SETS - 1u)
#define VROM_NUM_WAYS   4
#define VROM_NUM_PAGES  (VROM_NUM_SETS * VROM_NUM_WAYS)

#define NDS_CARD_READ_FLAGS (CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(1) | CARD_DELAY1(0x18) | CARD_DELAY2(0x10))

static u32 sCardReadFlags __attribute__((section(".dtcm"))) = NDS_CARD_READ_FLAGS;
static u32 sVromRomOffset __attribute__((section(".dtcm"))) = 0;
static u32 sVromRomSize __attribute__((section(".dtcm"))) = 0;
static FILE *sVromFile __attribute__((section(".dtcm"))) = NULL;
static u32 sDebugFatOff = 0;
static u32 sDebugFat0 = 0;
static u32 sDebugFat1 = 0;

unsigned int nds_vrom_get_debug_off(void) { return (unsigned int)sDebugFatOff; }
unsigned int nds_vrom_get_debug_f0(void)  { return (unsigned int)sDebugFat0; }
unsigned int nds_vrom_get_debug_f1(void)  { return (unsigned int)sDebugFat1; }
unsigned int nds_vrom_is_dldi(void)       { return (sVromFile != NULL) ? 1u : 0u; }
static u8 sVromCacheData[VROM_NUM_PAGES][VROM_PAGE_SIZE] __attribute__((aligned(4)));
static u32 sVromPageTag[VROM_NUM_PAGES] __attribute__((section(".sbss")));
static u32 sVromPageStamp[VROM_NUM_PAGES] __attribute__((section(".sbss")));
static u32 sVromClock __attribute__((section(".dtcm"))) = 1;

static void card_read_sector_512(u32 romAddrAligned, u32 *dst128Words)
{
    /* Clear any leftover SPI EEPROM hold/enable bits before ROM command */
    REG_AUXSPICNT = CARD_ENABLE;
    cardParamCommand(CARD_CMD_DATA_READ, romAddrAligned, sCardReadFlags, dst128Words, 128);
}

static void card_read_bytes(u32 romAddr, u8 *dst, u32 len)
{
    u32 sectorBuf[128];

    while (len > 0)
    {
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

u8 nds_vrom_init(const char *romPath)
{
    u32 i;
    u32 fatOffset;
    u32 fatSize;
    u32 fatEntry[2];

    for (i = 0; i < VROM_NUM_PAGES; i++)
    {
        sVromPageTag[i] = 0xFFFFFFFFu;
        sVromPageStamp[i] = 0;
    }

    sVromFile = NULL;
    sysSetBusOwners(true, true);

    /* Read NitroFS FAT location from NDS header loaded in RAM at 0x027FFE00 */
    fatOffset = *(const vu32 *)0x027FFE48u;
    fatSize   = *(const vu32 *)0x027FFE4Cu;
    sDebugFatOff = fatOffset;

    if (fatOffset == 0 || fatSize < 8)
        return 0;

    /*
     * 1. Primary path: Standard retail Slot-1 0xB7 ROM read (works natively on
     *    emulators like melonDS/DeSmuME without requiring DLDI setup).
     */
    {
        u32 hdrCtrl = *(const vu32 *)0x027FFE60u;
        u32 hdrBase = (hdrCtrl & ~(CARD_WR | CARD_SEC_SEED | CARD_BLK_SIZE(7)))
                    | CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(1);
        u32 tryFlags[3];
        u32 attempt;

        tryFlags[0] = hdrBase;
        tryFlags[1] = CARD_ACTIVATE | CARD_nRESET | CARD_BLK_SIZE(1) | CARD_DELAY2(0x18) | CARD_DELAY1(0x8F8);
        tryFlags[2] = NDS_CARD_READ_FLAGS;

        for (attempt = 0; attempt < 3; attempt++)
        {
            sCardReadFlags = tryFlags[attempt];
            fatEntry[0] = 0;
            fatEntry[1] = 0;
            /* File ID 0 in our NitroFS is nitrofiles/mzm_vrom.bin */
            card_read_bytes(fatOffset, (u8 *)fatEntry, 8);
            sDebugFat0 = fatEntry[0];
            sDebugFat1 = fatEntry[1];
            if (fatEntry[0] >= 0x4000u && fatEntry[1] > fatEntry[0] && fatEntry[1] < 0x10000000u)
            {
                sVromRomOffset = fatEntry[0];
                sVromRomSize   = fatEntry[1] - fatEntry[0];
                return 1;
            }
        }
    }

    /*
     * 2. Fallback path: Standard libnds DLDI / libfat (flashcart-agnostic: works on
     *    DSPico, R4, Acekard, DSTT, TWiLightMenu++, etc. via argv[0] or fallback path).
     */
    if (fatInitDefault())
    {
        const char *candidates[5];
        u32 c = 0;
        if (romPath != NULL && romPath[0] != '\0')
            candidates[c++] = romPath;
        candidates[c++] = "mzm_nds.nds";
        candidates[c++] = "/mzm_nds.nds";
        candidates[c++] = "fat:/mzm_nds.nds";
        candidates[c++] = "sd:/mzm_nds.nds";

        for (i = 0; i < c; i++)
        {
            FILE *fp = fopen(candidates[i], "rb");
            if (fp != NULL)
            {
                fatEntry[0] = 0;
                fatEntry[1] = 0;
                if (fseek(fp, (long)fatOffset, SEEK_SET) == 0 && fread(fatEntry, 4, 2, fp) == 2)
                {
                    sDebugFat0 = fatEntry[0];
                    sDebugFat1 = fatEntry[1];
                    if (fatEntry[0] >= 0x4000u && fatEntry[1] > fatEntry[0] && fatEntry[1] < 0x10000000u)
                    {
                        sVromFile      = fp;
                        sVromRomOffset = fatEntry[0];
                        sVromRomSize   = fatEntry[1] - fatEntry[0];
                        return 1;
                    }
                }
                fclose(fp);
            }
        }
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

    for (i = base; i < end; i++)
    {
        if (sVromPageTag[i] == page_idx)
        {
            sVromPageStamp[i] = ++sVromClock;
            return sVromCacheData[i];
        }
        if (sVromPageStamp[i] < min_stamp)
        {
            min_stamp = sVromPageStamp[i];
            lru_slot = i;
        }
    }

    sVromPageTag[lru_slot] = page_idx;
    sVromPageStamp[lru_slot] = ++sVromClock;

    if (sVromRomSize > 0)
    {
        u32 offset = page_idx << VROM_PAGE_SHIFT;
        if (offset < sVromRomSize)
        {
            u32 toRead = sVromRomSize - offset;
            if (toRead > VROM_PAGE_SIZE)
                toRead = VROM_PAGE_SIZE;
            if (sVromFile != NULL)
            {
                if (fseek(sVromFile, (long)(sVromRomOffset + offset), SEEK_SET) == 0)
                    (void)fread(sVromCacheData[lru_slot], 1, toRead, sVromFile);
                else
                    memset(sVromCacheData[lru_slot], 0, toRead);
            }
            else
            {
                card_read_bytes(sVromRomOffset + offset, sVromCacheData[lru_slot], toRead);
            }
            if (toRead < VROM_PAGE_SIZE)
                memset(sVromCacheData[lru_slot] + toRead, 0, VROM_PAGE_SIZE - toRead);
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

    return sVromCacheData[lru_slot];
}

void __attribute__((section(".itcm"))) nds_vrom_read(unsigned int vrom_addr, void *dst, unsigned int len)
{
    u32 offset = vrom_addr - NDS_VROM_BASE;
    u8 *out = (u8 *)dst;

    while (len > 0)
    {
        u32 page_idx = offset >> VROM_PAGE_SHIFT;
        u32 page_off = offset & VROM_PAGE_MASK;
        u32 chunk = VROM_PAGE_SIZE - page_off;
        const u8 *page;

        if (chunk > len)
            chunk = len;

        page = vrom_fetch_page(page_idx);
        memcpy(out, page + page_off, chunk);

        out += chunk;
        offset += chunk;
        len -= chunk;
    }
}

u8 __attribute__((section(".itcm"))) nds_vrom_read8(unsigned int vrom_addr)
{
    u32 offset = vrom_addr - NDS_VROM_BASE;
    const u8 *page = vrom_fetch_page(offset >> VROM_PAGE_SHIFT);
    return page[offset & VROM_PAGE_MASK];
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
