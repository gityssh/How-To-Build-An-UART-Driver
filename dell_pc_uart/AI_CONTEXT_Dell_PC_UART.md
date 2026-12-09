# AI_CONTEXT.md
# Dell OptiPlex 7060 UART Driver: Accumulated Engineering Context

> **Purpose:** This file is an AI handoff document for the Dell PC UART driver project. It preserves the hardware facts, Linux discovery path, DB9/RS-232 electrical interface, MAX3232 connection, 16550A register model, implementation architecture, debugging history, commands, known limitations and lessons from development. It is intended to be supplied to ChatGPT, Claude, Gemini or another AI assistant together with the current driver source.
>
> This is not a replacement for `README.md`. The README is the human-facing project guide. This file gives an AI assistant the engineering context needed to continue the project without restarting the investigation.

---

## 0. Instructions to the AI assistant

You are helping continue an existing Linux kernel UART driver project on a Dell OptiPlex 7060.

Read this file before suggesting code changes or commands.

1. Treat this as an existing hardware project, not a blank tutorial.
2. Preserve the distinction between verified facts, historical observations, general hardware facts and unresolved details.
3. Do not invent source-code behavior. If the current source is not attached, ask for it before making claims about exact implementation details.
4. Do not casually replace the 16550A PnP driver architecture with a platform driver, PCI driver, TTY driver or another design without explaining why.
5. Do not mix this project with the Raspberry Pi 4B PL011 driver. The Pi uses MMIO, Device Tree and AMBA; this Dell example uses x86 Port I/O and PnP discovery.
6. Explain the reasoning behind register operations, locking, interrupt handling, wait queues, VFS operations and resource management. The project author wants to understand the kernel, not merely paste code.
7. Preserve hardware-specific discoveries such as enabling `OUT2` in MCR for interrupt delivery on this machine. Do not remove such configuration without a reasoned investigation.
8. Never suggest connecting the PC's DB9 RS-232 signals directly to 3.3 V or 5 V microcontroller UART pins. The MAX3232 transceiver is part of the electrical interface.
9. Do not include unrelated application-specific serial command protocols or GUI details. This context is for the UART driver and its hardware interface.
10. When a new experiment is completed, record the exact command, output, interpretation and confidence level in this file.

Use these labels when adding information:
- **CONFIRMED:** directly supported by source code, kernel output, hardware probing or a recorded successful experiment.
- **OBSERVED:** seen during a particular test, but potentially specific to the setup or moment.
- **GENERAL:** a general Linux or hardware principle.
- **UNVERIFIED:** not established by the available record and must be checked.

---

## 1. Project identity and goal

The project builds a custom interrupt-driven Linux kernel character driver for the onboard 16550A-compatible UART on a Dell OptiPlex 7060.

The purpose is to understand the entire path from a physical PC serial connector to userspace:

```text
PC UART hardware
      |
      v
16550A-compatible register bank
      |
      +---- I/O port range
      |
      +---- IRQ
      |
      v
Linux PnP subsystem
      |
      v
Custom kernel driver
      |
      +---- Interrupt Service Routine
      +---- RX/TX software ring buffers
      +---- wait queues and locking
      +---- character-device interface
      |
      v
/dev/yssh_uart
      |
      v
Userspace read()/write()/poll()/ioctl()
```

The project is educational. Linux already has a mature in-tree 8250/16550 serial driver, which is normally the right driver for production serial-port use. The custom driver is built to understand hardware registers, PnP binding, interrupts, character devices and kernel/userspace interaction.

This document concerns only the Dell PC driver and its physical DB9/RS-232 interface.

## 2. Tested machine and hardware facts

### 2.1 Machine

| Property | Recorded value |
|---|---|
| PC | Dell OptiPlex 7060 |
| CPU/platform | Intel x86-64 desktop |
| OS | Ubuntu Linux |
| UART family | 16550A-compatible |
| Firmware/device discovery | ACPI/PnP |
| Linux PnP device | `/sys/bus/pnp/devices/00:00` |
| PnP ID | `PNP0501` |
| I/O base | `0x3F8` |
| I/O range | `0x3F8` through `0x3FF` |
| I/O region size | 8 bytes |
| IRQ | 4 |
| Initial line format | 9600 baud, 8 data bits, no parity, 1 stop bit (8N1) |

The driver obtains the I/O base, region size and IRQ from the PnP device at probe time. The constants above describe the tested machine and must not be assumed for every 16550-compatible UART.

### 2.2 Driver identity

| Item | Recorded value |
|---|---|
| PnP driver name in final README/source | `yssh_uart16550_irq` |
| Kernel module name | `yssh_uart16550` |
| Character device node | `/dev/yssh_uart` |
| Module version | `1.2` |
| PnP match ID | `PNP0501` |

The source filename in the uploaded project snapshots appeared as `yssh_uart16550(5).c` and `yssh_uart16550(6).c`. These snapshots had the same recorded file size and version metadata, but use the actual repository filename when building. The Makefile object name must match the source file's intended module object name.

## 3. DB9 / DE-9 connector and RS-232 interface

### 3.1 Physical connector

The PC has a 9-pin D-sub serial connector, commonly called DB9. The more precise connector designation is DE-9.

A conventional PC serial port is usually DTE (Data Terminal Equipment). The common DTE pin assignment is:

