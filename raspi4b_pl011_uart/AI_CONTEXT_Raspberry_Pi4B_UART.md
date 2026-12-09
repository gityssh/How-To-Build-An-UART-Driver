# AI_CONTEXT.md
# Raspberry Pi 4B UART / PL011 Driver Project: Engineering Context

> **Purpose for AI assistants:** This file is a handoff of the Raspberry Pi UART investigation and driver-development context accumulated by the project author. Read it before suggesting commands, changing code, or explaining the hardware. Preserve the distinction between confirmed observations, historical configurations, and details that still need verification. Do not assume that every UART device exposed by Linux is the same physical UART.

## 0. Instructions to the AI assistant

You are helping continue an existing Linux UART/device-driver learning project on a Raspberry Pi 4 Model B.

1. Treat this document as project history, not as a generic tutorial.
2. Do not silently replace the author's tested setup with a different UART, overlay, pin assignment, kernel, or driver architecture.
3. Ask for the current source file and current command output before making source-specific claims if they are not attached to the conversation.
4. Do not invent function names, module names, device-node names, register values, IRQ numbers, or test results.
5. Distinguish:
   - **Confirmed observation:** explicitly recorded from the user's experiments or logs.
   - **Historical configuration:** true at an earlier stage, but not necessarily the current setup.
   - **General hardware/kernel fact:** applies broadly, subject to the relevant hardware specification.
   - **Unknown / needs verification:** not established by the available project record.
6. Explain the *reason* behind commands and driver design choices. The user is learning kernel programming and wants to understand the chain from hardware to Linux device model to driver to userspace.
7. Keep the Raspberry Pi PL011 work separate from the Dell OptiPlex 7060 16550A work. They are two distinct hardware examples in the same repository.
8. Do not include unrelated application protocol details (for example, private watch command strings) in this driver context.

---

## 1. Project identity and goal

The repository is a practical learning project about building and understanding Linux UART drivers. It uses two contrasting systems:

| System | UART hardware | Linux discovery model | Register access |
|---|---|---|---|
| Raspberry Pi 4 Model B | Broadcom/Arm PL011 UART | Device Tree and AMBA | MMIO |
| Dell OptiPlex 7060 | 16550A-compatible UART | Firmware/ACPI and PnP | x86 Port I/O |

This file covers **only the Raspberry Pi 4B side**.

The purpose is not merely to make serial bytes pass between two boards. The deeper goal is to understand:
- how Linux discovers an SoC peripheral;
- how Device Tree overlays enable and describe peripherals;
- how an AMBA device appears in sysfs;
- how a platform/AMBA driver binds to a device;
- how a PL011 controller is accessed through MMIO;
- how GPIO pin multiplexing affects the physical UART pins;
- how the existing in-tree Linux PL011 driver differs from a custom driver;
- how to investigate the hardware systematically rather than guessing.

## 2. Hardware and operating-system environment

### Board and SoC

- Board: Raspberry Pi 4 Model B.
- SoC: Broadcom BCM2711.
- Architecture: AArch64 / 64-bit ARM.
- UART family used in the custom-target investigation: ARM PrimeCell PL011.
- The BCM2711 contains multiple UART controllers and also a mini UART. They are not interchangeable.

### OS/kernel history

The project has been observed under more than one software environment. Do not collapse these into one timeless configuration.

**Earlier environment**
- Raspberry Pi OS 64-bit.
- A UART investigation identified the mini UART at `fe215040.serial`.
- MMIO base observed: `0xfe215040`.
- IRQ observed: `40`.
- Driver shown: `bcm2835-aux-uart`.
- Kernel configuration included `CONFIG_SERIAL_8250_BCM2835AUX=y`.
- Device node: `/dev/ttyS0`.
- `/dev/serial0` was also observed.
- GPIO14 was TX and GPIO15 was RX for the relevant default UART pin configuration.
- A PL011 controller was also visible at `fe201000.serial`.

**Later environment (recorded 2026-11-18)**
- Debian GNU/Linux 13.7.
- Kernel: `6.18.50+rpt-rpi-v8`.
- Architecture: AArch64.
- Kernel configuration observations:
  - `CONFIG_ARM_AMBA=y`
  - `CONFIG_DEVTMPFS=y`
  - `CONFIG_SERIAL_AMBA_PL011=y`
- `/proc/cmdline` contained `console=ttyS0,115200`.
- At that point, `/boot/firmware/config.txt` showed no UART overlay lines.
- The project had earlier used `dtoverlay=uart3` to enable an additional PL011 UART.

