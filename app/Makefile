# Cliente CLI do cofre (issue #15).
#
# A VM roda so o BusyBox, sem libc, entao o binario e ligado estaticamente.
# O macOS nao aceita -static: la o alvo so serve para conferir os avisos.

BIN := vault_cli
SRC := vault_cli.c
HDR := ../common/vault_protocol.h ../common/vault_ioctl.h

CFLAGS ?= -O2
CFLAGS += -std=gnu11 -Wall -Wextra -I../common

ifeq ($(shell uname -s),Linux)
LDFLAGS += -static
endif

.PHONY: all clean

all: $(BIN)

$(BIN): $(SRC) $(HDR)
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LDFLAGS)

clean:
	rm -f $(BIN)
