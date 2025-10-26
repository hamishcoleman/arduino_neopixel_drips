
SKETCH := $(notdir $(PWD)).ino
CORE := arduino:avr@1.8.6
FQBN ?= arduino:avr:pro
PORT ?= /dev/ttyUSB0

# DEPS += Adafruit_NeoPixel.h

# Ensure we start with a known config
ARDUINO_CONFIG_FILE ?= arduino-cli.yaml
export ARDUINO_CONFIG_FILE

CLEAN_FILES += $(SKETCH).ino.eep
CLEAN_FILES += $(SKETCH).ino.elf
CLEAN_FILES += $(SKETCH).ino.hex
CLEAN_FILES += $(SKETCH).ino.with_bootloader.bin
CLEAN_FILES += $(SKETCH).ino.with_bootloader.hex

all: $(SKETCH).elf

.PHONY: build-deps
build-deps:
	sudo apt-get -y install \
                curl \

# I dont want to use curl|sh, but until there is a debian package, this is
# their documented install method...

ARDUINO_URL := https://raw.githubusercontent.com/arduino/arduino-cli/master/install.sh
bin/arduino-cli: /usr/bin/curl
	@echo 'NOTE: Ignore the warning about PATH'
	mkdir -p bin
	curl -fsSL $(ARDUINO_URL) | BINDIR=bin sh
REALCLEAN_FILES += bin/arduino-cli

.PHONY: hack_install_core
hack_install_core:
	bin/arduino-cli core install $(CORE)

.PHONY: upload
upload: $(SKETCH)
	bin/arduino-cli compile --fqbn $(FQBN) --port $(PORT) --upload

.PHONY: upload_monitor
upload_monitor: upload
	picocom --quiet -b 115200 $(PORT)

$(SKETCH).elf: $(SKETCH) $(DEPS)
	bin/arduino-cli compile --fqbn $(FQBN) --output-dir .

.PHONY: clean
clean:
	rm -f $(CLEAN_FILES)

.PHONY: realclean
realclean: clean
	rm -f $(REALCLEAN_FILES)
