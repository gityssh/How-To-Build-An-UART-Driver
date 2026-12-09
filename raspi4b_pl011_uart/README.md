# Raspberry Pi UART Driver (PL011)

> **Learning project:** Build and understand a Linux kernel UART driver
> for the PL011 controller on a Raspberry Pi 4 Model B.

This directory contains the Raspberry Pi implementation of the custom
YSSH PL011 UART driver. The driver is written as an **AMBA driver** and
exposes the UART through a Linux character device:

``` text
/dev/yssh_uart3
```

The goal of this directory is not merely to compile a `.ko` file. It is
to understand how Linux discovers a hardware peripheral, binds a driver
to it, maps its registers, configures it, handles interrupts, moves data
between hardware and software buffers, and exposes the result to a
userspace application.

This README follows the actual source file, `yssh_my_PL011.c`, and
explains its architecture and functions. The source code is the final
authority for exact implementation details. Where a behaviour depends on
the board configuration or kernel version, that dependency is called out
explicitly.

------------------------------------------------------------------------

## Contents

1.  [What we are building](#1-what-we-are-building)
2.  [Hardware and software
    requirements](#2-hardware-and-software-requirements)
3.  [Hardware connections](#3-hardware-connections)
4.  [UART voltage levels and level
    shifters](#4-uart-voltage-levels-and-level-shifters)
5.  [Enable UART3 on Raspberry Pi 4](#5-enable-uart3-on-raspberry-pi-4)
6.  [Understand the hardware before loading the
    driver](#6-understand-the-hardware-before-loading-the-driver)
7.  [Repository files and build
    system](#7-repository-files-and-build-system)
8.  [Driver architecture](#8-driver-architecture)
9.  [Source-code walkthrough](#9-source-code-walkthrough)
    -   [Header files](#91-header-files)
    -   [Configuration macros](#92-configuration-macros)
    -   [PL011 register definitions](#93-pl011-register-definitions)
    -   [Private ioctl interface](#94-private-ioctl-interface)
    -   [Private driver structure](#95-private-driver-structure)
    -   [Reference counting](#96-reference-counting)
    -   [FIFO condition helpers](#97-fifo-condition-helpers)
    -   [Hardware initialization](#98-hardware-initialization)
    -   [TX FIFO helper](#99-tx-fifo-helper)
    -   [Interrupt service routine](#910-interrupt-service-routine)
    -   [Character-device operations](#911-character-device-operations)
    -   [ioctl operations](#912-ioctl-operations)
    -   [Character-device
        registration](#913-character-device-registration)
    -   [AMBA matching, probe and
        remove](#914-amba-matching-probe-and-remove)
    -   [Module registration](#915-module-registration)
10. [How transmission works](#10-how-transmission-works)
11. [How reception works](#11-how-reception-works)
12. [Concurrency and lifetime
    management](#12-concurrency-and-lifetime-management)
13. [Build the module](#13-build-the-module)
14. [Release the in-tree driver and load our
    driver](#14-release-the-in-tree-driver-and-load-our-driver)
15. [Test from userspace](#15-test-from-userspace)
16. [Debugging and useful
    observations](#16-debugging-and-useful-observations)
17. [Remove the custom driver and restore the original
    driver](#17-remove-the-custom-driver-and-restore-the-original-driver)
18. [Important limitations and learning
    opportunities](#18-important-limitations-and-learning-opportunities)
19. [Suggested photographs and
    diagrams](#19-suggested-photographs-and-diagrams)
20. [What to learn next](#20-what-to-learn-next)
21. [References](#21-references)

------------------------------------------------------------------------

# 1. What we are building

We are writing a Linux kernel driver for the **PL011 UART controller**
available in the Broadcom BCM2711 SoC used by the Raspberry Pi 4.

The driver:

-   Matches a PL011-compatible AMBA peripheral using its peripheral ID.
-   Obtains the UART clock and enables it.
-   Maps the UART's memory-mapped registers into kernel virtual address
    space.
-   Configures the UART for **9600 baud, 8 data bits, no parity, one
    stop bit (8N1)**.
-   Uses hardware interrupts for receiving and transmitting data.
-   Uses software FIFOs to buffer data between userspace and the
    hardware.
-   Registers a Linux character device at `/dev/yssh_uart3`.
-   Implements `open()`, `read()`, `write()`, `poll()` and custom
    `ioctl()` operations.
-   Handles device removal while file descriptors may still be open.

The implementation is an educational, interrupt-driven driver. It is
**not a replacement for the Linux in-tree PL011 serial driver**. The
in-tree driver integrates with the Linux serial core and handles many
production concerns that this learning driver does not attempt to
implement.

## 1.1 The complete data path

``` text
                 USER SPACE
        +--------------------------+
        | Application              |
        | open() / read() / write()|
        | poll() / ioctl()         |
        +------------+-------------+
                     |
                     | System calls
                     v
                 KERNEL SPACE
        +--------------------------+
        | Character device         |
        | file_operations          |
        +------------+-------------+
                     |
                     v
        +--------------------------+
        | YSSH PL011 driver         |
        |                          |
        | TX software FIFO         |
        | RX software FIFO         |
        | Mutexes / spinlock        |
        | Wait queues              |
        +------------+-------------+
                     |
              +------+------+
              |             |
              v             v
        TX interrupt    RX interrupt
              |             ^
              v             |
        +--------------------------+
        | PL011 UART controller    |
        | Hardware TX/RX FIFOs     |
        | Registers                |
        +------------+-------------+
                     |
                     v
              GPIO alternate
              function pins
                     |
                     v
              External UART device
```

The important idea is that userspace does not directly manipulate UART
registers. It interacts with a character device. The driver manages the
hardware and moves bytes between software buffers and the PL011 FIFOs.

------------------------------------------------------------------------

# 2. Hardware and software requirements

## 2.1 Hardware

  -----------------------------------------------------------------------
  Item                                Purpose
  ----------------------------------- -----------------------------------
  Raspberry Pi 4 Model B              Target system containing the
                                      BCM2711 SoC

  microSD card and Raspberry Pi OS    Linux operating system

  Stable Raspberry Pi power supply    Powers the board

  USB-to-TTL UART adapter or another  External serial communication
  UART device                         partner

  Jumper wires                        TX, RX and GND connections

  Logic-level converter, if required  Protects 3.3 V GPIO from
                                      incompatible logic voltage

  MAX3232 board, if required          Converts between TTL UART and true
                                      RS-232 voltage levels

  Logic analyser or oscilloscope,     Observes TX/RX waveforms
  optional                            
  -----------------------------------------------------------------------

## 2.2 Software

-   Raspberry Pi OS 64-bit.
-   Kernel headers or a configured kernel build tree matching the
    running kernel.
-   A suitable AArch64 cross-compiler if building on another machine.
-   `make`, `gcc` and standard build tools.
-   `dtc` (Device Tree Compiler), useful for inspecting the active
    Device Tree.
-   `minicom`, `picocom`, `screen` or a small userspace test program.
-   `dmesg`, `lsmod`, `modinfo` and standard sysfs tools.

Check the running kernel:

``` bash
uname -a
uname -r
uname -m
```

For this project, `uname -m` should normally report `aarch64` when
running a 64-bit Raspberry Pi OS.

------------------------------------------------------------------------

# 3. Hardware connections

## 3.1 UART3 pins on Raspberry Pi 4

This project uses **UART3**. With the standard Raspberry Pi 4 `uart3`
overlay pin assignment, the TX and RX signals are:

  UART signal     BCM GPIO   Physical header pin Direction from Pi
  ------------- ---------- --------------------- -------------------
  UART3 TXD          GPIO4                 Pin 7 Output
  UART3 RXD          GPIO5                Pin 29 Input
  GND                  GND    Pin 6, 9, 14, etc. Common reference

The UART3 overlay may also assign GPIO6 and GPIO7 to the hardware
flow-control signals. We are only using TX, RX and GND in the basic
connection.

**Always confirm the pin assignment on the actual system:**

``` bash
dtoverlay -h uart3
```

Also inspect the overlay documentation installed on the Pi:

``` bash
grep -n -A 35 -B 5 "Name:   uart3" /boot/firmware/overlays/README
```

On older Raspberry Pi OS installations, the boot files may be under
`/boot/` rather than `/boot/firmware/`.

## 3.2 Cross TX and RX

UART is normally a point-to-point connection. The transmitter of one
device must connect to the receiver of the other device.

``` text
Raspberry Pi 4                         External UART device
+------------------+                 +----------------------+
|                  |                 |                      |
| GPIO4 / TXD3 ----+---------------->+ RX                    |
|                  |                 |                      |
| GPIO5 / RXD3 <---+-----------------+ TX                    |
|                  |                 |                      |
| GND -------------+-----------------+ GND                   |
|                  |                 |                      |
+------------------+                 +----------------------+
```

Do not connect TX to TX or RX to RX.

## 3.3 Why is GND required?

UART transmits voltage levels relative to a ground reference. Both
devices must agree on what represents logic-low and logic-high.

The common ground provides that shared reference.

Without a common ground, the receiver may see unpredictable voltage
levels even if TX and RX are connected correctly.

## 3.4 Do not connect the Pi's 5 V pin to a UART signal

The 5 V header pin is a power output. It is not the UART logic-high
voltage.

The Pi's GPIO signals use 3.3 V logic. Do not apply 5 V directly to
GPIO4 or GPIO5.

------------------------------------------------------------------------

# 4. UART voltage levels and level shifters

A UART describes the method used to transmit serial bits. It does not,
by itself, specify the electrical voltage standard.

This distinction is extremely important.

## 4.1 3.3 V TTL/CMOS UART

Many USB-to-TTL adapters and microcontroller UART pins use 3.3 V logic.

Typical signal levels:

-   Logic low: approximately 0 V.
-   Logic high: approximately 3.3 V.

If the external device also uses compatible 3.3 V UART logic, the
connection can normally be direct:

``` text
Pi TX  ----------------> Device RX
Pi RX  <---------------- Device TX
Pi GND ----------------- Device GND
```

Check the external module's datasheet. Do not assume that every device
advertised as a UART device uses 3.3 V logic.

## 4.2 5 V TTL UART

Some microcontrollers and UART modules use 5 V logic.

The Raspberry Pi GPIO inputs are **not 5 V tolerant**. Applying 5 V to a
GPIO can permanently damage the SoC.

If the external device's TX output can reach 5 V, level-shift that
signal before it reaches the Pi's RX input.

A suitable bidirectional or direction-aware logic-level converter can be
used. For a simple one-way signal, a properly designed resistor divider
may sometimes be appropriate, but its resistor values, edge speed, input
thresholds and source characteristics must be checked. A proper
logic-level translator is the safer general solution.

Example signal arrangement:

``` text
Pi TX (3.3 V) --------------------> Device RX
Pi RX (3.3 V) <---- Level shifter <---- Device TX (5 V)
Pi GND --------------------------- Device GND
```

Depending on the translator, the Pi TX path may also need translation if
the 5 V device does not recognise 3.3 V as a valid logic-high level.

## 4.3 RS-232 is not TTL UART

A DB9 connector often indicates an RS-232 interface, not 3.3 V or 5 V
TTL UART.

RS-232 uses different voltage levels and polarity. Its signal voltage
can be positive or negative relative to ground. It must not be connected
directly to Raspberry Pi GPIO pins.

Use a transceiver such as **MAX3232** between the RS-232 side and the
Pi's 3.3 V UART side.

``` text
Raspberry Pi GPIO UART          MAX3232             RS-232 device
+-------------------+      +---------------+      +--------------+
| TX ---------------+----->| TTL input     |      |              |
|                   |      |               |      |              |
| RX <--------------+------| TTL output    |<---->| RS-232       |
|                   |      |               |      |              |
| GND --------------+------+ GND           +------+ GND          |
+-------------------+      +---------------+      +--------------+
```

Follow the MAX3232 board's pin labels and datasheet. The board's
TTL-side supply voltage and logic levels must be compatible with the Pi.

**Remember:**

  -----------------------------------------------------------------------
  Interface               Electrical signalling   Directly connect to Pi
                                                  GPIO?
  ----------------------- ----------------------- -----------------------
  3.3 V TTL UART          0 V / 3.3 V logic       Usually yes, after
                                                  checking compatibility

  5 V TTL UART            0 V / 5 V logic         No, level translation
                                                  is required

  RS-232                  Bipolar, inverted       No, use a MAX3232-type
                          signalling              transceiver
  -----------------------------------------------------------------------

The MAX3232 is not simply a voltage divider. It performs the electrical
conversion and inversion required by RS-232.

------------------------------------------------------------------------

# 5. Enable UART3 on Raspberry Pi 4

The BCM2711 contains multiple UART peripherals. The additional UARTs on
Raspberry Pi 4 are generally disabled until enabled through Device Tree
overlays.

## 5.1 Enable the overlay

Open the boot configuration file:

``` bash
sudo nano /boot/firmware/config.txt
```

Add:

``` ini
dtoverlay=uart3
```

Save the file and reboot:

``` bash
sudo reboot
```

On older Raspberry Pi OS versions, the configuration file may be:

``` text
/boot/config.txt
```

The overlay enables the UART3 peripheral and configures the associated
pin functions according to the overlay's defaults and options.

## 5.2 Inspect the active Device Tree

The firmware applies the overlay before Linux starts. Linux receives the
resulting Device Tree.

The live Device Tree is exposed under:

``` bash
/sys/firmware/devicetree/base/
```

You can reconstruct a readable DTS file:

``` bash
sudo dtc -I fs -O dts \
    -o running-device-tree.dts \
    /sys/firmware/devicetree/base
```

Search for serial controller nodes:

``` bash
grep -in -A 20 -B 5 "serial@" running-device-tree.dts
```

The UART3 controller used in our experiments appeared at:

``` text
fe201600.serial
```

The corresponding MMIO base address is:

``` text
0xFE201600
```

The exact live Device Tree is the source of truth. Do not copy an
address or pin assignment from another board without checking it.

## 5.3 Confirm the AMBA device exists

``` bash
ls /sys/bus/amba/devices/
```

In our setup, the UART3 device appeared as:

``` text
fe201600.serial
```

Inspect its driver link:

``` bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

Before our custom driver is loaded, it will normally be associated with
the existing in-tree PL011 driver.

Inspect the available AMBA drivers:

``` bash
ls /sys/bus/amba/drivers/
```

The existing driver is normally named:

``` text
uart-pl011
```

------------------------------------------------------------------------

# 6. Understand the hardware before loading the driver

Our driver is not discovering an arbitrary serial port. It is binding to
a known PL011 peripheral described by the platform.

The important pieces are:

  Item                              Meaning in this project
  --------------------------------- -----------------------------------------
  SoC                               Broadcom BCM2711
  UART controller                   ARM PrimeCell PL011
  Linux bus framework               AMBA
  Device instance                   `fe201600.serial` in our observed setup
  MMIO base                         `0xFE201600` in our observed setup
  Hardware driver already present   `uart-pl011`
  Our driver name                   `yssh_uart`
  Userspace device node             `/dev/yssh_uart3`

## 6.1 Why AMBA?

The PL011 is an AMBA peripheral. Linux has an AMBA bus framework that
represents these devices and allows an AMBA driver to match and bind to
them.

That is why this source uses:

``` c
#include <linux/amba/bus.h>
```

and declares:

``` c
static struct amba_driver yssh_uart_driver = {
    ...
};
```

This is not a generic platform driver. It is an AMBA driver.

## 6.2 Device discovery versus driver binding

These are two different operations:

1.  Firmware describes the UART hardware in the Device Tree.
2.  Linux creates a device object for the peripheral.
3.  The AMBA bus matches the device's peripheral ID against registered
    AMBA drivers.
4.  The matching driver's `probe()` callback is called.

The Device Tree describes where the hardware is and how it is
configured. The AMBA framework provides the Linux device/driver matching
mechanism.

## 6.3 Why we must unbind the existing driver

Linux already has a production PL011 driver. It normally claims this
peripheral first.

Two drivers must not independently control the same UART registers and
interrupt.

Before binding our experimental driver, we must safely release UART3
from `uart-pl011`.

**Do not unbind a UART used by the Linux console or an active login
terminal.** Confirm that UART3 is not serving as the console before
proceeding.

------------------------------------------------------------------------

# 7. Repository files and build system

The directory is expected to contain:

``` text
rasp_pi_uart/
├── README.md
├── yssh_my_PL011.c
├── Makefile
└── (generated build files)
```

The main source file is:

``` text
yssh_my_PL011.c
```

The Makefile contains:

``` make
obj-m += yssh_my_PL011.o

KDIR := $(abspath ../../build)
ARCH := arm64
CROSS_COMPILE := aarch64-linux-gnu-

all:
    $(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) modules

clean:
    $(MAKE) -C $(KDIR) M=$(CURDIR) clean
```

## 7.1 `obj-m`

``` make
obj-m += yssh_my_PL011.o
```

This tells Kbuild that `yssh_my_PL011.o` is an external kernel module
object.

The object name must match the source file:

``` text
yssh_my_PL011.c
```

Kbuild compiles the source and links the resulting module:

``` text
yssh_my_PL011.ko
```

The `.ko` extension means kernel object.

## 7.2 `KDIR`

``` make
KDIR := $(abspath ../../build)
```

`KDIR` is the path to the configured Linux kernel build directory.

The path is resolved relative to the directory from which `make` is run.
With the current Makefile, `../../build` must point to the kernel build
tree you intend to use.

Check it:

``` bash
realpath ../../build
ls ../../build
```

The kernel build tree must be prepared for the target Raspberry Pi
kernel. It is not enough to point to an arbitrary folder containing
Linux source code.

If your kernel build directory is elsewhere, change `KDIR` accordingly.

## 7.3 `ARCH`

``` make
ARCH := arm64
```

This tells Kbuild that the target architecture is 64-bit ARM.

## 7.4 `CROSS_COMPILE`

``` make
CROSS_COMPILE := aarch64-linux-gnu-
```

This is the prefix for the cross-compilation toolchain.

Kbuild can construct tool names such as:

``` text
aarch64-linux-gnu-gcc
aarch64-linux-gnu-ld
```

If you build directly on the Raspberry Pi using its native compiler, the
cross-compiler prefix may need to be removed or set to an empty value.

## 7.5 The `all` target

``` make
all:
    $(MAKE) -C $(KDIR) M=$(CURDIR) ARCH=$(ARCH) CROSS_COMPILE=$(CROSS_COMPILE) modules
```

-   `$(MAKE)` invokes GNU Make recursively.
-   `-C $(KDIR)` changes to the kernel build directory.
-   `M=$(CURDIR)` tells Kbuild where the external module source is
    located.
-   `ARCH` selects the target architecture.
-   `CROSS_COMPILE` selects the cross-toolchain prefix.
-   `modules` asks Kbuild to build external kernel modules.

The important point is that we are using the Linux kernel's own build
system. We are not compiling a kernel driver with a normal standalone
GCC command.

## 7.6 The `clean` target

``` make
clean:
    $(MAKE) -C $(KDIR) M=$(CURDIR) clean
```

This asks Kbuild to remove generated external-module build files.

It does not delete our source code.

## 7.7 Kernel version compatibility

Kernel modules are closely tied to the kernel they are built for.

Before building, check:

``` bash
uname -r
```

Make sure the build tree and configuration correspond to the kernel that
will load the module. A module built against the wrong kernel
configuration or version may fail to load or may have ABI
incompatibilities.

------------------------------------------------------------------------

# 8. Driver architecture

Before reading individual functions, understand the main components of
`struct yssh_uart`.

``` text
struct yssh_uart
│
├── Hardware
│   ├── membase
│   ├── clk
│   ├── uartclk
│   ├── irq
│   └── baudrate
│
├── Character device
│   ├── devt
│   ├── cdev
│   ├── char_class
│   └── char_device
│
├── Software buffers
│   ├── tx_fifo
│   └── rx_fifo
│
├── Synchronization
│   ├── lock
│   ├── tx_mutex
│   ├── rx_mutex
│   ├── tx_wait
│   └── rx_wait
│
└── Lifetime
    ├── refcount
    └── dead
```

The structure stores the state of one instance of our UART driver.

It is allocated during `probe()` and released only after the device has
been removed and all open file descriptors have dropped their
references.

## 8.1 Two different FIFO layers

There are two buffering layers:

1.  **Hardware FIFO:** small FIFO inside the PL011 controller.
2.  **Software FIFO:** 4096-byte buffer allocated in kernel memory by
    our driver.

The hardware FIFO handles short bursts and decouples the UART's serial
bit timing from CPU execution.

The software FIFO allows userspace to submit or consume data without
having to match the exact timing of the hardware.

The two FIFOs are not interchangeable. The driver moves bytes between
them.

------------------------------------------------------------------------

# 9. Source-code walkthrough

This section follows `yssh_my_PL011.c` from top to bottom.

## 9.1 Header files

The source includes several Linux kernel headers:

``` c
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
```

These provide module infrastructure, kernel logging and module
initialization support.

``` c
#include <linux/amba/bus.h>
#include <linux/io.h>
#include <linux/ioport.h>
```

-   `amba/bus.h` provides AMBA device and driver definitions.
-   `io.h` provides MMIO mapping and register access helpers such as
    `readl()` and `writel()`.
-   `ioport.h` provides resource-related definitions.

``` c
#include <linux/slab.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
```

These support memory allocation, file operations, character devices,
device objects and error-pointer handling.

``` c
#include <linux/clk.h>
#include <linux/uaccess.h>
#include <linux/math64.h>
```

-   `clk.h` provides the common clock framework API.
-   `uaccess.h` provides safe copying between userspace and kernel
    memory.
-   `math64.h` provides helpers for 64-bit arithmetic.

``` c
#include <linux/interrupt.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/kfifo.h>
#include <linux/poll.h>
#include <linux/mutex.h>
#include <linux/kref.h>
```

These headers provide the interrupt API, spinlocks, wait queues, FIFOs,
polling support, mutexes and reference counting.

``` c
#include <linux/ioctl.h>
```

This provides macros for defining ioctl command numbers.

The driver uses many kernel subsystems. Each header is included because
the source uses APIs belonging to that subsystem.

## 9.2 Configuration macros

``` c
#define DRIVER_NAME       "yssh_uart"
#define DEVICE_NAME       "yssh_uart3"
#define CLASS_NAME        "yssh_uart"

#define UART_BAUDRATE     9600

#define UART_FIFO_SIZE    4096
#define TEMP_BUF_SIZE     256
```

-   `DRIVER_NAME` is the driver name used during registration and IRQ
    setup.
-   `DEVICE_NAME` is the name of the character device created under
    `/dev`.
-   `CLASS_NAME` is the Linux device class name.
-   `UART_BAUDRATE` is the default baud rate used during initial
    hardware configuration.
-   `UART_FIFO_SIZE` is the capacity requested for each software FIFO.
-   `TEMP_BUF_SIZE` limits each temporary userspace-copy chunk to 256
    bytes.

The 4096-byte software FIFOs are not the PL011 hardware FIFOs. They are
buffers in system RAM.

## 9.3 PL011 register definitions

The PL011 exposes a register interface. The driver uses offsets relative
to the mapped base address.

For example:

``` c
#define UARTDR       0x000
#define UARTFR       0x018
#define UARTIBRD     0x024
#define UARTFBRD     0x028
#define UARTLCR_H    0x02C
#define UARTCR       0x030
```

If the MMIO base is `0xFE201600`, the physical address corresponding to
`UARTFR` is:

``` text
0xFE201600 + 0x018 = 0xFE201618
```

The driver does not directly dereference that physical address. It
accesses the mapped register through `uart->membase`.

Important registers used by this implementation:

  Register           Offset Purpose
  --------------- --------- -------------------------------------------
  `UARTDR`          `0x000` Data register for transmit and receive
  `UARTRSR_ECR`     `0x004` Receive status and error-clear register
  `UARTFR`          `0x018` Flag register, including FIFO state
  `UARTIBRD`        `0x024` Integer baud-rate divisor
  `UARTFBRD`        `0x028` Fractional baud-rate divisor
  `UARTLCR_H`       `0x02C` Line control, data format and FIFO enable
  `UARTCR`          `0x030` Main control register
  `UARTIFLS`        `0x034` Interrupt FIFO trigger levels
  `UARTIMSC`        `0x038` Interrupt mask set/clear
  `UARTRIS`         `0x03C` Raw interrupt status
  `UARTMIS`         `0x040` Masked interrupt status
  `UARTICR`         `0x044` Interrupt clear register

### Why define offsets instead of writing addresses everywhere?

A register offset gives the code a meaningful name.

Instead of writing:

``` c
readl(uart->membase + 0x018);
```

we write:

``` c
readl(uart->membase + UARTFR);
```

This improves readability and makes it easier to compare the source
against the PL011 technical reference manual.

### UARTFR bits

``` c
#define UARTFR_BUSY  BIT(3)
#define UARTFR_RXFE  BIT(4)
#define UARTFR_TXFF  BIT(5)
#define UARTFR_TXFE  BIT(7)
```

-   `BUSY`: the UART is currently transmitting data.
-   `RXFE`: the receive FIFO is empty.
-   `TXFF`: the transmit FIFO is full.
-   `TXFE`: the transmit FIFO is empty.

Notice the difference between `TXFE` and `BUSY`:

-   `TXFE` means the hardware TX FIFO contains no queued characters.
-   `BUSY` indicates the UART is still transmitting, including the bits
    being shifted out.

Therefore, an empty TX FIFO does not necessarily mean the final stop bit
has already left the TX pin.

### UARTLCR_H bits

``` c
#define UARTLCR_H_FEN     BIT(4)
#define UARTLCR_H_WLEN_8  (3 << 5)
```

-   `FEN` enables the hardware FIFOs.
-   `WLEN_8` selects eight data bits.

The driver combines these bits to configure 8-bit data and enable the
FIFOs. The parity and stop-bit fields remain zero, selecting no parity
and one stop bit.

### UARTCR bits

``` c
#define UARTCR_UARTEN  BIT(0)
#define UARTCR_TXE     BIT(8)
#define UARTCR_RXE     BIT(9)
```

-   `UARTEN` enables the UART peripheral.
-   `TXE` enables the transmitter.
-   `RXE` enables the receiver.

All three are set when the driver enables the controller.

### Interrupt bits

``` c
#define UART_INT_RX  BIT(4)
#define UART_INT_TX  BIT(5)
#define UART_INT_RT  BIT(6)
```

These represent receive, transmit and receive-timeout interrupt sources.

The driver also defines framing, parity, break and overrun error
interrupt bits. `UART_INT_ERR_MASK` groups the error bits, and
`UART_INT_ALL` combines the interrupt sources this driver understands.

Grouping bits into masks makes it easier to enable, test and clear
related interrupt sources.

## 9.4 Private ioctl interface

The driver defines commands for operations that are specific to this
implementation:

``` c
#define YSSH_UART_MAGIC       'Y'

#define YSSH_UART_SET_BAUD    _IOW(YSSH_UART_MAGIC, 1, u32)
#define YSSH_UART_GET_BAUD    _IOR(YSSH_UART_MAGIC, 2, u32)
#define YSSH_UART_GET_STATUS  _IOR(YSSH_UART_MAGIC, 3, struct yssh_uart_status)
#define YSSH_UART_CLEAR_RX    _IO(YSSH_UART_MAGIC, 4)
#define YSSH_UART_CLEAR_TX    _IO(YSSH_UART_MAGIC, 5)
```

The ioctl macros encode information into a command number:

-   The magic value identifies this driver's ioctl family.
-   The command number identifies the operation.
-   `_IOW` indicates data is passed from userspace to the kernel.
-   `_IOR` indicates data is returned from the kernel to userspace.
-   `_IO` indicates that the command has no data argument.

The status structure is:

``` c
struct yssh_uart_status {
    u32 fr;
    u32 ris;
    u32 mis;
    u32 imsc;
    u32 cr;
};
```

It stores snapshots of selected PL011 registers:

-   `fr`: UART flag register.
-   `ris`: raw interrupt status.
-   `mis`: masked interrupt status.
-   `imsc`: interrupt mask.
-   `cr`: UART control register.

These definitions must also be available to the userspace test program.
A good repository improvement is to move the shared ioctl definitions
and status structure into a small public header, for example
`yssh_uart_ioctl.h`, and include that header from both the kernel driver
and the userspace application. Do not independently redefine the command
values in two files.

## 9.5 Private driver structure

``` c
struct yssh_uart {
    void __iomem *membase;
    u32 baudrate;

    struct clk *clk;
    unsigned long uartclk;

    int irq;

    dev_t devt;
    struct cdev cdev;

    struct class *char_class;
    struct device *char_device;

    struct kfifo tx_fifo;
    struct kfifo rx_fifo;

    spinlock_t lock;

    struct mutex tx_mutex;
    struct mutex rx_mutex;

    wait_queue_head_t tx_wait;
    wait_queue_head_t rx_wait;

    struct kref refcount;

    bool dead;
};
```

This is the central state structure of the driver.

### Hardware fields

-   `membase` is the kernel virtual address used to access the UART's
    MMIO registers.
-   `baudrate` is a software copy of the baud rate last configured by
    this driver.
-   `clk` is the clock handle obtained through the common clock
    framework.
-   `uartclk` stores the UART input clock rate in hertz.
-   `irq` stores the Linux IRQ number assigned to this UART.

### Character-device fields

-   `devt` stores the allocated device number, containing major and
    minor numbers.
-   `cdev` connects this device number to our `file_operations`.
-   `char_class` stores the class used to create the userspace-visible
    device.
-   `char_device` stores the device object created under that class.

### FIFO fields

-   `tx_fifo` buffers data waiting to be transmitted.
-   `rx_fifo` buffers data received from the UART until userspace reads
    it.

### Synchronization fields

-   `lock` protects shared state accessed by both process context and
    interrupt context.
-   `tx_mutex` serializes writers.
-   `rx_mutex` serializes readers.
-   `tx_wait` is the wait queue for writers waiting for TX FIFO space.
-   `rx_wait` is the wait queue for readers waiting for received data.

### Lifetime fields

-   `refcount` keeps the private structure alive while open file
    descriptors still refer to it.
-   `dead` indicates that the hardware device has been removed and new
    hardware operations must stop.

The `dead` flag is particularly important because a process may keep
`/dev/yssh_uart3` open while the AMBA device is being unbound.

## 9.6 Reference counting: `yssh_uart_release_ref()`

``` c
static void yssh_uart_release_ref(struct kref *ref)
{
    struct yssh_uart *uart;

    uart = container_of(ref, struct yssh_uart, refcount);

    kfifo_free(&uart->tx_fifo);
    kfifo_free(&uart->rx_fifo);

    kfree(uart);
}
```

This is the final cleanup callback for the private structure.

### `container_of()`

The callback receives a pointer to the embedded `refcount` member. It
needs the address of the complete `struct yssh_uart`.

`container_of()` calculates the address of the containing structure from
the address of one of its members.

### `kfifo_free()`

Both software FIFOs were allocated dynamically. They must be released
before the containing structure is freed.

### `kfree()`

Finally, the private structure itself is released.

This callback is invoked only when the reference count reaches zero. The
probe path owns an initial reference, and each successful `open()`
obtains another reference.

This prevents a use-after-free when a process keeps a file descriptor
open after the device is unbound.

## 9.7 FIFO condition helpers

### `yssh_uart_rx_ready()`

``` c
static bool yssh_uart_rx_ready(struct yssh_uart *uart)
{
    unsigned long flags;
    bool ready;

    spin_lock_irqsave(&uart->lock, flags);
    ready = !kfifo_is_empty(&uart->rx_fifo);
    spin_unlock_irqrestore(&uart->lock, flags);

    return ready;
}
```

This function checks whether the software RX FIFO contains data.

It takes the spinlock because the interrupt handler can add data to this
FIFO while a process is checking it.

`spin_lock_irqsave()`:

1.  Saves the current interrupt state.
2.  Disables local interrupts.
3.  Acquires the spinlock.

The matching `spin_unlock_irqrestore()` releases the lock and restores
the saved interrupt state.

This prevents the same CPU from being interrupted by the UART handler
while it holds the lock in process context.

The function returns `true` if at least one byte is available.

### `yssh_uart_tx_space()`

``` c
static bool yssh_uart_tx_space(struct yssh_uart *uart)
{
    unsigned long flags;
    bool space;

    spin_lock_irqsave(&uart->lock, flags);
    space = !uart->dead && kfifo_avail(&uart->tx_fifo) > 0;
    spin_unlock_irqrestore(&uart->lock, flags);

    return space;
}
```

This checks whether a writer can insert at least one byte into the
software TX FIFO.

Two conditions must be true:

-   The device must not have been removed.
-   The TX FIFO must have free space.

This function is used as a condition in `wait_event_interruptible()`.

## 9.8 Hardware initialization: `yssh_uart_hw_init()`

This function configures the PL011 hardware.

``` c
static int yssh_uart_hw_init(struct amba_device *adev,
                             struct yssh_uart *uart)
```

It returns zero on success or a negative error code on failure.

### Step 1: Obtain the UART clock

``` c
uart->clk = devm_clk_get(&adev->dev, NULL);
```

Linux platforms describe peripheral clocks through the common clock
framework.

`devm_clk_get()` obtains the clock associated with this AMBA device. The
`NULL` connection ID requests the default clock.

The function returns an error pointer on failure, so the code uses:

``` c
if (IS_ERR(uart->clk)) {
    ret = PTR_ERR(uart->clk);
    ...
    return ret;
}
```

-   `IS_ERR()` checks whether the returned pointer represents an error.
-   `PTR_ERR()` extracts the negative error code.

### Step 2: Enable the clock

``` c
ret = clk_prepare_enable(uart->clk);
```

Obtaining a clock handle does not necessarily mean the clock is running.

`clk_prepare_enable()` prepares and enables it. The peripheral needs its
clock to operate.

If later initialization fails, the error path calls:

``` c
clk_disable_unprepare(uart->clk);
```

The same disable operation is performed during normal device removal.

### Step 3: Read the input clock frequency

``` c
uart->uartclk = clk_get_rate(uart->clk);
```

The baud-rate divisor depends on the UART input clock.

The driver checks that the rate is not zero. A zero clock rate makes the
baud-rate calculation invalid.

The code logs the rate:

``` c
dev_info(&adev->dev, "UART clock: %lu Hz\n", uart->uartclk);
```

This is useful because the divisor must be calculated from the actual
clock supplied by the platform, not from a guessed frequency.

### Step 4: Disable the UART before reconfiguration

``` c
writel(0, uart->membase + UARTCR);
```

The control register is cleared before changing the line-control and
baud-rate configuration.

This avoids reconfiguring the controller while it is actively operating.

### Step 5: Mask and clear interrupts

``` c
writel(0, uart->membase + UARTIMSC);
writel(0x7FF, uart->membase + UARTICR);
```

The first write masks all interrupt sources.

The second write clears the pending interrupt conditions represented by
the PL011 interrupt-clear register.

The driver does this before registering its interrupt handler and
enabling selected interrupts.

### Step 6: Calculate the baud-rate divisor

The PL011 uses integer and fractional baud-rate divisors.

The relationship is:

``` text
Baud divisor = UARTCLK / (16 × baud rate)
```

The divisor is represented as a 64-times-scaled value:

``` text
Scaled divisor = UARTCLK × 4 / baud rate
```

The source calculates it using:

``` c
scaled_div = DIV_ROUND_CLOSEST_ULL(
    (u64)uart->uartclk * 4,
    UART_BAUDRATE
);
```

`DIV_ROUND_CLOSEST_ULL()` performs rounded division using 64-bit
unsigned arithmetic.

The cast to `u64` ensures that multiplying the clock rate by four does
not overflow a smaller integer type.

The integer and fractional parts are extracted:

``` c
integer_div = scaled_div >> 6;
fractional_div = scaled_div & 0x3F;
```

Why shift by six?

The fractional divisor has six bits. Dividing the scaled value by 64
gives the integer part. The lower six bits contain the fractional part.

The driver validates the integer divisor before programming the
registers.

### Step 7: Program the divisor registers

``` c
writel(integer_div, uart->membase + UARTIBRD);
writel(fractional_div, uart->membase + UARTFBRD);
```

-   `UARTIBRD` receives the integer divisor.
-   `UARTFBRD` receives the fractional divisor.

The actual values depend on `uartclk` and the requested baud rate.

### Step 8: Update the software baud-rate value

``` c
uart->baudrate = UART_BAUDRATE;
```

This is a software shadow of the configured rate. It is later returned
by the `GET_BAUD` ioctl.

It is not a hardware register.

### Step 9: Configure 8N1 and enable FIFOs

``` c
writel(UARTLCR_H_WLEN_8 | UARTLCR_H_FEN,
       uart->membase + UARTLCR_H);
```

This sets eight data bits and enables the hardware FIFOs.

Parity and two-stop-bit selection remain clear, so the intended format
is 8N1.

### Step 10: Set FIFO interrupt trigger levels

``` c
writel(0, uart->membase + UARTIFLS);
```

The driver selects the lowest trigger level for both TX and RX according
to the PL011 IFLS encoding used here.

A lower RX threshold can make receive interrupts happen earlier, while a
TX threshold controls when the transmitter requests more data.

The exact threshold encoding should always be checked against the PL011
technical reference manual.

### Step 11: Enable the UART, transmitter and receiver

``` c
writel(UARTCR_UARTEN | UARTCR_TXE | UARTCR_RXE,
       uart->membase + UARTCR);
```

The UART peripheral, transmitter and receiver are enabled.

Interrupts remain masked at this point. The probe function requests the
IRQ before enabling the interrupt sources.

### Step 12: Error path

If the clock rate or divisor validation fails after the clock has been
enabled, execution jumps to:

``` c
err_disable_clk:
    clk_disable_unprepare(uart->clk);
    return ret;
```

This is important kernel-driver practice: resources acquired during
initialization must be released when a later operation fails.

## 9.9 TX FIFO helper: `yssh_uart_tx_fill_locked()`

``` c
static unsigned int yssh_uart_tx_fill_locked(struct yssh_uart *uart)
```

This helper moves bytes from the software TX FIFO into the PL011
hardware TX FIFO.

The function name ends in `_locked` because the caller must already hold
`uart->lock`.

``` c
while (!(readl(uart->membase + UARTFR) & UARTFR_TXFF)) {
```

Read the flag register and test `TXFF`.

-   If `TXFF` is set, the hardware FIFO is full.
-   If `TXFF` is clear, the hardware FIFO can accept another byte.

``` c
if (!kfifo_out(&uart->tx_fifo, &ch, 1))
    break;
```

`kfifo_out()` removes one byte from the software FIFO and stores it in
`ch`.

If no byte is available, the loop ends.

``` c
writel(ch, uart->membase + UARTDR);
sent++;
```

The byte is written to the PL011 data register. The hardware takes
responsibility for serialising it onto the TX line.

The helper returns the number of bytes transferred to the hardware FIFO.

It does **not** wait for the bytes to physically leave the pin.

## 9.10 Interrupt service routine: `yssh_uart_isr()`

``` c
static irqreturn_t yssh_uart_isr(int irq, void *dev_id)
```

The ISR is called by the Linux IRQ subsystem when the interrupt line is
asserted.

The `dev_id` pointer is the same private pointer supplied to
`request_irq()`. It allows the handler to find its own device state.

### Why does this handler inspect `UARTMIS`?

This driver requests a shared interrupt:

``` c
IRQF_SHARED
```

A shared IRQ line can be used by more than one device. The handler must
determine whether this UART actually generated an enabled interrupt.

``` c
mis = readl(uart->membase + UARTMIS);
handled = mis & UART_INT_ALL;

if (!handled)
    return IRQ_NONE;
```

If none of the interrupt sources handled by this driver are pending, it
returns `IRQ_NONE`. This tells the IRQ subsystem that this device did
not generate the interrupt.

If a relevant source is pending, the handler processes it and eventually
returns `IRQ_HANDLED`.

### RX interrupt handling

``` c
if (handled & (UART_INT_RX | UART_INT_RT | UART_INT_ERR_MASK)) {
```

The receive path runs for:

-   RX FIFO threshold interrupt.
-   Receive-timeout interrupt.
-   Receive error interrupt sources.

The driver drains the hardware RX FIFO:

``` c
while (!(readl(uart->membase + UARTFR) & UARTFR_RXFE)) {
```

`RXFE` means the hardware receive FIFO is empty. While it is not empty,
the driver reads a data word:

``` c
dr = readl(uart->membase + UARTDR);
```

The lower eight bits contain the received data byte. The upper error
bits can report framing, parity, break or overrun conditions.

``` c
errors = dr & 0xF00;
```

The code checks the error field.

If an error is present:

``` c
writel(0, uart->membase + UARTRSR_ECR);
```

the receive status/error-clear register is written to clear the error
state.

The byte is stored in the local `rx_buf` array:

``` c
rx_buf[rx_count++] = dr & 0xFF;
```

The local array limits how much data the ISR temporarily collects before
inserting it into the software FIFO. The PL011 hardware FIFO is smaller
than this local buffer in the intended configuration.

After draining the hardware FIFO, the handler takes the spinlock and
inserts the received bytes into the software RX FIFO:

``` c
inserted = kfifo_in(&uart->rx_fifo, rx_buf, rx_count);
```

If bytes were inserted, it sets `wake_rx = true`.

The actual wake-up occurs after the lock is released:

``` c
wake_up_interruptible(&uart->rx_wait);
```

This wakes processes blocked in `read()` waiting for received data.

### TX interrupt handling

``` c
if (handled & UART_INT_TX) {
```

A TX interrupt indicates that the hardware TX FIFO has reached its
configured threshold and can accept more data.

The handler takes the spinlock:

``` c
spin_lock_irqsave(&uart->lock, flags);
```

Then it refills the hardware FIFO:

``` c
sent = yssh_uart_tx_fill_locked(uart);
```

If the software TX FIFO is now empty:

``` c
if (kfifo_is_empty(&uart->tx_fifo)) {
```

the handler disables the TX interrupt:

``` c
imsc &= ~UART_INT_TX;
writel(imsc, uart->membase + UARTIMSC);
```

This is essential. If TX interrupts remain enabled while there is no
software data to send, the UART can keep generating unnecessary
interrupts.

After releasing the spinlock, the handler wakes writers if it has moved
data out of the software FIFO and created space:

``` c
wake_up_interruptible(&uart->tx_wait);
```

### Why does the ISR not use a mutex?

A hard interrupt handler must not sleep. Mutex acquisition may sleep, so
it is not suitable inside this ISR.

The driver uses a spinlock for the short shared operations performed
between process context and interrupt context.

### Why are wake-ups performed outside the spinlock?

The lock should be held only for the short critical section that
protects shared state. Waking tasks is done after releasing it to keep
the critical section short.

### A note about logging

`pr_debug()` is used for detailed interrupt diagnostics. Debug messages
can be enabled through the kernel's dynamic-debug mechanism if it is
available and configured.

Avoid adding large amounts of logging to a high-frequency interrupt
path. Logging can change timing and flood the kernel log.

## 9.11 Character-device operations

The driver exposes a character device. Linux routes userspace file
operations to the callbacks in `struct file_operations`.

### `yssh_uart_open()`

``` c
static int yssh_uart_open(struct inode *inode,
                          struct file *file)
```

This is called when a process opens `/dev/yssh_uart3`.

``` c
uart = container_of(inode->i_cdev, struct yssh_uart, cdev);
```

The inode contains the character-device pointer. `container_of()`
retrieves the containing `struct yssh_uart`.

The function then checks whether the device is still alive and obtains a
reference:

``` c
if (uart->dead ||
    !kref_get_unless_zero(&uart->refcount)) {
    ...
    return -ENODEV;
}
```

If the device has been removed or the reference count has already
reached zero, opening fails.

On success:

``` c
file->private_data = uart;
```

The private pointer is stored in the file object. The later `read()`,
`write()`, `poll()` and `ioctl()` callbacks retrieve the same driver
state from `file->private_data`.

Finally:

``` c
return nonseekable_open(inode, file);
```

UART streams are not ordinary seekable files. There is no meaningful
file offset to seek to in a live serial byte stream.

### `yssh_uart_release()`

``` c
static int yssh_uart_release(struct inode *inode,
                             struct file *file)
```

This is called when the file is closed.

``` c
struct yssh_uart *uart = file->private_data;
```

It retrieves the private structure and drops the reference acquired by
`open()`:

``` c
kref_put(&uart->refcount, yssh_uart_release_ref);
```

If this was the final reference, the reference-release callback frees
the FIFOs and the private structure.

### `yssh_uart_write()`

``` c
static ssize_t yssh_uart_write(struct file *file,
                               const char __user *buf,
                               size_t count,
                               loff_t *ppos)
```

This callback handles userspace `write()`.

The return value is a byte count on success or a negative error code on
failure.

#### Why is `buf` marked `__user`?

The pointer refers to userspace memory. Kernel code must not dereference
it directly.

The driver uses `copy_from_user()` to copy data safely into kernel
memory.

#### Step 1: Handle an empty write

``` c
if (!count)
    return 0;
```

A zero-length write has nothing to transmit.

#### Step 2: Serialize writers

``` c
ret = mutex_lock_interruptible(&uart->tx_mutex);
```

The TX mutex ensures that two concurrent writers do not interleave their
complete write operations in an uncontrolled way.

The interruptible variant allows the operation to return if the process
receives a signal while waiting for the mutex.

#### Step 3: Copy data in bounded chunks

``` c
chunk = min_t(size_t, count - written, sizeof(temp));
```

The temporary buffer is only 256 bytes, so the request is processed in
chunks.

``` c
not_copied = copy_from_user(temp, buf + written, chunk);
chunk -= not_copied;
```

`copy_from_user()` returns the number of bytes that could not be copied.
It does not return the number successfully copied.

The code subtracts the uncopied amount to obtain the valid byte count.

#### Step 4: Insert bytes into the software TX FIFO

``` c
inserted = kfifo_in(&uart->tx_fifo,
                    temp + offset,
                    chunk - offset);
```

The function inserts as many bytes as the FIFO can accept.

The spinlock protects this operation because the ISR can remove bytes
from the same FIFO.

#### Step 5: Prime the hardware FIFO immediately

``` c
primed = yssh_uart_tx_fill_locked(uart);
```

This is an important design choice.

The driver does not wait for a TX interrupt to start sending. It
immediately moves available data into the hardware FIFO.

This is called **priming** the transmitter.

Without this initial fill, a driver could depend on a TX interrupt that
may not occur until data is already present or until the hardware
reaches a particular state. Priming starts transmission directly.

#### Step 6: Enable TX interrupts only when software data remains

``` c
if (!kfifo_is_empty(&uart->tx_fifo))
    imsc |= UART_INT_TX;
else
    imsc &= ~UART_INT_TX;
```

If the software FIFO still contains bytes, the TX interrupt is enabled
so the ISR can refill the hardware FIFO as it drains.

If no software data remains, the TX interrupt is disabled.

The read-back:

``` c
readl(uart->membase + UARTIMSC);
```

acts as a register read-back after the write. Such read-backs are
sometimes used to ensure that a posted register write has reached the
device before continuing. The exact ordering requirements should be
checked against the architecture and peripheral documentation.

#### Step 7: Handle a full software FIFO

If no bytes can be inserted, the FIFO is full.

For a nonblocking file descriptor:

``` c
if (file->f_flags & O_NONBLOCK) {
    ret = -EAGAIN;
    break;
}
```

The operation returns `-EAGAIN` rather than sleeping.

For a blocking file descriptor:

``` c
ret = wait_event_interruptible(
    uart->tx_wait,
    yssh_uart_tx_space(uart) || READ_ONCE(uart->dead)
);
```

The process sleeps until there is space or the device is removed.

The TX interrupt handler removes bytes from the software FIFO and wakes
these waiting writers.

#### Step 8: Understand the return value

The function returns the number of bytes accepted into the driver's TX
pipeline.

A successful `write()` does not guarantee that the last stop bit has
already left the physical TX pin. It means the driver accepted the bytes
for transmission.

This distinction matters when designing a protocol or a test program
that expects a response immediately after a write.

### `yssh_uart_read()`

``` c
static ssize_t yssh_uart_read(struct file *file,
                              char __user *buf,
                              size_t count,
                              loff_t *ppos)
```

This callback handles userspace `read()`.

#### Step 1: Serialize readers

``` c
ret = mutex_lock_interruptible(&uart->rx_mutex);
```

Only one reader at a time consumes data from the RX software FIFO.

#### Step 2: Wait for data

``` c
while (!yssh_uart_rx_ready(uart)) {
```

If the software FIFO is empty:

-   A removed device returns `-ENODEV`.
-   A nonblocking file returns `-EAGAIN`.
-   A blocking file sleeps on `rx_wait`.

``` c
ret = wait_event_interruptible(
    uart->rx_wait,
    yssh_uart_rx_ready(uart) || READ_ONCE(uart->dead)
);
```

The ISR wakes this wait queue after placing received bytes in the
software FIFO.

#### Step 3: Peek at the FIFO

``` c
peeked = kfifo_out_peek(&uart->rx_fifo, temp, bytes);
```

This copies bytes into a temporary kernel buffer without removing them
from the FIFO.

Why peek first?

The driver must not discard received data before it knows that it can
copy that data to userspace.

#### Step 4: Copy to userspace

``` c
if (copy_to_user(buf, temp, bytes)) {
    ret = -EFAULT;
    goto out;
}
```

If the copy fails, the bytes remain in the RX FIFO. The application can
retry.

#### Step 5: Remove the copied bytes

After the copy succeeds:

``` c
removed = kfifo_out(&uart->rx_fifo, temp, bytes);
```

Now the bytes are removed from the software FIFO.

The RX mutex prevents another reader from consuming the same bytes
between the peek and removal operations.

### `yssh_uart_poll()`

``` c
static __poll_t yssh_uart_poll(struct file *file,
                               struct poll_table_struct *wait)
```

This callback supports `poll()`, `select()` and related event-driven
userspace interfaces.

First, it registers the process with both wait queues:

``` c
poll_wait(file, &uart->rx_wait, wait);
poll_wait(file, &uart->tx_wait, wait);
```

Then it checks the current state under the spinlock.

``` c
if (!kfifo_is_empty(&uart->rx_fifo))
    mask |= EPOLLIN | EPOLLRDNORM;
```

This means data is available to read.

``` c
if (!uart->dead && kfifo_avail(&uart->tx_fifo))
    mask |= EPOLLOUT | EPOLLWRNORM;
```

This means the driver can accept at least one byte for writing.

``` c
if (uart->dead)
    mask |= EPOLLHUP;
```

This reports that the device has gone away.

The function reports readiness. It does not itself read or write UART
data.

## 9.12 ioctl operations: `yssh_uart_ioctl()`

``` c
static long yssh_uart_ioctl(struct file *file,
                            unsigned int cmd,
                            unsigned long arg)
```

`ioctl()` provides device-specific operations that do not fit naturally
into ordinary byte-stream `read()` and `write()` calls.

The function uses a `switch` to select the requested command.

### `YSSH_UART_SET_BAUD`

The requested baud rate is copied from userspace:

``` c
copy_from_user(&baud, (u32 __user *)arg, sizeof(baud))
```

The driver accepts values between 1200 and 1,000,000 baud.

It acquires both TX and RX mutexes so that readers and writers are not
in the middle of an operation while the UART is reconfigured.

The order is always TX mutex first, then RX mutex. Consistent lock
ordering helps avoid deadlocks.

Under the spinlock, the driver checks:

-   The device has not been removed.
-   The software TX FIFO is empty.
-   The hardware TX FIFO is empty.
-   The UART is not still busy transmitting.

If data is still queued or being transmitted, it returns `-EBUSY`.

The divisor is calculated using the same PL011 formula as
initialisation. The driver saves `UARTCR` and `UARTLCR_H`, disables the
UART, updates the divisor registers, writes `UARTLCR_H` to latch the new
divisors, and restores the control register.

Finally, it updates the software baud-rate shadow:

``` c
WRITE_ONCE(uart->baudrate, baud);
```

`WRITE_ONCE()` ensures that this shared scalar value is accessed as one
explicit compiler-visible operation. It is not a replacement for all
synchronization.

### `YSSH_UART_GET_BAUD`

``` c
baud = READ_ONCE(uart->baudrate);
```

The driver returns its software copy of the configured baud rate using
`copy_to_user()`.

This is a software shadow, not a fresh measurement of the UART hardware.

### `YSSH_UART_GET_STATUS`

The driver takes the spinlock, checks that the device is alive, and
reads selected hardware registers:

``` c
status.fr   = readl(uart->membase + UARTFR);
status.ris  = readl(uart->membase + UARTRIS);
status.mis  = readl(uart->membase + UARTMIS);
status.imsc = readl(uart->membase + UARTIMSC);
status.cr   = readl(uart->membase + UARTCR);
```

It then copies the status structure to userspace.

The `dead` check is essential. Once the device is removed, the MMIO
resource and clock must no longer be accessed.

### `YSSH_UART_CLEAR_RX`

``` c
kfifo_reset(&uart->rx_fifo);
```

This clears the driver's **software RX FIFO**.

It does not necessarily clear every byte that may still be waiting in
the PL011 hardware FIFO.

### `YSSH_UART_CLEAR_TX`

``` c
kfifo_reset(&uart->tx_fifo);
```

This discards bytes waiting in the driver's software TX FIFO and
disables the TX interrupt.

It cannot retract bytes already written into the PL011 hardware FIFO.
Those bytes may still be transmitted.

### Unknown ioctl command

``` c
return -ENOTTY;
```

`-ENOTTY` is the conventional error for an unsupported ioctl operation.

## 9.13 File operations table

``` c
static const struct file_operations yssh_uart_fops = {
    .owner          = THIS_MODULE,
    .open            = yssh_uart_open,
    .release         = yssh_uart_release,
    .read             = yssh_uart_read,
    .write            = yssh_uart_write,
    .poll             = yssh_uart_poll,
    .llseek           = noop_llseek,
    .unlocked_ioctl   = yssh_uart_ioctl,
};
```

This table connects standard file operations to our driver callbacks.

  Userspace operation     Kernel callback
  ----------------------- -----------------------
  `open()`                `yssh_uart_open()`
  `close()`               `yssh_uart_release()`
  `read()`                `yssh_uart_read()`
  `write()`               `yssh_uart_write()`
  `poll()` / `select()`   `yssh_uart_poll()`
  `ioctl()`               `yssh_uart_ioctl()`

`.owner = THIS_MODULE` helps prevent the module from being unloaded
while file operations are in use.

`.llseek = noop_llseek` makes the character device non-seekable.

## 9.14 Character-device registration

### `yssh_uart_create_cdev()`

This function creates the userspace-facing character device.

#### Allocate a device number

``` c
alloc_chrdev_region(&uart->devt, 0, 1, DEVICE_NAME);
```

Linux character devices use major and minor numbers.

-   The major number identifies the driver.
-   The minor number identifies a device instance handled by that
    driver.

The kernel dynamically allocates the number here.

#### Initialise the cdev

``` c
cdev_init(&uart->cdev, &yssh_uart_fops);
```

This connects the character device to our file operations table.

#### Add the cdev

``` c
cdev_add(&uart->cdev, uart->devt, 1);
```

This makes the character device known to the kernel.

The final argument is the number of consecutive minor numbers being
registered. This driver registers one.

#### Create a class

``` c
uart->char_class = class_create(CLASS_NAME);
```

A device class groups devices by function and helps expose them through
sysfs.

The exact `class_create()` signature depends on the kernel version. This
source uses the one-argument form present in newer kernels.

#### Create the device

``` c
uart->char_device = device_create(
    uart->char_class,
    &adev->dev,
    uart->devt,
    uart,
    DEVICE_NAME
);
```

This creates the device object and normally results in a device node
managed by devtmpfs/udev:

``` text
/dev/yssh_uart3
```

The `uart` pointer is supplied as driver data for the device object.

The function contains error labels so that partially created resources
are released in reverse order if a later step fails.

### `yssh_uart_destroy_cdev()`

This performs the reverse operation:

``` c
device_destroy(uart->char_class, uart->devt);
class_destroy(uart->char_class);
cdev_del(&uart->cdev);
unregister_chrdev_region(uart->devt, 1);
```

The device node and class are removed, the cdev is deleted, and the
device number is released.

This is called from the AMBA remove path.

## 9.15 AMBA matching, probe and remove

### AMBA ID table

``` c
static const struct amba_id yssh_uart_ids[] = {
    {
        .id   = 0x00041011,
        .mask = 0x000FFFFF,
    },
    { 0, 0 },
};
```

This table describes which AMBA peripheral ID the driver supports.

The ID and mask are used by the AMBA matching mechanism. The mask
selects which bits are significant for the match.

The terminating `{ 0, 0 }` marks the end of the table.

``` c
MODULE_DEVICE_TABLE(amba, yssh_uart_ids);
```

This exports the device-match information in the form used by module
tooling.

### `yssh_uart_probe()`

``` c
static int yssh_uart_probe(struct amba_device *adev,
                           const struct amba_id *id)
```

`probe()` is called when the AMBA framework matches a device with this
driver.

This is where the driver sets up one hardware instance.

#### Step 1: Allocate private state

``` c
uart = kzalloc(sizeof(*uart), GFP_KERNEL);
```

`kzalloc()` allocates memory and zero-initialises it.

`GFP_KERNEL` means the allocation is allowed to sleep, so this
allocation is suitable for process context such as `probe()`.

#### Step 2: Initialise lifetime and synchronization state

``` c
kref_init(&uart->refcount);
spin_lock_init(&uart->lock);
mutex_init(&uart->tx_mutex);
mutex_init(&uart->rx_mutex);
init_waitqueue_head(&uart->tx_wait);
init_waitqueue_head(&uart->rx_wait);
```

Every synchronization primitive must be initialised before it is used.

The initial kref belongs to the device's probe lifetime.

#### Step 3: Allocate software FIFOs

``` c
kfifo_alloc(&uart->tx_fifo, UART_FIFO_SIZE, GFP_KERNEL);
kfifo_alloc(&uart->rx_fifo, UART_FIFO_SIZE, GFP_KERNEL);
```

These allocate the TX and RX software buffers.

If either allocation fails, the error path releases resources already
acquired.

#### Step 4: Obtain the IRQ

``` c
uart->irq = adev->irq[0];
```

The AMBA device structure contains the interrupt resource information
supplied by the platform.

The driver uses the first IRQ entry.

#### Step 5: Map the register resource

``` c
base = devm_ioremap_resource(&adev->dev, &adev->res);
```

This is a very important operation.

The AMBA device has a memory resource describing the UART register
range. `devm_ioremap_resource()`:

1.  Requests/claims the memory resource.
2.  Maps it into kernel virtual address space.
3.  Returns an `__iomem` pointer for register access.

The driver stores the result:

``` c
uart->membase = base;
```

It then stores the private state against the AMBA device:

``` c
dev_set_drvdata(&adev->dev, uart);
```

Later, `remove()` retrieves it using `dev_get_drvdata()`.

#### Step 6: Initialise the UART hardware

``` c
ret = yssh_uart_hw_init(adev, uart);
```

This obtains/enables the clock and configures baud rate, line format,
FIFOs and control registers.

#### Step 7: Request the interrupt

``` c
ret = request_irq(
    uart->irq,
    yssh_uart_isr,
    IRQF_SHARED,
    DRIVER_NAME,
    uart
);
```

Arguments:

-   `uart->irq`: Linux IRQ number.
-   `yssh_uart_isr`: interrupt handler.
-   `IRQF_SHARED`: this IRQ line may be shared.
-   `DRIVER_NAME`: name shown in interrupt-related diagnostics.
-   `uart`: private pointer passed back to the handler as `dev_id`.

Because this is a shared IRQ, the handler must identify whether this
UART generated the interrupt and return `IRQ_NONE` when it did not.

#### Step 8: Create the character device

``` c
ret = yssh_uart_create_cdev(adev, uart);
```

Only after this succeeds can userspace access the device through
`/dev/yssh_uart3`.

#### Step 9: Enable receive-related interrupts

``` c
writel(
    UART_INT_RX |
    UART_INT_RT |
    UART_INT_ERR_MASK,
    uart->membase + UARTIMSC
);
```

The driver enables RX, receive-timeout and error interrupts.

The TX interrupt is not enabled permanently. The `write()` path enables
it when software TX data remains.

#### Step 10: Return success

``` c
return 0;
```

Returning zero tells the AMBA core that the driver successfully bound to
the device.

### Probe error paths

The `goto` labels unwind resources in reverse order.

For example:

-   If cdev creation fails, the IRQ is released.
-   If IRQ registration fails, the UART interrupts and UART itself are
    disabled.
-   If hardware initialisation fails, the clock is disabled by the
    hardware-init error path.
-   The reference-release callback frees allocated FIFOs and private
    memory.

This is a common kernel pattern. It avoids duplicating cleanup code at
every failure point.

### `yssh_uart_remove()`

``` c
static void yssh_uart_remove(struct amba_device *adev)
```

`remove()` is called when the device is detached from this driver, for
example when it is unbound.

It must stop new operations and release resources safely.

#### Step 1: Retrieve private state

``` c
uart = dev_get_drvdata(&adev->dev);
```

This retrieves the pointer stored during `probe()`.

#### Step 2: Mark the device dead and mask interrupts

``` c
spin_lock_irqsave(&uart->lock, flags);
uart->dead = true;
writel(0, uart->membase + UARTIMSC);
spin_unlock_irqrestore(&uart->lock, flags);
```

The `dead` flag prevents later operations from treating the hardware as
available.

Masking interrupts prevents the UART from continuing to request
interrupts through its enabled interrupt sources.

#### Step 3: Wake blocked readers and writers

``` c
wake_up_interruptible_all(&uart->rx_wait);
wake_up_interruptible_all(&uart->tx_wait);
```

A process may be sleeping because the RX FIFO is empty or the TX FIFO is
full.

The device is now dead, so those processes must wake and return an error
rather than sleeping forever.

#### Step 4: Drain active read/write operations

The function acquires and releases the TX and RX mutexes.

This waits for operations already using those paths to finish before
destroying the character-device registration and disabling hardware.

The lock order is chosen to be consistent with the `SET_BAUD` ioctl,
which takes TX first and RX second.

#### Step 5: Remove the character device

``` c
yssh_uart_destroy_cdev(uart);
```

This prevents new processes from opening the device node.

Already-open file descriptors may still exist. Their references keep the
private structure alive.

#### Step 6: Free the IRQ

``` c
free_irq(uart->irq, uart);
```

The matching `dev_id` is supplied. Releasing the IRQ also ensures the
handler is no longer running for this registration before the remaining
hardware resources are shut down.

#### Step 7: Disable hardware and clock

``` c
writel(0, uart->membase + UARTCR);
clk_disable_unprepare(uart->clk);
```

The UART is disabled and its peripheral clock is turned off.

#### Step 8: Drop the probe reference

``` c
kref_put(&uart->refcount, yssh_uart_release_ref);
```

If no file descriptors remain open, the private structure is freed
immediately.

If file descriptors remain open, the structure stays allocated until
their release callbacks drop the remaining references.

This is why the driver has both a `dead` flag and a `kref`.

### AMBA driver structure

``` c
static struct amba_driver yssh_uart_driver = {
    .drv = {
        .name = DRIVER_NAME,
    },
    .id_table = yssh_uart_ids,
    .probe = yssh_uart_probe,
    .remove = yssh_uart_remove,
};
```

This connects the driver name, match table and lifecycle callbacks.

## 9.16 Module registration

``` c
module_amba_driver(yssh_uart_driver);
```

This macro generates the module init and exit registration code for an
AMBA driver.

When the module is loaded, the AMBA driver is registered. The AMBA core
can then match it against available AMBA devices and call `probe()`.

When the module is unloaded, the driver is unregistered and the relevant
remove callbacks are invoked.

The module metadata at the end:

``` c
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Yash");
MODULE_DESCRIPTION("Interrupt-driven AMBA PL011 UART3 driver with TX FIFO priming");
MODULE_VERSION("2.1");
```

provides information visible through tools such as `modinfo`.

------------------------------------------------------------------------

# 10. How transmission works

The TX path is worth understanding as a sequence rather than as isolated
functions.

``` text
Application
    |
    | write(fd, data, length)
    v
yssh_uart_write()
    |
    | copy_from_user()
    v
Temporary kernel buffer
    |
    | kfifo_in()
    v
Software TX FIFO
    |
    | yssh_uart_tx_fill_locked()
    v
PL011 hardware TX FIFO
    |
    | UART serialises bits
    v
GPIO4 / UART3 TXD
    |
    v
External device RX
```

## 10.1 Why use a software TX FIFO?

The application may submit a large buffer. The hardware FIFO is small.

The software FIFO lets the driver accept more data and transmit it
gradually.

## 10.2 Why prime the hardware FIFO?

The write callback immediately fills the hardware FIFO after inserting
data into the software FIFO.

This starts transmission without waiting for a TX interrupt to initiate
the first transfer.

## 10.3 Why enable TX interrupts?

Once the hardware FIFO has data, the UART starts transmitting.

As the hardware FIFO drains, it reaches its configured threshold and
generates a TX interrupt.

The ISR moves more bytes from the software FIFO into the hardware FIFO.

This continues until the software FIFO becomes empty. At that point, the
ISR disables the TX interrupt.

## 10.4 What does `write()` actually guarantee?

A successful `write()` means that the driver accepted the returned
number of bytes into its transmit pipeline.

It does not guarantee that all bits have physically left the TX pin.

If an application needs to know when transmission has fully completed,
the driver needs a separate, carefully designed completion or drain
interface. This implementation does not provide a dedicated `tcdrain()`
equivalent.

------------------------------------------------------------------------

# 11. How reception works

The RX path runs in the opposite direction.

``` text
External device TX
    |
    v
GPIO5 / UART3 RXD
    |
    v
PL011 hardware RX FIFO
    |
    | RX / receive-timeout / error interrupt
    v
yssh_uart_isr()
    |
    | read UARTDR
    v
Local ISR buffer
    |
    | kfifo_in()
    v
Software RX FIFO
    |
    | wake_up_interruptible()
    v
Blocked application read()
    |
    | kfifo_out_peek()
    | copy_to_user()
    | kfifo_out()
    v
Application receives bytes
```

## 11.1 Why does the ISR drain the hardware FIFO?

The hardware FIFO can hold only a limited amount of data.

If the CPU does not read received bytes quickly enough, the FIFO can
overflow and data may be lost.

The ISR drains the available hardware data into a software buffer.

## 11.2 Why use a receive-timeout interrupt?

A receive-timeout interrupt helps when a message contains fewer bytes
than the configured RX FIFO threshold.

Without a timeout mechanism, a small packet could remain in the hardware
FIFO without reaching the threshold needed to trigger an RX interrupt.

The receive-timeout interrupt gives the driver an opportunity to collect
such data.

## 11.3 Why wake a reader?

A blocking `read()` may be sleeping because the software RX FIFO is
empty.

After the ISR inserts bytes, it wakes the RX wait queue. The waiting
process can then continue and copy the data to userspace.

------------------------------------------------------------------------

# 12. Concurrency and lifetime management

A UART driver is accessed from different execution contexts:

-   Userspace processes calling `read()` and `write()`.
-   The interrupt handler.
-   Device lifecycle callbacks such as `probe()` and `remove()`.

These contexts can overlap. The driver must protect shared state.

## 12.1 Spinlock

`uart->lock` protects short operations involving:

-   TX FIFO state.
-   RX FIFO state.
-   The `dead` flag.
-   Register/FIFO operations shared with the ISR.

The ISR cannot sleep, so it uses a spinlock rather than a mutex.

Do not perform operations that may sleep while holding this spinlock.

## 12.2 TX and RX mutexes

The TX mutex serializes writers.

The RX mutex serializes readers.

These mutexes protect longer process-context operations that may sleep,
including userspace copies and waiting for data or space.

## 12.3 Wait queues

The RX wait queue allows a reader to sleep until data arrives.

The TX wait queue allows a writer to sleep until software FIFO space
becomes available.

The interrupt handler wakes the appropriate wait queue after changing
FIFO state.

## 12.4 Reference counting

The probe path owns the initial reference.

Each successful open obtains another reference.

When the AMBA device is removed, the probe reference is dropped. If file
descriptors remain open, their references keep the private structure
alive.

When the last file descriptor closes, the final reference is dropped and
the structure is freed.

## 12.5 The `dead` flag

The `dead` flag separates two concepts:

-   The software object may still exist.
-   The physical hardware is no longer available.

An open file descriptor can keep the software object alive after unbind,
but it must not continue accessing the removed hardware.

That is why operations check the `dead` state before accessing
registers.

------------------------------------------------------------------------

# 13. Build the module

First, confirm the kernel build directory:

``` bash
realpath ../../build
```

Confirm that it contains a configured kernel build tree:

``` bash
ls ../../build
```

Build the module from this directory:

``` bash
make
```

If the build succeeds, inspect the generated module:

``` bash
ls -l *.ko
```

The expected module is:

``` text
yssh_my_PL011.ko
```

Inspect its metadata:

``` bash
modinfo yssh_my_PL011.ko
```

If the build fails, do not immediately change the driver code. First
check:

1.  Does `KDIR` point to the correct kernel build directory?
2.  Was that kernel configured for ARM64?
3.  Is the build tree compatible with the kernel that will load the
    module?
4.  Is the cross-compiler installed and available in `PATH`?
5.  Does the source filename match the object listed in `obj-m`?
6.  Are there kernel API differences between the source and target
    kernel?

Clean generated files:

``` bash
make clean
```

------------------------------------------------------------------------

# 14. Release the in-tree driver and load our driver

**Warning:** Perform this only after confirming that UART3 is not the
active Linux console or an interface needed for your current login
session. Keep another way to access the Pi, such as SSH over
Ethernet/Wi-Fi or a keyboard and monitor.

## 14.1 Inspect the current binding

``` bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

Expected in-tree driver path:

``` text
/sys/bus/amba/drivers/uart-pl011
```

The device name may differ on another kernel or board. Use the name
actually present under `/sys/bus/amba/devices/`.

## 14.2 Unbind UART3 from the in-tree driver

``` bash
echo fe201600.serial | sudo tee \
    /sys/bus/amba/drivers/uart-pl011/unbind
```

This tells the AMBA bus to detach the device from the existing PL011
driver.

Unbinding does not delete the hardware. It removes the existing driver's
ownership of that device.

Confirm:

``` bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

There should no longer be a driver symlink for this device.

## 14.3 Load our module

``` bash
sudo insmod yssh_my_PL011.ko
```

Because our module registers an AMBA driver with a matching ID table,
the AMBA framework can bind it to the available PL011 device.

Check the kernel log:

``` bash
dmesg | tail -n 80
```

Look for messages indicating:

-   Probe started.
-   AMBA peripheral ID.
-   Linux IRQ.
-   UART clock frequency.
-   UART initialised at 9600 baud, 8N1.
-   Character device created.
-   Probe completed successfully.

## 14.4 Confirm the new binding

``` bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

The driver should now be associated with our custom AMBA driver.

Check the device node:

``` bash
ls -l /dev/yssh_uart3
```

Inspect the device class:

``` bash
ls -l /sys/class/yssh_uart/
```

------------------------------------------------------------------------

# 15. Test from userspace

The driver exposes a byte-stream character device. It does not implement
a message protocol by itself.

If an application sends:

``` text
HELLO
```

the driver transmits those bytes. It does not automatically add a
newline, packet length, checksum or command framing.

Those are responsibilities of the userspace protocol or the external
device.

## 15.1 Check device permissions

``` bash
ls -l /dev/yssh_uart3
```

For an initial test, use `sudo` if permissions do not allow your user to
open the node. For regular use, configure an appropriate udev rule or
device-group permission rather than running every application as root.

## 15.2 Basic write test

If the external device is connected and configured for 9600 8N1:

``` bash
printf 'HELLO' | sudo tee /dev/yssh_uart3
```

This tests the TX path.

A logic analyser or oscilloscope can help verify the waveform on GPIO4,
physical pin 7.

## 15.3 Basic read test

In one terminal:

``` bash
sudo cat /dev/yssh_uart3
```

Send data from the external UART device.

This tests the RX path.

Because this is a blocking character device, `cat` can wait indefinitely
when no data arrives. Use Ctrl+C to stop it.

## 15.4 Use a small userspace test program

A dedicated test application is preferable for testing:

-   Blocking and nonblocking reads.
-   Partial writes.
-   `poll()` readiness.
-   Baud-rate changes.
-   Status ioctl.
-   Clearing software FIFOs.
-   Error handling.

The userspace application must use the same ioctl definitions as the
driver. A shared header is recommended.

For a nonblocking open:

``` c
int fd = open("/dev/yssh_uart3", O_RDWR | O_NONBLOCK);
```

If no RX bytes are available, `read()` can return `-1` with
`errno == EAGAIN`.

If the TX software FIFO is full, `write()` can similarly return
`EAGAIN`.

## 15.5 Test with a USB-to-TTL adapter

A common test arrangement is:

``` text
Raspberry Pi UART3 TX  ---> USB-UART adapter RX
Raspberry Pi UART3 RX  <--- USB-UART adapter TX
Raspberry Pi GND       ---- USB-UART adapter GND
```

The adapter must use compatible 3.3 V logic. Confirm its voltage
selection before wiring.

On the computer connected to the USB adapter, identify the port:

``` bash
ls -l /dev/serial/by-id/
```

A terminal program can then be configured for:

``` text
Baud rate: 9600
Data bits: 8
Parity:    None
Stop bits: 1
```

Do not connect the adapter's 5 V power output to the Pi's UART signal
pins.

## 15.6 Loopback test

A basic electrical loopback test connects the UART TX signal to its RX
signal:

``` text
Pi GPIO4 / UART3 TXD ----+
                        |
                        +---- Pi GPIO5 / UART3 RXD
```

Use a short jumper wire and ensure the correct pins are used.

When the application writes bytes, the same bytes should return through
the receive path.

A loopback test is useful for separating problems:

-   If loopback works, the controller, driver and local TX/RX paths are
    at least partly functioning.
-   If loopback fails, investigate the pin mux, device binding,
    interrupt configuration, driver logic and wiring before blaming the
    external device.

Only perform loopback when the pin assignment is confirmed and no
external device is driving the RX line.

------------------------------------------------------------------------

# 16. Debugging and useful observations

## 16.1 Kernel messages

``` bash
dmesg | grep -i -E 'yssh|uart|amba'
```

Follow messages live:

``` bash
sudo dmesg -w
```

## 16.2 Module status

``` bash
lsmod | grep yssh
modinfo yssh_my_PL011.ko
```

## 16.3 AMBA device and driver

``` bash
ls /sys/bus/amba/devices/
ls /sys/bus/amba/drivers/
```

Check the binding:

``` bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

## 16.4 Character device

``` bash
ls -l /dev/yssh_uart3
ls -l /sys/class/yssh_uart/
```

## 16.5 Interrupt activity

``` bash
cat /proc/interrupts
```

Find the IRQ associated with the UART and observe whether its count
changes while receiving or transmitting.

Because the IRQ may be shared, other devices can also contribute to the
same interrupt line's activity.

## 16.6 Dynamic debug

The driver uses `pr_debug()` for detailed ISR diagnostics.

If dynamic debug is enabled in the kernel, inspect available control
entries:

``` bash
mount -t debugfs none /sys/kernel/debug 2>/dev/null
```

Then inspect:

``` bash
grep -i yssh /sys/kernel/debug/dynamic_debug/control
```

Enable the driver's debug messages if matching entries are available:

``` bash
echo 'module yssh_my_PL011 +p' | \
    sudo tee /sys/kernel/debug/dynamic_debug/control
```

Disable them:

``` bash
echo 'module yssh_my_PL011 -p' | \
    sudo tee /sys/kernel/debug/dynamic_debug/control
```

Dynamic debug availability depends on kernel configuration.

## 16.7 Common problems

  -----------------------------------------------------------------------
  Symptom                             What to investigate
  ----------------------------------- -----------------------------------
  `insmod` reports                    Kernel version, module build tree,
  `Invalid module format`             architecture and vermagic

  `Unknown symbol` during load        Kernel configuration, exported
                                      symbols and build compatibility

  Probe never runs                    AMBA ID matching, existing driver
                                      binding, module registration

  `devm_clk_get()` fails              Device Tree clock description and
                                      clock provider

  Clock rate is zero                  Clock configuration and platform
                                      clock framework

  `request_irq()` fails               IRQ resource, IRQ ownership and
                                      sharing configuration

  `/dev/yssh_uart3` does not appear   Probe logs, cdev registration and
                                      devtmpfs/udev

  TX pin does not toggle              Pin mux, UART enable, TX FIFO
                                      state, baud clock and driver
                                      binding

  TX works but RX does not            Crossed wires, common ground, pin
                                      mux, RX interrupt and voltage
                                      levels

  Garbled characters                  Baud mismatch, clock/divisor error,
                                      framing mismatch or electrical
                                      noise

  RX loses bytes                      FIFO overrun, interrupt latency,
                                      software FIFO capacity or
                                      application read rate

  `read()` blocks forever             No incoming bytes, wrong RX pin,
                                      missing interrupt or wiring issue

  `write()` returns `EAGAIN`          Nonblocking mode and full software
                                      TX FIFO

  Device disappears after unbind      Expected lifecycle behaviour; check
                                      `remove()` and rebind procedure
  -----------------------------------------------------------------------

------------------------------------------------------------------------

# 17. Remove the custom driver and restore the original driver

First, stop userspace applications using `/dev/yssh_uart3`.

Then unbind the custom driver:

``` bash
echo fe201600.serial | sudo tee \
    /sys/bus/amba/drivers/yssh_uart/unbind
```

The exact directory name should be confirmed:

``` bash
ls /sys/bus/amba/drivers/
```

Remove the module:

``` bash
sudo rmmod yssh_my_PL011
```

Restore the in-tree driver:

``` bash
echo fe201600.serial | sudo tee \
    /sys/bus/amba/drivers/uart-pl011/bind
```

Confirm:

``` bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

The device should again be bound to `uart-pl011`.

If the custom module is removed while still bound, the AMBA core
normally invokes the driver's remove callback as part of unregistering
it. The explicit unbind sequence makes the ownership transition easier
to observe and debug.

------------------------------------------------------------------------

# 18. Important limitations and learning opportunities

This driver is deliberately useful as a learning project, but it should
not be mistaken for a complete production serial driver.

## 18.1 It bypasses the Linux serial core

Linux already provides the serial core and a mature PL011 driver.

The production driver integrates with the TTY layer, serial port
abstractions, termios configuration, console support and other
serial-specific mechanisms.

Our driver creates a private character device and a private ioctl
interface instead. That makes the data path easier to study, but
applications cannot treat it as a normal `/dev/ttyAMA*` device.

## 18.2 Pin control and Device Tree assumptions

The driver maps the UART registers and configures the controller. It
does not explicitly request or configure a pinctrl state in this source.

The `uart3` Device Tree overlay is expected to configure the appropriate
GPIO alternate functions.

A different board or Device Tree may require different pinctrl
configuration.

## 18.3 Clock assumptions

The driver obtains the clock through the common clock framework and
reads its rate.

That is better than hardcoding a guessed clock frequency, but the
platform must still describe the correct clock connection.

## 18.4 Interrupt sharing

The driver requests a shared IRQ and checks `UARTMIS` before claiming
the interrupt.

This behaviour depends on the platform's interrupt wiring and Device
Tree description. Do not assume that every PL011 instance or every board
shares its interrupt in the same way.

## 18.5 No hardware flow control in the userspace interface

The source configures TX and RX but does not implement a complete
RTS/CTS flow-control interface.

For high-throughput or loss-sensitive links, flow control may be
important.

## 18.6 No packet protocol

The driver transports bytes. It does not know where a message starts or
ends.

A userspace protocol should define framing, message length, delimiters,
checksums, timeouts and error handling as required by the connected
device.

## 18.7 No dedicated transmit-drain operation

The `write()` return value indicates that data was accepted by the
driver. It does not mean the final stop bit has left the pin.

A future improvement would be a completion mechanism that lets userspace
wait for complete transmission.

## 18.8 Further code-review topics

As the project develops, review these areas against the exact kernel
version and PL011 documentation:

-   Whether the chosen interrupt FIFO thresholds are appropriate for the
    intended traffic.
-   How receive error information should be exposed to userspace instead
    of only clearing it.
-   How software RX FIFO overflow should be reported and counted.
-   Whether a TX completion or drain operation is needed.
-   Whether `poll()` readiness semantics should be refined for device
    removal.
-   Whether the device node should use a dedicated group and udev rule.
-   Whether the ioctl ABI should use a shared header and fixed-width
    types consistently.
-   Whether a `compat_ioctl` implementation is required for 32-bit
    userspace on a 64-bit kernel.
-   Whether pinctrl, clock and power-management handling are
    sufficiently described for the target platform.
-   Whether the driver's locking and removal paths remain correct under
    stress tests.

These are not merely code-cleanup questions. They are the kinds of
concerns that separate a working hardware experiment from a robust Linux
driver.

------------------------------------------------------------------------

# 19. Suggested photographs and diagrams

The following visuals would make this README much easier to learn from.

## Image 1: Raspberry Pi 4 GPIO pinout

Show the physical 40-pin header and clearly highlight:

-   Physical pin 7: GPIO4 / UART3 TXD.
-   Physical pin 29: GPIO5 / UART3 RXD.
-   A nearby GND pin, such as physical pin 6.

Suggested filename:

``` text
images/rpi4-uart3-pinout.png
```

## Image 2: Actual wiring photograph

Take a photograph of the real Raspberry Pi and connected UART adapter.

Label:

-   Pi TX.
-   Pi RX.
-   Adapter TX.
-   Adapter RX.
-   GND.
-   Any level shifter or MAX3232 board being used.

Suggested filename:

``` text
images/rpi4-uart3-wiring.jpg
```

## Image 3: Voltage-level comparison

A small diagram comparing:

-   3.3 V TTL UART.
-   5 V TTL UART with level conversion.
-   RS-232 through MAX3232.

Suggested filename:

``` text
images/uart-voltage-levels.png
```

## Image 4: Driver architecture

Show the application, character device, software FIFOs, ISR and PL011
hardware FIFOs.

Suggested filename:

``` text
images/pl011-driver-architecture.png
```

## Image 5: TX and RX sequence diagrams

Separate diagrams for:

-   Userspace `write()` to the physical TX pin.
-   Physical RX pin to userspace `read()`.

Suggested filenames:

``` text
images/pl011-tx-flow.png
images/pl011-rx-flow.png
```

Use original diagrams or images that you have permission to
redistribute. When adding an image, use a relative Markdown path, for
example:

``` markdown
![Raspberry Pi 4 UART3 pinout](images/rpi4-uart3-pinout.png)
```

------------------------------------------------------------------------

# 20. What to learn next

After understanding this implementation, a useful next exercise is to
trace one byte through the driver with a debugger or carefully placed
logs:

1.  Application calls `write()`.
2.  Kernel enters `yssh_uart_write()`.
3.  Data is copied with `copy_from_user()`.
4.  Data enters `tx_fifo`.
5.  `yssh_uart_tx_fill_locked()` writes to `UARTDR`.
6.  PL011 transmits the serial frame.
7.  TX interrupt fires when the FIFO reaches its threshold.
8.  `yssh_uart_isr()` refills the hardware FIFO.
9.  The software FIFO eventually becomes empty and TX interrupts are
    disabled.

Then trace one received byte in the opposite direction.

A good learning exercise is to draw the state of both FIFOs after each
step. This makes the interaction between software buffering and hardware
buffering much easier to understand.

The next major comparison is the Dell implementation. It uses a
16550A-compatible UART and the PnP framework, with port-I/O access
rather than this PL011 AMBA/MMIO path. Comparing the two implementations
will show which parts of a UART driver are hardware-specific and which
parts are common Linux driver concepts.

------------------------------------------------------------------------

# 21. References

## Raspberry Pi documentation

-   [Raspberry Pi computer hardware and GPIO
    documentation](https://www.raspberrypi.com/documentation/computers/raspberry-pi.html)
-   [Raspberry Pi configuration and UART
    overlays](https://www.raspberrypi.com/documentation/computers/configuration.html)
-   [Raspberry Pi Device Tree
    overlays](https://github.com/raspberrypi/firmware/blob/master/boot/overlays/README)

## Linux kernel documentation

-   [Linux device I/O and MMIO
    access](https://docs.kernel.org/driver-api/device-io.html)
-   [Linux driver
    infrastructure](https://docs.kernel.org/driver-api/infrastructure.html)
-   [Linux kernel clock
    framework](https://docs.kernel.org/driver-api/clk.html)
-   [Linux kernel character
    devices](https://docs.kernel.org/core-api/kernel-api.html)
-   [Linux kernel FIFO
    API](https://docs.kernel.org/core-api/kernel-api.html)
-   [Linux dynamic
    debug](https://docs.kernel.org/admin-guide/dynamic-debug-howto.html)
-   [Building external kernel
    modules](https://docs.kernel.org/kbuild/modules.html)

## Hardware documentation

-   [Arm PrimeCell UART (PL011) Technical Reference
    Manual](https://developer.arm.com/documentation/ddi0183/latest/)

------------------------------------------------------------------------

## Final note

The central lesson of this project is that a UART driver is not just a
collection of register reads and writes.

It is a meeting point between hardware registers, firmware descriptions,
Linux bus infrastructure, interrupt handling, concurrency, memory
management and the userspace file interface.

Understanding how these pieces fit together is the real objective of
this repository.
