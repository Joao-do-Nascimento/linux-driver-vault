.PHONY: driver_build driver_clean driver_build_run driver_build_run_usb fw_build fw_upload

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
