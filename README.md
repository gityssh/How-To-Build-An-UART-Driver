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
Follow this link to know more: https://www.wevolver.com/article/uart-protocol-understanding-serial-communication-for-engineers


*Now,
There are 10 major steps we need to go through to build the UART driver from scrach on an linux environment.
We will see each one by one.*

# 🛠️ Linux UART Driver Development

> **From Hardware Investigation to Building a Linux Kernel UART Driver**

This repository documents the process of understanding and developing a Linux UART driver from the ground up. The journey is divided into ten steps, progressing from hardware investigation to implementing and testing a functional UART driver.

## 🧭 Development Roadmap

Track the journey through the following ten steps.

### 📚 Index

- [ ] **🔍 Step 01: Hardware Investigation**
  - Identify the UART hardware and its architecture.
  - Understand how hardware is described to the Linux kernel.
  - Explore Device Tree, ACPI, firmware descriptions, and hardware resources.
  - Investigate Linux device representation, sysfs, and driver binding.
  - Compare the Raspberry Pi 4B PL011 UART with the Dell OptiPlex 7060 16550A-compatible UART.

- [ ] **🧩 Step 02: Hardware Discovery and Access Architecture**
  - Understand how the CPU communicates with peripheral hardware.
  - Explore hardware interconnects and bus architectures.
  - Understand Memory-Mapped I/O (MMIO) and Port-Mapped I/O (PMIO).
  - Differentiate physical addresses and kernel virtual addresses.
  - Learn how Linux maps and accesses hardware registers.
  - Explore resource reservation and relevant kernel APIs.

- [ ] **⚙️ Step 03: Linux Kernel Modules and Kbuild**
  - Understand Linux kernel modules and their lifecycle.
  - Learn module initialization and cleanup.
  - Explore module parameters and module metadata.
  - Understand Kbuild and kernel module compilation.
  - Build, load, inspect, and unload a basic kernel module.

- [ ] **🏗️ Step 04: Linux Device Model and Resource Management**
  - Understand the Linux device model.
  - Explore devices, drivers, buses, and their relationships.
  - Understand device registration, driver matching, probing, and removal.
  - Learn how drivers obtain hardware resources.
  - Explore resource management APIs and device-managed resources.

- [ ] **📟 Step 05: UART Hardware and Registers**
  - Understand UART architecture and its internal operation.
  - Explore UART register maps and their purposes.
  - Understand transmit and receive data registers.
  - Explore line control, line status, interrupt enable, and interrupt identification registers.
  - Compare the PL011 and 16550A UART architectures.
  - Understand register access and hardware configuration.

- [ ] **🔧 Step 06: UART Configuration**
  - Understand baud rate generation and divisors.
  - Configure data bits, stop bits, and parity.
  - Understand FIFO configuration and control.
  - Explore flow control and modem control signals.
  - Configure UART hardware through its registers.

- [ ] **📨 Step 07: Polling-Based Transmission and Reception**
  - Understand polling-based I/O.
  - Implement UART transmission and reception.
  - Understand hardware status flags and FIFO handling.
  - Test communication between the driver and external UART devices.

- [ ] **⚡ Step 08: Interrupt-Driven Communication**
  - Understand hardware interrupts and interrupt handling in Linux.
  - Learn IRQ registration and management.
  - Explore UART interrupt sources and interrupt status.
  - Implement interrupt-driven transmission and reception.
  - Understand synchronization between interrupt handlers and other execution contexts.

- [ ] **🖥️ Step 09: Userspace Interfaces and Character Drivers**
  - Understand kernel-space and userspace communication.
  - Explore character device drivers.
  - Implement file operations such as `open()`, `read()`, `write()`, and `release()`.
  - Understand `ioctl()` and device configuration interfaces.
  - Expose the UART driver to userspace applications.

- [ ] **🛡️ Step 10: Synchronization, Robustness and Testing**
  - Understand kernel synchronization mechanisms.
  - Explore mutexes, spinlocks, wait queues, and atomic operations where applicable.
  - Handle concurrent access and data buffering.
  - Implement error handling and resource cleanup.
  - Test, debug, validate, and improve the completed driver.

