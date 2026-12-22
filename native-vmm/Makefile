CC ?= cc
CFLAGS ?= -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror
.PHONY: all test clean
all: nova-vmm
nova-vmm: nova_vmm.c nova_vmm.h main.c
	$(CC) $(CFLAGS) nova_vmm.c main.c -o $@
test: nova-vmm-test
	./nova-vmm-test
nova-vmm-test: nova_vmm.c nova_vmm.h test.c
	$(CC) $(CFLAGS) nova_vmm.c test.c -o $@
clean:
	rm -f nova-vmm-test nova-vmm
