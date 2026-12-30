/** @file
  The second Cortex-A15: started into a loop where it waits for the OS (ACPI
  parking protocol), and the MADT, which names it only if it got there.

  The boot ROM holds the core until it finds an address at the start of the
  internal RAM; the order of things is that of Linux' mach-exynos/platsmp.c.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/AcpiTable.h>
#include <Snow.h>
#include "../../AcpiTables/SnowAcpi.h"

#define EXYNOS_SYSRAM_BASE       0x02020000U
#define EXYNOS_CORE1_CONFIG      (EXYNOS_POWER_BASE + 0x2080)
#define EXYNOS_CORE1_STATUS      (EXYNOS_POWER_BASE + 0x2084)
#define CORE_POWER_ON            0x3U
#define GICD_CTLR                (EXYNOS_GIC_DIST + 0x000)
#define GICD_SGIR                (EXYNOS_GIC_DIST + 0xF00)
#define SGI_TO_CORE1             (1U << 17)

#define PARK_CODE                0x800
#define PARK_ARRIVED             0xFF0
#define PARK_MAGIC               0x4B524150U

extern UINT8  SnowParkStart[];
extern UINT8  SnowParkEnd[];

#pragma pack (1)
typedef struct {
  EFI_ACPI_5_1_MULTIPLE_APIC_DESCRIPTION_TABLE_HEADER    Header;
  EFI_ACPI_5_1_GIC_DISTRIBUTOR_STRUCTURE                 Distributor;
  EFI_ACPI_5_1_GIC_STRUCTURE                             Cpu[2];   /* last: the second one may be left out */
} SNOW_MADT;
#pragma pack ()

STATIC SNOW_MADT  mMadt = {
  {
    SNOW_ACPI_HEADER (
      EFI_ACPI_5_1_MULTIPLE_APIC_DESCRIPTION_TABLE_SIGNATURE,
      SNOW_MADT,
      EFI_ACPI_5_1_MULTIPLE_APIC_DESCRIPTION_TABLE_REVISION
      ),
    EXYNOS_GIC_CPU,
    0
  },
  {
    .Type                = EFI_ACPI_5_1_GICD,
    .Length              = sizeof (EFI_ACPI_5_1_GIC_DISTRIBUTOR_STRUCTURE),
    .PhysicalBaseAddress = EXYNOS_GIC_DIST
  },
  {
    {
      .Type                = EFI_ACPI_5_1_GIC,
      .Length              = sizeof (EFI_ACPI_5_1_GIC_STRUCTURE),
      .Flags               = EFI_ACPI_5_1_GIC_ENABLED,
      .PhysicalBaseAddress = EXYNOS_GIC_CPU
    },
    {
      .Type                   = EFI_ACPI_5_1_GIC,
      .Length                 = sizeof (EFI_ACPI_5_1_GIC_STRUCTURE),
      .CPUInterfaceNumber     = 1,
      .AcpiProcessorUid       = 1,
      .Flags                  = EFI_ACPI_5_1_GIC_ENABLED,
      .ParkingProtocolVersion = 1,
      .PhysicalBaseAddress    = EXYNOS_GIC_CPU,
      .MPIDR                  = 1
    }
  }
};

/* The mailbox page of the second core, or 0. */
#ifndef SNOW_ONE_CORE
STATIC EFI_PHYSICAL_ADDRESS
ParkSecondCore (VOID)
{
  EFI_PHYSICAL_ADDRESS  Page = SNOW_DRAM_BASE + SNOW_DRAM_SIZE - 1;
  volatile UINT32       *Mailbox;
  UINTN                 i;

  if (EFI_ERROR (gBS->AllocatePages (AllocateMaxAddress, EfiReservedMemoryType, 1, &Page))) {
    return 0;
  }

  Mailbox = (volatile UINT32 *)(UINTN)Page;
  ZeroMem ((VOID *)Mailbox, EFI_PAGE_SIZE);
  Mailbox[0] = MAX_UINT32;
  CopyMem ((UINT8 *)(UINTN)Page + PARK_CODE, SnowParkStart, (UINTN)(SnowParkEnd - SnowParkStart));
  WriteBackInvalidateDataCacheRange ((VOID *)Mailbox, EFI_PAGE_SIZE);

  if ((MmioRead32 (EXYNOS_CORE1_STATUS) & CORE_POWER_ON) == 0) {
    MmioWrite32 (EXYNOS_CORE1_CONFIG, CORE_POWER_ON);
    for (i = 0; (i < 100) && ((MmioRead32 (EXYNOS_CORE1_STATUS) & CORE_POWER_ON) != CORE_POWER_ON); i++) {
      gBS->Stall (100);
    }
  }

  MmioOr32 (GICD_CTLR, 1);
  for (i = 0; i < 1000; i++) {
    MmioWrite32 (EXYNOS_SYSRAM_BASE, (UINT32)Page + PARK_CODE);
    __asm__ volatile ("dsb");
    MmioWrite32 (GICD_SGIR, SGI_TO_CORE1);
    __asm__ volatile ("dsb\n\tsev");
    gBS->Stall (100);
    InvalidateDataCacheRange ((VOID *)Mailbox, EFI_PAGE_SIZE);
    if (Mailbox[PARK_ARRIVED / 4] == PARK_MAGIC) {
      DEBUG ((DEBUG_INFO, "Snow: second core parked at %lx\n", Page));
      return Page;
    }
  }

  /* The page stays reserved: the core may still come. */
  DEBUG ((DEBUG_ERROR, "Snow: the second core does not start, status %x\n", MmioRead32 (EXYNOS_CORE1_STATUS)));
  return 0;
}

#endif

EFI_STATUS
EFIAPI
SnowSmpEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_ACPI_TABLE_PROTOCOL  *AcpiTable;
  EFI_STATUS               Status;
  UINTN                    Key;
  UINTN                    Size = sizeof (mMadt);

  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&AcpiTable);
  if (EFI_ERROR (Status)) {
    return Status;
  }

#ifndef SNOW_ONE_CORE
  mMadt.Cpu[1].ParkedAddress = ParkSecondCore ();
#endif
  if (mMadt.Cpu[1].ParkedAddress == 0) {
    Size -= sizeof (mMadt.Cpu[1]);
  }

  mMadt.Header.Header.Length = (UINT32)Size;
  return AcpiTable->InstallAcpiTable (AcpiTable, &mMadt, Size, &Key);
}
