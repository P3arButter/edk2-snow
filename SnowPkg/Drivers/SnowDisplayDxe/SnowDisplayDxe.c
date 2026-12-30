/** @file
  GOP on the FIMD window that U-Boot already set up (1366x768 eDP panel).
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <PiDxe.h>
#include <Protocol/DevicePath.h>
#include <Protocol/GraphicsOutput.h>
#include <Library/DebugLib.h>
#include <Library/FrameBufferBltLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Snow.h>

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} DISPLAY_DEVICE_PATH;
#pragma pack()

STATIC DISPLAY_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x5c2b4d0e, 0x1d0a, 0x4c59, { 0x9a, 0x2e, 0x53, 0x6e, 0x6f, 0x77, 0x46, 0x42 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

STATIC EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  mInfo = {
  0, SNOW_FB_WIDTH, SNOW_FB_HEIGHT, PixelBlueGreenRedReserved8BitPerColor, { 0 }, SNOW_FB_WIDTH
};

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE  mMode = {
  1, 0, &mInfo, sizeof (mInfo), SNOW_FB_BASE, SNOW_FB_SIZE
};

STATIC FRAME_BUFFER_CONFIGURE  *mConfig;
STATIC EFI_HANDLE              mHandle;

STATIC EFI_STATUS
EFIAPI
QueryMode (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL           *This,
  IN UINT32                                 ModeNumber,
  OUT UINTN                                 *SizeOfInfo,
  OUT EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  **Info
  )
{
  if ((ModeNumber != 0) || (SizeOfInfo == NULL) || (Info == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  *Info = AllocateCopyPool (sizeof (mInfo), &mInfo);
  if (*Info == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  *SizeOfInfo = sizeof (mInfo);
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
EFIAPI
Blt (
  IN EFI_GRAPHICS_OUTPUT_PROTOCOL       *This,
  IN OUT EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *BltBuffer  OPTIONAL,
  IN EFI_GRAPHICS_OUTPUT_BLT_OPERATION  Operation,
  IN UINTN                              SourceX,
  IN UINTN                              SourceY,
  IN UINTN                              DestinationX,
  IN UINTN                              DestinationY,
  IN UINTN                              Width,
  IN UINTN                              Height,
  IN UINTN                              Delta  OPTIONAL
  )
{
  RETURN_STATUS  Status;
  EFI_TPL        Tpl;

  Tpl    = gBS->RaiseTPL (TPL_NOTIFY);
  Status = FrameBufferBlt (mConfig, BltBuffer, Operation, SourceX, SourceY, DestinationX, DestinationY, Width, Height, Delta);
  gBS->RestoreTPL (Tpl);
  return Status;
}

STATIC EFI_STATUS
EFIAPI
SetMode (IN EFI_GRAPHICS_OUTPUT_PROTOCOL *This, IN UINT32 ModeNumber)
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Black = { 0 };

  if (ModeNumber != 0) {
    return EFI_UNSUPPORTED;
  }

  SnowFimdEnable ();
  return Blt (This, &Black, EfiBltVideoFill, 0, 0, 0, 0, SNOW_FB_WIDTH, SNOW_FB_HEIGHT, 0);
}

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL  mGop = { QueryMode, SetMode, Blt, &mMode };

EFI_STATUS
EFIAPI
SnowDisplayEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  UINTN          Size = 0;
  RETURN_STATUS  Status;

  Status = FrameBufferBltConfigure ((VOID *)(UINTN)SNOW_FB_BASE, &mInfo, NULL, &Size);
  if (Status != RETURN_BUFFER_TOO_SMALL) {
    return EFI_DEVICE_ERROR;
  }

  mConfig = AllocatePool (Size);
  if (mConfig == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  Status = FrameBufferBltConfigure ((VOID *)(UINTN)SNOW_FB_BASE, &mInfo, mConfig, &Size);
  ASSERT_RETURN_ERROR (Status);

  SnowFimdEnable ();

  return gBS->InstallMultipleProtocolInterfaces (
                &mHandle,
                &gEfiDevicePathProtocolGuid,
                &mDevicePath,
                &gEfiGraphicsOutputProtocolGuid,
                &mGop,
                NULL
                );
}
