# Linux Ring Buffer Character Device Driver

![CI](https://github.com/SruthiChebrolu/linux-ringbuf-driver/actions/workflows/ci.yml/badge.svg)
![C](https://img.shields.io/badge/language-C-A8B9CC)
![Linux kernel](https://img.shields.io/badge/Linux-kernel%20module-FCC624)

A loadable Linux kernel module that creates `/dev/ringbuf`, a character device backed by a kernel ring buffer (`kfifo`). Processes write bytes in and read them out in FIFO order, with the same blocking, non-blocking and `poll` behavior as a pipe, plus `ioctl` controls.

## What it demonstrates

- **Character device setup:** `alloc_chrdev_region`, `cdev`, a device class and `device_create`, so udev creates `/dev/ringbuf` automatically.
- **Concurrency:** a mutex protects the buffer, and two wait queues put readers to sleep while it's empty and writers to sleep while it's full.
- **Blocking and non-blocking I/O:** `O_NONBLOCK` returns `-EAGAIN` instead of sleeping, and signals interrupt a blocked caller (`-ERESTARTSYS`).
- **`poll`, `select` and `epoll`:** each reports whether the device is readable or writable.
- **`ioctl`:** clear the buffer, get the fill level, get the capacity. Unknown commands return `-ENOTTY`, and 32-bit callers are supported through `compat_ioctl`.
- **Safe user-space copies:** `kfifo_to_user` and `kfifo_from_user`, with partial writes like a pipe.
- **Clean error unwinding:** `goto`-based cleanup in `init` and full teardown in `exit`.
- **Module parameter:** `buf_size`, rounded up to a power of two between 64 bytes and 1 MiB.
- **Kernel compatibility:** handles the `class_create()` change in Linux 6.4.

## Build and test

```bash
sudo apt-get install -y linux-headers-$(uname -r) build-essential
make                 # builds ringbuf.ko and tests/test_ringbuf
make check           # insmod, run the tests, rmmod
```

Or step by step:

```bash
sudo insmod ringbuf.ko buf_size=1024
sudo chmod 666 /dev/ringbuf
echo "hello" > /dev/ringbuf
cat /dev/ringbuf        # prints hello, then waits for more data (Ctrl+C to stop)
./tests/test_ringbuf
sudo rmmod ringbuf
dmesg | tail
```

## Tests

`tests/test_ringbuf.c` exercises the loaded driver from user space:

| Test | Checks |
|---|---|
| write then read | FIFO order, partial reads, `GET_COUNT` |
| non-blocking empty and full | `-EAGAIN` on empty read and full write; a partial write fills the buffer exactly |
| poll flags | `POLLOUT` when empty; `POLLIN` once data is written |
| blocking read wakes up | a reader sleeps until another thread writes 200 ms later |
| unknown ioctl | returns `-ENOTTY` |

GitHub Actions builds the module against the runner's kernel, loads it, runs these tests, unloads it, and checks kernel coding style with `checkpatch.pl`.

## Next steps

- Support multiple devices (minor numbers), each with its own buffer
- Add a sysfs attribute for read and write statistics
- Add a variant for a Raspberry Pi GPIO or SPI peripheral, using a device tree overlay

## License

GPL-2.0 for the kernel module (required for kernel modules); MIT for the tests.

## Author

Venkata Sai Sruthi Chebrolu · [Portfolio](https://sruthichebrolu.github.io) · [LinkedIn](https://www.linkedin.com/in/venkata10)
