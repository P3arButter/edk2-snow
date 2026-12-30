/** @file
  Memory HOBs, MMU and FV HOB for the PEI-less SEC.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiPei.h>
#include <Library/ArmMmuLib.h>
#include <Library/ArmPlatformLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/PcdLib.h>
#include <Guid/MemoryTypeInformation.h>
#include <Snow.h>

STATIC VOID
BuildMemTypeHob (VOID)
{
  EFI_MEMORY_TYPE_INFORMATION  Info[] = {
    { EfiACPIReclaimMemory,   FixedPcdGet32 (PcdMemoryTypeEfiACPIReclaimMemory)   },
    { EfiACPIMemoryNVS,       FixedPcdGet32 (PcdMemoryTypeEfiACPIMemoryNVS)       },
    { EfiReservedMemoryType,  FixedPcdGet32 (PcdMemoryTypeEfiReservedMemoryType)  },
    { EfiRuntimeServicesData, FixedPcdGet32 (PcdMemoryTypeEfiRuntimeServicesData) },
    { EfiRuntimeServicesCode, FixedPcdGet32 (PcdMemoryTypeEfiRuntimeServicesCode) },
    { EfiMaxMemoryType,       0                                                   }
  };

  BuildGuidDataHob (&gEfiMemoryTypeInformationGuid, &Info, sizeof (Info));
}

EFI_STATUS
EFIAPI
MemoryPeim (IN EFI_PHYSICAL_ADDRESS UefiMemoryBase, IN UINT64 UefiMemorySize)
{
  ARM_MEMORY_REGION_DESCRIPTOR  *Map;
  EFI_STATUS                    Status;

  DEBUG ((DEBUG_ERROR, "SEC 1: UEFI memory at %lx\n", UefiMemoryBase));

  BuildResourceDescriptorHob (
    EFI_RESOURCE_SYSTEM_MEMORY,
    EFI_RESOURCE_ATTRIBUTE_PRESENT | EFI_RESOURCE_ATTRIBUTE_INITIALIZED |
    EFI_RESOURCE_ATTRIBUTE_UNCACHEABLE | EFI_RESOURCE_ATTRIBUTE_WRITE_COMBINEABLE |
    EFI_RESOURCE_ATTRIBUTE_WRITE_THROUGH_CACHEABLE | EFI_RESOURCE_ATTRIBUTE_WRITE_BACK_CACHEABLE |
    EFI_RESOURCE_ATTRIBUTE_TESTED,
    SNOW_DRAM_BASE,
    SNOW_DRAM_SIZE
    );

  BuildMemoryAllocationHob (SNOW_SCRATCH_BASE, SNOW_SCRATCH_SIZE, EfiReservedMemoryType);
  BuildMemoryAllocationHob (SNOW_FB_BASE, SNOW_FB_REGION_SIZE, EfiReservedMemoryType);

  ArmPlatformGetVirtualMemoryMap (&Map);
  DEBUG ((DEBUG_ERROR, "SEC 2: enabling MMU and caches\n"));
  Status = ArmConfigureMmu (Map, NULL, NULL);
  DEBUG ((DEBUG_ERROR, "SEC 3: MMU on: %r\n", Status));
  ASSERT_EFI_ERROR (Status);

  if (FeaturePcdGet (PcdPrePiProduceMemoryTypeInformationHob)) {
    BuildMemTypeHob ();
  }

  return Status;
}

EFI_STATUS
EFIAPI
PlatformPeim (VOID)
{
  DEBUG ((DEBUG_ERROR, "SEC 4: unpacking DXE\n"));
  BuildFvHob (PcdGet64 (PcdFvBaseAddress), PcdGet32 (PcdFvSize));
  BuildMemoryAllocationHob (
    PcdGet64 (PcdFdBaseAddress),
    ALIGN_VALUE (PcdGet32 (PcdFdSize), EFI_PAGE_SIZE),
    EfiBootServicesData
    );
  return EFI_SUCCESS;
}
