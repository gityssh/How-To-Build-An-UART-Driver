# How-To-Build-An-UART-Driver
If you want to build your own linux driver from scratch, specifically a UART driver then this repo will guid you through all the steps required to build an UART driver from scratch on a linux environment. This not only involves code ad it's explanation but the whole linux subsystems which are related to device driver as well.



# Step 01: Hardware Investigation

## 1. Introduction

Before developing a Linux device driver, we must understand the hardware we intend to control.

A device driver is software that allows the Linux kernel to communicate with and manage a hardware device. However, the kernel cannot operate a device without knowing certain fundamental details about it.

Hardware investigation is the process of identifying a device, understanding its architecture, determining how it is connected to the system, and discovering the resources required to communicate with it.

The primary objectives of hardware investigation are:

- Identify the hardware controller and its architecture.
- Determine how the hardware is connected to the processor.
- Identify its register interface.
- Determine its physical address or I/O port range.
- Identify its interrupt configuration.
- Understand how Linux discovers and represents the hardware.
- Identify which existing kernel driver manages the device.

## 2. Understanding the Hardware Architecture

The first step is to understand where the hardware controller resides and how the processor communicates with it.

Two common architectural arrangements are:

### 2.1 System-on-Chip (SoC)

A System-on-Chip integrates several hardware components into a single integrated circuit.

Typical components include:

- CPU cores
- Memory controllers
- UART controllers
- SPI controllers
- I²C controllers
- GPIO controllers
- Timers
- Interrupt controllers

These components communicate through internal buses and interconnects.

For example, the Raspberry Pi 4 uses the Broadcom BCM2711 SoC, which contains multiple peripheral controllers.

A UART controller inside an SoC generally exposes a set of memory-mapped registers. The CPU accesses these registers through the processor's memory address space.

### 2.2 Traditional Microprocessor-Based Systems

In a traditional PC architecture, hardware controllers may be integrated into the processor or chipset, or exist as separate devices connected through motherboard interconnects.

Examples include:

- PCI/PCIe devices
- USB controllers and peripherals
- SATA controllers
- Legacy serial controllers
- Network controllers

The processor communicates with these devices through the relevant bus or interconnect.

For example, the Dell OptiPlex 7060 used during this investigation contains a 16550A-compatible UART exposed through the x86 I/O port address space.

Its resources include:

- I/O base address: `0x3F8`
- I/O range: `0x3F8–0x3FF`
- IRQ: `4`
- UART type: `16550A`

**Important:** SoCs and traditional PCs are architectural examples, not strict rules for hardware discovery. Modern systems can use multiple discovery mechanisms depending on the hardware and firmware.

## 3. Hardware Resource Discovery

Linux needs information about the hardware before an appropriate driver can manage it.

Different systems use different hardware-description and discovery mechanisms.

### 3.1 Device Tree

Device Tree is a structured hardware description used extensively in embedded systems.

It describes hardware components and their properties, including:

- Hardware compatibility identifiers
- Register addresses and sizes
- Interrupt information
- Clock dependencies
- GPIO connections
- Hardware availability

Device Tree is generally supplied to the Linux kernel as a compiled Device Tree Blob (DTB).

The kernel parses the DTB during boot and uses the information to register hardware devices.

Device Tree file formats:

| Extension | Description |
|---|---|
| `.dts` | Human-readable Device Tree Source |
| `.dtsi` | Device Tree Source Include |
| `.dtb` | Compiled Device Tree Blob |

The typical compilation process is:

`DTS/DTSI → Device Tree Compiler (dtc) → DTB`

The bootloader loads the DTB and passes it to the kernel.

### 3.2 ACPI and Plug and Play (PnP)

On traditional PCs, ACPI commonly provides hardware descriptions and resource information to the operating system.

ACPI firmware tables and methods describe devices and their resources.

For example, ACPI may describe:

- Hardware identification
- I/O port ranges
- Memory resources
- Interrupt assignments
- Device dependencies
- Power-management methods

Linux has an ACPI subsystem that interprets this information.

The ACPI PnP subsystem can use these descriptions to enumerate devices and register them with the Linux PnP framework.

### 3.3 Other Discovery Mechanisms

Not all hardware is discovered through Device Tree or ACPI.

Examples include:

- PCI/PCIe enumeration
- USB enumeration
- Platform-device registration
- AMBA device registration

The discovery mechanism depends on the hardware architecture and the bus through which the device is connected.

