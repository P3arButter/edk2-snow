/** @file
  Reset / power off through the Exynos PMU, usable from runtime services.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>
#include <Guid/EventGroup.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/ResetSystemLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeLib.h>
#include <Snow.h>

STATIC UINTN      mPmu = EXYNOS_POWER_BASE;
STATIC EFI_EVENT  mVaEvent;

STATIC VOID
EFIAPI
VaChange (IN EFI_EVENT Event, IN VOID *Context)
{
  EfiConvertPointer (0, (VOID **)&mPmu);
}

EFI_STATUS
EFIAPI
SnowResetConstructor (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS  Status;

  /* Registers at 0x10040000-0x10043FFF must be mapped by the OS at runtime. */
  Status = gDS->AddMemorySpace (
                  EfiGcdMemoryTypeMemoryMappedIo,
                  EXYNOS_POWER_BASE,
                  SIZE_16KB,
                  EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                  );
  ASSERT_EFI_ERROR (Status);
  Status = gDS->SetMemorySpaceAttributes (
                  EXYNOS_POWER_BASE,
                  SIZE_16KB,
                  EFI_MEMORY_UC | EFI_MEMORY_RUNTIME
                  );
  ASSERT_EFI_ERROR (Status);

  return gBS->CreateEventEx (
                EVT_NOTIFY_SIGNAL,
                TPL_NOTIFY,
                VaChange,
                NULL,
                &gEfiEventVirtualAddressChangeGuid,
                &mVaEvent
                );
}

VOID
EFIAPI
ResetCold (VOID)
{
  MmioWrite32 (mPmu + (EXYNOS_SW_RESET - EXYNOS_POWER_BASE), 1);
  CpuDeadLoop ();
}

VOID
EFIAPI
ResetWarm (VOID)
{
  ResetCold ();
}

VOID
EFIAPI
ResetShutdown (VOID)
{
  /* Drop PS_HOLD: the PMIC cuts power. */
  MmioAnd32 (mPmu + (EXYNOS_PS_HOLD - EXYNOS_POWER_BASE), ~(UINT32)BIT8);
  CpuDeadLoop ();
}

VOID
EFIAPI
ResetPlatformSpecific (IN UINTN DataSize, IN VOID *ResetData)
{
  ResetCold ();
}

VOID
EFIAPI
ResetSystem (IN EFI_RESET_TYPE ResetType, IN EFI_STATUS ResetStatus, IN UINTN DataSize, IN VOID *ResetData OPTIONAL)
{
  if (ResetType == EfiResetShutdown) {
    ResetShutdown ();
  }

  ResetCold ();
}
