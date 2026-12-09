/*
 * YSSH custom AMBA PL011 UART driver
 * ==================================
 *
 * This is an educational, interrupt-driven character driver for a PL011 UART.
 * It exposes one device node: /dev/yssh_uart3.
 *
 * Driver architecture
 * -------------------
 * Userspace read()/write() calls operate on software FIFOs. The software FIFOs
 * are protected by uart->lock. The TX and RX mutexes serialize callers that
 * perform a complete read or write operation.
 *
 * TX path:
 *   1. write() copies user data into a temporary kernel buffer.
 *   2. Data is queued in the software TX FIFO.
 *   3. write() immediately fills the PL011 hardware TX FIFO (priming).
 *   4. If software data remains, the TX interrupt is enabled.
 *   5. The ISR refills the hardware FIFO as it drains and disables the TX
 *      interrupt when no software data remains.
 *
 * RX path:
 *   1. The PL011 raises an RX, receive-timeout, or error interrupt.
 *   2. The ISR drains the hardware RX FIFO.
 *   3. Received bytes are placed in the software RX FIFO.
 *   4. Sleeping readers are woken and read() copies bytes to userspace.
 *
 * Concurrency and lifetime:
 *   - uart->lock protects FIFO state, the dead flag, and short register/FIFO
 *     operations shared with the ISR. Never sleep while holding this lock.
 *   - tx_mutex and rx_mutex serialize potentially blocking read/write paths.
 *   - wait queues put blocking readers/writers to sleep until their condition
 *     becomes true.
 *   - kref keeps the private structure alive while open file descriptors exist.
 *
 * Logging policy:
 *   - dev_err(): failures that prevent an operation or device startup.
 *   - dev_info(): device lifecycle and configuration changes.
 *   - dev_info_ratelimited(): useful TX-path snapshots without flooding dmesg.
 *   - dev_dbg()/pr_debug(): detailed ISR diagnostics when dynamic debug exists
 *     and is enabled in the running kernel.
 *
 * IMPORTANT:
 * This is a learning/MVP driver, not a replacement for the in-tree serial-core
 * PL011 driver. Review the platform-specific clock, pinctrl, interrupt-sharing,
 * and device-tree assumptions before using it on another board.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

#include <linux/amba/bus.h>
#include <linux/io.h>
#include <linux/ioport.h>

#include <linux/slab.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>

#include <linux/clk.h>
#include <linux/uaccess.h>
#include <linux/math64.h>

#include <linux/interrupt.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/kfifo.h>
#include <linux/poll.h>
#include <linux/mutex.h>
#include <linux/kref.h>

#include <linux/ioctl.h>

/* -------------------------------------------------- */
/* Driver configuration                               */
/* -------------------------------------------------- */

#define DRIVER_NAME       "yssh_uart"
#define DEVICE_NAME       "yssh_uart3"
#define CLASS_NAME        "yssh_uart"

#define UART_BAUDRATE     9600

#define UART_FIFO_SIZE    4096
#define TEMP_BUF_SIZE     256

/* -------------------------------------------------- */
/* PL011 register offsets                              */
/* -------------------------------------------------- */

#define UARTDR            0x000
#define UARTRSR_ECR       0x004
#define UARTFR            0x018
#define UARTIBRD          0x024
#define UARTFBRD          0x028
#define UARTLCR_H         0x02C
#define UARTCR            0x030
#define UARTIFLS          0x034
#define UARTIMSC          0x038
#define UARTRIS           0x03C
#define UARTMIS           0x040
#define UARTICR           0x044

/* -------------------------------------------------- */
/* UARTFR bits                                         */
/* -------------------------------------------------- */

#define UARTFR_BUSY       BIT(3)
#define UARTFR_RXFE       BIT(4)
#define UARTFR_TXFF       BIT(5)
#define UARTFR_TXFE       BIT(7)

/* -------------------------------------------------- */
/* UARTLCR_H bits                                      */
/* -------------------------------------------------- */

#define UARTLCR_H_FEN     BIT(4)
#define UARTLCR_H_WLEN_8  (3 << 5)

/* -------------------------------------------------- */
/* UARTCR bits                                         */
/* -------------------------------------------------- */

#define UARTCR_UARTEN     BIT(0)
#define UARTCR_TXE        BIT(8)
#define UARTCR_RXE        BIT(9)

/* -------------------------------------------------- */
/* UART interrupt bits                                 */
/* -------------------------------------------------- */

#define UART_INT_RX       BIT(4)
#define UART_INT_TX       BIT(5)
#define UART_INT_RT       BIT(6)

#define UART_INT_FE       BIT(7)
#define UART_INT_PE       BIT(8)
#define UART_INT_BE       BIT(9)
#define UART_INT_OE       BIT(10)

#define UART_INT_ERR_MASK (UART_INT_FE | UART_INT_PE | \
                           UART_INT_BE | UART_INT_OE)

#define UART_INT_ALL      (UART_INT_RX | UART_INT_TX | \
                           UART_INT_RT | UART_INT_ERR_MASK)

