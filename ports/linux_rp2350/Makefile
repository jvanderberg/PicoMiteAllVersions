# ports/linux_rp2350/Makefile — MMBasic for native RP2350 Linux
# (github.com/jvanderberg/rp2350-native-linux).
#
# A static ATRANS program, built with that project's musl toolchain
# (arm-atrans-linux-musleabi-gcc: Thumb-2 for ARMv7-M, soft-float). Run
# `make` where the toolchain is on PATH, or ./build.sh, which runs make in
# the board project's Docker image.
#
# Like the other desktop ports it reuses ports/host_native for the
# console, the file system and the runtime glue; what differs is the
# hardware: the shared device pin code (runtime/vm/vm_sys_pin.c) on the
# Linux drivers (drivers/linux_gpio, drivers/linux_pwm), and this board's
# pin table, in place of host_native's simulated pins; and the display:
# the board's HDMI display drawn in directly (drivers/glass_display, on
# third_party/glass) from one of its consoles, or an X window
# (drivers/x11_display, on third_party/x11), in place of host_native's
# framebuffer in memory (host_fb.c).

CROSS ?= arm-atrans-linux-musleabi-
CC := $(CROSS)gcc
STRIP := $(CROSS)strip

PORT_DIR  := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
REPO_ROOT := $(abspath $(PORT_DIR)/../..)
HOST_DIR  := $(REPO_ROOT)/ports/host_native
SIM_VM_DIR := $(REPO_ROOT)/ports/vm_sys_sim
BUILD_DIR ?= $(PORT_DIR)/build
VERSION_FILE := $(REPO_ROOT)/VERSION
MMBA_RELEASE_VERSION ?= $(shell sed -n '1p;q;' $(VERSION_FILE) 2>/dev/null)
MMBA_RELEASE_VERSION := $(strip $(MMBA_RELEASE_VERSION))
ifeq ($(MMBA_RELEASE_VERSION),)
$(error MMBA_RELEASE_VERSION is empty; set it in the environment or create $(VERSION_FILE))
endif

THIRD_PARTY_CFLAGS := -I$(REPO_ROOT)/third_party/aes \
                      -I$(REPO_ROOT)/third_party/cjson \
                      -I$(REPO_ROOT)/third_party/dr_libs \
                      -I$(REPO_ROOT)/third_party/fatfs \
                      -I$(REPO_ROOT)/third_party/hxcmod \
                      -I$(REPO_ROOT)/third_party/littlefs \
                      -I$(REPO_ROOT)/third_party/picojpeg \
                      -I$(REPO_ROOT)/third_party/regex \
                      -I$(REPO_ROOT)/third_party/upng

CFLAGS = -std=gnu11 -g -O2 -Wall -Wno-unused-variable -Wno-unused-function \
         -Wno-unused-but-set-variable -Wno-misleading-indentation \
         -Wno-missing-braces -funsigned-char \
         -ffunction-sections -fdata-sections \
         -DMMBASIC_HOST -DMMBASIC_LINUX_RP2350 -DFF_MAX_LFN_LARGE \
         -DMMBA_RELEASE_VERSION=\"$(MMBA_RELEASE_VERSION)\" \
         -include host_platform.h \
         $(THIRD_PARTY_CFLAGS) \
         -I$(PORT_DIR) -I$(HOST_DIR) -I$(REPO_ROOT)/core/mmbasic -I$(REPO_ROOT)/runtime/vm -I$(REPO_ROOT)/shared/gfx -I$(REPO_ROOT)/shared/peripheral -I$(REPO_ROOT)/shared/audio -I$(REPO_ROOT)/shared/mmbasic -I$(REPO_ROOT)/drivers/bmp_decoder -I$(REPO_ROOT)/drivers/gps -I$(REPO_ROOT)/drivers/gui_controls -I$(REPO_ROOT)/drivers/gui_touch -I$(REPO_ROOT)/drivers/i2c_bus -I$(REPO_ROOT)/drivers/onewire -I$(REPO_ROOT)/drivers/psram_heap -I$(REPO_ROOT)/drivers/serial -I$(REPO_ROOT)/drivers/spi_bus -I$(REPO_ROOT)/drivers/spi_lcd -I$(REPO_ROOT)/drivers/ssd1963 \
         -I$(REPO_ROOT)/drivers/linux_gpio -I$(REPO_ROOT)/drivers/linux_pwm -I$(REPO_ROOT)/drivers/x11_display -I$(REPO_ROOT)/drivers/glass_display -I$(REPO_ROOT) \
         -MMD -MP
