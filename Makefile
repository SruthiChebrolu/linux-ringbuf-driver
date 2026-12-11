# Kernel module plus a user-space test program.
obj-m := ringbuf.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all: module test

module:
	$(MAKE) -C $(KDIR) M=$(PWD) modules

test: tests/test_ringbuf

tests/test_ringbuf: tests/test_ringbuf.c ringbuf_ioctl.h
	$(CC) -Wall -Wextra -Werror -O2 -pthread -o $@ $<

load:
	sudo insmod ringbuf.ko buf_size=1024
	sudo chmod 666 /dev/ringbuf

unload:
	sudo rmmod ringbuf

check: all load
	./tests/test_ringbuf; status=$$?; sudo rmmod ringbuf; exit $$status

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f tests/test_ringbuf

.PHONY: all module test load unload check clean
