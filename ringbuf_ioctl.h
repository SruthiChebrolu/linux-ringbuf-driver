/* SPDX-License-Identifier: GPL-2.0 OR MIT */
/* ioctl interface shared by the ringbuf kernel module and user space. */
#ifndef RINGBUF_IOCTL_H
#define RINGBUF_IOCTL_H

#include <linux/ioctl.h>

#define RINGBUF_IOC_MAGIC 'r'

/* Discard all buffered bytes. */
#define RINGBUF_IOC_CLEAR     _IO(RINGBUF_IOC_MAGIC, 0)
/* Number of bytes currently buffered. */
#define RINGBUF_IOC_GET_COUNT _IOR(RINGBUF_IOC_MAGIC, 1, unsigned int)
/* Total buffer capacity in bytes. */
#define RINGBUF_IOC_GET_SIZE  _IOR(RINGBUF_IOC_MAGIC, 2, unsigned int)

#endif /* RINGBUF_IOCTL_H */