| Pin | Signal | DTE direction | Meaning |
|---:|---|---|---|
| 1 | DCD | Input | Data Carrier Detect |
| 2 | RXD | Input | Receive Data |
| 3 | TXD | Output | Transmit Data |
| 4 | DTR | Output | Data Terminal Ready |
| 5 | GND | Reference | Signal ground |
| 6 | DSR | Input | Data Set Ready |
| 7 | RTS | Output | Request To Send |
| 8 | CTS | Input | Clear To Send |
| 9 | RI | Input | Ring Indicator |

For basic asynchronous data communication, the important three signals are:
- Pin 3: PC TXD output.
- Pin 2: PC RXD input.
- Pin 5: signal ground.

The other pins are modem-control/status signals. The custom driver asserts DTR and RTS through the 16550A MCR, and also sets OUT2 for interrupt routing. It does not implement RTS/CTS hardware flow control.

### 3.2 Pin-view warning

The pin layout appears mirrored depending on whether the connector is viewed from the mating face or the solder/wiring side. Do not guess pin numbers from a drawing without checking its viewing direction. Use the pin numbers moulded into the connector, a verified breakout board or a drawing that clearly states the viewing side.

### 3.3 DTE, DCE and cable type

A PC serial port is normally DTE. A modem-style device is commonly DCE. A straight-through cable and a null-modem cable do not have the same signal routing.

Connecting two DTE devices commonly requires TXD and RXD to cross. Do not assume every DB9 cable is straight-through. Verify cable continuity and cable type before blaming driver code.

### 3.4 RS-232 is not TTL UART

DB9 is the connector; RS-232 is the electrical interface carried on it.

RS-232 uses bipolar voltage levels and inverted signalling polarity compared with ordinary logic-level UART. A microcontroller UART pin commonly expects 0-to-3.3 V or 0-to-5 V logic. RS-232 signals can go below ground and above the logic supply.

**Never connect the Dell DB9 TXD/RXD pins directly to a microcontroller UART RX/TX pin.** It can exceed the microcontroller's absolute maximum ratings and damage the input.

---

## 4. Why the MAX3232 is required

### 4.1 Its role

The MAX3232 is a dual-channel RS-232 transceiver. It performs the electrical conversion between:
- the PC's bipolar RS-232 signals; and
- the external device's logic-level UART signals.

It also performs the polarity conversion required between the two signalling standards.

The MAX3232 is a physical transceiver in the signal path. The Linux UART driver does not configure it through a separate software interface.

### 4.2 The two directions

The standard MAX3232 channel names are:

| Pin | Role |
|---|---|
| `R1IN` | RS-232 receiver input |
| `R1OUT` | Logic-level receiver output |
| `T1IN` | Logic-level transmitter input |
| `T1OUT` | RS-232 transmitter output |

PC to external UART:

```text
PC DB9 pin 3 (TXD)
       |
       v
MAX3232 R1IN
       |
       v
MAX3232 R1OUT
       |
       v
External device RXD
```

External UART to PC:

```text
External device TXD
       |
       v
MAX3232 T1IN
       |
       v
MAX3232 T1OUT
       |
       v
PC DB9 pin 2 (RXD)
```

Signal ground must be common between the PC-side transceiver and the external UART device.

### 4.3 Why a resistor divider is not enough

A resistor divider only scales voltage. It does not perform the complete RS-232 receiver/transmitter function or polarity conversion. Use an appropriate RS-232 transceiver such as the MAX3232.

### 4.4 Module-specific checks

Do not assume every MAX3232 breakout has the same pin labels or power arrangement. Before wiring:
- verify the module's VCC range;
- verify logic-side voltage compatibility;
- identify the RS-232-side and logic-side pins;
- check whether charge-pump capacitors are already fitted or required;
- confirm common ground;
- inspect for shorts and reversed supply connections.

The MAX3232 family commonly supports low-voltage supplies including 3.3 V, but the exact breakout board must be checked.

---

## 5. Linux hardware discovery: ACPI and PnP

### 5.1 Why PnP is involved

The Dell desktop is not discovered like the Raspberry Pi's Device Tree/AMBA UART.

Firmware describes the PC serial port through platform firmware mechanisms such as ACPI. Linux's PnP infrastructure exposes the device and its assigned resources.

Keep the concepts distinct:
- ACPI is a firmware interface for describing/configuring hardware.
- PnP is a Linux device-management framework for enumerated devices.
- Neither ACPI nor PnP is the physical electrical connection between UART and CPU.

### 5.2 Finding the PnP device

```bash
ls /sys/bus/pnp/devices/
```

The tested machine exposed:
```text
00:00
```

Read its ID:
```bash
cat /sys/bus/pnp/devices/00:00/id
```

Observed:
```text
PNP0501
```

`PNP0501` is the generic identifier for a 16550A-compatible serial port.

Inspect assigned resources:
```bash
cat /sys/bus/pnp/devices/00:00/resources
```

Recorded resource information:
```text
state = active
io 0x3f8-0x3ff
irq 4
dma disabled
```

This establishes the tested I/O base/range and IRQ. The PnP driver should retrieve these values using the PnP APIs rather than assuming hardcoded values.

### 5.3 Confirming the UART and in-tree driver

```bash
cat /proc/tty/driver/serial
dmesg | grep -iE 'serial|ttyS|8250'
```

The tested port was reported as:
```text
uart:16550A port:000003F8 irq:4
```

The in-tree Linux driver is the 8250/16550 serial driver. The tested kernel configuration included:
```text
CONFIG_SERIAL_8250=y
```

This means the standard driver was built into the kernel, not necessarily a loadable module named `8250`.

### 5.4 Resource ownership and unbinding

The in-tree PnP serial driver already owns the UART I/O region. The custom driver cannot safely claim the same I/O region at the same time.

