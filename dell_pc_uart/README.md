# Dell PC UART Driver

## Interrupt-Driven 16550A-Compatible UART Character Driver

This directory contains an educational Linux kernel driver for the
onboard 16550A-compatible UART discovered on a Dell OptiPlex 7060
running Ubuntu Linux.

The driver binds to the Plug and Play (PnP) device with ID `PNP0501`,
obtains its I/O-port and IRQ resources, configures the UART, handles
transmit and receive interrupts, and exposes the device as:

``` text
/dev/yssh_uart
```

The implementation is a custom character driver. It provides `open()`,
`release()`, `read()`, `write()`, `poll()` and `ioctl()` operations. It
uses software RX/TX ring buffers, wait queues, mutexes and a spinlock.

This document is intentionally about the **Dell PC UART driver and its
hardware interface only**. It does not document any application-specific
serial command protocol or userspace GUI.

------------------------------------------------------------------------

## Contents

1.  [Project scope](#1-project-scope)
2.  [Hardware connection overview](#2-hardware-connection-overview)
3.  [DB9 connector and RS-232
    pinout](#3-db9-connector-and-rs-232-pinout)
4.  [Why the MAX3232 is necessary](#4-why-the-max3232-is-necessary)
5.  [Electrical connection between the PC and TTL
    UART](#5-electrical-connection-between-the-pc-and-ttl-uart)
6.  [How Linux discovers the UART](#6-how-linux-discovers-the-uart)
7.  [16550A UART architecture](#7-16550a-uart-architecture)
8.  [Driver architecture and data
    flow](#8-driver-architecture-and-data-flow)
9.  [Detailed source-code
    walkthrough](#9-detailed-source-code-walkthrough)
10. [Building the module](#10-building-the-module)
11. [Binding and unbinding the
    driver](#11-binding-and-unbinding-the-driver)
12. [Testing the character device](#12-testing-the-character-device)
13. [Blocking, nonblocking and readiness
    notification](#13-blocking-nonblocking-and-readiness-notification)
14. [ioctl interface](#14-ioctl-interface)
15. [Debugging](#15-debugging)
16. [Restoring the in-tree serial
    driver](#16-restoring-the-in-tree-serial-driver)
17. [Known limitations and next engineering
    steps](#17-known-limitations-and-next-engineering-steps)
18. [Useful commands](#18-useful-commands)
19. [What this project demonstrates](#19-what-this-project-demonstrates)
20. [References](#20-references)

------------------------------------------------------------------------

# 1. Project scope

The objective is to build and understand a Linux kernel character driver
that directly controls a PC's 16550A-compatible UART.

The initial target is:

  -----------------------------------------------------------------------
  Property                            Observed configuration
  ----------------------------------- -----------------------------------
  PC                                  Dell OptiPlex 7060

  Operating system                    Ubuntu Linux

  UART family                         16550A-compatible

  PnP identifier                      `PNP0501`

  PnP device path                     `/sys/bus/pnp/devices/00:00`

  I/O base                            `0x3F8`

  I/O region                          `0x3F8` to `0x3FF`

  Region size                         8 bytes

  IRQ                                 4

  Character device                    `/dev/yssh_uart`

  Initial serial framing              9600 baud, 8 data bits, no parity,
                                      1 stop bit (8N1)

  Driver name                         `yssh_uart16550_irq`

  Module name                         `yssh_uart16550`
  -----------------------------------------------------------------------

The values above describe the tested Dell machine. The driver obtains
the I/O base, region size and IRQ from the PnP subsystem at probe time
rather than relying on those values being identical on every computer.

## 1.1 What the driver does

-   Matches a PnP device with ID `PNP0501`.
-   Obtains the UART's assigned I/O-port range and IRQ.
-   Reserves the I/O-port range.
-   Configures the UART's baud-rate divisor and 8N1 framing.
-   Enables the UART FIFOs.
-   Registers an interrupt handler.
-   Moves received bytes from the UART RX FIFO into a kernel RX ring
    buffer.
-   Moves queued kernel TX bytes into the UART TX FIFO.
-   Exposes a character device at `/dev/yssh_uart`.
-   Supports blocking and nonblocking reads and writes.
-   Supports `poll()`, and therefore readiness notification for
    `select()` and `epoll()`.
-   Supports ioctls for baud-rate configuration, status retrieval and
    FIFO/ring flushing.

## 1.2 What the driver does not do

-   It does not implement a device-specific application protocol.
-   It does not parse or interpret the meaning of transmitted bytes.
-   It does not implement the complete Linux TTY/serial-core interface.
-   It does not use DMA.
-   It does not implement configurable parity, stop bits or data-bit
    width. The framing is fixed at 8N1.
-   It does not implement RTS/CTS hardware flow control.
-   It does not yet provide reference-counted lifetime management for
    open file descriptors.

The driver is a learning implementation. For ordinary serial-port use,
Linux's existing 8250/16550 driver is normally the correct driver to
use.

------------------------------------------------------------------------

# 2. Hardware connection overview

The Dell PC has a DB9 serial connector carrying an **RS-232 electrical
interface**. A typical microcontroller UART header carries **logic-level
UART signals**, often 3.3 V or 5 V.

Although both interfaces transport asynchronous serial data, their
electrical signalling is different. They must not be wired directly
together.

A MAX3232 transceiver is used between them.

``` text
       DELL PC
  16550A-compatible UART
           |
           | internal UART signals
           v
      DB9 RS-232 port
           |
           | RS-232 electrical levels
           v
       MAX3232
   RS-232 transceiver
           |
           | logic-level UART
           v
   TTL UART interface
    (e.g. 3.3 V MCU)
```

The kernel driver controls the PC UART. It does not control the MAX3232
over a separate software interface. The MAX3232 is an electrical
transceiver in the signal path.

## 2.1 Full-duplex signal directions

UART normally uses separate transmit and receive signal wires.

-   TXD is the transmit output of an endpoint.
-   RXD is the receive input of an endpoint.
-   GND is the common signal reference.

The TX output of one endpoint connects to the RX input of the other
endpoint.

``` text
PC DB9 TXD
    |
    v
MAX3232 RS-232 receiver input
    |
    v
MAX3232 logic-level receiver output
    |
    v
External device RXD


External device TXD
    |
    v
MAX3232 logic-level transmitter input
    |
    v
MAX3232 RS-232 transmitter output
    |
    v
PC DB9 RXD

PC signal ground ---------------- External device ground
```

The exact module labels differ between vendors. Some boards label pins
from the perspective of the module, others from the connected
controller's perspective. Confirm the module schematic or the
transceiver pin names instead of assuming that a label such as `TX`
always means PC TX.

------------------------------------------------------------------------

# 3. DB9 connector and RS-232 pinout

The common PC serial connector is a 9-pin D-sub connector, often called
DB9. Its more precise connector designation is DE-9.

A conventional PC serial port is usually configured as DTE (Data
Terminal Equipment). The common DTE pin assignment is:

    Pin Signal   DTE direction   Description
  ----- -------- --------------- ---------------------
      1 DCD      Input           Data Carrier Detect
      2 RXD      Input           Receive Data
      3 TXD      Output          Transmit Data
      4 DTR      Output          Data Terminal Ready
      5 GND      Reference       Signal ground
      6 DSR      Input           Data Set Ready
      7 RTS      Output          Request To Send
      8 CTS      Input           Clear To Send
      9 RI       Input           Ring Indicator

For basic asynchronous data communication, the three primary signals
are:

-   **Pin 3, TXD:** data transmitted by the PC.
-   **Pin 2, RXD:** data received by the PC.
-   **Pin 5, GND:** signal reference.

The other pins are modem-control/status signals. This driver sets the
UART's DTR and RTS outputs in the MCR, but it does not implement RTS/CTS
flow control.

## 3.1 Pin numbering and viewing direction

The connector's pin layout is mirrored depending on whether it is viewed
from the mating face or the solder/wiring side.

Do not determine pin numbers by visual guesswork. Use the pin numbers
moulded into the connector, a verified breakout board, or a reliable
connector drawing that clearly identifies the viewing side.

## 3.2 DTE and DCE wiring

A conventional PC serial port is normally DTE. A modem-style DCE device
often uses a straight-through cable with matching pin numbers.

Connecting two DTE devices may require TXD and RXD to cross, as in a
null-modem cable.

Therefore, do not assume that every DB9 cable is wired the same way.
Confirm continuity and the actual cable type before troubleshooting the
driver.

## 3.3 DB9 does not mean TTL UART

The DB9 connector is a physical connector and pin assignment. The
electrical interface on a PC serial port is RS-232.

RS-232 uses bipolar voltage levels and inverted logic compared with the
common logic-level UART interface on microcontrollers. The voltage can
extend below ground and above the logic supply voltage.

A microcontroller's RX pin is not designed to tolerate the PC's RS-232
signal levels.

------------------------------------------------------------------------

# 4. Why the MAX3232 is necessary

## 4.1 RS-232 and logic-level UART are different electrical standards

Both interfaces represent asynchronous serial data, but they do so using
different electrical voltage levels and polarity.

  -----------------------------------------------------------------------
  Property                RS-232 interface        Logic-level UART
  ----------------------- ----------------------- -----------------------
  Typical connector       DB9                     Header or PCB pins

  Signal voltage          Bipolar RS-232 levels   Logic levels referenced
                                                  to ground

  Logic polarity          Inverted relative to    Ordinary UART logic
                          ordinary UART logic     

  Typical logic supply    Not a TTL logic         Often 3.3 V or 5 V
                          interface               

  Direct MCU connection   Unsafe                  Intended for MCU UART
                                                  pins
  -----------------------------------------------------------------------

A PC RS-232 output may swing to positive and negative voltages. A
microcontroller input is designed for a limited range around its ground
reference. Direct connection can exceed the MCU pin's absolute maximum
ratings and damage the device.

## 4.2 What the MAX3232 does

The MAX3232 is an RS-232 transceiver. It performs the electrical
conversion in both directions:

1.  RS-232 receive signal to logic-level UART output.
2.  Logic-level UART input to RS-232 transmit signal.

The MAX3232 uses an internal charge pump and external capacitors to
generate the voltage levels needed for RS-232 from a low-voltage supply.

The transceiver also performs the required signal-polarity conversion.

## 4.3 Internal signal paths

The conventional MAX3232 channel names are:

-   `R1IN`: RS-232 receiver input.
-   `R1OUT`: logic-level receiver output.
-   `T1IN`: logic-level transmitter input.
-   `T1OUT`: RS-232 transmitter output.

The PC-to-external-device direction is:

``` text
PC DB9 TXD
    |
    v
R1IN  [MAX3232]
    |
    v
R1OUT
    |
    v
External UART RXD
```

The external-device-to-PC direction is:

``` text
External UART TXD
    |
    v
T1IN  [MAX3232]
    |
    v
T1OUT
    |
    v
PC DB9 RXD
```

The `R` path receives RS-232 and outputs logic-level data. The `T` path
accepts logic-level data and outputs RS-232.

## 4.4 Supply voltage and logic-side compatibility

The MAX3232 family is designed for low-voltage operation, commonly
including 3.3 V supplies. However, breakout modules can differ in their
regulator, routing and pinout.

Before connecting a module to a microcontroller:

-   Check the exact module's supply-voltage requirements.
-   Check its logic-side output voltage.
-   Confirm that the connected UART input is 3.3 V tolerant or 5 V
    tolerant as appropriate.
-   Check whether the module requires external charge-pump capacitors or
    already has them fitted.
-   Connect the signal grounds.

Do not assume that every board sold as a MAX3232 module has the same
pinout or power arrangement.

## 4.5 Why a simple voltage divider is not a substitute

A resistor divider only scales voltage. It does not provide the complete
RS-232-to-UART conversion, including the required polarity inversion and
proper RS-232 receiver/transmitter behaviour.

Use a suitable RS-232 transceiver such as the MAX3232 rather than
attempting to connect the interfaces with only resistors.

------------------------------------------------------------------------

# 5. Electrical connection between the PC and TTL UART

For a standard PC DTE DB9 port and a MAX3232 module, the signal path is:

  --------------------------------------------------------------------------
                 PC DB9 Signal           MAX3232 side       External logic
                                                            UART
  --------------------- ---------------- ------------------ ----------------
                      3 PC TXD output    RS-232 receiver    Receiver output
                                         input (`R1IN`)     (`R1OUT`) to RXD

                      2 PC RXD input     RS-232 transmitter TXD to
                                         output (`T1OUT`)   transmitter
                                                            input (`T1IN`)

                      5 Signal ground    Ground/reference   Common logic
                                                            ground
  --------------------------------------------------------------------------

A simplified wiring diagram:

``` text
                 DELL PC
              DB9 RS-232 port
             +----------------+
 Pin 3 TXD --|----------------|----> MAX3232 R1IN
 Pin 2 RXD --|----------------|<---- MAX3232 T1OUT
 Pin 5 GND --|----------------|----- MAX3232 GND
             +----------------+

                 MAX3232
          +----------------------+
          | R1IN  -> R1OUT       |----> External device RXD
          | T1IN  <- T1OUT       |<---- External device TXD
          | GND                  |----- Common GND
          | VCC                  |----- Correct supply
          +----------------------+
```

The diagram describes the transceiver signal directions. Follow the
actual breakout-board labels and schematic when wiring a particular
module.

## 5.1 Before powering the circuit

1.  Identify the DB9 connector's pin numbering.
2.  Verify whether the cable is straight-through or null-modem.
3.  Identify the MAX3232 module's RS-232 and logic-side pins.
4.  Confirm the module supply voltage.
5.  Confirm the external UART's logic voltage.
6.  Connect TX and RX in opposite directions.
7.  Connect signal ground.
8.  Inspect for shorts and reversed supply connections.
9.  If available, use a multimeter and oscilloscope to verify the levels
    before connecting sensitive logic inputs.

**Never connect DB9 RS-232 TXD or RXD directly to a 3.3 V or 5 V
microcontroller UART pin.**

------------------------------------------------------------------------

# 6. How Linux discovers the UART

Before accessing hardware registers, a driver must know which device it
is controlling and which resources belong to it.

On the Dell PC, firmware describes the onboard serial hardware. Linux's
ACPI and Plug and Play infrastructure exposes the device and its
assigned resources.

This discovery mechanism is different from the Raspberry Pi PL011 path,
which commonly uses Device Tree and MMIO.

## 6.1 PnP device identification

List PnP devices:

``` bash
ls /sys/bus/pnp/devices/
```

The tested Dell system exposed:

``` text
00:00
```

Inspect the PnP identifier:

``` bash
cat /sys/bus/pnp/devices/00:00/id
```

Observed ID:

``` text
PNP0501
```

`PNP0501` identifies a 16550A-compatible serial-port device.

Our driver declares this ID in its PnP ID table. The PnP core uses the
table to determine whether the driver can manage the device.

## 6.2 Inspect assigned resources

``` bash
cat /sys/bus/pnp/devices/00:00/resources
```

The tested device reported resources equivalent to:

``` text
state = active
io 0x3f8-0x3ff
irq 4
dma disabled
```

Interpretation:

  -----------------------------------------------------------------------
  Resource                            Meaning
  ----------------------------------- -----------------------------------
  Active                              The firmware-described PnP device
                                      is active

  I/O `0x3F8-0x3FF`                   Eight consecutive I/O-port
                                      addresses are assigned

  IRQ 4                               Interrupt line 4 is assigned

  DMA disabled                        No DMA resource is assigned to this
                                      PnP device
  -----------------------------------------------------------------------

The driver reads these values from the PnP core during `probe()`. It
does not need to hardcode the Dell machine's I/O base and IRQ in the
probe function.

## 6.3 Confirm the UART type

``` bash
cat /proc/tty/driver/serial
```

The tested port was reported as a 16550A-compatible UART at I/O address
`0x3F8`, IRQ 4.

Kernel logs can also help:

``` bash
dmesg | grep -iE 'serial|ttyS|8250'
```

The in-tree Linux 8250/16550 driver initially managed the device.

## 6.4 Existing Linux serial driver

Linux already contains a mature driver for 8250/16550-compatible UARTs.
On the tested system, the relevant driver was built into the kernel:

``` text
CONFIG_SERIAL_8250=y
```

The custom driver experiment temporarily unbinds the in-tree PnP serial
driver from this device and binds the custom PnP driver instead.

This is done to learn hardware and driver internals. It is not normally
necessary for applications to replace the standard Linux serial driver.

------------------------------------------------------------------------

# 7. 16550A UART architecture

## 7.1 What the UART hardware does

A UART (Universal Asynchronous Receiver/Transmitter) converts bytes
between the CPU's parallel data representation and serial data on
TXD/RXD.

For transmission:

1.  Software writes a byte to the UART transmit register/FIFO.
2.  The UART adds the start bit, data bits, optional parity and stop
    bit.
3.  The UART shifts the frame out on TXD at the configured baud rate.

For reception:

1.  Serial bits arrive on RXD.
2.  The UART detects the start bit and samples the frame.
3.  It reconstructs the byte and checks the configured framing.
4.  The byte is placed in the receiver FIFO.
5.  Software reads the byte from the receiver buffer register.

The CPU does not need to generate every serial bit itself.

## 7.2 Port I/O on x86

The Dell UART uses **I/O-port-mapped registers**, also called Port I/O.

Its register range is:

``` text
Base: 0x3F8

Offset 0: 0x3F8
Offset 1: 0x3F9
Offset 2: 0x3FA
Offset 3: 0x3FB
Offset 4: 0x3FC
Offset 5: 0x3FD
Offset 6: 0x3FE
Offset 7: 0x3FF
```

These are I/O port addresses, not ordinary RAM addresses.

On x86, the CPU provides dedicated I/O instructions. Linux exposes the
relevant operations through:

``` c
inb(port);
outb(value, port);
```

-   `inb()` reads one byte from an I/O port.
-   `outb()` writes one byte to an I/O port.

The driver wraps these operations in `uart_read_reg()` and
`uart_write_reg()`.

This differs from memory-mapped I/O (MMIO), where device registers are
mapped into the CPU's physical memory address space and accessed through
the kernel's MMIO APIs.

## 7.3 Register map

A conventional 16550A-compatible UART exposes eight register offsets.
Some offsets are aliased: their meaning depends on whether the operation
is a read or write and whether DLAB is set in LCR.

  ------------------------------------------------------------------------
                 Offset DLAB = 0 read    DLAB = 0 write   DLAB = 1
  --------------------- ---------------- ---------------- ----------------
                      0 RBR: Receiver    THR: Transmitter DLL: Divisor
                        Buffer Register  Holding Register Latch Low

                      1 IER: Interrupt   IER: Interrupt   DLM: Divisor
                        Enable Register  Enable Register  Latch High

                      2 IIR: Interrupt   FCR: FIFO        Same offset
                        Identification   Control Register 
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

The source defines the register offsets:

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

For example, reading LSR accesses:

``` text
iobase + UART_LSR
0x3F8 + 5
0x3FD
```

## 7.4 Important registers

### RBR and THR

-   RBR is read to retrieve a received byte.
-   THR is written to queue a byte for transmission.

They share offset 0 when DLAB is clear.

### IER: Interrupt Enable Register

The driver uses these interrupt-enable bits:

    Bit Name   Meaning
  ----- ------ ------------------------------------
      0 RDI    Received Data Available
      1 THRI   Transmitter Holding Register Empty
      2 RLSI   Receiver Line Status
      3 MSI    Modem Status

The driver initially enables RDI and RLSI. It enables THRI when software
has data waiting in the TX ring.

### IIR: Interrupt Identification Register

IIR tells software which interrupt cause is pending. The driver reads it
in a loop because multiple causes may be pending and the UART reports
them according to priority.

The implementation handles:

-   Received Data Available.
-   Receiver FIFO timeout.
-   Receiver Line Status.
-   Transmitter Holding Register Empty.
-   Modem Status.

### FCR: FIFO Control Register

FCR controls the UART's hardware FIFOs.

The driver enables the FIFO and clears RX and TX FIFO contents during
hardware initialization. Its trigger-level bits are left at `00`,
corresponding to a one-byte receive trigger on a conventional 16550A.

### LCR: Line Control Register

LCR configures framing and contains DLAB.

The driver defines:

``` c
#define UART_LCR_DLAB 0x80
#define UART_LCR_8N1  0x03
```

`0x03` selects 8 data bits, no parity and one stop bit. DLAB changes the
meaning of register offsets 0 and 1 so the baud divisor can be accessed.

### MCR: Modem Control Register

The driver sets DTR, RTS and OUT2:

``` c
UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT2
```

OUT2 is important on conventional PC UART implementations because it
gates the UART interrupt output toward the interrupt controller. During
our hardware bring-up, setting OUT2 was necessary for the expected
interrupt delivery.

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

The driver uses DR to determine whether received data can be read. It
records line errors and checks THRE in the transmit ISR.

THRE and TEMT must not be confused:

-   THRE means the holding register or FIFO can accept more data.
-   TEMT means both the holding register/FIFO and the transmit shift
    register are empty.

Therefore, THRE does not prove that the final bit has physically left
the UART TX pin.

## 7.5 Baud-rate divisor and DLAB

The source assumes a 1.8432 MHz UART input clock.

The standard divisor relationship for a conventional 16550 UART is:

``` text
baud = UART input clock / (16 * divisor)
```

With a 1.8432 MHz input clock:

``` text
baud = 1,843,200 / (16 * divisor)
     = 115,200 / divisor
```

For 9600 baud:

``` text
divisor = 115200 / 9600
        = 12
```

The divisor is 16 bits and is split into two registers:

-   DLL stores the low 8 bits.
-   DLM stores the high 8 bits.

To access DLL and DLM, software sets DLAB (bit 7 of LCR). While DLAB is
set, offsets 0 and 1 no longer refer to RBR/THR and IER. They refer to
DLL and DLM.

This register aliasing is why changing the divisor must be done
carefully. The driver disables UART interrupt sources and holds its
spinlock while changing the register bank.

**Hardware assumption:** The divisor formula depends on the actual UART
input clock. The observed successful 9600-baud operation using divisor
12 supports the assumed clock on the tested machine. Another PC or UART
may use a different clock.

------------------------------------------------------------------------

# 8. Driver architecture and data flow

The driver separates the interrupt-facing hardware path from the
userspace-facing file operations.

## 8.1 Main components

-   PnP matching and device discovery.
-   I/O-port resource reservation.
-   UART register access helpers.
-   Hardware initialization.
-   Linux IRQ registration.
-   Interrupt service routine.
-   RX and TX software ring buffers.
-   Blocking and nonblocking file operations.
-   Wait queues.
-   Mutexes and spinlock.
-   `poll()` readiness reporting.
-   ioctl control interface.
-   Character-device registration and removal.

## 8.2 Transmit path

``` text
Userspace write()
       |
       v
copy_from_user()
       |
       v
Kernel TX ring buffer (4096 bytes)
       |
       v
Enable THRE interrupt in IER
       |
       v
UART raises interrupt when it can accept data
       |
       v
yssh_uart_isr()
       |
       v
Remove bytes from TX ring
       |
       v
Write bytes to UART THR/FIFO
       |
       v
UART hardware shifts serial bits onto TXD
```

`write()` does not manually toggle the TX pin. It queues bytes in kernel
memory. The ISR transfers queued bytes to the UART when the hardware can
accept them.

When the software TX ring becomes empty, the ISR disables THRE
interrupts. Otherwise, the UART could keep interrupting when there is no
data to send.

## 8.3 Receive path

``` text
Serial bits arrive on RXD
       |
       v
UART reconstructs bytes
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
Read bytes from RBR
       |
       v
Kernel RX ring buffer (4096 bytes)
       |
       v
Wake processes waiting on rx_wait
       |
       v
Userspace read()
       |
       v
copy_to_user()
```

The ISR moves bytes out of the hardware FIFO and into the kernel RX
ring. A userspace reader later consumes those bytes.

## 8.4 Why software ring buffers?

The hardware FIFO is small. Userspace may not run immediately after data
arrives because the process can be descheduled.

The software ring buffers provide temporary storage between the UART
interrupt handler and userspace.

The source defines:

``` c
#define UART_BUF_SIZE 4096
#define UART_BUF_MASK (UART_BUF_SIZE - 1)
```

Since 4096 is a power of two, the ring index can wrap using:

``` c
index = (index + 1) & UART_BUF_MASK;
```

This avoids a modulo operation and keeps the index within the ring.

The ring uses:

-   `head`: where the next byte is inserted.
-   `tail`: where the next byte is removed.
-   `count`: number of occupied entries.

## 8.5 Why spinlocks and mutexes are both needed

The ISR and process context access some of the same data. However, an
ISR cannot sleep.

### Spinlock

`uart->lock` protects short critical sections shared between process
context and interrupt context, including:

-   RX ring indices and count.
-   TX ring indices and count.
-   IER shadow.
-   Related register operations.
-   Shared status fields.

The driver uses `spin_lock_irqsave()` in process context so a local
interrupt cannot interrupt the current CPU while it holds the lock and
then deadlock trying to acquire the same lock.

Do not sleep, allocate with a sleeping allocation flag, or access
userspace memory while holding a spinlock.

### Mutexes

The driver uses two mutexes:

-   `read_mutex` serializes readers.
-   `write_mutex` serializes writers.

Read and write paths can sleep while waiting for data or queue space.
Mutexes are suitable for these process-context operations.

## 8.6 Wait queues

The driver uses:

-   `rx_wait`: readers sleep here until RX data arrives or the device is
    removed.
-   `tx_wait`: writers sleep here until TX ring space becomes available
    or the device is removed.

Wait queues avoid busy polling. The process sleeps until the condition
becomes true or a signal interrupts the wait.

------------------------------------------------------------------------

# 9. Detailed source-code walkthrough

This section follows the uploaded source `yssh_uart16550(6).c`, version
1.2. It explains each function and the important statements in the order
they appear.

## 9.1 Header files

The source includes the following kernel headers:

  -----------------------------------------------------------------------
  Header                              Why it is needed
  ----------------------------------- -----------------------------------
  `linux/module.h`                    Module metadata and module
                                      infrastructure

  `linux/kernel.h`                    Common kernel definitions and
                                      helpers

  `linux/init.h`                      `__init`, `__exit`, module
                                      init/exit support

  `linux/pnp.h`                       PnP driver registration and
                                      resource access

  `linux/ioport.h`                    I/O-port resource reservation

  `linux/io.h`                        Port I/O access functions such as
                                      `inb()` and `outb()`

  `linux/interrupt.h`                 IRQ registration and ISR types

  `linux/fs.h`                        File operations and VFS structures

  `linux/cdev.h`                      Character-device interface

  `linux/device.h`                    Device class and device creation

  `linux/uaccess.h`                   `copy_to_user()` and
                                      `copy_from_user()`

  `linux/slab.h`                      `kmalloc()`, `kzalloc()` and
                                      `kfree()`

  `linux/mutex.h`                     Mutex synchronization

  `linux/spinlock.h`                  Spinlock synchronization

  `linux/wait.h`                      Wait queues

  `linux/poll.h`                      Poll/select/epoll readiness support

  `linux/sched/signal.h`              Scheduler/signal-related interfaces
                                      used by wait operations

  `linux/errno.h`                     Kernel error values such as
                                      `-EAGAIN` and `-ENODEV`

  `linux/ioctl.h`                     ioctl command construction macros

  `linux/compat.h`                    Compatibility helper for ioctl
                                      pointer handling
  -----------------------------------------------------------------------

The includes are not arbitrary. They correspond to the kernel subsystems
used by the driver.

## 9.2 Driver and device names

``` c
#define DRIVER_NAME "yssh_uart16550_irq"
#define DEVICE_NAME "yssh_uart"
```

`DRIVER_NAME` is the name registered with the PnP subsystem and used for
resource ownership/logging.

`DEVICE_NAME` is the character-device name. The device creation path
makes it available as `/dev/yssh_uart` on a system using devtmpfs/udev.

The kernel driver name and the userspace device-node name serve
different purposes.

## 9.3 Baud and buffer constants

``` c
#define UART_BASE_BAUD 115200
#define UART_BAUD_RATE 9600
#define UART_DIVISOR (UART_BASE_BAUD / UART_BAUD_RATE)
```

The source assumes a 1.8432 MHz UART clock. For a conventional 16550
divisor formula, this produces an effective base of 115200.

`UART_BAUD_RATE` is the initial rate. The divisor evaluates to 12.

``` c
#define UART_BUF_SIZE 4096
#define UART_BUF_MASK (UART_BUF_SIZE - 1)
```

Each software ring has 4096 entries. The mask is used for efficient
wraparound. This technique requires a power-of-two buffer size.

``` c
#define UART_ISR_LIMIT 64
```

The ISR processes at most 64 interrupt causes per invocation. This
prevents an unbounded loop inside interrupt context if the hardware
continuously reports a pending condition.

## 9.4 ioctl definitions and status structure

``` c
#define YSSH_UART_IOC_MAGIC 'Y'
#define YSSH_UART_SET_BAUD _IOW(YSSH_UART_IOC_MAGIC, 1, __u32)
#define YSSH_UART_GET_BAUD _IOR(YSSH_UART_IOC_MAGIC, 2, __u32)
```

The ioctl magic value identifies this driver's command family.

-   `_IOW` describes a command where userspace passes data into the
    kernel.
-   `_IOR` describes a command where the kernel returns data to
    userspace.
-   `__u32` fixes the payload width at 32 bits.

The status structure is:

``` c
struct yssh_uart_status {
    __u32 baud_rate;
    __u32 rx_overruns;
    __u32 line_errors;
    __u32 rx_pending;
    __u32 tx_pending;
    __u32 flags;
};
```

Each field has a specific meaning:

-   `baud_rate`: rate stored in the driver state.
-   `rx_overruns`: number of times the software RX ring was full when a
    byte was received.
-   `line_errors`: count of observed UART line-error conditions.
-   `rx_pending`: bytes currently waiting in the software RX ring.
-   `tx_pending`: bytes currently waiting in the software TX ring.
-   `flags`: status flags, including the dead-device flag.

The remaining ioctl definitions assign command numbers for status
retrieval and RX/TX flushing.

## 9.5 UART register and bit definitions

The `#define` statements from the register map section assign
human-readable names to hardware register offsets and bit masks.

For example:

``` c
#define UART_LSR_DR   0x01
#define UART_LSR_THRE 0x20
#define UART_LSR_TEMT 0x40
```

These are bit masks, not register addresses. The driver reads LSR and
uses bitwise AND to test whether a bit is set.

For example:

``` c
if (lsr & UART_LSR_DR)
```

means "is the Data Ready bit set?"

Likewise:

``` c
if (lsr & UART_LSR_THRE)
```

tests whether the transmitter holding register is empty and can accept
more data.

The source also defines the IER and IIR interrupt causes, LCR DLAB and
8N1 values, FCR FIFO controls, and MCR DTR/RTS/OUT2 bits.

## 9.6 `struct yssh_uart`

This structure represents one instance of the UART device.

  -----------------------------------------------------------------------
  Member                              Purpose
  ----------------------------------- -----------------------------------
  `iobase`                            First I/O-port address assigned to
                                      the UART

  `iosize`                            Number of I/O ports in its resource
                                      range

  `irq`                               Linux IRQ assigned to the device

  `baud_rate`                         Software's current baud-rate value

  `pdev`                              Associated PnP device

  `devt`                              Character-device number
                                      (major/minor)

  `cdev`                              Character-device object registered
                                      with the VFS

  `class`                             Device class

  `chardev`                           Device object used to create the
                                      device node

  `lock`                              Spinlock protecting shared state

  `ier_shadow`                        Software copy of the IER register
                                      value

  `rx_buf`                            RX software ring

  `rx_head` / `rx_tail` / `rx_count`  RX ring insertion/removal indices
                                      and occupancy

  `tx_buf`                            TX software ring

  `tx_head` / `tx_tail` / `tx_count`  TX ring insertion/removal indices
                                      and occupancy

  `rx_wait` / `tx_wait`               Wait queues for readers and writers

  `read_mutex`                        Serializes concurrent readers

  `write_mutex`                       Serializes concurrent writers

  `dead`                              Indicates that the device is being
                                      removed

  `rx_overruns`                       RX software-ring overflow counter

  `line_errors`                       UART line-error counter
  -----------------------------------------------------------------------

The structure is allocated in `probe()` and released in `remove()`.

The ring arrays are part of the structure, so they are allocated
together with the device object.

## 9.7 PnP ID table: `yssh_uart_ids`

``` c
static const struct pnp_device_id yssh_uart_ids[] = {
    { .id = "PNP0501" },
    { }
};
MODULE_DEVICE_TABLE(pnp, yssh_uart_ids);
```

The PnP core compares a device's ID against this table.

When it finds a match, the PnP framework can bind the device to this
driver and invoke `probe()`.

The final empty entry terminates the table. `MODULE_DEVICE_TABLE()`
exports the match information for module tooling.

## 9.8 `uart_write_reg()`

``` c
static inline void uart_write_reg(struct yssh_uart *uart,
                                  unsigned int reg, u8 value)
{
    outb(value, uart->iobase + reg);
}
```

This helper writes one byte to a UART register.

-   `uart->iobase` is the starting I/O-port address.
-   `reg` is the register offset.
-   `value` is the byte to write.
-   `outb()` performs the actual x86 Port I/O write.

For example, writing to LCR uses offset 3. With base `0x3F8`, the target
I/O port is `0x3FB`.

The helper keeps direct hardware access in one place.

## 9.9 `uart_read_reg()`

``` c
static inline u8 uart_read_reg(struct yssh_uart *uart, unsigned int reg)
{
    return inb(uart->iobase + reg);
}
```

This helper reads one byte from a UART register.

It adds the register offset to the base I/O address and calls `inb()`.

For example, reading LSR accesses `0x3F8 + 5`, which is `0x3FD` on the
tested system.

## 9.10 `yssh_set_ier_locked()`

``` c
static void yssh_set_ier_locked(struct yssh_uart *uart, u8 value)
{
    uart->ier_shadow = value;
    uart_write_reg(uart, UART_IER, value);
}
```

The caller must already hold `uart->lock`.

The function updates two things:

1.  The software shadow copy `ier_shadow`.
2.  The physical UART IER register.

The shadow is important because different parts of the driver enable or
disable individual interrupt sources. Updating the shadow first allows
the driver to preserve the other enabled bits when changing one
interrupt source.

For example, the TX path can enable THRI without accidentally disabling
RDI and RLSI.

## 9.11 `rx_push_locked()`

This function inserts one received byte into the software RX ring.

``` c
if (uart->rx_count == UART_BUF_SIZE) {
    uart->rx_overruns++;
    return false;
}
```

If the ring is full, the byte cannot be stored. The function increments
the overrun counter and reports failure.

Otherwise:

``` c
uart->rx_buf[uart->rx_head] = ch;
uart->rx_head = (uart->rx_head + 1) & UART_BUF_MASK;
uart->rx_count++;
```

-   Store the byte at the current head.
-   Advance the head, wrapping it around using the mask.
-   Increment the number of occupied entries.

The function returns true when the byte was inserted.

The caller must hold the spinlock because the ISR and userspace read
path share the ring state.

## 9.12 `tx_pop_locked()`

This function removes the oldest byte from the TX ring.

``` c
if (!uart->tx_count)
    return false;
```

If no bytes are queued, it reports that there is nothing to remove.

Otherwise:

``` c
*ch = uart->tx_buf[uart->tx_tail];
uart->tx_tail = (uart->tx_tail + 1) & UART_BUF_MASK;
uart->tx_count--;
```

-   Copy the oldest queued byte to the caller's output variable.
-   Advance the tail with wraparound.
-   Decrement the queue occupancy.

It returns true when a byte was successfully removed.

The caller must hold the spinlock.

## 9.13 `yssh_rx_drain_locked()`

This function transfers received bytes from the UART hardware FIFO into
the software RX ring.

It is called from the ISR while `uart->lock` is held.

``` c
bool received = false;
unsigned int budget = 256;
```

`received` records whether any byte was successfully placed in the
software ring. `budget` limits the number of iterations so the ISR
cannot loop indefinitely.

Inside the loop:

``` c
u8 lsr = uart_read_reg(uart, UART_LSR);
```

Read LSR to inspect current receiver status.

``` c
if (lsr & UART_LSR_ERR)
    uart->line_errors++;
```

If any defined line-error bit is present, increment the driver's
line-error counter.

``` c
if (!(lsr & UART_LSR_DR))
    break;
```

If Data Ready is clear, there is no byte available in the receiver FIFO,
so stop draining.

``` c
if (rx_push_locked(uart, uart_read_reg(uart, UART_RBR)))
    received = true;
```

Read RBR to remove the next byte from the hardware FIFO, then push it
into the software RX ring.

The function returns true if at least one byte was successfully queued
for userspace.

## 9.14 `yssh_uart_isr()`: interrupt service routine

This is the Linux interrupt handler registered for the UART.

Its job is to determine why the UART interrupted the CPU and service
that condition.

The function receives:

-   `irq`: the Linux IRQ number.
-   `dev_id`: the pointer supplied to `request_irq()`, which is our
    `struct yssh_uart`.

``` c
struct yssh_uart *uart = dev_id;
```

Recover the device state from the IRQ callback's private pointer.

The local flags and booleans track lock state and whether the handler
serviced an interrupt or needs to wake readers/writers.

### Bounded interrupt loop

``` c
for (loops = 0; loops < UART_ISR_LIMIT; loops++)
```

The UART can report more than one pending interrupt cause. The handler
reads IIR repeatedly, but limits the number of passes.

### Read IIR under the spinlock

``` c
spin_lock_irqsave(&uart->lock, flags);
iir = uart_read_reg(uart, UART_IIR);
```

The lock protects shared state and prevents the ISR from racing with
process-context changes to the UART's interrupt configuration.

### Check whether an interrupt is pending

``` c
if (iir & UART_IIR_NO_INT)
```

In the standard 16550 IIR format, bit 0 set means no interrupt is
pending. The handler unlocks and exits the loop.

### Extract the cause

``` c
cause = iir & UART_IIR_ID;
```

Mask out the interrupt-identification bits and use a `switch` to select
the service routine.

### Received Data Available and timeout

``` c
case UART_IIR_RDI:
case UART_IIR_TIMEOUT:
    if (yssh_rx_drain_locked(uart))
        wake_rx = true;
    break;
```

Drain available bytes from the hardware RX FIFO. If bytes reached the
software RX ring, set `wake_rx`. The handler wakes waiting readers after
releasing the spinlock.

The timeout interrupt is important for FIFO operation: it can indicate
that bytes have arrived but the configured FIFO trigger level has not
been reached.

### Receiver Line Status

``` c
case UART_IIR_RLSI:
```

Read LSR to inspect the receiver's line status. The code increments
`line_errors` if error bits are present.

If Data Ready is also set, it drains received bytes. This prevents valid
data associated with an error condition from remaining stuck in the
hardware FIFO.

### Transmitter Holding Register Empty

``` c
case UART_IIR_THRI:
```

THRE means the UART can accept more transmit data.

The handler reads LSR and, while THRE is set and the software TX ring is
nonempty:

1.  Pops one byte from the TX ring.
2.  Writes it to THR.
3.  Marks that writers may need waking.
4.  Reads LSR again to see whether the UART can accept another byte.

The hardware FIFO may accept multiple bytes during one interrupt,
depending on its status.

When the software TX ring becomes empty:

``` c
yssh_set_ier_locked(
    uart, uart->ier_shadow & ~UART_IER_THRI);
```

Disable THRE interrupts. If this were not done, the UART could continue
interrupting whenever its transmitter is empty even though the driver
has no more bytes to send.

### Modem Status

``` c
case UART_IIR_MSI:
    uart_read_reg(uart, UART_MSR);
    break;
```

Reading MSR clears the modem-status delta bits on the conventional 16550
register model. The driver does not otherwise use modem-control status
in this implementation.

### Unknown interrupt cause

The default branch reads LSR and returns to the IIR loop. This attempts
to make progress and determine whether another interrupt cause remains.

### Release lock and wake wait queues

``` c
spin_unlock_irqrestore(&uart->lock, flags);
```

The handler releases the spinlock before calling the wake-up functions.

``` c
if (wake_rx)
    wake_up_interruptible(&uart->rx_wait);
if (wake_tx)
    wake_up_interruptible(&uart->tx_wait);
```

Wake processes sleeping for receive data or transmit queue space.

The flags are reset before the next loop iteration.

### Return value

``` c
return handled ? IRQ_HANDLED : IRQ_NONE;
```

The driver requests the IRQ exclusively, without `IRQF_SHARED`. It
returns `IRQ_HANDLED` if it serviced a UART interrupt cause and
`IRQ_NONE` if the UART reported no pending interrupt.

## 9.15 `yssh_uart_hw_init()`

This function configures the physical UART before UART interrupt sources
are enabled.

### Clear DLAB and disable UART interrupts

``` c
uart_write_reg(uart, UART_LCR, 0x00);
uart_write_reg(uart, UART_IER, 0x00);
uart->ier_shadow = 0;
```

The first write clears DLAB so offset 1 refers to IER rather than DLM.
The second disables all UART interrupt sources. The shadow is updated to
match.

### Program the divisor

``` c
uart_write_reg(uart, UART_LCR, UART_LCR_DLAB);
uart_write_reg(uart, UART_DLL, UART_DIVISOR & 0xff);
uart_write_reg(uart, UART_DLM, (UART_DIVISOR >> 8) & 0xff);
```

Set DLAB, then write the low and high divisor bytes.

For the initial 9600-baud setting, the divisor is 12. DLL receives the
low byte and DLM receives the high byte.

### Configure 8N1

``` c
uart_write_reg(uart, UART_LCR, UART_LCR_8N1);
```

Writing `0x03` clears DLAB and selects 8 data bits, no parity and one
stop bit.

### Enable and clear FIFOs

``` c
uart_write_reg(uart, UART_FCR,
               UART_FCR_ENABLE |
               UART_FCR_CLEAR_RX |
               UART_FCR_CLEAR_TX);
```

Enable the hardware FIFOs and clear stale RX and TX FIFO contents.

The trigger-level bits remain zero, corresponding to a one-byte RX
trigger on a conventional 16550A.

### Configure modem control and OUT2

``` c
uart_write_reg(uart, UART_MCR,
               UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT2);
```

Assert DTR and RTS and set OUT2. On conventional PC UART hardware, OUT2
gates the UART interrupt output toward the interrupt controller. This
was a significant hardware bring-up discovery during testing.

### Clear stale status

``` c
uart_read_reg(uart, UART_LSR);
uart_read_reg(uart, UART_MSR);
while (uart_read_reg(uart, UART_LSR) & UART_LSR_DR)
    uart_read_reg(uart, UART_RBR);
```

Read status registers to clear stale conditions and drain any previously
received data before normal interrupt handling begins.

## 9.16 `yssh_uart_enable_rx_irqs()`

This function enables receive-side interrupts after the Linux IRQ
handler has been registered.

``` c
spin_lock_irqsave(&uart->lock, flags);
yssh_set_ier_locked(uart, UART_IER_RDI | UART_IER_RLSI);
spin_unlock_irqrestore(&uart->lock, flags);
```

It takes the spinlock and enables:

-   Received Data Available.
-   Receiver Line Status.

The TX-empty interrupt is not enabled here. It is enabled on demand when
a process queues transmit data.

This ordering matters: the UART must not generate enabled interrupt
sources before the driver has successfully registered the ISR.

## 9.17 `yssh_uart_open()`

Called when a userspace process opens `/dev/yssh_uart`.

``` c
uart = container_of(inode->i_cdev, struct yssh_uart, cdev);
```

The VFS gives the driver the embedded `cdev` pointer. `container_of()`
recovers the containing `struct yssh_uart`.

``` c
if (READ_ONCE(uart->dead))
    return -ENODEV;
```

Reject the open if the device has already been marked as removed.

``` c
file->private_data = uart;
```

Store the device pointer in the open file's private data. The driver's
later `read()`, `write()`, `poll()` and `ioctl()` operations retrieve it
from there.

**Lifetime warning:** This implementation does not increment a reference
count for the device object. The source explicitly requires userspace to
close the device before unbinding or removing the driver.

## 9.18 `yssh_uart_release()`

Called when a process closes the file descriptor.

The current implementation has no per-open allocation to release, so it
returns zero.

In a future reference-counted design, this is a natural place to drop
the open-file reference.

## 9.19 `yssh_uart_read()`

Implements the VFS `read()` operation.

### Get the device state and local variables

``` c
struct yssh_uart *uart = file->private_data;
```

Recover the device object saved by `open()`.

The function also declares a temporary kernel buffer, the requested byte
count, a copied-byte counter, lock flags and a return value.

### Handle zero-length reads

``` c
if (!count)
    return 0;
```

A zero-length read returns immediately.

### Limit and allocate the temporary buffer

``` c
want = min_t(size_t, count, PAGE_SIZE);
tmp = kmalloc(want, GFP_KERNEL);
```

The read is limited to at most one page per call. `kmalloc()` allocates
kernel memory that can safely be used as the destination for bytes
removed from the ring.

If allocation fails, the function returns `-ENOMEM`.

### Serialize readers

``` c
ret = mutex_lock_interruptible(&uart->read_mutex);
```

Only one reader at a time can consume the RX ring. The interruptible
form allows a pending signal to interrupt the wait for the mutex.

### Wait for receive data

``` c
while (!READ_ONCE(uart->rx_count) && !READ_ONCE(uart->dead))
```

If the ring is empty and the device is alive, the read cannot yet return
data.

For a nonblocking file:

``` c
if (file->f_flags & O_NONBLOCK)
    return -EAGAIN;
```

The function follows its cleanup path and returns `-EAGAIN` rather than
sleeping.

For a blocking file:

``` c
wait_event_interruptible(
    uart->rx_wait,
    READ_ONCE(uart->rx_count) || READ_ONCE(uart->dead));
```

The process sleeps until data arrives, the device is marked dead, or a
signal interrupts the wait.

`READ_ONCE()` requests a single compiler-visible access to the shared
variable. The ring's actual modifications are protected by the spinlock.

### Handle removal

``` c
if (READ_ONCE(uart->dead) && !READ_ONCE(uart->rx_count))
    ret = -ENODEV;
```

If the device is dead and no buffered data remains, there is nothing
more to read.

### Remove bytes from the RX ring

``` c
spin_lock_irqsave(&uart->lock, flags);
while (copied < want && uart->rx_count) {
    tmp[copied++] = uart->rx_buf[uart->rx_tail];
    uart->rx_tail = (uart->rx_tail + 1) & UART_BUF_MASK;
    uart->rx_count--;
}
spin_unlock_irqrestore(&uart->lock, flags);
```

The function takes the spinlock, copies as many queued bytes as
requested (up to `want`), advances the tail with wraparound, and
decrements the occupancy count.

It releases the spinlock before touching userspace memory.

### Copy to userspace

``` c
if (copy_to_user(user_buf, tmp, copied))
    ret = -EFAULT;
else
    ret = copied;
```

`copy_to_user()` transfers bytes from the temporary kernel buffer into
the caller's memory.

It can fail if the userspace pointer is invalid or inaccessible.

**Known limitation in this version:** Bytes are removed from the RX ring
before `copy_to_user()` is called. If the copy fails, those bytes are
not put back into the ring.

### Cleanup

The cleanup labels release the mutex and free the temporary buffer on
the relevant paths.

## 9.20 `yssh_uart_write()`

Implements the VFS `write()` operation.

### Handle zero-length writes

``` c
if (!count)
    return 0;
```

### Limit the request and allocate memory

``` c
len = min_t(size_t, count, PAGE_SIZE);
tmp = kmalloc(len, GFP_KERNEL);
```

At most one page is queued by one call. The temporary kernel buffer
holds a safe copy of the userspace bytes.

### Copy from userspace

``` c
if (copy_from_user(tmp, user_buf, len)) {
    ret = -EFAULT;
    goto out_free;
}
```

The driver must not directly dereference a userspace pointer.
`copy_from_user()` performs the checked transfer into kernel memory.

### Serialize writers

``` c
ret = mutex_lock_interruptible(&uart->write_mutex);
```

The write mutex prevents two processes from interleaving their insertion
into the TX ring.

### Queue bytes

The main loop continues until all bytes have been queued or an
error/condition stops it.

``` c
if (READ_ONCE(uart->dead)) {
    ret = -ENODEV;
    break;
}
```

Stop if the device has been removed.

The spinlock protects the ring:

``` c
spin_lock_irqsave(&uart->lock, flags);
```

The loop copies bytes from the temporary buffer into the TX ring while
there is space:

``` c
while (queued < len && uart->tx_count < UART_BUF_SIZE) {
    uart->tx_buf[uart->tx_head] = tmp[queued++];
    uart->tx_head = (uart->tx_head + 1) & UART_BUF_MASK;
    uart->tx_count++;
    added++;
}
```

Each byte is inserted at the head, the head is advanced with wraparound,
and the occupancy count is incremented.

### Start transmit interrupts

``` c
if (added) {
    yssh_set_ier_locked(
        uart, uart->ier_shadow | UART_IER_THRI);
}
```

If bytes were added, enable the THRE interrupt. This tells the UART to
interrupt when its transmitter can accept more bytes. The ISR will
transfer queued bytes into the hardware FIFO.

The driver then releases the spinlock.

### Handle a full queue

If all bytes have been queued, the loop exits.

If the file is nonblocking and the ring is full:

``` c
if (file->f_flags & O_NONBLOCK)
    ret = -EAGAIN;
```

Otherwise, the process waits:

``` c
wait_event_interruptible(
    uart->tx_wait,
    READ_ONCE(uart->tx_count) < UART_BUF_SIZE ||
    READ_ONCE(uart->dead));
```

The ISR wakes writers after it removes bytes from the software TX ring.

### Return value

``` c
if (queued)
    ret = queued;
```

If any bytes were queued, the function returns the number accepted, even
if the entire requested length was not queued.

**Important:** A successful `write()` means that bytes were accepted
into the driver's software queue. It does not mean the final stop bit
has already been transmitted on the physical TXD line.

## 9.21 `yssh_uart_set_baud()`

This function changes the UART's baud-rate divisor.

### Validate the requested baud rate

``` c
if (!baud || baud > UART_BASE_BAUD ||
    (UART_BASE_BAUD % baud) != 0)
    return -EINVAL;
```

Reject zero, values above the configured base and rates that do not
divide the base exactly.

``` c
divisor = UART_BASE_BAUD / baud;
if (!divisor || divisor > 0xffff)
    return -EINVAL;
```

Calculate the divisor and make sure it fits in the 16-bit divisor latch.

### Lock shared UART state

``` c
spin_lock_irqsave(&uart->lock, flags);
```

The spinlock prevents the ISR from concurrently accessing the aliased
register bank while DLAB changes the meaning of offsets 0 and 1.

The function checks `dead` and returns `-ENODEV` if the device is no
longer active.

### Save and disable interrupt sources

``` c
old_ier = uart->ier_shadow;
uart_write_reg(uart, UART_IER, 0x00);
```

Save the current IER shadow and disable UART interrupt sources before
setting DLAB.

This is important because offset 1 changes from IER to DLM when DLAB is
set.

### Program DLL and DLM

``` c
uart_write_reg(uart, UART_LCR, UART_LCR_DLAB);
uart_write_reg(uart, UART_DLL, divisor & 0xff);
uart_write_reg(uart, UART_DLM, (divisor >> 8) & 0xff);
```

Set DLAB and write the low and high bytes of the divisor.

### Restore 8N1 and interrupt sources

``` c
uart_write_reg(uart, UART_LCR, UART_LCR_8N1);
uart_write_reg(uart, UART_IER, old_ier);
uart->baud_rate = baud;
```

Clear DLAB by restoring the 8N1 LCR value, restore the previously
enabled interrupt sources, and update the software baud-rate field.

Finally, release the spinlock.

**Known robustness gap:** This function does not wait for the software
TX ring to empty or for the hardware TEMT bit to become set. It also
does not acquire `write_mutex` to serialize a baud-rate change against a
concurrent writer. Avoid changing the baud rate while data may be in
flight.

## 9.22 `yssh_uart_ioctl()`

This function implements the driver's control commands.

It obtains the device pointer from `file->private_data`, converts the
argument to a userspace pointer, and switches on the ioctl command.

### `YSSH_UART_SET_BAUD`

``` c
if (copy_from_user(&baud, argp, sizeof(baud)))
    return -EFAULT;

return yssh_uart_set_baud(uart, baud);
```

Copy the 32-bit requested baud rate from userspace, then ask the
baud-setting function to program the hardware.

### `YSSH_UART_GET_BAUD`

The function takes the spinlock, checks that the device is alive, reads
`uart->baud_rate`, releases the lock and copies the value to userspace.

This returns the driver's stored software value. It does not read DLL
and DLM back from the hardware.

### `YSSH_UART_GET_STATUS`

The function creates a status structure and reads the fields under the
spinlock:

-   Current software baud rate.
-   RX software-ring overruns.
-   Line-error count.
-   RX ring occupancy.
-   TX ring occupancy.
-   Dead-device flag.

It then copies the structure to userspace.

### `YSSH_UART_FLUSH_RX`

The function takes the spinlock, checks the device state, clears the RX
ring indices and count, and writes the FIFO enable plus RX-clear bits to
FCR.

This discards both software-buffered and hardware-FIFO receive data.

### `YSSH_UART_FLUSH_TX`

The function clears the TX ring indices and count, writes the FIFO
enable plus TX-clear bits to FCR, and disables the THRE interrupt.

It then wakes writers waiting for TX ring space.

This operation discards queued transmit data. It should not be used if
the caller expects queued bytes to be transmitted.

### Unknown ioctl

``` c
default:
    return -ENOTTY;
```

`-ENOTTY` indicates that the requested ioctl command is not supported by
this device.

## 9.23 `yssh_uart_poll()`

This function provides readiness information to the VFS poll mechanism.
It is used by `poll()` and forms the driver side of `select()` and
`epoll()` support.

### Register wait queues

``` c
poll_wait(file, &uart->rx_wait, wait);
poll_wait(file, &uart->tx_wait, wait);
```

Register the caller's poll table with the RX and TX wait queues.

The registrations occur before inspecting the ring state. This ordering
helps prevent a missed wakeup between checking the condition and going
to sleep.

### Check readiness under the spinlock

``` c
spin_lock_irqsave(&uart->lock, flags);
```

The function checks the shared ring and device state while holding the
lock.

Readable:

``` c
if (uart->rx_count)
    mask |= EPOLLIN | EPOLLRDNORM;
```

Report readable when the software RX ring contains bytes.

Writable:

``` c
if (!READ_ONCE(uart->dead) && uart->tx_count < UART_BUF_SIZE)
    mask |= EPOLLOUT | EPOLLWRNORM;
```

Report writable when the device is alive and the TX ring has room for at
least one byte.

Dead device:

``` c
if (READ_ONCE(uart->dead))
    mask |= EPOLLHUP | EPOLLERR;
```

Report hangup/error readiness if the device has been marked dead.

The function releases the spinlock and returns the mask.

**Readiness distinction:** Writable means the software TX queue has
space. It does not mean the hardware transmitter is physically idle.

## 9.24 `yssh_uart_fops`

``` c
static const struct file_operations yssh_uart_fops = {
    .owner   = THIS_MODULE,
    .open    = yssh_uart_open,
    .release = yssh_uart_release,
    .read    = yssh_uart_read,
    .write   = yssh_uart_write,
    .poll    = yssh_uart_poll,
    .unlocked_ioctl = yssh_uart_ioctl,
    .compat_ioctl   = compat_ptr_ioctl,
    .llseek  = noop_llseek,
};
```

This table connects VFS operations to our driver functions.

  -----------------------------------------------------------------------
  Member                  Function                Role
  ----------------------- ----------------------- -----------------------
  `.owner`                `THIS_MODULE`           Associates file
                                                  operations with this
                                                  module

  `.open`                 `yssh_uart_open`        Called on `open()`

  `.release`              `yssh_uart_release`     Called on final file
                                                  release

  `.read`                 `yssh_uart_read`        Called on `read()`

  `.write`                `yssh_uart_write`       Called on `write()`

  `.poll`                 `yssh_uart_poll`        Reports readiness

  `.unlocked_ioctl`       `yssh_uart_ioctl`       Handles ioctl commands

  `.compat_ioctl`         `compat_ptr_ioctl`      Provides compat pointer
                                                  handling

  `.llseek`               `noop_llseek`           Disables meaningful
                                                  seeking
  -----------------------------------------------------------------------

A UART is a byte stream, not a seekable storage file. `noop_llseek`
reflects that.

## 9.25 `yssh_uart_probe()`

The PnP core calls `probe()` when a matching device is bound to this
driver.

This function performs the device setup sequence.

### Validate resources

``` c
if (!pnp_port_valid(pdev, 0) || !pnp_irq_valid(pdev, 0))
    return -ENODEV;
```

Check that the PnP device has a valid I/O-port resource and IRQ
resource.

### Read assigned resources

``` c
base = pnp_port_start(pdev, 0);
size = pnp_port_len(pdev, 0);
```

Obtain the I/O base and length from PnP rather than hardcoding them.

The IRQ is obtained using:

``` c
uart->irq = pnp_irq(pdev, 0);
```

### Allocate device state

``` c
uart = kzalloc(sizeof(*uart), GFP_KERNEL);
```

Allocate and zero-initialize the device structure. `GFP_KERNEL` is used
because probe runs in process context and may sleep.

Then the code stores the I/O base, region size, IRQ, initial baud rate
and PnP device pointer.

### Initialize synchronization primitives

``` c
spin_lock_init(&uart->lock);
init_waitqueue_head(&uart->rx_wait);
init_waitqueue_head(&uart->tx_wait);
mutex_init(&uart->read_mutex);
mutex_init(&uart->write_mutex);
```

Initialize the spinlock, wait queues and mutexes before they are used by
the ISR or file operations.

### Reserve the I/O-port region

``` c
region = request_region(uart->iobase, uart->iosize, DRIVER_NAME);
```

Reserve the hardware's I/O-port range in the kernel resource tree.

This prevents another driver from claiming the same I/O ports at the
same time. If the region is busy, probe reports an error and unwinds the
allocation.

### Initialize UART before registering interrupts

``` c
yssh_uart_hw_init(uart);
```

Configure the UART while its interrupt sources are disabled.

### Register the ISR

``` c
ret = request_irq(uart->irq, yssh_uart_isr, 0,
                  DRIVER_NAME, uart);
```

Register the interrupt handler with the Linux IRQ subsystem.

-   `uart->irq` is the assigned IRQ.
-   `yssh_uart_isr` is the handler.
-   `0` means no special IRQ flags are requested; the driver is not
    asking for a shared IRQ.
-   `DRIVER_NAME` is the IRQ name.
-   `uart` is passed back to the handler as `dev_id`.

If registration fails, probe releases the I/O region and frees the
allocated state.

### Enable receive interrupts

``` c
yssh_uart_enable_rx_irqs(uart);
```

Only after `request_irq()` succeeds does the driver enable the UART's RX
interrupt sources.

### Allocate and register the character device

``` c
alloc_chrdev_region(&uart->devt, 0, 1, DEVICE_NAME);
```

Dynamically allocate a major/minor device-number range for one character
device.

``` c
cdev_init(&uart->cdev, &yssh_uart_fops);
uart->cdev.owner = THIS_MODULE;
```

Initialize the embedded `cdev` and associate it with the file
operations.

``` c
cdev_add(&uart->cdev, uart->devt, 1);
```

Add the character device to the kernel.

### Create the class and device

``` c
uart->class = class_create(DRIVER_NAME);
```

Create a device class.

``` c
uart->chardev = device_create(
    uart->class, &pdev->dev, uart->devt, uart, DEVICE_NAME);
```

Create the device object associated with the PnP parent and
character-device number. On a system using devtmpfs/udev, this results
in `/dev/yssh_uart`.

### Store driver data

``` c
pnp_set_drvdata(pdev, uart);
```

Associate the allocated device structure with the PnP device. The remove
callback can later retrieve it using `pnp_get_drvdata()`.

### Error-unwind labels

If a step fails, the function releases resources acquired by earlier
steps:

-   Destroy class if it was created.
-   Delete the cdev if it was added.
-   Unregister the allocated device number.
-   Disable UART interrupts and free the IRQ.
-   Release the I/O-port region.
-   Free the device structure.

This reverse-order cleanup is essential in kernel drivers. A failed
probe must not leave a resource claimed.

## 9.26 `yssh_uart_remove()`

The PnP core calls `remove()` when the device is unbound or the driver
is detached.

### Retrieve the device state

``` c
struct yssh_uart *uart = pnp_get_drvdata(pdev);
```

Retrieve the structure saved by `probe()`.

If no structure exists, return.

### Mark the device dead and wake waiters

``` c
WRITE_ONCE(uart->dead, true);
wake_up_interruptible_all(&uart->rx_wait);
wake_up_interruptible_all(&uart->tx_wait);
```

Mark the device as removed and wake processes sleeping on either wait
queue. They can then observe the dead state and stop waiting.

### Disable UART interrupts

The function takes the spinlock and calls:

``` c
yssh_set_ier_locked(uart, 0);
```

This clears the IER shadow and disables UART interrupt sources.

### Release IRQ and character-device resources

``` c
free_irq(uart->irq, uart);
```

Remove the ISR registration and wait for the relevant IRQ handling to be
quiesced by the IRQ subsystem.

Then the function destroys the device object and class, deletes the
cdev, unregisters the device number and releases the I/O-port region.

Finally it clears the PnP driver data and frees the device structure.

**Critical lifetime limitation:** Existing open file descriptors still
contain the pointer stored in `file->private_data`. This version does
not keep the structure alive with `kref` or another reference-counting
mechanism. Close every process using `/dev/yssh_uart` before unbinding
or unloading the driver.

## 9.27 PnP driver structure

``` c
static struct pnp_driver yssh_uart_driver = {
    .name     = DRIVER_NAME,
    .id_table = yssh_uart_ids,
    .flags    = 0,
    .probe    = yssh_uart_probe,
    .remove   = yssh_uart_remove,
};
```

This structure registers the driver name, PnP ID table, probe callback
and remove callback with the PnP subsystem.

The PnP core uses it to match devices and manage binding.

## 9.28 `yssh_uart_init()`

``` c
static int __init yssh_uart_init(void)
{
    return pnp_register_driver(&yssh_uart_driver);
}
```

Called when the module is loaded.

It registers the PnP driver. The PnP core can then match the ID table
against available PnP devices and invoke `probe()`.

`__init` marks the function as initialization code.

## 9.29 `yssh_uart_exit()`

``` c
static void __exit yssh_uart_exit(void)
{
    pnp_unregister_driver(&yssh_uart_driver);
}
```

Called when the module is unloaded.

Unregistering the PnP driver detaches it from bound devices and invokes
the remove path as appropriate.

`__exit` marks module-exit code.

## 9.30 Module registration and metadata

``` c
module_init(yssh_uart_init);
module_exit(yssh_uart_exit);
```

These macros tell the kernel which functions to call on module load and
unload.

``` c
MODULE_LICENSE("GPL");
MODULE_AUTHOR("yssh");
MODULE_DESCRIPTION("Interrupt-driven PnP 16550A UART driver with ioctl configuration");
MODULE_VERSION("1.2");
```

This metadata describes the module to the kernel and module-management
tools.

------------------------------------------------------------------------

# 10. Building the module

## 10.1 Install build dependencies

On Ubuntu:

``` bash
sudo apt update
sudo apt install build-essential linux-headers-$(uname -r)
```

Check the running kernel:

``` bash
uname -r
```

The headers must match the running kernel version.

Check the build link:

``` bash
ls -l /lib/modules/$(uname -r)/build
```

## 10.2 Directory layout

A simple directory layout is:

``` text
dell_pc_uart/
├── README.md
├── yssh_uart16550.c
└── Makefile
```

The C filename and the object name in the Makefile must match.

## 10.3 Makefile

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

-   `obj-m += yssh_uart16550.o`: ask Kbuild to build this object as an
    external loadable module.
-   `KDIR`: kernel build directory matching the running kernel.
-   `PWD`: current source directory.
-   `make -C $(KDIR)`: run the kernel build system.
-   `M=$(PWD)`: tell Kbuild where the external module source is located.
-   `modules`: build the module target.
-   `clean`: remove generated module build files.
-   `.PHONY`: declare `all` and `clean` as command targets rather than
    filenames.

Build:

``` bash
make
```

Expected module:

``` text
yssh_uart16550.ko
```

The module name is derived from the object/module filename. It is not
the same as the PnP driver name `yssh_uart16550_irq`.

Clean generated files:

``` bash
make clean
```

------------------------------------------------------------------------

# 11. Binding and unbinding the driver

## 11.1 Why the original driver must be detached

The UART is already managed by Linux's in-tree 8250/16550 serial driver.

Two independent drivers must not access the same UART registers or claim
the same I/O-port range at the same time.

For this experiment, we unbind the in-tree PnP serial driver from the
target PnP device, then load our custom driver.

First inspect the current binding:

``` bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

The original driver was shown as `serial` on the tested system.

## 11.2 Close all userspace handles first

Before unbinding or unloading:

-   Close every application using `/dev/yssh_uart`.
-   Stop any test program that has the device open.
-   Check that no process is holding the file descriptor.

This is mandatory for the current implementation because the device
object is not reference-counted across open file handles.

## 11.3 Unbind the in-tree serial driver

``` bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

This detaches the original PnP serial driver from device `00:00`.

It does not remove the physical UART. It changes which Linux driver owns
it.

## 11.4 Load the custom module

From the directory containing the built module:

``` bash
sudo insmod yssh_uart16550.ko
```

The module registers the PnP driver. The PnP core matches `PNP0501`,
calls `probe()`, and the custom driver attempts to reserve the I/O range
and IRQ.

Check kernel messages:

``` bash
dmesg | tail -30
```

Check the device node:

``` bash
ls -l /dev/yssh_uart
```

Check the PnP binding:

``` bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Do not assume that a successful `insmod` proves the UART was claimed.
Confirm that `probe()` succeeded and that `/dev/yssh_uart` exists.

## 11.5 Module loading and device binding are separate

-   `insmod` loads the module and registers its PnP driver.
-   The PnP core matches the PnP ID and invokes `probe()`.

A module can load successfully without successfully binding to the
hardware. The kernel log, sysfs driver link and device node are the
checks that establish whether the probe completed.

------------------------------------------------------------------------

# 12. Testing the character device

The driver exposes a byte-stream device at:

``` text
/dev/yssh_uart
```

A userspace program can use ordinary file operations on this node.

## 12.1 Check that the node exists

``` bash
ls -l /dev/yssh_uart
```

If it does not exist, inspect `dmesg` and the PnP binding before testing
userspace I/O.

## 12.2 Minimal Python byte-transfer test

This test sends arbitrary bytes and reads any received bytes. It does
not assume or define an application protocol.

``` python
import os
import time

DEVICE = "/dev/yssh_uart"

fd = os.open(DEVICE, os.O_RDWR)

try:
    payload = b"UART test"
    count = os.write(fd, payload)
    print("Bytes accepted by driver:", count)

    time.sleep(0.2)

    received = os.read(fd, 64)
    print("Received:", received)
    print("Hex:", received.hex(" "))

finally:
    os.close(fd)
```

The test is only meaningful when another endpoint is physically
connected and configured with matching serial settings. For a loopback
test, connect the correct TX and RX signals through an electrically
compatible arrangement. Do not short RS-232 pins to TTL pins.

A successful `write()` confirms that the driver accepted bytes into its
software queue. It does not independently prove that the remote endpoint
received them.

## 12.3 Permissions

Inspect the device node:

``` bash
ls -l /dev/yssh_uart
```

For a temporary diagnostic test, elevated privileges can distinguish a
permissions issue from a driver issue:

``` bash
sudo python3 uart_test.py
```

For regular use, configure an appropriate udev rule or device group. Do
not make the device world-writable as a permanent shortcut.

------------------------------------------------------------------------

# 13. Blocking, nonblocking and readiness notification

## 13.1 Blocking read

A blocking read waits when the RX ring is empty.

The process sleeps on `rx_wait` until the ISR receives data and wakes
the queue, or until the device is marked dead.

This avoids a userspace loop that repeatedly calls `read()` while no
data is available.

## 13.2 Nonblocking read

A file opened with `O_NONBLOCK` does not sleep waiting for data.

If the RX ring is empty, `read()` returns `-EAGAIN`.

Userspace can then perform other work and retry later, or use a
readiness API.

## 13.3 Blocking write

A blocking write waits when the TX software ring is full.

The ISR removes bytes from the ring as the UART can accept them. The
driver wakes `tx_wait` when it has made space available.

## 13.4 Nonblocking write

With `O_NONBLOCK`, a full TX ring causes the write path to return
`-EAGAIN` if it cannot queue the requested data. If some bytes were
already queued, the function returns the number queued.

## 13.5 `poll()`, `select()` and `epoll()`

The driver's `.poll` callback allows userspace to wait for readiness.

The driver registers the RX and TX wait queues with `poll_wait()` and
then reports:

  Condition                           Readiness
  ----------------------------------- ------------------------------
  RX ring contains data               `EPOLLIN` and `EPOLLRDNORM`
  Device alive and TX ring has room   `EPOLLOUT` and `EPOLLWRNORM`
  Device marked dead                  `EPOLLHUP` and `EPOLLERR`

`select()` and `epoll()` use the kernel readiness mechanism supported by
the driver's `.poll` operation.

Writable readiness means there is space in the software TX queue. It
does not mean the UART has finished shifting all previously queued bytes
onto TXD.

## 13.6 Minimal Python poll example

``` python
import os
import select

fd = os.open("/dev/yssh_uart", os.O_RDWR | os.O_NONBLOCK)

try:
    poller = select.poll()
    poller.register(fd, select.POLLIN)

    events = poller.poll(5000)

    for event_fd, event_mask in events:
        if event_mask & select.POLLIN:
            data = os.read(fd, 256)
            print("RX:", data)

finally:
    os.close(fd)
```

A real event loop should register writable readiness only when it has
data to send. A UART that is almost always writable can otherwise keep
an event loop busy.

------------------------------------------------------------------------

# 14. ioctl interface

The driver exposes a small control interface in addition to normal reads
and writes.

The ioctl command definitions are in the C source. Userspace must use
matching command numbers and payload layouts.

## 14.1 Supported commands

  ----------------------------------------------------------------------------------------
  Command                  Direction         Payload                     Purpose
  ------------------------ ----------------- --------------------------- -----------------
  `YSSH_UART_SET_BAUD`     Userspace to      `__u32`                     Set requested
                           kernel                                        baud rate

  `YSSH_UART_GET_BAUD`     Kernel to         `__u32`                     Read the driver's
                           userspace                                     stored baud rate

  `YSSH_UART_GET_STATUS`   Kernel to         `struct yssh_uart_status`   Retrieve counters
                           userspace                                     and queue state

  `YSSH_UART_FLUSH_RX`     No payload        None                        Discard software
                                                                         RX and hardware
                                                                         RX FIFO data

  `YSSH_UART_FLUSH_TX`     No payload        None                        Discard software
                                                                         TX and hardware
                                                                         TX FIFO data
  ----------------------------------------------------------------------------------------

## 14.2 Baud-rate configuration

The driver calculates the divisor from its assumed base baud of 115200:

``` text
divisor = 115200 / requested_baud
```

The request is rejected if it is zero, exceeds the base, does not divide
the base exactly, or produces a divisor outside the supported 16-bit
range.

The hardware framing remains fixed at 8N1.

The `GET_BAUD` ioctl returns the driver's stored value. It does not
independently read DLL/DLM from the UART.

The current `SET_BAUD` implementation also does not wait for the
transmitter's TEMT condition and does not serialize the operation with
`write_mutex`. Avoid changing the rate while transmit data may be in
flight.

------------------------------------------------------------------------

# 15. Debugging

## 15.1 Device node is missing

Check:

``` bash
dmesg | tail -50
ls /sys/bus/pnp/devices/
cat /sys/bus/pnp/devices/00:00/id
cat /sys/bus/pnp/devices/00:00/resources
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Possible causes:

-   The original driver is still bound.
-   The custom module did not load.
-   The PnP ID did not match.
-   The I/O region is already reserved.
-   IRQ registration failed.
-   Character-device or class creation failed.

## 15.2 I/O region is busy

The driver reserves the I/O range with `request_region()`.

If another driver still owns the range, the request fails. Check the PnP
binding and detach the original driver before loading the custom driver.

Do not allow two drivers to manipulate the same UART.

## 15.3 Interrupts are not arriving

Check:

-   The IRQ reported by PnP.
-   Whether `request_irq()` succeeded.
-   Whether the expected IER bits are enabled.
-   Whether MCR OUT2 is set.
-   Whether the UART is reporting an interrupt cause in IIR.
-   Whether the interrupt path is physically and correctly configured.

The OUT2 setting was a key discovery during the tested Dell bring-up.

## 15.4 No received data

Separate hardware and software debugging.

Hardware checks:

-   Verify that the external transmitter reaches the PC's DB9 RXD pin
    through the MAX3232.
-   Verify MAX3232 supply and logic-side voltage.
-   Verify signal ground.
-   Verify the cable wiring.
-   Verify baud rate and framing.
-   Inspect the signal with an oscilloscope or logic analyser.

Driver checks:

-   Confirm that the RX interrupt sources are enabled.
-   Confirm that the ISR is being invoked.
-   Inspect IIR and LSR handling.
-   Check the software RX ring count using the status ioctl.
-   Check `rx_overruns` and `line_errors`.

## 15.5 Transmit data is not visible

Check:

-   The custom driver successfully bound to the PnP device.
-   The TX ring receives bytes from `write()`.
-   THRE interrupts are enabled when data is queued.
-   The ISR services THRE.
-   MCR OUT2 is set where required by the UART platform.
-   The PC DB9 TXD signal reaches the MAX3232 receiver input.
-   The MAX3232 logic output reaches the external RXD input.

An oscilloscope can distinguish "the driver never generated TX" from "TX
exists but the electrical path is wrong."

## 15.6 Garbled data or line errors

Investigate:

-   Baud-rate mismatch.
-   Incorrect UART clock/divisor assumption.
-   Different data-bit, parity or stop-bit settings.
-   Wrong TX/RX direction.
-   Incorrect RS-232/TTL level conversion.
-   Missing common ground.
-   Cable quality or signal-integrity issues.

Do not treat a successful kernel `write()` as proof that the other
endpoint decoded the data.

## 15.7 Useful kernel logs

Search UART-related messages:

``` bash
dmesg | grep -iE 'yssh|uart|serial|ttyS|8250'
```

Watch the kernel log live:

``` bash
sudo dmesg -w
```

------------------------------------------------------------------------

# 16. Restoring the in-tree serial driver

The custom driver temporarily replaces the normal PnP serial driver for
the target device.

Before unloading or unbinding, close every process using
`/dev/yssh_uart`.

## 16.1 Remove the custom module

``` bash
sudo rmmod yssh_uart16550
```

The module exit path unregisters the PnP driver. Its remove callback
releases the IRQ, character-device resources and I/O-port region.

## 16.2 Bind the original driver

``` bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/bind
```

Verify:

``` bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

The original `serial` driver should again own the PnP device.

Inspect the normal serial devices:

``` bash
ls -l /dev/ttyS*
cat /proc/tty/driver/serial
```

Do not leave the original driver unbound unless you intentionally want
the UART unavailable to the standard Linux serial interface.

------------------------------------------------------------------------

# 17. Known limitations and next engineering steps

This is an educational driver and should not be considered a replacement
for the mature in-tree 8250 driver.

The reviewed version has these known limitations:

1.  **No reference-counted object lifetime.** The device structure is
    freed during remove. Open file descriptors may still hold its
    pointer. Do not unbind/remove while a process has the device open.
2.  **RX copy failure can lose bytes.** The read path removes bytes from
    the RX ring before `copy_to_user()`. If the copy fails, those bytes
    are not restored.
3.  **Baud-rate transition is not fully serialized.** `SET_BAUD` does
    not wait for the software TX queue to drain and for LSR TEMT to
    become set. It does not acquire `write_mutex`.
4.  **GET_BAUD is software state.** It returns `uart->baud_rate`, not a
    physical DLL/DLM readback.
5.  **Fixed framing.** The driver supports 8N1 only. It does not
    configure parity, stop-bit count or other data widths.
6.  **UART clock assumption.** The divisor calculation assumes a 1.8432
    MHz UART input clock.
7.  **No DMA.** The driver uses interrupts and programmed I/O.
8.  **No TTY/serial-core integration.** It exposes a custom character
    device rather than registering a standard Linux serial port.
9.  **No RTS/CTS flow control.** DTR and RTS are asserted in MCR, but
    the driver does not implement hardware flow control.
10. **Limited error recovery.** The driver counts observed line errors
    and software RX overruns, but does not implement a complete recovery
    policy for every error.
11. **Platform assumptions.** The implementation was developed against
    the discovered PnP 16550A-compatible UART. Other systems may have
    different resource layouts, clocks or UART quirks.

## 17.1 Recommended future improvements

-   Add `kref`-based device lifetime management.
-   Make `read()` preserve bytes if `copy_to_user()` fails.
-   Serialize baud changes against writers.
-   Wait for software TX queue empty and LSR TEMT before changing the
    divisor.
-   Add hardware divisor readback where appropriate.
-   Add configurable framing.
-   Improve line-error reporting and recovery.
-   Add stress tests for concurrent readers and writers.
-   Test blocking and nonblocking behaviour under load.
-   Test `poll()`, `select()` and `epoll()` with multiple descriptors.
-   Consider implementing a TTY/serial-core driver for standard Linux
    serial integration.
-   Compare behaviour with the in-tree 8250 driver.

------------------------------------------------------------------------

# 18. Useful commands

  -------------------------------------------------------------------------------------------------
  Purpose                             Command
  ----------------------------------- -------------------------------------------------------------
  Running kernel                      `uname -r`

  List PnP devices                    `ls /sys/bus/pnp/devices/`

  Read PnP ID                         `cat /sys/bus/pnp/devices/00:00/id`

  Read PnP resources                  `cat /sys/bus/pnp/devices/00:00/resources`

  Check bound driver                  `readlink -f /sys/bus/pnp/devices/00:00/driver`

  Inspect serial ports                `cat /proc/tty/driver/serial`

  Search UART logs                    `dmesg \| grep -iE 'serial\|ttyS\|8250'`

  Watch kernel log                    `sudo dmesg -w`

  Build module                        `make`

  Clean build                         `make clean`

  Load module                         `sudo insmod yssh_uart16550.ko`

  Remove module                       `sudo rmmod yssh_uart16550`

  Check loaded module                 `lsmod \| grep yssh_uart16550`

  Check device node                   `ls -l /dev/yssh_uart`

  Unbind in-tree driver               `echo 00:00 \| sudo tee /sys/bus/pnp/drivers/serial/unbind`

  Rebind in-tree driver               `echo 00:00 \| sudo tee /sys/bus/pnp/drivers/serial/bind`
  -------------------------------------------------------------------------------------------------

------------------------------------------------------------------------

# 19. What this project demonstrates

This project connects the physical and software layers of a PC serial
interface:

-   DB9 connector and RS-232 signal assignment.
-   RS-232 electrical signalling versus logic-level UART.
-   MAX3232 transceiver operation and signal direction.
-   ACPI/PnP device discovery.
-   PnP IDs and resource assignment.
-   I/O-port resource reservation.
-   x86 Port I/O with `inb()` and `outb()`.
-   16550A register layout and register aliasing.
-   DLAB and baud-rate divisor programming.
-   UART FIFO operation.
-   Linux interrupt registration and ISR design.
-   Software RX/TX ring buffers.
-   Wait queues and blocking I/O.
-   Nonblocking I/O and `EAGAIN`.
-   Mutexes and spinlocks.
-   Character-device registration and VFS file operations.
-   `poll()` readiness and its use by `select()` and `epoll()`.
-   ioctl ABI design and userspace/kernel data transfer.
-   PnP probe/remove lifecycle and resource cleanup.
-   The distinction between a custom character driver and the Linux
    TTY/serial-core subsystem.

The central architecture is:

``` text
Physical serial interface
        |
        v
16550A UART hardware
        |
        v
I/O-port registers and IRQ
        |
        v
Linux kernel driver
        |
        v
Character device: /dev/yssh_uart
        |
        v
Userspace programs
```

The driver provides the abstraction between the hardware and userspace.
Userspace exchanges bytes through normal file operations. The kernel
driver handles register access, interrupts, buffering and
synchronization.

------------------------------------------------------------------------

# 20. References

## Linux kernel documentation

-   [Linux kernel documentation](https://docs.kernel.org/)
-   [Linux device-driver
    documentation](https://docs.kernel.org/driver-api/)
-   [Linux serial driver
    documentation](https://docs.kernel.org/driver-api/serial/)
-   [Linux kernel PnP subsystem
    source](https://github.com/torvalds/linux/tree/master/drivers/pnp)

## Linux kernel source

-   [8250 serial
    driver](https://github.com/torvalds/linux/tree/master/drivers/tty/serial/8250)
-   [8250 PnP
    driver](https://github.com/torvalds/linux/blob/master/drivers/tty/serial/8250/8250_pnp.c)

## Hardware references

-   Datasheet or technical reference for the exact 16550A-compatible
    UART used by the PC.
-   MAX3232 datasheet for supply range, RS-232 electrical levels,
    logic-side characteristics and charge-pump capacitors.
-   Dell OptiPlex 7060 service documentation for the onboard serial-port
    configuration.

------------------------------------------------------------------------

**Engineering principle:** Start at the connector and understand the
electrical interface. Identify the UART and its resources. Understand
its registers. Configure the hardware. Handle interrupts safely. Buffer
data between interrupt context and userspace. Finally, expose a clean
kernel interface through the character-device subsystem.
