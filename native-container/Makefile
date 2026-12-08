CC ?= cc
CFLAGS ?= -std=c17 -O2 -Wall -Wextra -Wpedantic -Werror
.PHONY: all test clean
all: nova-container
nova-container: main.c
	$(CC) $(CFLAGS) main.c -o $@
test-guest: test-guest.c
	$(CC) $(CFLAGS) -static test-guest.c -o $@
test: nova-container test-guest
	./test.sh
clean:
	rm -f nova-container test-guest