/*
 * Private ioctl interface.
 *
 * SET_BAUD and GET_BAUD transfer a u32 baud rate.
 * GET_STATUS copies the selected PL011 status/control registers.
 * CLEAR_RX and CLEAR_TX clear the driver's software FIFOs. CLEAR_TX does not
 * retract bytes that have already entered the PL011 hardware FIFO.
 */

#define YSSH_UART_MAGIC       'Y'

#define YSSH_UART_SET_BAUD    _IOW(YSSH_UART_MAGIC, 1, u32)
#define YSSH_UART_GET_BAUD    _IOR(YSSH_UART_MAGIC, 2, u32)
#define YSSH_UART_GET_STATUS  _IOR(YSSH_UART_MAGIC, 3, struct yssh_uart_status)
#define YSSH_UART_CLEAR_RX    _IO(YSSH_UART_MAGIC, 4)
#define YSSH_UART_CLEAR_TX    _IO(YSSH_UART_MAGIC, 5)

struct yssh_uart_status {
    u32 fr;
    u32 ris;
    u32 mis;
    u32 imsc;
    u32 cr;
};

/* -------------------------------------------------- */
/* Driver private data                                 */
/* -------------------------------------------------- */

struct yssh_uart {

    /* UART hardware */
    void __iomem *membase;

    /* Last baud rate programmed by this driver (software shadow). */
    u32 baudrate;

    struct clk *clk;
    unsigned long uartclk;

    int irq;

    /* Character device */
    dev_t devt;
    struct cdev cdev;

    struct class *char_class;
    struct device *char_device;

    /* Software FIFOs */
    struct kfifo tx_fifo;
    struct kfifo rx_fifo;

    /* Synchronization */
    spinlock_t lock;

    struct mutex tx_mutex;
    struct mutex rx_mutex;

    wait_queue_head_t tx_wait;
    wait_queue_head_t rx_wait;

    /* Lifetime management */
    struct kref refcount;

    bool dead;
};

/* -------------------------------------------------- */
/* Reference counting                                  */
/* -------------------------------------------------- */

/*
 * Final kref callback. The private structure is freed only after the AMBA
 * device has been removed and the last open file descriptor has been closed.
 */
static void yssh_uart_release_ref(struct kref *ref)
{
    struct yssh_uart *uart;

    uart = container_of(ref, struct yssh_uart, refcount);

    kfifo_free(&uart->tx_fifo);
    kfifo_free(&uart->rx_fifo);

    kfree(uart);
}

/* -------------------------------------------------- */
/* FIFO condition helpers                              */
/* -------------------------------------------------- */

/* Return whether the software RX FIFO contains at least one byte. */
static bool yssh_uart_rx_ready(struct yssh_uart *uart)
{
    unsigned long flags;
    bool ready;

    spin_lock_irqsave(&uart->lock, flags);

    ready = !kfifo_is_empty(&uart->rx_fifo);

    spin_unlock_irqrestore(&uart->lock, flags);

    return ready;
}

/* Return whether write() can queue at least one more byte. */
static bool yssh_uart_tx_space(struct yssh_uart *uart)
{
    unsigned long flags;
    bool space;

    spin_lock_irqsave(&uart->lock, flags);

    space = !uart->dead && kfifo_avail(&uart->tx_fifo) > 0;

    spin_unlock_irqrestore(&uart->lock, flags);

    return space;
}

/* -------------------------------------------------- */
/* UART hardware initialization                       */
/* -------------------------------------------------- */

/*
 * Initialize the PL011 block while its clock is enabled.
 * The AMBA core has already mapped the register resource into membase.
 */
static int yssh_uart_hw_init(struct amba_device *adev,
                             struct yssh_uart *uart)
{
    u64 scaled_div;
    u32 integer_div;
    u32 fractional_div;
    int ret;

    /* Acquire UART peripheral clock */

    uart->clk = devm_clk_get(&adev->dev, NULL);

    if (IS_ERR(uart->clk)) {

        ret = PTR_ERR(uart->clk);

        dev_err(&adev->dev,
                "Failed to acquire UART clock: %d\n", ret);

        return ret;
    }

    /* Enable UART clock */

    ret = clk_prepare_enable(uart->clk);

    if (ret) {

        dev_err(&adev->dev,
                "Failed to enable UART clock: %d\n", ret);

        return ret;
    }

    uart->uartclk = clk_get_rate(uart->clk);

    if (!uart->uartclk) {

        dev_err(&adev->dev,
                "UART clock frequency is zero\n");

        ret = -EINVAL;

        goto err_disable_clk;
    }

    dev_info(&adev->dev,
             "UART clock: %lu Hz\n", uart->uartclk);

    /*
     * Disable the UART before changing line-control and baud registers.
     * This prevents the transmitter/receiver from observing a half-updated
     * configuration.
     */
    writel(0, uart->membase + UARTCR);

    /* Mask all interrupts */

    writel(0, uart->membase + UARTIMSC);

    /* Clear pending interrupts */

    writel(0x7FF, uart->membase + UARTICR);

    /*
     * PL011 baud divisor:
     *
     * Divisor = UARTCLK / (16 * baudrate)
     *
     * Scaled divisor = UARTCLK * 4 / baudrate
     */

