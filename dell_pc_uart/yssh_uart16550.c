// SPDX-License-Identifier: GPL-2.0
/*
 * yssh_uart16550_irq.c
 *
 * Interrupt-driven character driver for a PnP 16550A-compatible UART.
 * Initial target: Dell OptiPlex 7060, PNP0501, I/O 0x3f8, IRQ 4.
 *
 * Interface: /dev/yssh_uart
 * Serial format: 9600 baud, 8 data bits, no parity, 1 stop bit.
 *
 * Educational interrupt-driven implementation with poll/select/epoll
 * readiness support. Do not unbind/remove while a process has the device
 * open: reference-counted lifetime management is still to be implemented.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/pnp.h>
#include <linux/ioport.h>
#include <linux/io.h>
#include <linux/interrupt.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/sched/signal.h>
#include <linux/errno.h>
#include <linux/ioctl.h>
#include <linux/compat.h>

#define DRIVER_NAME       "yssh_uart16550_irq"
#define DEVICE_NAME       "yssh_uart"

#define UART_BASE_BAUD    115200
#define UART_BAUD_RATE    9600
#define UART_DIVISOR      (UART_BASE_BAUD / UART_BAUD_RATE)

#define UART_BUF_SIZE     4096
#define UART_BUF_MASK     (UART_BUF_SIZE - 1)

#define UART_ISR_LIMIT    64

/*
 * Userspace ioctl ABI.
 *
 * Baud rate is configurable. The current hardware framing remains fixed at
 * 8 data bits, no parity, one stop bit (8N1).
 */
#define YSSH_UART_IOC_MAGIC       'Y'
#define YSSH_UART_SET_BAUD        _IOW(YSSH_UART_IOC_MAGIC, 1, __u32)
#define YSSH_UART_GET_BAUD        _IOR(YSSH_UART_IOC_MAGIC, 2, __u32)

struct yssh_uart_status {
    __u32 baud_rate;
    __u32 rx_overruns;
    __u32 line_errors;
    __u32 rx_pending;
    __u32 tx_pending;
    __u32 flags;
};

#define YSSH_UART_GET_STATUS      _IOR(YSSH_UART_IOC_MAGIC, 3, struct yssh_uart_status)
#define YSSH_UART_FLUSH_RX        _IO(YSSH_UART_IOC_MAGIC, 4)
#define YSSH_UART_FLUSH_TX        _IO(YSSH_UART_IOC_MAGIC, 5)

#define YSSH_UART_STATUS_DEAD     (1U << 0)

/* 16550 register offsets. */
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

/* Interrupt Enable Register bits. */
#define UART_IER_RDI      0x01  /* Received Data Available */
#define UART_IER_THRI     0x02  /* THR Empty */
#define UART_IER_RLSI     0x04  /* Receiver Line Status */
#define UART_IER_MSI      0x08  /* Modem Status */

/* Interrupt Identification Register bits. */
#define UART_IIR_NO_INT   0x01
#define UART_IIR_ID       0x0e
#define UART_IIR_MSI      0x00
#define UART_IIR_THRI     0x02
#define UART_IIR_RDI      0x04
#define UART_IIR_RLSI     0x06
#define UART_IIR_TIMEOUT  0x0c

/* Line Status Register bits. */
#define UART_LSR_DR       0x01
#define UART_LSR_OE       0x02
#define UART_LSR_PE       0x04
#define UART_LSR_FE       0x08
#define UART_LSR_BI       0x10
#define UART_LSR_THRE     0x20
#define UART_LSR_TEMT     0x40
#define UART_LSR_ERR      (UART_LSR_OE | UART_LSR_PE | \
                           UART_LSR_FE | UART_LSR_BI)

#define UART_LCR_DLAB     0x80
#define UART_LCR_8N1      0x03

#define UART_FCR_ENABLE   0x01
#define UART_FCR_CLEAR_RX 0x02
#define UART_FCR_CLEAR_TX 0x04
/* FCR trigger level bits 7:6 = 00, i.e. one byte. */