**Important:** Always collect fresh `uname -a`, `/proc/cmdline`, `/boot/firmware/config.txt`, sysfs and device-node output before assuming which environment is currently booted.

## 3. Critical historical distinction: mini UART versus PL011 UART

One of the important discoveries in the project was that Raspberry Pi exposes more than one UART implementation.

### Mini UART

A prior investigation identified:
- AMBA/sysfs device: `fe215040.serial`
- Base address: `0xfe215040`
- IRQ: `40`
- Driver: `bcm2835-aux-uart`
- Kernel option: `CONFIG_SERIAL_8250_BCM2835AUX=y`
- Device node: `/dev/ttyS0`

This is the BCM283x auxiliary mini UART. It is **not** the PL011.

### PL011

The BCM2711 also provides PL011 UART controllers. The project observed:
- `fe201000.serial` as a PL011-related AMBA device in the earlier hardware inventory.
- `fe201600.serial` when UART3 was enabled with the `uart3` Device Tree overlay.
- `/dev/ttyAMA3` was the userspace serial device used in the UART3 experiment.

The Linux PL011 driver is exposed under the AMBA driver model as:
- sysfs driver name: `uart-pl011`
- kernel configuration: `CONFIG_SERIAL_AMBA_PL011`

### Never infer hardware type from a tty name alone

The broad naming convention often encountered is:
- `/dev/ttyS*`: commonly 8250-family serial devices, including the Raspberry Pi mini UART driver.
- `/dev/ttyAMA*`: commonly AMBA PL011 serial devices on Raspberry Pi.

This is a useful clue, not a substitute for checking the bound driver and sysfs device. Always inspect:
```bash
ls -l /dev/serial*
ls -l /dev/ttyS* /dev/ttyAMA* 2>/dev/null
readlink -f /sys/class/tty/ttyAMA3/device
readlink -f /sys/class/tty/ttyS0/device
```
Not every path will exist on every boot.

## 4. Device Tree and enabling UART3

### Why Device Tree matters

The BCM2711 contains peripherals that may be disabled, assigned to different pins, or not described as enabled in the active board configuration.

Device Tree gives Linux the hardware description it needs, including:
- peripheral identity (`compatible`);
- register address and size (`reg`);
- interrupt information;
- clocks and other dependencies;
- status and pin configuration.

A simplified PL011 node can look like:
```dts
serial@fe201600 {
    compatible = "arm,pl011", "arm,primecell";
    reg = <0xfe201600 0x1000>;
    interrupts = <...>;
    status = "okay";
};
```
This is illustrative, not a copy of the exact active node from the user's board.

### UART3 overlay experiment

The project used the following setting in:
`/boot/firmware/config.txt`

```ini
dtoverlay=uart3
```

Then rebooted.

The overlay does not create new silicon. It changes the Device Tree description used at boot so Linux can register and enable the existing UART3 peripheral and its associated configuration.

After enabling UART3, the project observed an AMBA device entry:
```text
fe201600.serial
```

The associated PL011 userspace tty used in the working setup was:
```text
/dev/ttyAMA3
```

The exact pin routing is overlay- and configuration-dependent. Do not assume UART3 uses GPIO14/15. Those pins were recorded for the earlier mini-UART/default UART investigation, not as a universal UART3 pin assignment.

### Inspecting active Device Tree

Useful commands:
```bash
# Convert the active live tree to readable DTS
dtc -I fs -O dts \
    -o running-device-tree.dts \
    /sys/firmware/devicetree/base

# Search for serial nodes
grep -in -A 15 -B 5 'serial@' running-device-tree.dts

# Look at AMBA devices and drivers
ls -l /sys/bus/amba/devices/
ls -l /sys/bus/amba/drivers/
```

Look for the actual compatible string, `reg`, `interrupts`, `status`, pinctrl references and clocks. A node name by itself is not enough to establish all of these.

## 5. AMBA device model and Linux driver binding

The Raspberry Pi PL011 is represented through Linux's AMBA bus framework.

Useful locations:
```bash
/sys/bus/amba/devices/
/sys/bus/amba/drivers/
```

Observed device names included:
```text
fe201000.serial
fe201600.serial
```

The existing PL011 driver appeared as:
```text
uart-pl011
```

The project explored the relationship between:
- an AMBA device (`struct amba_device`);
- the AMBA driver (`struct amba_driver`);
- the device's resources;
- the peripheral ID;
- IRQ resources;
- the driver's `probe()` and `remove()` callbacks.