    scaled_div = DIV_ROUND_CLOSEST_ULL(
        (u64)uart->uartclk * 4,
        UART_BAUDRATE
    );

    integer_div = scaled_div >> 6;
    fractional_div = scaled_div & 0x3F;

    if (!integer_div || integer_div > 0xFFFF) {

        dev_err(&adev->dev,
                "Invalid baud-rate divisor\n");

        ret = -EINVAL;

        goto err_disable_clk;
    }

    writel(integer_div, uart->membase + UARTIBRD);
    writel(fractional_div, uart->membase + UARTFBRD);

    // ioctl stuff
    uart->baudrate = UART_BAUDRATE;

    /*
     * Configure 8 data bits, no parity, one stop bit (8N1), and enable the
     * hardware FIFOs. The PL011 baud divisor is latched through LCR_H.
     */

    writel(UARTLCR_H_WLEN_8 | UARTLCR_H_FEN,
           uart->membase + UARTLCR_H);

    /*
     * FIFO interrupt levels:
     * TX: 1/8
     * RX: 1/8
     */

    writel(0, uart->membase + UARTIFLS);

    /*
     * Enable UART, transmitter and receiver.
     * Interrupts remain masked until request_irq()
     * has succeeded.
     */

    writel(UARTCR_UARTEN | UARTCR_TXE | UARTCR_RXE,
           uart->membase + UARTCR);

    dev_info(&adev->dev,
             "UART initialized: %d baud, 8N1\n",
             UART_BAUDRATE);

    dev_info(&adev->dev,
             "Baud divisor: IBRD=%u FBRD=%u\n",
             integer_div, fractional_div);

    return 0;

err_disable_clk:

    clk_disable_unprepare(uart->clk);

    return ret;
}

/* -------------------------------------------------- */
/* TX FIFO helper                                      */
/* -------------------------------------------------- */

/* Caller must hold uart->lock. Returns bytes written to UARTDR. */
/*
 * Move as many bytes as possible from the software TX FIFO into UARTDR.
 * The caller MUST hold uart->lock because both the writer and ISR can access
 * the software FIFO. TXFF means the PL011 hardware FIFO cannot accept a byte.
 */
static unsigned int yssh_uart_tx_fill_locked(struct yssh_uart *uart)
{
    unsigned int sent = 0;
    u8 ch;

    while (!(readl(uart->membase + UARTFR) & UARTFR_TXFF)) {
        if (!kfifo_out(&uart->tx_fifo, &ch, 1))
            break;

        writel(ch, uart->membase + UARTDR);
        sent++;
    }

    return sent;
}

/* -------------------------------------------------- */
/* Interrupt service routine                           */
/* -------------------------------------------------- */

/*
 * Shared interrupt handler.
 * UART3 shares a Linux IRQ line with another device on this platform, so the
 * handler must inspect UARTMIS and return IRQ_NONE if this UART has no pending
 * enabled interrupt source.
 */
static irqreturn_t yssh_uart_isr(int irq, void *dev_id)
{
    struct yssh_uart *uart = dev_id;
    unsigned long flags;

    u32 mis;
    u32 handled;

    u8 rx_buf[32];
    unsigned int rx_count = 0;

    bool wake_rx = false;
    bool wake_tx = false;

    if (READ_ONCE(uart->dead))
        return IRQ_NONE;

    /*
     * Read masked interrupt status.
     *
     * This is a shared IRQ. If UART3 did not
     * generate an interrupt, return IRQ_NONE.
     */

    mis = readl(uart->membase + UARTMIS);

    handled = mis & UART_INT_ALL;

    if (!handled)
        return IRQ_NONE;

    pr_debug("YSSH UART: ISR irq=%d MIS=0x%08x\n", irq, mis);

    /* ---------------------------------------------- */
    /* RX interrupt handling                           */
    /* ---------------------------------------------- */

    if (handled & (UART_INT_RX |
                   UART_INT_RT |
                   UART_INT_ERR_MASK)) {

        /*
         * Drain the hardware RX FIFO.
         *
         * PL011 hardware FIFO is much smaller
         * than our software FIFO.
         */

        while (!(readl(uart->membase + UARTFR) &
                 UARTFR_RXFE)) {

            u32 dr;
            u32 errors;

            dr = readl(uart->membase + UARTDR);

            errors = dr & 0xF00;

            if (errors)
                writel(0, uart->membase + UARTRSR_ECR);

            if (rx_count < ARRAY_SIZE(rx_buf))
                rx_buf[rx_count++] = dr & 0xFF;
        }

        /* Copy received bytes into RX software FIFO */

        if (rx_count) {
            pr_debug("YSSH UART: RX ISR received %u bytes\n",
                     rx_count);

            spin_lock_irqsave(&uart->lock, flags);

            if (!uart->dead) {

                unsigned int inserted;

                inserted = kfifo_in(
                    &uart->rx_fifo,
                    rx_buf,
                    rx_count
                );

                if (inserted)
                    wake_rx = true;
            }

            spin_unlock_irqrestore(&uart->lock, flags);
        }

        /* Clear error interrupt conditions */

        if (handled & UART_INT_ERR_MASK) {

            writel(handled & UART_INT_ERR_MASK,
                   uart->membase + UARTICR);
        }
    }

    /* ---------------------------------------------- */
    /* TX interrupt handling                           */
    /* ---------------------------------------------- */

    if (handled & UART_INT_TX) {
        unsigned int sent;

        spin_lock_irqsave(&uart->lock, flags);

        /* Refill the hardware FIFO as it drains. */
        sent = yssh_uart_tx_fill_locked(uart);

        if (sent)
            wake_tx = true;

        /* Stop TX interrupts when no software data remains. */
        if (kfifo_is_empty(&uart->tx_fifo)) {
            u32 imsc = readl(uart->membase + UARTIMSC);

            imsc &= ~UART_INT_TX;
            writel(imsc, uart->membase + UARTIMSC);
        }

        spin_unlock_irqrestore(&uart->lock, flags);

        pr_debug("YSSH UART: TX ISR moved %u bytes\n", sent);
    }

    /* Wake sleeping processes outside the spinlock */

    if (wake_rx)
        wake_up_interruptible(&uart->rx_wait);

    if (wake_tx)
        wake_up_interruptible(&uart->tx_wait);

    return IRQ_HANDLED;
}

