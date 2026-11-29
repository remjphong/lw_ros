CC ?= cc
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Werror -Wpedantic

.PHONY: test
test:
	@set -eu; \
	build=$$(mktemp -d); \
	trap 'rm -rf "$$build"' EXIT; \
	$(CC) $(CPPFLAGS) $(CFLAGS) -I../include ../rtos.c host.c $(LDFLAGS) -o "$$build/host"; \
	timeout 10s "$$build/host"; \
	timeout 10s "$$build/host" stack-fault