A key conceptual point: Device Tree describes the hardware; the AMBA framework represents the device in Linux; driver matching/binding connects the device to a driver. These are related but distinct stages.

The AMBA device structure provides resource information (including the register resource and IRQ information) and a peripheral ID. A custom AMBA driver's `probe()` should normally obtain resources from the device rather than hardcode a board address.

### Existing in-tree driver ownership

The kernel already has a PL011 driver (`uart-pl011`). A custom driver cannot safely claim the same hardware resources while the in-tree driver is bound.

Before experimenting with unbinding or binding, inspect:
```bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
ls -l /sys/bus/amba/drivers/uart-pl011/
```

The exact device path must be checked against the current boot. Do not copy a sysfs unbind command without confirming the device name and current driver binding.

A prior discussion established that the in-tree PL011 driver's shutdown path performs real hardware and subsystem cleanup, including masking/clearing interrupt sources, freeing its IRQ, disabling the UART/clock as appropriate, and selecting sleep pinctrl. Therefore, custom-driver experiments must account for the hardware state left by the previous driver and must not assume the peripheral is still configured.

**Unverified in this handoff:** the exact custom AMBA driver's final module name, source filename, device-node name, and whether the custom PL011 driver reached a complete working TX/RX implementation. Obtain the actual source and logs before describing those as facts.

## 6. MMIO access on Raspberry Pi

The PL011 registers are memory-mapped. This differs from the Dell's x86 16550A Port I/O implementation.

A prior UART3 investigation used:
```text
Base address observed: 0xFE201600
```

For example, PL011 register offsets include:
| Offset | Register | Purpose |
|---:|---|---|
| `0x000` | UARTDR | Data register |
| `0x004` | UARTRSR / UARTECR | Receive status / error clear |
| `0x018` | UARTFR | Flag/status register |
| `0x024` | UARTIBRD | Integer baud divisor |
| `0x028` | UARTFBRD | Fractional baud divisor |
| `0x02C` | UARTLCR_H | Line control |
| `0x030` | UARTCR | Control |
| `0x034` | UARTIFLS | FIFO interrupt levels |
| `0x038` | UARTIMSC | Interrupt mask |
| `0x03C` | UARTRIS | Raw interrupt status |
| `0x040` | UARTMIS | Masked interrupt status |
| `0x044` | UARTICR | Interrupt clear |
| `0x048` | UARTDMACR | DMA control |

Example address calculation:
```text
UARTFR = base + 0x018
       = 0xFE201600 + 0x018
       = 0xFE201618
```

Use the register map and access width specified by the PL011 documentation. Do not apply 16550A offsets or DLAB concepts to PL011.

### Linux MMIO APIs

The normal kernel pattern is to obtain the resource from the device and map it using an appropriate managed resource API, such as:
```c
devm_ioremap_resource()
```

Then use MMIO accessors such as:
```c
readl()
writel()
```

The returned `void __iomem *` is an I/O-memory pointer. It is not ordinary RAM and must not be treated as a normal C pointer. Do not hardcode a physical address and directly dereference it.

## 7. GPIO pin multiplexing and physical UART wiring

The UART controller and the physical GPIO pins are separate parts of the problem.

Even if the PL011 peripheral is enabled and its Linux driver is bound, bytes will not appear on the expected header pins unless the GPIO pin mux routes the UART signals to those pins.

### Confirmed pin-related experience

- GPIO14 was identified as TX and GPIO15 as RX in the earlier mini-UART/default UART investigation.
- In the UART3 communication experiment, the TX/RX wires were initially swapped incorrectly.
- Correcting the connection so that **TX connects to the other side's RX, and RX connects to the other side's TX** resolved communication with the ATmega328P target.
- Common signal ground is required between the two logic-level UART endpoints.

Do not transfer the GPIO14/GPIO15 assignment to UART3 without checking the actual UART3 overlay documentation and active pinctrl configuration.

### Logic-level wiring reminder

For a 3.3 V UART endpoint:
```text
Raspberry Pi TX  -> Other device RX
Raspberry Pi RX  <- Other device TX
Raspberry Pi GND --- Other device GND
```

The Raspberry Pi GPIO UART is logic-level UART, not an RS-232 voltage interface. Never connect an RS-232 DB9 signal directly to Raspberry Pi GPIO. An appropriate RS-232 transceiver is required for RS-232 electrical levels. This is separate from the Dell DB9 / MAX3232 investigation.

## 8. UART controller fundamentals specific to PL011

Do not confuse the PL011 register model with a 16550A register model.