/* -------------------------------------------------- */
/* Character device open                               */
/* -------------------------------------------------- */

/* Acquire a reference to the device for this open file descriptor. */
static int yssh_uart_open(struct inode *inode,
                          struct file *file)
{
    struct yssh_uart *uart;

    unsigned long flags;

    uart = container_of(inode->i_cdev,
                        struct yssh_uart, cdev);

    spin_lock_irqsave(&uart->lock, flags);

    if (uart->dead ||
        !kref_get_unless_zero(&uart->refcount)) {

        spin_unlock_irqrestore(&uart->lock, flags);

        return -ENODEV;
    }

    spin_unlock_irqrestore(&uart->lock, flags);

    file->private_data = uart;

    return nonseekable_open(inode, file);
}

/* -------------------------------------------------- */
/* Character device release                            */
/* -------------------------------------------------- */

/* Drop the reference acquired by open(). */
static int yssh_uart_release(struct inode *inode,
                             struct file *file)
{
    struct yssh_uart *uart = file->private_data;

    if (uart)
        kref_put(&uart->refcount, yssh_uart_release_ref);

    return 0;
}

/* -------------------------------------------------- */
/* Character device write                              */
/* -------------------------------------------------- */

/*
 * Character-device write operation.
 * A successful return means bytes were accepted into the driver's TX
 * pipeline. It does not guarantee that the final stop bit has left the pin.
 */
static ssize_t yssh_uart_write(struct file *file,
                               const char __user *buf,
                               size_t count,
                               loff_t *ppos)
{
    struct yssh_uart *uart = file->private_data;

    u8 temp[TEMP_BUF_SIZE];

    size_t written = 0;

    unsigned int tx_primed = 0;
    unsigned int tx_remaining = 0;
    u32 tx_fr = 0;
    u32 tx_ibrd = 0;
    u32 tx_fbrd = 0;
    u32 tx_cr = 0;
    u32 tx_imsc = 0;

    int ret = 0;

    if (!count)
        return 0;

    ret = mutex_lock_interruptible(&uart->tx_mutex);

    if (ret)
        return ret;

    while (written < count) {

        size_t chunk;
        size_t offset = 0;

        unsigned long not_copied;

        chunk = min_t(size_t,
                      count - written,
                      sizeof(temp));

        not_copied = copy_from_user(
            temp,
            buf + written,
            chunk
        );

        chunk -= not_copied;

        if (!chunk) {

            ret = -EFAULT;

            break;
        }

        /*
         * Queue copied bytes into the TX software FIFO.
         */

        while (offset < chunk) {

            unsigned long flags;

            unsigned int inserted;

            spin_lock_irqsave(&uart->lock, flags);

            if (uart->dead) {

                spin_unlock_irqrestore(&uart->lock, flags);

                ret = -ENODEV;

                goto out;
            }

            inserted = kfifo_in(
                &uart->tx_fifo,
                temp + offset,
                chunk - offset
            );

            if (inserted) {
                unsigned int primed;
                u32 imsc;

                /*
                 * Prime the hardware FIFO directly. This avoids
                 * depending on a TX interrupt to start transmission.
                 */
                primed = yssh_uart_tx_fill_locked(uart);

                /*
                 * If software data remains, enable TX threshold
                 * interrupts so the ISR can refill the hardware FIFO.
                 */
                imsc = readl(uart->membase + UARTIMSC);

                if (!kfifo_is_empty(&uart->tx_fifo))
                    imsc |= UART_INT_TX;
                else
                    imsc &= ~UART_INT_TX;

                writel(imsc, uart->membase + UARTIMSC);
                readl(uart->membase + UARTIMSC);

                /* Save diagnostic values while the register/FIFO state is locked. */
                tx_remaining = kfifo_len(&uart->tx_fifo);
                tx_fr = readl(uart->membase + UARTFR);
                tx_ibrd = readl(uart->membase + UARTIBRD);
                tx_fbrd = readl(uart->membase + UARTFBRD);
                tx_cr = readl(uart->membase + UARTCR);
                tx_imsc = imsc;
                tx_primed = primed;
            }

            spin_unlock_irqrestore(&uart->lock, flags);

            /*
             * Do not print while holding uart->lock. printk paths can be
             * comparatively slow, so logging belongs outside the spinlock.
             */
            if (inserted) {
                dev_info_ratelimited(
                    uart->char_device,
                    "TX: accepted=%u primed=%u queued=%u "
                    "IMSC=0x%08x FR=0x%08x IBRD=%u FBRD=%u CR=0x%08x\n",
                    inserted, tx_primed, tx_remaining,
                    tx_imsc, tx_fr, tx_ibrd, tx_fbrd, tx_cr);
            }

            if (inserted) {

                offset += inserted;

                continue;
            }

            /* Software FIFO is full */

            if (file->f_flags & O_NONBLOCK) {

                ret = -EAGAIN;

                break;
            }

            ret = wait_event_interruptible(
                uart->tx_wait,
                yssh_uart_tx_space(uart) ||
                READ_ONCE(uart->dead)
            );

            if (ret)
                break;
        }

        written += offset;

        if (not_copied) {

            ret = -EFAULT;

            break;
        }

        if (ret)
            break;
    }

out:

    mutex_unlock(&uart->tx_mutex);

    /*
     * Return bytes accepted into the software FIFO.
     *
     * This does not mean that the final stop bit
     * has physically left the UART TX pin.
     */

    if (written)
        return written;

    return ret;
}

