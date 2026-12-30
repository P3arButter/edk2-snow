/** @file
  ChromeOS EC keyboard scan over I2C4 (protocol version 2), bit-banged on the
  bus pins (the I2C controller dropped out of master mode on real hardware),
  with the GPIO arbitration Snow uses to share that bus with the EC.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Snow.h>
#include "CrosEc.h"

#define EC_ADDR              0x1E
#define EC_CMD_PROTO_V0      0xDC
#define EC_CMD_MKBP_STATE    0x60

/* I2C4 bus pins, used as GPIOs. */
#define I2C_GPIO_BANK  (EXYNOS_GPIO_PART1 + 0x40)    /* GPA2 */
#define SDA_PIN        0
#define SCL_PIN        1
#define HALF_BIT_US    5
#define EC_INT_PIN     6                             /* GPX1 */

STATIC BOOLEAN  mStretched;   /* the EC held SCL low past the timeout */
STATIC BOOLEAN  mFailing;

/* Arbitration: we claim on GPF0_3, the EC claims on GPE0_4; both active low. */
#define AP_CLAIM_PIN  3
#define EC_CLAIM_PIN  4

/* Where the last transfer failed. Printed only after it has finished. */
STATIC CONST CHAR8  *mFailWhere;
STATIC UINT32       mFailValue;
STATIC UINT32       mFailLines;

STATIC VOID
Fail (CONST CHAR8 *Where, UINT32 Value)
{
  if (mFailWhere == NULL) {
    mFailWhere = Where;
    mFailValue = Value;
    mFailLines = MmioRead32 (I2C_GPIO_BANK + GPIO_DAT) & 3;
  }
}

STATIC VOID
Release (VOID)
{
  SnowGpioWrite (EXYNOS_GPIO_F0, AP_CLAIM_PIN, TRUE);
}

STATIC BOOLEAN
Claim (VOID)
{
  UINTN  Try;
  UINTN  i;

  for (Try = 0; Try < 3; Try++) {
    SnowGpioWrite (EXYNOS_GPIO_F0, AP_CLAIM_PIN, FALSE);
    MicroSecondDelay (10);
    for (i = 0; i < 30; i++) {
      if (SnowGpioRead (EXYNOS_GPIO_E0, EC_CLAIM_PIN)) {
        return TRUE;
      }

      MicroSecondDelay (100);
    }

    Release ();
    MicroSecondDelay (1000);
  }

  return FALSE;
}

VOID
CrosEcInit (VOID)
{
  Release ();
  SnowGpioSetFunction (EXYNOS_GPIO_F0, AP_CLAIM_PIN, 1);      /* output */
  SnowGpioSetFunction (EXYNOS_GPIO_E0, EC_CLAIM_PIN, 0);      /* input  */
  MmioAndThenOr32 (EXYNOS_GPIO_E0 + GPIO_PUD, ~(3U << (EC_CLAIM_PIN * 2)), 3U << (EC_CLAIM_PIN * 2));
  SnowGpioSetFunction (EXYNOS_GPIO_X1, EC_INT_PIN, 0);
}

/* Open drain: drive low as an output, release as an input with pull-up. */
STATIC VOID
Low (UINTN Pin)
{
  SnowGpioWrite (I2C_GPIO_BANK, Pin, FALSE);
  SnowGpioSetFunction (I2C_GPIO_BANK, Pin, 1);
  MicroSecondDelay (HALF_BIT_US);
}

STATIC VOID
High (UINTN Pin)
{
  SnowGpioSetFunction (I2C_GPIO_BANK, Pin, 0);
  MicroSecondDelay (HALF_BIT_US);
}

/* Release SCL and wait out any clock stretching by the EC. */
STATIC BOOLEAN
SclHigh (VOID)
{
  UINTN  i;

  High (SCL_PIN);
  for (i = 0; !SnowGpioRead (I2C_GPIO_BANK, SCL_PIN); i++) {
    if (i == 3500) {
      mStretched = TRUE;
      return FALSE;
    }

    MicroSecondDelay (10);
  }

  return TRUE;
}

STATIC BOOLEAN
BusStart (VOID)
{
  High (SDA_PIN);
  if (!SclHigh ()) {
    return FALSE;
  }

  Low (SDA_PIN);
  Low (SCL_PIN);
  return TRUE;
}

STATIC VOID
BusStop (VOID)
{
  Low (SDA_PIN);
  SclHigh ();
  High (SDA_PIN);
}

/* Returns TRUE if the byte was acknowledged. */
STATIC BOOLEAN
SendByte (UINT8 Byte)
{
  UINTN    i;
  BOOLEAN  Ack;

  for (i = 0; i < 8; i++, Byte <<= 1) {
    if ((Byte & 0x80) != 0) {
      High (SDA_PIN);
    } else {
      Low (SDA_PIN);
    }

    if (!SclHigh ()) {
      return FALSE;
    }

    Low (SCL_PIN);
  }

  High (SDA_PIN);
  if (!SclHigh ()) {
    return FALSE;
  }

  Ack = !SnowGpioRead (I2C_GPIO_BANK, SDA_PIN);
  Low (SCL_PIN);
  return Ack;
}