PL011 has:
- UARTDR for transmit/receive data;
- UARTFR for status flags;
- UARTIBRD and UARTFBRD for baud-rate divisor;
- UARTLCR_H for data format and FIFO configuration;
- UARTCR for enabling/configuring the UART;
- UARTIMSC/UARTRIS/UARTMIS/UARTICR for interrupt control and status.

For example, `UARTFR` contains status flags such as:
- `TXFF`: transmit FIFO full;
- `RXFE`: receive FIFO empty;
- `TXFE`: transmit FIFO empty;
- `BUSY`: UART busy.

Use the PL011 Technical Reference Manual for exact bit definitions and programming sequences.

Do not explain PL011 baud configuration using 16550A's Divisor Latch Access Bit (DLAB). PL011 uses separate integer and fractional baud divisor registers (`UARTIBRD`, `UARTFBRD`).

## 9. UART device-node and serial-console cautions

A tty device node can be affected by:
- which UART controller is enabled;
- Device Tree aliases;
- kernel command-line console settings;
- which serial driver binds;
- the active overlay and pin configuration.

The later Debian setup recorded:
```text
console=ttyS0,115200
```
in `/proc/cmdline`.

That is a clue that the kernel console was configured on `ttyS0`; it does **not** mean UART3 (`ttyAMA3`) is the console. A serial console can consume a UART and interfere with experiments if the same device is selected.

Before testing a custom driver, inspect:
```bash
cat /proc/cmdline
cat /boot/firmware/config.txt
cat /proc/tty/driver/serial
dmesg | grep -iE 'uart|serial|ttyAMA|ttyS'
ls -l /dev/serial*
ls -l /dev/ttyAMA* /dev/ttyS* 2>/dev/null
```

Do not casually remove or change the console configuration on a remotely accessed board. It may affect boot diagnostics or access.

## 10. Communication debugging lessons

### TX/RX crossing

A concrete failure was caused by incorrect TX/RX wiring. Correcting the cross-connection resolved communication:
- endpoint A TX -> endpoint B RX;
- endpoint A RX <- endpoint B TX;
- GND shared.

When serial communication fails, verify the physical direction before changing baud rate, register configuration or driver code.

### Separate the layers during debugging

Debug in this order:
1. Is the intended UART peripheral enabled in the active Device Tree?
2. Does the expected AMBA device appear in sysfs?
3. Which driver is bound to it?
4. Which tty device is associated with it?
5. Is the intended GPIO pin mux configured?
6. Are TX/RX crossed correctly and grounds common?
7. Do both endpoints use matching baud rate, data bits, parity and stop bits?
8. Is a console or another process already using the UART?
9. Does the hardware status/register behavior agree with the driver logic?

Do not immediately blame the kernel driver when the actual issue may be pin mux or cable direction.

## 11. Useful investigation command set

Run these on the actual Pi and preserve the output when asking an AI for help.

```bash
# Board / kernel / architecture
uname -a
cat /etc/os-release
cat /proc/cmdline

# Boot configuration
cat /boot/firmware/config.txt

# Device Tree / AMBA discovery
ls -l /sys/bus/amba/devices/
ls -l /sys/bus/amba/drivers/

# TTY devices and aliases
ls -l /dev/serial*
ls -l /dev/ttyAMA* /dev/ttyS* 2>/dev/null

# Driver association (adjust device path to observed device)
readlink -f /sys/bus/amba/devices/fe201600.serial/driver

# Kernel messages
dmesg | grep -iE 'uart|serial|ttyAMA|ttyS|amba'

# Kernel configuration, where available
zgrep -E 'CONFIG_ARM_AMBA|CONFIG_SERIAL_AMBA_PL011|CONFIG_SERIAL_8250_BCM2835AUX|CONFIG_DEVTMPFS' /proc/config.gz 2>/dev/null
```

For a complete Device Tree dump:
```bash
dtc -I fs -O dts \
    -o running-device-tree.dts \
    /sys/firmware/devicetree/base
```

## 12. Historical facts versus unresolved details

### Confirmed by project history