/* -------------------------------------------------- */
/* Character device read                               */
/* -------------------------------------------------- */

/*
 * Character-device read operation.
 * Blocking descriptors wait for RX data; O_NONBLOCK descriptors receive
 * -EAGAIN when the software RX FIFO is empty.
 */
static ssize_t yssh_uart_read(struct file *file,
                              char __user *buf,
                              size_t count,
                              loff_t *ppos)
{
    struct yssh_uart *uart = file->private_data;

    u8 temp[TEMP_BUF_SIZE];

    unsigned int available;
    size_t bytes;

    unsigned long flags;

    int ret;

    if (!count)
        return 0;

    ret = mutex_lock_interruptible(&uart->rx_mutex);

    if (ret)
        return ret;

    /*
     * Wait until RX data becomes available.
     */

    while (!yssh_uart_rx_ready(uart)) {

        if (READ_ONCE(uart->dead)) {

            ret = -ENODEV;

            goto out;
        }

        if (file->f_flags & O_NONBLOCK) {

            ret = -EAGAIN;

            goto out;
        }

        ret = wait_event_interruptible(
            uart->rx_wait,
            yssh_uart_rx_ready(uart) ||
            READ_ONCE(uart->dead)
        );

        if (ret)
            goto out;
    }

    /*
     * Peek at the RX FIFO without removing bytes.
     *
     * The RX mutex ensures another reader cannot
     * consume these bytes while copy_to_user runs.
     */

    spin_lock_irqsave(&uart->lock, flags);

    available = kfifo_len(&uart->rx_fifo);

    bytes = min_t(size_t,
                  min_t(size_t, count, sizeof(temp)),
                  available);

    unsigned int peeked;

    peeked = kfifo_out_peek(&uart->rx_fifo, temp, bytes);

    if (peeked != bytes) {
        spin_unlock_irqrestore(&uart->lock, flags);
        ret = -EIO;
        goto out;
    }

    spin_unlock_irqrestore(&uart->lock, flags);

    if (!bytes) {

        ret = -EAGAIN;

        goto out;
    }

    if (copy_to_user(buf, temp, bytes)) {

        ret = -EFAULT;

        goto out;
    }

    /*
     * User-space copy succeeded.
     * Now remove those bytes from the FIFO.
     */

    spin_lock_irqsave(&uart->lock, flags);

    unsigned int removed;

    removed = kfifo_out(&uart->rx_fifo, temp, bytes);

    if (removed != bytes)
        pr_err("YSSH UART: RX FIFO removal mismatch\n");

    spin_unlock_irqrestore(&uart->lock, flags);

    ret = bytes;

out:

    mutex_unlock(&uart->rx_mutex);

    return ret;
}

/* -------------------------------------------------- */
/* Poll / select support                               */
/* -------------------------------------------------- */

/* Report RX readability, TX writability, and device removal to poll/select. */
static __poll_t yssh_uart_poll(struct file *file,
                               struct poll_table_struct *wait)
{
    struct yssh_uart *uart = file->private_data;

    __poll_t mask = 0;

    unsigned long flags;

    poll_wait(file, &uart->rx_wait, wait);
    poll_wait(file, &uart->tx_wait, wait);

    spin_lock_irqsave(&uart->lock, flags);

    if (!kfifo_is_empty(&uart->rx_fifo))
        mask |= EPOLLIN | EPOLLRDNORM;

    if (!uart->dead && kfifo_avail(&uart->tx_fifo))
        mask |= EPOLLOUT | EPOLLWRNORM;

    if (uart->dead)
        mask |= EPOLLHUP;

    spin_unlock_irqrestore(&uart->lock, flags);

    return mask;
}

