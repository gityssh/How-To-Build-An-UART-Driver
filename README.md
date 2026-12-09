# How-To-Build-An-UART-Driver

A practical guide to understanding and building a Linux UART device driver from scratch.

## Introduction
- What is a device driver?
- How does a CPU communicate with hardware?
- What is a hardware resource?
- What we are building and what hardware we will use
- Prerequisites: UART fundamentals and basic Linux knowledge

## Step 01: Hardware Investigation
Understand what hardware is present in a system and how Linux discovers it.

- Identifying the UART controller using datasheets and system information
- Hardware discovery on Raspberry Pi: Device Tree
- Hardware discovery on Dell PC: BIOS/UEFI, ACPI and PnP
- Understanding how hardware appears in `/sys`
- Identifying the UART controller and its resources
- Comparing the two systems

## Step 02: How the CPU Accesses Hardware
Understand how the CPU communicates with peripheral registers.

- CPU, peripherals and hardware interconnects
- Memory-Mapped I/O (MMIO)
- Port-Mapped I/O (PMIO)
- Physical addresses and virtual addresses
- Mapping hardware registers into kernel address space
- Linux register-access functions
- Comparing the Raspberry Pi and Dell UART access methods

## Step 03: Linux Kernel Modules and Building a Driver
Understand the basic structure of a Linux kernel module and how to build it.

- What is a kernel module?
- Kernel space and userspace
- Module initialization and cleanup
- `module_init()` and `module_exit()`
- Kernel module compilation
- Understanding Kbuild and Makefiles
- Loading and unloading modules
- Kernel logs and debugging basics

## Step 04: Linux Device Model and Driver Binding
Understand how Linux represents hardware and connects it with drivers.

- Linux device model
- Devices, drivers and buses
- Device registration and driver matching
- Driver `probe()` and `remove()` functions
- Understanding driver binding and unbinding
- Reading hardware resources from the device
- Requesting and releasing hardware resources
- Comparing AMBA and PnP device handling

## Step 05: Understanding UART Hardware and Registers
Understand the UART controller itself before writing code to operate it.

- UART controller architecture
- UART register layout
- Register offsets and their purpose
- Transmitter and receiver
- Line Control Register (LCR)
- Line Status Register (LSR)
- Divisor Latch and DLAB
- FIFO registers
- Differences between PL011 and 16550A

## Step 06: Configuring the UART
Learn how to initialize and configure a UART controller through its registers.

- UART initialization sequence
- Setting the baud rate
- Configuring data bits, parity and stop bits
- Enabling and configuring FIFOs
- Configuring interrupts
- Understanding the configuration differences between PL011 and 16550A

## Step 07: Polling-Based UART Communication
Implement basic transmission and reception by continuously checking hardware status.

- Understanding polling
- Transmitting data
- Receiving data
- Checking UART status registers
- Handling basic errors
- Testing communication

## Step 08: Interrupt-Driven UART Communication
Understand and implement interrupt-based UART communication.

- What are hardware interrupts?
- Interrupt handling in Linux
- Registering an interrupt handler
- UART interrupt sources
- Transmit and receive interrupts
- Interrupt status and acknowledgement
- Testing interrupt-driven communication

## Step 09: Communicating With the Driver From Userspace
Understand how applications interact with a device driver.

- Kernel space and userspace communication
- Character devices
- Device nodes and major/minor numbers
- File operations
- `open()`, `read()`, `write()` and `ioctl()`
- Testing the driver from a userspace application
- Introduction to the Linux TTY and serial core subsystems

## Step 10: Making the Driver Reliable
Improve the driver and understand the issues that appear beyond basic communication.

- Synchronization and shared data
- Spinlocks and mutexes
- Buffer management
- Handling errors and edge cases
- Resource cleanup
- Testing and debugging
- Comparing the custom driver with existing Linux UART drivers

## Appendix
- Useful Linux commands
- Important kernel APIs
- Hardware datasheets and technical references
- Troubleshooting notes
- Glossary of important terms



#


# How-To-Build-An-UART-Driver
If you want to build your own linux driver from scratch, specifically a UART driver then this repo will guid you through all the steps required to build an UART driver from scratch on a linux environment. This not only involves code ad it's explanation but the whole linux subsystems which are related to device driver as well. We have used two different hardware for explanation in this as examples. One is a Raspberry PI 4 B with Raspberry PI OS on it. And second is a Dell desktop PC with intel i7 CPU which is running Ubuntu Linux OS.
Raspberry Pi4B SoC(BCM2711) has UART PL011 hardware.
And Dell Intel PC has UART 16550A hardware.
This two examples are especially gonna be helpful for our understanding of device drivers and how linux environment manages different hardware peripherals differently which are connected to the CPU in different ways as well. One is inbuilt in the SoC itself and other is separate peripheral from the CPU somewhere on the motherboard.  

# Introduction
Before going into steps to build a UART driver let's first understand what a device driver, What is a hardware resource, and how that hardware like UART is connected to CPU in different systems. If you have no idea about UART and etc. You need to understand those things first. This guid suppossed to be read by people who have more than enough idea about UART in general. And if you already have worked with UART modules with microcontrollers before then it would be great.
To know more and learn about UART you can follow this exercise(This will be very valuable if you do it!): `link-to-my-baremetal-uart-repo`


So if you have done with the bare metal exercise for UART then, We are gonna understand some more things now in context of device drivers - some new terms. So mostly any microcontroller or a SoC will have a UART communication support, it is nothing but a dedicated chip installed alongside the CPU with the SoC/Microcontroller. and the CPU will be connected to this chip using some bus. Remember UART hardware works on its own. It will handle everything on it's own between two hardware the two UART chip/peripheral will communicate between each other automatically. We just have to configure them and write-read data on them. Once we do that, those two UART hardwares will handle everything on there own. And how to do it? How to configure those UART chips/peripherals at both ends? USING REGISTERS! Yes inside these chips they will have registers we can right bits to, And based on that the UART hardware will behave. Let me elaborate on that...I mean why this UART hardware given us simply Registers!!! to interact with the UART chip.


