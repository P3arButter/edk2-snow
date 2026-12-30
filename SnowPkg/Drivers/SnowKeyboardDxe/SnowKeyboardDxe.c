/** @file
  Simple Text Input (and Ex) for the built-in Snow keyboard.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Guid/ConsoleInDevice.h>
#include <Guid/EventGroup.h>
#include <Protocol/DevicePath.h>
#include <Protocol/SimpleTextIn.h>
#include <Protocol/SimpleTextInEx.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Snow.h>
#include "CrosEc.h"
#include "Keymap.h"

#define POLL_PERIOD     (50 * 10000)     /* 50 ms in 100 ns units */
#define REPEAT_DELAY    10               /* polls */
#define REPEAT_RATE     2
#define QUEUE_SIZE      16

typedef struct {
  LIST_ENTRY                 Link;
  EFI_KEY_DATA               Key;
  EFI_KEY_NOTIFY_FUNCTION    Function;
  EFI_KEY_DATA               Pending;
  BOOLEAN                    Fired;
} KEY_NOTIFY;

STATIC EFI_KEY_DATA  mQueue[QUEUE_SIZE];
STATIC UINTN         mHead;
STATIC UINTN         mTail;
STATIC LIST_ENTRY    mNotifies = INITIALIZE_LIST_HEAD_VARIABLE (mNotifies);
STATIC UINT8         mPrevious[EC_COLUMNS];
STATIC UINT8         mRepeatKey;
STATIC UINTN         mRepeatCount;
STATIC EFI_EVENT     mPollEvent;
STATIC EFI_EVENT     mNotifyEvent;
STATIC EFI_HANDLE    mHandle;

STATIC BOOLEAN
Matches (EFI_KEY_DATA *Registered, EFI_KEY_DATA *Key)
{
  if ((Registered->Key.ScanCode != Key->Key.ScanCode) || (Registered->Key.UnicodeChar != Key->Key.UnicodeChar)) {
    return FALSE;
  }

  if ((Registered->KeyState.KeyShiftState != 0) && (Registered->KeyState.KeyShiftState != Key->KeyState.KeyShiftState)) {
    return FALSE;
  }

  return TRUE;
}

STATIC VOID
Push (EFI_KEY_DATA *Key)
{
  LIST_ENTRY  *Entry;
  UINTN       Next;

  Next = (mTail + 1) % QUEUE_SIZE;
  if (Next != mHead) {
    mQueue[mTail] = *Key;
    mTail         = Next;
  }

  BASE_LIST_FOR_EACH (Entry, &mNotifies) {
    KEY_NOTIFY  *N = BASE_CR (Entry, KEY_NOTIFY, Link);

    if (Matches (&N->Key, Key)) {
      N->Pending = *Key;
      N->Fired   = TRUE;
      gBS->SignalEvent (mNotifyEvent);
    }
  }
}

/* Notification functions must run at TPL_CALLBACK. */
STATIC VOID
EFIAPI
RunNotifies (IN EFI_EVENT Event, IN VOID *Context)
{
  LIST_ENTRY  *Entry;

  BASE_LIST_FOR_EACH (Entry, &mNotifies) {
    KEY_NOTIFY  *N = BASE_CR (Entry, KEY_NOTIFY, Link);

    if (N->Fired) {
      N->Fired = FALSE;
      N->Function (&N->Pending);
    }
  }
}

STATIC BOOLEAN
IsDown (CONST UINT8 *Columns, UINT8 Code)
{
  UINTN  Row;
  UINTN  Col;

  for (Row = 0; Row < 8; Row++) {
    for (Col = 0; Col < EC_COLUMNS; Col++) {
      if ((mKeymap[Row][Col] == Code) && ((Columns[Col] & (1 << Row)) != 0)) {
        return TRUE;
      }
    }
  }

  return FALSE;
}

