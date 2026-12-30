/** @file
  Exynos UART3 (already set up by U-Boot, 115200n8). With SNOW_FB_DEBUG the
  output is mirrored to the screen, since Snow has no accessible UART header.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Base.h>
#include <Library/SerialPortLib.h>
#include <Snow.h>

#define UART_UFCON    0x08
#define UART_UTRSTAT  0x10
#define UART_UFSTAT   0x18
#define UART_UTXH     0x20
#define UART_URXH     0x24

#if defined (SNOW_FB_DEBUG) && !defined (SNOW_UART_ONLY)
#include "Font.h"

#define CON_MAGIC  0x534E4F57U
#define CON_COLS   (SNOW_FB_WIDTH / 8)
#define CON_ROWS   (SNOW_FB_HEIGHT / 19)

STATIC VOID
FbClearRow (UINT32 Row)
{
  UINTN  Offset;
  UINTN  End;

  End = (Row + 1) * 19 * SNOW_FB_WIDTH;
  for (Offset = Row * 19 * SNOW_FB_WIDTH; Offset < End; Offset++) {
    MmioWrite32 (SNOW_FB_BASE + Offset * 4, 0);
  }
}

STATIC VOID
FbPutChar (CHAR8 C)
{
  UINT32  Col;
  UINT32  Row;
  UINTN   X;
  UINTN   Y;
  UINT8   Bits;

  if (MmioRead32 (SNOW_SCRATCH_CON_MAGIC) != CON_MAGIC) {
    MmioWrite32 (SNOW_SCRATCH_CON_MAGIC, CON_MAGIC);
    MmioWrite32 (SNOW_SCRATCH_CON_COL, 0);
    MmioWrite32 (SNOW_SCRATCH_CON_ROW, 1);
  }

  Col = MmioRead32 (SNOW_SCRATCH_CON_COL);
  Row = MmioRead32 (SNOW_SCRATCH_CON_ROW);

  if (C == '\r') {
    Col = 0;
  } else if ((C == '\n') || (Col >= CON_COLS)) {
    Col = 0;
    Row = (Row + 1 >= CON_ROWS) ? 1 : Row + 1;
    FbClearRow (Row);
    /* Keep a blank row under the newest line, so a wrapped screen is readable. */
    FbClearRow ((Row + 1 >= CON_ROWS) ? 1 : Row + 1);
  }

  if ((C >= 0x20) && (C < 0x7F)) {
    for (Y = 0; Y < 19; Y++) {
      Bits = mFont[C - 0x20][Y];
      for (X = 0; X < 8; X++) {
        MmioWrite32 (
          SNOW_FB_BASE + ((Row * 19 + Y) * SNOW_FB_WIDTH + Col * 8 + X) * 4,
          (Bits & (0x80 >> X)) ? 0x00C0C0C0 : 0
          );
      }
    }

    Col++;
  }

  MmioWrite32 (SNOW_SCRATCH_CON_COL, Col);
  MmioWrite32 (SNOW_SCRATCH_CON_ROW, Row);
}

#endif

RETURN_STATUS
EFIAPI
SerialPortInitialize (VOID)
{
  return RETURN_SUCCESS;
}

UINTN
EFIAPI
SerialPortWrite (IN UINT8 *Buffer, IN UINTN NumberOfBytes)
{
  UINTN  i;
  UINTN  Timeout;

  for (i = 0; i < NumberOfBytes; i++) {
    for (Timeout = 100000; Timeout != 0; Timeout--) {
      if ((MmioRead32 (EXYNOS_UART3_BASE + UART_UFCON) & 1) != 0) {
        if ((MmioRead32 (EXYNOS_UART3_BASE + UART_UFSTAT) & BIT24) == 0) {
          break;
        }
      } else if ((MmioRead32 (EXYNOS_UART3_BASE + UART_UTRSTAT) & BIT1) != 0) {
        break;
      }
    }

    MmioWrite8 (EXYNOS_UART3_BASE + UART_UTXH, Buffer[i]);
 #if defined (SNOW_FB_DEBUG) && !defined (SNOW_UART_ONLY)
    FbPutChar ((CHAR8)Buffer[i]);
 #endif
  }

  return NumberOfBytes;
}

BOOLEAN
EFIAPI
SerialPortPoll (VOID)
{
  if ((MmioRead32 (EXYNOS_UART3_BASE + UART_UFCON) & 1) != 0) {
    return (MmioRead32 (EXYNOS_UART3_BASE + UART_UFSTAT) & 0x1FF) != 0;
  }

  return (MmioRead32 (EXYNOS_UART3_BASE + UART_UTRSTAT) & BIT0) != 0;
}

UINTN
EFIAPI
SerialPortRead (OUT UINT8 *Buffer, IN UINTN NumberOfBytes)
{
  UINTN  i;

  for (i = 0; i < NumberOfBytes; i++) {
    while (!SerialPortPoll ()) {
    }

    Buffer[i] = MmioRead8 (EXYNOS_UART3_BASE + UART_URXH);
  }

  return NumberOfBytes;
}

RETURN_STATUS
EFIAPI
SerialPortSetControl (IN UINT32 Control)
{
  return RETURN_UNSUPPORTED;
}

RETURN_STATUS
EFIAPI
SerialPortGetControl (OUT UINT32 *Control)
{
  *Control = SerialPortPoll () ? 0 : EFI_SERIAL_INPUT_BUFFER_EMPTY;
  return RETURN_SUCCESS;
}

RETURN_STATUS
EFIAPI
SerialPortSetAttributes (
  IN OUT UINT64              *BaudRate,
  IN OUT UINT32              *ReceiveFifoDepth,
  IN OUT UINT32              *Timeout,
  IN OUT EFI_PARITY_TYPE     *Parity,
  IN OUT UINT8               *DataBits,
  IN OUT EFI_STOP_BITS_TYPE  *StopBits
  )
{
  *BaudRate         = 115200;
  *ReceiveFifoDepth = 16;
  *Timeout          = 0;
  *Parity           = NoParity;
  *DataBits         = 8;
  *StopBits         = OneStopBit;
  return RETURN_SUCCESS;
}