#define UART_MCR_DTR      0x01
#define UART_MCR_RTS      0x02
#define UART_MCR_OUT2     0x08  /* Gate UART interrupt output on PC platforms */

struct yssh_uart {
    resource_size_t iobase;
    resource_size_t iosize;
    int irq;
    unsigned int baud_rate;

    struct pnp_dev *pdev;

    dev_t devt;
    struct cdev cdev;
    struct class *class;
    struct device *chardev;

    /*
     * One lock protects both software rings and the IER shadow.
     * It is always taken with irqsave because process context and ISR
     * both access these fields.
     */
    spinlock_t lock;
    u8 ier_shadow;

    u8 rx_buf[UART_BUF_SIZE];
    unsigned int rx_head;
    unsigned int rx_tail;
    unsigned int rx_count;

    u8 tx_buf[UART_BUF_SIZE];
    unsigned int tx_head;
    unsigned int tx_tail;
    unsigned int tx_count;

    wait_queue_head_t rx_wait;
    wait_queue_head_t tx_wait;

    /* Serialize readers and writers independently. */
    struct mutex read_mutex;
    struct mutex write_mutex;

    bool dead;
    unsigned int rx_overruns;
    unsigned int line_errors;
};

static const struct pnp_device_id yssh_uart_ids[] = {
    { .id = "PNP0501" },
    { }
};
MODULE_DEVICE_TABLE(pnp, yssh_uart_ids);

static inline void uart_write_reg(struct yssh_uart *uart,
                                  unsigned int reg, u8 value)
{
    outb(value, uart->iobase + reg);
}

static inline u8 uart_read_reg(struct yssh_uart *uart, unsigned int reg)
{
    return inb(uart->iobase + reg);
}

/* Caller holds uart->lock. */
static void yssh_set_ier_locked(struct yssh_uart *uart, u8 value)
{
    uart->ier_shadow = value;
    uart_write_reg(uart, UART_IER, value);
}

static bool rx_push_locked(struct yssh_uart *uart, u8 ch)
{
    if (uart->rx_count == UART_BUF_SIZE) {
        uart->rx_overruns++;
        return false;
    }

    uart->rx_buf[uart->rx_head] = ch;
    uart->rx_head = (uart->rx_head + 1) & UART_BUF_MASK;
    uart->rx_count++;
    return true;
}

/* Caller holds uart->lock. */
static bool tx_pop_locked(struct yssh_uart *uart, u8 *ch)
{
    if (!uart->tx_count)
        return false;

    *ch = uart->tx_buf[uart->tx_tail];
    uart->tx_tail = (uart->tx_tail + 1) & UART_BUF_MASK;
    uart->tx_count--;
    return true;
}

/*
 * Drain all currently available RX bytes. Called only from the ISR,
 * with uart->lock held. Reading RBR removes a byte from the hardware FIFO.
 */
static bool yssh_rx_drain_locked(struct yssh_uart *uart)
{
    bool received = false;
    unsigned int budget = 256;

    while (budget--) {
        u8 lsr = uart_read_reg(uart, UART_LSR);

        if (lsr & UART_LSR_ERR)
            uart->line_errors++;

        if (!(lsr & UART_LSR_DR))
            break;

        if (rx_push_locked(uart, uart_read_reg(uart, UART_RBR)))
            received = true;
    }

    return received;
}

/*
 * The Linux IRQ handler. This driver requests IRQ exclusively (no
 * IRQF_SHARED), so IRQ_NONE is returned when the UART reports no pending
 * interrupt. IIR is read repeatedly because a 16550 can have multiple
 * pending causes and the highest-priority cause is reported first.
 */