- Raspberry Pi 4 Model B uses BCM2711.
- The project investigated both the mini UART and PL011 UARTs.
- Mini UART observation: `fe215040.serial`, base `0xfe215040`, IRQ 40, `bcm2835-aux-uart`, `/dev/ttyS0`.
- A PL011 device was observed at `fe201000.serial`.
- Enabling `dtoverlay=uart3` produced the UART3 AMBA device `fe201600.serial`.
- UART3 userspace node used in the working communication experiment: `/dev/ttyAMA3`.
- The PL011 driver is the in-tree `uart-pl011` AMBA driver.
- UART3 communication initially failed because TX/RX were crossed incorrectly; correcting the crossing resolved it.
- Later OS/kernel record: Debian 13.7, `6.18.50+rpt-rpi-v8`, AArch64.
- Kernel configuration included AMBA and PL011 support.
- `/proc/cmdline` later showed `console=ttyS0,115200`.

### Needs fresh confirmation before an AI should rely on it

- Which OS image and kernel are currently installed.
- Whether UART3 overlay is currently enabled.
- Which exact GPIO pins UART3 currently uses.
- Current AMBA device path, register resource range and IRQ for the selected PL011.
- Whether the PL011 in-tree driver is currently bound.
- Exact custom-driver source filename, module name and device-node name.
- Exact custom driver implementation state: probe-only, register test, polling TX/RX, interrupt-driven TX/RX, or full character driver.
- Exact interrupt-handling implementation and any experimentally discovered interrupt quirks.
- Exact baud rate and line format used in the final PL011 test.
- Whether any custom driver was successfully tested after the later Debian/kernel update.

Do not fill these gaps with guesses.

## 13. Important separation from the Dell PC project

The Dell OptiPlex 7060 example uses a 16550A-compatible UART and x86 Port I/O (`inb()` / `outb()`). The Raspberry Pi PL011 example uses MMIO (`ioremap`/managed mapping and `readl()`/`writel()`), Device Tree and AMBA.

Do not copy these Dell-specific concepts into the Pi PL011 driver:
- I/O port base `0x3F8`;
- IRQ 4;
- PnP ID `PNP0501`;
- `inb()` / `outb()`;
- 16550A DLAB/divisor-latch register behavior;
- Dell DB9 pin mapping.

The two projects are intended to teach how different hardware is discovered and accessed through different Linux frameworks.

## 14. How the next AI should continue

When the user asks to continue development:

1. First ask for or inspect the current Raspberry Pi driver source, Makefile and relevant logs if they are not attached.
2. Ask for fresh hardware state only when it materially affects the task. Prefer the command set in Section 11.
3. Identify the exact AMBA device and its bound driver before suggesting unbind/bind operations.
4. Use the resource information supplied by the AMBA device. Do not hardcode the UART3 physical address in a reusable driver.
5. Use managed MMIO mapping and correct PL011 accessors.
6. Respect pinctrl and Device Tree configuration. Peripheral register programming alone does not guarantee the header pins carry UART signals.
7. Explain each kernel API and synchronization decision. Do not dump a large replacement driver without explaining the architecture.
8. If a problem is observed, separate hardware wiring, pin mux, Device Tree, driver binding, UART register programming and userspace ownership as distinct possible causes.
9. Preserve working configurations and record every successful experiment, including exact commands and output.
10. Update this file when a new discovery is verified. Add a date and label the entry as confirmed, historical or unresolved.

---

## 15. Reference material

Use the exact hardware revision and kernel version when consulting documentation.

- Raspberry Pi configuration and Device Tree overlay documentation:
  https://www.raspberrypi.com/documentation/computers/configuration.html
- Raspberry Pi `config.txt` documentation:
  https://www.raspberrypi.com/documentation/computers/config_txt.html
- Raspberry Pi firmware Device Tree overlay README:
  https://github.com/raspberrypi/firmware/blob/master/boot/overlays/README
- Linux Device Tree usage model:
  https://docs.kernel.org/devicetree/usage-model.html
- Linux AMBA bus header:
  https://github.com/torvalds/linux/blob/master/include/linux/amba/bus.h
- Linux PL011 driver source:
  https://github.com/torvalds/linux/blob/master/drivers/tty/serial/amba-pl011.c
- Linux device I/O documentation:
  https://docs.kernel.org/driver-api/device-io.html
- Arm PrimeCell PL011 documentation / Technical Reference Manual: consult the official Arm documentation for the exact PL011 revision used by the SoC.

---

## 16. Provenance note

This handoff was assembled from the project's recorded discussions and technical notes available at the time of writing. It deliberately does **not** claim to remember every line of every historical terminal session or every revision of the custom driver source.

The most important missing evidence for a truly exhaustive implementation-level handoff is the exact final Raspberry Pi custom-driver source and its associated build/test logs. Attach those alongside this file when asking an AI to explain or modify the implementation. The AI should then extend this document with verified function-by-function details rather than inventing them.
