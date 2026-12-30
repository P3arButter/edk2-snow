/** @file
  Google Snow (Samsung XE303C12, Exynos 5250) board definitions.
  Register layouts follow the ChromeOS U-Boot firmware-snow-2695.B tree.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef SNOW_H_
#define SNOW_H_

#include <Library/IoLib.h>

/* DRAM layout */
#define SNOW_DRAM_BASE          0x40000000U
#define SNOW_DRAM_SIZE          0x80000000U
#define SNOW_SCRATCH_BASE       0x40100000U   /* boot hand-off data, 1 MiB */
#define SNOW_SCRATCH_SIZE       0x00100000U
#define SNOW_FDT_COPY_BASE      (SNOW_SCRATCH_BASE + 0x10000U)
#define SNOW_FDT_COPY_MAX       (SNOW_SCRATCH_SIZE - 0x10000U)
#define SNOW_FB_BASE            0x41000000U
#define SNOW_FB_WIDTH           1366U
#define SNOW_FB_HEIGHT          768U
#define SNOW_FB_SIZE            (SNOW_FB_WIDTH * SNOW_FB_HEIGHT * 4U)
#define SNOW_FB_REGION_SIZE     0x00500000U

/* Scratch words */
#define SNOW_SCRATCH_FDT_PTR    (SNOW_SCRATCH_BASE + 0x00)  /* r2 from U-Boot */
#define SNOW_SCRATCH_CON_MAGIC  (SNOW_SCRATCH_BASE + 0x04)
#define SNOW_SCRATCH_CON_COL    (SNOW_SCRATCH_BASE + 0x08)
#define SNOW_SCRATCH_CON_ROW    (SNOW_SCRATCH_BASE + 0x0C)

/* Peripherals */
#define EXYNOS_POWER_BASE       0x10040000U
#define EXYNOS_SW_RESET         (EXYNOS_POWER_BASE + 0x0400)
#define EXYNOS_USB_PHY_CTRL     (EXYNOS_POWER_BASE + 0x0708)
#define EXYNOS_PS_HOLD          (EXYNOS_POWER_BASE + 0x330C)
#define EXYNOS_SYSREG_USB20PHY  0x10050230U
#define EXYNOS_MCT_G_TCON       0x101C0240U
#define EXYNOS_GIC_DIST         0x10481000U
#define EXYNOS_GIC_CPU          0x10482000U
#define EXYNOS_GPIO_PART1       0x11400000U
#define EXYNOS_GPIO_X1          0x11400C20U
#define EXYNOS_GPIO_E0          0x13400000U
#define EXYNOS_GPIO_F0          0x13400040U
#define EXYNOS_EHCI_BASE        0x12110000U
#define EXYNOS_USBPHY_BASE      0x12130000U
#define EXYNOS_MMC0_BASE        0x12200000U   /* eMMC */
#define EXYNOS_MMC2_BASE        0x12220000U   /* SD slot */
#define EXYNOS_UART3_BASE       0x12C30000U
#define EXYNOS_I2C4_BASE        0x12CA0000U
#define EXYNOS_FIMD_BASE        0x14400000U

/* GPIO bank registers */
#define GPIO_CON  0x0
#define GPIO_DAT  0x4
#define GPIO_PUD  0x8

static inline VOID
SnowGpioSetFunction (UINTN Bank, UINTN Pin, UINT32 Function)
{
  MmioAndThenOr32 (Bank + GPIO_CON, ~(0xFU << (Pin * 4)), Function << (Pin * 4));
}

static inline VOID
SnowGpioWrite (UINTN Bank, UINTN Pin, BOOLEAN High)
{
  MmioAndThenOr32 (Bank + GPIO_DAT, ~(1U << Pin), High ? (1U << Pin) : 0);
}

static inline BOOLEAN
SnowGpioRead (UINTN Bank, UINTN Pin)
{
  return (MmioRead32 (Bank + GPIO_DAT) & (1U << Pin)) != 0;
}

/*
  U-Boot leaves the DisplayPort link, panel bridge, backlight and FIMD timing
  running and only switches window 0 off before jumping to us, so turning the
  screen back on is just a matter of re-pointing and re-enabling that window.
*/
static inline VOID
SnowFimdEnable (VOID)
{
  UINTN  F = EXYNOS_FIMD_BASE;

  MmioWrite32 (F + 0x0A0, SNOW_FB_BASE);                       /* VIDW00ADD0B0 */
  MmioWrite32 (F + 0x0D0, SNOW_FB_BASE + SNOW_FB_SIZE);        /* VIDW00ADD1B0 */
  MmioWrite32 (F + 0x100, SNOW_FB_WIDTH * 4);                  /* VIDW00ADD2   */
  MmioWrite32 (F + 0x040, 0);                                  /* VIDOSD0A     */
  MmioWrite32 (F + 0x044, ((SNOW_FB_WIDTH - 1) << 11) | (SNOW_FB_HEIGHT - 1));
  MmioWrite32 (F + 0x048, SNOW_FB_WIDTH * SNOW_FB_HEIGHT);     /* VIDOSD0C     */
  /* XRGB8888, word swap, window enable */
  MmioWrite32 (F + 0x020, (1U << 15) | (0xBU << 2) | 1U);      /* WINCON0      */
  MmioOr32 (F + 0x034, 1U);                                    /* SHADOWCON    */
}

static inline VOID
SnowFimdDisable (VOID)
{
  MmioWrite32 (EXYNOS_FIMD_BASE + 0x020, 0);
  MmioAnd32 (EXYNOS_FIMD_BASE + 0x034, ~1U);
}

#endif