static irqreturn_t yssh_uart_isr(int irq, void *dev_id)
{
    struct yssh_uart *uart = dev_id;
    unsigned long flags;
    bool handled = false;
    bool wake_rx = false;
    bool wake_tx = false;
    unsigned int loops;

    for (loops = 0; loops < UART_ISR_LIMIT; loops++) {
        u8 iir;
        u8 cause;
        u8 lsr;

        spin_lock_irqsave(&uart->lock, flags);

        iir = uart_read_reg(uart, UART_IIR);

        if (iir & UART_IIR_NO_INT) {
            spin_unlock_irqrestore(&uart->lock, flags);
            break;
        }

        handled = true;
        cause = iir & UART_IIR_ID;

        switch (cause) {
        case UART_IIR_RDI:
        case UART_IIR_TIMEOUT:
            if (yssh_rx_drain_locked(uart))
                wake_rx = true;
            break;

        case UART_IIR_RLSI:
            /*
             * Reading LSR acknowledges line-status conditions.
             * Drain any data that arrived with the error condition.
             */
            lsr = uart_read_reg(uart, UART_LSR);
            if (lsr & UART_LSR_ERR)
                uart->line_errors++;
            if ((lsr & UART_LSR_DR) && yssh_rx_drain_locked(uart))
                wake_rx = true;
            break;

        case UART_IIR_THRI:
            /*
             * THRE means the transmitter holding register/FIFO can
             * accept more bytes. Fill while the hardware reports space.
             */
            lsr = uart_read_reg(uart, UART_LSR);
            while ((lsr & UART_LSR_THRE) && uart->tx_count) {
                u8 ch;

                if (!tx_pop_locked(uart, &ch))
                    break;

                uart_write_reg(uart, UART_THR, ch);
                wake_tx = true;
                lsr = uart_read_reg(uart, UART_LSR);
            }

            /*
             * No queued bytes: disable THRE interrupts. Otherwise the
             * UART would continuously interrupt while the transmitter
             * remains empty.
             */
            if (!uart->tx_count)
                yssh_set_ier_locked(
                    uart, uart->ier_shadow & ~UART_IER_THRI);
            break;

        case UART_IIR_MSI:
            /* Reading MSR clears modem-status delta bits. */
            uart_read_reg(uart, UART_MSR);
            break;

        default:
            /*
             * Unknown/reserved cause. Read LSR to make progress and
             * let the next IIR read determine whether an IRQ remains.
             */
            uart_read_reg(uart, UART_LSR);
            break;
        }

        spin_unlock_irqrestore(&uart->lock, flags);

        if (wake_rx)
            wake_up_interruptible(&uart->rx_wait);
        if (wake_tx)
            wake_up_interruptible(&uart->tx_wait);

        wake_rx = false;
        wake_tx = false;
    }

    return handled ? IRQ_HANDLED : IRQ_NONE;
}

/* Hardware setup with UART interrupts disabled. */
static void yssh_uart_hw_init(struct yssh_uart *uart)
{
    /* Ensure DLAB=0, then disable all UART interrupt sources. */
    uart_write_reg(uart, UART_LCR, 0x00);
    uart_write_reg(uart, UART_IER, 0x00);
    uart->ier_shadow = 0;

    /* Set divisor latch: 1.8432 MHz / (16 * 9600) = 12. */
    uart_write_reg(uart, UART_LCR, UART_LCR_DLAB);
    uart_write_reg(uart, UART_DLL, UART_DIVISOR & 0xff);
    uart_write_reg(uart, UART_DLM, (UART_DIVISOR >> 8) & 0xff);

    /* 8N1, DLAB cleared. */
    uart_write_reg(uart, UART_LCR, UART_LCR_8N1);

    /* Enable FIFO, clear RX/TX FIFO, trigger at one byte. */
    uart_write_reg(uart, UART_FCR,
                   UART_FCR_ENABLE |
                   UART_FCR_CLEAR_RX |
                   UART_FCR_CLEAR_TX);

    /*
     * Assert DTR/RTS and enable OUT2. On conventional PC UARTs,
     * OUT2 gates the UART interrupt output toward the interrupt
     * controller. Without it, UART interrupt causes may not reach
     * the CPU even though IER is enabled.
     */
    uart_write_reg(uart, UART_MCR,
                   UART_MCR_DTR | UART_MCR_RTS | UART_MCR_OUT2);

    /* Clear stale receive/modem status before enabling interrupts. */
    uart_read_reg(uart, UART_LSR);
    uart_read_reg(uart, UART_MSR);
    while (uart_read_reg(uart, UART_LSR) & UART_LSR_DR)
        uart_read_reg(uart, UART_RBR);
}

