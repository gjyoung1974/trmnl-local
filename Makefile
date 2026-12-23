# trmnl-term: a TRMNL OG (ESP32-C3, 7.5" e-paper) that shows a text page it
# fetches from a server on the local network.
# Built with ESP-IDF, driven by make: no idf.py, no PlatformIO.
#
# Host requirements: git, make, cmake (>= 3.16), ninja, python3 (with venv, or uv).
#
#   make setup      one-time: fetch ESP-IDF, the compiler and the Python build helpers
#   make            build build/trmnl-term.bin
#   make flash      write bootloader, partition table and app over USB
#   make serve      example server: the page is the output of ./stats.sh
#   make weather PLACE=Seattle
#                   weather forecast server
#   make monitor    device log and, after Enter, the settings menu (Ctrl-] to quit);
#                   resets the device
#   make menuconfig edit sdkconfig
#   make test       host tests for the terminal emulator, forecast page and settings menu
#   make assets     regenerate the forecast screen's fonts and icons (needs Pillow)
#   make map        regenerate the map's coastlines and borders (downloads Natural Earth data)
#   make font FONT=/usr/share/consolefonts/Lat15-Terminus24x12.psf.gz
#                   switch font; the character grid follows the font size
#
# Settings can be given on the command line (make flash PORT=/dev/ttyACM1) or
# kept in local.mk, which is not checked in.

-include local.mk

IDF_VERSION   ?= v5.5.7
IDF_TARGET    := esp32c3
TOOLCHAIN     := riscv32-esp-elf
PROJECT       := trmnl-term

DEPS          ?= $(CURDIR)/.deps
IDF_PATH      ?= $(DEPS)/esp-idf
IDF_TOOLS_PATH ?= $(DEPS)/tools
VENV          ?= $(DEPS)/venv
PY            := $(VENV)/bin/python
BUILD         ?= build
PORT          ?= $(firstword $(wildcard /dev/ttyACM* /dev/ttyUSB*))
BAUD          ?= 460800
SERVE_PORT    ?= 8080
FONT          ?= /usr/share/consolefonts/Lat15-Terminus20x10.psf.gz

# x.y part of the IDF version, e.g. 5.5; names the pip constraints file.
IDF_XY        := $(shell echo $(IDF_VERSION) | sed -E 's/^v([0-9]+\.[0-9]+).*/\1/')
CONSTRAINTS   := $(IDF_TOOLS_PATH)/espidf.constraints.v$(IDF_XY).txt

# Evaluated at use, after setup has unpacked the compiler.
TOOLCHAIN_BIN  = $(firstword $(wildcard $(IDF_TOOLS_PATH)/tools/$(TOOLCHAIN)/*/$(TOOLCHAIN)/bin))
ROM_ELF_DIR    = $(firstword $(wildcard $(IDF_TOOLS_PATH)/tools/esp-rom-elfs/*/))

# The environment ESP-IDF's CMake build expects (what its export.sh would set).
IDF_ENV = IDF_PATH=$(IDF_PATH) IDF_TOOLS_PATH=$(IDF_TOOLS_PATH) \
          IDF_PYTHON_ENV_PATH=$(VENV) ESP_IDF_VERSION=$(IDF_XY) ESP_ROM_ELF_DIR=$(ROM_ELF_DIR) \
          PATH=$(TOOLCHAIN_BIN):$(VENV)/bin:$(PATH)

SETUP_STAMP := $(DEPS)/.setup-$(IDF_VERSION)

.PHONY: all build setup flash app-flash monitor menuconfig size clean distclean \
        test font assets map serve weather check-port

all: build

# ---- one-time setup -------------------------------------------------------

setup: $(SETUP_STAMP)

$(IDF_PATH)/.git:
	mkdir -p $(DEPS)
	git clone --depth 1 --branch $(IDF_VERSION) https://github.com/espressif/esp-idf.git $(IDF_PATH)

