# Knobby Screenshot Simulator
# Requires: gcc, LVGL installed via arduino-cli (see CONTRIBUTING.md)

# Include configuration for paths
-include ../config.mk

# Default values if not passed from config.sh
LLVM_BIN  ?= 
LVGL_PATH ?= $(HOME)/Arduino/libraries/lvgl
PYTHON    ?= python3

KNOBBY    := ../knobby
BUILD     := build
BIN       := knobby_sim

ifeq ($(OS),Windows_NT)
    SDL2_ROOT   := SDL2/x86_64-w64-mingw32
    BIN_GUI     := knobby_sim_gui.exe
    CC          ?= $(LLVM_BIN)/clang.exe
    SDL_CFLAGS  := -I$(SDL2_ROOT)/include
    SDL_LDFLAGS := -L$(SDL2_ROOT)/lib -lSDL2main -lSDL2
else
    BIN_GUI     := knobby_sim_gui
    CC          ?= gcc
    SDL_CFLAGS  := $(shell pkg-config --cflags sdl2 2>/dev/null)
    SDL_LDFLAGS := $(shell pkg-config --libs sdl2 2>/dev/null || echo "-lSDL2")
endif

CFLAGS    := -Wall -Wno-unused-function \
             -DLV_CONF_INCLUDE_SIMPLE -DSIMULATOR=1 \
             -I. -Iesp_stubs -I$(LVGL_PATH) -I$(LVGL_PATH)/src -I$(KNOBBY) -I$(KNOBBY)/src -I$(KNOBBY)/src/core -I$(KNOBBY)/src/mods/mtg \
             -O2 -g -MMD -MP

LDFLAGS   := -lm

# SDL2 flags are only used for the GUI build, not the headless screenshot simulator
GUI_CFLAGS  := $(CFLAGS) $(SDL_CFLAGS)
GUI_LDFLAGS := $(SDL_LDFLAGS) $(LDFLAGS)

# ---- Source files ----

# Recursive wildcard helper
rwildcard = $(wildcard $1$2) $(foreach d,$(wildcard $1*),$(call rwildcard,$d/,$2))

# Top-level knobby files
KNOBBY_TOP_SRCS := $(KNOBBY)/knob.c $(KNOBBY)/board_pins.c

# Auto-discovered core + isolated game mod sources under knobby/src/
CORE_SRCS := $(call rwildcard,$(KNOBBY)/src/core/,*.c)
MOD_SRCS  := $(call rwildcard,$(KNOBBY)/src/mods/,*.c)
KNOBBY_SRC_SRCS := $(CORE_SRCS) $(MOD_SRCS)

# Sim files
SIM_SRCS := sim_main.c sim_stubs.c

# LVGL sources (recursive wildcard)
LVGL_SRCS := $(call rwildcard,$(LVGL_PATH)/src/,*.c)

FONT_SRCS := $(wildcard $(KNOBBY)/src/fonts/*.c)

EMCC      ?= emcc
WEB_BUILD := build_web
ALL_SRCS_WEB := sim_web.c sim_stubs.c $(KNOBBY_TOP_SRCS) $(KNOBBY_SRC_SRCS) $(FONT_SRCS) $(LVGL_SRCS)
web_obj_name = $(WEB_BUILD)/$(subst :,_COL_,$(subst /,__,$(subst ..,UP,$(1:.c=.o))))
ALL_OBJS_WEB := $(foreach src,$(ALL_SRCS_WEB),$(call web_obj_name,$(src)))

WEB_CFLAGS := -Wall -Wno-unused-function \
              -DLV_CONF_INCLUDE_SIMPLE -DSIMULATOR=1 \
              -I. -Iesp_stubs -I$(LVGL_PATH) -I$(LVGL_PATH)/src -I$(KNOBBY) -I$(KNOBBY)/src -I$(KNOBBY)/src/core -I$(KNOBBY)/src/mods/mtg \
              -O2 -MMD -MP

ALL_SRCS := $(SIM_SRCS) $(KNOBBY_TOP_SRCS) $(KNOBBY_SRC_SRCS) $(FONT_SRCS) $(LVGL_SRCS)
ALL_SRCS_GUI := sim_sdl2.c sim_stubs.c $(KNOBBY_TOP_SRCS) $(KNOBBY_SRC_SRCS) $(FONT_SRCS) $(LVGL_SRCS)

# Object files — flatten into build/ using path-mangled names
obj_name = $(BUILD)/$(subst :,_COL_,$(subst /,__,$(subst ..,UP,$(1:.c=.o))))
ALL_OBJS := $(foreach src,$(ALL_SRCS),$(call obj_name,$(src)))
ALL_OBJS_GUI := $(foreach src,$(ALL_SRCS_GUI),$(call obj_name,$(src)))

# ---- Targets ----

.PHONY: screenshot generate-matrix clean gui web sim-gui embed

$(BIN): $(ALL_OBJS)
	$(CC) $(ALL_OBJS) -o $@ $(LDFLAGS)

sim-gui: $(BIN_GUI)
	./$(BIN_GUI)

gui: $(BIN_GUI)
	./$(BIN_GUI)

$(BIN_GUI): $(ALL_OBJS_GUI)
	$(CC) $(ALL_OBJS_GUI) -o $@ $(GUI_LDFLAGS)

web: knobby_web.js

embed: web
	$(PYTHON) pack_web_assets.py

knobby_web.js: $(ALL_OBJS_WEB)
	$(EMCC) $(ALL_OBJS_WEB) -o $@ \
		-O2 -s WASM=1 \
		-s INITIAL_MEMORY=33554432 -s ALLOW_MEMORY_GROWTH=1 \
		-s NO_EXIT_RUNTIME=1 \
		-s EXPORTED_RUNTIME_METHODS='["ccall","cwrap","UTF8ToString","HEAPU8"]'

screenshot: $(BIN)
	@mkdir -p screenshots
	./$(BIN) $(ARGS)

generate-matrix: $(BIN)
	./generate_matrix.sh

clean:
	rm -rf $(BUILD) $(WEB_BUILD) $(BIN) $(BIN_GUI) knobby_web.wasm

# ---- Build rules ----

$(BUILD):
	@mkdir -p $(BUILD)

$(WEB_BUILD):
	@mkdir -p $(WEB_BUILD)

define compile_rule
$(call obj_name,$(1)): $(1) | $(BUILD)
	$(CC) $(CFLAGS) -c $$< -o $$@
endef

# GUI-only sources (sim_sdl2.c) need SDL2 include paths
define gui_compile_rule
$(call obj_name,$(1)): $(1) | $(BUILD)
	$(CC) $(GUI_CFLAGS) -c $$< -o $$@
endef

define web_compile_rule
$(call web_obj_name,$(1)): $(1) | $(WEB_BUILD)
	$(EMCC) $(WEB_CFLAGS) -c $$< -o $$@
endef

GUI_ONLY_SRCS := $(filter-out $(ALL_SRCS),$(ALL_SRCS_GUI))

$(foreach src,$(ALL_SRCS),$(eval $(call compile_rule,$(src))))
$(foreach src,$(GUI_ONLY_SRCS),$(eval $(call gui_compile_rule,$(src))))
$(foreach src,$(ALL_SRCS_WEB),$(eval $(call web_compile_rule,$(src))))

# Auto-generated header dependencies (-MMD)
-include $(wildcard $(BUILD)/*.d) $(wildcard $(WEB_BUILD)/*.d)
