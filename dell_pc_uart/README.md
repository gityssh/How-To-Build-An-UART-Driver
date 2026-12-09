# Dell PC UART: Linux 16550A Interrupt-Driven Character Driver

This directory contains the Dell PC implementation of our UART
driver-learning project. The target system is a **Dell OptiPlex 7060
running Ubuntu Linux** with an onboard DB9 RS-232 serial port. We
identify the UART controller exposed by the PC firmware, inspect the
resources assigned by Linux, temporarily take ownership of the UART from
the in-tree serial driver, and bind our own PnP driver to it.

The driver exposes the hardware through a character device:

``` text
/dev/yssh_uart
```

The project is intended to teach the complete path from an electrical
UART connection, through the 16550A registers and Linux interrupt
handling, to a userspace application.

> **Important scope note:** This README documents the source version 1.2
> that was reviewed for this guide: `yssh_uart16550(5).c`. If the GitHub
> branch has changed since that version, compare the README with the
> committed source before treating every implementation detail as
> current.

------------------------------------------------------------------------

## Contents

1.  [Project overview](#1-project-overview)
2.  [Hardware used and physical
    connection](#2-hardware-used-and-physical-connection)
3.  [DB9 RS-232 pinout](#3-db9-rs-232-pinout)
4.  [Why a MAX3232 level shifter is
    required](#4-why-a-max3232-level-shifter-is-required)
5.  [UART communication settings and watch
    protocol](#5-uart-communication-settings-and-watch-protocol)
6.  [How Linux discovers the Dell
    UART](#6-how-linux-discovers-the-dell-uart)
7.  [Understanding the 16550A UART](#7-understanding-the-16550a-uart)
8.  [Driver architecture and data
    flow](#8-driver-architecture-and-data-flow)
9.  [Source-code walkthrough](#9-source-code-walkthrough)
10. [Building the kernel module](#10-building-the-kernel-module)
11. [Binding our driver to the UART](#11-binding-our-driver-to-the-uart)
12. [Testing from userspace](#12-testing-from-userspace)
13. [Using poll, select and epoll](#13-using-poll-select-and-epoll)
14. [ioctl interface](#14-ioctl-interface)
15. [Debugging and troubleshooting](#15-debugging-and-troubleshooting)
16. [Restoring the original Linux serial
    driver](#16-restoring-the-original-linux-serial-driver)
17. [Important limitations and future
    improvements](#17-important-limitations-and-future-improvements)
18. [Useful commands reference](#18-useful-commands-reference)
19. [Concepts learned](#19-concepts-learned)
20. [References](#20-references)

------------------------------------------------------------------------

# 1. Project overview

The goal is to understand how a Linux device driver communicates with a
real UART controller on a desktop PC.

Our two hardware examples in the wider project are:

  -------------------------------------------------------------------------
  Platform          UART controller     Hardware access   Linux device
                                                          discovery
  ----------------- ------------------- ----------------- -----------------
  Raspberry Pi 4B   ARM PL011           Memory-mapped I/O Device Tree and
                                        (MMIO)            AMBA

  Dell OptiPlex     16550A-compatible   x86 Port I/O      Firmware
  7060              UART                                  information,
                                                          ACPI/PnP
  -------------------------------------------------------------------------

The Raspberry Pi PL011 and the PC 16550A perform the same broad job,
serial communication, but they are different UART implementations. Their
register layouts, access mechanisms, and Linux device frameworks differ.

This Dell implementation is an educational interrupt-driven character
driver. It does not implement the full Linux TTY/serial-core interface.
Instead, it exposes a simpler byte-stream interface through `read()`,
`write()`, `poll()` and `ioctl()`.

### Hardware-to-application path

``` text
Userspace application
        |
        | open(), write(), read(), poll(), ioctl()
        v
/dev/yssh_uart
        |
        v
Linux character driver: yssh_uart16550
        |
        | software TX/RX ring buffers
        | wait queues, mutexes and spinlock
        v
16550A UART registers
        |
        | PC Port I/O instructions
        v
Dell DB9 RS-232 connector
        |
        | RS-232 electrical signalling
        v
MAX3232 level shifter
        |
        | 3.3 V / 5 V logic-level UART
        v
Digital watch UART
```

The UART hardware performs the actual serial bit transmission and
reception. The driver configures the UART, feeds it bytes, collects
received bytes, and provides a safe interface for userspace.

------------------------------------------------------------------------

# 2. Hardware used and physical connection

## 2.1 Hardware in this setup

-   Dell OptiPlex 7060 desktop PC with onboard DB9 RS-232 serial port.
-   Ubuntu Linux.
-   DB9 serial cable or breakout connection.
-   MAX3232 RS-232-to-TTL level-converter module.
-   Digital watch with a TTL UART interface.
-   Common signal ground between the PC-side converter and the watch.
-   Oscilloscope or logic analyser (optional, useful for debugging).

The Dell serial port is an **RS-232 interface**, not a bare 3.3 V or 5 V
UART header.

The watch exposes a logic-level UART. These interfaces use the same
serial data format conceptually, but their electrical signalling is
different. The MAX3232 bridges that electrical difference.

## 2.2 Signal direction

UART is full duplex. It uses separate transmit and receive signals:

-   TXD: data transmitted by one endpoint.
-   RXD: data received by one endpoint.
-   GND: common signal reference.

The transmit pin of one endpoint must reach the receive pin of the other
endpoint.

For our setup:

``` text
Dell PC TXD  ---> MAX3232 RS-232 receiver ---> TTL output ---> Watch RXD
Dell PC RXD  <--- MAX3232 RS-232 transmitter <--- TTL input <--- Watch TXD

Dell signal GND ------------------------------- Watch GND
```

The MAX3232 module's labels can vary between manufacturers. Do not
assume that a pin marked `TX` always means the same direction from the
PC's perspective. Follow the module schematic or identify the
transceiver pins (`R1IN`, `R1OUT`, `T1IN`, `T1OUT`) and verify with a
meter or oscilloscope.

## 2.3 Connection checklist

1.  Identify the PC DB9 connector and confirm that it is the serial
    port, not a VGA connector.
2.  Identify the DB9 pin numbering using the connector's moulded numbers
    or a verified breakout.
3.  Connect PC TXD to the MAX3232 RS-232 receive input.
4.  Connect the MAX3232 RS-232 transmit output to PC RXD.
5.  Connect the MAX3232 TTL-side output to the watch RXD.
6.  Connect watch TXD to the MAX3232 TTL-side input.
7.  Connect signal grounds.
8.  Power the MAX3232 module at a voltage supported by that exact
    module.
9.  Confirm the converter's TTL output voltage is safe for the watch
    before connecting it.

**Do not connect the PC's DB9 RS-232 pins directly to the watch's TTL
UART pins.** The voltage levels and polarity are different. Direct
connection can damage the watch or its microcontroller.

------------------------------------------------------------------------

# 3. DB9 RS-232 pinout

The common PC serial connector is a 9-pin D-sub connector, usually
called DB9 (more precisely DE-9).

For a conventional PC configured as DTE (Data Terminal Equipment), the
commonly used signals are:

    Pin Signal   DTE direction   Use in this project
  ----- -------- --------------- ---------------------------
      1 DCD      Input           Not used
      2 RXD      Input           Data entering the PC
      3 TXD      Output          Data leaving the PC
      4 DTR      Output          Not used by our data path
      5 GND      Reference       Signal ground
      6 DSR      Input           Not used
      7 RTS      Output          Not used by our data path
      8 CTS      Input           Not used
      9 RI       Input           Not used

**Pin-numbering warning:** The view from the mating face and the
solder/wiring side are mirrored. Always use the pin numbers moulded into
the connector or a verified pinout diagram. Do not determine pin numbers
by visual guesswork.

### The three important pins

-   **Pin 3, TXD:** The PC sends serial data out through this pin.
-   **Pin 2, RXD:** The PC receives serial data through this pin.
-   **Pin 5, GND:** Signal reference for the RS-232 connection.

For a standard PC DTE port connected to a DCE-style modem interface, a
straight-through cable is common. If using a second DTE device or a
custom breakout, the cable may need to cross TXD and RXD. Verify the
actual cable wiring rather than relying on its appearance.

### RS-232 is not TTL UART

A DB9 connector describes the connector and pin assignment. It does not
mean the signals are logic-level UART.

RS-232 uses bipolar signalling and inverted logic relative to the usual
microcontroller UART pins. A PC serial port may produce positive and
negative voltages. A 3.3 V microcontroller UART expects logic-level
signals around its ground reference.

That is why the MAX3232 is in the middle.

------------------------------------------------------------------------

# 4. Why a MAX3232 level shifter is required

## 4.1 Two different electrical interfaces

Both sides transmit asynchronous serial data, but their electrical
layers are different.

  -----------------------------------------------------------------------
  Property                PC RS-232               Watch TTL UART
  ----------------------- ----------------------- -----------------------
  Connector               Usually DB9             Header/wires

  Voltage                 Bipolar RS-232 levels   Logic-level voltage

  Logic polarity          Inverted relative to    Normal UART logic
                          TTL UART                

  Signal reference        RS-232 signal ground    Logic ground

  Direct connection       Not safe for MCU UART   Not designed for RS-232
                          pins                    voltage
  -----------------------------------------------------------------------

The PC's RS-232 transmitter and receiver are designed to meet RS-232
electrical requirements. A microcontroller UART pin is not.

## 4.2 What the MAX3232 does

The MAX3232 is a transceiver that performs two conversions:

-   RS-232 voltage and polarity to logic-level UART.
-   Logic-level UART to RS-232 voltage and polarity.

It uses an internal charge pump, usually with external capacitors, to
generate the positive and negative voltages required for RS-232
signalling from a low-voltage supply.

The MAX3232 family is designed to operate from a low-voltage supply such
as 3.3 V. However, the exact module may contain additional circuitry or
be powered differently. Check the module's documentation.

## 4.3 Direction through the transceiver

The two directions use different internal paths:

``` text
PC DB9 TXD
    |
    v
MAX3232 receiver input (R1IN)
    |
    v
MAX3232 receiver output (R1OUT)
    |
    v
Watch RXD


Watch TXD
    |
    v
MAX3232 driver input (T1IN)
    |
    v
MAX3232 driver output (T1OUT)
    |
    v
PC DB9 RXD
```

The `R` channel receives an RS-232 signal and produces logic-level
output. The `T` channel accepts logic-level input and produces an RS-232
signal.

### Important voltage check

If the watch uses 3.3 V UART pins, ensure that the MAX3232 module's
logic-side output does not exceed the watch's allowed input voltage.
Powering a module at 5 V can result in 5 V logic output, depending on
its implementation. Use a 3.3 V-compatible arrangement when required.

### Why not connect directly?

A direct connection can expose a microcontroller pin to voltage outside
its absolute maximum ratings. It can also fail to communicate because
RS-232 and TTL UART use different voltage thresholds and polarity.

The MAX3232 is therefore not an optional convenience. It is the
electrical interface required between these two types of UART
connection.

------------------------------------------------------------------------

# 5. UART communication settings and watch protocol

## 5.1 Serial framing

The driver initially configures the UART to:

``` text
Baud rate: 9600
Data bits: 8
Parity:    None
Stop bits: 1
Flow control: None (no RTS/CTS flow control implemented)
```

This is commonly written as **9600 8N1**.

A UART frame contains a start bit, data bits, optional parity, and stop
bit(s). Both endpoints must agree on the baud rate and framing for
reliable communication.

The current driver supports changing the baud rate through `ioctl()`,
but it keeps the framing fixed at 8N1.

Supported baud rates in the userspace controller used during development
are:

-   9600
-   19200
-   38400
-   57600
-   115200

The driver validates that the requested baud rate can be represented by
its configured UART base clock and divisor calculation. Do not assume
every arbitrary baud value will be accepted.

The watch firmware may be fixed at 9600 baud. If so, changing only the
PC UART baud rate will break communication until the PC is returned to
9600.

## 5.2 Our digital watch command protocol

The watch does not simply receive human-readable terminal commands. We
implemented a small application protocol in firmware. The sender and the
watch firmware must agree on the command format.

Commands used in the project include:

  Command                    Purpose
  -------------------------- -------------------------------------------------------
  `ST--HHMM`                 Set watch time
  `EF--1200`                 Select 12-hour format
  `EF--2400`                 Select 24-hour format
  `SA--HHMM`                 Set alarm time
  `PA--0000`                 Pause alarm
  `AR--xxxx`                 Select ringtone parameter (firmware-specific mapping)
  `BV--0003` to `BV--0020`   Set volume
  `DB--0000`                 Automatic brightness
  `DB--0001` to `DB--0008`   Manual brightness level
  `SL--0000`                 Sleep command

`HHMM` represents a four-digit hour/minute value. The exact accepted
ranges and command behaviour are defined by the watch firmware.

The watch's confirmed response is six bytes:

``` text
Done.\0
```

Hexadecimal:

``` text
44 6f 6e 65 2e 00
```

The NUL byte (`00`) is part of the response. A userspace program should
not assume the response is a newline-terminated string.

## 5.3 UART transport versus application protocol

These are separate layers:

-   UART transports bytes between the PC and the watch.
-   The watch protocol defines what those bytes mean.

The kernel driver does not understand `ST--1147`, `SA--0700`, or
`DB--0004`. It only transports bytes. The Python application constructs
the command, writes it to the character device, and interprets the
returned bytes.

This separation is important for DHMI: the hardware transport driver and
the device-specific protocol should not be mixed together.

------------------------------------------------------------------------

# 6. How Linux discovers the Dell UART

Before writing a driver, we must identify the exact hardware and
understand how Linux represents it.

## 6.1 ACPI and Plug and Play

On the Dell x86 PC, firmware provides hardware-description and resource
information to Linux. ACPI is one of the firmware interfaces involved.

Linux's Plug and Play (PnP) framework represents supported PnP devices
and their assigned resources. In our experiment, the UART appears as a
PnP device.

This is different from the Raspberry Pi example:

-   Raspberry Pi: Device Tree describes the SoC peripheral; Linux
    represents it through the AMBA bus.
-   Dell PC: firmware information is used by the ACPI/PnP ecosystem;
    Linux represents the UART through the PnP bus.

ACPI/PnP is the discovery and resource-management path. It is not the
electrical connection between the UART and the CPU.

## 6.2 Find the PnP device

List PnP devices:

``` bash
ls /sys/bus/pnp/devices/
```

On our Dell OptiPlex 7060, we found:

``` text
00:00
```

Inspect it:

``` bash
ls /sys/bus/pnp/devices/00:00/
```

Read its identifier:

``` bash
cat /sys/bus/pnp/devices/00:00/id
```

Observed identifier:

``` text
PNP0501
```

`PNP0501` is a standard PnP identifier used for a 16550A-compatible
serial port.

## 6.3 Inspect the assigned resources

``` bash
cat /sys/bus/pnp/devices/00:00/resources
```

Observed resource information:

``` text
state = active
io 0x3f8-0x3ff
irq 4
dma disabled
```

Interpretation:

  Resource           Meaning
  ------------------ ---------------------------------------------------
  `state = active`   The PnP device is active
  `io 0x3f8-0x3ff`   Eight consecutive I/O port addresses are assigned
  `irq 4`            Interrupt line 4 is assigned
  `dma disabled`     No DMA resource is described for this device

The UART's base I/O address is `0x3F8`, and its register window spans
`0x3F8` through `0x3FF`.

## 6.4 Confirm the UART type

``` bash
cat /proc/tty/driver/serial
```

The Dell UART was reported as:

``` text
0: uart:16550A port:000003F8 irq:4
```

This confirms the 16550A-compatible UART, I/O base `0x3F8`, and IRQ 4.

We also inspected the device using:

``` bash
udevadm info -a -p /sys/bus/pnp/devices/00:00
```

And checked the kernel log:

``` bash
dmesg | grep -iE 'serial|ttyS|8250'
```

The kernel reported the onboard port as a 16550A-compatible UART managed
by the 8250/16550 serial driver.

## 6.5 Existing Linux driver

Linux already includes a driver for 8250/16550-compatible UARTs. On this
machine, the PnP device was initially bound to the in-tree serial
driver.

The relevant kernel configuration was:

``` text
CONFIG_SERIAL_8250=y
```

The driver is built into the kernel (`=y`), not loaded as a separate
module.

Our experiment temporarily unbinds the existing driver from this PnP
device and binds our custom PnP driver instead. This is a learning
exercise. A normal application should generally use the existing Linux
serial interface rather than replace the system UART driver.

------------------------------------------------------------------------

# 7. Understanding the 16550A UART

## 7.1 What is a UART controller?

A UART (Universal Asynchronous Receiver/Transmitter) is hardware that
converts parallel bytes into serial bits for transmission and converts
received serial bits back into bytes.

The CPU does not need to manually toggle the TX pin for every bit.
Instead, software writes a byte into a UART transmit register or FIFO.
The UART hardware performs the serial framing and transmission.

Similarly, the UART receives serial bits and makes the resulting byte
available to software.

The UART exposes control and status registers. Software configures and
observes the controller by reading and writing these registers.

## 7.2 Port I/O versus MMIO

The Dell UART uses **Port I/O**. The register addresses `0x3F8` through
`0x3FF` are I/O port addresses, not ordinary RAM addresses.

On x86, the CPU has dedicated I/O instructions:

-   `inb()` reads one byte from an I/O port.
-   `outb()` writes one byte to an I/O port.

The driver uses these kernel APIs:

``` c
inb(port);
outb(value, port);
```

The Raspberry Pi PL011 example instead uses MMIO, where device registers
are mapped into the CPU's physical address space and accessed through
memory-mapped I/O APIs.

Do not confuse a Port I/O address such as `0x3F8` with a physical memory
address.

## 7.3 16550A register map

The 16550A has eight byte-wide register offsets. Some offsets have
different meanings depending on the Line Control Register's DLAB bit and
whether the operation is a read or write.

  ------------------------------------------------------------------------
                 Offset DLAB = 0, read   DLAB = 0, write  DLAB = 1
  --------------------- ---------------- ---------------- ----------------
                      0 RBR: Receiver    THR: Transmitter DLL: Divisor
                        Buffer Register  Holding Register Latch Low

                      1 IER: Interrupt   IER: Interrupt   DLM: Divisor
                        Enable Register  Enable Register  Latch High

                      2 IIR: Interrupt   FCR: FIFO        Same register
                        Identification   Control Register offset
                        Register                          

                      3 LCR: Line        LCR              LCR
                        Control Register                  

                      4 MCR: Modem       MCR              MCR
                        Control Register                  

                      5 LSR: Line Status LSR              LSR
                        Register                          

                      6 MSR: Modem       MSR              MSR
                        Status Register                   

                      7 SCR: Scratch     SCR              SCR
                        Register                          
  ------------------------------------------------------------------------

The driver defines the offsets as constants:

``` c
#define UART_RBR  0
#define UART_THR  0
#define UART_DLL  0
#define UART_IER  1
#define UART_DLM  1
#define UART_IIR  2
#define UART_FCR  2
#define UART_LCR  3
#define UART_MCR  4
#define UART_LSR  5
#define UART_MSR  6
```

For example:

``` c
uart_read_reg(uart, UART_LSR);
```

reads the Line Status Register at `iobase + 5`.

## 7.4 Important registers and bits

### RBR and THR

-   RBR is read to obtain received data.
-   THR is written to send data.

They share offset 0 when DLAB is clear.

### IER: Interrupt Enable Register

The driver uses these interrupt-enable bits:

    Bit Meaning
  ----- -------------------------------------------
      0 Received Data Available (RDI)
      1 Transmitter Holding Register Empty (THRI)
      2 Receiver Line Status Interrupt (RLSI)
      3 Modem Status Interrupt (MSI)

The driver enables receive-data and receiver-line-status interrupts
after registering its Linux IRQ handler. It enables the THRE interrupt
when there is data waiting in the software TX ring.

### IIR: Interrupt Identification Register

IIR tells the driver why the UART raised an interrupt. The driver checks
the reported cause and handles it.

Important causes handled in this implementation:

-   Received Data Available.
-   Receiver FIFO timeout.
-   Receiver Line Status.
-   Transmitter Holding Register Empty.
-   Modem Status.

The driver reads IIR repeatedly because more than one interrupt cause
can be pending.

### FCR: FIFO Control Register

The FIFO Control Register enables and clears the UART hardware FIFOs.

The driver enables the FIFO and clears both RX and TX FIFOs during
initialization. The configured RX trigger level is one byte.

### LCR: Line Control Register

The Line Control Register configures serial framing and contains DLAB.

The driver uses:

``` c
#define UART_LCR_DLAB 0x80
#define UART_LCR_8N1  0x03
```

`0x03` configures 8 data bits, no parity and one stop bit. Setting DLAB
changes the meaning of register offsets 0 and 1 so software can access
the baud-rate divisor latches.

### MCR: Modem Control Register

The driver asserts DTR and RTS and sets OUT2:

``` c
UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT2
```

On conventional PC UART implementations, OUT2 gates the UART interrupt
output toward the interrupt controller. During our hardware debugging,
enabling OUT2 was important: the UART could otherwise have enabled
interrupt sources without delivering the expected interrupt to the CPU.

### LSR: Line Status Register

Important bits:

    Bit Name   Meaning
  ----- ------ ------------------------------------
      0 DR     Data Ready
      1 OE     Overrun Error
      2 PE     Parity Error
      3 FE     Framing Error
      4 BI     Break Interrupt
      5 THRE   Transmitter Holding Register Empty
      6 TEMT   Transmitter Empty

The driver checks DR while draining received bytes, checks error bits to
count line errors, and checks THRE in the transmit interrupt handler.

THRE and TEMT are not identical:

-   THRE indicates the holding register/FIFO can accept more data.
-   TEMT indicates both the transmitter holding register/FIFO and the
    shift register are empty, so transmission has completed.

This distinction matters when changing baud rate or when an application
needs to know that the final stop bit has physically left the UART.

## 7.5 DLAB and baud-rate divisor

The 16550A baud rate is configured using a divisor latch. In this
implementation, the assumed UART input clock is 1.8432 MHz. The divisor
formula is:

``` text
divisor = 115200 / desired_baud
```

For 9600 baud:

``` text
divisor = 115200 / 9600
        = 12
```

The divisor is 16 bits, split into:

-   DLL: low 8 bits.
-   DLM: high 8 bits.

To access them, software sets DLAB in LCR. While DLAB is set, offsets 0
and 1 no longer refer to RBR/THR and IER. They refer to DLL and DLM.

That is why the driver disables UART interrupt sources while changing
the register-bank interpretation and holds the spinlock so the ISR
cannot access the aliased registers during the operation.

**Clock assumption:** The divisor calculation is only correct if the
UART's actual input clock is the assumed 1.8432 MHz. The fact that
divisor 12 worked in our 9600-baud test supports this configuration for
the tested machine, but another PC may use a different clock or UART
implementation.

------------------------------------------------------------------------

# 8. Driver architecture and data flow

The source implements a character driver around the 16550A-compatible
PnP device.

## 8.1 Main components

-   PnP matching and probe/remove.
-   I/O-port resource reservation.
-   UART register access.
-   Hardware initialization.
-   Linux interrupt registration.
-   Interrupt service routine (ISR).
-   RX and TX software ring buffers.
-   Blocking and nonblocking `read()` and `write()`.
-   Wait queues.
-   Mutexes and spinlock.
-   `poll()` readiness support.
-   `ioctl()` configuration and status operations.
-   Character-device registration.

## 8.2 TX path

``` text
Userspace write()
      |
      v
copy_from_user()
      |
      v
TX software ring buffer (4096 bytes)
      |
      v
Enable THRE interrupt in IER
      |
      v
UART raises interrupt when THR/FIFO can accept data
      |
      v
yssh_uart_isr()
      |
      v
Read bytes from software ring
      |
      v
Write bytes to UART THR
      |
      v
16550A shifts serial bits onto TXD
```

The userspace `write()` call does not bit-bang the serial line. It
queues bytes in kernel memory. The ISR moves queued bytes into the UART
hardware FIFO as the hardware becomes ready.

When the software TX queue becomes empty, the ISR disables the THRE
interrupt. This avoids repeated interrupts when there is no more data to
send.

## 8.3 RX path

``` text
Serial bits arrive on RXD
      |
      v
16550A reconstructs bytes
      |
      v
UART RX FIFO
      |
      v
RX / timeout / line-status interrupt
      |
      v
yssh_uart_isr()
      |
      v
Drain UART FIFO by reading RBR
      |
      v
RX software ring buffer (4096 bytes)
      |
      v
Wake readers waiting on rx_wait
      |
      v
Userspace read()
      |
      v
copy_to_user()
```

The ISR drains available hardware data into the software RX ring. It
then wakes processes waiting for received data.

## 8.4 Why software ring buffers?

The UART hardware FIFO is small. Userspace may not read data
immediately, and a process may be descheduled for a while.

The software ring buffers provide temporary storage between the hardware
interrupt path and userspace.

This implementation uses 4096-byte RX and TX arrays. The head and tail
indices wrap around using a bit mask:

``` c
#define UART_BUF_SIZE 4096
#define UART_BUF_MASK (UART_BUF_SIZE - 1)
```

Because 4096 is a power of two, the next index is calculated as:

``` c
index = (index + 1) & UART_BUF_MASK;
```

This wraps the index efficiently without a division operation.

## 8.5 Why both spinlocks and mutexes?

The ISR and process context share data, but they have different
execution constraints.

### Spinlock

`uart->lock` protects short operations shared with the ISR:

-   RX ring state.
-   TX ring state.
-   IER shadow.
-   Related UART register operations.
-   Dead-state and status fields accessed under the lock.

The code uses `spin_lock_irqsave()` because process context must not be
interrupted locally by the same UART ISR while it holds the lock.

**Never sleep while holding a spinlock.**

### Mutexes

The driver has separate mutexes:

-   `read_mutex`: serializes readers.
-   `write_mutex`: serializes writers.

Read and write operations can sleep while waiting for data or buffer
space. A mutex is appropriate for these process-context operations.

## 8.6 Wait queues

Two wait queues are used:

-   `rx_wait`: readers wait here until data arrives or the device is
    removed.
-   `tx_wait`: writers wait here until space becomes available or the
    device is removed.

Wait queues avoid busy-looping. Instead of repeatedly checking a
condition and wasting CPU time, a process sleeps until the ISR or
another operation wakes it.

------------------------------------------------------------------------

# 9. Source-code walkthrough

The following walkthrough follows the reviewed version 1.2 source. It
explains the role of every function and the important implementation
details.

## 9.1 Header files

The source includes Linux kernel headers for:

-   Module registration and module metadata.
-   PnP driver registration.
-   I/O-port resource management.
-   Port I/O access.
-   Interrupt handling.
-   Character devices and file operations.
-   User/kernel memory copying.
-   Dynamic allocation.
-   Mutexes and spinlocks.
-   Wait queues.
-   Poll/select/epoll readiness.
-   Signals and error codes.
-   ioctl definitions and 32-bit compatibility handling.

Important examples:

``` c
#include <linux/pnp.h>
#include <linux/ioport.h>
#include <linux/io.h>
#include <linux/interrupt.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
```

These headers provide the APIs needed to register a PnP driver, reserve
I/O ports, access UART registers, request an IRQ and expose a character
device.

## 9.2 Driver constants and ioctl ABI

``` c
#define DRIVER_NAME "yssh_uart16550_irq"
#define DEVICE_NAME "yssh_uart"
```

`DRIVER_NAME` identifies the kernel PnP driver. `DEVICE_NAME` is used
for the character device and its device node.

``` c
#define UART_BASE_BAUD 115200
#define UART_BAUD_RATE 9600
#define UART_DIVISOR (UART_BASE_BAUD / UART_BAUD_RATE)
```

These define the assumed base baud clock calculation and initial baud
configuration.

``` c
#define UART_BUF_SIZE 4096
#define UART_BUF_MASK (UART_BUF_SIZE - 1)
#define UART_ISR_LIMIT 64
```

-   `UART_BUF_SIZE`: capacity of each software ring.
-   `UART_BUF_MASK`: efficient wraparound mask.
-   `UART_ISR_LIMIT`: maximum number of interrupt causes processed in
    one ISR invocation, preventing an unbounded handler loop.

The ioctl ABI uses a magic value and command numbers:

``` c
#define YSSH_UART_IOC_MAGIC 'Y'
#define YSSH_UART_SET_BAUD _IOW(YSSH_UART_IOC_MAGIC, 1, __u32)
#define YSSH_UART_GET_BAUD _IOR(YSSH_UART_IOC_MAGIC, 2, __u32)
```

`_IOW` means userspace writes data to the kernel. `_IOR` means userspace
reads data from the kernel. The payload is a 32-bit unsigned integer.

The status structure contains baud rate, RX overruns, line errors,
pending RX/TX byte counts and flags.

## 9.3 `struct yssh_uart`

This structure represents one instance of our UART device.

Important fields:

  Field                              Purpose
  ---------------------------------- ----------------------------------------------------------
  `iobase`                           Starting I/O port address
  `iosize`                           Size of the I/O port region
  `irq`                              Assigned interrupt number
  `baud_rate`                        Driver's currently configured baud-rate value
  `pdev`                             Associated PnP device
  `devt`                             Character-device major/minor number
  `cdev`                             Linux character-device object
  `class`                            Device class
  `chardev`                          Device object created under `/dev` through devtmpfs/udev
  `lock`                             Spinlock protecting shared state
  `ier_shadow`                       Software copy of the IER value
  `rx_buf`, `tx_buf`                 Software receive and transmit rings
  `rx_head`, `rx_tail`, `rx_count`   RX ring indices and occupancy
  `tx_head`, `tx_tail`, `tx_count`   TX ring indices and occupancy
  `rx_wait`, `tx_wait`               Wait queues
  `read_mutex`, `write_mutex`        Serialize readers and writers
  `dead`                             Indicates device removal
  `rx_overruns`                      Count of software RX-ring overflow events
  `line_errors`                      Count of observed UART line-error conditions

The structure is allocated during probe and released during remove.

## 9.4 PnP ID table

``` c
static const struct pnp_device_id yssh_uart_ids[] = {
    { .id = "PNP0501" },
    { }
};
MODULE_DEVICE_TABLE(pnp, yssh_uart_ids);
```

This tells the PnP subsystem that the driver supports devices reporting
the identifier `PNP0501`.

The terminating empty entry ends the table. `MODULE_DEVICE_TABLE`
exports the device match information for module tooling.

## 9.5 `uart_write_reg()`

``` c
static inline void uart_write_reg(struct yssh_uart *uart,
                                  unsigned int reg, u8 value)
{
    outb(value, uart->iobase + reg);
}
```

Writes one byte to a UART register.

The final I/O port is calculated by adding the register offset to the
base I/O address. For example, LSR is at `0x3F8 + 5`.

## 9.6 `uart_read_reg()`

``` c
static inline u8 uart_read_reg(struct yssh_uart *uart,
                               unsigned int reg)
{
    return inb(uart->iobase + reg);
}
```

Reads one byte from a UART register using the x86 Port I/O instruction
wrapper.

These two helper functions keep raw I/O access in one place and make the
rest of the driver easier to read.

## 9.7 `yssh_set_ier_locked()`

This helper updates both:

1.  The software shadow `ier_shadow`.
2.  The physical UART IER register.

The caller must hold `uart->lock`.

Maintaining the shadow is useful because the ISR and process context
need to update individual IER bits without losing the other enabled
interrupt sources.

## 9.8 `rx_push_locked()`

Adds one received byte to the RX software ring.

It checks whether the ring is full. If full, it increments `rx_overruns`
and drops the byte. Otherwise, it stores the byte at `rx_head`, advances
the head with the ring mask, and increments `rx_count`.

The caller must hold the spinlock.

## 9.9 `tx_pop_locked()`

Removes one byte from the TX software ring.

If the queue is empty, it returns false. Otherwise, it copies the oldest
byte to the caller, advances `tx_tail`, decrements `tx_count`, and
returns true.

The caller must hold the spinlock.

## 9.10 `yssh_rx_drain_locked()`

This helper drains bytes from the UART's hardware RX FIFO.

It repeatedly:

1.  Reads LSR.
2.  Counts observed line-error bits.
3.  Checks the Data Ready bit.
4.  Reads RBR to remove a byte from the hardware FIFO.
5.  Pushes the byte into the software RX ring.

The loop has a finite budget of 256 iterations. This prevents the
handler from looping indefinitely if hardware status behaves
unexpectedly.

It returns whether at least one byte was successfully placed in the
software RX ring. The ISR uses that result to decide whether to wake
waiting readers.

## 9.11 `yssh_uart_isr()`: interrupt service routine

This is the Linux interrupt handler registered for the UART IRQ.

Its job is to identify why the UART interrupted the CPU and service that
condition.

The handler repeatedly reads IIR, up to `UART_ISR_LIMIT` times. It
checks whether an interrupt is pending and extracts the interrupt cause.

It handles the following cases:

### Received Data Available and RX timeout

``` c
case UART_IIR_RDI:
case UART_IIR_TIMEOUT:
```

The handler drains the hardware RX FIFO into the software RX ring. If
bytes were received, it wakes `rx_wait`.

### Receiver Line Status

``` c
case UART_IIR_RLSI:
```

It reads LSR to inspect and acknowledge line-status conditions. If data
is also available, it drains the RX FIFO.

### Transmitter Holding Register Empty

``` c
case UART_IIR_THRI:
```

THRE means the transmitter can accept more data. The ISR removes bytes
from the software TX ring and writes them to THR while the hardware
reports space.

If the software TX queue becomes empty, it disables THRE interrupts.
This is essential because otherwise the UART could keep interrupting
even though no data remains to transmit.

### Modem Status

``` c
case UART_IIR_MSI:
```

The ISR reads MSR. Reading MSR clears the modem-status delta bits on the
standard 16550 register model.

### Unknown cause

The default case reads LSR to make progress, then the loop checks IIR
again.

The handler returns:

-   `IRQ_HANDLED` if it serviced at least one UART interrupt cause.
-   `IRQ_NONE` if the UART reported no pending interrupt.

The driver requests the IRQ exclusively rather than using `IRQF_SHARED`,
so it can return `IRQ_NONE` when the UART is not the source.

The ISR uses the spinlock because it shares ring-buffer and
interrupt-enable state with process context. It releases the lock before
waking wait queues.

## 9.12 `yssh_uart_hw_init()`

Initializes the physical 16550A UART.

The sequence is important:

1.  Clear DLAB and disable UART interrupts.
2.  Set DLAB.
3.  Write the baud-rate divisor to DLL and DLM.
4.  Clear DLAB and configure 8N1.
5.  Enable and clear the hardware FIFOs.
6.  Assert DTR and RTS and enable OUT2.
7.  Read status registers and drain stale receive data.

The driver performs this initialization before registering and enabling
its interrupt handler. UART interrupt sources must not be enabled before
`request_irq()` succeeds.

## 9.13 `yssh_uart_enable_rx_irqs()`

After `request_irq()` succeeds, this function enables:

-   Received Data Available interrupt.
-   Receiver Line Status interrupt.

It takes the spinlock and uses `yssh_set_ier_locked()` so the software
IER shadow and hardware register remain consistent.

TX interrupts are enabled later, when `write()` queues data.

## 9.14 `yssh_uart_open()`

Called when a userspace process opens `/dev/yssh_uart`.

It obtains the `struct yssh_uart` containing the character device,
checks whether the device is marked dead, and stores the pointer in
`file->private_data`.

Later file operations use `file->private_data` to find the UART
instance.

**Lifetime limitation:** This version does not use `kref` or another
reference-counted lifetime scheme. Do not unbind the driver or unload
the module while a process still has the device open.

## 9.15 `yssh_uart_release()`

Called when the file descriptor is closed.

The current implementation does not need per-open cleanup, so it simply
returns success.

## 9.16 `yssh_uart_read()`

Implements the userspace `read()` operation.

The important sequence:

1.  Return immediately for a zero-length request.
2.  Limit the temporary allocation to `PAGE_SIZE`.
3.  Allocate a temporary kernel buffer.
4.  Acquire `read_mutex` so two readers do not consume the same RX data
    concurrently.
5.  If no data is available:
    -   Return `-EAGAIN` for `O_NONBLOCK`.
    -   Otherwise sleep on `rx_wait`.
6.  If the device is removed and no data remains, return `-ENODEV`.
7.  Acquire the spinlock and remove available bytes from the RX software
    ring.
8.  Release the spinlock.
9.  Copy the bytes to userspace using `copy_to_user()`.
10. Release the mutex and free the temporary buffer.

The code does not hold a spinlock while copying to userspace because
user-memory access can fault and must not occur while holding a
spinlock.

**Known improvement:** The current implementation removes bytes from the
RX ring before calling `copy_to_user()`. If `copy_to_user()` fails,
those bytes have already been consumed and are not restored. A future
version should handle this case more carefully.

## 9.17 `yssh_uart_write()`

Implements the userspace `write()` operation.

The sequence:

1.  Return zero for a zero-length write.
2.  Limit the request to `PAGE_SIZE`.
3.  Allocate a temporary buffer.
4.  Copy the userspace bytes into kernel memory with `copy_from_user()`.
5.  Acquire `write_mutex` to serialize writers.
6.  Copy as many bytes as possible into the TX software ring while space
    remains.
7.  Enable THRE interrupts by setting the THRI bit in IER.
8.  If the ring is full:
    -   Return `-EAGAIN` for `O_NONBLOCK`.
    -   Otherwise sleep on `tx_wait` until space becomes available.
9.  Release the mutex and free the temporary buffer.

The ISR removes bytes from the TX ring and writes them into the UART
hardware FIFO.

The `write()` return value indicates how many bytes were accepted into
the driver's queue. It does not guarantee that the final stop bit has
already left the physical TX pin.

## 9.18 `yssh_uart_set_baud()`

Programs the baud-rate divisor.

It first validates the requested rate:

-   It must not be zero.
-   It must not exceed the configured base baud.
-   It must divide the base baud exactly.
-   The resulting divisor must fit in 16 bits.

It then takes the spinlock, checks that the device is alive, saves the
IER shadow, disables UART interrupt sources, sets DLAB, writes DLL and
DLM, restores 8N1, restores the interrupt-enable value, updates the
software `baud_rate`, and releases the lock.

The current implementation does **not** wait for the software TX ring
and physical transmitter to become completely idle before changing the
divisor. It also does not take `write_mutex` to serialize a baud change
against a concurrent writer. These are known robustness improvements,
not proof that every observed communication failure is caused by this
function.

`GET_BAUD` returns the driver's stored `baud_rate` variable. It does not
read DLL/DLM back from the physical UART, so it confirms the software
state rather than independently verifying the hardware divisor.

## 9.19 `yssh_uart_ioctl()`

Implements the driver's control interface.

### `YSSH_UART_SET_BAUD`

Copies a 32-bit baud value from userspace and calls
`yssh_uart_set_baud()`.

### `YSSH_UART_GET_BAUD`

Reads the software-stored baud rate under the spinlock and copies it to
userspace.

### `YSSH_UART_GET_STATUS`

Returns a `struct yssh_uart_status` containing:

-   Baud rate.
-   RX software-ring overruns.
-   UART line-error count.
-   RX bytes pending in the software ring.
-   TX bytes pending in the software ring.
-   Device-dead flag.

### `YSSH_UART_FLUSH_RX`

Clears the software RX ring and asks the UART to clear its hardware RX
FIFO.

This operation discards received data.

### `YSSH_UART_FLUSH_TX`

Clears the software TX ring, clears the UART hardware TX FIFO, disables
THRE interrupts and wakes writers waiting for queue space.

This operation discards queued transmit data. It should not be used
casually if a command is in progress.

Unknown ioctl commands return `-ENOTTY`.

## 9.20 `yssh_uart_poll()`

Provides readiness information for `poll()`, `select()` and `epoll()`.

It registers both wait queues using `poll_wait()` before checking the
ring state. This ordering helps avoid a missed wakeup between checking
the condition and going to sleep.

It reports:

-   `EPOLLIN | EPOLLRDNORM` when RX data is available.
-   `EPOLLOUT | EPOLLWRNORM` when the device is alive and there is space
    in the TX software ring.
-   `EPOLLHUP | EPOLLERR` when the device is marked dead.

Writable readiness means at least one byte can be queued at the time of
the check. Another writer could fill the queue before the process
actually calls `write()`, so nonblocking code must still handle
`EAGAIN`.

## 9.21 `yssh_uart_fops`

The `file_operations` structure connects Linux VFS operations to our
driver functions:

  File operation      Driver function
  ------------------- ---------------------
  `.open`             `yssh_uart_open`
  `.release`          `yssh_uart_release`
  `.read`             `yssh_uart_read`
  `.write`            `yssh_uart_write`
  `.poll`             `yssh_uart_poll`
  `.unlocked_ioctl`   `yssh_uart_ioctl`
  `.compat_ioctl`     `compat_ptr_ioctl`
  `.llseek`           `noop_llseek`

`.owner = THIS_MODULE` helps prevent the module from being unloaded
while its file operations are in use through the normal module reference
mechanism.

`noop_llseek` is appropriate because a UART byte stream is not a
seekable file.

## 9.22 `yssh_uart_probe()`

The PnP core calls `probe()` when a matching PnP device is found and the
driver is bound.

The function:

1.  Verifies that I/O-port and IRQ resources are valid.
2.  Reads the base address, I/O region size and IRQ from PnP.
3.  Allocates and initializes `struct yssh_uart`.
4.  Initializes the spinlock, wait queues and mutexes.
5.  Reserves the I/O port range using `request_region()`.
6.  Initializes the UART hardware with interrupts disabled.
7.  Registers the Linux interrupt handler with `request_irq()`.
8.  Enables RX interrupts.
9.  Allocates a character-device number using `alloc_chrdev_region()`.
10. Initializes and adds the `cdev`.
11. Creates a device class.
12. Creates the device object, resulting in `/dev/yssh_uart` on a system
    using devtmpfs/udev.
13. Stores the driver data in the PnP device.
14. Logs the assigned resources and device path.

The error labels unwind the resources in reverse order. This is
important: if one stage fails, previously acquired resources must be
released.

### Why `request_region()`?

The I/O port range belongs to a hardware device. `request_region()`
reserves that range in the kernel's I/O resource tree so another driver
does not claim it at the same time.

### Why `request_irq()`?

It registers our ISR with the Linux interrupt subsystem for the assigned
IRQ.

### Why initialize before enabling interrupts?

The handler must be installed before the UART is allowed to generate the
interrupt sources that it will handle. The driver configures the UART
with IER disabled, calls `request_irq()`, and only then enables RX
interrupts.

## 9.23 `yssh_uart_remove()`

The PnP core calls `remove()` when the device is unbound or the driver
is removed.

The function:

1.  Marks the device as dead.
2.  Wakes processes waiting for RX data or TX space.
3.  Disables UART interrupt sources.
4.  Frees the Linux IRQ.
5.  Destroys the device node and class.
6.  Deletes the character device and unregisters its device number.
7.  Releases the I/O port region.
8.  Clears the PnP driver data.
9.  Frees the device structure.

**Critical limitation:** This source version does not keep the
`struct yssh_uart` alive for existing open file descriptors. Close all
applications using `/dev/yssh_uart` before unbinding the driver or
unloading the module. Reference-counted lifetime management (for
example, `kref`) is a future improvement.

## 9.24 PnP driver registration

``` c
static struct pnp_driver yssh_uart_driver = {
    .name     = DRIVER_NAME,
    .id_table = yssh_uart_ids,
    .flags    = 0,
    .probe    = yssh_uart_probe,
    .remove   = yssh_uart_remove,
};
```

This structure connects the PnP ID table to the probe and remove
callbacks.

## 9.25 `yssh_uart_init()` and `yssh_uart_exit()`

-   `yssh_uart_init()` registers the PnP driver with
    `pnp_register_driver()`.
-   `yssh_uart_exit()` unregisters it with `pnp_unregister_driver()`.

The module macros:

``` c
module_init(yssh_uart_init);
module_exit(yssh_uart_exit);
```

tell the kernel which functions to call when the module is loaded and
unloaded.

The module metadata at the end declares the license, author, description
and version.

------------------------------------------------------------------------

# 10. Building the kernel module

## 10.1 Required packages

On Ubuntu, install the build tools and headers matching the running
kernel:

``` bash
sudo apt update
sudo apt install build-essential linux-headers-$(uname -r)
```

Check the running kernel:

``` bash
uname -r
```

Check that the kernel build directory exists:

``` bash
ls -l /lib/modules/$(uname -r)/build
```

## 10.2 Source layout

A simple directory layout is:

``` text
dell_pc_uart/
├── README.md
├── yssh_uart16550.c
└── Makefile
```

The exact C filename must match the object name used by the Makefile.

## 10.3 Makefile

Example:

``` makefile
obj-m += yssh_uart16550.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
    $(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
    $(MAKE) -C $(KDIR) M=$(PWD) clean

.PHONY: all clean
```

Explanation:

-   `obj-m += yssh_uart16550.o`: build this object as a loadable kernel
    module.
-   `KDIR`: points to the build tree for the currently running kernel.
-   `PWD`: the current module source directory.
-   `make -C $(KDIR)`: asks the kernel build system to build the module.
-   `M=$(PWD)`: tells Kbuild where the external module source lives.
-   `modules`: builds the module.
-   `clean`: removes generated build files.

Build:

``` bash
make
```

The expected module file is:

``` text
yssh_uart16550.ko
```

The module name is derived from the object/module filename, not from the
PnP driver name.

Clean generated build files:

``` bash
make clean
```

------------------------------------------------------------------------

# 11. Binding our driver to the UART

## 11.1 Why unbind the original driver?

The UART is already managed by Linux's in-tree 8250/16550 driver. Two
drivers must not independently control the same UART registers and I/O
resources.

For this experiment, we temporarily unbind the original PnP driver and
bind our custom driver.

First inspect the current binding:

``` bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

The existing driver is commonly shown as `serial`.

## 11.2 Close userspace programs first

Before unbinding or unloading:

-   Close the Python watch controller.
-   Stop any terminal or test script using the device.
-   Ensure no process has `/dev/yssh_uart` open.

This is especially important because the current driver does not yet
implement safe reference-counted lifetime management.

## 11.3 Unbind the in-tree driver

``` bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

This detaches the existing `serial` PnP driver from device `00:00`.

The UART hardware still exists. We have only detached its current Linux
driver.

## 11.4 Load our custom module

From the source directory:

``` bash
sudo insmod yssh_uart16550.ko
```

The module registers a PnP driver. The PnP subsystem matches `PNP0501`,
calls `probe()`, and the driver claims the I/O region and IRQ.

Check:

``` bash
dmesg | tail -30
```

Expected messages include the assigned I/O base, region size, IRQ and
`/dev/yssh_uart`.

Check the device:

``` bash
ls -l /dev/yssh_uart
```

Check the binding:

``` bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

The custom driver should now be associated with the device.

## 11.5 Module loading versus PnP binding

These are two different operations:

-   `insmod` loads our kernel module and registers the PnP driver.
-   The PnP core matches the registered driver's ID table with the
    device and calls `probe()`.

Loading a module does not automatically mean that it successfully
claimed the UART. Always inspect `dmesg`, the sysfs driver link and
`/dev/yssh_uart`.

------------------------------------------------------------------------

# 12. Testing from userspace

## 12.1 Confirm the device node

``` bash
ls -l /dev/yssh_uart
```

The device node is the userspace entry point to our character driver.

## 12.2 Python test

Python's `os` module can open, write and read the character device.

A simple test at the default 9600 8N1 configuration:

``` python
import os
import time

DEVICE = "/dev/yssh_uart"

fd = os.open(DEVICE, os.O_RDWR)

try:
    command = b"ST--1147"
    print("TX:", command)

    written = os.write(fd, command)
    print("Bytes accepted by driver:", written)

    time.sleep(0.2)

    response = os.read(fd, 6)
    print("RX:", response)
    print("HEX:", response.hex(" "))

finally:
    os.close(fd)
```

The watch's confirmed response is:

``` text
b'Done\x00'
```

More precisely, the six-byte response is:

``` text
b'Done.\x00'
```

The response may arrive in more than one read depending on timing and
the userspace read strategy. A robust application should accumulate
bytes until it has the complete expected response or a timeout occurs.

The exact command above sets the watch time to 11:47. Use a suitable
command for the current watch firmware and test setup.

## 12.3 Permissions

The device node's owner and group depend on system configuration and
udev rules.

If access is denied, inspect:

``` bash
ls -l /dev/yssh_uart
```

For a temporary test, running the application with elevated privileges
may help isolate a permissions issue:

``` bash
sudo python3 test_uart.py
```

For normal use, configure an appropriate udev rule or device group. Do
not make the device world-writable as a permanent solution.

## 12.4 Python GUI

The Tkinter desktop controller developed for the digital watch uses
`/dev/yssh_uart`. It provides a graphical interface for sending the
watch's application commands and viewing TX/RX activity.

The GUI is a userspace application. It does not directly access UART
registers. Its path is:

``` text
Tkinter GUI -> Python file operations/ioctl -> /dev/yssh_uart -> kernel driver
```

The GUI's local clock display shows the PC's time. It should not be
mistaken for a time value read back from the watch unless a
corresponding watch read command is implemented.

------------------------------------------------------------------------

# 13. Using poll, select and epoll

Blocking `read()` and `write()` are useful, but a program may need to
wait for readiness on one or more file descriptors.

Linux provides:

-   `poll()`
-   `select()`
-   `epoll()`

The driver implements the kernel `.poll` file operation. The same
readiness callback supports these userspace mechanisms.

## 13.1 What readiness means

-   Readable: the RX software ring contains at least one byte.
-   Writable: at least one byte can be queued in the TX software ring.
-   Error/hangup: the device has been marked dead.

Writable readiness does not mean the UART has finished physically
transmitting every byte. It means the software queue has space.

## 13.2 Why `poll_wait()` comes first

The driver calls:

``` c
poll_wait(file, &uart->rx_wait, wait);
poll_wait(file, &uart->tx_wait, wait);
```

before checking the buffer state.

This registers the caller with the wait queues before it checks whether
data or space is available. It helps avoid a race where a wakeup occurs
after the condition is checked but before the process is registered as
waiting.

## 13.3 Simple Python `select` test

``` python
import os
import select

fd = os.open("/dev/yssh_uart", os.O_RDWR | os.O_NONBLOCK)

try:
    poller = select.poll()
    poller.register(fd, select.POLLIN | select.POLLOUT)

    for event_fd, event_mask in poller.poll(5000):
        if event_mask & select.POLLIN:
            data = os.read(fd, 256)
            print("RX:", data)

        if event_mask & select.POLLOUT:
            print("UART TX queue has space")

finally:
    os.close(fd)
```

A production program should register only the events it currently needs.
A permanently writable descriptor can otherwise cause a busy event loop.

------------------------------------------------------------------------

# 14. ioctl interface

The driver implements a small control ABI in addition to normal
byte-stream reads and writes.

The ioctl definitions are in the C source. Userspace must use exactly
matching command numbers and payload layouts.

## 14.1 Commands

  ----------------------------------------------------------------------------------------
  ioctl                    Direction         Payload                     Purpose
  ------------------------ ----------------- --------------------------- -----------------
  `YSSH_UART_SET_BAUD`     Userspace to      `__u32`                     Request a new
                           kernel                                        baud rate

  `YSSH_UART_GET_BAUD`     Kernel to         `__u32`                     Read the driver's
                           userspace                                     stored baud rate

  `YSSH_UART_GET_STATUS`   Kernel to         `struct yssh_uart_status`   Read counters and
                           userspace                                     queue state

  `YSSH_UART_FLUSH_RX`     No payload        None                        Discard RX
                                                                         software and
                                                                         hardware FIFO
                                                                         data

  `YSSH_UART_FLUSH_TX`     No payload        None                        Discard queued TX
                                                                         data
  ----------------------------------------------------------------------------------------

## 14.2 Python baud-rate ioctl example

The command values below match the driver's `_IOW` and `_IOR`
definitions on the x86-64 target used in this project:

``` python
import os
import fcntl
import struct

DEVICE = "/dev/yssh_uart"

IOCTL_SET_BAUD = 0x40045901
IOCTL_GET_BAUD = 0x80045902

fd = os.open(DEVICE, os.O_RDWR)

try:
    requested_baud = 9600

    fcntl.ioctl(fd, IOCTL_SET_BAUD, struct.pack("I", requested_baud))

    result = bytearray(struct.pack("I", 0))
    fcntl.ioctl(fd, IOCTL_GET_BAUD, result, True)

    actual_reported_baud = struct.unpack("I", result)[0]
    print("Driver reports baud:", actual_reported_baud)

finally:
    os.close(fd)
```

The `GET_BAUD` operation reads the driver's software state. It does not
independently read the physical divisor registers back.

**Watch compatibility:** The PC and watch must use matching baud rates.
If the watch firmware is fixed at 9600, keep the PC at 9600 for normal
operation.

**Transmission boundary:** The current `SET_BAUD` implementation does
not wait for TEMT or serialize the change against a concurrent writer.
Avoid changing baud while a command is being transmitted. This is a
known improvement area.

------------------------------------------------------------------------

# 15. Debugging and troubleshooting

## 15.1 No `/dev/yssh_uart`

Check:

``` bash
dmesg | tail -50
ls /sys/bus/pnp/devices/00:00/
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Possible causes:

-   The original driver is still bound.
-   The custom module did not load.
-   The PnP ID did not match.
-   The I/O region is busy.
-   IRQ registration failed.
-   Character-device or class creation failed.

## 15.2 I/O region is busy

The driver uses `request_region()` to reserve the UART's I/O ports.

If the in-tree driver still owns the resource, our driver cannot claim
it. Check the binding and unbind the original PnP driver before loading
the custom driver.

Do not force two drivers to control the same UART.

## 15.3 No interrupts

Check the kernel log and verify:

-   The IRQ number reported by PnP.
-   `request_irq()` succeeded.
-   The UART IER has the intended bits enabled.
-   The MCR OUT2 bit is set.
-   The UART is actually generating the expected interrupt cause.

During our experiments, setting OUT2 in MCR was an important fix for the
PC UART interrupt path.

## 15.4 TX works but RX does not

Check the physical path:

-   Watch TXD must reach the MAX3232 TTL receiver input.
-   The MAX3232 RS-232 output must reach PC DB9 pin 2 (RXD).
-   Grounds must be connected.
-   The MAX3232 module's power and logic voltage must be correct.
-   Both UART endpoints must use the same baud rate and framing.

Use an oscilloscope or logic analyser to inspect the TTL side and the
RS-232 side separately.

## 15.5 RX works but TX does not

Check:

-   PC DB9 pin 3 (TXD) reaches the MAX3232 RS-232 receiver input.
-   The MAX3232 TTL output reaches watch RXD.
-   The driver enables THRE interrupts when bytes are queued.
-   OUT2 is enabled.
-   The watch is powered and configured for the matching baud rate.

## 15.6 Gibberish or framing errors

Likely areas to investigate:

-   Baud-rate mismatch.
-   Incorrect UART clock assumption/divisor.
-   Incorrect data bits, parity or stop bits.
-   Wrong TX/RX direction.
-   Electrical-level mismatch.
-   Missing common ground.
-   Poor cable or signal integrity.

Remember that a successful `write()` only means bytes were accepted into
the driver queue. It does not prove the remote endpoint decoded them.

## 15.7 Watch stops responding after a baud-rate change

The watch may be fixed at 9600 baud. A mismatch can cause it to receive
invalid bytes.

A controlled recovery test:

1.  Close the GUI or test application.
2.  Verify the PC driver reports 9600.
3.  Power-cycle the watch if its UART firmware appears stuck.
4.  Reconnect and send a known-good command.
5.  Change only one variable at a time.

A successful `GET_BAUD` response confirms the driver's stored value, not
a physical readback of DLL/DLM. The current driver also does not wait
for TEMT before reprogramming the divisor.

Do not immediately conclude that the watch is defective or that the
driver is responsible. Use the oscilloscope or logic analyser to confirm
the actual bit timing.

## 15.8 Useful kernel logs

``` bash
dmesg | grep -iE 'yssh|uart|serial|ttyS|8250'
```

For a live log:

``` bash
sudo dmesg -w
```

------------------------------------------------------------------------

# 16. Restoring the original Linux serial driver

This is important. Our custom driver temporarily replaces the normal
in-tree driver for the PnP device.

Before unloading or unbinding, close every process that has
`/dev/yssh_uart` open.

## 16.1 Remove the custom module

``` bash
sudo rmmod yssh_uart16550
```

The module's exit path unregisters the PnP driver. Its remove callback
releases the IRQ, character device and I/O region.

## 16.2 Bind the original serial driver again

``` bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/bind
```

Check:

``` bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

The original `serial` driver should be bound again.

Check the standard serial device:

``` bash
ls -l /dev/ttyS*
cat /proc/tty/driver/serial
```

The normal Linux serial interface should now manage the UART again.

**Do not leave the system with the original driver unbound unless you
intentionally want the UART unavailable to normal applications.**

------------------------------------------------------------------------

# 17. Important limitations and future improvements

This is an educational driver and a learning milestone, not a
replacement for the kernel's mature 8250 serial driver.

The reviewed version has the following known limitations:

1.  **No reference-counted object lifetime:** `open()` does not take a
    `kref`. Do not remove/unbind while the device is open.
2.  **RX copy failure handling:** `read()` consumes bytes before
    `copy_to_user()`. A failed user copy can lose those bytes.
3.  **Baud-rate transition:** `SET_BAUD` does not wait for the software
    TX queue and hardware TEMT condition to become idle and does not
    serialize with `write_mutex`.
4.  **GET_BAUD semantics:** It returns the software-stored baud rate,
    not a readback of DLL/DLM.
5.  **Fixed framing:** Only 8N1 is configured. Parity, stop-bit and
    data-bit settings are not configurable.
6.  **Clock assumption:** The divisor calculation assumes a 1.8432 MHz
    UART input clock.
7.  **No DMA:** Data is moved using interrupts and programmed I/O.
8.  **No TTY integration:** The driver is a custom character device, not
    a Linux TTY/serial-core driver.
9.  **No hardware flow control:** RTS/CTS flow-control protocol is not
    implemented. MCR asserts DTR/RTS, but that is not equivalent to
    implementing hardware flow control.
10. **Limited error recovery:** The driver counts observed line errors
    and RX software overruns, but does not implement a complete recovery
    policy for every UART error condition.
11. **Fixed device assumptions:** The implementation targets the
    discovered PnP 16550A-compatible device and should not be assumed to
    work on every PC UART.

### Suggested future development

-   Add `kref`-based lifetime management.
-   Make `read()` preserve data correctly if `copy_to_user()` fails.
-   Serialize baud changes with writers and wait for TX queue empty plus
    LSR TEMT.
-   Verify or expose actual divisor configuration where hardware
    permits.
-   Add configurable framing (data bits, parity, stop bits).
-   Improve error accounting and recovery.
-   Add stress tests for concurrent readers/writers and nonblocking I/O.
-   Test `poll()`, `select()` and `epoll()` under load.
-   Consider a TTY/serial-core implementation to integrate with standard
    Linux serial tools and APIs.
-   Compare the custom driver against the in-tree 8250 driver.

------------------------------------------------------------------------

# 18. Useful commands reference

  -------------------------------------------------------------------------------------------------
  Purpose                             Command
  ----------------------------------- -------------------------------------------------------------
  Kernel version                      `uname -r`

  Inspect PnP devices                 `ls /sys/bus/pnp/devices/`

  Read PnP ID                         `cat /sys/bus/pnp/devices/00:00/id`

  Read assigned resources             `cat /sys/bus/pnp/devices/00:00/resources`

  Check bound driver                  `readlink -f /sys/bus/pnp/devices/00:00/driver`

  Inspect serial ports                `cat /proc/tty/driver/serial`

  Inspect UART-related logs           `dmesg \| grep -iE 'serial\|ttyS\|8250'`

  Watch kernel log                    `sudo dmesg -w`

  Build module                        `make`

  Clean build files                   `make clean`

  Load module                         `sudo insmod yssh_uart16550.ko`

  Remove module                       `sudo rmmod yssh_uart16550`

  Inspect module                      `lsmod \| grep yssh_uart16550`

  Inspect device node                 `ls -l /dev/yssh_uart`

  Unbind stock driver                 `echo 00:00 \| sudo tee /sys/bus/pnp/drivers/serial/unbind`

  Rebind stock driver                 `echo 00:00 \| sudo tee /sys/bus/pnp/drivers/serial/bind`
  -------------------------------------------------------------------------------------------------

------------------------------------------------------------------------

# 19. Concepts learned

By working through this project, we have practised and connected several
Linux and hardware concepts:

-   RS-232 versus TTL UART electrical interfaces.
-   DB9 connector pinout and TX/RX signal direction.
-   MAX3232 level conversion.
-   UART framing and application-level serial protocols.
-   PC firmware hardware discovery through ACPI/PnP.
-   PnP device IDs and resource assignment.
-   I/O port resource reservation.
-   x86 Port I/O using `inb()` and `outb()`.
-   16550A register map and register aliasing.
-   DLAB and baud-rate divisor programming.
-   UART FIFO operation.
-   Linux interrupt registration and ISR design.
-   RX and TX software ring buffers.
-   Wait queues and blocking I/O.
-   Nonblocking I/O and `EAGAIN`.
-   Mutexes and spinlocks.
-   Character-device registration and VFS file operations.
-   `poll()` readiness and its use by `select()` and `epoll()`.
-   ioctl ABI design and userspace/kernel data transfer.
-   PnP probe/remove lifecycle and resource cleanup.
-   The difference between a custom character driver and the Linux
    TTY/serial-core subsystem.

The key lesson is that a userspace application does not need to know how
the UART registers work. The kernel driver provides an abstraction. The
application sees a file descriptor and uses normal file operations to
exchange bytes.

------------------------------------------------------------------------

# 20. References

## Linux kernel documentation

-   [Linux kernel documentation](https://docs.kernel.org/)
-   [Linux device drivers
    documentation](https://docs.kernel.org/driver-api/)
-   [Linux serial driver
    documentation](https://docs.kernel.org/driver-api/serial/)
-   [Linux PnP documentation and interfaces](https://docs.kernel.org/)

## Linux kernel source

-   [8250 serial driver
    source](https://github.com/torvalds/linux/tree/master/drivers/tty/serial/8250)
-   [8250 PnP driver
    source](https://github.com/torvalds/linux/blob/master/drivers/tty/serial/8250/8250_pnp.c)
-   [Linux PnP
    subsystem](https://github.com/torvalds/linux/tree/master/drivers/pnp)

## Hardware references

-   16550A-compatible UART datasheet or technical reference for the
    exact controller used.
-   MAX3232 datasheet for electrical characteristics, supply range,
    charge-pump capacitors and logic-side voltage levels.
-   Dell OptiPlex 7060 service documentation for the physical
    serial-port configuration.

------------------------------------------------------------------------

**Project principle:** Understand the electrical interface, identify the
actual UART controller, discover how Linux represents it, reserve its
resources, configure its registers, handle interrupts, and finally
expose a clean interface to userspace. Each layer has a distinct
responsibility.
