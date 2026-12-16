# Firmware on Nordic's SoftDevice S132 (workspace docs/adr/0011-nordic-softdevice-and-secure-dfu.md).
# The nRF5 SDK comes from ../scripts/fetch-nrf5-sdk.sh and is used unchanged.
# The firmware on urf_lib and its bootloader are gone with Phase 2 of
# workspace plans/NORDIC_BLE_STACK.md; the image is named uECG5_sd so that
# nothing built for the old bootloader's layout can be mistaken for it.
PROJECT_NAME     := uECG5_sd
TARGETS          := uECG5_sd
OUTPUT_DIRECTORY := build

SDK_ROOT := ../nrf5_sdk
PROJ_DIR := .
GNU_INSTALL_ROOT :=

$(OUTPUT_DIRECTORY)/uECG5_sd.out: \
  LINKER_SCRIPT  := uECG_sd.ld

SRC_FILES += \
  $(PROJ_DIR)/main.c \
  $(PROJ_DIR)/mcp3911.c \
  $(PROJ_DIR)/leds.c \
  $(PROJ_DIR)/ui.c \
  $(PROJ_DIR)/bmi160.c \
  $(PROJ_DIR)/lsm6ds3.c \
  $(PROJ_DIR)/fft_opt.c \
  $(PROJ_DIR)/board_config.c \
  $(PROJ_DIR)/data_packing.c \
  $(PROJ_DIR)/device_settings.c \
  $(PROJ_DIR)/ecg_long.c \
  $(PROJ_DIR)/ecg_stream.c \
  $(PROJ_DIR)/settings_store.c \
  $(PROJ_DIR)/r_detector.c \
  $(PROJ_DIR)/ecg_processor.c \
  $(PROJ_DIR)/imu_processor.c \
  $(PROJ_DIR)/radio_functions.c \
  $(PROJ_DIR)/spim_functions.c \
  $(PROJ_DIR)/ble_link.c \
  $(PROJ_DIR)/../urf_lib/urf_timer.c \
  $(SDK_ROOT)/modules/nrfx/mdk/gcc_startup_nrf52.S \
  $(SDK_ROOT)/modules/nrfx/mdk/system_nrf52.c \
  $(SDK_ROOT)/components/softdevice/common/nrf_sdh.c \
  $(SDK_ROOT)/components/softdevice/common/nrf_sdh_ble.c \
  $(SDK_ROOT)/components/softdevice/common/nrf_sdh_soc.c \
  $(SDK_ROOT)/components/libraries/experimental_section_vars/nrf_section_iter.c \
  $(SDK_ROOT)/components/libraries/util/app_error.c \
  $(SDK_ROOT)/components/libraries/util/app_error_weak.c \
  $(SDK_ROOT)/components/libraries/util/app_util_platform.c \
  $(SDK_ROOT)/components/libraries/pwr_mgmt/nrf_pwr_mgmt.c \
  $(SDK_ROOT)/components/libraries/atomic/nrf_atomic.c \
  $(SDK_ROOT)/components/libraries/bootloader/dfu/nrf_dfu_svci.c \
  $(SDK_ROOT)/components/ble/common/ble_srv_common.c \
  $(SDK_ROOT)/components/ble/ble_services/ble_dfu/ble_dfu.c \
  $(SDK_ROOT)/components/ble/ble_services/ble_dfu/ble_dfu_unbonded.c \

INC_FOLDERS += \
  $(PROJ_DIR) \
  $(PROJ_DIR)/sd \
  $(PROJ_DIR)/../urf_lib \
  $(SDK_ROOT)/components \
  $(SDK_ROOT)/components/softdevice/s132/headers \
  $(SDK_ROOT)/components/softdevice/s132/headers/nrf52 \
  $(SDK_ROOT)/components/softdevice/common \
  $(SDK_ROOT)/components/libraries/util \
  $(SDK_ROOT)/components/libraries/pwr_mgmt \
  $(SDK_ROOT)/components/libraries/mutex \
  $(SDK_ROOT)/components/libraries/atomic \
  $(SDK_ROOT)/components/libraries/svc \
  $(SDK_ROOT)/components/libraries/bootloader \
  $(SDK_ROOT)/components/libraries/bootloader/dfu \
  $(SDK_ROOT)/components/libraries/bootloader/ble_dfu \
  $(SDK_ROOT)/components/ble/common \
  $(SDK_ROOT)/components/ble/peer_manager \
  $(SDK_ROOT)/components/libraries/fds \
  $(SDK_ROOT)/components/libraries/fstorage \
  $(SDK_ROOT)/components/ble/ble_services/ble_dfu \
  $(SDK_ROOT)/components/libraries/experimental_section_vars \
  $(SDK_ROOT)/components/libraries/log \
  $(SDK_ROOT)/components/libraries/log/src \
  $(SDK_ROOT)/components/libraries/strerror \
  $(SDK_ROOT)/components/toolchain/cmsis/include \
  $(SDK_ROOT)/modules/nrfx \
  $(SDK_ROOT)/modules/nrfx/hal \
  $(SDK_ROOT)/modules/nrfx/mdk \
  $(SDK_ROOT)/integration/nrfx \