/* Translate a Linux keycode into an EFI key and queue it. */
STATIC VOID
Emit (UINT8 Code, CONST UINT8 *Columns)
{
  STATIC CONST CHAR8  Plain[]   = "\0\0" "1234567890-=" "\0\0" "qwertyuiop[]" "\0\0" "asdfghjkl;'`" "\0" "\\zxcvbnm,./";
  STATIC CONST CHAR8  Shifted[] = "\0\0" "!@#$%^&*()_+" "\0\0" "QWERTYUIOP{}" "\0\0" "ASDFGHJKL:\"~" "\0" "|ZXCVBNM<>?";
  EFI_KEY_DATA        Key;
  UINT32              State;
  BOOLEAN             Shift;
  BOOLEAN             Ctrl;

  ZeroMem (&Key, sizeof (Key));
  State = EFI_SHIFT_STATE_VALID;
  if (IsDown (Columns, 42)) {
    State |= EFI_LEFT_SHIFT_PRESSED;
  }

  if (IsDown (Columns, 54)) {
    State |= EFI_RIGHT_SHIFT_PRESSED;
  }

  if (IsDown (Columns, 29)) {
    State |= EFI_LEFT_CONTROL_PRESSED;
  }

  if (IsDown (Columns, 97)) {
    State |= EFI_RIGHT_CONTROL_PRESSED;
  }

  if (IsDown (Columns, 56)) {
    State |= EFI_LEFT_ALT_PRESSED;
  }

  if (IsDown (Columns, 100)) {
    State |= EFI_RIGHT_ALT_PRESSED;
  }

  Shift = (State & (EFI_LEFT_SHIFT_PRESSED | EFI_RIGHT_SHIFT_PRESSED)) != 0;
  Ctrl  = (State & (EFI_LEFT_CONTROL_PRESSED | EFI_RIGHT_CONTROL_PRESSED)) != 0;

  switch (Code) {
    case 1:   Key.Key.ScanCode    = SCAN_ESC;            break;
    case 14:  Key.Key.UnicodeChar = CHAR_BACKSPACE;      break;
    case 15:  Key.Key.UnicodeChar = CHAR_TAB;            break;
    case 28:  Key.Key.UnicodeChar = CHAR_CARRIAGE_RETURN; break;
    case 57:  Key.Key.UnicodeChar = L' ';                break;
    case 103: Key.Key.ScanCode    = SCAN_UP;             break;
    case 105: Key.Key.ScanCode    = SCAN_LEFT;           break;
    case 106: Key.Key.ScanCode    = SCAN_RIGHT;          break;
    case 108: Key.Key.ScanCode    = SCAN_DOWN;           break;
    default:
      if ((Code >= 59) && (Code <= 68)) {
        Key.Key.ScanCode = (UINT16)(SCAN_F1 + (Code - 59));
      } else if (Code < sizeof (Plain) - 1) {
        Key.Key.UnicodeChar = (CHAR16)(Shift ? Shifted[Code] : Plain[Code]);
        if (Ctrl && (Plain[Code] >= 'a') && (Plain[Code] <= 'z')) {
          Key.Key.UnicodeChar = (CHAR16)(Plain[Code] - 'a' + 1);
        }
      }

      break;
  }

  if ((Key.Key.ScanCode == 0) && (Key.Key.UnicodeChar == 0)) {
    return;
  }

  Key.KeyState.KeyShiftState  = State;
  Key.KeyState.KeyToggleState = EFI_TOGGLE_STATE_VALID;
  Push (&Key);
}

