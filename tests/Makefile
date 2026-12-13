# Testes automaticos (issue #17). Veja tests/README.md.
#
# A VM roda so o BusyBox, sem libc, entao os binarios sao ligados estaticamente.
# O macOS nao aceita -static nem tem os headers de pty/mount do Linux: compile
# num Linux x86_64 (ou com CC=x86_64-linux-gnu-gcc).

BINS := vault_fulltest vault_readtest vault_stresstest
HDR := ../common/vault_protocol.h

CFLAGS ?= -O2
CFLAGS += -std=gnu11 -Wall -Wextra -I../common

ifeq ($(shell uname -s),Linux)
LDFLAGS += -static
endif

.PHONY: all clean

all: $(BINS)

vault_stresstest: vault_stresstest.c $(HDR)
	$(CC) $(CFLAGS) -pthread -o $@ $< $(LDFLAGS) -pthread

%: %.c $(HDR)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f $(BINS)