---

## 💻 Target Platforms

| Platform | Hardware | UART Controller | Operating System |
|---|---|---|---|
| 🍓 Raspberry Pi 4 Model B | Broadcom BCM2711 SoC | ARM PL011 | Raspberry Pi OS |
| 🖥️ Dell OptiPlex 7060 | Intel x86 platform | 16550A-compatible UART | Ubuntu Linux |

## 🧪 Learning Methodology

Each step will follow a practical learning process:

1. 📖 Understand the underlying hardware or kernel concept.
2. 🔬 Investigate how Linux implements or handles it.
3. 🧪 Perform practical experiments on the target platforms.
4. ⚖️ Compare observations between the two platforms.
5. 📝 Document findings, commands, code, and important observations.

## 🎯 Final Objective

The objective is not merely to write a UART driver that works.

It is to understand how Linux discovers, represents, accesses, controls, and communicates with hardware, so that these concepts can later be applied to other peripheral drivers as well.

**The ultimate goal: Build a working Linux UART driver from the ground up, while understanding every layer involved.**


# Step 01: Hardware Investigation

To build a device driver for a hardware we need to understand which exact hardware we have for which we are supposed to build a device driver for! To do that we need to investigate things first using mostly datasheet or using simple commands or looking into the device tree blob(What it is exactly we will see soon).

For an SoC like BCM2711 just go through the datasheet, you will find all the hardware peripherals available on that SoC. And for a desktop PC you need to mostly investigate through terminal. Which I will tell now wait.
The `/sys/bus/...` is the directory we need to go through in order to manually investigate the hardware resource we have, I mean which UART hardware we have we need to figure out. Because there are many UART chips in market. We need to know which one our SoC have. So let's do it and let's do it for both raspberry PI4B and that Dell PC so we will understand almost all ways there are. What I mean is, different UART chips could be there and we need to figure out not only what UART chip is there but how it is connected to the CPU as well. How it is connected mean by what bus internally. Because there could be multiple ways the connection can be made and everyone had there own ways of doing things.
For example raspberry pi4b SoC(BCM2711) uses `AMBA` bus to connect it's internal UART chip and the CPU. The Dell intel PC connects it's UART chip using `ACPI` bus. So we have to consider that as well. How we will know this? We have to search for the exact PC or SoC we have using simply internet or datasheets.


For raspberry pi4b because it has arm SoC it uses `AMBA` bus to connect the UART hardware. And the Dell pc has ACPI connections and ecosystem to connect the UART hardware to CPU. So with this info we need to search into the respective `/sys/` directory. For raspberry pi4b into the `/sys/bus/amba/` there you will find out all the peripherals connected via amba bus. There you will find out the UART hardware resource with some directory like `serial@...` etc. and in the Dell PC you can have other names like `00:00` which is connected via `ACPI` - `PnP` bus. But those hardware resources will be there only if you have enabled the respective hardware in in device tree first. Let me explain.
First let me tell you about device tree, and How and why we have to change the `config.txt` file in `/boot/firmware/` directory.



### Device Tree
#### What is Device Tree?
Device Tree (DT) is a structured data format used to describe the hardware components present on a particular computer board and how those components are connected.

It provides hardware information to the operating system so that the kernel does not have to hardcode the hardware configuration of every individual board.

A Device Tree can describe:

- CPU and memory information.
- Hardware peripherals such as UART, SPI, I2C and GPIO controllers.
- Register addresses and memory ranges of hardware controllers.
- Interrupt connections.
- Clock sources and other hardware dependencies.
- External devices connected to buses such as I2C and SPI.

Device Tree represents this information in a hierarchical structure consisting of nodes and properties.

For example, a simplified UART node might look like this:

```dts
serial@fe201600 {
    compatible = "arm,pl011", "arm,primecell";
    reg = <0xfe201600 0x1000>;
    interrupts = <...>;
    status = "okay";
};
```