/*
 * ioctl interface for operations that are specific to this custom driver.
 * The ioctl definitions are also required in the userspace test program.
 */
static long yssh_uart_ioctl(struct file *file,
                            unsigned int cmd,
                            unsigned long arg)
{
    struct yssh_uart *uart = file->private_data;
    unsigned long flags;
    u32 baud;
    u64 scaled_div;
    u32 integer_div;
    u32 fractional_div;
    u32 cr;
    struct yssh_uart_status status;
    int ret;

    u32 lcr_h;

    switch (cmd) {

    case YSSH_UART_SET_BAUD:

        /* Copy the requested rate from userspace before taking any locks. */
        if (copy_from_user(&baud,
                           (u32 __user *)arg,
                           sizeof(baud)))
            return -EFAULT;

        if (baud < 1200 || baud > 1000000)
            return -EINVAL;

        ret = mutex_lock_interruptible(&uart->tx_mutex);
        if (ret)
            return ret;

        ret = mutex_lock_interruptible(&uart->rx_mutex);
        if (ret) {
            mutex_unlock(&uart->tx_mutex);
            return ret;
        }

        spin_lock_irqsave(&uart->lock, flags);

        if (uart->dead) {
            ret = -ENODEV;
            goto set_baud_unlock;
        }

        /*
         * Do not change the baud rate while data is queued or still being
         * shifted out. The caller can retry after transmission completes.
         */
        if (!kfifo_is_empty(&uart->tx_fifo) ||
            !(readl(uart->membase + UARTFR) & UARTFR_TXFE) ||
            (readl(uart->membase + UARTFR) & UARTFR_BUSY)) {
            ret = -EBUSY;
            goto set_baud_unlock;
        }

        scaled_div = DIV_ROUND_CLOSEST_ULL(
            (u64)uart->uartclk * 4, baud);

        integer_div = scaled_div >> 6;
        fractional_div = scaled_div & 0x3F;

        if (!integer_div || integer_div > 0xFFFF) {
            ret = -EINVAL;
            goto set_baud_unlock;
        }

        /* Save CR/LCR_H so the UART can be restored without changing its
         * existing 8N1/FIFO configuration. */
        cr = readl(uart->membase + UARTCR);
        lcr_h = readl(uart->membase + UARTLCR_H);

        /* Disable UART */
        writel(cr & ~UARTCR_UARTEN, uart->membase + UARTCR);

        /* Program baud-rate divisors */
        writel(integer_div, uart->membase + UARTIBRD);

        writel(fractional_div, uart->membase + UARTFBRD);

        /* Latch the new divisors */
        writel(lcr_h, uart->membase + UARTLCR_H);

        /* Restore UART */
        writel(cr, uart->membase + UARTCR);

        /* Update software baud-rate state */
        WRITE_ONCE(uart->baudrate, baud);

        ret = 0;

set_baud_unlock:
        spin_unlock_irqrestore(&uart->lock, flags);

        /*
         * The mutexes are still held, so remove() cannot destroy the
         * character device while this informational message is emitted.
         */
        if (!ret)
            dev_info(uart->char_device,
                     "Baud rate configured: %u baud (IBRD=%u, FBRD=%u)\n",
                     baud, integer_div, fractional_div);

        mutex_unlock(&uart->rx_mutex);
        mutex_unlock(&uart->tx_mutex);

        return ret;

    case YSSH_UART_GET_BAUD:

        /* This is a software shadow, so it remains readable after unbind. */
        baud = READ_ONCE(uart->baudrate);

        if (copy_to_user((u32 __user *)arg,
                         &baud, sizeof(baud)))
            return -EFAULT;

        return 0;

    case YSSH_UART_GET_STATUS:

        /*
         * remove() uses the same lock before disabling the hardware. This
         * prevents reading MMIO after the device has been marked unavailable.
         */
        spin_lock_irqsave(&uart->lock, flags);

        if (uart->dead) {
            spin_unlock_irqrestore(&uart->lock, flags);
            return -ENODEV;
        }

        status.fr = readl(uart->membase + UARTFR);
        status.ris = readl(uart->membase + UARTRIS);
        status.mis = readl(uart->membase + UARTMIS);
        status.imsc = readl(uart->membase + UARTIMSC);
        status.cr = readl(uart->membase + UARTCR);

        spin_unlock_irqrestore(&uart->lock, flags);

        if (copy_to_user((void __user *)arg, &status, sizeof(status)))
            return -EFAULT;

        return 0;

    case YSSH_UART_CLEAR_RX:

        spin_lock_irqsave(&uart->lock, flags);

        if (uart->dead) {
            spin_unlock_irqrestore(&uart->lock, flags);
            return -ENODEV;
        }

        /* Clear bytes already received into the driver's software FIFO. */
        kfifo_reset(&uart->rx_fifo);

        spin_unlock_irqrestore(&uart->lock, flags);

        pr_info("YSSH UART: software RX FIFO cleared\n");

        return 0;

    case YSSH_UART_CLEAR_TX:

        spin_lock_irqsave(&uart->lock, flags);

        if (uart->dead) {
            spin_unlock_irqrestore(&uart->lock, flags);
            return -ENODEV;
        }

        /*
         * Discard bytes waiting in the software FIFO and stop TX interrupts.
         * Bytes already written to the PL011 hardware FIFO cannot be recalled.
         */
        kfifo_reset(&uart->tx_fifo);

        writel(readl(uart->membase + UARTIMSC) & ~UART_INT_TX,
               uart->membase + UARTIMSC);

        spin_unlock_irqrestore(&uart->lock, flags);

        wake_up_interruptible(&uart->tx_wait);

        pr_info("YSSH UART: software TX FIFO cleared\n");

        return 0;

    default:
        return -ENOTTY;
    }
}