So, not only UART any complex hardware like an sensor, or an chip module, or an Uart chip as well will have very complicated hardware implementation internally. And they want to give a way or we can say abstract it away by using the user(Us) the ability to control that hardware using simple 8-bit registers. So we can just write something to that particular register and that chip will behave accordingly, For whatever behaviour that register was meant for. It's basically hardware abstraction. And it is great because now we don't have to worry about why that hardware is doing, all we have to do is interact with those registers. For every chip like UART they will have an documentation to follow. That's how we will know what register bit will do what...
[Follow this link to know more](https://www.wevolver.com/article/uart-protocol-understanding-serial-communication-for-engineers)


*Now,
There are 10 major steps we need to go through to build the UART driver from scrach on an linux environment.
We will see each one by one.*










# Step 01: Hardware Investigation

To build a device driver for a hardware we need to understand which exact hardware we have for which we are supposed to build a device driver for! To do that we need to investigate things first using mostly datasheet or using simple commands or looking into the device tree blob(What it is exactly we will see soon).


For an SoC like BCM2711 just go through the datasheet, you will find all the hardware peripherals available on that SoC. And for a desktop PC you need to mostly investigate through terminal. Which I will tell now wait.
The `/sys/bus/...` is the directory we need to go through in order to manually investigate the hardware resource we have, I mean which UART hardware we have we need to figure out. Because there are many UART chips in market. We need to know which one our SoC have. So let's do it and let's do it for both raspberry PI4B and that Dell PC so we will understand almost all ways there are. What I mean is, different UART chips could be there and we need to figure out not only what UART chip is there but how it is connected to the CPU as well. How it is connected mean by what bus internally. Because there could be multiple ways the connection can be made and everyone had there own ways of doing things.
For example raspberry pi4b SoC(BCM2711) uses `AMBA` bus to connect it's internal UART chip and the CPU. The Dell intel PC connects it's UART chip using `ACPI` bus. So we have to consider that as well. How we will know this? We have to search for the exact PC or SoC we have using simply internet or datasheets.


For raspberry pi4b because it has arm SoC it uses `AMBA` bus to connect the UART hardware. And the Dell pc has ACPI connections and ecosystem to connect the UART hardware to CPU. So with this info we need to search into the respective `/sys/` directory. For raspberry pi4b into the `/sys/bus/amba/` there you will find out all the peripherals connected via amba bus. There you will find out the UART hardware resource with some directory like `serial@...` etc. and in the Dell PC you can have other names like `00:00` which is connected via `ACPI` - `PnP` bus. But those hardware resources will be there only if you have enabled the respective hardware in in device tree first. Let me explain.
First let me tell you about device tree, and How and why we have to change the `config.txt` file in `/boot/firmware/` directory.


### Device Tree
About device tree, So we could have different hardware in the SoC or any micro-controller(PC) so the linux kernel must know exactly what hardware and what registers, base addresses we have for a this particular computer at this time, because there are many and linux works on all. So device tree is something which holds information about hardware peripherals we have. The `dts` files holds that information. In general it looks like this,
```
serial@fe201600 {
    compatible = "arm,pl011", "arm,primecell";
    reg = <0xfe201600 0x1000>;
    interrupts = <...>;
    status = "okay";
};
```
This then is converted to `.dtb` files which is read by boot firmware at booting time. And whatever is there in the dtb files according to there status(enabled or disabled) they linux will recognise it then it will populate that hardwaare in linux in /sys/ directory. And we call it as a `Hardware resource`.
For example in raspberry pi4b if we want to enable a hardware like `UART3` we first have to make changes in `/boot/firmware/config.txt` we just have to write something like,
```
dtoverlay=uart3
```
that's it then after reboot the linux will add this configs to device tree - dtb files then that hardware resource will appear in `/sys/` directory. Yes it will happen just like that, Thanks to linux kernel all this happens with such ease. (Let me explain what is hardware resource and how to use it later.) 
And one interesting thing to notice here is that this happens for mainly for SoC like the raspberry pi has. For the Dell intel PC things work little differently but thanks to linux kernel we will have to interact with a hardware resurce the same way like we do for Dell PC(Micro-controller) or SoC(Raspberry pi). I will explain the interaction after this wait.
So for PCs like Dell intel in our example, there they don't enable disable hardware using device tree etc. They do that using BIOS firmware. And linux will recognise that and to us it will create an abstraction.

We no need to go too deep into Device trees. This much information is enough. 


Before writing a device driver, we first need to identify the exact hardware we are dealing with.

A system may have several UART controllers, and different systems can use completely different UART hardware. Even if two controllers perform the same basic function, their registers, configuration procedures and hardware interfaces may be different.

For this guide, we will investigate two systems:

1. Raspberry Pi 4B with the BCM2711 SoC and PL011 UART controller.
2. Dell OptiPlex 7060 with an Intel processor and a 16550A-compatible UART controller.

Our goal is to identify:

- Which UART controller is present.
- How Linux discovers and represents that hardware.
- Which bus or device framework Linux uses for it.
- What hardware resources are assigned to it.

Let's start with the Raspberry Pi.

## 1.1 Hardware Discovery on Raspberry Pi 4B

The Raspberry Pi 4B uses the BCM2711 SoC. It contains several hardware peripherals, including UART, SPI, I2C, GPIO and other controllers.

The BCM2711 uses the AMBA family of interconnects for communication between its internal peripherals and the processor. Linux also has an AMBA bus framework to represent and manage devices belonging to this bus.

But how does Linux know which peripherals are available on a particular board?

This is where **Device Tree** comes in.

### Device Tree

Device Tree is a hardware description mechanism. It provides the Linux kernel with information about the hardware present in a system.

A Device Tree can describe things such as:

- Hardware peripherals available on the board.
- Register address ranges.
- Interrupt information.
- Clock connections.
- GPIO connections.
- Hardware relationships and other configuration details.

Without this information, the kernel would need board-specific hardware details to be hardcoded into its source code. Device Tree provides a more flexible way to describe different hardware configurations.

Device Tree source files generally use the `.dts` and `.dtsi` extensions. These are compiled into a binary format called a Device Tree Blob (`.dtb`).

Here is a simplified example of a UART node:

```dts
serial@fe201600 {
    compatible = "arm,pl011", "arm,primecell";
    reg = <0xfe201600 0x1000>;
    interrupts = <...>;
    status = "okay";
};
```

Let's understand the important properties:

- `serial@fe201600`: The node name. The address after `@` identifies the unit address.
- `compatible`: Identifies the hardware type so that Linux can find a suitable driver.
- `reg`: Describes the register address range and its size.
- `interrupts`: Describes the interrupt information.
- `status`: Indicates whether the device is available. `"okay"` generally means enabled, while `"disabled"` means it is not enabled.

This is only a simplified example. The actual Device Tree can contain additional properties and information.

### Enabling UART3 using a Device Tree Overlay

On the Raspberry Pi, the boot firmware reads the base Device Tree and applies any requested overlays before passing the resulting hardware description to the Linux kernel.

We can use this mechanism to enable additional hardware.

For example, to enable UART3, edit:

```bash
sudo nano /boot/firmware/config.txt
```

Add:

```ini
dtoverlay=uart3
```

Save the file and reboot.

The Raspberry Pi firmware applies the overlay to the Device Tree. The updated Device Tree is then passed to Linux during boot.

Linux reads this hardware description and registers the available devices with the appropriate device framework.

As a result, the UART3 controller can appear in the Linux device model.

**Important:** The overlay does not create a UART controller. The hardware already exists inside the SoC. The overlay tells the system how to describe and enable that hardware.

### Inspecting the Device Tree

Linux exposes the active Device Tree through:

```bash
/sys/firmware/devicetree/base/
```

We can inspect its contents directly.

To convert the active Device Tree into a readable DTS file, use:

```bash
dtc -I fs -O dts \
-o running-device-tree.dts \
/sys/firmware/devicetree/base
```

We can then search for UART nodes:

```bash
grep -in -A 15 -B 5 'serial@' running-device-tree.dts
```

This helps us verify which UART controllers are described in the Device Tree currently used by Linux.

### Finding UART Devices in Linux

Now let's look at how Linux represents these peripherals.

Run:

```bash
ls /sys/bus/amba/devices/
```

On our Raspberry Pi 4B, we observed entries such as:

```text
fe201000.serial
fe201600.serial
```

These are Linux device-model entries for UART controllers represented through the AMBA framework.

In our experiment, `fe201600.serial` corresponds to the UART3 controller we enabled.

We can also inspect the available AMBA drivers:

```bash
ls /sys/bus/amba/drivers/
```

We should find the existing PL011 driver:

```text
uart-pl011
```

This is an important observation: Linux already has a driver for this UART controller.

We will study how Linux connects devices to their drivers in a later step.

For now, we have identified our UART hardware and found how Linux represents it.

## 1.2 Hardware Discovery on Dell OptiPlex 7060

Now let's investigate the Dell PC.

Unlike our Raspberry Pi example, we are dealing with an x86 desktop system. Its hardware configuration is generally described to Linux through firmware interfaces such as ACPI.

### ACPI and PnP

ACPI stands for Advanced Configuration and Power Interface.

It is a firmware interface that provides the operating system with information about hardware devices, their resources, power management and configuration.

For example, firmware can describe a serial port and provide information about its assigned I/O port range and interrupt.

Linux can use this information through its Plug and Play (PnP) framework to identify and represent supported devices.

Remember the distinction:

- ACPI provides hardware description and configuration information.
- PnP is a Linux framework that represents and manages certain discoverable devices.
- Neither ACPI nor PnP is the physical electrical connection between the UART and the processor.

### Finding the UART Device

On our Dell OptiPlex 7060, we can inspect the PnP devices using:

```bash
ls /sys/bus/pnp/devices/
```

We observed an entry:

```text
00:00
```

This is the Linux device name assigned to the PnP device. It is not the UART's I/O address or COM port number.

Let's inspect it:

```bash
ls /sys/bus/pnp/devices/00:00/
```

We can find several entries, including:

```text
driver
id
power
subsystem
resources
uevent
```

The `id` file tells us the hardware identifier:

```bash
cat /sys/bus/pnp/devices/00:00/id
```

Output:

```text
PNP0501
```

`PNP0501` is a Plug and Play identifier commonly associated with a standard 16550A-compatible serial port.

This gives us a useful clue about the UART controller in our system.

### Finding the Hardware Resources

Now let's inspect the resources assigned to this device:

```bash
cat /sys/bus/pnp/devices/00:00/resources
```

On our Dell PC, we observed:

```text
state = active
io 0x3f8-0x3ff
irq 4
dma disabled
```

Let's understand what this means:

| Resource | Meaning |
|---|---|
| `state = active` | The device is active according to the PnP resource information. |
| `io 0x3f8-0x3ff` | The UART has an assigned I/O port range. |
| `irq 4` | The UART is assigned interrupt line 4. |
| `dma disabled` | No DMA resource is assigned through this PnP description. |

The I/O port range tells us that the UART occupies eight I/O ports, starting at `0x3F8`.

We will understand what I/O ports are and how the CPU accesses them in Step 02.

### Checking the Existing Driver

We can also check which driver is currently associated with this device:

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

On our system, the device was initially managed by the existing Linux serial driver.

This confirms that Linux has already discovered the UART and connected it to an existing driver.

We can also inspect the serial port information using:

```bash
cat /proc/tty/driver/serial
```

Our Dell UART was identified as:

```text
0: uart:16550A port:000003F8 irq:4
```

This gives us another confirmation that the system is using a 16550A-compatible UART at I/O port `0x3F8`, with IRQ 4.

## 1.3 Comparing Both Systems

We have now investigated both systems and identified their UART controllers.

Here is a comparison of what we discovered:

| Feature | Raspberry Pi 4B | Dell OptiPlex 7060 |
|---|---|---|
| Architecture | ARM | x86-64 |
| Processor / SoC | BCM2711 | Intel processor |
| UART controller | PL011 | 16550A-compatible |
| Hardware description | Device Tree | ACPI firmware information |
| Linux device framework | AMBA | PnP |
| Device entry observed | `fe201600.serial` | `00:00` |
| Register access type | MMIO | Port I/O |
| Register base / range | `0xFE201600` | `0x3F8-0x3FF` |
| Interrupt | Described by Device Tree | IRQ 4 |

Notice that both systems have UART controllers, but the way Linux discovers and represents them is different.

The Raspberry Pi uses Device Tree information to register the UART through the AMBA framework.

The Dell PC uses firmware-provided information, including ACPI, and Linux represents the serial device through its PnP framework.

This is one of the important things to understand when writing device drivers: **we cannot assume that every device is discovered or represented in the same way.**

## 1.4 What We Learned

After investigating both systems, we have identified the UART controllers and some of their hardware resources.

We now know:

- Which UART controller we are working with.
- How the hardware is described to Linux.
- Which Linux device framework represents the hardware.
- Where to find the device information in `/sys`.
- Which resources are assigned to each UART.

We have not yet accessed the UART registers or written any driver code.

That is what we will explore in the next step: how the CPU actually accesses hardware registers, and how Linux provides APIs to do it.

## References and Further Reading

The following resources provide additional information about the hardware discovery mechanisms and Linux interfaces discussed in this step.

### 1. Raspberry Pi and Device Tree

- [Raspberry Pi Configuration Documentation](https://www.raspberrypi.com/documentation/computers/configuration.html)  
  Official documentation covering Raspberry Pi configuration and UART Device Tree overlays.

- [Raspberry Pi config.txt Documentation](https://www.raspberrypi.com/documentation/computers/config_txt.html)  
  Explains `config.txt`, the `dtoverlay` option and how firmware applies Device Tree overlays.

- [Linux and the Devicetree](https://docs.kernel.org/devicetree/usage-model.html)  
  Explains how the Linux kernel uses Device Tree to identify hardware, obtain configuration information and register devices.

- [Raspberry Pi Device Tree Overlays](https://github.com/raspberrypi/firmware/blob/master/boot/overlays/README)  
  A detailed reference for available Raspberry Pi overlays, including `uart2`, `uart3`, `uart4` and `uart5`.

### 2. ACPI and Hardware Discovery

- [ACPI Specification: Device Configuration](https://uefi.org/specs/ACPI/6.6/06_Device_Configuration.html)  
  Official specification explaining ACPI device identification and resource information, including `_HID` and `_CRS`.

- [Linux Kernel Documentation: ACPI-Based Device Enumeration](https://docs.kernel.org/firmware-guide/acpi/enumeration.html)  
  Explains how Linux discovers devices described through ACPI and represents them in the Linux device model.

- [Linux Kernel Documentation: ACPI Information](https://docs.kernel.org/PCI/acpi-info.html)  
  Provides additional information about how Linux uses ACPI firmware information.

### 3. PnP and UART Identification

- [Linux 8250 PnP Driver Source](https://github.com/torvalds/linux/blob/master/drivers/tty/serial/8250/8250_pnp.c)  
  The actual Linux kernel source for the 8250 serial driver's PnP support. It includes the `PNP0501` identifier for generic 16550A-compatible serial ports.

- [UEFI Specification: ACPI Device Identification](https://uefi.org/specs/UEFI/2.10/10_Protocols_Device_Path_Protocol.html)  
  Explains ACPI identifiers such as `_HID` and `_UID`, including the `PNP0501` serial-port identifier.

### 4. Linux sysfs and Device Model

- [The Linux sysfs Filesystem](https://docs.kernel.org/filesystems/sysfs.html)  
  Explains how Linux exposes kernel objects and device relationships through `/sys`, including the `devices` and `bus` directories.

### 5. AMBA

- [What is AMBA? - Arm](https://developer.arm.com/community/arm-community-blogs/b/architectures-and-processors-blog/posts/what-is-amba)  
  An introduction to Arm's Advanced Microcontroller Bus Architecture and its role in connecting hardware components.

- [Linux Kernel: AMBA Bus Header](https://github.com/torvalds/linux/blob/master/include/linux/amba/bus.h)  
  Useful when exploring how Linux represents and manages AMBA devices.

---

**Tip:** The Linux kernel documentation and source code are especially useful when moving from understanding hardware discovery to actually writing a device driver.







# Step 02: How the CPU Accesses Hardware

In Step 01, we identified two UART controllers:

- Raspberry Pi 4B: PL011 UART, represented through the AMBA framework, with an MMIO register range.
- Dell OptiPlex 7060: 16550A-compatible UART, represented through the PnP framework, with an I/O port range of `0x3F8–0x3FF`.

Now comes an important question:

**We know where the UART hardware is and how Linux identifies it. But how does the CPU actually communicate with it?**

Remember, our goal is to write a Linux device driver. Eventually, our driver needs to configure the UART, check its status, transmit data and receive data. To do that, it must read and write the UART's hardware registers.

But the CPU cannot simply access a peripheral register in the same way it accesses an ordinary C variable. Hardware registers have specific access mechanisms, and Linux provides special APIs for them.

In this step, we will understand those mechanisms.

## 2.1 CPU, Peripherals and Hardware Interconnects

Let's first understand how the CPU communicates with peripherals.

A computer contains many hardware components: CPU cores, RAM, UART controllers, GPIO controllers, USB controllers, storage controllers and so on.

These components need a way to communicate with each other. They are connected through hardware interconnects.

An interconnect provides the communication paths between components. It carries information such as addresses, data and control signals.

For example, when the CPU wants to access a UART register, it performs a read or write operation. The hardware interconnect and address-decoding logic route that operation to the appropriate peripheral.

A simplified view looks like this:

```text
                 CPU
                  |
          Hardware Interconnect
                  |
          Address / Control Logic
                  |
          -----------------------
          |          |          |
         RAM        UART       GPIO
                    |
              UART Registers
```

This is a simplified conceptual diagram. Actual systems can have multiple interconnects, bridges and bus controllers between the CPU and peripherals.

### AMBA and other interconnects

On the Raspberry Pi 4B, the BCM2711 uses Arm's AMBA family of interconnects to connect different hardware components inside the SoC.

AMBA includes different bus protocols, such as AXI and APB, which are designed for different types of hardware communication.

The UART controller is connected to the processor through the SoC's internal hardware interconnect.

On a desktop PC, the hardware arrangement can be different. Devices may communicate through PCI/PCIe, chipset logic, bridges or other platform-specific hardware.

One important distinction:

**A physical hardware interconnect and a Linux bus framework are not necessarily the same thing.**

For example, AMBA is both a hardware interconnect architecture and a Linux device framework. PnP, on the other hand, is a device-management framework, not a physical electrical bus.

We will use these distinctions throughout this guide.

## 2.2 How Does the CPU Access Peripheral Registers?

We already know that UART controllers expose registers that allow us to configure and control their internal hardware.

But how does the CPU access those registers?

There are two common ways:

1. Memory-Mapped I/O (MMIO)
2. Port-Mapped I/O (PMIO), also called Port I/O

Our two example systems use these two different methods.

### Memory-Mapped I/O (MMIO)

In Memory-Mapped I/O, hardware registers are assigned addresses within the CPU's physical address space.

This means the CPU accesses peripheral registers using the memory-access mechanism.

For example, consider our Raspberry Pi UART3 controller:

```text
UART3 base address: 0xFE201600
Register range:     0xFE201600 - 0xFE2025FF
```

The exact range comes from the hardware description we inspected earlier. A register's address is calculated using its offset from the controller's base address.

For example, if a register is located at offset `0x18`, its address would be:

```text
Register address = Base address + Register offset

                 = 0xFE201600 + 0x18

                 = 0xFE201618
```

The CPU can then perform a read or write operation at that address.

The important thing to understand is that this address does not point to ordinary RAM. It refers to a hardware register.

When the CPU writes to that address, the hardware receives the write operation and acts according to the register's definition.

Similarly, when the CPU reads from that address, the hardware provides the register's current value.

This is how the CPU communicates with MMIO peripherals.

### Port-Mapped I/O (PMIO)

Now let's look at the Dell PC.

Unlike MMIO, Port-Mapped I/O uses a separate I/O address space.

This mechanism is supported by the x86 architecture. The CPU has special instructions for accessing this address space:

- `IN`: Reads data from an I/O port.
- `OUT`: Writes data to an I/O port.

Our Dell UART has the following I/O port range:

```text
Base I/O port: 0x3F8
Port range:    0x3F8 - 0x3FF
```

This gives the UART eight I/O ports.

For example, a driver can read a UART register using the `IN` instruction or write to it using the `OUT` instruction.

Unlike MMIO, these addresses do not refer to locations in the normal memory address space.

The CPU uses a separate I/O address space and special instructions to access them.

### MMIO vs Port I/O

Let's compare both methods:

| Feature | MMIO | Port I/O |
|---|---|---|
| Address space | Memory address space | Separate I/O address space |
| CPU access | Memory-access instructions | Special I/O instructions |
| Typical Linux APIs | `readl()`, `writel()` | `inb()`, `outb()` |
| Example | Raspberry Pi PL011 | Dell 16550A |
| Commonly used on | ARM and many other architectures | x86 |

Remember, not every x86 device uses Port I/O. Modern x86 systems use MMIO extensively as well. Similarly, MMIO is not exclusive to ARM.

Our two examples simply demonstrate both access methods.

## 2.3 Physical Addresses and Virtual Addresses

Before we write a driver, we need to understand one more important concept: physical and virtual addresses.

In Linux, applications and kernel code generally work with virtual addresses.

The CPU's Memory Management Unit (MMU) translates virtual addresses into physical addresses using the page tables.

For ordinary RAM, this allows each process to have its own virtual address space.

But what about our UART controller?

Suppose the UART registers are located at physical address:

```text
0xFE201600
```

Can our kernel driver simply access this address using a pointer?

No. We should not assume that a physical address is directly usable as a kernel virtual address.

The kernel needs to map the hardware's physical address range into its virtual address space.

Conceptually:

```text
UART Hardware
      |
      |
Physical Address
  0xFE201600
      |
      |
   MMU Mapping
      |
      |
Kernel Virtual Address
      |
      |
Linux Driver
```

The mapping allows the kernel driver to access the hardware registers through a valid kernel virtual address.

There is another important point here.

**The virtual address returned by the kernel mapping function is not necessarily numerically equal to the physical address.**

The driver should use the address returned by the mapping API rather than trying to calculate or assume it.

## 2.4 Mapping Hardware Registers in Linux

Linux provides APIs to map MMIO regions into the kernel's virtual address space.

One of the basic APIs is:

```c
ioremap()
```

Its general usage looks like this:

```c
void __iomem *base;

base = ioremap(physical_address, size);
```

Here:

- `physical_address` is the physical starting address of the hardware register range.
- `size` is the number of bytes to map.
- The returned pointer represents the mapped I/O memory region.

The `__iomem` annotation is important. It indicates that the pointer refers to I/O memory rather than ordinary memory.

We should not treat it as a normal pointer and directly dereference it.

Linux provides dedicated functions for accessing MMIO registers.

For example:

```c
readl(base + offset);
writel(value, base + offset);
```

These functions read and write 32-bit values from and to MMIO registers.

There are also other access functions for different register widths:

| Function | Purpose |
|---|---|
| `readb()` | Read 8 bits |
| `readw()` | Read 16 bits |
| `readl()` | Read 32 bits |
| `writeb()` | Write 8 bits |
| `writew()` | Write 16 bits |
| `writel()` | Write 32 bits |

The appropriate access width depends on the hardware specification.

For example, if a UART register is defined as a 32-bit register, we should use the appropriate 32-bit access function.

**Important:** `ioremap()` is for mapping MMIO regions. It is not used for Port I/O.

We will also encounter managed mapping functions such as `devm_ioremap_resource()` when we discuss hardware resource management in Step 04.

## 2.5 Accessing Port I/O Registers in Linux

Now let's look at the Dell UART.

Since it uses Port I/O, we do not need to map its registers using `ioremap()`.

Linux provides architecture-specific I/O functions for this purpose.

Some commonly used functions are:

| Function | Purpose |
|---|---|
| `inb()` | Read 8 bits from an I/O port |
| `inw()` | Read 16 bits from an I/O port |
| `inl()` | Read 32 bits from an I/O port |
| `outb()` | Write 8 bits to an I/O port |
| `outw()` | Write 16 bits to an I/O port |
| `outl()` | Write 32 bits to an I/O port |

For example, if we want to read an 8-bit UART register at I/O port `0x3F8`, we can use:

```c
unsigned char value;

value = inb(0x3F8);
```

To write a value:

```c
outb(0x55, 0x3F8);
```

Here, `0x55` is the data being written and `0x3F8` is the I/O port address.

These functions use the underlying architecture's I/O access mechanism.

Again, the access width must match the hardware register specification.

## 2.6 Comparing Both UART Controllers

Now let's connect everything we have learned to our two systems.

```text
       Raspberry Pi 4B                  Dell OptiPlex 7060
       --------------                   -----------------
       BCM2711 SoC                      Intel x86 System
           |                                  |
       AMBA Interconnect                 Platform Hardware
           |                                  |
       PL011 UART                       16550A UART
           |                                  |
       MMIO Registers                   I/O Port Registers
           |                                  |
       Physical Address                 I/O Port Address
       0xFE201600                       0x3F8 - 0x3FF
           |                                  |
       ioremap()                        No ioremap()
           |                                  |
       readl()/writel()                 inb()/outb()
```

The Raspberry Pi UART uses MMIO. Its registers are mapped into the kernel's virtual address space, and the driver accesses them using MMIO functions.

The Dell UART uses Port I/O. Its registers are accessed through the x86 I/O instruction mechanism, exposed to the driver through Linux functions such as `inb()` and `outb()`.

This is why we cannot write one register-access implementation and assume it will work for every UART controller.

The hardware interface matters.

## 2.7 What We Learned

We now understand the basic mechanisms through which a Linux driver accesses hardware registers.

- Hardware peripherals communicate with the CPU through hardware interconnects.
- MMIO places peripheral registers in the physical memory address space.
- Port I/O uses a separate I/O address space and special CPU instructions.
- Physical addresses and kernel virtual addresses are different concepts.
- Linux provides `ioremap()` and MMIO access functions for MMIO hardware.
- Linux provides `inb()`, `outb()` and related functions for Port I/O hardware.

In the next step, we will move towards writing actual kernel code.

Before that, we need to understand how Linux kernel modules work, how to build them, and how to load our own code into the running kernel.

## References and Further Reading

### 1. Hardware Interconnects and AMBA

- [AMBA Architecture - Arm](https://www.arm.com/architecture/system-architectures/amba)  
  Official introduction to AMBA and its role in connecting different hardware components inside a System-on-Chip.

- [AMBA Specifications - Arm](https://www.arm.com/architecture/system-architectures/amba/amba-specifications)  
  Technical specifications for AMBA protocols, including AXI, AHB and APB.

### 2. Memory-Mapped I/O and Linux Register Access

- [Bus-Independent Device Accesses - Linux Kernel Documentation](https://docs.kernel.org/driver-api/device-io.html)  
  One of the most important references for this step. Explains MMIO, `ioremap()`, `__iomem`, `readl()`, `writel()` and other hardware access functions.

- [Linux Kernel Source: IO Mapping Functions](https://github.com/torvalds/linux/blob/master/include/asm-generic/io.h)  
  Useful for exploring how Linux defines common I/O access functions.

### 3. Port-Mapped I/O

- [Linux Kernel Source: x86 I/O Functions](https://github.com/torvalds/linux/blob/master/arch/x86/include/asm/io.h)  
  Shows the x86-specific I/O access functions used for Port I/O, including `inb()` and `outb()`.

- [Linux Kernel Documentation: Device I/O](https://docs.kernel.org/driver-api/device-io.html)  
  Also covers I/O port access and the differences between various hardware access methods.

### 4. Address Translation

- [Linux Kernel Documentation: Memory Management](https://docs.kernel.org/mm/index.html)  
  Provides further reading about Linux memory management and the concepts behind virtual memory and address translation.

---

**Recommended reading:** Start with the Linux Kernel documentation on [Bus-Independent Device Accesses](https://docs.kernel.org/driver-api/device-io.html). It directly covers the APIs we will use when implementing our UART driver.





# Step 03: Linux Kernel Modules and Building a Driver

## 3.1 What Is a Kernel Module?

The Linux kernel is responsible for managing the system's hardware and software resources. It handles memory management, process scheduling, device management, filesystems, networking and many other things.

But Linux supports a huge variety of hardware. It would be impractical to include every possible hardware driver directly inside one fixed kernel image.

This is where **kernel modules** become useful.

A kernel module is a piece of code that can be loaded into or removed from the running Linux kernel when needed.

For example, Linux has modules for:

- Network devices
- USB devices
- Storage controllers
- Filesystems
- UART and other serial controllers
- Various hardware drivers

Not every kernel module is a device driver. Some modules provide other kernel functionality as well.

For our project, we will develop our UART driver as a kernel module.

### Why use kernel modules?

Imagine we write a UART driver and discover a small bug in it.

Without kernel modules, testing changes could require rebuilding and rebooting into a modified kernel, depending on how the driver is built and configured.

With a loadable kernel module, we can:

1. Compile our driver.
2. Load it into the running kernel.
3. Test it.
4. Remove it.
5. Modify the source code and repeat.

This makes kernel development much easier.

## 3.2 Kernel Space and Userspace

Before writing a kernel module, we need to understand two important terms: kernel space and userspace.

Linux provides separate execution environments for applications and the kernel.

### Userspace

Userspace is where normal applications run.

For example:

- Terminal applications
- Web browsers
- Text editors
- Python programs
- Our future UART testing application

Applications generally cannot directly access hardware registers or execute privileged CPU instructions.

Instead, they request services from the kernel through system calls.

### Kernel Space

Kernel space is where the Linux kernel executes.

It has access to kernel-managed resources and privileged operations, including hardware management.

Device drivers generally run in kernel space because they need to interact with hardware and kernel subsystems.

A simplified view:

```text
             USERSPACE
    ---------------------------
       Applications
       Python Programs
       Terminal Commands
    ---------------------------
              |
          System Calls
              |
    ---------------------------
             KERNEL SPACE
       Linux Kernel
       Device Drivers
       Memory Management
       Process Management
    ---------------------------
              |
         Hardware Access
              |
    ---------------------------
             HARDWARE
       UART / GPIO / SPI
       Storage / Network
    ---------------------------
```

For example, when a userspace application wants to communicate through a UART, it can request the operation from the kernel through the appropriate interface.

The kernel driver then performs the hardware operations.

We will explore this communication between userspace and kernel space in Step 09.

### Important difference

A normal userspace application cannot directly perform privileged hardware operations.

A kernel module, however, executes with kernel privileges.

This is powerful, but it also means a programming mistake inside a kernel module can crash the entire system.

So we need to be careful while developing and testing kernel code.

## 3.3 Structure of a Basic Kernel Module

Let's write our first kernel module.

We won't access any hardware yet. We will simply load a module, print a message, and remove it.

Create a directory for our experiment:

```bash
mkdir uart_driver
cd uart_driver
```

Create a source file:

```bash
nano hello.c
```

Add the following code:

```c
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>

static int __init hello_init(void)
{
    pr_info("Hello! Our first kernel module is loaded.\n");
    return 0;
}

static void __exit hello_exit(void)
{
    pr_info("Our first kernel module is unloaded.\n");
}

module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Your Name");
MODULE_DESCRIPTION("A simple Linux kernel module");
```

Let's understand what is happening here.

### Header files

```c
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
```

These headers provide the definitions and macros required to write a kernel module.

- `module.h`: Provides module-related definitions and macros.
- `init.h`: Provides initialization and exit annotations.
- `kernel.h`: Provides various kernel definitions and utilities, including commonly used kernel logging facilities.

### Initialization function

```c
static int __init hello_init(void)
{
    pr_info("Hello! Our first kernel module is loaded.\n");
    return 0;
}
```

This function is executed when the module is loaded.

Here, `pr_info()` prints an informational message to the kernel log.

The function returns an integer:

- `0` means initialization was successful.
- A negative error code indicates initialization failed.

If initialization fails, the kernel will not keep the module loaded.

The `__init` annotation tells the kernel that this function is only needed during initialization. For a loadable module, its initialization memory can be freed after initialization completes.

### Cleanup function

```c
static void __exit hello_exit(void)
{
    pr_info("Our first kernel module is unloaded.\n");
}
```

This function is executed when the module is removed.

Notice that this function returns `void`, unlike the initialization function.

The `__exit` annotation identifies code used during module removal.

For a loadable module, this function is called when the module is successfully unloaded.

### module_init() and module_exit()

```c
module_init(hello_init);
module_exit(hello_exit);
```

These macros tell the kernel which functions to execute during module initialization and removal.

- `module_init()` registers the initialization function.
- `module_exit()` registers the cleanup function.

These are important parts of a loadable kernel module.

When we write our UART driver, we will use the same mechanism to initialize and clean up our driver.

### Module information

```c
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Your Name");
MODULE_DESCRIPTION("A simple Linux kernel module");
```

These macros provide information about the module.

`MODULE_LICENSE()` is particularly important because the kernel uses the declared license information when determining whether a module can use certain GPL-only exported kernel symbols.

It also affects whether the kernel considers the module to be proprietary.

## 3.4 Building a Kernel Module

Now we have our source code. But how do we compile it?

We cannot simply compile it using a normal command such as:

```bash
gcc hello.c -o hello
```

A kernel module needs to be compiled using the Linux kernel's build system, called **Kbuild**.

### What is Kbuild?

Kbuild is the build system used by the Linux kernel.

It handles the compilation and linking of kernel code with the appropriate kernel configuration, headers, compiler flags and build rules.

When building an external kernel module, we use the same build system.

But before compiling, we need the appropriate kernel headers and build files.

### Checking the running kernel version

First, check which kernel is currently running:

```bash
uname -r
```

For example, the output might look like:

```text
6.8.0-xx-generic
```

The exact version depends on your system.

Now check whether the kernel build directory is available:

```bash
ls -l /lib/modules/$(uname -r)/build
```

This directory generally points to the kernel headers and build files for the running kernel.

If it does not exist, we need to install the appropriate kernel headers.

For Ubuntu or Debian systems:

```bash
sudo apt update
sudo apt install build-essential linux-headers-$(uname -r)
```

`build-essential` provides tools such as GCC and Make, while the kernel headers provide the files required to build modules for the corresponding kernel.

On Raspberry Pi OS, the appropriate kernel headers or build package must also be installed for the kernel you are using.

**Important:** The kernel headers and build files should match the kernel against which you intend to load the module.

### Creating the Makefile

Inside our `uart_driver` directory, create a file named:

```bash
nano Makefile
```

Add:

```makefile
obj-m += hello.o

all:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) modules

clean:
	make -C /lib/modules/$(shell uname -r)/build M=$(PWD) clean
```

Let's understand the important parts.

**`obj-m += hello.o`**

This tells Kbuild that we want to build a loadable kernel module from `hello.o`.

Since our source file is `hello.c`, Kbuild will compile it into an object file and link it into a kernel module.

**`make -C /lib/modules/$(shell uname -r)/build`**

The `-C` option tells Make to enter the kernel build directory and execute the build there.

**`M=$(PWD)`**

This tells Kbuild that our external module's source and build files are located in the current working directory.

**`modules`**

This is the Kbuild target that builds the external kernel module.

**`clean`**

This removes generated build files from our module directory.

### Building the module

Now run:

```bash
make
```

Kbuild will compile our source code and generate a kernel module.

After a successful build, we should find files similar to:

```text
hello.c
Makefile
hello.o
hello.ko
hello.mod
hello.mod.c
hello.mod.o
Module.symvers
modules.order
```

The most important output is:

```text
hello.ko
```

The `.ko` extension stands for Kernel Object. This is the loadable kernel module that we can insert into the running kernel.

The other files are intermediate build outputs and module metadata.

## 3.5 Loading and Unloading the Kernel Module

We have successfully compiled our first kernel module.

Now let's load it into the running Linux kernel.

### Loading using insmod

Run:

```bash
sudo insmod hello.ko
```

`insmod` requests the kernel to load the specified module file.

If the module loads successfully, our `hello_init()` function will execute.

### Checking whether the module is loaded

Run:

```bash
lsmod | grep hello
```

`lsmod` displays currently loaded kernel modules.

We can also inspect the module directory:

```bash
ls /sys/module/hello/
```

This gives us another way to verify that the module is present.

### Checking kernel logs

Remember that our initialization function used:

```c
pr_info("Hello! Our first kernel module is loaded.\n");
```

This message goes into the kernel log.

We can inspect it using:

```bash
sudo dmesg | tail
```

We should see our message:

```text
Hello! Our first kernel module is loaded.
```

### Unloading using rmmod

Now let's remove the module:

```bash
sudo rmmod hello
```

This requests the kernel to unload the module.

If the module can be safely removed, its `hello_exit()` function will execute.

Check the kernel log again:

```bash
sudo dmesg | tail
```

We should now see:

```text
Our first kernel module is unloaded.
```

We have successfully loaded and removed our first kernel module!

### insmod vs modprobe

You may also encounter another command:

```bash
sudo modprobe module_name
```

Both `insmod` and `modprobe` are used to load kernel modules, but they work differently.

| Command | Purpose |
|---|---|
| `insmod` | Loads a module from the specified file path. |
| `modprobe` | Finds a module in the installed module directories and handles its dependencies. |
| `rmmod` | Requests removal of a loaded module. |
| `modinfo` | Displays information about a kernel module. |
| `lsmod` | Lists currently loaded kernel modules. |

For our initial experiments, `insmod` and `rmmod` are sufficient because we are loading our own `.ko` file directly.

## 3.6 Understanding the Kernel Module Build Process

Let's look at what happens when we run `make`.

Our source file is not directly converted into a `.ko` file in one step.

The process is roughly:

```text
             hello.c
                |
                |
             Kbuild
                |
                |
          C Compilation
                |
                |
             hello.o
                |
                |
          Module Linking
                |
                |
             hello.ko
                |
                |
          insmod hello.ko
                |
                |
          Running Kernel
```

Kbuild also performs additional steps, including module symbol checks and generation of module metadata.

The important thing is that we use the kernel's own build system rather than treating a kernel module as an ordinary userspace C program.

### What happens if the kernel version does not match?

A kernel module is built against a particular kernel build and its configuration.

If we compile a module against one kernel and try to load it into a different, incompatible kernel, loading may fail.

For example, we might encounter errors such as:

```text
Invalid module format
```

This can happen because of differences in kernel versions, configuration, symbol versioning or module compatibility information.

We can inspect module information using:

```bash
modinfo hello.ko
```

Look for the `vermagic` field. It contains compatibility information associated with the kernel build.

This is why we should build our module against the kernel we intend to run it on.

## 3.7 Kernel Logs and Debugging Basics

When developing kernel modules, we cannot rely on ordinary userspace debugging methods.

For example, we generally do not use `printf()` to print messages from kernel code.

Instead, Linux provides kernel logging functions.

Some commonly used ones are:

| Function | Purpose |
|---|---|
| `pr_info()` | Informational message |
| `pr_warn()` | Warning message |
| `pr_err()` | Error message |
| `pr_debug()` | Debug message |
| `printk()` | General kernel logging function |

For example:

```c
pr_info("UART driver initialized\n");
pr_warn("UART configuration warning\n");
pr_err("UART initialization failed\n");
```

These messages can be inspected using:

```bash
sudo dmesg
```

Or, to continuously monitor new kernel messages:

```bash
sudo dmesg -w
```

This will be particularly useful when we start developing our UART driver.

We will use kernel logs to understand whether our driver initialized correctly, whether hardware resources were obtained, and whether communication operations are working.

### A note about kernel debugging

A mistake in userspace usually crashes the application.

A mistake in kernel space can affect the entire operating system.

For example, an invalid memory access, incorrect register access or synchronization error can cause a kernel crash or system instability.

Therefore, test experimental kernel modules on a system where a crash or reboot will not cause data loss.

Also, Secure Boot and kernel module-signing policies may prevent an unsigned external module from loading on some systems.

## 3.8 What We Learned

We have now learned the basic workflow of kernel module development.

- A kernel module is code that can be loaded into or removed from a running Linux kernel.
- Kernel modules execute in kernel space and have access to privileged kernel operations.
- `module_init()` specifies the initialization function.
- `module_exit()` specifies the cleanup function.
- Kbuild is the build system used to compile kernel modules.
- External modules are built against the appropriate kernel headers and build files.
- The `.ko` file is the resulting loadable kernel module.
- `insmod` loads a module, and `rmmod` removes it.
- Kernel messages can be inspected using `dmesg` and logging functions such as `pr_info()`.

We have not written a device driver yet. We have only learned how to write, compile, load and remove kernel code.

In the next step, we will understand how Linux represents hardware devices, how drivers are matched with devices, and how the `probe()` and `remove()` functions are used.

That is where we will begin connecting our own kernel code to actual hardware.

## References and Further Reading

### 1. Building External Kernel Modules

- [Building External Modules - Linux Kernel Documentation](https://docs.kernel.org/kbuild/modules.html)  
  The official documentation explaining how to build external kernel modules using Kbuild. Covers Makefiles, module compilation, installation and build requirements.

- [Linux Kernel Makefiles - Kbuild Documentation](https://docs.kernel.org/kbuild/makefiles.html)  
  Explains the Makefile syntax and build rules used by the Linux kernel.

### 2. Kernel Modules and Initialization

- [The Linux Kernel: An Unreliable Guide to Hacking](https://docs.kernel.org/kernel-hacking/hacking.html)  
  Explains several kernel programming concepts, including `module_init()`, `module_exit()`, kernel logging and other useful functions.

- [Linux Kernel Source: Module Header](https://github.com/torvalds/linux/blob/master/include/linux/module.h)  
  Useful for exploring module-related macros and definitions.

### 3. Kernel Logging

- [Message Logging with printk - Linux Kernel Documentation](https://docs.kernel.org/core-api/printk-basics.html)  
  Explains kernel logging, log levels and the use of `printk()` and related logging functions.

### 4. Kernel Module Development Exercises

- [Linux Kernel Labs - Kernel Modules](https://linux-kernel-labs.github.io/refs/heads/master/labs/kernel_modules.html)  
  A practical learning resource with kernel module exercises, compilation examples and loading/unloading demonstrations.

---

**Recommended reading:** Start with the official [Building External Modules](https://docs.kernel.org/kbuild/modules.html) documentation. It will be our main reference for compiling the UART driver in the later steps.








# Step 04: Linux Device Model and Driver Binding
In Step 01, we discovered our UART hardware and saw how Linux represents it. In Step 02, we learned how the CPU accesses its registers. In Step 03, we learned how to build and load our own kernel module.

Now we need to connect these three pieces.

We have a hardware device, and we have written a kernel module. But how does Linux know that our driver is meant to control that particular hardware?

Does loading a .ko file automatically connect it to a UART controller?

No. Linux has a system for representing hardware devices, registering drivers, matching them, and connecting the two. This is called the Linux Device Model.

This step is particularly important because we will use it when writing our actual UART driver.

Our goal is to understand:
- How Linux represents hardware devices and drivers.
- What a bus does in the Linux Device Model.
- How Linux matches a device with a suitable driver.
- What happens during probe() and remove().
- How a driver obtains and releases hardware resources.
- How this works with our Raspberry Pi AMBA UART and Dell PnP UART.
Let's start with the basic idea.


## 4.1 Understanding the Linux Device Model

Linux supports a huge variety of hardware devices. Each device may have different hardware registers, resources, communication methods and requirements.

To manage all these devices in a consistent way, Linux provides something called the **Linux Device Model**.

The Linux Device Model maintains information about:

- Devices connected to the system.
- Drivers available to control those devices.
- Buses to which devices are connected.
- Relationships between devices and drivers.
- Device resources and other information.

Instead of every driver independently searching for hardware and managing its existence, Linux provides a common framework to handle these things.

There are three important components we need to understand:

1. Device
2. Driver
3. Bus

Let's understand each one.

### Device

A device represents a hardware component in the Linux kernel.

For example, our Raspberry Pi UART3 is represented as an AMBA device, while our Dell UART is represented as a PnP device.

The device object contains information about the hardware, such as:

- Device name and identification.
- Bus to which it belongs.
- Hardware resources such as memory ranges, I/O ports and interrupts.
- The driver currently associated with it.

In Linux, a common structure called `struct device` is used as the foundation for representing devices.

Different bus frameworks extend this structure with their own additional information.

For example:

- `struct amba_device` represents an AMBA device.
- `struct pnp_dev` represents a PnP device.
- `struct pci_dev` represents a PCI device.

### Driver

A driver is the software responsible for controlling a particular type of hardware.

For our project, the driver will be responsible for controlling the UART controller.

It will configure UART registers, transmit and receive data, handle interrupts and perform other operations required by the hardware.

In Linux, drivers register themselves with the appropriate bus framework.

A common structure called `struct device_driver` provides the basic foundation for drivers. Bus-specific frameworks extend it with their own driver structures.

For example:

- `struct amba_driver` is used for AMBA devices.
- `struct pnp_driver` is used for PnP devices.
- `struct pci_driver` is used for PCI devices.

### Bus

A bus framework provides a way to represent devices and connect them with suitable drivers.

It maintains information about devices and drivers belonging to that bus and provides the matching mechanism.

For example, Linux has several bus frameworks:

- AMBA
- PCI
- USB
- PnP
- I2C
- SPI
- Platform

When a device is registered with a bus, the framework can check whether any registered driver supports it.

If a suitable driver is found, Linux attempts to connect the driver to the device.

We will understand this process shortly.

## 4.2 How Devices and Drivers Are Connected

Now we have three components:

- A device representing the hardware.
- A driver containing the code to control it.
- A bus framework that manages the relationship between them.

But how does Linux decide which driver should control which device?

This is called **driver matching**.

Every bus framework has its own matching mechanism.

For example:

- A Device Tree-based device can provide a `compatible` property.
- A PnP device can provide a hardware identifier such as `PNP0501`.
- A PCI device has vendor and device IDs.
- An I2C device can be matched using its device name or Device Tree information.

A driver registers the identifiers of the hardware it supports.

The bus framework compares the device information with the driver's supported identifiers.

If they match, Linux attempts to bind the driver to the device.

### Example: Raspberry Pi PL011 UART

In our Raspberry Pi example, the UART controller is represented through the AMBA framework.

The Device Tree contains information such as:

```dts
compatible = "arm,pl011", "arm,primecell";
```

The existing Linux PL011 driver supports this hardware.

The AMBA framework uses the available device and driver identification information to find a suitable match.

When the driver matches the device, Linux calls the driver's `probe()` function.

### Example: Dell 16550A UART

On our Dell PC, we observed:

```text
PNP0501
```

This is the PnP identifier associated with our serial device.

The existing Linux 8250 serial driver has PnP support for this identifier.

When the PnP framework finds a matching driver, it calls the driver's `probe()` function.

This is how the existing serial driver gets connected to our Dell UART.

## 4.3 What Happens During Driver Binding?

Driver binding is the process of connecting a device with its matching driver.

Let's understand the general flow.

```text
          Hardware Device
                 |
                 |
       Device Registered
                 |
                 |
          Bus Framework
                 |
                 |
       Search for a Driver
                 |
                 |
          Driver Matching
                 |
           -------------
           |           |
         Match       No Match
           |
           |
       Call probe()
           |
      -------------
      |           |
   Success      Failure
      |
      |
   Driver Bound
```

There are two important situations in which matching can happen:

**Case 1: Device is registered first**

A device becomes available during system boot. Linux checks the drivers already registered with its bus framework.

If a matching driver exists, the framework attempts to bind it.

**Case 2: Driver is registered first**

A driver becomes available later, for example when we load a kernel module.

The bus framework checks whether any existing unbound devices match the newly registered driver.

If a match is found, it calls the driver's `probe()` function.

This is important for our development because we will often load our own driver after Linux has already discovered the hardware.

However, if the device is already bound to another driver, simply loading our module will not take control of it. We need to handle driver binding properly.

## 4.4 Understanding probe() and remove()

These two functions are among the most important parts of a device driver.

### probe()

The `probe()` function is called when Linux finds a matching device and attempts to bind it to the driver.

This is where the driver prepares itself to control the hardware.

A typical `probe()` function may perform operations such as:

1. Verify that the device is supported.
2. Obtain the hardware resources assigned to it.
3. Request or claim the resources.
4. Map MMIO registers or prepare Port I/O access.
5. Initialize the hardware.
6. Allocate and initialize driver data structures.
7. Register the required interfaces.

For example, in our future UART driver, we will obtain the UART register information, access the controller, configure it and prepare it for communication.

A simplified example:

```c
static int my_uart_probe(struct device *dev)
{
    pr_info("UART device detected!\n");

    /* Obtain hardware resources */
    /* Initialize the UART */

    return 0;
}
```

This is only a conceptual example. Actual callback arguments and resource APIs depend on the bus framework.

If everything succeeds, `probe()` returns `0`.

If something fails, it returns a negative error code. Linux then considers the binding attempt unsuccessful.

For example, if the required hardware resource is already occupied, the driver should not continue accessing it.

### remove()

The `remove()` function is called when a driver is detached from a device.

This can happen when:

- The driver module is unloaded.
- The device is removed from the system, if the bus supports removal.
- The device is unbound from the driver.
- The system performs another operation that requires the driver to detach.

The driver must clean up the resources it acquired and stop the hardware safely.

A simplified example:

```c
static void my_uart_remove(struct device *dev)
{
    pr_info("UART device removed from driver!\n");

    /* Stop UART operations */
    /* Release resources */
    /* Clean up driver data */
}
```

The exact callback signature depends on the bus framework and kernel version.

### Why are these functions important?

Think about what happens if we load our UART driver.

Linux finds a matching UART device and calls `probe()`.

Our driver initializes the hardware and starts managing it.

Later, when we unload the driver, Linux calls `remove()` so that our driver can clean up everything it configured or allocated.

This gives us a proper lifecycle for managing hardware.

**Important:** Unbinding a driver does not physically remove the hardware or necessarily remove its device object from Linux. It only disconnects that driver from the device.

## 4.5 Understanding Hardware Resource Management

In Step 01, we identified the hardware resources assigned to our UART controllers.

For example, our Dell UART had:

```text
io 0x3f8-0x3ff
irq 4
```

And our Raspberry Pi UART had an MMIO register range.

Now we need to understand something important:

**Finding a hardware resource does not automatically mean our driver owns it.**

A resource can be described to Linux, but a driver must still obtain or claim the resources it needs before using them.

This prevents multiple drivers from accidentally controlling the same hardware resource.

Let's understand this with our two examples.

### Requesting MMIO resources

For MMIO hardware, Linux provides:

```c
request_mem_region()
```

Its general usage is:

```c
request_mem_region(start, size, name);
```

Here:

- `start` is the physical starting address.
- `size` is the size of the memory resource.
- `name` identifies the driver or device requesting it.

This requests ownership of the specified MMIO resource range in the kernel's resource-management system.

If another driver has already claimed that range, the request can fail.

**Remember:** `request_mem_region()` does not map the address into kernel virtual memory. Mapping is a separate operation performed using `ioremap()` or a suitable managed helper.

### Requesting I/O port resources

For Port I/O hardware, Linux provides:

```c
request_region()
```

Its general usage is:

```c
request_region(start, length, name);
```

For our Dell UART, the range is:

```text
Start:  0x3F8
Length: 8
```

A driver can request this range before accessing the UART registers.

If the range is already claimed, the request fails.

After the driver finishes using the resource, it should release it using:

```c
release_region(start, length);
```

For MMIO, the corresponding release function is:

```c
release_mem_region(start, size);
```

### Managed resource functions

Linux also provides managed resource APIs, commonly called `devm_*` functions.

For example:

```c
devm_ioremap_resource()
```

This is especially useful because it combines two operations:

1. Requesting the MMIO resource.
2. Mapping the resource into kernel virtual address space.

It also automatically releases the managed resource when the device is detached or when the `probe()` function fails.

This reduces the amount of manual cleanup code we need to write.

There are also managed resource functions for other types of resources.

We will use the appropriate functions when implementing our actual driver.

### Resource management summary

| Operation | MMIO | Port I/O |
|---|---|---|
| Request resource | `request_mem_region()` | `request_region()` |
| Access registers | `readl()`, `writel()` | `inb()`, `outb()` |
| Release resource | `release_mem_region()` | `release_region()` |

These are general resource-management and access functions. Bus frameworks may provide additional helpers that are more suitable for a particular device.

## 4.6 How This Works With Our Two UART Controllers

Now let's connect everything to our actual hardware.

### Raspberry Pi 4B: AMBA and PL011

Our Raspberry Pi UART is represented as an AMBA device.

The existing Linux PL011 driver is registered with the AMBA framework.

The general process is:

1. Raspberry Pi firmware passes the Device Tree to Linux.
2. Linux registers the available AMBA devices.
3. The AMBA framework identifies matching drivers.
4. The PL011 driver's `probe()` function is called.
5. The driver obtains the necessary resources and initializes the UART.
6. The driver remains bound to the device.

We can inspect the device and driver relationship using:

```bash
ls -l /sys/bus/amba/devices/fe201600.serial/
```

Check the driver symlink:

```bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

We should see a path associated with the `uart-pl011` driver if it is bound.

### Dell OptiPlex 7060: PnP and 16550A

Our Dell UART is represented through the PnP framework.

The existing Linux serial driver supports the `PNP0501` identifier.

The general process is:

1. Firmware provides hardware information.
2. Linux discovers and registers the PnP device.
3. The PnP framework identifies matching drivers.
4. The 8250 serial driver's PnP `probe()` function is called.
5. The driver obtains the assigned resources and initializes the UART.
6. The driver remains bound to the device.

We can inspect the driver relationship using:

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

We can also inspect the available PnP drivers:

```bash
ls /sys/bus/pnp/drivers/
```

The existing serial driver should be present if the relevant driver support is enabled.

## 4.7 Understanding Driver Binding and Unbinding in Practice

We have already observed that our Dell UART was initially bound to the existing Linux serial driver.

During our earlier experiment, we unbound it from the existing driver and connected it to our custom driver.

This is a useful way to understand how Linux handles driver binding.

For example, we can inspect the binding:

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

The output tells us which driver currently controls the device.

If we unbind a device from a driver, the driver's `remove()` callback is invoked.

The device remains registered with the PnP framework, but it no longer has that driver attached.

Similarly, when we bind it to another compatible driver, Linux attempts the new driver's `probe()` function.

If the probe succeeds, the device becomes bound to the new driver.

We previously used commands such as:

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

And:

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/yssh_uart16550/bind
```

These commands demonstrate the binding process through sysfs.

**Warning:** Do not unbind an active console UART or a device that the system currently depends on. Doing so can disrupt the console or other system functions. Always make sure you have another way to access the machine.

Also, manual binding only works when the driver and device are compatible and the driver is registered with the appropriate bus.

## 4.8 What We Learned

We now understand how Linux connects hardware devices with their drivers.

- Linux maintains a Device Model to represent devices, drivers and buses.
- Devices represent hardware, while drivers contain the code to control it.
- Bus frameworks manage devices and drivers and provide matching mechanisms.
- Driver matching is based on identifiers and hardware descriptions.
- `probe()` is called when Linux attempts to connect a matching driver to a device.
- `remove()` is called when the driver is detached.
- Hardware resources must be obtained and managed properly.
- `request_mem_region()` and `request_region()` are used to claim MMIO and I/O port resources.
- Managed resource APIs simplify cleanup.
- Unbinding a driver does not physically remove the hardware device.

We now have a much better understanding of how Linux manages hardware and drivers.

In the next step, we will finally focus on the UART controller itself.

We will examine the internal UART architecture, its registers, register offsets, and how the PL011 and 16550A controllers differ.

That knowledge will help us write code that actually controls the UART hardware.

## References and Further Reading

### 1. Linux Device Model

- [Linux Kernel Documentation: Device Drivers Infrastructure](https://docs.kernel.org/driver-api/infrastructure.html)  
  Official documentation covering the Linux Device Model, device and driver structures, driver registration and matching.

- [Linux Device Model - Linux Kernel Labs](https://linux-kernel-labs.github.io/refs/heads/master/labs/device_model.html)  
  A practical explanation of devices, drivers, buses, sysfs and driver binding.

### 2. Driver Binding and Probe

- [Linux Kernel Documentation: Driver Basics](https://docs.kernel.org/driver-api/driver-model/driver.html)  
  Explains driver registration, matching, `probe()` and `remove()` callbacks.

- [Linux Kernel Documentation: Platform Devices and Drivers](https://docs.kernel.org/driver-api/driver-model/platform.html)  
  Explains how platform devices and drivers are represented and connected. Useful for understanding another common Linux device framework.

### 3. AMBA and PnP

- [Linux AMBA Bus Source Code](https://github.com/torvalds/linux/blob/master/drivers/amba/bus.c)  
  The actual implementation of the AMBA bus framework, including device registration, driver matching and resource management.

- [Linux PnP Driver Infrastructure](https://docs.kernel.org/driver-api/infrastructure.html)  
  Documentation covering Linux PnP support and related APIs.

### 4. Hardware Resource Management

- [Linux Kernel Documentation: Device Resource Management](https://docs.kernel.org/driver-api/driver-model/devres.html)  
  Explains managed device resources and how Linux automatically releases resources when a driver is detached.

- [Linux Kernel Documentation: Device I/O](https://docs.kernel.org/driver-api/device-io.html)  
  Explains MMIO access and resource mapping, including `devm_ioremap_resource()`.

---

**Recommended reading:** Start with the Linux Device Model documentation and then look at the actual AMBA and PnP driver implementations. Understanding how the existing Linux drivers register themselves and handle `probe()` will be particularly useful when we start writing our own UART driver.




# Step 05: Understanding UART Hardware and Registers

Before writing a UART driver, we need to understand the UART controller that the driver will communicate with.

A UART driver does not directly manipulate individual serial bits on the wire. Instead, it configures and controls a hardware peripheral through a set of registers.

These registers allow the CPU to:

- Send data.
- Receive data.
- Configure baud rate.
- Select data bits, parity and stop bits.
- Check whether the transmitter or receiver is ready.
- Detect communication errors.
- Enable interrupts.
- Control hardware FIFOs.

In this chapter, we will study the internal operation of a UART controller and examine the registers of our two hardware examples.

## 5.1 What Is Inside a UART Controller?

A UART (Universal Asynchronous Receiver/Transmitter) is a hardware peripheral that converts data between parallel and serial formats.

The CPU works with data in bytes or words. A UART converts that data into a serial bit stream for transmission and converts incoming serial bits back into data that the CPU can read.

A simplified UART controller contains the following blocks:

```text
                 UART CONTROLLER
        +--------------------------------+
        |                                |
CPU <--> |       Control Registers       |
        |                                |
        |  +--------------------------+  |
        |  |    Baud Rate Generator   |  |
        |  +--------------------------+  |
        |                                |
        |  +------------+  +-----------+ |
        |  | Transmit   |  | Receive   | |
        |  | FIFO       |  | FIFO      | |
        |  +------------+  +-----------+ |
        |       |                ^       |
        |  +------------+  +-----------+ |
        |  | Transmit   |  | Receive   | |
        |  | Shift Reg. |  | Shift Reg.| |
        |  +------------+  +-----------+ |
        |       |                ^       |
        +-------|----------------|-------+
                |                |
             UART TX          UART RX
```

This is a simplified conceptual diagram. The actual internal implementation depends on the UART controller.

Let's understand the important blocks.

### 1. Transmitter

The transmitter takes data from the CPU and converts it into a serial bit stream.

For example, suppose the CPU wants to transmit the character `A`.

Its ASCII value is:

```text
'A' = 0x41 = 01000001
```

The UART does not simply send these eight bits directly.

For a typical 8N1 configuration, it sends:

```text
Start bit | 8 data bits | Stop bit
    0     | 01000001   |    1
```

The UART generates the required timing using its baud rate generator.

### 2. Receiver

The receiver performs the opposite operation.

It monitors the RX input, detects the start bit, samples the incoming bits according to the configured baud rate, and reconstructs the received byte.

The resulting data is placed into the receive buffer or FIFO so that the CPU can read it.

### 3. Baud Rate Generator

UART communication is asynchronous. There is no separate clock signal transmitted alongside the data.

Therefore, both communicating devices must agree on the communication speed.

The baud rate generator produces the internal timing required by the transmitter and receiver.

For example:

```text
Baud rate = 9600 bits per second
```

This determines the duration of each transmitted bit.

The exact baud rate calculation depends on the UART controller and its input clock.

### 4. Transmit and Receive FIFOs

FIFO stands for First In, First Out.

A FIFO is a small hardware buffer that stores data in the order it arrives.

Without a FIFO, the CPU would need to service every transmitted or received byte directly.

With a FIFO, the CPU can write multiple bytes into the transmit FIFO or read multiple bytes from the receive FIFO.

For example:

```text
Transmit FIFO:

+----+----+----+----+
| A  | B  | C  | D  |
+----+----+----+----+
  ^
  |
First byte transmitted
```

The UART hardware takes bytes from the FIFO and transmits them automatically.

Similarly, received bytes are placed into the receive FIFO until the CPU reads them.

Both the PL011 and 16550A-compatible controllers provide FIFO functionality, although their capacities and configurations differ.

### 5. Control and Status Registers

These registers allow software to configure and monitor the UART.

For example:

- A control register can enable the UART.
- A line control register can configure data bits and parity.
- A status register can indicate whether data is available.
- An interrupt register can enable or report interrupt conditions.

These are the registers that our Linux driver will eventually access.

## 5.2 Understanding UART Registers

A hardware controller exposes registers at specific offsets from its base address.

We already discussed this in Step 02.

The basic calculation is:

```text
Register Address = Base Address + Register Offset
```

For example, our Raspberry Pi UART3 was discovered at:

```text
Base Address = 0xFE201600
```

If a register is located at offset `0x18`:

```text
Register Address = 0xFE201600 + 0x18

                 = 0xFE201618
```

The CPU accesses that register using the appropriate hardware access mechanism.

Remember that the register offsets and meanings are defined by the UART controller's hardware specification.

**Important:** Different UART controllers can perform the same job while exposing completely different register layouts.

That is exactly what we will see with PL011 and 16550A.

## 5.3 Understanding the 16550A UART Register Map

Our Dell OptiPlex 7060 has a 16550A-compatible UART.

During our hardware investigation, we discovered:

```text
UART:       16550A-compatible
Device:     /dev/ttyS0
I/O Base:   0x3F8
I/O Range:  0x3F8 - 0x3FF
IRQ:        4
```

The 16550A register map uses eight consecutive register offsets, from `0` to `7`.

The following table shows the commonly used register layout.

### 16550A Register Map

| Offset | DLAB = 0 | DLAB = 1 |
|---|---|---|
| 0x00 | RBR / THR | DLL |
| 0x01 | IER | DLM |
| 0x02 | IIR / FCR | IIR / FCR |
| 0x03 | LCR | LCR |
| 0x04 | MCR | MCR |
| 0x05 | LSR | LSR |
| 0x06 | MSR | MSR |
| 0x07 | SCR | SCR |

These are offsets from the UART's base I/O address.

For our Dell:

```text
Base I/O Address = 0x3F8

Offset 0x00 = 0x3F8
Offset 0x01 = 0x3F9
Offset 0x02 = 0x3FA
Offset 0x03 = 0x3FB
Offset 0x04 = 0x3FC
Offset 0x05 = 0x3FD
Offset 0x06 = 0x3FE
Offset 0x07 = 0x3FF
```

Notice something interesting.

Some registers share the same offset!

For example, offset `0x00` can represent the Receive Buffer Register, Transmitter Holding Register, or Divisor Latch Low Register.

How does the UART know which register we want?

This is where **DLAB** comes into the picture.

### Understanding DLAB

DLAB stands for Divisor Latch Access Bit.

It is bit 7 of the Line Control Register (LCR).

```text
LCR = Line Control Register

Bit 7 = DLAB
```

The DLAB bit controls access to the baud rate divisor registers.

When DLAB is cleared:

```text
DLAB = 0

Offset 0x00 -> RBR / THR
Offset 0x01 -> IER
```

When DLAB is set:

```text
DLAB = 1

Offset 0x00 -> DLL
Offset 0x01 -> DLM
```

The same hardware addresses expose different registers depending on the DLAB state.

This is called register aliasing.

For example, to configure the baud rate, a driver typically:

1. Sets DLAB in LCR.
2. Writes the lower divisor byte to DLL.
3. Writes the upper divisor byte to DLM.
4. Clears DLAB.
5. Continues normal UART operation.

We will study the complete baud rate configuration sequence in Step 06.

**Important:** Never leave DLAB enabled while performing normal data transmission or reception. Otherwise, accesses to offsets `0x00` and `0x01` will refer to the divisor registers instead of the normal data and interrupt registers.

### Important 16550A Registers

Let's understand the registers that we will use most frequently.

#### 1. RBR: Receiver Buffer Register

- Offset: `0x00`
- Access: Read
- DLAB: `0`

This register provides received data to the CPU.

When the UART receives a complete character, it places the data into its receive buffer or FIFO.

The CPU reads the data through RBR.

Conceptually:

```text
Incoming serial data
        |
        v
   UART Receiver
        |
        v
    Receive FIFO
        |
        v
       RBR
        |
        v
        CPU
```

#### 2. THR: Transmitter Holding Register

- Offset: `0x00`
- Access: Write
- DLAB: `0`

This register is used to provide data for transmission.

The CPU writes a byte into THR. The UART then moves it through its transmit path and sends it over the TX pin.

Conceptually:

```text
        CPU
         |
         v
        THR
         |
         v
    Transmit FIFO
         |
         v
   Transmit Shift Register
         |
         v
       UART TX
```

RBR and THR share the same offset, but their access directions are different.

#### 3. IER: Interrupt Enable Register

- Offset: `0x01`
- Access: Read/Write
- DLAB: `0`

This register enables or disables different UART interrupt sources.

For example:

- Received data available interrupt.
- Transmitter holding register empty interrupt.
- Receiver line status interrupt.
- Modem status interrupt.

We will explore these in Step 08.

#### 4. IIR: Interrupt Identification Register

- Offset: `0x02`
- Access: Read

This register tells the CPU which interrupt condition is currently being reported by the UART.

For example, it can identify whether the interrupt was caused by received data or a transmitter condition.

#### 5. FCR: FIFO Control Register

- Offset: `0x02`
- Access: Write

This register controls the UART FIFOs.

It can be used to:

- Enable FIFO operation.
- Clear the receive FIFO.
- Clear the transmit FIFO.
- Configure receive FIFO trigger levels.

IIR and FCR share the same offset, but they have different access directions.

#### 6. LCR: Line Control Register

- Offset: `0x03`
- Access: Read/Write

This is one of the most important configuration registers.

It controls:

- Data word length.
- Number of stop bits.
- Parity configuration.
- Break control.
- DLAB.

For example, to select 8 data bits, the word length bits are configured accordingly.

We will examine its bit fields and configuration in Step 06.

#### 7. LSR: Line Status Register

- Offset: `0x05`
- Access: Read

This register tells the CPU about the current transmission and reception status.

Some important bits are:

| Bit | Name | Meaning |
|---|---|---|
| 0 | DR | Data Ready |
| 1 | OE | Overrun Error |
| 2 | PE | Parity Error |
| 3 | FE | Framing Error |
| 4 | BI | Break Interrupt |
| 5 | THRE | Transmitter Holding Register Empty |
| 6 | TEMT | Transmitter Empty |
| 7 | FIFOE | FIFO Error |

Two bits deserve special attention.

**DR (Data Ready):**

When this bit is set, received data is available for the CPU to read.

**THRE (Transmitter Holding Register Empty):**

When this bit is set, the transmitter holding register is empty and can accept another byte.

There is also TEMT.

**TEMT (Transmitter Empty):**

This indicates that both the transmitter holding register/FIFO and the transmit shift register are empty.

In other words, the final character has finished leaving the transmitter.

THRE and TEMT are not interchangeable.

We will use these status bits when implementing polling-based communication.

#### 8. MCR: Modem Control Register

- Offset: `0x04`
- Access: Read/Write

This register controls modem-related signals such as:

- RTS
- DTR
- OUT1
- OUT2

It also provides a loopback test mode on standard 16550-compatible implementations.

#### 9. MSR: Modem Status Register

- Offset: `0x06`
- Access: Read

This register reports the status of modem control signals such as CTS, DSR, DCD and RI.

#### 10. SCR: Scratch Register

- Offset: `0x07`
- Access: Read/Write

This is a general-purpose register intended for temporary data storage.

It is not required for normal UART communication.

## 5.4 Understanding the PL011 UART Register Map

Now let's examine the UART controller on our Raspberry Pi 4B.

The Raspberry Pi 4 uses the BCM2711 SoC, which provides PL011 UART controllers.

Our UART3 was discovered at:

```text
Base Address = 0xFE201600
```

Unlike the 16550A, the PL011 has its own register layout.

Its registers are memory-mapped and are accessed through MMIO.

### PL011 Register Map

| Offset | Register | Description |
|---|---|---|
| 0x000 | UARTDR | Data Register |
| 0x004 | UARTRSR / UARTECR | Receive Status / Error Clear |
| 0x018 | UARTFR | Flag Register |
| 0x020 | UARTILPR | IrDA Low-Power Register |
| 0x024 | UARTIBRD | Integer Baud Rate Divisor |
| 0x028 | UARTFBRD | Fractional Baud Rate Divisor |
| 0x02C | UARTLCR_H | Line Control Register |
| 0x030 | UARTCR | Control Register |
| 0x034 | UARTIFLS | Interrupt FIFO Level Select |
| 0x038 | UARTIMSC | Interrupt Mask Set/Clear |
| 0x03C | UARTRIS | Raw Interrupt Status |
| 0x040 | UARTMIS | Masked Interrupt Status |
| 0x044 | UARTICR | Interrupt Clear |
| 0x048 | UARTDMACR | DMA Control Register |

The register offsets are defined by the PL011 hardware specification.

For our UART3, the address of UARTDR is:

```text
Base Address = 0xFE201600
UARTDR Offset = 0x000

UARTDR Address = 0xFE201600
```

The address of UARTFR is:

```text
Base Address = 0xFE201600
UARTFR Offset = 0x018

UARTFR Address = 0xFE201618
```

The address of UARTIBRD is:

```text
Base Address = 0xFE201600
UARTIBRD Offset = 0x024

UARTIBRD Address = 0xFE201624
```

### Important PL011 Registers

#### 1. UARTDR: Data Register

- Offset: `0x000`
- Access: Read/Write

This register is used for both transmission and reception.

When the CPU writes data to UARTDR, the data enters the transmit FIFO.

When the CPU reads UARTDR, it retrieves received data from the receive FIFO.

```text
CPU
 |
 | Write
 v
UARTDR -> Transmit FIFO -> TX pin

RX pin -> Receive FIFO -> UARTDR
                              |
                              v
                             CPU
```

The lower eight bits carry the data byte.

The read value can also contain receive error information in additional bits.

#### 2. UARTFR: Flag Register

- Offset: `0x018`
- Access: Read-only

This register reports the current state of the UART.

Some important flags are:

| Bit | Name | Meaning |
|---|---|---|
| 0 | CTS | Clear To Send status |
| 3 | BUSY | UART is transmitting |
| 4 | RXFE | Receive FIFO Empty |
| 5 | TXFF | Transmit FIFO Full |
| 6 | RXFF | Receive FIFO Full |
| 7 | TXFE | Transmit FIFO Empty |

Two flags are especially important.

**TXFF:**

When set, the transmit FIFO is full. The CPU should not write another byte until space becomes available.

**RXFE:**

When set, the receive FIFO is empty. There is no received data available to read.

These flags are particularly useful when implementing polling-based communication.

#### 3. UARTIBRD: Integer Baud Rate Divisor

- Offset: `0x024`
- Access: Read/Write

This register stores the integer portion of the baud rate divisor.

#### 4. UARTFBRD: Fractional Baud Rate Divisor

- Offset: `0x028`
- Access: Read/Write

This register stores the fractional portion of the baud rate divisor.

Unlike the traditional 16550A divisor arrangement, PL011 uses separate integer and fractional baud rate registers.

The divisor is calculated using:

```text
BRD = UARTCLK / (16 × Baud Rate)
```

The integer portion is stored in UARTIBRD, and the fractional portion is represented using six bits in UARTFBRD.

We will calculate and configure these values in Step 06.

#### 5. UARTLCR_H: Line Control Register

- Offset: `0x02C`
- Access: Read/Write

This register configures the UART communication format.

It controls:

- Word length.
- FIFO enable.
- Number of stop bits.
- Parity.
- Break generation.

Notice that PL011 uses UARTLCR_H, while the 16550A uses LCR.

Their purposes are similar, but their register layouts and bit definitions are not identical.

#### 6. UARTCR: Control Register

- Offset: `0x030`
- Access: Read/Write

This register controls the operation of the UART.

Important controls include:

- UART enable.
- Transmitter enable.
- Receiver enable.

The driver must configure these controls appropriately before normal communication.

#### 7. Interrupt Registers

PL011 provides several registers for interrupt management:

| Register | Purpose |
|---|---|
| UARTIMSC | Enables or masks interrupt sources |
| UARTRIS | Reports raw interrupt status |
| UARTMIS | Reports masked interrupt status |
| UARTICR | Clears interrupt conditions |

We will study these registers when we implement interrupt-driven communication.

## 5.5 PL011 vs 16550A: Understanding the Differences

Both controllers perform the same fundamental job: serial communication.

However, their register layouts are different.

| Feature | PL011 | 16550A-compatible |
|---|---|---|
| Hardware example | Raspberry Pi 4B | Dell OptiPlex 7060 |
| Register access | MMIO | Port I/O in our example |
| Register layout | PL011-specific | 16550A-compatible |
| Data register | UARTDR | RBR / THR |
| Status register | UARTFR | LSR |
| Line control | UARTLCR_H | LCR |
| Baud rate | Integer + fractional divisor | DLL + DLM |
| FIFO control | UARTLCR_H and related controls | FCR |
| Interrupt management | Dedicated interrupt registers | IER and IIR |
| Register spacing | Generally 4-byte offsets | Consecutive byte offsets |

The important lesson is that a UART driver must understand the register specification of the controller it is written for.

We cannot take the PL011 register offsets and use them on a 16550A controller.

Similarly, we cannot use the 16550A DLAB mechanism to configure the PL011 baud rate.

The purpose of the registers may be similar, but the implementation is different.

## 5.6 UART Controller vs RS-232 Transceiver

One more distinction is important, especially considering our Dell DB9 experiments.

A UART controller handles the digital serial communication logic.

It generates and receives the UART bit stream.

However, a UART controller does not necessarily provide the electrical signalling required by every external interface.

For example, a traditional RS-232 interface uses different voltage levels and polarity compared with ordinary logic-level UART signals.

A transceiver such as MAX3232 converts between the UART's logic-level signals and RS-232 electrical signalling.

```text
CPU
 |
 v
UART Controller
 |
 | TX / RX logic-level signals
 v
MAX3232 Transceiver
 |
 | RS-232 electrical signals
 v
DB9 Connector
```

This is why we used a MAX3232 module during our experiments.

The UART controller and the RS-232 transceiver perform different jobs.

Also remember that a DB9 connector is only a connector. It does not itself define the UART controller or guarantee that the signals are TTL-level.

## 5.7 What We Have Learned

In this chapter, we examined the internal operation of a UART controller and its register layout.

We learned:

1. A UART converts parallel data into serial data and vice versa.
2. The transmitter and receiver use internal shift registers.
3. FIFOs temporarily store data for transmission and reception.
4. The CPU controls the UART through hardware registers.
5. Register offsets are specific to the UART controller.
6. The 16550A uses DLAB to switch access to its baud rate divisor registers.
7. PL011 uses separate integer and fractional baud rate registers.
8. Status registers tell the CPU when data can be transmitted or received.
9. Interrupt registers allow the UART to notify the CPU about communication events.
10. A UART controller and an external RS-232 transceiver are two different components.

We now understand the hardware registers that our driver needs to control.

In the next chapter, we will move from understanding the registers to actually configuring them.

## References and Further Reading

### ARM PL011

- [ARM PrimeCell UART (PL011) Technical Reference Manual](https://support.arm.com/documentation/ddi0183/g/introduction)
- [PL011 UART Operation](https://support.arm.com/documentation/ddi0183/f/functional-overview/operation/uart-operation?lang=en)
- [PL011 Register Summary](https://documentation-service.arm.com/static/5e8e3655fd977155116a9042#page=47)

### 16550A-Compatible UART

- [Linux Kernel: serial_reg.h](https://github.com/torvalds/linux/blob/master/include/uapi/linux/serial_reg.h)
- [AMD AXI UART 16550 Register Space](https://docs.amd.com/r/en-US/axi_uart16550/Register-Space)

### Linux Kernel

- [Linux Serial Driver Documentation](https://docs.kernel.org/driver-api/serial/)
- [Linux Device I/O Documentation](https://docs.kernel.org/driver-api/device-io.html)






# Step 06: Configuring the UART

In Step 05, we studied the UART registers. Now we will use them to
understand how a driver initializes a UART.

Our two examples use different controllers:

-   Raspberry Pi 4B: PL011 UART, accessed through MMIO.
-   Dell OptiPlex 7060: 16550A-compatible UART, accessed through Port
    I/O.

> **Safety:** These UARTs are already managed by Linux serial drivers.
> Do not access their registers directly while those drivers own them.
> Use an isolated test UART or safely detach the existing driver before
> low-level experiments.

## 6.1 What Does UART Initialization Involve?

A typical initialization sequence includes:

1.  Obtain and claim the hardware resources.
2.  Disable the UART or relevant transmit/receive functions as required
    by the controller.
3.  Configure the baud rate.
4.  Configure data bits, parity and stop bits.
5.  Configure the FIFOs.
6.  Clear pending status or interrupt conditions as required.
7.  Prepare interrupt handling, if interrupts will be used.
8.  Enable the UART, transmitter and receiver.

The exact order depends on the controller. Follow its technical
reference manual.

## 6.2 Understanding 8N1

A common UART configuration is **8N1**:

-   8 data bits
-   No parity
-   1 stop bit

A typical frame is:

``` text
Idle | Start | D0 D1 D2 D3 D4 D5 D6 D7 | Stop | Idle
  1  |   0   |          Data            |  1   |  1
```

The usual UART format sends the least significant data bit first. Both
communicating devices must agree on baud rate and frame format.

## 6.3 Configuring the 16550A-Compatible UART

Our Dell UART has an I/O base address of `0x3F8`. The system reported a
`base_baud` of 115200.

### Baud-rate divisor

A traditional 16550-compatible UART uses a divisor:

``` text
Baud rate = Input clock / (16 × Divisor)

Divisor = Input clock / (16 × Desired baud rate)
```

Using the reported base baud of 115200 and a desired baud rate of 9600:

``` text
Divisor = 115200 / (16 × 9600)
        = 12
        = 0x000C

DLL = 0x0C   (low byte)
DLM = 0x00   (high byte)
```

This example assumes the reported `base_baud` is the correct reference
for this UART. Verify the actual clocking details for the hardware being
used.

### Writing the divisor using DLAB

The driver performs the following sequence:

1.  Read LCR.
2.  Set bit 7, DLAB.
3.  Write the low divisor byte to offset `0x00`.
4.  Write the high divisor byte to offset `0x01`.
5.  Clear DLAB by restoring the intended LCR value.

Do not leave DLAB set. With DLAB set, offsets `0x00` and `0x01` no
longer refer to THR/RBR and IER.

### Configuring 8N1

For a standard 16550-compatible UART, the common 8N1 LCR value is:

``` text
LCR = 0x03
```

This selects eight data bits, no parity and one stop bit, with DLAB
clear.

### Configuring the FIFO

The FIFO Control Register (FCR) is written at offset `0x02`. A typical
setup enables the FIFOs and clears their contents. The receive trigger
level can also be selected.

FCR and IIR share offset `0x02`: FCR is accessed by writing, while IIR
is accessed by reading.

### Enabling interrupts

IER is at offset `0x01` when DLAB is clear. Enable only the interrupt
sources the driver is ready to handle. Initialize the handler and
software buffers before enabling UART interrupts.

## 6.4 Configuring the PL011 UART

PL011 uses a different register layout and baud-rate calculation.

Important registers include:

-   `UARTCR`: UART, transmitter and receiver control.
-   `UARTIBRD`: integer baud-rate divisor.
-   `UARTFBRD`: fractional baud-rate divisor.
-   `UARTLCR_H`: data format and FIFO configuration.
-   `UARTIMSC`: interrupt masks.
-   `UARTICR`: interrupt clear.

### Baud-rate calculation

PL011 calculates its baud-rate divisor from the UART input clock:

``` text
BRD = UARTCLK / (16 × Baud rate)

IBRD = integer part of BRD
FBRD = round(fractional part of BRD × 64)
```

For an illustrative UART input clock of 48 MHz and a desired baud rate
of 9600:

``` text
BRD = 48,000,000 / (16 × 9600)
    = 312.5

IBRD = 312
FBRD = round(0.5 × 64)
     = 32
```

This is an example calculation, not a claim that every Raspberry Pi
configuration uses a 48 MHz UART clock. Obtain the actual UART clock
from the platform's clock configuration and applicable BCM2711
documentation.

### Configuring the frame and FIFO

`UARTLCR_H` configures word length, parity, stop bits and FIFO enable.
For 8N1, select eight data bits, disable parity and select one stop bit.

`UARTCR` controls enabling the UART, transmitter and receiver. Configure
the divisors and line format before enabling normal operation, following
the PL011 programming sequence.

### Enabling interrupts

PL011 uses `UARTIMSC` to enable selected interrupt sources. `UARTRIS`
reports raw status, `UARTMIS` reports masked status, and `UARTICR`
clears interrupt conditions.

Prepare the handler and buffers before unmasking interrupt sources.

## 6.5 Comparing the Initialization Process

  Operation                16550A-compatible                 PL011
  ------------------------ --------------------------------- -------------------------------
  Baud divisor             DLL and DLM, using DLAB           IBRD and FBRD
  Data format              LCR                               LCR_H
  FIFO setup               FCR                               LCR_H and FIFO-level controls
  UART control             Implementation-specific control   CR
  Interrupt enable         IER                               IMSC
  Interrupt status         IIR and LSR                       RIS and MIS
  Access in our examples   `inb()` / `outb()`                `readl()` / `writel()`

The purpose is similar, but the register operations are not
interchangeable.

## 6.6 What We Learned

-   UART initialization configures speed, frame format, buffering and
    interrupt behaviour.
-   8N1 means eight data bits, no parity and one stop bit.
-   16550-compatible UARTs use DLL/DLM and DLAB.
-   PL011 uses integer and fractional divisor registers.
-   The input clock must be known before calculating a divisor.
-   Interrupts should be enabled only after the handler and buffers are
    ready.

Next, we will implement basic transmission and reception using polling.

## References and Further Reading

-   [ARM PrimeCell UART (PL011) Technical Reference
    Manual](https://developer.arm.com/documentation/ddi0183/latest/)
-   [Linux 8250 Serial Driver
    Source](https://github.com/torvalds/linux/tree/master/drivers/tty/serial/8250)
-   [Linux Serial Driver
    Documentation](https://docs.kernel.org/driver-api/serial/)
-   [Linux Device I/O
    Documentation](https://docs.kernel.org/driver-api/device-io.html)

------------------------------------------------------------------------

# Step 07: Polling-Based UART Communication

In Step 06, we configured the UART. Now we will look at the simplest way
to transmit and receive data: **polling**.

Polling means repeatedly checking a hardware status register to find out
whether the UART is ready.

## 7.1 What Is Polling?

Suppose the CPU wants to transmit a byte, but the UART is still
transmitting an earlier byte. The CPU checks a status register until the
transmitter can accept more data.

``` text
Check status
    |
    v
Ready?
  |    |
 No   Yes
  |    |
  +----+
       |
       v
 Perform operation
```

This is also called busy waiting.

## 7.2 Polling-Based Transmission

The general procedure is:

1.  Check whether the transmitter can accept data.
2.  If it cannot, keep checking.
3.  When it is ready, write the byte to the transmit register.
4.  Repeat for the next byte.

### 16550A-compatible UART

The driver checks the `THRE` bit in LSR:

-   LSR offset: `0x05`
-   THRE: bit 5
-   THRE set: the transmitter holding register can accept another byte.

Conceptual code:

``` c
while (!(inb(base + UART_LSR) & UART_LSR_THRE))
        cpu_relax();

outb(ch, base + UART_TX);
```

`UART_LSR` and `UART_TX` are symbolic offsets. `base` is the I/O port
base.

A real driver should use a bounded timeout or an appropriate kernel
polling helper. It should not wait forever if the hardware never becomes
ready.

### PL011 UART

PL011 checks the `TXFF` flag in `UARTFR`:

-   `UARTFR` offset: `0x018`
-   TXFF: bit 5
-   TXFF set: transmit FIFO is full.

Conceptual code:

``` c
while (readl(base + UARTFR) & UARTFR_TXFF)
        cpu_relax();

writel(ch, base + UARTDR);
```

Use the register access width specified by the controller.

## 7.3 Polling-Based Reception

The driver checks whether received data is available and reads it when
ready.

### 16550A-compatible UART

The driver checks the `DR` (Data Ready) bit in LSR:

-   LSR offset: `0x05`
-   DR: bit 0
-   DR set: received data is available.

``` c
if (inb(base + UART_LSR) & UART_LSR_DR)
        ch = inb(base + UART_RX);
```

### PL011 UART

The driver checks the `RXFE` flag in UARTFR:

-   UARTFR offset: `0x018`
-   RXFE: bit 4
-   RXFE set: receive FIFO is empty.

``` c
if (!(readl(base + UARTFR) & UARTFR_RXFE))
        ch = readl(base + UARTDR) & 0xff;
```

A complete driver must also inspect receive error information and follow
the controller's error-clearing procedure.

## 7.4 Transmitting a String

A string can be transmitted by repeating the transmit operation for each
character:

``` c
static void uart_puts(const char *s)
{
        while (*s)
                uart_putc(*s++);
}
```

The actual `uart_putc()` implementation depends on the controller. This
is a conceptual example, not a complete production implementation.

## 7.5 Handling Basic Errors

UART reception can encounter several errors:

-   **Overrun:** New data arrives before previous data has been
    consumed.
-   **Parity error:** The received parity bit does not match the
    expected value.
-   **Framing error:** The expected stop-bit condition was not detected.
-   **Break:** The RX line remains in the break condition for longer
    than specified.

The 16550-compatible UART reports line status through LSR. PL011 reports
receive error information through its data and receive-status registers.

A driver must inspect the relevant status and handle errors according to
the hardware specification.

## 7.6 Why Polling Is Not Always Ideal

Polling is easy to understand, but the CPU repeatedly checks the status
register while waiting.

For example, transmitting one character with 8N1 requires about ten bit
periods. At 9600 baud:

``` text
10 bits / 9600 bits per second
= approximately 1.04 milliseconds
```

Busy waiting for long periods can waste CPU time.

Polling is still useful for:

-   Early boot code.
-   Simple debugging output.
-   Short, bounded hardware operations.
-   Situations where interrupts are unavailable.

For normal asynchronous serial communication, interrupt-driven operation
is usually more efficient.

## 7.7 Testing Polling Communication

For a controlled test, connect compatible UART interfaces:

-   TX of the first interface to RX of the second.
-   RX to TX if two-way communication is required.
-   Common signal ground.
-   Matching baud rate and frame format.
-   Correct electrical signalling and voltage levels.

Do not connect RS-232 voltage levels directly to a 3.3 V UART pin. Use a
suitable transceiver such as a MAX3232 when required.

A loopback test can also help, if supported by the controller and
enabled according to its documentation.

Useful commands for an existing Linux serial device:

``` bash
dmesg | grep -i tty
ls -l /dev/ttyS*
ls -l /dev/ttyAMA*
stty -F /dev/ttyS0 9600 cs8 -cstopb -parenb
```

These commands configure an existing TTY device. They do not test a
custom raw-register driver while another driver owns the UART.

## 7.8 What We Learned

-   Polling repeatedly checks a hardware status register.
-   16550-compatible transmission checks THRE.
-   PL011 transmission checks TXFF.
-   16550-compatible reception checks DR.
-   PL011 reception checks RXFE.
-   Polling is simple but can waste CPU time.
-   Robust polling needs timeouts and error handling.

Next, we will learn how the UART can notify the CPU when it needs
attention.

## References and Further Reading

-   [Linux 8250 Serial
    Driver](https://github.com/torvalds/linux/tree/master/drivers/tty/serial/8250)
-   [ARM PrimeCell UART (PL011) Technical Reference
    Manual](https://developer.arm.com/documentation/ddi0183/latest/)
-   [Linux Serial Driver
    Documentation](https://docs.kernel.org/driver-api/serial/)

------------------------------------------------------------------------

# Step 08: Interrupt-Driven UART Communication

Polling requires the CPU to keep checking the UART. Interrupt-driven
communication allows the CPU to do other work and be notified when a
configured UART event occurs.

## 8.1 What Is a Hardware Interrupt?

An interrupt is a signal that requests the CPU's attention.

For example, when a UART receives data, it can raise an interrupt. The
processor enters its interrupt-handling path and Linux invokes the
registered handler.

``` text
UART receives data
       |
       v
UART interrupt condition
       |
       v
Interrupt controller signals CPU
       |
       v
Linux invokes registered handler
       |
       v
Driver services the UART
       |
       v
Return from interrupt
```

The actual path includes the platform's interrupt controller and
architecture-specific interrupt handling.

## 8.2 Interrupts in Linux

A driver can request an interrupt using:

``` c
request_irq()
```

Or use the device-managed version:

``` c
devm_request_irq()
```

A simplified handler looks like this:

``` c
static irqreturn_t uart_irq_handler(int irq, void *dev_id)
{
        /* Identify and service the interrupt */

        return IRQ_HANDLED;
}
```

A conceptual registration:

``` c
ret = devm_request_irq(dev, irq,
                       uart_irq_handler,
                       0, "my_uart", data);
```

If requesting the IRQ fails, the driver must not enable the UART
interrupt source.

## 8.3 What Happens When an Interrupt Occurs?

A simplified sequence:

1.  The UART detects an enabled interrupt condition.
2.  The UART signals its interrupt output.
3.  The interrupt controller routes the interrupt.
4.  Linux dispatches it to the registered handler.
5.  The handler checks the device's interrupt status.
6.  The handler services the event.
7.  The condition is cleared or serviced as specified by the hardware.
8.  The handler returns.

The handler should be short. It must not perform operations that can
sleep. If more work is needed, the driver can use a threaded IRQ or
schedule suitable deferred work.

## 8.4 UART Interrupt Sources

Common UART interrupt sources include:

-   Receive data available.
-   Receive FIFO reaching a trigger level.
-   Receive timeout.
-   Transmitter ready for more data.
-   Receiver line-status error.
-   Modem-status change.

The exact sources depend on the controller.

### 16550A-compatible UART

Important registers:

-   IER enables interrupt sources.
-   IIR identifies the interrupt cause.
-   LSR reports line status.
-   FCR configures FIFO operation.

The driver reads IIR to identify the pending condition and services it
according to the controller's priority and clearing rules.

### PL011 UART

Important registers:

-   `UARTIMSC`: enables or masks interrupt sources.
-   `UARTRIS`: raw interrupt status.
-   `UARTMIS`: masked interrupt status.
-   `UARTICR`: clears interrupt conditions.

The driver checks the status, services the event and clears the
appropriate condition according to the PL011 specification.

## 8.5 Receive Interrupt Handling

A typical receive path is:

1.  Read the interrupt status.
2.  Determine whether a receive condition is active.
3.  Read available bytes from the receive FIFO.
4.  Put the bytes into a software receive buffer.
5.  Service or clear the interrupt condition as specified.
6.  Wake any process waiting for data.
7.  Return from the handler.

Conceptual structure:

``` c
static irqreturn_t uart_irq_handler(int irq, void *dev_id)
{
        struct my_uart *uart = dev_id;

        /* Check whether this device caused the interrupt */
        /* Read available received bytes */
        /* Put bytes into the receive buffer */
        /* Wake any process waiting for data */

        return IRQ_HANDLED;
}
```

The real implementation must use the correct register accessors,
synchronization and interrupt-clearing sequence.

## 8.6 Transmit Interrupt Handling

Transmit interrupts are useful when the driver has data waiting to be
sent.

1.  Userspace writes data to the driver.
2.  The driver stores it in a transmit buffer.
3.  The driver enables the transmit-ready interrupt.
4.  The UART raises an interrupt when it can accept more data.
5.  The handler moves bytes into the hardware FIFO.
6.  When no data remains, the driver disables the transmit interrupt.

Disable the transmit interrupt when the software buffer is empty.
Otherwise, some UARTs can repeatedly interrupt because the transmitter
is already ready.

## 8.7 Shared Interrupts

Some devices share an interrupt line.

Linux supports shared IRQs, but a driver must request shared handling
with the appropriate flag and determine whether its own device generated
the interrupt.

For example:

``` c
request_irq(irq, handler, IRQF_SHARED, name, dev_id);
```

For a shared interrupt, `dev_id` must be unique and non-NULL. The
handler should return `IRQ_NONE` if the interrupt did not originate from
its device, and `IRQ_HANDLED` when it handled the device's interrupt.

Do not add `IRQF_SHARED` automatically. Use it only when the hardware
and interrupt configuration require it.

## 8.8 Interrupt Context and Synchronization

Important rules:

-   Do not sleep inside a hard IRQ handler.
-   Do not take a mutex in a hard IRQ handler.
-   Keep the handler short.
-   Protect shared data accessed from process and interrupt contexts.
-   Do not access hardware after its resources have been released.
-   Disable device interrupt sources and synchronize interrupt handling
    during teardown.

Spinlocks are commonly used for small shared data structures accessed
from interrupt context. The correct locking method depends on every
context that accesses the data.

## 8.9 Testing Interrupt-Driven Communication

Test each part independently:

1.  Confirm the correct IRQ is assigned.
2.  Confirm the driver successfully requested it.
3.  Enable one interrupt source at a time.
4.  Generate the corresponding UART event.
5.  Confirm the handler runs.
6.  Verify received data reaches the software buffer.
7.  Verify transmitted data is sent correctly.
8.  Check for lost data and interrupt storms.

Useful commands:

``` bash
cat /proc/interrupts
dmesg | tail -n 50
```

Compare the interrupt count before and after generating a UART event. An
increasing count alone does not prove the data path works. Verify the
actual data too.

## 8.10 What We Learned

-   Interrupts let hardware notify the CPU about events.
-   Linux drivers register handlers through IRQ APIs.
-   UART controllers provide different interrupt sources and status
    registers.
-   Receive interrupts move data from hardware FIFOs into software
    buffers.
-   Transmit interrupts move queued data into hardware FIFOs.
-   Hard IRQ handlers must not sleep and should remain short.
-   Shared IRQ handlers must identify whether their device caused the
    interrupt.
-   Interrupt sources must be disabled and handlers synchronized during
    teardown.

Next, we will build the interface that allows userspace applications to
communicate with our driver.

## References and Further Reading

-   [Linux Generic IRQ
    Documentation](https://docs.kernel.org/core-api/genericirq.html)
-   [Linux Serial Driver
    Documentation](https://docs.kernel.org/driver-api/serial/)
-   [Linux Workqueue
    Documentation](https://docs.kernel.org/core-api/workqueue.html)

------------------------------------------------------------------------

# Step 09: Communicating With the Driver From Userspace

A device driver is usually not useful on its own. Applications need a
way to communicate with it.

A terminal program, Python application or another userspace program may
want to transmit and receive serial data. Linux provides interfaces for
this.

## 9.1 How Userspace Communicates With a Driver

Userspace applications generally cannot access hardware registers
directly. They communicate through kernel interfaces.

``` text
Userspace Application
        |
        | open(), read(), write(), ioctl()
        v
Kernel Interface
        |
        v
Device Driver
        |
        v
UART Hardware
```

The driver receives requests, performs hardware operations and returns
results.

## 9.2 Character Devices

A character device provides a stream-oriented interface to userspace.

Examples include serial ports, terminals and some input devices.

Character devices commonly support opening, reading, writing and
device-specific control operations.

A serial port such as `/dev/ttyS0` is exposed through the Linux TTY
subsystem, which uses character-device infrastructure.

## 9.3 Device Nodes

Userspace accesses many devices through special entries under `/dev`.

Examples:

``` text
/dev/ttyS0
/dev/ttyAMA3
```

These are device nodes, not ordinary files containing serial data. They
identify kernel-managed device interfaces.

When an application opens a device node, the kernel uses its device
number to locate the appropriate registered interface.

## 9.4 Major and Minor Numbers

Character devices use two numbers:

-   **Major number:** Identifies the driver or device class.
-   **Minor number:** Identifies a particular device instance managed by
    that driver.

Inspect them with:

``` bash
ls -l /dev/ttyS0
```

The exact numbers vary by system and kernel configuration. Applications
should not hardcode them.

## 9.5 Registering a Character Device

Linux provides APIs for registering character devices. A traditional
approach uses:

``` c
alloc_chrdev_region()
cdev_init()
cdev_add()
```

A simplified sequence:

1.  Allocate a device number.
2.  Initialize a `struct cdev`.
3.  Associate it with a `file_operations` structure.
4.  Add the character device.
5.  Create a device-class entry and device node as appropriate.

A simplified file-operations structure:

``` c
static const struct file_operations my_fops = {
        .owner          = THIS_MODULE,
        .open           = my_open,
        .read           = my_read,
        .write          = my_write,
        .unlocked_ioctl = my_ioctl,
        .release        = my_release,
};
```

A real implementation needs correct initialization, error handling and
cleanup.

## 9.6 Understanding File Operations

  Callback            Purpose
  ------------------- ---------------------------------------------
  `.open`             Called when a process opens the device
  `.read`             Called when a process reads from the device
  `.write`            Called when a process writes to the device
  `.unlocked_ioctl`   Handles device-specific control requests
  `.release`          Called when the file is closed

### open()

An application might call:

``` c
fd = open("/dev/my_uart", O_RDWR);
```

The kernel invokes the driver's `.open` callback. The driver can check
state and associate private data with the open file.

### write()

An application might call:

``` c
write(fd, "Hello", 5);
```

The driver receives data from userspace and queues or transmits it
through the UART.

The driver must use safe user-memory access functions such as
`copy_from_user()`. It must not directly dereference a userspace
pointer.

### read()

An application might call:

``` c
read(fd, buffer, sizeof(buffer));
```

The driver provides received data, generally using `copy_to_user()` to
copy from a kernel buffer.

A read may block until data is available, or return immediately
depending on the driver's semantics and file flags.

### ioctl()

Applications sometimes need device-specific controls:

``` c
ioctl(fd, MY_UART_GET_STATUS, &status);
```

For serial ports, many standard configuration operations are already
provided through TTY and termios. Prefer existing standard interfaces
when suitable.

## 9.7 Blocking and Nonblocking Operations

In blocking mode, an application can wait until data is available.

In nonblocking mode, a read returns immediately if data is unavailable,
commonly with `-EAGAIN`.

For example:

``` c
fd = open("/dev/my_uart", O_RDWR | O_NONBLOCK);
```

Linux also provides `poll()`, `select()` and `epoll()` so applications
can wait for readiness without repeatedly calling `read()`.

A custom character driver should implement the appropriate `.poll`
callback if it supports readiness notification.

## 9.8 Why Buffers Are Needed

Hardware FIFOs are small. Applications may write more data than the UART
can transmit immediately, and data can arrive while an application is
busy.

A driver therefore generally uses software buffers:

``` text
Userspace write()
       |
       v
Transmit Software Buffer
       |
       v
UART Transmit FIFO
       |
       v
UART TX

UART RX
       |
       v
Receive FIFO
       |
       v
Receive Software Buffer
       |
       v
Userspace read()
```

These buffers separate application timing from UART transmission timing.

## 9.9 The Linux TTY and Serial Core Subsystems

Linux already has a mature serial infrastructure. Every UART driver does
not need to invent its own character-device interface.

Two important parts are:

-   **TTY subsystem:** Provides terminal and character-device behaviour.
-   **Serial core:** Provides common infrastructure for serial drivers.

A hardware-specific driver can register with the serial core and provide
operations for its UART controller.

Examples:

-   The 8250 serial driver supports 16550-compatible UARTs.
-   The PL011 driver supports ARM PrimeCell PL011 controllers.

These drivers integrate with Linux serial infrastructure and expose
ports through TTY devices.

### Why use serial core?

For a proper Linux UART driver, integrating with serial core is
generally the right long-term approach. It provides standard serial
interfaces, termios configuration, TTY buffering and line discipline,
and common serial-port management.

A custom character device can be useful as a learning exercise or for a
device-specific interface, but it should not replace the TTY/serial
framework without a good reason.

## 9.10 Testing From Userspace

For an existing serial port:

``` bash
stty -F /dev/ttyS0 9600 cs8 -cstopb -parenb
printf 'Hello UART\n' > /dev/ttyS0
```

A terminal program such as `picocom` or `minicom` can be used to receive
data, with the correct port and serial settings.

These commands test the existing Linux serial driver. They do not test a
separate custom driver unless it has registered the appropriate
userspace interface.

## 9.11 What We Learned

-   Userspace communicates with drivers through kernel interfaces.
-   Character devices provide stream-oriented access.
-   Device nodes identify kernel-managed device interfaces.
-   Major and minor numbers identify character-device instances.
-   `file_operations` connects system calls to driver callbacks.
-   `read()`, `write()`, `open()` and `ioctl()` are common operations.
-   Software buffers handle differences between application and UART
    speeds.
-   Linux already provides TTY and serial core for UART drivers.

## References and Further Reading

-   [TTY Documentation](https://docs.kernel.org/driver-api/tty/)
-   [Linux Serial Driver
    Documentation](https://docs.kernel.org/driver-api/serial/)
-   [Linux Device Drivers
    Infrastructure](https://docs.kernel.org/driver-api/infrastructure.html)
-   [Linux Kernel Documentation](https://docs.kernel.org/)

------------------------------------------------------------------------

# Step 10: Making the Driver Reliable

A driver that works in a simple test is not necessarily reliable. Real
systems involve concurrency, timing, errors, resource management and
unexpected conditions.

## 10.1 Why Reliability Matters

Imagine that a UART interrupt handler receives data while a userspace
process reads the receive buffer. At the same time, another process may
write data for transmission.

These operations can happen concurrently.

Without synchronization, the driver may lose data, corrupt buffers,
observe inconsistent state or access hardware after it has been
detached.

## 10.2 Synchronization and Shared Data

Shared data in a UART driver may include:

-   Receive and transmit buffers.
-   Buffer read and write positions.
-   UART state.
-   Interrupt-enable state.
-   Device state.

The interrupt handler and process-context operations may access the same
data. We need to protect it.

## 10.3 Spinlocks

A spinlock protects shared data. If the lock is unavailable, the caller
waits by spinning. It does not sleep.

Example:

``` c
spinlock_t lock;

spin_lock_init(&lock);

spin_lock(&lock);
/* Access shared data */
spin_unlock(&lock);
```

When the same lock is accessed from process context and a hard IRQ
handler on the same CPU, the process-context side generally needs an
IRQ-safe variant:

``` c
unsigned long flags;

spin_lock_irqsave(&lock, flags);

/* Access shared data */

spin_unlock_irqrestore(&lock, flags);
```

This prevents a local interrupt from interrupting code while it holds
the lock and then trying to acquire that same lock.

Do not hold a spinlock while performing operations that can sleep.

## 10.4 Mutexes

A mutex is a sleeping lock. If it cannot be acquired, the calling task
can sleep until the lock becomes available.

``` c
struct mutex lock;

mutex_init(&lock);

mutex_lock(&lock);

/* Protected operation */

mutex_unlock(&lock);
```

Mutexes are suitable for process-context operations that may sleep. They
must not be used in a hard interrupt handler.

  Feature                          Spinlock                  Mutex
  -------------------------------- ------------------------- ----------------------------
  Can sleep while waiting?         No                        Yes
  Suitable for hard IRQ handler?   With correct usage        No
  Typical use                      Short critical sections   Process-context operations

Use the simplest locking mechanism that is correct for all access
contexts.

## 10.5 Buffer Management

A UART driver generally needs software transmit and receive buffers.

A common choice is a circular buffer, also called a ring buffer. It uses
a fixed-size memory area and two positions:

-   Head: where new data is inserted.
-   Tail: where existing data is removed.

When the end is reached, an index wraps around to the beginning. This
avoids moving all remaining data after each operation.

### Receive buffer

The interrupt handler places received bytes into the receive buffer. A
userspace read operation retrieves them.

If the buffer becomes full, the driver must define what happens. It
might drop new data and record an overrun, apply backpressure where
supported, or use a different buffering strategy.

### Transmit buffer

Userspace writes data into a transmit buffer. The transmit interrupt
handler moves bytes from that buffer into the hardware FIFO. When the
buffer becomes empty, the driver disables the transmit interrupt.

## 10.6 Wait Queues and Readiness

A userspace process may call `read()` when no data is available. A
blocking driver can put the process to sleep using a wait queue.

A simplified pattern:

``` c
wait_event_interruptible(rx_wait_queue,
                         data_available());
```

When the interrupt handler receives data and updates the buffer, it can
wake waiting processes:

``` c
wake_up_interruptible(&rx_wait_queue);
```

For nonblocking and readiness-based operations, a custom character
driver should also implement an appropriate `.poll` callback.

A driver integrated with TTY/serial core should use the established
subsystem mechanisms.

## 10.7 Handling Errors and Edge Cases

A reliable driver must consider more than successful communication.

### Hardware not ready

The UART may never become ready. Use a timeout rather than waiting
forever.

### Receive overrun

The hardware FIFO may fill before the driver consumes the data. Record
and report the error appropriately.

### Framing and parity errors

The received data may not match the configured frame format. Inspect the
status and follow the controller's error-handling rules.

### Interrupt storms

An interrupt source may remain active because the driver did not service
or clear it correctly. Identify the source and follow the hardware
documentation.

### Resource acquisition failure

A resource may already be claimed by another driver. Fail cleanly
instead of accessing hardware the driver does not own.

### Device removal

When a device is unbound or a module is removed, stop new operations and
clean up safely.

## 10.8 Resource Cleanup

Every resource acquired during initialization must be released
appropriately.

  Acquired resource         Cleanup
  ------------------------- ------------------------------
  MMIO mapping              Unmap it, unless managed
  I/O port range            Release the requested region
  IRQ                       Free it, unless managed
  Kernel buffer             Free allocated memory
  Character-device number   Unregister it
  Cdev                      Delete it
  Device/class entry        Destroy or unregister it
  Workqueue                 Cancel work and destroy it
  Timer                     Stop and delete it

Managed APIs such as `devm_ioremap_resource()` and `devm_request_irq()`
simplify resource release. They do not remove the need to stop hardware
activity and ensure callbacks cannot access freed state.

A safe teardown generally involves:

1.  Prevent new operations from starting.
2.  Disable UART interrupt sources.
3.  Stop or disable the hardware as appropriate.
4.  Synchronize with any running interrupt handler.
5.  Cancel pending work and timers.
6.  Unregister userspace interfaces.
7.  Release buffers and other resources.

The exact order depends on the driver design.

## 10.9 Testing and Debugging

Test the driver in stages rather than trying to validate everything at
once.

### Stage 1: Device discovery

-   Confirm the hardware is present.
-   Confirm the expected device framework.
-   Confirm the assigned resources.

### Stage 2: Driver binding

-   Confirm the driver matches the intended device.
-   Confirm `probe()` is called.
-   Confirm resource acquisition succeeds.
-   Confirm `remove()` cleans up correctly.

### Stage 3: UART configuration

-   Verify baud rate.
-   Verify data bits, parity and stop bits.
-   Verify FIFO configuration.
-   Confirm transmitter and receiver are enabled.

### Stage 4: Polling communication

-   Send a known byte.
-   Receive a known byte.
-   Verify the data.
-   Test multiple bytes, timeouts and errors.

### Stage 5: Interrupt communication

-   Verify IRQ registration.
-   Confirm the handler runs.
-   Test receive and transmit interrupts.
-   Check for lost data and interrupt storms.

### Stage 6: Userspace interface

-   Test open and close.
-   Test reads and writes.
-   Test blocking and nonblocking behaviour.
-   Test error handling.

Useful commands:

``` bash
dmesg -w
cat /proc/interrupts
cat /proc/ioports
cat /proc/tty/driver/serial
ls -l /dev/ttyS*
ls -l /dev/ttyAMA*
```

Available files and output depend on the system and kernel
configuration.

## 10.10 Comparing With Existing Linux Drivers

Linux already contains mature drivers for both of our UART examples.

For the Dell's 16550A-compatible UART, study the 8250 serial driver.

For the Raspberry Pi's PL011 UART, study the PL011 driver.

Useful source locations:

``` text
drivers/tty/serial/8250/
drivers/tty/serial/amba-pl011.c
```

Study how these drivers:

-   Register with the serial core.
-   Obtain hardware resources.
-   Manage UART clocks.
-   Handle interrupts.
-   Manage transmit and receive buffers.
-   Apply termios configuration.
-   Handle power management and shutdown.

Production drivers are not merely register-access examples. They
integrate with multiple Linux subsystems and support hardware
variations.

## 10.11 Choosing the Right Driver Architecture

There are two goals to distinguish.

**Goal A: Learn how UART hardware and Linux driver binding work.**

A small experimental driver for a controlled UART is useful for
understanding registers, resources, polling and interrupts.

**Goal B: Build a practical Linux serial driver.**

Integrating with the Linux serial core is generally the right long-term
approach. It provides standard TTY behaviour and avoids reimplementing
existing serial infrastructure.

For this project, learn the lower-level mechanisms first, then compare
the implementation with the existing 8250 and PL011 drivers.

Do not create a competing driver for a UART while the normal Linux
driver is still using it.

## 10.12 What We Learned

-   Shared data needs synchronization.
-   Spinlocks and mutexes serve different purposes.
-   Circular buffers are useful for transmit and receive data.
-   Wait queues allow processes to sleep until data is available.
-   A driver must handle timeouts, errors, resource conflicts and device
    removal.
-   Every acquired resource needs a safe cleanup path.
-   Testing should proceed in stages.
-   Existing Linux serial drivers are valuable references.
-   Serial core is the preferred foundation for a production serial
    driver.

------------------------------------------------------------------------

# Appendix

## A. Useful Linux Commands

### Hardware discovery

``` bash
# List AMBA devices
ls /sys/bus/amba/devices/

# List AMBA drivers
ls /sys/bus/amba/drivers/

# List PnP devices
ls /sys/bus/pnp/devices/

# Inspect the Dell UART's PnP ID
cat /sys/bus/pnp/devices/00:00/id

# Inspect PnP resources
cat /sys/bus/pnp/devices/00:00/resources

# Inspect the active driver
readlink -f /sys/bus/pnp/devices/00:00/driver
```

### Device Tree

``` bash
# Active Device Tree
ls /sys/firmware/devicetree/base/

# Convert active tree to DTS
dtc -I fs -O dts \
    -o running-device-tree.dts \
    /sys/firmware/devicetree/base

# Search for serial nodes
grep -in -A 15 -B 5 'serial@' running-device-tree.dts
```

### Hardware resources

``` bash
# I/O port resource assignments
cat /proc/ioports

# Memory resource assignments
cat /proc/iomem

# Serial driver information
cat /proc/tty/driver/serial
```

### Kernel modules

``` bash
# Running kernel version
uname -r

# List loaded modules
lsmod

# Load a module
sudo insmod my_driver.ko

# Remove a module
sudo rmmod my_driver

# Inspect module information
modinfo my_driver.ko

# Kernel logs
sudo dmesg

# Follow kernel logs
sudo dmesg -w
```

### Interrupts and serial devices

``` bash
# Interrupt counts
cat /proc/interrupts

# Serial device nodes
ls -l /dev/ttyS*
ls -l /dev/ttyAMA*
```

## B. Important Linux Kernel APIs

This is a quick reference. Check the documentation and function
signatures for the kernel version being targeted.

  -----------------------------------------------------------------------
  Purpose                             API or structure
  ----------------------------------- -----------------------------------
  Register an AMBA driver             `struct amba_driver`

  Register a PnP driver               `struct pnp_driver`

  Register a platform driver          `struct platform_driver`

  Initialize a module                 `module_init()`

  Clean up a module                   `module_exit()`

  Map MMIO                            `ioremap()`

  Managed MMIO resource mapping       `devm_ioremap_resource()`

  Read MMIO                           `readb()`, `readw()`, `readl()`

  Write MMIO                          `writeb()`, `writew()`, `writel()`

  Read Port I/O                       `inb()`, `inw()`, `inl()`

  Write Port I/O                      `outb()`, `outw()`, `outl()`

  Request an I/O port region          `request_region()`

  Request an MMIO region              `request_mem_region()`

  Request an IRQ                      `request_irq()`

  Managed IRQ request                 `devm_request_irq()`

  Spinlock                            `spin_lock()`, `spin_unlock()`

  IRQ-safe spinlock                   `spin_lock_irqsave()`,
                                      `spin_unlock_irqrestore()`

  Mutex                               `mutex_lock()`, `mutex_unlock()`

  Wait queue                          `wait_event_interruptible()`

  Wake a wait queue                   `wake_up_interruptible()`

  Copy from userspace                 `copy_from_user()`

  Copy to userspace                   `copy_to_user()`

  Register a character-device number  `alloc_chrdev_region()`

  Add a character device              `cdev_add()`

  Register a serial port              Serial-core APIs such as
                                      `uart_add_one_port()`
  -----------------------------------------------------------------------

## C. Hardware References

### Raspberry Pi 4B and BCM2711

-   [BCM2711 ARM Peripherals
    Documentation](https://datasheets.raspberrypi.com/bcm2711/bcm2711-peripherals.pdf)
-   [Raspberry Pi
    Documentation](https://www.raspberrypi.com/documentation/)
-   [ARM PrimeCell UART (PL011) Technical Reference
    Manual](https://developer.arm.com/documentation/ddi0183/latest/)

### Dell OptiPlex and 16550-Compatible UART

-   [Linux 8250 Serial Driver
    Source](https://github.com/torvalds/linux/tree/master/drivers/tty/serial/8250)
-   [Linux Serial Register
    Definitions](https://github.com/torvalds/linux/blob/master/include/uapi/linux/serial_reg.h)
-   [Linux Serial Driver
    Documentation](https://docs.kernel.org/driver-api/serial/)

## D. Troubleshooting Notes

### Module build fails

Check:

``` bash
uname -r
ls -l /lib/modules/$(uname -r)/build
```

Make sure the correct kernel headers and build files are installed.

### Module loads but probe is not called

Check:

-   Is the driver registered with the correct bus framework?
-   Does the device exist?
-   Does the driver's ID table match the device?
-   Is the device already bound to another driver?
-   Did driver registration succeed?

### Resource request fails

Check:

``` bash
cat /proc/ioports
cat /proc/iomem
```

Another driver may already own the resource. Do not force access to a
resource owned by another driver.

### UART sends incorrect characters

Check:

-   Baud rate on both ends.
-   Data bits, parity and stop bits.
-   UART input clock and divisor calculation.
-   TX/RX wiring.
-   Electrical signal compatibility.
-   Common ground where required.

### UART receives no data

Check:

-   RX wiring.
-   Correct device and pin selection.
-   Whether the receiver is enabled.
-   Whether the receive FIFO contains data.
-   Whether the external transceiver is powered and correctly connected.
-   Whether another driver or process owns the serial interface.

### Interrupt handler is not called

Check:

-   The correct IRQ was obtained.
-   IRQ registration succeeded.
-   The UART interrupt source is enabled.
-   The interrupt is not masked elsewhere.
-   The interrupt condition is being generated.
-   The interrupt status and clearing sequence are correct.

### System becomes unstable

A low-level driver can affect the entire kernel. Use a safe test system,
retain another way to access the machine, inspect kernel logs and avoid
unbinding devices required by the running system.

## E. Glossary

  -----------------------------------------------------------------------
  Term                                Meaning
  ----------------------------------- -----------------------------------
  UART                                Universal Asynchronous
                                      Receiver/Transmitter

  SoC                                 System on Chip

  MMIO                                Memory-Mapped I/O

  Port I/O                            Separate I/O address space,
                                      commonly used on x86

  Device Tree                         Hardware description mechanism used
                                      by Linux

  ACPI                                Firmware interface for hardware
                                      configuration and power management

  PnP                                 Plug and Play device framework

  AMBA                                Arm's Advanced Microcontroller Bus
                                      Architecture

  FIFO                                First In, First Out buffer

  IRQ                                 Interrupt Request

  ISR                                 Interrupt Service Routine

  DLAB                                Divisor Latch Access Bit

  LCR                                 Line Control Register

  LSR                                 Line Status Register

  THR                                 Transmitter Holding Register

  RBR                                 Receiver Buffer Register

  TTY                                 Linux terminal and serial-device
                                      subsystem

  Kbuild                              Linux kernel build system

  Kernel module                       Code that can be loaded into the
                                      running kernel

  Probe                               Driver callback used when binding
                                      to a device

  Remove                              Driver callback used when detaching
                                      from a device

  Ring buffer                         Circular software buffer

  Termios                             Standard interface for terminal and
                                      serial-port configuration
  -----------------------------------------------------------------------

------------------------------------------------------------------------

# Final Note

This guide has introduced the major concepts involved in understanding
and developing a Linux UART driver, from hardware discovery through
userspace communication and reliability.

We used two systems:

-   Raspberry Pi 4B with its BCM2711 SoC and PL011 UART.
-   Dell OptiPlex 7060 with its 16550A-compatible UART.

The examples show that the same type of peripheral can be discovered,
represented and accessed differently depending on the hardware
architecture and Linux device framework.

The next practical stage is to turn these concepts into a working
implementation. Start with a controlled test device, study the existing
Linux serial drivers, and build the driver in small, testable stages.

**The Linux kernel already has mature PL011 and 8250 drivers. Studying
those implementations is an essential part of learning how a
production-quality UART driver is built.**
