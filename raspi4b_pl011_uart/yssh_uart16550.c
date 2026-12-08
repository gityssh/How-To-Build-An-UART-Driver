
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/pnp.h>
#include <linux/ioport.h>
#include <linux/io.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/jiffies.h>
#include <linux/delay.h>
#include <linux/sched/signal.h>
#include <linux/errno.h>

/* ---------------------------------------------------------
 * Driver configuration
 * --------------------------------------------------------- */

#define DRIVER_NAME       "yssh_uart16550"
#define DEVICE_NAME       "yssh_uart"

#define UART_IO_BASE      0x3F8
#define UART_IO_SIZE      8
#define UART_IRQ          4

#define UART_BASE_BAUD    115200
#define UART_BAUD_RATE    9600
#define UART_DIVISOR      (UART_BASE_BAUD / UART_BAUD_RATE)

#define UART_TIMEOUT_MS   1000

/* ---------------------------------------------------------
 * 16550A register offsets
 * --------------------------------------------------------- */

#define UART_RBR          0
#define UART_THR          0
#define UART_DLL          0

#define UART_IER          1
#define UART_DLM          1

#define UART_IIR          2
#define UART_FCR          2

#define UART_LCR          3
#define UART_MCR          4
#define UART_LSR          5
#define UART_MSR          6
#define UART_SCR          7

/* ---------------------------------------------------------
 * Register bit definitions
 * --------------------------------------------------------- */

#define UART_LCR_DLAB     0x80
#define UART_LCR_8N1      0x03

#define UART_FCR_ENABLE   0x01
#define UART_FCR_CLEAR_RX 0x02
#define UART_FCR_CLEAR_TX 0x04

#define UART_MCR_DTR      0x01
#define UART_MCR_RTS      0x02

#define UART_LSR_DR       0x01
#define UART_LSR_THRE     0x20
#define UART_LSR_TEMT     0x40

/* ---------------------------------------------------------
 * Driver data
 * --------------------------------------------------------- */

struct yssh_uart {

    resource_size_t iobase;
    resource_size_t iosize;

    int irq;

    dev_t devt;
    struct cdev cdev;
    struct class *class;
    struct device *chardev;

    struct mutex tx_lock;
    struct mutex rx_lock;
};

/* ---------------------------------------------------------
 * PnP device matching
 * --------------------------------------------------------- */

static const struct pnp_device_id yssh_uart_ids[] = {
    { .id = "PNP0501" },
    { }
};

MODULE_DEVICE_TABLE(pnp, yssh_uart_ids);

/* ---------------------------------------------------------
 * Low-level register access
 * --------------------------------------------------------- */

static inline void uart_write_reg(
    struct yssh_uart *uart,
    unsigned int offset,
    u8 value)
{
    outb(value, uart->iobase + offset);
}

static inline u8 uart_read_reg(
    struct yssh_uart *uart,
    unsigned int offset)
{
    return inb(uart->iobase + offset);
}

/* ---------------------------------------------------------
 * Polling helper
 *
 * Wait until a requested LSR bit becomes set.
 * This function runs in process context.
 * --------------------------------------------------------- */



static int uart_wait_lsr(
    struct yssh_uart *uart,
    u8 mask,
    u8 *status)
{
    unsigned long timeout;

    timeout = jiffies + msecs_to_jiffies(UART_TIMEOUT_MS);

    while (1) {

        *status = uart_read_reg(uart, UART_LSR);

        if (*status & mask)
            return 0;

        if (signal_pending(current))
            return -ERESTARTSYS;

        if (time_after_eq(jiffies, timeout)) {

            pr_err(
                DRIVER_NAME
                ": TIMEOUT waiting for LSR mask=0x%02X, "
                "last LSR=0x%02X, I/O base=0x%llX\n",
                mask,
                *status,
                (unsigned long long)uart->iobase
            );

            return -ETIMEDOUT;
        }

        usleep_range(50, 100);
    }
}


