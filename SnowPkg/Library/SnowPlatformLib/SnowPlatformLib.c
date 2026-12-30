/** @file
  ArmPlatformLib for Google Snow.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiPei.h>
#include <Library/ArmPlatformLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/SerialPortLib.h>
#include <Ppi/ArmMpCoreInfo.h>
#include <Snow.h>

STATIC VOID
PutHex (CONST CHAR8 *Label, UINT32 Value)
{
  CHAR8  Text[9];
  UINTN  i;

  for (i = 0; i < 8; i++) {
    Text[i] = "0123456789ABCDEF"[(Value >> (28 - i * 4)) & 0xF];
  }

  SerialPortWrite ((UINT8 *)Label, AsciiStrLen (Label));
  SerialPortWrite ((UINT8 *)Text, 8);
}

/* Called from SnowVectors. No libraries that could fault again. */
VOID
SnowFaultReport (UINT32 Type, UINT32 Lr)
{
  UINT32  Dfar;
  UINT32  Dfsr;
  UINT32  Ifar;
  UINT32  Ifsr;

  __asm__ volatile ("mrc p15, 0, %0, c6, c0, 0" : "=r" (Dfar));
  __asm__ volatile ("mrc p15, 0, %0, c5, c0, 0" : "=r" (Dfsr));
  __asm__ volatile ("mrc p15, 0, %0, c6, c0, 2" : "=r" (Ifar));
  __asm__ volatile ("mrc p15, 0, %0, c5, c0, 1" : "=r" (Ifsr));

  PutHex ("\r\n!! FAULT type=", Type);
  PutHex (" lr=", Lr);
  PutHex ("\r\n!! dfar=", Dfar);
  PutHex (" dfsr=", Dfsr);
  PutHex ("\r\n!! ifar=", Ifar);
  PutHex (" ifsr=", Ifsr);
  SerialPortWrite ((UINT8 *)"\r\n", 2);
}

EFI_BOOT_MODE
ArmPlatformGetBootMode (VOID)
{
  return BOOT_WITH_FULL_CONFIGURATION;
}

/* Copy U-Boot's device tree somewhere we own before RAM gets allocated. */
STATIC VOID
SaveFdt (VOID)
{
  UINT32  Src;
  UINT32  Size;

  Src = MmioRead32 (SNOW_SCRATCH_FDT_PTR);
  MmioWrite32 (SNOW_SCRATCH_FDT_PTR, 0);

  if ((Src < SNOW_DRAM_BASE) || (Src >= SNOW_DRAM_BASE + SNOW_DRAM_SIZE - 64) || ((Src & 3) != 0)) {
    return;
  }

  if (SwapBytes32 (MmioRead32 (Src)) != 0xD00DFEEDU) {
    return;
  }

  Size = SwapBytes32 (MmioRead32 (Src + 4));
  if ((Size < 64) || (Size > SNOW_FDT_COPY_MAX)) {
    return;
  }

  CopyMem ((VOID *)(UINTN)SNOW_FDT_COPY_BASE, (VOID *)(UINTN)Src, Size);
  MmioWrite32 (SNOW_SCRATCH_FDT_PTR, SNOW_FDT_COPY_BASE);
}

RETURN_STATUS
ArmPlatformInitialize (IN UINTN MpId)
{

  SaveFdt ();

  /* The Exynos 5250 architected timer counts only while the MCT FRC runs. */
  MmioOr32 (EXYNOS_MCT_G_TCON, BIT8);

  /* Screen on as early as possible, starting black. */
  ZeroMem ((VOID *)(UINTN)SNOW_FB_BASE, SNOW_FB_SIZE);
  SnowFimdEnable ();
  return RETURN_SUCCESS;
}

STATIC ARM_CORE_INFO  mCoreInfo[] = { { 0x000 }, { 0x001 } };

STATIC EFI_STATUS
PrePeiCoreGetMpCoreInfo (OUT UINTN *CoreCount, OUT ARM_CORE_INFO **Table)
{
  *CoreCount = ARRAY_SIZE (mCoreInfo);
  *Table     = mCoreInfo;
  return EFI_SUCCESS;
}

STATIC ARM_MP_CORE_INFO_PPI  mMpCoreInfoPpi = { PrePeiCoreGetMpCoreInfo };

STATIC EFI_PEI_PPI_DESCRIPTOR  mPpiList[] = {
  { EFI_PEI_PPI_DESCRIPTOR_PPI, &gArmMpCoreInfoPpiGuid, &mMpCoreInfoPpi }
};

VOID
ArmPlatformGetPlatformPpiList (OUT UINTN *PpiListSize, OUT EFI_PEI_PPI_DESCRIPTOR **PpiList)
{
  *PpiListSize = sizeof (mPpiList);
  *PpiList     = mPpiList;
}

VOID
ArmPlatformGetVirtualMemoryMap (OUT ARM_MEMORY_REGION_DESCRIPTOR **VirtualMemoryMap)
{
  STATIC ARM_MEMORY_REGION_DESCRIPTOR  Map[6];
  UINTN                                i = 0;

  /* SoC peripherals (IRAM, GIC, UART, MMC, USB, FIMD, ...) */
  Map[i].PhysicalBase = 0x02000000;
  Map[i].VirtualBase  = 0x02000000;
  Map[i].Length       = SNOW_DRAM_BASE - 0x02000000;
  Map[i++].Attributes = ARM_MEMORY_REGION_ATTRIBUTE_DEVICE;

  Map[i].PhysicalBase = SNOW_DRAM_BASE;
  Map[i].VirtualBase  = SNOW_DRAM_BASE;
  Map[i].Length       = SNOW_FB_BASE - SNOW_DRAM_BASE;
  Map[i++].Attributes = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;

  Map[i].PhysicalBase = SNOW_FB_BASE;
  Map[i].VirtualBase  = SNOW_FB_BASE;
  Map[i].Length       = SNOW_FB_REGION_SIZE;
  Map[i++].Attributes = ARM_MEMORY_REGION_ATTRIBUTE_UNCACHED_UNBUFFERED;

  Map[i].PhysicalBase = SNOW_FB_BASE + SNOW_FB_REGION_SIZE;
  Map[i].VirtualBase  = SNOW_FB_BASE + SNOW_FB_REGION_SIZE;
  Map[i].Length       = SNOW_DRAM_BASE + SNOW_DRAM_SIZE - (SNOW_FB_BASE + SNOW_FB_REGION_SIZE);
  Map[i++].Attributes = ARM_MEMORY_REGION_ATTRIBUTE_WRITE_BACK;

  ZeroMem (&Map[i], sizeof (Map[i]));
  *VirtualMemoryMap = Map;
}