/* -------------------------------------------------- */
/* File operations                                     */
/* -------------------------------------------------- */

/* Operations exported through /dev/yssh_uart3. */
static const struct file_operations yssh_uart_fops = {

    .owner   = THIS_MODULE,

    .open    = yssh_uart_open,
    .release = yssh_uart_release,

    .read    = yssh_uart_read,
    .write   = yssh_uart_write,

    .poll    = yssh_uart_poll,

    .llseek  = noop_llseek,

    .unlocked_ioctl = yssh_uart_ioctl,
};

/* -------------------------------------------------- */
/* Character device creation                          */
/* -------------------------------------------------- */

/* Allocate a device number, register cdev, create class and /dev node. */
static int yssh_uart_create_cdev(struct amba_device *adev,
                                 struct yssh_uart *uart)
{
    int ret;

    ret = alloc_chrdev_region(
        &uart->devt,
        0,
        1,
        DEVICE_NAME
    );

    if (ret)
        return ret;

    cdev_init(&uart->cdev, &yssh_uart_fops);

    uart->cdev.owner = THIS_MODULE;

    ret = cdev_add(&uart->cdev, uart->devt, 1);

    if (ret)
        goto err_unregister;

    uart->char_class = class_create(CLASS_NAME);

    if (IS_ERR(uart->char_class)) {

        ret = PTR_ERR(uart->char_class);

        goto err_cdev;
    }

    uart->char_device = device_create(
        uart->char_class,
        &adev->dev,
        uart->devt,
        uart,
        DEVICE_NAME
    );

    if (IS_ERR(uart->char_device)) {

        ret = PTR_ERR(uart->char_device);

        goto err_class;
    }

    dev_info(&adev->dev,
             "Created /dev/%s\n",
             DEVICE_NAME);

    dev_info(&adev->dev,
             "Major=%d Minor=%d\n",
             MAJOR(uart->devt),
             MINOR(uart->devt));

    return 0;

err_class:

    class_destroy(uart->char_class);

err_cdev:

    cdev_del(&uart->cdev);

err_unregister:

    unregister_chrdev_region(uart->devt, 1);

    return ret;
}

/* -------------------------------------------------- */
/* Character device destruction                       */
/* -------------------------------------------------- */

/* Remove the userspace-visible device node and character-device registration. */
static void yssh_uart_destroy_cdev(struct yssh_uart *uart)
{
    device_destroy(uart->char_class, uart->devt);

    class_destroy(uart->char_class);

    cdev_del(&uart->cdev);

    unregister_chrdev_region(uart->devt, 1);

    pr_info("YSSH UART: character device destroyed\n");
}

/* -------------------------------------------------- */
/* AMBA peripheral identification                     */
/* -------------------------------------------------- */

static const struct amba_id yssh_uart_ids[] = {

    {
        .id   = 0x00041011,
        .mask = 0x000FFFFF,
    },

    { 0, 0 },
};

MODULE_DEVICE_TABLE(amba, yssh_uart_ids);

/* -------------------------------------------------- */
/* Probe callback                                      */
/* -------------------------------------------------- */

/*
 * AMBA probe callback. Called when the AMBA bus matches the PL011 peripheral
 * ID against yssh_uart_ids. Allocate state, initialize hardware, register the
 * IRQ, and finally expose the character device.
 */
