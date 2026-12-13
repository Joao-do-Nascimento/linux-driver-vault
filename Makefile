.PHONY: build clean driver_build driver_clean driver_build_run driver_build_run_usb fw_build fw_upload app_build app_clean tests_build tests_clean

# --- Tudo de uma vez ---
build: driver_build app_build fw_build

clean: driver_clean app_clean tests_clean

# --- Driver (Kernel Module) ---
driver_build:
	$(MAKE) -C driver all

driver_clean:
	$(MAKE) -C driver clean

driver_build_run: driver_build
	cd vm && ./run.sh

driver_build_run_usb: driver_build
	cd vm && ./run.sh --usb

# --- Firmware (ESP32) ---
fw_build:
	cd firmware && pio run

fw_upload:
	pio run -d firmware -t upload

# --- Aplicacao (CLI em user-space) ---
# O binario fica em app/vault_cli e aparece na VM pela pasta compartilhada (9p).
app_build:
	$(MAKE) -C app all

app_clean:
	$(MAKE) -C app clean

# --- Testes (roteiro em tests/README.md) ---
# Compila os testes; rode-os dentro da VM com: sh /mnt/driver-vault/tests/run.sh
tests_build:
	$(MAKE) -C tests all

tests_clean:
	$(MAKE) -C tests clean