LDFLAGS = -static -Wl,--gc-sections -lm -lpthread

AUDIO_SHARED_CORE_SRCS = shared/audio/Audio.c shared/audio/audio_runtime.c shared/audio/audio_stream.c

# Core MMBasic, with the REPL, EDIT and the prompt.
CORE_SRCS = core/mmbasic/MMBasic.c core/mmbasic/Commands.c core/mmbasic/Functions.c core/mmbasic/Operators.c core/mmbasic/MATHS.c core/mmbasic/Memory.c core/mmbasic/Editor.c core/mmbasic/MMBasic_Prompt.c core/mmbasic/MMBasic_Print.c core/mmbasic/MMBasic_REPL.c
CORE_SRCS += shared/gfx/gfx_box_shared.c shared/gfx/gfx_circle_shared.c shared/gfx/gfx_line_shared.c shared/gfx/gfx_pixel_shared.c shared/gfx/gfx_cls_shared.c shared/gfx/gfx_text_shared.c shared/gfx/gfx_console_shared.c
CORE_SRCS += shared/mmbasic/mm_misc_shared.c shared/mmbasic/mm_info_shared.c shared/mmbasic/mm_peek_shared.c drivers/fs_hal_stat/fs_hal_stat_helpers.c drivers/mminfo_stub/mminfo_stub.c drivers/rgb121_present_pixels/rgb121_present_pixels.c shared/mmbasic/options_ini.c core/mmbasic/OptionCommands.c
CORE_SRCS += display_state.c pin_state.c option_state.c audio_state.c
CORE_SRCS += mm_net_interrupts.c mm_net_http.c mm_net_ntp.c mm_net_telnet_rx.c mm_net_state.c
CORE_SRCS += mm_net_json_fun.c third_party/cjson/cJSON.c
CORE_SRCS += core/mmbasic/Draw.c shared/gfx/RGB121.c shared/gfx/Tilemap.c core/mmbasic/FileIO.c $(AUDIO_SHARED_CORE_SRCS) drivers/bmp_decoder/BmpDecoder.c third_party/regex/re.c third_party/regex/regex.c third_party/picojpeg/picojpeg.c
CORE_SRCS += audio_mp3_real.c third_party/hxcmod/hxcmod.c spi_lcd_mem332_stub.c display_merge_stub.c vga_ops_stub.c vga_mode_stub.c
CORE_SRCS += gfx_3d.c upng_sprite_stub.c gui_touch_stub.c gui_controls_stub.c psram_heap_stub.c hal_psram_stub.c i2c_keypad_stub.c heartbeat_stub.c
CORE_SRCS += editor_console_stub.c
CORE_SRCS += display_pixel_host.c
CORE_SRCS += shared/peripheral/pwm_cmd.c shared/peripheral/i2c_config.c shared/peripheral/uart_config.c shared/peripheral/spi_config.c drivers/i2c_bus/I2C.c

# The bytecode VM. Pins: the device code (vm_sys_pin.c), not the simulator.
BC_SRCS = runtime/vm/bc_alloc.c runtime/vm/bc_bridge.c runtime/vm/vm_host_fat.c third_party/fatfs/ff.c third_party/fatfs/ffunicode.c third_party/fatfs/ffsystem.c \
          runtime/vm/vm_sys_input.c runtime/vm/vm_sys_graphics.c runtime/vm/vm_sys_time.c runtime/vm/vm_sys_pwm.c runtime/vm/vm_sys_pin.c runtime/vm/vm_sys_file.c \
          runtime/vm/bc_source.c runtime/vm/bc_compiler_core.c runtime/vm/bc_vm.c runtime/vm/bc_runtime.c runtime/vm/bc_debug.c

