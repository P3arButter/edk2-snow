/** @file
  EFI_MMC_HOST_PROTOCOL for the Synopsys DesignWare MMC controllers of the
  Exynos 5250, in PIO mode. Pinmux, clock gates and dividers are inherited
  from U-Boot, which sets up both slots at boot.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>
#include <Protocol/DevicePath.h>
#include <Protocol/MmcHost.h>
#include <Library/BaseLib.h>
#include <Library/DebugLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Snow.h>

#define CTRL       0x00
#define PWREN      0x04
#define CLKDIV     0x08
#define CLKSRC     0x0C
#define CLKENA     0x10
#define TMOUT      0x14
#define CTYPE      0x18
#define BLKSIZ     0x1C
#define BYTCNT     0x20
#define INTMASK    0x24
#define CMDARG     0x28
#define CMD        0x2C
#define RESP0      0x30
#define RINTSTS    0x44
#define STATUS     0x48
#define CDETECT    0x50
#define BMOD       0x80
#define CLKSEL     0x9C
#define UHS_REG    0x74
#define FIFO       0x200

#define INT_RE     BIT1
#define INT_CDONE  BIT2
#define INT_DTO    BIT3
#define INT_RCRC   BIT6
#define INT_DCRC   BIT7
#define INT_RTO    BIT8
#define INT_DRTO   BIT9
#define INT_HTO    BIT10
#define INT_FRUN   BIT11
#define INT_HLE    BIT12
#define INT_SBE    BIT13
#define INT_EBE    BIT15
#define DATA_ERR   (INT_DCRC | INT_DRTO | INT_HTO | INT_FRUN | INT_SBE | INT_EBE)

#define CMD_RESP       BIT6
#define CMD_LONG       BIT7
#define CMD_CRC        BIT8
#define CMD_DATA       BIT9
#define CMD_WRITE      BIT10
#define CMD_PRV_WAIT   BIT13
#define CMD_INIT       BIT15
#define CMD_UPD_CLK    BIT21
#define CMD_HOLD       BIT29
#define CMD_START      BIT31

/*
  Upper bound for the card interface clock after CLKSEL division; matches what
  U-Boot assumes. A slower real clock only makes the card clock slower.
*/
#define CIU_HZ     100000000U
#define FIFO_DEPTH 32U

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  UINT8                       Slot;
  EFI_DEVICE_PATH_PROTOCOL    End;
} MMC_DEVICE_PATH_SNOW;
#pragma pack()

typedef struct {
  EFI_MMC_HOST_PROTOCOL    Host;
  EFI_HANDLE               Handle;
  UINTN                    Base;
  BOOLEAN                  Removable;
  UINT32                   ClkSel;        /* drive/sample phase, CIU divider */
  MMC_DEVICE_PATH_SNOW     Path;
  UINT32                   PendingCmd;    /* data command awaiting a buffer */
  UINT32                   PendingArg;
} SNOW_MMC;

STATIC SNOW_MMC  *ToMmc (EFI_MMC_HOST_PROTOCOL *This)
{
  return BASE_CR (This, SNOW_MMC, Host);
}

STATIC BOOLEAN
WaitClear (UINTN Reg, UINT32 Mask)
{
  UINTN  i;

  for (i = 0; i < 100000; i++) {
    if ((MmioRead32 (Reg) & Mask) == 0) {
      return TRUE;
    }

    MicroSecondDelay (10);
  }

  return FALSE;
}

STATIC EFI_STATUS
UpdateClock (SNOW_MMC *M)
{
  MmioWrite32 (M->Base + CMDARG, 0);
  MmioWrite32 (M->Base + CMD, CMD_START | CMD_UPD_CLK | CMD_PRV_WAIT | CMD_HOLD);
  return WaitClear (M->Base + CMD, CMD_START) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}

STATIC EFI_STATUS
SetClock (SNOW_MMC *M, UINT32 Hz)
{
  UINT32  Div;

  Div = (CIU_HZ + 2 * Hz - 1) / (2 * Hz);
  Div = MIN (MAX (Div, 1), 255);

  MmioWrite32 (M->Base + CLKENA, 0);
  UpdateClock (M);
  MmioWrite32 (M->Base + CLKSRC, 0);
  MmioWrite32 (M->Base + CLKDIV, Div);
  UpdateClock (M);
  MmioWrite32 (M->Base + CLKENA, 1);
  return UpdateClock (M);
}