/* ---------------------------------------------------------
 * UART initialization
 * --------------------------------------------------------- */

static void uart_hw_init(struct yssh_uart *uart)
{
    u8 lsr;

    /*
     * Ensure DLAB = 0 before accessing IER.
     */
    uart_write_reg(uart, UART_LCR, 0x00);

    /*
     * Disable UART interrupts.
     */
    uart_write_reg(uart, UART_IER, 0x00);

    /*
     * Enable DLAB.
     */
    uart_write_reg(uart, UART_LCR, UART_LCR_DLAB);

    /*
     * Configure baud rate: 9600.
     */
    uart_write_reg(uart, UART_DLL, UART_DIVISOR & 0xFF);
    uart_write_reg(uart, UART_DLM, (UART_DIVISOR >> 8) & 0xFF);

    /*
     * Configure 8N1 and clear DLAB.
     */
    uart_write_reg(uart, UART_LCR, UART_LCR_8N1);

    /*
     * Enable and clear FIFOs.
     */
    uart_write_reg(
        uart,
        UART_FCR,
        UART_FCR_ENABLE |
        UART_FCR_CLEAR_RX |
        UART_FCR_CLEAR_TX
    );

    /*
     * Assert DTR and RTS.
     */
    uart_write_reg(
        uart,
        UART_MCR,
        UART_MCR_DTR | UART_MCR_RTS
    );

    lsr = uart_read_reg(uart, UART_LSR);

    pr_info(
        DRIVER_NAME ": UART initialized: 9600 baud, 8N1, LSR=0x%02X\n",
        lsr
    );
}

/* ---------------------------------------------------------
 * Character device: open
 * --------------------------------------------------------- */

static int yssh_uart_open(
    struct inode *inode,
    struct file *file)
{
    struct yssh_uart *uart;

    uart = container_of(
        inode->i_cdev,
        struct yssh_uart,
        cdev
    );

    file->private_data = uart;

    pr_info(DRIVER_NAME ": device opened\n");

    return 0;
}

/* ---------------------------------------------------------
 * Character device: release
 * --------------------------------------------------------- */

static int yssh_uart_release(
    struct inode *inode,
    struct file *file)
{
    pr_info(DRIVER_NAME ": device closed\n");

    return 0;
}

/* ---------------------------------------------------------
 * Character device: write
 *
 * Userspace -> UART
 * --------------------------------------------------------- */

static ssize_t yssh_uart_write(
    struct file *file,
    const char __user *user_buf,
    size_t count,
    loff_t *offset)
{
    struct yssh_uart *uart = file->private_data;

    u8 *buffer;
    u8 status;

    size_t len;
    size_t i;

    int ret;

    if (count == 0)
        return 0;

    /* Limit one write operation to one page. */
    len = min_t(size_t, count, PAGE_SIZE);

    buffer = kmalloc(len, GFP_KERNEL);

    if (!buffer)
        return -ENOMEM;

    if (copy_from_user(buffer, user_buf, len)) {
        kfree(buffer);
        return -EFAULT;
    }

    ret = mutex_lock_interruptible(&uart->tx_lock);

    if (ret) {
        kfree(buffer);
        return ret;
    }

    for (i = 0; i < len; i++) {

        /*
         * THRE = Transmitter Holding Register Empty.
         */
        ret = uart_wait_lsr(
            uart,
            UART_LSR_THRE,
            &status
        );

        if (ret)
            break;

        uart_write_reg(
            uart,
            UART_THR,
            buffer[i]
        );
    }

    /*
     * Wait until the final byte has physically left
     * the transmitter shift register.
     */
    if (i == len) {
        ret = uart_wait_lsr(
            uart,
            UART_LSR_TEMT,
            &status
        );
    }

    mutex_unlock(&uart->tx_lock);

    kfree(buffer);

    if (i > 0)
        return i;

    return ret;
}