STATIC BOOLEAN
ReceiveByte (UINT8 *Byte, BOOLEAN Ack)
{
  UINTN  i;
  UINT8  Value;

  Value = 0;
  High (SDA_PIN);
  for (i = 0; i < 8; i++) {
    if (!SclHigh ()) {
      return FALSE;
    }

    Value = (UINT8)((Value << 1) | (SnowGpioRead (I2C_GPIO_BANK, SDA_PIN) ? 1 : 0));
    Low (SCL_PIN);
  }

  if (Ack) {
    Low (SDA_PIN);
  }

  if (!SclHigh ()) {
    return FALSE;
  }

  Low (SCL_PIN);
  High (SDA_PIN);
  *Byte = Value;
  return TRUE;
}

/*
 * The command and the reply are two separate transactions with a STOP between
 * them, as ChromeOS U-Boot does it. No repeated start.
 */
STATIC BOOLEAN
Xfer (CONST UINT8 *Out, UINTN OutLen, UINT8 *In, UINTN InLen)
{
  UINTN    i;
  BOOLEAN  Ok;

  MmioAndThenOr32 (I2C_GPIO_BANK + GPIO_PUD, ~0xFU, 0xFU);   /* pull-ups */
  High (SDA_PIN);
  High (SCL_PIN);

  /*
   * Only if the EC is still holding SDA, clock it out. Never send a bare
   * START/STOP on an idle bus: the EC's STM32 I2C block mishandles it.
   */
  if (!SnowGpioRead (I2C_GPIO_BANK, SDA_PIN)) {
    for (i = 0; (i < 9) && !SnowGpioRead (I2C_GPIO_BANK, SDA_PIN); i++) {
      Low (SCL_PIN);
      SclHigh ();
    }

    Low (SCL_PIN);
    BusStop ();
  }

  Ok = BusStart () && SendByte (EC_ADDR << 1);
  if (!Ok) {
    Fail ("address", 0);
  }

  for (i = 0; Ok && (i < OutLen); i++) {
    Ok = SendByte (Out[i]);
    if (!Ok) {
      Fail ("write, byte", (UINT32)i);
    }
  }

  if (Ok) {
    BusStop ();
    /* Give the EC's STOP interrupt time to run before addressing it again. */
    MicroSecondDelay (1000);
    Ok = BusStart () && SendByte ((EC_ADDR << 1) | 1);
    if (!Ok) {
      Fail ("read address", 0);
    }
  }

  for (i = 0; Ok && (i < InLen); i++) {
    Ok = ReceiveByte (&In[i], i + 1 < InLen);
    if (!Ok) {
      Fail ("read, byte", (UINT32)i);
    }
  }

  BusStop ();

  return Ok;
}

BOOLEAN
CrosEcPending (VOID)
{
  return !SnowGpioRead (EXYNOS_GPIO_X1, EC_INT_PIN);
}

EFI_STATUS
CrosEcScan (OUT UINT8 Columns[EC_COLUMNS])
{
  /* version, command, length, checksum */
  UINT8    Out[4] = { EC_CMD_PROTO_V0, EC_CMD_MKBP_STATE, 0, (UINT8)(EC_CMD_PROTO_V0 + EC_CMD_MKBP_STATE) };
  /* result, length, data[13], checksum */
  UINT8    In[2 + EC_COLUMNS + 1];
  UINT8    Sum;
  UINTN    i;
  BOOLEAN  Ok;
  EFI_TPL  Tpl;
  STATIC UINTN  Reports;

  if (!Claim ()) {
    return EFI_NOT_READY;
  }

  /*
   * The EC firmware waits inside its interrupt handler for each byte, so
   * nothing may interrupt us part way through a command.
   */
  mStretched = FALSE;
  mFailWhere = NULL;
  Tpl        = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  Ok         = Xfer (Out, sizeof (Out), In, sizeof (In));
  gBS->RestoreTPL (Tpl);
  Release ();

  if (!Ok) {
    mFailing = TRUE;
    if (Reports < 6) {
      Reports++;
      DEBUG ((DEBUG_WARN, "SnowKbd: EC transfer failed: %a %x lines %x stretch %d\n", mFailWhere, mFailValue, mFailLines, mStretched));
    }
  } else if (mFailing) {
    mFailing = FALSE;
    DEBUG ((DEBUG_WARN, "SnowKbd: EC answering again\n"));
  }

  if (Ok && ((In[0] != 0) || (In[1] != EC_COLUMNS))) {
    Fail ("reply", ((UINT32)In[0] << 8) | In[1]);
  }

  if (!Ok || (In[0] != 0) || (In[1] != EC_COLUMNS)) {
    return EFI_DEVICE_ERROR;
  }

  for (Sum = 0, i = 0; i < sizeof (In) - 1; i++) {
    Sum = (UINT8)(Sum + In[i]);
  }

  if (Sum != In[sizeof (In) - 1]) {
    return EFI_CRC_ERROR;
  }

  CopyMem (Columns, &In[2], EC_COLUMNS);
  return EFI_SUCCESS;
}

VOID
CrosEcStop (VOID)
{
  Release ();
}