The experiment therefore unbound the PnP device from the in-tree `serial` driver before binding it to the custom driver.

Check the current binding first:
```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Unbind from the in-tree driver:
```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

Load the custom module:
```bash
sudo insmod yssh_uart16550.ko
```

Check binding:
```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

The custom PnP driver's sysfs path should then identify `yssh_uart16550_irq` if the final driver's `.name` is set that way.

Do not issue unbind/bind commands blindly. Confirm the current driver path and close all userspace file descriptors before removing this custom driver because of its current lifetime limitation.

---

## 6. x86 Port I/O: how the CPU accesses the UART

The Dell UART uses a separate x86 I/O-port address space. It is not MMIO.

Recorded port range:
```text
Base: 0x3F8
End:  0x3FF
Size: 8 ports
```

Linux provides Port I/O functions:
- `inb(port)`: read 8 bits from an I/O port.
- `outb(value, port)`: write 8 bits to an I/O port.

The source wraps these in:
```c
static inline void uart_write_reg(struct yssh_uart *uart,
                                  unsigned int offset, u8 value)
{
    outb(value, uart->iobase + offset);
}

static inline u8 uart_read_reg(struct yssh_uart *uart,
                               unsigned int offset)
{
    return inb(uart->iobase + offset);
}
```

The register address is computed as:
```text
I/O port = assigned I/O base + register offset
```

Do not use `ioremap()`, `readl()` or `writel()` for this Port I/O UART. Those are MMIO mechanisms used in the Raspberry Pi PL011 example, not this Dell 16550A path.

The driver claims the port region with `request_region()` and releases it with `release_region()`. This prevents another kernel driver from claiming the same I/O range concurrently.

---

## 7. 16550A register map and register aliasing

The standard 16550A-compatible register bank uses eight I/O offsets. Some offsets have different meanings depending on whether the operation is a read or write, and whether DLAB is set in LCR.

| Offset | Read meaning | Write meaning |
|---:|---|---|
| 0 | RBR: Receive Buffer Register | THR: Transmitter Holding Register |
| 1 | IER: Interrupt Enable Register | IER: Interrupt Enable Register |
| 2 | IIR: Interrupt Identification Register | FCR: FIFO Control Register |
| 3 | LCR: Line Control Register | LCR |
| 4 | MCR: Modem Control Register | MCR |
| 5 | LSR: Line Status Register | LSR is read-only status |
| 6 | MSR: Modem Status Register | MSR is read-only status |
| 7 | SCR: Scratch Register | SCR |

When DLAB=1:
- offset 0 accesses DLL (Divisor Latch Low);
- offset 1 accesses DLM (Divisor Latch High).

### 7.1 DLAB is the key register-bank switch

DLAB is bit 7 of LCR. It changes the meaning of offsets 0 and 1.

When DLAB=0:
- offset 0 read = RBR;
- offset 0 write = THR;
- offset 1 = IER.

When DLAB=1:
- offset 0 = DLL;
- offset 1 = DLM.

This is why the driver must carefully control LCR.DLAB when configuring baud rate. It must also prevent the ISR from accessing aliased registers while the register bank is switched.

### 7.2 Baud-rate divisor

For a conventional 16550A UART clock of 1.8432 MHz:
```text
baud = UART clock / (16 * divisor)
divisor = UART clock / (16 * baud)
```

Equivalently, with a 115200 base baud:
```text
divisor = 115200 / requested_baud
```

The source uses:
```c
#define UART_BASE_BAUD  115200
#define UART_BAUD_RATE  9600
#define UART_DIVISOR    (UART_BASE_BAUD / UART_BAUD_RATE)
```

For 9600 baud:
```text
divisor = 115200 / 9600 = 12
```

The low byte is written to DLL and the high byte to DLM while DLAB=1.

**Important assumption:** this calculation assumes the UART's reference clock corresponds to the conventional 1.8432 MHz input clock. Confirm the actual UART clock before assuming arbitrary baud rates are accurate on another system.

### 7.3 LCR: 8N1

`UART_LCR_8N1` is `0x03`:
- word length bits select 8 data bits;
- parity disabled;
- one stop bit;
- DLAB cleared.

This driver currently supports fixed 8N1 framing.

### 7.4 LSR: status bits

Important Line Status Register bits:
- `DR` bit 0: received data available.
- `OE` bit 1: overrun error.
- `PE` bit 2: parity error.
- `FE` bit 3: framing error.
- `BI` bit 4: break interrupt.
- `THRE` bit 5: transmitter holding register/FIFO can accept data.
- `TEMT` bit 6: transmitter holding register/FIFO and shift register are empty.

**THRE and TEMT are not interchangeable.**
- THRE indicates the transmitter holding register/FIFO can accept more bytes.
- TEMT indicates the complete transmitter, including the shift register, has finished sending.

The interrupt-driven TX path uses THRE to feed the hardware. If a future operation requires confirming the final stop bit has physically left the TX pin, it must use TEMT, not merely an empty software queue or THRE.

### 7.5 FIFO control

FCR controls the hardware FIFOs. The driver:
- enables FIFO mode;
- clears RX FIFO;
- clears TX FIFO;
- uses the one-byte receive trigger setting (default trigger level).

IIR and FCR share offset 2 but have different access directions:
- read offset 2 = IIR;
- write offset 2 = FCR.

### 7.6 MCR and OUT2 discovery

MCR controls DTR, RTS, OUT1, OUT2 and loopback mode.

The driver's hardware initialization writes:
```c
UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT2
```

The important practical discovery was that setting `OUT2` was necessary for interrupt delivery on the tested PC's conventional UART/interrupt-routing configuration. OUT2 can gate the UART interrupt output toward the interrupt controller. Merely enabling UART interrupt sources in IER may not be enough if the external interrupt output is not enabled.

Treat this as a verified setup-specific discovery, not a claim that every 16550-compatible implementation has identical board-level routing.

---

## 8. Driver architecture

### 8.1 PnP driver

The custom driver registers a `struct pnp_driver` with:
- a driver name;
- a PnP ID table matching `PNP0501`;
- a `probe()` callback;
- a `remove()` callback.

The PnP core matches the device and invokes `probe()` when the device is available and resources can be claimed.

### 8.2 Character device

The driver allocates a character-device number, initializes and adds a `struct cdev`, creates a class and creates `/dev/yssh_uart`.

The userspace interface supports:
- `open()`;
- `release()`;
- `read()`;
- `write()`;
- `poll()`;
- `unlocked_ioctl()`;
- `compat_ioctl()` using `compat_ptr_ioctl`;
- `noop_llseek`.

It is a custom character device, not a complete Linux TTY/serial-core driver. It does not automatically provide the full semantics of `/dev/ttyS*`.

### 8.3 Software ring buffers

The driver uses separate RX and TX software ring buffers:
- size: 4096 bytes;
- power-of-two size;
- mask: `UART_BUF_MASK = UART_BUF_SIZE - 1`.

The ring buffer uses head, tail and count:
- producer inserts at head;
- consumer removes from tail;
- indices wrap using `& UART_BUF_MASK`.

RX path:
```text
UART RX FIFO
    |
    v