Here:

- `compatible` identifies the hardware implementation.
- `reg` describes the register address and size.
- `interrupts` describes the interrupt connection.
- `status` indicates whether the device is enabled.

#### Why do we need Device Tree?

Consider an SoC such as the BCM2711 used in Raspberry Pi 4B. It contains multiple hardware peripherals, including UART, SPI, I2C and GPIO controllers.

Linux needs information about these peripherals before it can register them as devices and associate them with appropriate drivers.

Device Tree provides this information.

For example, the Device Tree tells Linux that a PL011 UART exists, where its registers are located, which interrupt it uses, and which hardware implementation it represents.

The kernel parses this information and uses it to register the corresponding device with the Linux device model. An appropriate driver can then match with that device and initialise the hardware.

Without a suitable hardware description or another device-registration mechanism, Linux might not know that a particular peripheral exists, even though the hardware physically exists inside the SoC.

#### Device Tree and Raspberry Pi 4B

On Raspberry Pi, the boot firmware loads the board's Device Tree Blob (DTB) and can modify it using Device Tree overlays before passing it to the Linux kernel.

For example, we enabled the additional PL011 UART3 on our Raspberry Pi 4B using the following configuration in `/boot/firmware/config.txt`:

```ini
dtoverlay=uart3
```

The firmware applied the UART3 overlay to the base Device Tree. The updated hardware description was then passed to Linux during boot.

Linux parsed the updated Device Tree and registered UART3 as an AMBA device. The existing PL011 driver could then bind to it.

This is how UART3 became visible under:

```bash
/sys/bus/amba/devices/
```

#### Device Tree in the context of device driver development

Understanding Device Tree is important because it helps us investigate how Linux discovers hardware and obtains the resources required by a driver.

When developing a driver for an embedded device, we may need to inspect its Device Tree node to determine:

1. Which hardware controller is present.
2. What its `compatible` property contains.
3. Where its registers are located.
4. Which interrupt is assigned to it.
5. Whether the device is enabled.
6. Which clocks, GPIOs or other resources it depends on.

This information helps us understand how Linux represents the hardware and how the driver is expected to access it.

**Important:** Device Tree does not implement the hardware driver or directly control the peripheral. It describes the hardware. The Linux kernel and its device drivers use that description to register, initialise and operate the hardware.