/* Enable RX and receiver-line-status interrupts after request_irq(). */
static void yssh_uart_enable_rx_irqs(struct yssh_uart *uart)
{
    unsigned long flags;

    spin_lock_irqsave(&uart->lock, flags);
    yssh_set_ier_locked(uart, UART_IER_RDI | UART_IER_RLSI);
    spin_unlock_irqrestore(&uart->lock, flags);
}

static int yssh_uart_open(struct inode *inode, struct file *file)
{
    struct yssh_uart *uart;

    uart = container_of(inode->i_cdev, struct yssh_uart, cdev);

    if (READ_ONCE(uart->dead))
        return -ENODEV;

    file->private_data = uart;
    return 0;
}

static int yssh_uart_release(struct inode *inode, struct file *file)
{
    return 0;
}

static ssize_t yssh_uart_read(struct file *file, char __user *user_buf,
                              size_t count, loff_t *ppos)
{
    struct yssh_uart *uart = file->private_data;
    u8 *tmp;
    size_t want, copied = 0;
    unsigned long flags;
    int ret;

    if (!count)
        return 0;

    want = min_t(size_t, count, PAGE_SIZE);
    tmp = kmalloc(want, GFP_KERNEL);
    if (!tmp)
        return -ENOMEM;

    ret = mutex_lock_interruptible(&uart->read_mutex);
    if (ret)
        goto out_free;

    /* A read returns as soon as at least one byte is available. */
    while (!READ_ONCE(uart->rx_count) && !READ_ONCE(uart->dead)) {
        if (file->f_flags & O_NONBLOCK) {
            ret = -EAGAIN;
            goto out_unlock;
        }

        ret = wait_event_interruptible(
            uart->rx_wait,
            READ_ONCE(uart->rx_count) || READ_ONCE(uart->dead));
        if (ret)
            goto out_unlock;
    }

    if (READ_ONCE(uart->dead) && !READ_ONCE(uart->rx_count)) {
        ret = -ENODEV;
        goto out_unlock;
    }

    spin_lock_irqsave(&uart->lock, flags);
    while (copied < want && uart->rx_count) {
        tmp[copied++] = uart->rx_buf[uart->rx_tail];
        uart->rx_tail = (uart->rx_tail + 1) & UART_BUF_MASK;
        uart->rx_count--;
    }
    spin_unlock_irqrestore(&uart->lock, flags);

    if (copy_to_user(user_buf, tmp, copied))
        ret = -EFAULT;
    else
        ret = copied;

out_unlock:
    mutex_unlock(&uart->read_mutex);
out_free:
    kfree(tmp);
    return ret;
}

static ssize_t yssh_uart_write(struct file *file, const char __user *user_buf,
                               size_t count, loff_t *ppos)
{
    struct yssh_uart *uart = file->private_data;
    u8 *tmp;
    size_t len, queued = 0;
    unsigned long flags;
    int ret;

    if (!count)
        return 0;

    len = min_t(size_t, count, PAGE_SIZE);
    tmp = kmalloc(len, GFP_KERNEL);
    if (!tmp)
        return -ENOMEM;

    if (copy_from_user(tmp, user_buf, len)) {
        ret = -EFAULT;
        goto out_free;
    }

    ret = mutex_lock_interruptible(&uart->write_mutex);
    if (ret)
        goto out_free;

    while (queued < len) {
        unsigned int added = 0;

        if (READ_ONCE(uart->dead)) {
            ret = -ENODEV;
            break;
        }

        spin_lock_irqsave(&uart->lock, flags);

        while (queued < len && uart->tx_count < UART_BUF_SIZE) {
            uart->tx_buf[uart->tx_head] = tmp[queued++];
            uart->tx_head = (uart->tx_head + 1) & UART_BUF_MASK;
            uart->tx_count++;
            added++;
        }

        if (added) {
            /* Start TX interrupts. ISR will fill the hardware FIFO. */
            yssh_set_ier_locked(
                uart, uart->ier_shadow | UART_IER_THRI);
        }

        spin_unlock_irqrestore(&uart->lock, flags);

        if (queued == len)
            break;

        if (file->f_flags & O_NONBLOCK) {
            ret = -EAGAIN;
            break;
        }

        ret = wait_event_interruptible(
            uart->tx_wait,
            READ_ONCE(uart->tx_count) < UART_BUF_SIZE ||
            READ_ONCE(uart->dead));
        if (ret)
            break;
    }

    mutex_unlock(&uart->write_mutex);

    if (queued)
        ret = queued;

out_free:
    kfree(tmp);
    return ret;
}

