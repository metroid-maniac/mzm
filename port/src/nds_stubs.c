#include "cable_link.h"
#include "link.h"
#include "transfer.h"
#include "multiboot.h"
#include "structs/cable_link.h"
#include "data/nes_metroid.h"

#if NDS_TEST_TEXT_PAD > 0
#define NDS_STRINGIFY2(x) #x
#define NDS_STRINGIFY(x) NDS_STRINGIFY2(x)
__attribute__((used, retain, noinline, section(".text.nds_test_text_pad")))
void nds_test_text_pad(void)
{
    __asm__ volatile(".space " NDS_STRINGIFY(NDS_TEST_TEXT_PAD));
}
#endif

#if NDS_TEST_DATA_PAD > 0
__attribute__((used, section(".data.nds_test_data_pad")))
u8 nds_test_data_pad[NDS_TEST_DATA_PAD] = { 0 };
#endif

/* Note: Do NOT define IntrMain here — libnds9 provides the real NDS ARM9 IntrMain! */

/* Stubbed GBA Link Cable / MultiBoot / NES Metroid */
u8 FusionGalleryConnectProcess(void) { return 0; }
void CableLinkDrawErrorStr(const u8* str, u16* dst, u8 palette) { (void)str; (void)dst; (void)palette; }
TransferResult FusionGalleryLinkProcess(void) { return TRANSFER_RESULT_FAILURE; }
void LinkVSync(void) {}
u32 TransferProcessSend(u32 size, const u32* pData) { (void)size; (void)pData; return 0; }
void TransferReloadTransfer(void) {}
void TransferExchangeData(void) {}
void MultiBootInit(struct MultiBootData* pMultiBoot) { (void)pMultiBoot; }
u32 MultiBootMain(struct MultiBootData* pMultiBoot) { (void)pMultiBoot; return 0; }
void MultiBootStartMaster(struct MultiBootData* pMultiBoot, const u8* src, s32 length, u8 paletteColor, s8 paletteSpeed)
{
    (void)pMultiBoot; (void)src; (void)length; (void)paletteColor; (void)paletteSpeed;
}
boolu32 MultiBootCheckComplete(struct MultiBootData* pMultiBoot) { (void)pMultiBoot; return FALSE; }
void MultiBootStartProbe(struct MultiBootData* pMultiBoot) { (void)pMultiBoot; }
void MultiBootStartParent(struct MultiBootData* pMultiBoot, const u8* src, s32 length, u8 paletteColor, s8 paletteSpeed)
{
    (void)pMultiBoot; (void)src; (void)length; (void)paletteColor; (void)paletteSpeed;
}

/* sNesMetroid is now provided in .vrom by port/src/nds_nes_metroid_vrom.s */

const struct IoTransferInfo sIoTransferInfo_Empty = { 0 };
