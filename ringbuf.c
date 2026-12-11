// SPDX-License-Identifier: GPL-2.0
/*
 * ringbuf: a character device backed by a kernel FIFO (ring buffer).
 *
 *  - write() appends bytes, blocking while the buffer is full
 *  - read() removes bytes, blocking while the buffer is empty
 *  - O_NONBLOCK returns -EAGAIN instead of blocking
 *  - poll()/select()/epoll report readable and writable states
 *  - ioctl() clears the buffer and reports its fill level and size
 *
 * Load with:  insmod ringbuf.ko buf_size=4096
 */
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/kfifo.h>
#include <linux/log2.h>
#include <linux/minmax.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/uaccess.h>
#include <linux/version.h>
#include <linux/wait.h>

#include "ringbuf_ioctl.h"

#define DEVICE_NAME "ringbuf"

static unsigned int buf_size = 4096;
module_param(buf_size, uint, 0444);
MODULE_PARM_DESC(buf_size, "Buffer size in bytes, rounded up to a power of two (64 to 1 MiB)");

struct ringbuf_dev {
	struct kfifo fifo;
	struct mutex lock;		/* protects fifo */
	wait_queue_head_t readq;	/* readers wait here while empty */
	wait_queue_head_t writeq;	/* writers wait here while full */
	struct cdev cdev;
};

static struct ringbuf_dev rb;
static dev_t rb_devt;
static struct class *rb_class;

static int rb_open(struct inode *inode, struct file *filp)
{
	return nonseekable_open(inode, filp);
}

static ssize_t rb_read(struct file *filp, char __user *ubuf, size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	if (mutex_lock_interruptible(&rb.lock))
		return -ERESTARTSYS;

	while (kfifo_is_empty(&rb.fifo)) {
		mutex_unlock(&rb.lock);
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(rb.readq, !kfifo_is_empty(&rb.fifo)))
			return -ERESTARTSYS;	/* interrupted by a signal */
		if (mutex_lock_interruptible(&rb.lock))
			return -ERESTARTSYS;
	}

	ret = kfifo_to_user(&rb.fifo, ubuf, count, &copied);
	mutex_unlock(&rb.lock);
	if (ret)
		return ret;

	wake_up_interruptible(&rb.writeq);	/* space is now free */
	return copied;
}

static ssize_t rb_write(struct file *filp, const char __user *ubuf, size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	if (mutex_lock_interruptible(&rb.lock))
		return -ERESTARTSYS;

	while (kfifo_is_full(&rb.fifo)) {
		mutex_unlock(&rb.lock);
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(rb.writeq, !kfifo_is_full(&rb.fifo)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&rb.lock))
			return -ERESTARTSYS;
	}

	/* Partial writes are allowed: copy what fits, like a pipe. */
	ret = kfifo_from_user(&rb.fifo, ubuf, count, &copied);
	mutex_unlock(&rb.lock);
	if (ret)
		return ret;

	wake_up_interruptible(&rb.readq);	/* data is now available */
	return copied;
}

static __poll_t rb_poll(struct file *filp, poll_table *wait)
{
	__poll_t mask = 0;

	poll_wait(filp, &rb.readq, wait);
	poll_wait(filp, &rb.writeq, wait);

	mutex_lock(&rb.lock);
	if (!kfifo_is_empty(&rb.fifo))
		mask |= EPOLLIN | EPOLLRDNORM;
	if (!kfifo_is_full(&rb.fifo))
		mask |= EPOLLOUT | EPOLLWRNORM;
	mutex_unlock(&rb.lock);

	return mask;
}

static long rb_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	unsigned int val;

	switch (cmd) {
	case RINGBUF_IOC_CLEAR:
		mutex_lock(&rb.lock);
		kfifo_reset(&rb.fifo);
		mutex_unlock(&rb.lock);
		wake_up_interruptible(&rb.writeq);
		return 0;
	case RINGBUF_IOC_GET_COUNT:
		mutex_lock(&rb.lock);
		val = kfifo_len(&rb.fifo);
		mutex_unlock(&rb.lock);
		return put_user(val, (unsigned int __user *)arg);
	case RINGBUF_IOC_GET_SIZE:
		val = kfifo_size(&rb.fifo);
		return put_user(val, (unsigned int __user *)arg);
	default:
		return -ENOTTY;
	}
}

static const struct file_operations rb_fops = {
	.owner		= THIS_MODULE,
	.open		= rb_open,
	.read		= rb_read,
	.write		= rb_write,
	.poll		= rb_poll,
	.unlocked_ioctl	= rb_ioctl,
	.compat_ioctl	= compat_ptr_ioctl,
};

static int __init rb_init(void)
{
	struct device *dev;
	int ret;

	buf_size = roundup_pow_of_two(clamp(buf_size, 64U, 1U << 20));
	ret = kfifo_alloc(&rb.fifo, buf_size, GFP_KERNEL);
	if (ret)
		return ret;

	mutex_init(&rb.lock);
	init_waitqueue_head(&rb.readq);
	init_waitqueue_head(&rb.writeq);

	ret = alloc_chrdev_region(&rb_devt, 0, 1, DEVICE_NAME);
	if (ret)
		goto err_fifo;

	cdev_init(&rb.cdev, &rb_fops);
	rb.cdev.owner = THIS_MODULE;
	ret = cdev_add(&rb.cdev, rb_devt, 1);
	if (ret)
		goto err_region;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	rb_class = class_create(DEVICE_NAME);
#else
	rb_class = class_create(THIS_MODULE, DEVICE_NAME);
#endif
	if (IS_ERR(rb_class)) {
		ret = PTR_ERR(rb_class);
		goto err_cdev;
	}

	dev = device_create(rb_class, NULL, rb_devt, NULL, DEVICE_NAME);
	if (IS_ERR(dev)) {
		ret = PTR_ERR(dev);
		goto err_class;
	}

	pr_info("ringbuf: /dev/%s ready, major %d, %u-byte buffer\n",
		DEVICE_NAME, MAJOR(rb_devt), buf_size);
	return 0;

err_class:
	class_destroy(rb_class);
err_cdev:
	cdev_del(&rb.cdev);
err_region:
	unregister_chrdev_region(rb_devt, 1);
err_fifo:
	kfifo_free(&rb.fifo);
	return ret;
}

static void __exit rb_exit(void)
{
	device_destroy(rb_class, rb_devt);
	class_destroy(rb_class);
	cdev_del(&rb.cdev);
	unregister_chrdev_region(rb_devt, 1);
	kfifo_free(&rb.fifo);
	pr_info("ringbuf: unloaded\n");
}

module_init(rb_init);
module_exit(rb_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Venkata Sai Sruthi Chebrolu");
MODULE_DESCRIPTION("Character device backed by a blocking ring buffer");
MODULE_VERSION("1.0");