STATIC VOID
EFIAPI
PollKeys (VOID)
{
  UINT8  Columns[EC_COLUMNS];
  UINTN  Row;
  UINTN  Col;

  STATIC UINTN  Idle;
  STATIC UINTN  Backoff;

  if (Backoff != 0) {
    Backoff--;
    return;
  }

  /*
   * Read when the EC says it has data, while a key is held (to see the
   * release), and once a second in case its signal is missed.
   */
  if (CrosEcPending () || (mRepeatKey != 0) || (++Idle >= 30)) {
    Idle = 0;
    if (EFI_ERROR (CrosEcScan (Columns))) {
      mRepeatKey = 0;
      Backoff    = 10;            /* give the EC 300 ms to recover */
      return;
    }
  } else {
    return;
  }

  for (Col = 0; Col < EC_COLUMNS; Col++) {
    for (Row = 0; Row < 8; Row++) {
      if (((Columns[Col] & ~mPrevious[Col]) & (1 << Row)) != 0) {
        mRepeatKey   = mKeymap[Row][Col];
        mRepeatCount = 0;
        Emit (mRepeatKey, Columns);
      }
    }
  }

  if ((mRepeatKey != 0) && IsDown (Columns, mRepeatKey)) {
    if (++mRepeatCount >= REPEAT_DELAY) {
      mRepeatCount -= REPEAT_RATE;
      Emit (mRepeatKey, Columns);
    }
  } else {
    mRepeatKey = 0;
  }

  CopyMem (mPrevious, Columns, sizeof (mPrevious));
}

/* One-shot and re-armed here, so a slow scan can never starve the boot. */
STATIC VOID
EFIAPI
Poll (IN EFI_EVENT Event, IN VOID *Context)
{
  PollKeys ();
  gBS->SetTimer (mPollEvent, TimerRelative, POLL_PERIOD);
}

STATIC EFI_STATUS
Pop (EFI_KEY_DATA *Key)
{
  EFI_TPL     Tpl;
  EFI_STATUS  Status = EFI_NOT_READY;

  Tpl = gBS->RaiseTPL (TPL_NOTIFY);
  if (mHead != mTail) {
    *Key   = mQueue[mHead];
    mHead  = (mHead + 1) % QUEUE_SIZE;
    Status = EFI_SUCCESS;
  } else {
    ZeroMem (Key, sizeof (*Key));
    Key->KeyState.KeyShiftState  = EFI_SHIFT_STATE_VALID;
    Key->KeyState.KeyToggleState = EFI_TOGGLE_STATE_VALID;
  }

  gBS->RestoreTPL (Tpl);
  return Status;
}

STATIC VOID
Flush (VOID)
{
  EFI_TPL  Tpl = gBS->RaiseTPL (TPL_NOTIFY);

  mHead = mTail = 0;
  gBS->RestoreTPL (Tpl);
}