ISR reads RBR
    |
    v
RX software ring
    |
    v
wake RX wait queue
    |
    v
userspace read()
```

TX path:
```text
userspace write()
    |
    v
copy_from_user()
    |
    v
TX software ring
    |
    v
enable THRI
    |
    v
ISR writes THR/FIFO
    |
    v
UART serial shift register
    |
    v
TXD pin
```

### 8.4 Synchronization

The implementation uses:
- a spinlock for shared ring-buffer and UART register state;
- a read mutex to serialize readers;
- a write mutex to serialize writers;
- an RX wait queue for blocking readers;
- a TX wait queue for writers waiting for ring space.

The spinlock is used in interrupt-sensitive paths. The ISR cannot sleep. Mutexes are used in process context to serialize operations that may sleep.

The code uses `spin_lock_irqsave()` / `spin_unlock_irqrestore()` around shared state that is also touched by the interrupt handler. This prevents local interrupt re-entry while the lock is held and protects shared state across contexts.

Never sleep, allocate with `GFP_KERNEL`, or call a sleeping operation while holding this spinlock.

---

## 9. Interrupt-driven TX and RX

### 9.1 Interrupt registration order

The probe sequence configures the UART with UART interrupts disabled, then calls `request_irq()`, and only after successful IRQ registration enables RX interrupt sources.

Do not enable UART interrupt sources before the Linux IRQ handler has been registered. Otherwise the device may assert an interrupt before the driver can service it.

The driver requests IRQ with flags `0` (exclusive, not shared) and uses its `struct yssh_uart` pointer as `dev_id`.

### 9.2 IER interrupt sources

The relevant 16550A interrupt-enable bits include:
- RDI: Received Data Available interrupt;
- THRI: Transmitter Holding Register Empty interrupt;
- RLSI: Receiver Line Status interrupt;
- MSI: Modem Status interrupt.

The driver initially enables:
- RDI;
- RLSI.

It enables THRI when userspace queues TX data. When the TX queue becomes empty, it disables THRI to avoid continuous interrupts while the transmitter remains empty.

### 9.3 IIR interrupt causes

The ISR reads IIR repeatedly because the UART can have multiple pending interrupt causes. It handles causes in a bounded loop (`UART_ISR_LIMIT`) so a faulty or stuck device cannot trap the CPU forever inside one interrupt invocation.

Relevant causes:
- receive data available;
- receive timeout;
- receiver line status;
- transmitter holding register empty;
- modem status.

IIR is read-only at offset 2. The no-interrupt-pending bit indicates whether the UART has an interrupt cause to service.

### 9.4 RX ISR path

The RX service routine:
1. Reads LSR.
2. Counts line errors when error bits are set.
3. Checks DR.
4. Reads RBR when data is available.
5. Pushes the byte into the software RX ring.
6. Repeats until no more data is ready or its bounded drain budget is exhausted.
7. Wakes the RX wait queue after dropping the spinlock.

Reading RBR consumes a byte from the hardware FIFO.

The source has a bounded RX drain budget of 256 bytes to prevent an unbounded ISR loop.

### 9.5 TX ISR path

When THRI is reported:
1. Read LSR.
2. While THRE is set and software TX data remains:
   - pop a byte from the TX ring;
   - write it to THR;
   - re-read LSR.
3. If the software TX queue is empty, disable THRI.
4. Wake blocked writers when ring space has become available.

THRE means the holding register/FIFO can accept more data. It does not guarantee the final byte has left the shift register.

### 9.6 OUT2 lesson

During bring-up, interrupt delivery was a key hardware detail. MCR.OUT2 was included in initialization because on conventional PC UART designs it can gate the interrupt output. Preserve this bit unless a deliberate test proves it is not required on the target.

---

## 10. Source-code walkthrough: important functions and design intent

The final source snapshot available to this context is version `1.2`, module `yssh_uart16550`, with the final PnP driver name `yssh_uart16550_irq`. The exact source should be attached to any future AI conversation before requesting code edits.

### 10.1 Register wrappers

`uart_write_reg()` and `uart_read_reg()` add the assigned I/O base to a register offset and call `outb()` / `inb()`.

This keeps hardware access in one place and avoids repeating raw port arithmetic throughout the driver.

### 10.2 `yssh_set_ier_locked()`

Maintains the software shadow of IER and writes the new value to the hardware IER register. It is called with the UART spinlock held.

The shadow matters because IER is modified by multiple paths:
- probe enables RX sources;
- write path enables THRI;
- ISR disables THRI when TX queue empties;
- remove disables all UART interrupts.

### 10.3 `rx_push_locked()` / `tx_pop_locked()`

These helpers manipulate the ring buffers while the spinlock is held. They update head/tail/count and use the power-of-two mask for wrapping.

They must not be called without the locking contract respected.

### 10.4 `yssh_rx_drain_locked()`

Drains bytes from the hardware RX FIFO into the software RX ring. It checks LSR for error bits and DR, reads RBR only when data is ready, and stops when no data remains or the bounded budget is exhausted.

### 10.5 `yssh_uart_isr()`

The Linux interrupt handler:
- uses the `dev_id` pointer to recover the UART state;
- loops up to `UART_ISR_LIMIT`;
- reads IIR to identify pending causes;
- services RX, timeout, line-status, TX-empty and modem-status causes;
- protects register and ring-buffer state with the spinlock;
- wakes RX/TX wait queues after releasing the lock;
- returns `IRQ_HANDLED` if a UART interrupt cause was serviced, otherwise `IRQ_NONE`.

It is important that wait-queue wakeups are not used as a substitute for correct ring-buffer locking.

### 10.6 `yssh_uart_hw_init()`

Performs hardware initialization with UART interrupts disabled:
1. Sets DLAB=0 and disables IER.
2. Sets DLAB=1.
3. Writes DLL/DLM for the initial baud rate.
4. Writes LCR=8N1, which clears DLAB.
5. Enables and clears FIFOs.
6. Sets DTR, RTS and OUT2 in MCR.
7. Reads stale LSR/MSR state and drains stale RX bytes.

The order matters because offset 0/1 change meaning when DLAB is set.

### 10.7 `yssh_uart_enable_rx_irqs()`

Takes the spinlock and enables RDI and RLSI through the IER shadow helper. It is called only after `request_irq()` succeeds.

### 10.8 `yssh_uart_open()`

Uses `container_of(inode->i_cdev, struct yssh_uart, cdev)` to recover the containing UART object from the cdev embedded inside it. Checks the `dead` flag and stores the pointer in `file->private_data`.

### 10.9 `yssh_uart_release()`

Currently returns success without additional state changes. It does not perform reference counting. This is one reason open file descriptors must be closed before unbinding/removing the device.

### 10.10 `yssh_uart_read()`

- Returns zero for a zero-length read.
- Limits one transfer to `PAGE_SIZE`.
- Allocates a temporary kernel buffer.
- Serializes readers using `read_mutex`.
- If no RX bytes are available:
  - returns `-EAGAIN` for `O_NONBLOCK`;
  - otherwise waits interruptibly on `rx_wait`.
- Returns `-ENODEV` if the device is dead and no queued RX bytes remain.
- Removes bytes from the RX ring under the spinlock.
- Copies the temporary buffer to userspace using `copy_to_user()`.

**Known limitation:** bytes are removed from the RX ring before `copy_to_user()`. If `copy_to_user()` fails, the bytes already removed are lost. A future reliability improvement could stage/peek bytes and advance the ring tail only after a successful copy, while carefully preserving synchronization.

### 10.11 `yssh_uart_write()`

- Returns zero for a zero-length write.
- Limits one transfer to `PAGE_SIZE`.
- Copies userspace data into a temporary kernel buffer before taking the spinlock.
- Serializes writers with `write_mutex`.
- Inserts as many bytes as possible into the TX ring under the spinlock.
- Enables THRI when bytes are queued.
- For a full TX ring:
  - returns `-EAGAIN` for nonblocking mode if it cannot queue more;
  - otherwise waits interruptibly on `tx_wait`.
- Returns the number of bytes queued when any bytes were accepted.

The write call reports bytes accepted into the driver's software queue, not necessarily bytes already transmitted on the physical TXD wire.

### 10.12 `yssh_uart_set_baud()`

Validates the requested baud rate against the supported divisor calculation:
- rejects zero;
- rejects values above `UART_BASE_BAUD`;
- rejects values that do not divide `UART_BASE_BAUD` evenly;
- computes divisor;
- disables IER temporarily;
- sets DLAB;
- writes DLL and DLM;
- restores 8N1;
- restores the previous IER value;
- updates the software `baud_rate`.

The spinlock prevents the ISR from using the aliased register offsets while DLAB is active.

**Known limitation:** this function does not first wait for the software TX queue to empty and the hardware transmitter to become empty (`TEMT`). It also does not serialize against `write_mutex`. A baud change while data is queued or actively transmitting may therefore split a stream across baud settings. This should be addressed before treating dynamic baud changes as production-safe.

### 10.13 `yssh_uart_ioctl()`

Implements:
- `YSSH_UART_SET_BAUD`;
- `YSSH_UART_GET_BAUD`;
- `YSSH_UART_GET_STATUS`;
- `YSSH_UART_FLUSH_RX`;
- `YSSH_UART_FLUSH_TX`.

It uses `copy_from_user()` and `copy_to_user()` for user/kernel data transfer. Unknown ioctl commands return `-ENOTTY`.

GET_BAUD returns the driver's stored baud value. It does not read back DLL/DLM and verify the hardware's actual divisor.

GET_STATUS reports software-maintained state such as baud rate, RX overruns, line errors, RX pending count, TX pending count and dead status.

RX flush clears the software RX ring and requests a hardware RX FIFO clear.

TX flush clears the software TX ring and requests a hardware TX FIFO clear, disables THRI and wakes waiting writers.

### 10.14 `yssh_uart_poll()`

Registers both RX and TX wait queues using `poll_wait()` before inspecting the buffer state. This order avoids a missed wakeup between checking readiness and sleeping.

It reports:
- `EPOLLIN | EPOLLRDNORM` when RX data is queued;
- `EPOLLOUT | EPOLLWRNORM` when the device is alive and TX ring has space;
- `EPOLLHUP | EPOLLERR` when the device is dead.

This makes the device usable with `poll()`, `select()` and `epoll()`.

### 10.15 `yssh_uart_probe()`

The PnP probe callback is responsible for bringing the device online.

Its sequence:
1. Verifies that PnP I/O and IRQ resources exist.
2. Retrieves I/O base, I/O size and IRQ from the PnP core.
3. Allocates and initializes the driver state.
4. Initializes spinlock, wait queues and mutexes.
5. Claims the I/O region with `request_region()`.
6. Configures UART hardware with interrupt sources disabled.
7. Registers the IRQ handler using `request_irq()`.
8. Enables RX and line-status interrupt sources.
9. Allocates a character-device number.
10. Initializes and adds the cdev.
11. Creates the device class.
12. Creates `/dev/yssh_uart`.
13. Stores the state pointer using `pnp_set_drvdata()`.
14. Logs the resources and device-node name.

The error labels unwind resources in reverse order. If a later step fails, previously acquired resources are released.

The ordering of hardware initialization, IRQ registration and enabling UART interrupts is important.

### 10.16 `yssh_uart_remove()`

The PnP remove callback:
1. Retrieves driver state from PnP drvdata.
2. Marks the device dead.
3. Wakes blocked RX and TX waiters.
4. Disables UART interrupt sources under the spinlock.
5. Frees the IRQ.
6. Destroys the device node and class.
7. Deletes the cdev and unregisters the device number.
8. Releases the I/O-port region.
9. Clears PnP drvdata.
10. Frees the structure.

**Critical lifetime limitation:** the current implementation does not retain the structure with `kref` or another reference-counting scheme while file descriptors are open. An open file's `private_data` still points to the structure. Close every process using `/dev/yssh_uart` before unbinding the PnP device or unloading the module. Do not test hot-unbind with an open file descriptor.

### 10.17 PnP driver registration and module lifecycle

`yssh_uart_driver` connects the driver name, PnP ID table, probe callback and remove callback.

`yssh_uart_init()` registers the PnP driver using `pnp_register_driver()`.

`yssh_uart_exit()` unregisters it using `pnp_unregister_driver()`.

`module_init()` and `module_exit()` connect these functions to module load/unload.

The module metadata records GPL license, author, description and version 1.2.

---

## 11. ioctl ABI

The driver uses ioctl command definitions based on a magic value and command number. The baud-rate setters/getters use `__u32` payloads. The status ioctl uses a status structure.

The known command names are:
```c
YSSH_UART_SET_BAUD
YSSH_UART_GET_BAUD
YSSH_UART_GET_STATUS
YSSH_UART_FLUSH_RX
YSSH_UART_FLUSH_TX
```

The exact macro values and status structure layout must be taken from the current source/header, not reconstructed from this list.

General ioctl design lessons:
- use `_IO`, `_IOR`, `_IOW` or `_IOWR` appropriately;
- use fixed-width UAPI types such as `__u32`;
- validate user pointers and copy data with `copy_from_user()` / `copy_to_user()`;
- return `-ENOTTY` for unsupported commands;
- keep userspace and kernel structure layouts consistent;
- consider 32-bit compat behavior if supporting 32-bit userspace on a 64-bit kernel.

---

## 12. Build and module commands

### 12.1 Build dependencies

```bash
sudo apt update
sudo apt install build-essential linux-headers-$(uname -r)
```

Check kernel version and headers:
```bash
uname -r
ls -l /lib/modules/$(uname -r)/build
```

### 12.2 Makefile pattern

The documented Makefile pattern is:
```makefile
obj-m += yssh_uart16550.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean

.PHONY: all clean
```

The source filename and object target must agree.

Build:
```bash
make
```

Clean:
```bash
make clean
```

Load the module after the PnP device is no longer bound to the in-tree serial driver:
```bash
sudo insmod yssh_uart16550.ko
```

Check:
```bash
lsmod | grep yssh_uart16550
ls -l /dev/yssh_uart
dmesg | tail -40
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Remove only after closing all userspace FDs:
```bash
sudo rmmod yssh_uart16550
```

### 12.3 Unbind/rebind commands

Unbind in-tree PnP serial driver:
```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

Rebind it after removing the custom driver:
```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/bind
```

Before using these commands, verify the current driver path:
```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

If the custom driver is currently bound, its path should be used for any custom-driver unbind operation. Never assume the device is bound to `serial` at every point in the workflow.

---

## 13. Userspace I/O semantics

### 13.1 Blocking read

A blocking read waits on `rx_wait` until RX data becomes available or the device is marked dead. It returns once at least one byte is available, up to the requested amount and the implementation's per-call `PAGE_SIZE` cap.

### 13.2 Nonblocking read

With `O_NONBLOCK`, an empty RX queue returns `-EAGAIN` rather than sleeping.

### 13.3 Blocking write

A write copies userspace bytes into the driver's TX ring. If the ring fills, it waits on `tx_wait` for the ISR to remove bytes and free space.