STATIC VOID
ResetController (SNOW_MMC *M, UINT32 Bits)
{
  MmioOr32 (M->Base + CTRL, Bits);
  WaitClear (M->Base + CTRL, Bits);
}

/* Issue a command and wait for command-done. */
STATIC EFI_STATUS
Issue (SNOW_MMC *M, UINT32 Flags, UINT32 Arg, BOOLEAN HasResponse)
{
  UINT32  Ints;
  UINTN   i;

  MmioWrite32 (M->Base + RINTSTS, 0xFFFFFFFF);
  MmioWrite32 (M->Base + CMDARG, Arg);
  MmioWrite32 (M->Base + CMD, Flags | CMD_START | CMD_HOLD);

  for (i = 0; i < 20000; i++) {   /* >= 100 ms; hardware RTO is faster */
    Ints = MmioRead32 (M->Base + RINTSTS);
    if ((Ints & INT_HLE) != 0) {
      return EFI_DEVICE_ERROR;
    }

    if ((Ints & INT_CDONE) != 0) {
      if (HasResponse && ((Ints & INT_RTO) != 0)) {
        return EFI_TIMEOUT;
      }

      if (((Flags & CMD_CRC) != 0) && ((Ints & (INT_RCRC | INT_RE)) != 0)) {
        return EFI_CRC_ERROR;
      }

      return EFI_SUCCESS;
    }

    MicroSecondDelay (5);
  }

  return EFI_TIMEOUT;
}

STATIC UINT32
CommandFlags (MMC_CMD Cmd)
{
  UINT32  Flags = MMC_GET_INDX (Cmd);

  if ((Cmd & MMC_CMD_WAIT_RESPONSE) != 0) {
    Flags |= CMD_RESP;
    if ((Cmd & MMC_CMD_NO_CRC_RESPONSE) == 0) {
      Flags |= CMD_CRC;
    }
  }

  if ((Cmd & MMC_CMD_LONG_RESPONSE) != 0) {
    Flags |= CMD_RESP | CMD_LONG;
  }

  return Flags;
}

STATIC BOOLEAN
IsDataCommand (UINT32 Index, UINT32 Arg)
{
  switch (Index) {
    case 17:
    case 18:
    case 24:
    case 25:
    case 51:                                    /* ACMD51: SCR */
      return TRUE;
    case 8:                                     /* eMMC EXT_CSD, not SD IF_COND */
      return Arg == 0;
    case 6:                                     /* SD SWITCH_FUNC only */
      return (Arg & 0x00FFF000) == 0x00FFF000;
    default:
      return FALSE;
  }
}

STATIC BOOLEAN EFIAPI
MmcIsCardPresent (IN EFI_MMC_HOST_PROTOCOL *This)
{
  SNOW_MMC  *M = ToMmc (This);

  return !M->Removable || ((MmioRead32 (M->Base + CDETECT) & 1) == 0);
}

STATIC BOOLEAN EFIAPI
MmcIsReadOnly (IN EFI_MMC_HOST_PROTOCOL *This)
{
  return FALSE;
}