$(SETUP_STAMP): | $(IDF_PATH)/.git
	cd $(IDF_PATH) && git submodule update --init --recursive --depth 1 --jobs 8
	@# the compiler and the ROM symbol files the build reads: no openocd, gdb or other optional tools
	IDF_TOOLS_PATH=$(IDF_TOOLS_PATH) python3 $(IDF_PATH)/tools/idf_tools.py --non-interactive install $(TOOLCHAIN) esp-rom-elfs
	@# Python helpers the build runs (kconfig, esptool, partition table, component manager)
	@# a failed `python3 -m venv` (no ensurepip) leaves a broken directory behind
	$(PY) -m pip --version >/dev/null 2>&1 || python3 -m venv $(VENV) >/dev/null 2>&1 || \
	  { rm -rf $(VENV); uv venv --seed $(VENV); } || \
	  { echo "need python3-venv (apt install python3-venv) or uv"; exit 1; }
	test -f $(CONSTRAINTS) || $(PY) -c "import urllib.request,sys; urllib.request.urlretrieve(sys.argv[1], sys.argv[2])" \
	  https://dl.espressif.com/dl/esp-idf/espidf.constraints.v$(IDF_XY).txt $(CONSTRAINTS)
	$(PY) -m pip install --quiet --upgrade pip
	$(PY) -m pip install --quiet -r $(IDF_PATH)/tools/requirements/requirements.core.txt -c $(CONSTRAINTS)
	touch $@

# ---- build ----------------------------------------------------------------

$(BUILD)/build.ninja: $(SETUP_STAMP) CMakeLists.txt main/CMakeLists.txt sdkconfig.defaults partitions.csv
	$(IDF_ENV) cmake -G Ninja -S . -B $(BUILD) -DIDF_TARGET=$(IDF_TARGET) -DPYTHON=$(PY)

# Wi-Fi name, password and what to show. Not checked in.
main/config.h:
	cp main/config.example.h $@
	@echo "Created $@: set your Wi-Fi and your place in it, then run make again."; exit 1

build: $(BUILD)/build.ninja main/config.h
	$(IDF_ENV) ninja -C $(BUILD)

menuconfig size: $(BUILD)/build.ninja
	$(IDF_ENV) ninja -C $(BUILD) $@

# Regenerates main/font.c and main/font.h (both checked in) from a console font.
font:
	python3 tools/psf2c.py $(FONT) main

# ---- device ---------------------------------------------------------------

check-port:
	@test -n "$(PORT)" || { echo "no serial port found; plug the device in or pass PORT=/dev/ttyACM0"; exit 1; }

flash: build check-port
	$(IDF_ENV) ESPPORT=$(PORT) ESPBAUD=$(BAUD) ninja -C $(BUILD) flash

app-flash: build check-port
	$(IDF_ENV) ESPPORT=$(PORT) ESPBAUD=$(BAUD) ninja -C $(BUILD) app-flash

monitor: check-port
	$(IDF_ENV) $(PY) -m esp_idf_monitor --port $(PORT) --baud 115200 \
	  --toolchain-prefix $(TOOLCHAIN)- --target $(IDF_TARGET) $(BUILD)/$(PROJECT).elf

# An example server for PAGE_URL in main/config.h.
serve:
	python3 tools/server.py --port $(SERVE_PORT) ./stats.sh

# A weather forecast for PLACE (a name such as "Portland, Maine"); set it here
# or in local.mk. More options: tools/weather.py --help.
weather:
	python3 tools/weather.py --port $(SERVE_PORT) "$(PLACE)"

# Regenerates main/assets.c and main/assets.h (both checked in).
assets:
	python3 tools/mkassets.py

# Regenerates main/mapdata.c (checked in) from Natural Earth's public domain
# 1:110m data, downloaded into $(BUILD)/ne.
NE_URL   := https://raw.githubusercontent.com/nvkelso/natural-earth-vector/master/geojson
NE_FILES := ne_110m_land ne_110m_lakes ne_110m_admin_0_boundary_lines_land ne_110m_admin_1_states_provinces_lines
map:
	mkdir -p $(BUILD)/ne
	for f in $(NE_FILES); do test -s $(BUILD)/ne/$$f.geojson || curl -fsSL -o $(BUILD)/ne/$$f.geojson $(NE_URL)/$$f.geojson || exit 1; done
	python3 tools/mkmap.py $(BUILD)/ne

# ---- host tests -----------------------------------------------------------

test:
	$(MAKE) -C test CJSON=$(IDF_PATH)/components/json/cJSON

clean:
	rm -rf $(BUILD)
	$(MAKE) -C test clean

distclean: clean
	rm -rf $(CURDIR)/.deps sdkconfig sdkconfig.old