STATIC EFI_STATUS EFIAPI
Reset (IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, IN BOOLEAN Extended)
{
  Flush ();
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI
ReadKey (IN EFI_SIMPLE_TEXT_INPUT_PROTOCOL *This, OUT EFI_INPUT_KEY *Key)
{
  EFI_KEY_DATA  Data;
  EFI_STATUS    Status;

  if (Key == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = Pop (&Data);
  if (!EFI_ERROR (Status)) {
    *Key = Data.Key;
  }

  return Status;
}

STATIC EFI_STATUS EFIAPI
ResetEx (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, IN BOOLEAN Extended)
{
  Flush ();
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI
ReadKeyEx (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, OUT EFI_KEY_DATA *Data)
{
  return (Data == NULL) ? EFI_INVALID_PARAMETER : Pop (Data);
}

STATIC EFI_STATUS EFIAPI
SetState (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, IN EFI_KEY_TOGGLE_STATE *State)
{
  return (State == NULL) ? EFI_INVALID_PARAMETER : EFI_UNSUPPORTED;
}

STATIC EFI_STATUS EFIAPI
RegisterNotify (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN EFI_KEY_DATA                       *Data,
  IN EFI_KEY_NOTIFY_FUNCTION            Function,
  OUT VOID                              **Handle
  )
{
  KEY_NOTIFY  *N;
  EFI_TPL     Tpl;

  if ((Data == NULL) || (Function == NULL) || (Handle == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  N = AllocateZeroPool (sizeof (*N));
  if (N == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  N->Key      = *Data;
  N->Function = Function;
  Tpl         = gBS->RaiseTPL (TPL_NOTIFY);
  InsertTailList (&mNotifies, &N->Link);
  gBS->RestoreTPL (Tpl);
  *Handle = N;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS EFIAPI
UnregisterNotify (IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL *This, IN VOID *Handle)
{
  LIST_ENTRY  *Entry;
  EFI_TPL     Tpl;

  BASE_LIST_FOR_EACH (Entry, &mNotifies) {
    KEY_NOTIFY  *N = BASE_CR (Entry, KEY_NOTIFY, Link);

    if (N == Handle) {
      Tpl = gBS->RaiseTPL (TPL_NOTIFY);
      RemoveEntryList (&N->Link);
      gBS->RestoreTPL (Tpl);
      FreePool (N);
      return EFI_SUCCESS;
    }
  }

  return EFI_INVALID_PARAMETER;
}

STATIC EFI_SIMPLE_TEXT_INPUT_PROTOCOL     mTextIn   = { Reset, ReadKey, NULL };
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  mTextInEx = {
  ResetEx, ReadKeyEx, NULL, SetState, RegisterNotify, UnregisterNotify
};

STATIC VOID
EFIAPI
WaitForKey (IN EFI_EVENT Event, IN VOID *Context)
{
  if (mHead != mTail) {
    gBS->SignalEvent (Event);
  }
}

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH          Vendor;
  EFI_DEVICE_PATH_PROTOCOL    End;
} KEYBOARD_DEVICE_PATH;
#pragma pack()

STATIC KEYBOARD_DEVICE_PATH  mDevicePath = {
  {
    { HARDWARE_DEVICE_PATH, HW_VENDOR_DP, { sizeof (VENDOR_DEVICE_PATH), 0 } },
    { 0x5c2b4d0e, 0x1d0a, 0x4c59, { 0x9a, 0x2e, 0x53, 0x6e, 0x6f, 0x77, 0x4b, 0x42 } }
  },
  { END_DEVICE_PATH_TYPE, END_ENTIRE_DEVICE_PATH_SUBTYPE, { sizeof (EFI_DEVICE_PATH_PROTOCOL), 0 } }
};

/* All drivers are loaded now, so ConSplitter can pick the keyboard up. */
STATIC VOID
EFIAPI
OnEndOfDxe (IN EFI_EVENT Event, IN VOID *Context)
{
  gBS->ConnectController (mHandle, NULL, NULL, FALSE);
  gBS->CloseEvent (Event);
}

STATIC VOID
EFIAPI
OnExitBootServices (IN EFI_EVENT Event, IN VOID *Context)
{
  gBS->SetTimer (mPollEvent, TimerCancel, 0);
  CrosEcStop ();
}

EFI_STATUS
EFIAPI
SnowKeyboardEntry (IN EFI_HANDLE ImageHandle, IN EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;

  CrosEcInit ();

  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, WaitForKey, NULL, &mTextIn.WaitForKey);
  ASSERT_EFI_ERROR (Status);
  Status = gBS->CreateEvent (EVT_NOTIFY_WAIT, TPL_NOTIFY, WaitForKey, NULL, &mTextInEx.WaitForKeyEx);
  ASSERT_EFI_ERROR (Status);
  Status = gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, RunNotifies, NULL, &mNotifyEvent);
  ASSERT_EFI_ERROR (Status);

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mHandle,
                  &gEfiDevicePathProtocolGuid,
                  &mDevicePath,
                  &gEfiSimpleTextInProtocolGuid,
                  &mTextIn,
                  &gEfiSimpleTextInputExProtocolGuid,
                  &mTextInEx,
                  &gEfiConsoleInDeviceGuid,
                  NULL,
                  NULL
                  );
  ASSERT_EFI_ERROR (Status);

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, Poll, NULL, &mPollEvent);
  ASSERT_EFI_ERROR (Status);
  Status = gBS->SetTimer (mPollEvent, TimerRelative, POLL_PERIOD);
  ASSERT_EFI_ERROR (Status);

  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnEndOfDxe, NULL, &gEfiEndOfDxeEventGroupGuid, &Event);
  return gBS->CreateEvent (EVT_SIGNAL_EXIT_BOOT_SERVICES, TPL_NOTIFY, OnExitBootServices, NULL, &Event);
}