/* ---------------------------------------------------------
 * Character device: read
 *
 * UART -> Userspace
 * --------------------------------------------------------- */

static ssize_t yssh_uart_read(
    struct file *file,
    char __user *user_buf,
    size_t count,
    loff_t *offset)
{
    struct yssh_uart *uart = file->private_data;

    u8 *buffer;
    u8 status;

    size_t len;
    size_t received = 0;

    int ret;

    if (count == 0)
        return 0;

    len = min_t(size_t, count, PAGE_SIZE);

    buffer = kmalloc(len, GFP_KERNEL);

    if (!buffer)
        return -ENOMEM;

    ret = mutex_lock_interruptible(&uart->rx_lock);

    if (ret) {
        kfree(buffer);
        return ret;
    }

    /*
     * Wait up to one second for the first received byte.
     */
    ret = uart_wait_lsr(
        uart,
        UART_LSR_DR,
        &status
    );

    if (ret) {
        mutex_unlock(&uart->rx_lock);
        kfree(buffer);
        return ret;
    }

    /*
     * Read the first byte.
     */
    buffer[received++] = uart_read_reg(
        uart,
        UART_RBR
    );

    /*
     * Drain additional bytes already present in RX FIFO.
     * Do not wait for the entire requested count.
     */
    while (received < len) {

        status = uart_read_reg(uart, UART_LSR);

        if (!(status & UART_LSR_DR))
            break;

        buffer[received++] = uart_read_reg(
            uart,
            UART_RBR
        );
    }

    mutex_unlock(&uart->rx_lock);

    if (copy_to_user(user_buf, buffer, received)) {
        kfree(buffer);
        return -EFAULT;
    }

    kfree(buffer);

    return received;
}

/* ---------------------------------------------------------
 * File operations
 * --------------------------------------------------------- */

static const struct file_operations yssh_uart_fops = {

    .owner   = THIS_MODULE,

    .open    = yssh_uart_open,
    .release = yssh_uart_release,

    .read    = yssh_uart_read,
    .write   = yssh_uart_write,

    .llseek  = noop_llseek,
};

/* ---------------------------------------------------------
 * PnP probe
 * --------------------------------------------------------- */

