/** @file
  Devices of Google Snow.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
DefinitionBlock ("Dsdt.aml", "DSDT", 2, "GOOGLE", "SNOW    ", 1)
{
  Scope (\_SB)
  {
    Device (CPU0) { Name (_HID, "ACPI0007") Name (_UID, 0) }
    Device (CPU1) { Name (_HID, "ACPI0007") Name (_UID, 1) }
    // the USB hosts, for xparm's boardbus.sys
    Device (BRDB) { Name (_HID, "XSNW0001") Name (_UID, 0) }
  }
}