static int yssh_uart_probe(struct amba_device *adev,
                           const struct amba_id *id)
{
    struct yssh_uart *uart;

    void __iomem *base;

    int ret;

    dev_info(&adev->dev,
             "YSSH UART: probe started\n");

    dev_info(&adev->dev,
             "AMBA peripheral ID: 0x%08x\n",
             adev->periphid);

    /*
     * Initialize software state before enabling interrupts. The AMBA core
     * supplies the Linux IRQ and the memory resource through adev.
     */

    uart = kzalloc(sizeof(*uart), GFP_KERNEL);

    if (!uart)
        return -ENOMEM;

    kref_init(&uart->refcount);

    spin_lock_init(&uart->lock);

    mutex_init(&uart->tx_mutex);
    mutex_init(&uart->rx_mutex);

    init_waitqueue_head(&uart->tx_wait);
    init_waitqueue_head(&uart->rx_wait);

    /* Allocate TX software FIFO */

    ret = kfifo_alloc(
        &uart->tx_fifo,
        UART_FIFO_SIZE,
        GFP_KERNEL
    );

    if (ret)
        goto err_put;

    /* Allocate RX software FIFO */

    ret = kfifo_alloc(
        &uart->rx_fifo,
        UART_FIFO_SIZE,
        GFP_KERNEL
    );

    if (ret)
        goto err_put;

    /* Obtain IRQ resource */

    uart->irq = adev->irq[0];

    if (!uart->irq) {

        dev_err(&adev->dev,
                "UART IRQ resource is unavailable\n");

        ret = -EINVAL;

        goto err_put;
    }

    dev_info(&adev->dev,
             "UART Linux IRQ: %d\n",
             uart->irq);

    /* Map the AMBA register resource into kernel virtual address space. */

    base = devm_ioremap_resource(&adev->dev, &adev->res);

    if (IS_ERR(base)) {

        ret = PTR_ERR(base);

        goto err_put;
    }

    uart->membase = base;

    dev_set_drvdata(&adev->dev, uart);

    /* Initialize hardware */

    ret = yssh_uart_hw_init(adev, uart);

    if (ret)
        goto err_put;

    /*
     * Register shared IRQ handler.
     *
     * UART3 shares its interrupt line with another
     * PL011 peripheral on this platform.
     */

    ret = request_irq(
        uart->irq,
        yssh_uart_isr,
        IRQF_SHARED,
        DRIVER_NAME,
        uart
    );

    if (ret) {

        dev_err(&adev->dev,
                "Failed to request IRQ %d: %d\n",
                uart->irq, ret);

        goto err_disable_uart;
    }

    /* Create character device */

    ret = yssh_uart_create_cdev(adev, uart);

    if (ret) {

        dev_err(&adev->dev,
                "Character device creation failed: %d\n",
                ret);

        goto err_free_irq;
    }

    /*
     * Enable RX, receive-timeout and error interrupts.
     *
     * TX interrupt is enabled dynamically by write().
     */

    spin_lock_irq(&uart->lock);

    writel(
        UART_INT_RX |
        UART_INT_RT |
        UART_INT_ERR_MASK,
        uart->membase + UARTIMSC
    );

    spin_unlock_irq(&uart->lock);

    dev_info(&adev->dev,
             "YSSH UART: probe completed successfully\n");

    return 0;

err_free_irq:

    free_irq(uart->irq, uart);

err_disable_uart:

    writel(0, uart->membase + UARTIMSC);
    writel(0, uart->membase + UARTCR);

    clk_disable_unprepare(uart->clk);

err_put:

    kref_put(&uart->refcount, yssh_uart_release_ref);

    return ret;
}

/* -------------------------------------------------- */
/* Remove callback                                     */
/* -------------------------------------------------- */

/*
 * AMBA remove callback. Stop new operations, wake blocked tasks, remove the
 * character device, detach the IRQ, and shut down the UART clock/hardware.
 */
static void yssh_uart_remove(struct amba_device *adev)
{
    struct yssh_uart *uart;

    unsigned long flags;

    uart = dev_get_drvdata(&adev->dev);

    if (!uart)
        return;

    /*
     * Mark device unavailable.
     * Existing file descriptors will see ENODEV.
     */

    spin_lock_irqsave(&uart->lock, flags);

    uart->dead = true;

    writel(0, uart->membase + UARTIMSC);

    spin_unlock_irqrestore(&uart->lock, flags);

    /*
     * Wake blocked readers and writers. They will observe dead=true and
     * return -ENODEV instead of waiting forever for more data or FIFO space.
     */
    wake_up_interruptible_all(&uart->rx_wait);
    wake_up_interruptible_all(&uart->tx_wait);

    /*
     * Drain operations that may still be using the character-device object.
     * SET_BAUD takes TX then RX, so use the same lock order here. read() uses
     * RX only and write() uses TX only. dead=true ensures awakened operations
     * will exit instead of sleeping again.
     */
    mutex_lock(&uart->tx_mutex);
    mutex_unlock(&uart->tx_mutex);

    mutex_lock(&uart->rx_mutex);
    mutex_unlock(&uart->rx_mutex);

    /* Remove the node so no new process can open this device. */
    yssh_uart_destroy_cdev(uart);

    /*
     * Wait for any active ISR to finish.
     */

    free_irq(uart->irq, uart);

    /* Disable UART hardware */

    writel(0, uart->membase + UARTCR);

    /* Disable peripheral clock */

    clk_disable_unprepare(uart->clk);

    dev_info(&adev->dev,
             "YSSH UART: device removed\n");

    /*
     * Drop the probe reference.
     * Open file descriptors retain their own references.
     */

    kref_put(&uart->refcount, yssh_uart_release_ref);
}

/* -------------------------------------------------- */
/* AMBA driver definition                              */
/* -------------------------------------------------- */

static struct amba_driver yssh_uart_driver = {

    .drv = {
        .name = DRIVER_NAME,
    },

    .id_table = yssh_uart_ids,

    .probe  = yssh_uart_probe,
    .remove = yssh_uart_remove,
};

module_amba_driver(yssh_uart_driver);

/* -------------------------------------------------- */
/* Module information                                  */
/* -------------------------------------------------- */

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Yash");
MODULE_DESCRIPTION("Interrupt-driven AMBA PL011 UART3 driver with TX FIFO priming");
MODULE_VERSION("2.1");