static int yssh_uart_probe(
    struct pnp_dev *pdev,
    const struct pnp_device_id *id)
{
    struct yssh_uart *uart;

    resource_size_t base;
    resource_size_t size;

    struct resource *region;

    int irq;
    int ret;

    dev_info(&pdev->dev, "Probing 16550 UART\n");

    if (!pnp_port_valid(pdev, 0)) {
        dev_err(&pdev->dev, "Invalid I/O port resource\n");
        return -ENODEV;
    }

    base = pnp_port_start(pdev, 0);
    size = pnp_port_len(pdev, 0);

    if (!pnp_irq_valid(pdev, 0)) {
        dev_err(&pdev->dev, "Invalid IRQ resource\n");
        return -ENODEV;
    }

    irq = pnp_irq(pdev, 0);

    dev_info(
        &pdev->dev,
        "I/O=0x%llx, size=%llu, IRQ=%d\n",
        (unsigned long long)base,
        (unsigned long long)size,
        irq
    );

    /*
     * Verify the expected hardware resources.
     */
    if (base != UART_IO_BASE ||
        size != UART_IO_SIZE ||
        irq != UART_IRQ) {

        dev_err(&pdev->dev, "Unexpected UART resources\n");
        return -ENODEV;
    }

    uart = devm_kzalloc(
        &pdev->dev,
        sizeof(*uart),
        GFP_KERNEL
    );

    if (!uart)
        return -ENOMEM;

    uart->iobase = base;
    uart->iosize = size;
    uart->irq = irq;

    mutex_init(&uart->tx_lock);
    mutex_init(&uart->rx_lock);

    /*
     * Claim hardware I/O region.
     */
    region = request_region(
        uart->iobase,
        uart->iosize,
        DRIVER_NAME
    );

    if (!region) {
        dev_err(&pdev->dev, "Unable to claim UART I/O region\n");
        return -EBUSY;
    }

    dev_info(&pdev->dev, "UART I/O region claimed\n");

    /*
     * Initialize hardware registers.
     */
    uart_hw_init(uart);

    /*
     * Allocate character-device number.
     */
    ret = alloc_chrdev_region(
        &uart->devt,
        0,
        1,
        DEVICE_NAME
    );

    if (ret)
        goto err_region;

    /*
     * Initialize and register cdev.
     */
    cdev_init(&uart->cdev, &yssh_uart_fops);
    uart->cdev.owner = THIS_MODULE;

    ret = cdev_add(&uart->cdev, uart->devt, 1);

    if (ret)
        goto err_chrdev;

    /*
     * Create device class.
     * Kernel 6.4+ API, applicable to this kernel.
     */
    uart->class = class_create(DRIVER_NAME);

    if (IS_ERR(uart->class)) {
        ret = PTR_ERR(uart->class);
        goto err_cdev;
    }

    /*
     * Create /dev/yssh_uart.
     */
    uart->chardev = device_create(
        uart->class,
        &pdev->dev,
        uart->devt,
        uart,
        DEVICE_NAME
    );

    if (IS_ERR(uart->chardev)) {
        ret = PTR_ERR(uart->chardev);
        goto err_class;
    }

    pnp_set_drvdata(pdev, uart);

    dev_info(
        &pdev->dev,
        "Character device created: /dev/%s\n",
        DEVICE_NAME
    );

    dev_info(&pdev->dev, "16550 UART driver initialized\n");

    return 0;

err_class:
    class_destroy(uart->class);

err_cdev:
    cdev_del(&uart->cdev);

err_chrdev:
    unregister_chrdev_region(uart->devt, 1);

err_region:
    release_region(uart->iobase, uart->iosize);

    return ret;
}

/* ---------------------------------------------------------
 * PnP remove
 * --------------------------------------------------------- */

static void yssh_uart_remove(struct pnp_dev *pdev)
{
    struct yssh_uart *uart = pnp_get_drvdata(pdev);

    if (!uart)
        return;

    dev_info(&pdev->dev, "Removing 16550 UART driver\n");

    device_destroy(uart->class, uart->devt);
    class_destroy(uart->class);

    cdev_del(&uart->cdev);

    unregister_chrdev_region(uart->devt, 1);

    release_region(uart->iobase, uart->iosize);

    pnp_set_drvdata(pdev, NULL);

    dev_info(&pdev->dev, "UART resources released\n");
}

/* ---------------------------------------------------------
 * PnP driver structure
 * --------------------------------------------------------- */

static struct pnp_driver yssh_uart_driver = {

    .name = DRIVER_NAME,

    .id_table = yssh_uart_ids,

    .flags = 0,

    .probe = yssh_uart_probe,
    .remove = yssh_uart_remove,

};

/* ---------------------------------------------------------
 * Module initialization
 * --------------------------------------------------------- */

static int __init yssh_uart_init(void)
{
    int ret;

    pr_info(DRIVER_NAME ": Registering PnP driver\n");

    ret = pnp_register_driver(&yssh_uart_driver);

    if (ret) {
        pr_err(DRIVER_NAME ": PnP registration failed: %d\n", ret);
        return ret;
    }

    pr_info(DRIVER_NAME ": PnP driver registered\n");

    return 0;
}

/* ---------------------------------------------------------
 * Module exit
 * --------------------------------------------------------- */

static void __exit yssh_uart_exit(void)
{
    pnp_unregister_driver(&yssh_uart_driver);

    pr_info(DRIVER_NAME ": Module unloaded\n");
}

module_init(yssh_uart_init);
module_exit(yssh_uart_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("yssh");
MODULE_DESCRIPTION("Polling-based 16550A UART driver");
MODULE_VERSION("0.2");