Further reading
These are the references I'd recommend linking at the end of this section:
1. Linux Kernel Documentation: [Linux and the Devicetree.](https://www.kernel.org/doc/html/latest/devicetree/usage-model.html?utm_source=chatgpt.com) Particularly useful for understanding how Linux parses Device Tree and registers devices.
2. Raspberry Pi Documentation: [Device Tree Overlays and UART configuration.](https://www.raspberrypi.com/documentation/computers/configuration.html?utm_source=chatgpt.com) Directly relevant to our UART3 experiment.
3. Raspberry Pi Documentation: [config.txt documentation.](https://www.raspberrypi.com/documentation/computers/config_txt.html?utm_source=chatgpt.com) Explains dtoverlay and dtparam.
4. Linux Device Tree Specification: [Devicetree Specification.](https://devicetree-specification.readthedocs.io/en/stable/?utm_source=chatgpt.com) For understanding the actual format and its structure.


### Hardware resource
You must have read this term in above explanation. Let's see what it is exactly because this we have to deal with a lot while developing any device driver. So there are two things, Device driver and Hardware resource/Device resource in inux. Both are different things.The device driver we are building has to be `binded` with the particular hardware resource then only things will work out, meaning then only the device driver will be able to communicate with the hardware. Let me elaborate on this,

In this you might encounter some terms like MMIO/PMIO we will explain those later in great detail.

### Hardware Devices, Device Resources and Driver Binding

#### 1. What is a Hardware Device?

Before developing a device driver, we need to understand how Linux represents the hardware that is physically present in the system.

Consider our Raspberry Pi 4B. Its BCM2711 SoC contains several hardware peripherals, including UART, SPI, I2C and GPIO controllers.

Similarly, our Dell OptiPlex has a 16550A-compatible UART controller.

These are physical hardware components. However, Linux needs a software representation of each component so that it can manage the hardware and associate it with an appropriate device driver.

Linux provides this representation through its **Device Model**.

Whenever hardware is discovered and registered with the Linux device model, the kernel creates a corresponding device object, generally represented internally using `struct device` or a bus-specific structure containing it.

This device object contains information about the hardware, its relationships with other devices, its bus, its resources and its associated driver.

In simple terms:

- Physical hardware is the actual electronic component or controller.
- A Linux device is the kernel's software representation of that hardware.
- A device driver is the software responsible for operating that hardware.

**Important:** A device object is not the physical hardware itself. It is Linux's representation of that hardware.

#### 2. What are Device Resources?

A hardware controller needs certain resources to operate.

For example, consider our Dell's 16550A-compatible UART.

The UART has eight registers through which software controls its internal operation. Linux needs to know where those registers are located and which interrupt is associated with the UART.

Our investigation revealed:

| Resource | Value |
|---|---|
| Hardware | 16550A-compatible UART |
| PnP ID | `PNP0501` |
| I/O base address | `0x3F8` |
| I/O range | `0x3F8–0x3FF` |
| IRQ | `4` |
| DMA | Disabled |

These are examples of device resources and hardware identification information.

Some common types of device resources are:

**1. Memory resources (MMIO)**

Memory-mapped hardware registers occupy a particular range in the physical memory address space.

Example:

`0xFE201600–0xFE2025FF`

**2. I/O port resources**

Some hardware, particularly legacy x86 devices, uses a separate I/O address space.

Our Dell UART uses:

`0x3F8–0x3FF`

**3. Interrupt resources (IRQ)**

An interrupt allows hardware to notify the processor that an event has occurred.

Our Dell UART was assigned IRQ 4.

**4. DMA resources**

Some hardware uses Direct Memory Access to transfer data between the device and system memory without requiring the CPU to copy every byte itself.

Not every device uses DMA.

Other resources can include clocks, GPIOs, reset controls and power supplies, particularly in embedded systems.

**Important distinction:** Hardware identification information and device resources are related, but they are not identical. For example, `PNP0501` identifies the device type, while `0x3F8–0x3FF` describes its I/O port resource.

#### 3. How does Linux represent these devices?

Linux has a common infrastructure called the **Linux Device Model**.

It organises devices and drivers according to their respective buses and relationships.

For example, Linux exposes the device model through the sysfs filesystem, which is normally mounted at `/sys`.

We can investigate the registered devices and drivers using:

```bash
ls /sys/bus/
```

Some directories you may find include:

```text
amba/
pci/
platform/
pnp/
usb/
i2c/
spi/
```

Each directory represents a Linux bus or device framework.

For example:

- `/sys/bus/amba/` contains devices and drivers registered with the AMBA framework.
- `/sys/bus/pnp/` contains devices and drivers registered with the PnP framework.
- `/sys/bus/pci/` contains devices and drivers registered with the PCI framework.
- `/sys/bus/usb/` contains devices and drivers registered with the USB framework.

These directories are not simply lists of physical electrical connections. They represent how Linux organises and manages devices.

#### 4. Understanding `/sys/bus/<bus>/`

Let's understand the directory structure using our two UART examples.

##### 4.1 Raspberry Pi 4B: AMBA

On our Raspberry Pi 4B, the PL011 UART is registered as an AMBA device.

We can inspect the AMBA directory:

```bash
ls /sys/bus/amba/
```

It contains two important directories:

```text
devices/
drivers/
```

**devices/**

Contains entries representing the devices registered on the AMBA bus.

For example:

```bash
ls /sys/bus/amba/devices/
```

We observed entries similar to:

```text
fe201000.serial
fe201600.serial
```

The second entry represented our UART3 controller.

We can inspect it:

```bash
ls -l /sys/bus/amba/devices/fe201600.serial/
```

We can also inspect the device's driver:

```bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

This tells us which driver is currently associated with the device.

**drivers/**

Contains drivers registered with the AMBA framework.

```bash
ls /sys/bus/amba/drivers/
```

We found the PL011 driver:

```text
uart-pl011/
```

Inspect it:

```bash
ls -l /sys/bus/amba/drivers/uart-pl011/
```

A driver's `devices` directory contains links to the devices currently managed by that driver.

For example:

```bash
ls -l /sys/bus/amba/drivers/uart-pl011/devices/
```

This lets us see which AMBA devices are currently bound to the PL011 driver.

##### 4.2 Dell OptiPlex: PnP

Our Dell uses a different discovery and device-management path.

ACPI firmware provides hardware information, and the Linux PnP ACPI subsystem registers the UART with the PnP framework.

We found it under:

```bash
ls /sys/bus/pnp/devices/
```

Output:

```text
00:00
```

Let's inspect the device:

```bash
ls -l /sys/bus/pnp/devices/00:00/
```

We can inspect its hardware identifier:

```bash
cat /sys/bus/pnp/devices/00:00/id
```

Output:

```text
PNP0501
```

We can inspect its resources:

```bash
cat /sys/bus/pnp/devices/00:00/resources
```

Output:

```text
state = active
io 0x3f8-0x3ff
irq 4
dma disabled
```

Now inspect the PnP drivers:

```bash
ls /sys/bus/pnp/drivers/
```

We initially found the existing Linux serial driver:

```text
serial/
```

After developing and loading our own driver, we also found:

```text
yssh_uart16550/
```

The two directories represent two different drivers registered with the same PnP framework.

**Important:** ACPI is not a physical bus called ACPI. It is a firmware interface and hardware-description mechanism. PnP is the framework through which our particular UART is represented in Linux.

#### 5. What is Driver Binding?

Now we have a hardware device registered with Linux and a device driver registered with the corresponding bus framework.

How does Linux connect them?

This process is called **Driver Binding**.

Driver binding is the process of associating a device with a driver that can manage it.

For example, our Dell UART has:

```text
Device ID: PNP0501
```

Our custom driver contains a supported-device ID table:

```c
static const struct pnp_device_id uart_ids[] = {
    { "PNP0501", 0 },
    { }
};
```

This tells the PnP framework that our driver supports devices identified as `PNP0501`.

The PnP framework performs the matching between registered devices and registered drivers.

When a suitable match is found, the kernel calls the driver's `probe()` callback.

The `probe()` function is where the driver:

- Obtains the device's resources.
- Checks whether it can manage the hardware.
- Initialises the hardware.
- Allocates its required data structures.
- Registers any required interfaces.

If `probe()` succeeds, the driver becomes bound to that device.

The relationship can be represented as:

```text
Physical UART hardware
        |
        v
Linux registers a device
        |
        v
Device ID: PNP0501
        |
        |
        |       Driver registered
        |              |
        |              v
        |       yssh_uart16550
        |       Supports PNP0501
        |              |
        +------ Matching
                       |
                       v
                  probe()
                       |
                       v
                Initialisation
                       |
                       v
                 Bound device
```

**Important:** Matching does not guarantee successful binding. The driver's `probe()` function must complete successfully.

#### 6. Automatic Driver Binding

In normal Linux operation, we generally do not have to manually bind every device to its driver.

Linux handles driver binding automatically.

There are two important situations in which automatic matching takes place.

**Case 1: Device is registered after its driver.**

For example:

1. Linux registers the UART device.
2. The appropriate driver is already registered.
3. The bus framework checks the available drivers.
4. A matching driver is found.
5. The kernel invokes `probe()`.
6. If successful, the device becomes bound.

**Case 2: Driver is registered after its device.**

For example:

1. Linux registers the UART device.
2. No suitable driver is currently registered.
3. Later, a driver is loaded or registered.
4. The bus framework checks existing devices.
5. A matching device is found.
6. The kernel invokes `probe()`.
7. If successful, the device becomes bound.

Therefore, the matching process can happen regardless of whether the device or driver is registered first.

This is handled by the Linux driver core and the respective bus framework.

In addition, Linux userspace mechanisms such as udev and module-loading tools can help load appropriate driver modules when devices are discovered.

The kernel driver core performs the actual device-driver matching and binding.

#### 7. How do we know whether a device is bound?

We can inspect the `driver` symlink of a device.

For our Dell:

```bash
ls -l /sys/bus/pnp/devices/00:00/driver
```

Or:

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

If the device is bound, the symlink points to its associated driver.

For example:

```text
/sys/bus/pnp/drivers/serial
```

This means the existing Linux serial driver is managing the UART.

If the device is not bound, the `driver` symlink will not be present.

We can also inspect the driver's devices:

```bash
ls -l /sys/bus/pnp/drivers/serial/devices/
```

This lists devices currently bound to the `serial` driver.

#### 8. What is Unbinding?

Unbinding is the process of detaching a driver from a device.

When a driver is unbound:

- Its `remove()` callback is invoked.
- The driver releases the resources and allocations it owns.
- The device is no longer managed by that driver.
- The binding relationship is removed.

The physical hardware is not removed. The Linux device object also remains registered.

Only the driver-device association is removed.

This is exactly what we did when we wanted to detach the existing Linux serial driver from our Dell UART.

We executed:

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

Let's understand this command carefully.

**What is `echo`?**

`echo` is a Linux shell command that prints text.

For example:

```bash
echo 00:00
```

Output:

```text
00:00
```

When we write:

```bash
echo 00:00 > some_file
```

The shell redirects the output of `echo` into the specified file.

**What is `tee`?**

`tee` reads data from standard input and writes it to standard output and to the specified file.

For example:

```bash
echo 00:00 | tee some_file
```

The `|` symbol is called a pipe. It sends the output of the first command to the input of the second command.

**Why did we use `sudo tee` instead of `sudo echo`?**

This command often fails:

```bash
sudo echo 00:00 > /sys/bus/pnp/drivers/serial/unbind
```

The reason is that the shell performs the `>` redirection before executing `sudo echo`.

The shell itself tries to open the file, and the current user may not have permission to write to it.

Instead, we use:

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

Now `tee` runs with root privileges and opens the sysfs attribute for writing.

**What does the unbind file expect?**

The sysfs `unbind` attribute expects the device name.

In our case:

```text
00:00
```

When we write that name into the attribute, the PnP framework asks the driver core to detach the specified device from that driver.

The driver's `remove()` callback is then invoked.

We can verify the result:

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

After successful unbinding, the device should no longer have a `driver` symlink.

#### 9. What is Binding?

Binding is the reverse operation.

It explicitly requests that a particular driver be associated with a particular device.

After unbinding the stock serial driver, we loaded our custom driver:

```bash
sudo insmod yssh_uart16550.ko
```

If the device was already unbound and our driver matched its ID, the kernel could automatically bind it.

If manual binding was necessary, we used:

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/yssh_uart16550/bind
```

Here:

- `00:00` is the PnP device name.
- `yssh_uart16550` is our custom driver.
- `bind` is the sysfs attribute through which we request binding.

The PnP framework attempts to associate the specified device with the specified driver.

If successful, the driver's `probe()` function is executed.

We can verify:

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Expected result:

```text
/sys/bus/pnp/drivers/yssh_uart16550
```

Now our custom driver manages the Dell UART.

#### 10. Complete Binding and Unbinding Experiment

Here is the sequence we used during our custom Dell UART driver development.

**Step 1: Inspect the currently bound driver**

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Initially, it pointed to:

```text
/sys/bus/pnp/drivers/serial
```

**Step 2: Unbind the existing Linux serial driver**

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/unbind
```

**Step 3: Verify that the device is unbound**

```bash
ls -l /sys/bus/pnp/devices/00:00/driver
```

The driver symlink should no longer exist.

**Step 4: Load our custom driver**

```bash
sudo insmod yssh_uart16550.ko
```

If automatic binding takes place, no manual bind command is necessary.

**Step 5: Verify the binding**

```bash
readlink -f /sys/bus/pnp/devices/00:00/driver
```

Expected result:

```text
/sys/bus/pnp/drivers/yssh_uart16550
```

**Step 6: Unbind our custom driver**

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/yssh_uart16550/unbind
```

**Step 7: Remove our kernel module**

```bash
sudo rmmod yssh_uart16550
```

**Step 8: Bind the original serial driver again**

```bash
echo 00:00 | sudo tee /sys/bus/pnp/drivers/serial/bind
```

The original Linux serial driver should now manage the UART again.

Note: Depending on the module registration and device state, automatic binding may occur during module loading. Always inspect the `driver` symlink before issuing a manual bind command.

#### 11. Binding and Unbinding on AMBA

The same general Linux driver-model concept applies to AMBA devices.

For example, on our Raspberry Pi:

```bash
ls /sys/bus/amba/devices/
```

Suppose our device is:

```text
fe201600.serial
```

Inspect its driver:

```bash
readlink -f /sys/bus/amba/devices/fe201600.serial/driver
```

We can inspect the driver directory:

```bash
ls /sys/bus/amba/drivers/uart-pl011/
```

If the bus and driver expose the standard sysfs binding attributes, the corresponding operations are:

Unbind:

```bash
echo fe201600.serial | sudo tee \
/sys/bus/amba/drivers/uart-pl011/unbind
```

Bind:

```bash
echo fe201600.serial | sudo tee \
/sys/bus/amba/drivers/uart-pl011/bind
```

These operations detach or attach the PL011 driver to the device.

However, do not perform this experiment on a UART that is being used as the system console or for an active serial connection. Unbinding an active console UART can disrupt the console and other users of the device.

Also, binding attributes are not guaranteed to be exposed by every bus or driver. Check that the relevant files exist before using them.

#### 12. Important Things to Remember

1. A physical hardware component and its Linux device object are not the same thing.
2. A Linux device object represents the hardware within the kernel's device model.
3. Device resources include register ranges, I/O ports, IRQs, DMA channels and other hardware dependencies.
4. `/sys/bus/<bus>/devices/` contains devices registered with that bus framework.
5. `/sys/bus/<bus>/drivers/` contains drivers registered with that bus framework.
6. A device can exist in Linux without being bound to a driver.
7. Binding associates a device with a compatible driver.
8. Automatic binding normally happens when a matching device and driver are registered.
9. Unbinding detaches the driver but does not remove the physical hardware or its device object.
10. The `probe()` callback is invoked when the driver is being attached to a device.
11. The `remove()` callback is invoked when the driver is detached.
12. Manual binding and unbinding are useful during driver development, especially when testing a custom driver against hardware already managed by an existing kernel driver.

#### 13. Conclusion

The Linux device model provides a structured way to represent hardware and associate it with software drivers.

During driver development, we first investigate the hardware and its resources, identify the Linux device representing it, and determine which driver currently manages it.

We can then unbind an existing driver and bind our own driver to the same device, provided our driver supports that device and initialises it successfully.

Understanding device registration, resource management, automatic binding, manual binding and unbinding is essential before developing more complex Linux device drivers.

Recommended references:
1. Linux Kernel: [Driver Binding](https://docs.kernel.org/driver-api/driver-model/binding.html?utm_source=chatgpt.com)
2. Linux Kernel: [Device Model Overview](https://docs.kernel.org/driver-api/driver-model/overview.html?utm_source=chatgpt.com)
3. Linux Kernel: [Device Drivers](https://docs.kernel.org/driver-api/driver-model/driver.html?utm_source=chatgpt.com)
4. Linux Kernel: [Device Drivers Infrastructure](https://docs.kernel.org/core-api/kernel-api.html?utm_source=chatgpt.com)
5. Linux Kernel: [Resource Management APIs](https://docs.kernel.org/core-api/kernel-api.html?utm_source=chatgpt.com)