/*
 * Program the 16550 divisor latch.
 *
 * The UART clock on this target is 1.8432 MHz, so the divisor is:
 *     divisor = 115200 / baud
 *
 * IER is temporarily disabled while DLAB is set because register offset 1
 * aliases IER/DLM depending on the DLAB bit. The spinlock excludes the ISR
 * while the register bank is being switched.
 */
static int yssh_uart_set_baud(struct yssh_uart *uart, unsigned int baud)
{
    unsigned int divisor;
    unsigned long flags;
    u8 old_ier;

    if (!baud || baud > UART_BASE_BAUD ||
        (UART_BASE_BAUD % baud) != 0)
        return -EINVAL;

    divisor = UART_BASE_BAUD / baud;
    if (!divisor || divisor > 0xffff)
        return -EINVAL;

    spin_lock_irqsave(&uart->lock, flags);

    if (uart->dead) {
        spin_unlock_irqrestore(&uart->lock, flags);
        return -ENODEV;
    }

    old_ier = uart->ier_shadow;

    /* Prevent interrupt generation while DLAB changes register meanings. */
    uart_write_reg(uart, UART_IER, 0x00);

    uart_write_reg(uart, UART_LCR, UART_LCR_DLAB);
    uart_write_reg(uart, UART_DLL, divisor & 0xff);
    uart_write_reg(uart, UART_DLM, (divisor >> 8) & 0xff);

    /* This driver currently supports 8N1 only. */
    uart_write_reg(uart, UART_LCR, UART_LCR_8N1);

    /* Restore the interrupt sources that were enabled before reprogramming. */
    uart_write_reg(uart, UART_IER, old_ier);
    uart->baud_rate = baud;

    spin_unlock_irqrestore(&uart->lock, flags);

    return 0;
}

static long yssh_uart_ioctl(struct file *file,
                            unsigned int cmd, unsigned long arg)
{
    struct yssh_uart *uart = file->private_data;
    void __user *argp = (void __user *)arg;
    unsigned long flags;

    switch (cmd) {
    case YSSH_UART_SET_BAUD:
    {
        __u32 baud;

        if (copy_from_user(&baud, argp, sizeof(baud)))
            return -EFAULT;

        return yssh_uart_set_baud(uart, baud);
    }

    case YSSH_UART_GET_BAUD:
    {
        __u32 baud;

        spin_lock_irqsave(&uart->lock, flags);
        if (uart->dead) {
            spin_unlock_irqrestore(&uart->lock, flags);
            return -ENODEV;
        }
        baud = uart->baud_rate;
        spin_unlock_irqrestore(&uart->lock, flags);

        if (copy_to_user(argp, &baud, sizeof(baud)))
            return -EFAULT;

        return 0;
    }

    case YSSH_UART_GET_STATUS:
    {
        struct yssh_uart_status status = { 0 };

        spin_lock_irqsave(&uart->lock, flags);
        status.baud_rate = uart->baud_rate;
        status.rx_overruns = uart->rx_overruns;
        status.line_errors = uart->line_errors;
        status.rx_pending = uart->rx_count;
        status.tx_pending = uart->tx_count;
        if (uart->dead)
            status.flags |= YSSH_UART_STATUS_DEAD;
        spin_unlock_irqrestore(&uart->lock, flags);

        if (copy_to_user(argp, &status, sizeof(status)))
            return -EFAULT;

        return 0;
    }

    case YSSH_UART_FLUSH_RX:
        spin_lock_irqsave(&uart->lock, flags);
        if (uart->dead) {
            spin_unlock_irqrestore(&uart->lock, flags);
            return -ENODEV;
        }

        /* Discard the software RX queue. */
        uart->rx_head = 0;
        uart->rx_tail = 0;
        uart->rx_count = 0;

        /* Also clear the hardware RX FIFO. */
        uart_write_reg(uart, UART_FCR,
                       UART_FCR_ENABLE | UART_FCR_CLEAR_RX);
        spin_unlock_irqrestore(&uart->lock, flags);
        return 0;

    case YSSH_UART_FLUSH_TX:
        spin_lock_irqsave(&uart->lock, flags);
        if (uart->dead) {
            spin_unlock_irqrestore(&uart->lock, flags);
            return -ENODEV;
        }

        /* Discard queued software bytes and pending hardware FIFO bytes. */
        uart->tx_head = 0;
        uart->tx_tail = 0;
        uart->tx_count = 0;
        uart_write_reg(uart, UART_FCR,
                       UART_FCR_ENABLE | UART_FCR_CLEAR_TX);
        yssh_set_ier_locked(uart,
                            uart->ier_shadow & ~UART_IER_THRI);
        spin_unlock_irqrestore(&uart->lock, flags);

        /* Writers waiting for queue space may now continue. */
        wake_up_interruptible(&uart->tx_wait);
        return 0;

    default:
        return -ENOTTY;
    }
}