STATIC EFI_STATUS EFIAPI
MmcBuildDevicePath (IN EFI_MMC_HOST_PROTOCOL *This, OUT EFI_DEVICE_PATH_PROTOCOL **DevicePath)
{
  EFI_DEVICE_PATH_PROTOCOL  *Node;
  SNOW_MMC                  *M = ToMmc (This);

  Node = NULL;
  gBS->AllocatePool (EfiBootServicesData, sizeof (M->Path) - sizeof (M->Path.End), (VOID **)&Node);
  if (Node == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  gBS->CopyMem (Node, &M->Path, sizeof (M->Path) - sizeof (M->Path.End));
  *DevicePath = Node;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI
MmcNotifyState (IN EFI_MMC_HOST_PROTOCOL *This, IN MMC_STATE State)
{
  SNOW_MMC  *M = ToMmc (This);

  if (State != MmcHwInitializationState) {
    return EFI_SUCCESS;
  }

  M->PendingCmd = 0;
  MmioWrite32 (M->Base + PWREN, 1);
  ResetController (M, BIT0 | BIT1 | BIT2);
  MmioAnd32 (M->Base + CTRL, ~(UINT32)(BIT25 | BIT5 | BIT4));   /* PIO, no DMA */
  MmioWrite32 (M->Base + BMOD, BIT0);
  MmioWrite32 (M->Base + INTMASK, 0);
  MmioWrite32 (M->Base + RINTSTS, 0xFFFFFFFF);
  MmioWrite32 (M->Base + TMOUT, 0xFFFFFFFF);
  /* U-Boot only sets this for a slot it has read from, so set it ourselves. */
  MmioWrite32 (M->Base + CLKSEL, M->ClkSel);
  MmioWrite32 (M->Base + UHS_REG, 0);
  MmioWrite32 (M->Base + CTYPE, 0);
  return SetClock (M, 400000);
}

STATIC EFI_STATUS EFIAPI
MmcSendCommand (IN EFI_MMC_HOST_PROTOCOL *This, IN MMC_CMD Cmd, IN UINT32 Argument)
{
  SNOW_MMC  *M     = ToMmc (This);
  UINT32    Index  = MMC_GET_INDX (Cmd);
  UINT32    Flags  = CommandFlags (Cmd);

  if (IsDataCommand (Index, Argument)) {
    /* The transfer length is only known in Read/WriteBlockData. */
    M->PendingCmd = Flags;
    M->PendingArg = Argument;
    return EFI_SUCCESS;
  }

  if (Index == 0) {
    Flags |= CMD_INIT;
  }

  if (Index == 12) {
    Flags |= BIT14;                             /* stop/abort */
  } else if (Index != 0 && Index != 13) {
    Flags |= CMD_PRV_WAIT;
  }

  return Issue (M, Flags, Argument, (Flags & CMD_RESP) != 0);
}

STATIC EFI_STATUS EFIAPI
MmcReceiveResponse (IN EFI_MMC_HOST_PROTOCOL *This, IN MMC_RESPONSE_TYPE Type, IN UINT32 *Buffer)
{
  SNOW_MMC  *M = ToMmc (This);

  if (Buffer == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Buffer[0] = MmioRead32 (M->Base + RESP0);
  if ((Type == MMC_RESPONSE_TYPE_R2) || (Type == MMC_RESPONSE_TYPE_CID) || (Type == MMC_RESPONSE_TYPE_CSD)) {
    Buffer[1] = MmioRead32 (M->Base + RESP0 + 4);
    Buffer[2] = MmioRead32 (M->Base + RESP0 + 8);
    Buffer[3] = MmioRead32 (M->Base + RESP0 + 12);
  }

  return EFI_SUCCESS;
}

STATIC EFI_STATUS
Transfer (SNOW_MMC *M, UINTN Length, UINT32 *Buffer, BOOLEAN Write)
{
  EFI_STATUS  Status;
  UINTN       Words;
  UINT32      Ints;
  UINT32      Count;
  UINTN       Idle;

  if ((M->PendingCmd == 0) || (Length == 0) || ((Length & 3) != 0)) {
    return EFI_INVALID_PARAMETER;
  }

  if (!WaitClear (M->Base + STATUS, BIT9)) {    /* card busy */
    return EFI_TIMEOUT;
  }

  ResetController (M, BIT1);                    /* FIFO reset */
  MmioWrite32 (M->Base + BLKSIZ, (UINT32)MIN (Length, 512));
  MmioWrite32 (M->Base + BYTCNT, (UINT32)Length);

  Status = Issue (
             M,
             M->PendingCmd | CMD_DATA | CMD_PRV_WAIT | (Write ? CMD_WRITE : 0),
             M->PendingArg,
             TRUE
             );
  M->PendingCmd = 0;
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Words = Length / 4;
  Idle  = 0;
  while (Idle < 500000) {
    Ints = MmioRead32 (M->Base + RINTSTS);
    if ((Ints & DATA_ERR) != 0) {
      DEBUG ((DEBUG_ERROR, "SnowMmc: data error %08x\n", Ints));
      ResetController (M, BIT0 | BIT1);
      return EFI_DEVICE_ERROR;
    }

    Count = (MmioRead32 (M->Base + STATUS) >> 17) & 0x1FFF;
    if (Write) {
      Count = (Count < FIFO_DEPTH) ? FIFO_DEPTH - Count : 0;
    }

    Count = (UINT32)MIN (Count, Words);
    if (Count != 0) {
      Idle   = 0;
      Words -= Count;
      while (Count-- != 0) {
        if (Write) {
          MmioWrite32 (M->Base + FIFO, ReadUnaligned32 (Buffer++));
        } else {
          WriteUnaligned32 (Buffer++, MmioRead32 (M->Base + FIFO));
        }
      }
    } else if ((Words == 0) && ((Ints & INT_DTO) != 0)) {
      return (!Write || WaitClear (M->Base + STATUS, BIT9)) ? EFI_SUCCESS : EFI_TIMEOUT;
    } else {
      Idle++;
      MicroSecondDelay (2);
    }
  }

  ResetController (M, BIT0 | BIT1);
  return EFI_TIMEOUT;
}

STATIC EFI_STATUS EFIAPI
MmcReadBlockData (IN EFI_MMC_HOST_PROTOCOL *This, IN EFI_LBA Lba, IN UINTN Length, OUT UINT32 *Buffer)
{
  return Transfer (ToMmc (This), Length, Buffer, FALSE);
}

STATIC EFI_STATUS EFIAPI
MmcWriteBlockData (IN EFI_MMC_HOST_PROTOCOL *This, IN EFI_LBA Lba, IN UINTN Length, IN UINT32 *Buffer)
{
  return Transfer (ToMmc (This), Length, Buffer, TRUE);
}

STATIC EFI_STATUS EFIAPI
MmcSetIos (IN EFI_MMC_HOST_PROTOCOL *This, IN UINT32 Freq, IN UINT32 Width, IN UINT32 Timing)
{
  SNOW_MMC  *M = ToMmc (This);

  if ((Timing != EMMCBACKWARD) && (Timing != EMMCHS26) && (Timing != EMMCHS52)) {
    return EFI_UNSUPPORTED;
  }

  if (Width == 8) {
    MmioWrite32 (M->Base + CTYPE, BIT16);
  } else {
    MmioWrite32 (M->Base + CTYPE, Width == 4 ? BIT0 : 0);
  }

  /* Stay at <=25 MHz: valid with U-Boot's sample phase in every card mode. */
  return (Freq == 0) ? EFI_SUCCESS : SetClock (M, MIN (Freq, 25000000));
}

STATIC BOOLEAN EFIAPI
MmcIsMultiBlock (IN EFI_MMC_HOST_PROTOCOL *This)
{
  return TRUE;
}

STATIC CONST EFI_MMC_HOST_PROTOCOL  mHostTemplate = {
  MMC_HOST_PROTOCOL_REVISION,
  MmcIsCardPresent,
  MmcIsReadOnly,
  MmcBuildDevicePath,
  MmcNotifyState,
  MmcSendCommand,
  MmcReceiveResponse,
  MmcReadBlockData,
  MmcWriteBlockData,
  MmcSetIos,
  MmcIsMultiBlock
};

STATIC SNOW_MMC  mMmc[2];

EFI_STATUS
EFIAPI
SnowMmcEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  STATIC CONST EFI_GUID  Guid = { 0x5c2b4d0e, 0x1d0a, 0x4c59, { 0x9a, 0x2e, 0x53, 0x6e, 0x6f, 0x77, 0x53, 0x44 } };
  UINTN                  i;
  EFI_STATUS             Status;

  mMmc[0].Base      = EXYNOS_MMC0_BASE;
  mMmc[1].Base      = EXYNOS_MMC2_BASE;
  mMmc[1].Removable = TRUE;
  mMmc[0].ClkSel    = 0x03030001;     /* U-Boot s5p_mshc.c values */
  mMmc[1].ClkSel    = 0x03020001;

  for (i = 0; i < ARRAY_SIZE (mMmc); i++) {
    SNOW_MMC  *M = &mMmc[i];

    gBS->CopyMem (&M->Host, (VOID *)&mHostTemplate, sizeof (M->Host));
    M->Path.Vendor.Header.Type    = HARDWARE_DEVICE_PATH;
    M->Path.Vendor.Header.SubType = HW_VENDOR_DP;
    M->Path.Vendor.Header.Length[0] = sizeof (VENDOR_DEVICE_PATH) + 1;
    gBS->CopyMem (&M->Path.Vendor.Guid, (VOID *)&Guid, sizeof (Guid));
    M->Path.Slot = (UINT8)i;

    Status = gBS->InstallMultipleProtocolInterfaces (&M->Handle, &gEmbeddedMmcHostProtocolGuid, &M->Host, NULL);
    ASSERT_EFI_ERROR (Status);
  }

  return EFI_SUCCESS;
}