The return value is the number of bytes queued into the software buffer. It is not a guarantee that all those bytes have physically completed transmission.

### 13.4 Nonblocking write

With `O_NONBLOCK`, if no more bytes can be queued because the ring is full, the operation returns `-EAGAIN` if no bytes were accepted. If some bytes were queued, the function returns the accepted byte count.

### 13.5 poll/select/epoll

`poll()` reports RX readiness when the RX ring contains data, and TX readiness when the TX ring has space. This is a readiness indication, not a reservation: another writer can fill the queue before a subsequent write call.

---

## 14. Development and debugging history

This section preserves the debugging lessons available from the project record. It does not claim to be a complete transcript of every terminal session.

### 14.1 Earlier polling-based prototype

An earlier source snapshot was a polling-based character driver, before the final interrupt-driven version.

That prototype used:
- `uart_wait_lsr()`;
- a one-second timeout (`UART_TIMEOUT_MS 1000`);
- a direct polling check of LSR before transmission;
- hardcoded I/O base and IRQ constants in its early design.

A recorded test produced:
```text
TIMEOUT waiting for LSR mask=0x20, last LSR=0x00, I/O base=0x3F8
```

This meant the expected THRE status bit was never observed by that prototype during the timeout. It was a useful symptom, not proof of one specific root cause.