/*
 * poll()/select()/epoll() support.
 *
 * Register both wait queues before inspecting the ring-buffer state.
 * This ordering prevents a wakeup from being missed between checking
 * the buffer and going to sleep.
 */
static __poll_t yssh_uart_poll(struct file *file, poll_table *wait)
{
    struct yssh_uart *uart = file->private_data;
    __poll_t mask = 0;
    unsigned long flags;

    poll_wait(file, &uart->rx_wait, wait);
    poll_wait(file, &uart->tx_wait, wait);

    spin_lock_irqsave(&uart->lock, flags);

    if (uart->rx_count)
        mask |= EPOLLIN | EPOLLRDNORM;

    /*
     * A write is ready when at least one byte can be queued.
     * The write path may still return -EAGAIN if another writer
     * fills the queue before that process calls write().
     */
    if (!READ_ONCE(uart->dead) && uart->tx_count < UART_BUF_SIZE)
        mask |= EPOLLOUT | EPOLLWRNORM;

    if (READ_ONCE(uart->dead))
        mask |= EPOLLHUP | EPOLLERR;

    spin_unlock_irqrestore(&uart->lock, flags);

    return mask;
}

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

static int yssh_uart_probe(struct pnp_dev *pdev,
                           const struct pnp_device_id *id)
{
    struct yssh_uart *uart;
    struct resource *region;
    resource_size_t base, size;
    int ret;

    if (!pnp_port_valid(pdev, 0) || !pnp_irq_valid(pdev, 0)) {
        dev_err(&pdev->dev, "Missing PnP I/O or IRQ resource\n");
        return -ENODEV;
    }

    base = pnp_port_start(pdev, 0);
    size = pnp_port_len(pdev, 0);

    uart = kzalloc(sizeof(*uart), GFP_KERNEL);
    if (!uart)
        return -ENOMEM;

    uart->iobase = base;
    uart->iosize = size;
    uart->irq = pnp_irq(pdev, 0);
    uart->baud_rate = UART_BAUD_RATE;
    uart->pdev = pdev;

    spin_lock_init(&uart->lock);
    init_waitqueue_head(&uart->rx_wait);
    init_waitqueue_head(&uart->tx_wait);
    mutex_init(&uart->read_mutex);
    mutex_init(&uart->write_mutex);

    region = request_region(uart->iobase, uart->iosize, DRIVER_NAME);
    if (!region) {
        dev_err(&pdev->dev, "I/O region 0x%llx-0x%llx is busy\n",
                (unsigned long long)base,
                (unsigned long long)(base + size - 1));
        ret = -EBUSY;
        goto err_free;
    }

    /*
     * Configure with IER=0 before registering the ISR. Never enable
     * UART interrupt sources before request_irq() succeeds.
     */
    yssh_uart_hw_init(uart);

    ret = request_irq(uart->irq, yssh_uart_isr, 0,
                      DRIVER_NAME, uart);
    if (ret) {
        dev_err(&pdev->dev, "request_irq(%d) failed: %d\n",
                uart->irq, ret);
        goto err_region;
    }

    yssh_uart_enable_rx_irqs(uart);

    ret = alloc_chrdev_region(&uart->devt, 0, 1, DEVICE_NAME);
    if (ret)
        goto err_irq;

    cdev_init(&uart->cdev, &yssh_uart_fops);
    uart->cdev.owner = THIS_MODULE;

    ret = cdev_add(&uart->cdev, uart->devt, 1);
    if (ret)
        goto err_chrdev;

    uart->class = class_create(DRIVER_NAME);
    if (IS_ERR(uart->class)) {
        ret = PTR_ERR(uart->class);
        goto err_cdev;
    }

    uart->chardev = device_create(uart->class, &pdev->dev,
                                  uart->devt, uart, DEVICE_NAME);
    if (IS_ERR(uart->chardev)) {
        ret = PTR_ERR(uart->chardev);
        goto err_class;
    }

    pnp_set_drvdata(pdev, uart);

    dev_info(&pdev->dev,
             "Bound: I/O=0x%llx size=%llu IRQ=%d, 9600 8N1\n",
             (unsigned long long)uart->iobase,
             (unsigned long long)uart->iosize,
             uart->irq);
    dev_info(&pdev->dev, "Interrupt-driven device: /dev/%s\n",
             DEVICE_NAME);
    return 0;

err_class:
    class_destroy(uart->class);
err_cdev:
    cdev_del(&uart->cdev);
err_chrdev:
    unregister_chrdev_region(uart->devt, 1);
err_irq:
    /* Stop UART interrupt generation before releasing the IRQ. */
    uart_write_reg(uart, UART_IER, 0);
    free_irq(uart->irq, uart);
err_region:
    release_region(uart->iobase, uart->iosize);
err_free:
    kfree(uart);
    return ret;
}