# host_native's console, files and runtime glue. Not host_main.c (the
# entry is linux_main.c), host_pins_sim.c (pin_tables.c + linux_io.c),
# hal_pin_host.c or hal_pwm_host.c (the Linux drivers), host_fb.c (the
# display drivers + linux_display.c), or hal_audio_host.c / host_sim_audio.c
# (linux_audio.c over /dev/sound).
NATIVE_SRCS = host_runtime.c host_fastgfx.c host_fastgfx_resync.c host_fs_shims.c host_peripheral_stubs.c \
              host_terminal.c host_fs.c host_keyrepeat.c host_sim_slowdown.c host_sim_emit_stub.c host_time.c \
              host_keys.c host_bc_runtime_noop.c \
              host_web_stubs.c \
              hal_flash_host.c hal_time_host.c hal_random_host.c hal_storage_host.c \
              hal_filesystem_host.c hal_keyboard_host.c hal_i2c_host.c hal_vm_framebuffer_host.c

DRIVER_SRCS = drivers/linux_gpio/hal_pin_linux.c drivers/linux_pwm/hal_pwm_linux.c \
              drivers/x11_display/x11_display.c drivers/x11_display/x11_link.c \
              drivers/glass_display/glass_display.c drivers/glass_display/glass_link.c

# x11.h (the X protocol) goes only into x11_link.c, away from MMBasic's
# headers.
$(BUILD_DIR)/drivers/x11_display/x11_link.o: CFLAGS += -I$(REPO_ROOT)/third_party/x11
# Nor glass.h (the HDMI display's /dev/glass), only into glass_link.c.
$(BUILD_DIR)/drivers/glass_display/glass_link.o: CFLAGS += -I$(REPO_ROOT)/third_party/glass

PORT_SRCS = linux_main.c linux_audio.c linux_display.c linux_terminal.c linux_io.c pin_tables.c
RUNTIME_SRCS = runtime_boot.c runtime_program.c runtime_console.c runtime_console_putchar.c runtime_console_printstring.c runtime_console_adapter.c runtime_console_input_noop.c runtime_console_escdecode.c runtime_getline.c runtime_abort.c runtime_interrupt.c runtime_filesystem_defaults.c runtime_cmd_load_post_cleanup.c calendar_bare.c
HAL_GENERIC_SRCS = hal_watchdog_noop.c

SRCS = $(PORT_SRCS) $(NATIVE_SRCS) $(CORE_SRCS) $(BC_SRCS) $(DRIVER_SRCS) $(RUNTIME_SRCS) $(HAL_GENERIC_SRCS)
OBJS = $(addprefix $(BUILD_DIR)/,$(SRCS:.c=.o))
DEPS = $(OBJS:.o=.d)

# Sources named without a directory are looked for here, in this order.
vpath %.c $(PORT_DIR) $(HOST_DIR) $(SIM_VM_DIR) $(REPO_ROOT) \
          $(REPO_ROOT)/core/state $(REPO_ROOT)/shared/net $(REPO_ROOT)/runtime $(REPO_ROOT)/hal/generic \
          $(REPO_ROOT)/drivers/audio_mp3 $(REPO_ROOT)/drivers/spi_lcd $(REPO_ROOT)/drivers/display_merge \
          $(REPO_ROOT)/drivers/vga_pio $(REPO_ROOT)/drivers/gfx_3d $(REPO_ROOT)/drivers/upng_sprite \
          $(REPO_ROOT)/drivers/gui_touch $(REPO_ROOT)/drivers/gui_controls $(REPO_ROOT)/drivers/i2c_picocalc_kbd \
          $(REPO_ROOT)/drivers/heartbeat $(REPO_ROOT)/drivers/psram_heap $(REPO_ROOT)/drivers/editor_console \
          $(REPO_ROOT)/drivers/display_pixel_host $(REPO_ROOT)/drivers/calendar

TARGET = $(PORT_DIR)/mmbasic

all: $(TARGET)

# Linked unstripped into the build directory (for gdb and objdump), then
# stripped beside the Makefile.
$(BUILD_DIR)/mmbasic: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

$(TARGET): $(BUILD_DIR)/mmbasic
	$(STRIP) -o $@ $<

$(OBJS): $(VERSION_FILE)

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

clean:
	rm -rf $(BUILD_DIR) $(TARGET)

-include $(DEPS)

.PHONY: all clean