The lesson: do not assume that a UART is correctly initialized merely because the I/O port is known. Check register access, hardware ownership, DLAB state, UART clock assumptions, initialization order and the actual status values.

The final driver moved to an interrupt-driven design and performs a more structured initialization path.

### 14.2 PnP ownership and resource conflict

The in-tree serial driver already managed the PnP UART. The custom driver needed the device unbound from the in-tree driver before it could claim the I/O region.

A `Device or resource busy` error during binding is consistent with another driver or resource owner already holding the port range. Check current sysfs binding and resource ownership rather than repeatedly loading modules.

### 14.3 IRQ bring-up and MCR.OUT2

The final driver explicitly sets MCR DTR, RTS and OUT2. The OUT2 bit is important on conventional PC UART wiring because it can gate the UART interrupt output. This was retained as a hardware initialization requirement after interrupt bring-up investigation.

### 14.4 UART register offsets are not all unique registers

A common source of confusion is that offsets 0, 1 and 2 are aliases:
- offset 0 read/write changes between RBR/THR and DLL;
- offset 1 changes between IER and DLM;
- offset 2 read/write changes between IIR and FCR.

DLAB and read/write direction matter. Always reason about the current LCR state before interpreting a register access.

### 14.5 TX interrupt must be disabled when queue is empty

THRE can remain asserted when the transmitter holding register/FIFO is empty. If THRI remains enabled with no software data to send, the UART can repeatedly interrupt. The ISR therefore disables THRI when the software TX queue becomes empty.

### 14.6 Separate hardware, kernel and electrical troubleshooting

If data does not move, investigate in layers:
1. Is the correct PnP device present?
2. Is the correct driver bound?
3. Has the I/O region been claimed?
4. Is the UART initialized and is DLAB cleared after divisor programming?
5. Is the interrupt registered and enabled?
6. Is MCR.OUT2 set where required?
7. Is the physical DB9 signal actually RS-232?
8. Is the MAX3232 wired in the correct direction?
9. Are TX and RX crossed correctly?
10. Is signal ground common?
11. Do both UART endpoints use matching framing?
12. Is another process or console using the serial device?

Do not change the kernel ISR to solve an electrical-level mismatch. Do not change the MAX3232 wiring to solve a PnP resource conflict.

---

## 15. Known limitations and engineering risks

These are limitations of the recorded version 1.2 implementation.

### 15.1 Device lifetime / open file descriptors

The driver does not use `kref` or equivalent reference counting for the `struct yssh_uart` object. `open()` stores a raw pointer in `file->private_data`. The remove callback frees the object.

Therefore, all userspace file descriptors must be closed before unbind/remove/module unload. A future version should implement safe lifetime management.

### 15.2 RX data loss on copy fault

`read()` removes bytes from the RX ring before calling `copy_to_user()`. If the copy fails, bytes already removed are lost. Improve by staging/peeking and committing ring-tail advancement only after successful copying, with correct locking.

### 15.3 Baud change while TX is active

`set_baud()` does not wait for:
- the software TX ring to become empty; and
- LSR.TEMT to indicate that the hardware transmitter has completed the final byte.

It also does not serialize the operation with `write_mutex`. A robust implementation should define a clear baud-change policy and prevent a stream from being split across two baud rates.

### 15.4 GET_BAUD is software state

GET_BAUD returns the driver's stored `baud_rate`. It does not read DLL/DLM to verify the hardware's current divisor.

### 15.5 Fixed 8N1 framing

The driver does not currently expose configurable:
- data-bit width;
- parity;
- stop-bit count.

### 15.6 No RTS/CTS flow control

The driver sets DTR and RTS in MCR, but does not implement CTS/RTS hardware flow control.

### 15.7 No DMA

The implementation uses interrupt-driven FIFO servicing, not DMA.

### 15.8 Not integrated with Linux serial core / TTY

The character device is a custom byte-stream interface. It does not provide the full Linux serial-core/TTY behavior, termios configuration, standard tty line discipline or the mature features of the in-tree 8250 driver.

