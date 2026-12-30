/** @file
  The Wi-Fi chip's 32 kHz clock, an output of the power chip (MAX77686) on I2C
  bus 0. It stays on over a restart, but not without power.

  Here and not in an OS driver, because the bus shares its GPIO bank with the
  touchpad's. One bit of one register is changed, and only if everything read
  before makes sense; nothing is tried twice.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>
#include <Library/PrintLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Snow.h>
#include "SnowPlatformDxe.h"

#define GPB3            (EXYNOS_GPIO_PART1 + 0x0C0)
#define SDA             0
#define SCL             1
#define FUNCTION_I2C    2
#define PMIC_ADDRESS    0x09
#define PMIC_REG_32KHZ  0x7F
#define EN_32KHZ_PMIC   BIT2
#define HALF_BIT        5               /* us */

/* Open drain: a line is low as an output, and let go as an input with pull-up. */
STATIC VOID
Low (UINTN Pin)
{
  SnowGpioWrite (GPB3, Pin, FALSE);
  SnowGpioSetFunction (GPB3, Pin, 1);
  MicroSecondDelay (HALF_BIT);
}

STATIC BOOLEAN
High (UINTN Pin)
{
  SnowGpioSetFunction (GPB3, Pin, 0);
  MicroSecondDelay (HALF_BIT);
  return SnowGpioRead (GPB3, Pin);
}

STATIC BOOLEAN
Start (VOID)
{
  if (!High (SDA) || !High (SCL)) {
    return FALSE;
  }

  Low (SDA);
  Low (SCL);
  return TRUE;
}

STATIC VOID
Stop (VOID)
{
  Low (SDA);
  High (SCL);
  High (SDA);
}

STATIC BOOLEAN
Send (UINT8 Value)
{
  UINTN    i;
  BOOLEAN  Ack;

  for (i = 0; i < 8; i++, Value <<= 1) {
    if ((Value & 0x80) == 0) {
      Low (SDA);
    } else if (!High (SDA)) {
      return FALSE;                     /* somebody else is on the bus */
    }

    if (!High (SCL)) {
      return FALSE;
    }

    Low (SCL);
  }

  Ack = !High (SDA);
  if (!High (SCL)) {
    return FALSE;
  }

  Ack = Ack && !SnowGpioRead (GPB3, SDA);
  Low (SCL);
  return Ack;
}

STATIC BOOLEAN
ReadRegister (UINT8 Register, UINT8 *Value)
{
  UINTN    i;
  BOOLEAN  Ok;

  Ok = Start () && Send (PMIC_ADDRESS << 1) && Send (Register) && Start () && Send ((PMIC_ADDRESS << 1) | 1);
  High (SDA);
  for (i = 0, *Value = 0; Ok && (i < 8); i++) {
    Ok     = High (SCL);
    *Value = (UINT8)((*Value << 1) | (SnowGpioRead (GPB3, SDA) ? 1 : 0));
    Low (SCL);
  }

  if (Ok) {
    High (SDA);                         /* no more */
    High (SCL);
    Low (SCL);
  }

  Stop ();
  return Ok;
}

STATIC BOOLEAN
WriteRegister (UINT8 Register, UINT8 Value)
{
  BOOLEAN  Ok;

  Ok = Start () && Send (PMIC_ADDRESS << 1) && Send (Register) && Send (Value);
  Stop ();
  return Ok;
}

/* What was found and done, for the screen. */
CONST CHAR16 *
SnowWifiClockOn (VOID)
{
  STATIC CHAR16  Text[80];
  CONST CHAR16   *Result;
  EFI_TPL        Tpl;
  UINT8          Before = 0;
  UINT8          Again  = 0;
  UINT8          After  = 0;

  Tpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  MmioOr32 (GPB3 + GPIO_PUD, 0xF);
  if (!High (SDA) || !High (SCL)) {
    Result = L"bus busy, left alone";
  } else if (!ReadRegister (PMIC_REG_32KHZ, &Before) || !ReadRegister (PMIC_REG_32KHZ, &Again) ||
             (Before != Again) || (Before == 0xFF))
  {
    Result = L"no sensible answer, left alone";
  } else if ((Before & EN_32KHZ_PMIC) != 0) {
    After  = Before;
    Result = L"was on already";
  } else if (!WriteRegister (PMIC_REG_32KHZ, Before | EN_32KHZ_PMIC) || !ReadRegister (PMIC_REG_32KHZ, &After) ||
             (After != (Before | EN_32KHZ_PMIC)))
  {
    Result = L"did not switch on";
  } else {
    Result = L"switched on";
  }

  SnowGpioSetFunction (GPB3, SDA, FUNCTION_I2C);
  SnowGpioSetFunction (GPB3, SCL, FUNCTION_I2C);
  gBS->RestoreTPL (Tpl);

  UnicodeSPrint (Text, sizeof (Text), L"Wi-Fi clock: %s (%02x, %02x)\r\n", Result, Before, After);
  return Text;
}
