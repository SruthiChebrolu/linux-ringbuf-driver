// User-space tests for /dev/ringbuf. Run after loading the module:
//   sudo insmod ringbuf.ko buf_size=1024 && sudo chmod 666 /dev/ringbuf
//   ./tests/test_ringbuf
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "../ringbuf_ioctl.h"

#define DEV "/dev/ringbuf"

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { printf("  FAIL %s:%d: %s (errno=%d %s)\n", __FILE__, __LINE__, #cond, errno, strerror(errno)); failures++; } \
} while (0)

static unsigned int count_of(int fd)
{
	unsigned int n = 0;
	CHECK(ioctl(fd, RINGBUF_IOC_GET_COUNT, &n) == 0);
	return n;
}

static void test_write_then_read(int fd)
{
	char out[16] = {0};
	CHECK(ioctl(fd, RINGBUF_IOC_CLEAR) == 0);
	CHECK(write(fd, "telematics", 10) == 10);
	CHECK(count_of(fd) == 10);
	CHECK(read(fd, out, 4) == 4 && memcmp(out, "tele", 4) == 0);   /* FIFO order */
	CHECK(read(fd, out, sizeof out) == 6 && memcmp(out, "matics", 6) == 0);
	CHECK(count_of(fd) == 0);
}

static void test_nonblocking_empty_and_full(int fd, unsigned int size)
{
	int nfd = open(DEV, O_RDWR | O_NONBLOCK);
	char *big = malloc(size + 100);
	char c;

	CHECK(nfd >= 0);
	memset(big, 'x', size + 100);
	CHECK(ioctl(fd, RINGBUF_IOC_CLEAR) == 0);

	errno = 0;
	CHECK(read(nfd, &c, 1) == -1 && errno == EAGAIN);              /* empty */
	CHECK(write(nfd, big, size + 100) == (ssize_t)size);           /* partial write fills it */
	errno = 0;
	CHECK(write(nfd, big, 1) == -1 && errno == EAGAIN);            /* full */
	CHECK(count_of(fd) == size);

	free(big);
	close(nfd);
	ioctl(fd, RINGBUF_IOC_CLEAR);
}

static void test_poll_flags(int fd)
{
	struct pollfd p = { .fd = fd, .events = POLLIN | POLLOUT };
	ioctl(fd, RINGBUF_IOC_CLEAR);
	CHECK(poll(&p, 1, 0) == 1 && !(p.revents & POLLIN) && (p.revents & POLLOUT));
	CHECK(write(fd, "a", 1) == 1);
	CHECK(poll(&p, 1, 0) == 1 && (p.revents & POLLIN));
	ioctl(fd, RINGBUF_IOC_CLEAR);
}

static void *delayed_writer(void *arg)
{
	struct timespec ts = { 0, 200 * 1000 * 1000 };
	int fd = open(DEV, O_WRONLY);
	(void)arg;
	nanosleep(&ts, NULL);
	if (write(fd, "wake", 4) != 4)
		perror("delayed write");
	close(fd);
	return NULL;
}

static void test_blocking_read_wakes_up(int fd)
{
	pthread_t t;
	char out[8] = {0};
	struct timespec start, end;
	double waited;

	ioctl(fd, RINGBUF_IOC_CLEAR);
	clock_gettime(CLOCK_MONOTONIC, &start);
	pthread_create(&t, NULL, delayed_writer, NULL);
	CHECK(read(fd, out, sizeof out) == 4);                         /* blocks until the writer runs */
	clock_gettime(CLOCK_MONOTONIC, &end);
	pthread_join(t, NULL);

	waited = (end.tv_sec - start.tv_sec) + (end.tv_nsec - start.tv_nsec) / 1e9;
	CHECK(memcmp(out, "wake", 4) == 0);
	CHECK(waited >= 0.15);                                         /* it really blocked */
}

static void test_unknown_ioctl(int fd)
{
	errno = 0;
	CHECK(ioctl(fd, _IO(RINGBUF_IOC_MAGIC, 99)) == -1 && errno == ENOTTY);
}

int main(void)
{
	unsigned int size = 0;
	int fd = open(DEV, O_RDWR);

	if (fd < 0) {
		perror("open " DEV " (is the module loaded?)");
		return 2;
	}
	CHECK(ioctl(fd, RINGBUF_IOC_GET_SIZE, &size) == 0 && size >= 64);
	printf("buffer size: %u bytes\n", size);

	struct { const char *name; int before; } t;
#define RUN(fn, ...) do { t.name = #fn; t.before = failures; fn(__VA_ARGS__); \
	printf("%s %s\n", failures == t.before ? "PASS" : "FAIL", t.name); } while (0)

	RUN(test_write_then_read, fd);
	RUN(test_nonblocking_empty_and_full, fd, size);
	RUN(test_poll_flags, fd);
	RUN(test_blocking_read_wakes_up, fd);
	RUN(test_unknown_ioctl, fd);

	close(fd);
	printf("\n%d failed checks\n", failures);
	return failures ? 1 : 0;
}