### 15.9 Clock assumption

The baud divisor calculation assumes a conventional 1.8432 MHz UART reference clock (115200 base baud). Verify the actual clock if adapting to different hardware.

### 15.10 Interrupt service limits and error accounting

The ISR and RX drain have bounded loops. This prevents unbounded time in interrupt context but requires careful handling if the hardware continuously reports pending causes. Review the exact implementation before changing the bounds.

---

## 16. Useful commands for a fresh AI debugging session

Ask the user to run these on the target machine and provide the output when hardware state matters.

```bash
# Kernel / OS
uname -a
cat /etc/os-release

# PnP device and ID
ls -l /sys/bus/pnp/devices/
cat /sys/bus/pnp/devices/00:00/id

# Assigned resources
cat /sys/bus/pnp/devices/00:00/resources

# Current driver binding
readlink -f /sys/bus/pnp/devices/00:00/driver

# Existing serial driver view
cat /proc/tty/driver/serial

# Kernel serial/PnP logs
dmesg | grep -iE 'serial|ttyS|8250|pnp|yssh_uart'

# Module and character node
lsmod | grep yssh_uart
ls -l /dev/yssh_uart

# Resource ownership
cat /proc/ioports | grep -i -E 'serial|03f8'
```

Useful commands for checking DB9 and transceiver hardware should be performed with appropriate electrical caution. Do not use a logic analyser or microcontroller input directly on an RS-232 signal without a suitable transceiver or probe rated for the signal.

---

## 17. The two UART projects must remain distinct

| Topic | Dell OptiPlex 7060 | Raspberry Pi 4B |
|---|---|---|
| UART | 16550A-compatible | PL011 (and mini UART also investigated) |
| CPU/platform | x86-64 Intel PC | ARM BCM2711 SoC |
| Discovery | ACPI/PnP | Device Tree/AMBA |
| Access | Port I/O | MMIO |
| Register APIs | `inb()` / `outb()` | `ioremap`/managed mapping, `readl()`/`writel()` |
| Example address | I/O base `0x3F8` | UART3 MMIO base observed `0xFE201600` |
| Register model | DLAB and aliased offsets | Separate PL011 register map |
| External connector in this project | DB9 RS-232 | 40-pin header logic UART |

Do not apply Raspberry Pi PL011 register offsets or Device Tree overlay steps to the Dell driver. Do not apply Dell PnP IDs, DB9 pin numbers, `inb()`/`outb()` or 16550A DLAB logic to the Raspberry Pi PL011 driver.

---

## 18. How another AI should continue the project

When asked to modify or extend the driver:

1. Inspect the current source file and Makefile first. The final known source snapshot is version 1.2, but the repository may have changed.
2. Confirm the running kernel and matching headers.
3. Confirm the PnP device ID, resource range and IRQ from sysfs.
4. Confirm which driver currently owns the PnP device.
5. Do not unbind the in-tree driver until the user understands the effect and has a way to restore it.
6. Ensure all userspace file descriptors are closed before unbinding/removing the current custom driver.
7. Preserve the probe sequence: claim resource, initialize with IER disabled, request IRQ, then enable UART interrupt sources.
8. Preserve correct DLAB sequencing and protect aliased register accesses from the ISR.
9. Preserve OUT2 unless a measured test on the target demonstrates a different requirement.
10. Do not confuse THRE with TEMT.
11. Keep ISR code bounded and non-sleeping.
12. Do not call sleeping APIs while holding the spinlock.
13. Keep userspace data transfer behind `copy_from_user()` and `copy_to_user()`.
14. Treat the current lifetime, read-copy, baud-change and hardware-flow-control limitations as real engineering issues.
15. Explain proposed changes function by function and describe their impact on concurrency, interrupt behavior and hardware state.
16. After a successful test, record the exact command, output, kernel version and source revision in this context file.

---

## 19. Reference material

Use the documentation matching the hardware and kernel version.

### Linux kernel
- Linux kernel documentation: https://docs.kernel.org/
- Linux driver API documentation: https://docs.kernel.org/driver-api/
- Linux serial driver documentation: https://docs.kernel.org/driver-api/serial/
- Linux PnP subsystem source: https://github.com/torvalds/linux/tree/master/drivers/pnp
- Linux 8250 serial driver source: https://github.com/torvalds/linux/tree/master/drivers/tty/serial/8250
- Linux 8250 PnP driver source: https://github.com/torvalds/linux/blob/master/drivers/tty/serial/8250/8250_pnp.c

### Hardware
- 16550A-compatible UART datasheet or technical reference for the actual controller implementation.
- MAX3232 datasheet for RS-232 electrical levels, supply range, logic compatibility and charge-pump capacitor requirements.
- Dell OptiPlex 7060 service documentation for the onboard serial-port configuration and connector.

---

## 20. Provenance and accuracy note

This document was assembled from the available Dell UART README, the final version 1.2 source snapshot and recorded debugging material. It captures the confirmed target resources, driver architecture, register behavior, MAX3232/DB9 interface, important implementation limitations and selected historical debugging observations.

It is not a perfect transcript of every investigation. In particular, do not assume that every earlier prototype behavior belongs to the final interrupt-driven source. The polling timeout is explicitly historical. The final source and current logs take precedence for implementation-specific questions.

When a new AI session begins, attach:
1. this `AI_CONTEXT.md`;
2. the current `yssh_uart16550.c`;
3. the current `Makefile`;
4. relevant `dmesg`, PnP resource and test output.

The AI should update this file when new facts are verified, rather than silently rewriting project history.
