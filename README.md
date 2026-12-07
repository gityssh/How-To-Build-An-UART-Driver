# How-To-Build-An-UART-Driver
If you want to build your own linux driver from scratch, specifically a UART driver then this repo will guid you through all the steps required to build an UART driver from scratch on a linux environment. This not only involves code ad it's explanation but the whole linux subsystems which are related to device driver as well. We have used two different hardware for explanation in this as examples. One is a Raspberry PI 4 B with Raspberry PI OS on it. And second is a Dell desktop PC with intel i7 CPU which is running Ubuntu Linux OS.
Raspberry Pi4B SoC(BCM2711) has UART PL011 hardware.
And Dell Intel PC has UART 16550A hardware.
This two examples are especially gonna be helpful for our understanding of device drivers and how linux environment manages different hardware peripherals differently which are connected to the CPU in different ways as well. One is inbuilt in the SoC itself and other is separate peripheral from the CPU somewhere on the motherboard.  



# Step 01: Hardware Investigation
To build a device driver for a hardware we need to understand which exact hardware we have for which we are supposed to build a device driver for! To do that we need to investigate things first using mostly datasheet or using simple commands or looking into the device tree blob(What it is exactly we will see soon).
For an SoC like BCM2711 just go through the datasheet, you will find all the hardware peripherals available on that SoC. And for a desktop PC you need to mostly investigate through terminal. Which I will tell now wait.