LIB_FILES += -lc -lnosys -lm

OPT = -Os -g3
#firmware build id, reported in the settings status (device_settings.h)
FW_BUILD_ID ?= 0
CFLAGS += -DFW_BUILD_ID=0x$(FW_BUILD_ID)u
COMMON_DEFS = -DNRF52 -DNRF52832_XXAA -DNRF52_PAN_74 -DS132 -DSOFTDEVICE_PRESENT \
  -DNRF_SD_BLE_API_VERSION=7 -DFLOAT_ABI_HARD -DCONFIG_GPIO_AS_PINRESET
CFLAGS += $(OPT) $(COMMON_DEFS)
CFLAGS += -mcpu=cortex-m4 -mthumb -mabi=aapcs -mfloat-abi=hard -mfpu=fpv4-sp-d16
CFLAGS += -Wall
# GCC 14 reads the SDK's UICR access (BOOTLOADER_ADDRESS in app_util.h) as an
# out-of-bounds subscript; the SDK is used unchanged (ADR 0011), so only this
# file is spared the check
$(OUTPUT_DIRECTORY)/uECG5_sd/nrf_dfu_svci.c.o: CFLAGS += -Wno-array-bounds
CFLAGS += -ffunction-sections -fdata-sections -fcommon -fno-strict-aliasing -fno-builtin -fshort-enums
ASMFLAGS += -g3 $(COMMON_DEFS)
ASMFLAGS += -mcpu=cortex-m4 -mthumb -mabi=aapcs -mfloat-abi=hard -mfpu=fpv4-sp-d16
ASMFLAGS += -D__HEAP_SIZE=2048 -D__STACK_SIZE=8192
LDFLAGS += $(OPT)
LDFLAGS += -mthumb -mabi=aapcs -L$(SDK_ROOT)/modules/nrfx/mdk -T$(LINKER_SCRIPT)
LDFLAGS += -mcpu=cortex-m4 -mfloat-abi=hard -mfpu=fpv4-sp-d16
LDFLAGS += -Wl,--gc-sections --specs=nano.specs

.PHONY: default
default: uECG5_sd

TEMPLATE_PATH := $(SDK_ROOT)/components/toolchain/gcc
include $(TEMPLATE_PATH)/Makefile.common
$(foreach target, $(TARGETS), $(call define_target, $(target)))

# Host tests of the modules without hardware access, built with the build
# machine's own compiler: `make test`.
HOST_CC ?= cc
.PHONY: test
test:
	mkdir -p $(OUTPUT_DIRECTORY)/host-tests
	$(HOST_CC) -std=c17 -Wall -Wextra -Werror -o $(OUTPUT_DIRECTORY)/host-tests/test_device_settings tests/test_device_settings.c device_settings.c
	$(OUTPUT_DIRECTORY)/host-tests/test_device_settings
	$(HOST_CC) -std=c17 -Wall -Wextra -Werror -o $(OUTPUT_DIRECTORY)/host-tests/test_ecg_long tests/test_ecg_long.c ecg_long.c
	$(OUTPUT_DIRECTORY)/host-tests/test_ecg_long
	$(HOST_CC) -std=c17 -Wall -Wextra -Werror -o $(OUTPUT_DIRECTORY)/host-tests/test_ecg_stream tests/test_ecg_stream.c ecg_stream.c ecg_long.c -lm
	$(OUTPUT_DIRECTORY)/host-tests/test_ecg_stream
