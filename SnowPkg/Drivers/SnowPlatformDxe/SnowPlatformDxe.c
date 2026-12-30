/** @file
  Device tree hand-off, USB 2.0 host bring-up and OS hand-off cleanup.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>
#include <Guid/Fdt.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/FdtLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/NonDiscoverableDeviceRegistrationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Snow.h>
#include "SnowPlatformDxe.h"

#define PHY_HOSTCTRL0  (EXYNOS_USBPHY_BASE + 0x00)
#define PHY_EHCICTRL   (EXYNOS_USBPHY_BASE + 0x30)

STATIC VOID
InstallFdt (VOID)
{
  EFI_PHYSICAL_ADDRESS  Addr;
  VOID                  *Src;
  VOID                  *Fdt;
  UINTN                 Size;
  INT32                 Node;
  EFI_STATUS            Status;

  Src = (VOID *)(UINTN)MmioRead32 (SNOW_SCRATCH_FDT_PTR);
  if ((Src == NULL) || (FdtCheckHeader (Src) != 0)) {
    DEBUG ((DEBUG_ERROR, "Snow: no device tree from U-Boot\n"));
    return;
  }

  Size   = ALIGN_VALUE (FdtTotalSize (Src) + SIZE_16KB, EFI_PAGE_SIZE);
  Status = gBS->AllocatePages (AllocateAnyPages, EfiACPIReclaimMemory, EFI_SIZE_TO_PAGES (Size), &Addr);
  if (EFI_ERROR (Status)) {
    return;
  }

  Fdt = (VOID *)(UINTN)Addr;
  if (FdtOpenInto (Src, Fdt, (INT32)Size) != 0) {
    return;
  }

  /* U-Boot put the ChromeOS kernel command line here; keep it from the OS. */
  Node = FdtPathOffset (Fdt, "/chosen");
  if (Node >= 0) {
    FdtDelProp (Fdt, Node, "bootargs");
  }

  Status = gBS->InstallConfigurationTable (&gFdtTableGuid, Fdt);
  DEBUG ((DEBUG_INFO, "Snow: device tree installed: %r\n", Status));
}

/* bootm ran usb_stop(), so the PHY has to be powered up again (ehci-s5p.c). */
STATIC VOID
UsbHostInit (VOID)
{
  /* VBUS power switch: GPX1_1 */
  SnowGpioSetFunction (EXYNOS_GPIO_X1, 1, 1);
  SnowGpioWrite (EXYNOS_GPIO_X1, 1, TRUE);

  MmioOr32 (EXYNOS_SYSREG_USB20PHY, BIT0);    /* route PHY to the host block */
  MmioOr32 (EXYNOS_USB_PHY_CTRL, BIT0);

  /* clear resets/suspend, 24 MHz reference, pulse link + UTMI reset */
  MmioAndThenOr32 (
    PHY_HOSTCTRL0,
    ~(UINT32)((7U << 16) | BIT9 | BIT0 | BIT31 | BIT6 | BIT4 | BIT5),
    (5U << 16) | BIT1 | BIT2
    );
  gBS->Stall (10);
  MmioAnd32 (PHY_HOSTCTRL0, ~(UINT32)(BIT1 | BIT2));
  gBS->Stall (20);
  MmioOr32 (PHY_EHCICTRL, BIT29 | BIT28 | BIT27 | BIT26);
  gBS->Stall (50000);
}

/*
  Runs at TPL_CALLBACK, i.e. after the host drivers' TPL_NOTIFY handlers have
  halted their controllers. The USB PHY stays powered. The framebuffer keeps
  scanning out unless built for an OS that must not inherit it.
*/
STATIC
VOID
EFIAPI
OnExitBootServices (IN EFI_EVENT Event, IN VOID *Context)
{
 #ifdef SNOW_FB_OFF_AT_EXIT
  SnowFimdDisable ();
 #endif
}

STATIC CONST CHAR16  *mWifiClock;

/* The screen is there by now. */
STATIC
VOID
EFIAPI
OnReadyToBoot (IN EFI_EVENT Event, IN VOID *Context)
{
  gBS->CloseEvent (Event);
  if (gST->ConOut != NULL) {
    gST->ConOut->OutputString (gST->ConOut, (CHAR16 *)mWifiClock);
  }
}

EFI_STATUS
EFIAPI
SnowPlatformEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_EVENT   Event;
  EFI_STATUS  Status;

  InstallFdt ();
  UsbHostInit ();
  mWifiClock = SnowWifiClockOn ();
  EfiCreateEventReadyToBootEx (TPL_CALLBACK, OnReadyToBoot, NULL, &Event);

  Status = RegisterNonDiscoverableMmioDevice (
             NonDiscoverableDeviceTypeEhci,
             NonDiscoverableDeviceDmaTypeNonCoherent,
             NULL,
             NULL,
             1,
             (UINTN)EXYNOS_EHCI_BASE,
             (UINTN)SIZE_4KB
             );
  ASSERT_EFI_ERROR (Status);

  return gBS->CreateEvent (EVT_SIGNAL_EXIT_BOOT_SERVICES, TPL_CALLBACK, OnExitBootServices, NULL, &Event);
}
