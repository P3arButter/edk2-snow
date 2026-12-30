/** @file
  SMBIOS: what the firmware and the machine are called. Operating systems tell the board by it.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>
#include <IndustryStandard/SmBios.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Protocol/Smbios.h>

/* a structure and its strings, separated by zeros; the literal's own zero is the second one at the end */
STATIC CONST SMBIOS_TABLE_TYPE0  mBios = {
  .Hdr                 = { SMBIOS_TYPE_BIOS_INFORMATION, sizeof (SMBIOS_TABLE_TYPE0), 0 },
  .Vendor              = 1,
  .BiosVersion         = 2,
  .BiosReleaseDate     = 3,
  .BiosCharacteristics = { .BiosCharacteristicsNotSupported = 1 },
  .BIOSCharacteristicsExtensionBytes = { 1, 8 },    /* ACPI; UEFI */
  .SystemBiosMajorRelease = 0,
  .SystemBiosMinorRelease = 1,
  .EmbeddedControllerFirmwareMajorRelease = 0xFF,
  .EmbeddedControllerFirmwareMinorRelease = 0xFF
};
STATIC CONST CHAR8  mBiosStrings[] = "Snow EDK2\0" "0.1\0" "12/29/2026\0";

STATIC CONST SMBIOS_TABLE_TYPE1  mSystem = {
  .Hdr          = { SMBIOS_TYPE_SYSTEM_INFORMATION, sizeof (SMBIOS_TABLE_TYPE1), 0 },
  .Manufacturer = 1,
  .ProductName  = 2,
  .WakeUpType   = SystemWakeupTypePowerSwitch
};
STATIC CONST CHAR8  mSystemStrings[] = "Google\0" "Snow\0";

STATIC EFI_STATUS
Add (IN EFI_SMBIOS_PROTOCOL *Smbios, IN CONST VOID *Structure, IN UINTN Size, IN CONST CHAR8 *Strings, IN UINTN StringsSize)
{
  UINT8              Record[128];
  EFI_SMBIOS_HANDLE  Handle = SMBIOS_HANDLE_PI_RESERVED;

  if (Size + StringsSize > sizeof (Record)) {
    return EFI_BUFFER_TOO_SMALL;
  }

  CopyMem (Record, Structure, Size);
  CopyMem (Record + Size, Strings, StringsSize);
  return Smbios->Add (Smbios, NULL, &Handle, (EFI_SMBIOS_TABLE_HEADER *)Record);
}

EFI_STATUS
EFIAPI
SnowSmbiosEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_SMBIOS_PROTOCOL  *Smbios;
  EFI_STATUS           Status;

  Status = gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Smbios);
  if (!EFI_ERROR (Status)) {
    Status = Add (Smbios, &mBios, sizeof (mBios), mBiosStrings, sizeof (mBiosStrings));
  }

  if (!EFI_ERROR (Status)) {
    Status = Add (Smbios, &mSystem, sizeof (mSystem), mSystemStrings, sizeof (mSystemStrings));
  }

  return Status;
}