static void yssh_uart_remove(struct pnp_dev *pdev)
{
    struct yssh_uart *uart = pnp_get_drvdata(pdev);
    unsigned long flags;

    if (!uart)
        return;

    /*
     * IMPORTANT: userspace must close /dev/yssh_uart before unbinding.
     * This first version does not retain the object for open file handles.
     */
    WRITE_ONCE(uart->dead, true);
    wake_up_interruptible_all(&uart->rx_wait);
    wake_up_interruptible_all(&uart->tx_wait);

    spin_lock_irqsave(&uart->lock, flags);
    yssh_set_ier_locked(uart, 0);
    spin_unlock_irqrestore(&uart->lock, flags);

    free_irq(uart->irq, uart);

    device_destroy(uart->class, uart->devt);
    class_destroy(uart->class);
    cdev_del(&uart->cdev);
    unregister_chrdev_region(uart->devt, 1);

    release_region(uart->iobase, uart->iosize);
    pnp_set_drvdata(pdev, NULL);

    dev_info(&pdev->dev, "UART IRQ and I/O resources released\n");
    kfree(uart);
}

static struct pnp_driver yssh_uart_driver = {
    .name     = DRIVER_NAME,
    .id_table = yssh_uart_ids,
    .flags    = 0,
    .probe    = yssh_uart_probe,
    .remove   = yssh_uart_remove,
};

static int __init yssh_uart_init(void)
{
    return pnp_register_driver(&yssh_uart_driver);
}

static void __exit yssh_uart_exit(void)
{
    pnp_unregister_driver(&yssh_uart_driver);
}

module_init(yssh_uart_init);
module_exit(yssh_uart_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("yssh");
MODULE_DESCRIPTION("Interrupt-driven PnP 16550A UART driver with ioctl configuration");
MODULE_VERSION("1.2");
