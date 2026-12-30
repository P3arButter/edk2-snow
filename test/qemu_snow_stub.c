/*
 * Minimal QEMU stand-in for Google Snow, only good enough to smoke-test the
 * firmware: Cortex-A15 in secure state, RAM, GIC, UART3 and EHCI at the real
 * addresses. Every other block is plain read/write memory with no behaviour
 * (so no MMC, no I2C/EC, no display timing). Copy into qemu/hw/arm/.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "hw/arm/boot.h"
#include "hw/arm/exynos4210.h"
#include "hw/boards.h"
#include "hw/cpu/a15mpcore.h"
#include "hw/qdev-properties.h"
#include "hw/sysbus.h"
#include "exec/address-spaces.h"
#include "system/system.h"
#include "system/reset.h"
#include "cpu.h"

static void stub(const char *name, hwaddr base, uint64_t size)
{
    MemoryRegion *mr = g_new(MemoryRegion, 1);

    memory_region_init_ram(mr, NULL, name, size, &error_fatal);
    memory_region_add_subregion(get_system_memory(), base, mr);
}

static void poke(hwaddr addr, uint32_t value)
{
    address_space_stl_le(&address_space_memory, addr, value,
                         MEMTXATTRS_UNSPECIFIED, NULL);
}

static struct arm_boot_info snow_boot = {
    .loader_start = 0x40000000,
    .board_id = -1,
    .firmware_loaded = true,
};

static void snow_reset_values(void *opaque)
{
    poke(0x12200050, 1);                /* no card in either MMC slot */
    poke(0x12220050, 1);
}

static void snow_init(MachineState *machine)
{
    Object *cpu = object_new(machine->cpu_type);
    DeviceState *gic;
    SysBusDevice *gicbus;
    int ppi[] = { GTIMER_PHYS, GTIMER_VIRT, GTIMER_HYP, GTIMER_SEC };
    int irqn[] = { 30, 27, 26, 29 };
    int i;

    object_property_set_int(cpu, "cntfrq", 24000000, NULL);
    object_property_set_bool(cpu, "has_el3", true, NULL);
    object_property_set_int(cpu, "reset-cbar", 0x10480000, NULL);
    qdev_realize(DEVICE(cpu), NULL, &error_fatal);

    memory_region_add_subregion(get_system_memory(), 0x40000000, machine->ram);

    gic = qdev_new("a15mpcore_priv");
    qdev_prop_set_uint32(gic, "num-cpu", 1);
    qdev_prop_set_uint32(gic, "num-irq", 160);
    gicbus = SYS_BUS_DEVICE(gic);
    sysbus_realize_and_unref(gicbus, &error_fatal);
    sysbus_mmio_map(gicbus, 0, 0x10480000);
    sysbus_connect_irq(gicbus, 0, qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_IRQ));
    sysbus_connect_irq(gicbus, 1, qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_FIQ));
    for (i = 0; i < 4; i++) {
        qdev_connect_gpio_out(DEVICE(cpu), ppi[i],
                              qdev_get_gpio_in(DEVICE(&A15MPCORE_PRIV(gic)->gic),
                                               160 - 32 + irqn[i]));
    }

    exynos4210_uart_create(0x12C30000, 256, 0, serial_hd(0),
                           qdev_get_gpio_in(gic, 54));
    sysbus_create_simple("exynos4210-ehci-usb", 0x12110000,
                         qdev_get_gpio_in(gic, 71));

    stub("pmu", 0x10040000, 64 * KiB);
    stub("sysreg", 0x10050000, 4 * KiB);
    stub("mct", 0x101C0000, 4 * KiB);
    stub("gpio1", 0x11400000, 4 * KiB);
    stub("usbphy", 0x12130000, 4 * KiB);
    stub("mmc0", 0x12200000, 4 * KiB);
    stub("mmc2", 0x12220000, 4 * KiB);
    stub("i2c4", 0x12CA0000, 4 * KiB);
    stub("gpio3", 0x13400000, 4 * KiB);
    stub("fimd", 0x14400000, 64 * KiB);
    qemu_register_reset(snow_reset_values, NULL);

    arm_load_kernel(ARM_CPU(cpu), machine, &snow_boot);
}

static void snow_machine_init(MachineClass *mc)
{
    mc->desc = "Google Snow smoke-test stub";
    mc->init = snow_init;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a15");
    mc->default_ram_size = 2 * GiB;
    mc->default_ram_id = "snow.ram";
}

DEFINE_MACHINE("snow-stub", snow_machine_init)