**Important distinction:**

- Device Tree and ACPI describe hardware.
- PCI and USB have their own enumeration mechanisms.
- PnP and AMBA provide device-management frameworks.
- These mechanisms can work together within the Linux device model.

## 4. Device Tree: Understanding the Structure

Device Tree represents hardware information in a hierarchical structure.

A simplified example:

```text
/
├── cpus
├── memory
├── soc
│   ├── serial@7e201000
│   ├── gpio@7e200000
│   ├── i2c@7e804000
│   └── spi@7e204000
└── chosen
```

Each node represents a hardware component or a collection of hardware components.

A simplified UART node:

```dts
serial@7e201000 {
    compatible = "arm,pl011", "arm,primecell";
    reg = <0x7e201000 0x1000>;
    interrupts = <2 25>;
    status = "okay";
};
```

Important properties:

| Property | Purpose |
|---|---|
| `compatible` | Identifies the hardware implementation for driver matching |
| `reg` | Describes the register address and size |
| `interrupts` | Describes the associated interrupt |
| `status` | Indicates whether the hardware is enabled |

Device Tree does not implement the driver or control the hardware itself. It provides hardware information that the kernel and appropriate drivers use.

## 5. Practical Investigation: Dell OptiPlex 7060 UART

The investigation involved identifying the onboard serial controller and understanding how Linux discovered it.

### 5.1 Identifying the UART

The Linux serial driver information was inspected using:

```bash
cat /proc/tty/driver/serial
```

The UART was identified as:

```text
0: uart:16550A port:000003F8 irq:4
```

This provided the following information:

- UART type: 16550A
- I/O port base: `0x3F8`
- Interrupt: IRQ 4

### 5.2 Inspecting I/O Port Resources

```bash
cat /proc/ioports
```

The UART occupied:

```text
03f8-03ff : serial
```

This confirmed that the UART uses eight consecutive I/O ports.

The range is:

`0x3F8–0x3FF`

### 5.3 Inspecting the PnP Device

The device appeared under:

```bash
/sys/bus/pnp/devices/00:00
```

The directory contents were inspected:

```bash
ls /sys/bus/pnp/devices/00:00/
```

The device identifier was obtained using:

```bash
cat /sys/bus/pnp/devices/00:00/id
```

Output:

```text
PNP0501
```

The resource information was obtained using:

```bash
cat /sys/bus/pnp/devices/00:00/resources
```

The device reported:

```text
state = active
io 0x3f8-0x3ff
irq 4
dma disabled
```

This confirmed the resource information associated with the serial controller.

### 5.4 Understanding the Device Name

The device appeared as:

```text
00:00
```

This is a Linux PnP device name, not the hardware's I/O address or COM port number.

The PnP core generates the name using the PnP protocol number and the device number within that protocol.

The PnP ACPI subsystem discovers the firmware-described device, creates a PnP device object, and registers it with the Linux device model.

The device then becomes visible through sysfs.

## 6. Understanding the Linux Hardware Representation

Linux exposes information about hardware through several interfaces.

| Interface | Information |
|---|---|
| `/proc/ioports` | Registered I/O port regions |
| `/proc/iomem` | Registered memory resource regions |
| `/proc/interrupts` | Interrupt statistics and assignments |
| `/proc/tty/driver/serial` | Serial driver and UART information |
| `/sys/bus/` | Devices and drivers organised by bus |
| `/sys/devices/` | Linux device-model hierarchy |
| `/sys/firmware/devicetree/base/` | Active Device Tree |
| `/sys/bus/pnp/devices/` | PnP devices |

These interfaces help investigate hardware without immediately writing a driver.

## 7. Investigation Checklist

Before developing a driver, collect the following information:

1. Hardware name and model.
2. Processor architecture and platform.
3. Hardware controller type.
4. Bus or interconnect.
5. Hardware discovery mechanism.
6. Register access method: MMIO or I/O port access.
7. Physical register address or I/O port range.
8. Interrupt configuration.
9. Clock and reset dependencies, where applicable.
10. Existing Linux driver and device binding.
11. Relevant sysfs and procfs entries.

## 8. Conclusion

Hardware investigation is the foundation of device-driver development.

Before writing driver code, we should understand the hardware architecture, identify its resources, and determine how Linux discovers and represents the device.

The objective is not simply to locate a hardware address. It is to understand the relationship between the physical hardware, firmware description, Linux device model, and the driver responsible for controlling it.
