#---------------------------------------------------------------------------------
# REAL DRIFT -- Nintendo Switch homebrew loader (wrapper port), realdrift_nx.
# Unity 2018.4.14f1 / IL2CPP / arm64-v8a. Forked from badpiggies_nx (ChanseyIsTheBest,
# MIT), itself from the colorsheep_nx / laytonbmr_nx / vln_nx so-loader lineage.
# Ships NO game code or assets: you supply the APK + OBB from your own copy of Real Drift.
#
# Switch build (repo root, needs devkitPro):
#   docker run --rm -v ./:/project -w /project devkitpro/devkita64:latest make
# Host targets (system C compiler + uv; no devkitPro):
#   make test             all unit tests (Python + host C, tests/)
#   make tools            build-host/find_patch_sites
#   make config-example   regenerate config.example.txt from the loader's settings table
#   make lint             ruff check + ruff format --check + mypy (docs/PYTHON_STYLE.md)
#   make coverage         tests with line coverage: C (gcovr) and tools/ (pytest-cov), HTML in
#                         build-host/coverage/; fails below COV_MIN_C / COV_MIN_PY
#
# MIT (see LICENSE).
#---------------------------------------------------------------------------------
.SUFFIXES:
HOST_GOALS := test tools config-example lint coverage
ifneq ($(filter $(HOST_GOALS),$(MAKECMDGOALS)),)
HOST_BUILD := build-host
.PHONY: $(HOST_GOALS)
test:
	uv run pytest -q
tools:
	uv run python -m tools.hostc tools/find_patch_sites.c $(HOST_BUILD)/find_patch_sites
config-example:
	uv run python -m tools.hostc tests/c/gen_config_example.c $(HOST_BUILD)/gen_config_example
	$(HOST_BUILD)/gen_config_example config.example.txt
lint:
	uv run ruff check
	uv run ruff format --check
	uv run mypy
# Line-coverage floors, a few points under the CI baseline (C 95 %, Python 90 % without the
# game binaries in analysis/). Raise them when coverage grows; never lower them to pass.
COV_MIN_C  := 93
COV_MIN_PY := 88
coverage:
	rm -rf $(HOST_BUILD)/cov $(HOST_BUILD)/coverage
	mkdir -p $(HOST_BUILD)/coverage/c
	RD_COVERAGE=1 uv run pytest -q --cov=tools --cov-report=term \
	    --cov-report=html:$(HOST_BUILD)/coverage/python --cov-fail-under=$(COV_MIN_PY)
	uv run gcovr --root . --object-directory $(HOST_BUILD)/cov --filter source/ \
	    --exclude source/android/third_party/ --print-summary \
	    --html-details $(HOST_BUILD)/coverage/c/index.html --fail-under-line $(COV_MIN_C)
else
ifeq ($(strip $(DEVKITPRO)),)
$(error "Set DEVKITPRO in your environment. (export DEVKITPRO=/opt/devkitpro)")
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

TARGET      := nier_nx
APP_TITLE   := NieR Reincarnation (spike)
APP_AUTHOR  := ndrift (fork of badpiggies_nx by ChanseyIsTheBest)
APP_VERSION := 0.1.0
APP_ICON    := $(TOPDIR)/icon.jpg
export APP_TITLE APP_AUTHOR APP_VERSION APP_ICON
BUILD    := build
# Layers (docs/ARCHITECTURE.md); headers are included by file name from any of them.
LAYERS   := loader bionic android engine platform game
# Optional standalone player. Build the Go image with tools/build_bunker_server.py.
REGION ?= global
ifeq ($(REGION),jp)
REGION_DEFINE := -DNIER_JP -DREINCOMP_JP
BUILD := build-BunkerJP-hosted
TARGET := nier_nx_jp
else ifneq ($(REGION),global)
$(error REGION must be global or jp)
endif
ifneq ($(BUNKER_SERVER),)
ifeq ($(BUNKER),)
$(error BUNKER_SERVER requires a BUNKER checkout)
endif
ifeq ($(PYTHON_PREFIX),)
$(error BUNKER_SERVER requires PYTHON_PREFIX from tools/build_switch_python.sh and tools/pods/pack.py)
endif
LAYERS += server
TARGET := Bunker$(if $(filter jp,$(REGION)),JP,Global)$(if $(EMU),-emu)
APP_TITLE := Bunker $(if $(filter jp,$(REGION)),JP,Global)
APP_AUTHOR := re[in]comp
APP_VERSION := $(strip $(file <$(PYTHON_PREFIX)/rom/player.txt))
ifeq ($(APP_VERSION),)
$(error Prepare the Switch web package with tools/pods/pack.py before building)
endif
BUILD := build-$(TARGET)
SERVER_OBJECT := nxgo_image.o nx_pods_module.o
PODS_LIBS := $(addprefix $(PYTHON_PREFIX)/lib/lib,python3.11.a podsnative.a ssl.a crypto.a) -lexpat -llzma -lbz2 -llz4
endif
SOURCES  := $(addprefix source/,$(LAYERS))
INCLUDES := $(SOURCES)

ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE

# Warnings are errors, as in the host tests (docs/CODING_STYLE.md).
WARNINGS := -Wall -Wextra -Wshadow -Wundef -Wstrict-prototypes -Wmissing-prototypes -Werror
CFLAGS  := -std=gnu11 -g $(WARNINGS) -O2 -ffunction-sections $(ARCH) $(DEFINES) \
           -DCRASH_LOG_PRINTF=debugPrintf \
           $(INCLUDE) -D__SWITCH__
# The reserved region where the game .so are loaded (keep in sync with so_util.c).
CFLAGS  += -DLOAD_ADDRESS=0xC0000000 $(if $(STAGE1),-DNIER_STAGE1) $(if $(EMU),-DNIER_EMU) \
           $(if $(UPDATES),-DNIER_UPDATES) \
           $(REGION_DEFINE) $(if $(BUNKER_SERVER),-DNIER_STANDALONE)
# C++ is the controller code shared with the other players (../player/native), which is
# not written to this folder's warning set.
CXXFLAGS := $(filter-out $(WARNINGS) -std=gnu11,$(CFLAGS)) -Wall -fno-rtti -fno-exceptions -std=gnu++17 \
            -I$(TOPDIR)/../player/native
# BUNKER=<the pinned Bunker checkout>: its controller core gives the controller the other players'
# direct buttons (nier_bunker_core.c). Without it the loader builds with focus, movement and the ring only.
ifneq ($(BUNKER),)
# Its native files side by side, as the rules below name them. The copy is made once, by the
# outer make; a file that did not change keeps its date.
BUNKER_CORE := $(TOPDIR)/$(BUILD)/bunker-native
ifneq ($(BUILD),$(notdir $(CURDIR)))
ifneq ($(shell python3 $(BUNKER)/scripts/flat_native.py $(BUNKER_CORE) || echo failed),)
$(error could not copy the native files of BUNKER=$(BUNKER))
endif
ifneq ($(shell python3 "$(TOPDIR)/../player/native/header_button.py" --stage-filters "$(BUNKER_CORE)" || echo failed),)
$(error could not stage the in-game filter controls)
endif
# A fresh checkout has not run Bunker's prepare.py yet. Keep generated files
# in this build tree so the Bunker source mount can remain read-only.
ifeq ($(wildcard $(BUNKER_CORE)/filter_catalog.h),)
ifneq ($(shell cd "$(BUNKER)" && python3 -B -c 'from pathlib import Path; from scripts.filter_catalog import generate; generate(Path("android/summon-search.json"), Path("$(BUNKER_CORE)/filter_catalog.h"))' || echo failed),)
$(error could not generate Bunker's summon filter catalogue)
endif
endif
endif
CFLAGS   += -DNIER_BUNKER_PAD -I$(BUNKER_CORE)
CXXFLAGS += -DNIER_BUNKER_PAD -I$(BUNKER_CORE)
# Bunker's sources are not written to this folder's warning set.
nier_bunker_core.o nier_bunker_rules.o: CFLAGS := $(filter-out $(WARNINGS),$(CFLAGS)) -w
# Bunker's game patches (its Android library's display_patch.c and what it starts): the same
# 3.7.1 game code runs here, so the patches apply as they are. Left out: the controller files
# (built above), the second-screen output (Android surfaces; nier_bunker_nx.c answers for it)
# and display_patch.c itself, built from a copy whose two in-place code writes go through the
# loader's patcher (game code is never writable in place on the Switch).
BUNKER_SKIP  := controller_actions.c controller_rules.c scene_output.c display_patch.c bunker_button.c notice_dots.c
BUNKER_CFILES := $(filter-out $(BUNKER_SKIP),$(notdir $(wildcard $(BUNKER_CORE)/*.c)))
BUNKER_OFILES := $(BUNKER_CFILES:.c=.o) bunker_display_patch.o bunker_nx_button.o bunker_nx_dots.o
BUNKER_CFLAGS := $(filter-out $(WARNINGS),$(CFLAGS)) -w -DNIER_BUNKER_PATCHES -include bunker_nx_compat.h
CFLAGS   += -DNIER_BUNKER_PATCHES
$(BUNKER_OFILES): CFLAGS := -I$(TOPDIR)/bunker_compat $(BUNKER_CFLAGS)
endif
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
# mesa's display/GPU waits, timed in source/platform/rd_gpuwait.c
LDFLAGS  += -Wl,--wrap=nwindowDequeueBuffer -Wl,--wrap=nvFenceWait -Wl,--wrap=nwindowSetSwapInterval
MESA_ROOT := $(or $(MESA_PREFIX),$(PORTLIBS))
ifneq ($(wildcard $(MESA_ROOT)/maxwell-cache-id),)
CFLAGS   += -DNIER_MAXWELL_ID=\"$(shell cat $(MESA_ROOT)/maxwell-cache-id)\"
endif
ifneq ($(EMU),)
# The compute descriptor layout is private to this switch-mesa release.
# Other versions and CPU_SKINNING=1 retain the ES 3.0 compatibility path.
ifeq ($(CPU_SKINNING),)
ifeq ($(shell grep -sxF 'Version: 20.1.0-rc3' $(MESA_ROOT)/lib/pkgconfig/egl.pc),Version: 20.1.0-rc3)
CFLAGS   += -DNIER_MESA_SKINNING
LDFLAGS  += -Wl,--wrap=nv50_ir_generate_code
LDFLAGS  += -Wl,--wrap=nve4_launch_grid -Wl,--wrap=nouveau_scratch_get -Wl,--wrap=nouveau_pushbuf_space
endif
endif
endif
# debug_mem: failures of the allocations under mesa (and nvmap memory alive), source/android/rd_memwatch.c
LDFLAGS  += -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free
LDFLAGS  += -Wl,--wrap=posix_memalign -Wl,--wrap=aligned_alloc
LDFLAGS  += -Wl,--wrap=memalign -Wl,--wrap=nvMapCreate -Wl,--wrap=nvAddressSpaceMap -Wl,--wrap=nvMapClose
# debug_load: what reaches the SD card, counted in source/platform/rd_sdstat.c
LDFLAGS  += -Wl,--wrap=fsFsOpenFile -Wl,--wrap=fsFileRead -Wl,--wrap=timeToPosixTimeWithMyRule
# what changes the SD card, for the download cache's remembered stat() answers (source/platform/rd_statcache.c)
LDFLAGS  += -Wl,--wrap=fsFileClose -Wl,--wrap=fsFsCreateFile -Wl,--wrap=fsFsDeleteFile -Wl,--wrap=fsFsRenameFile
LDFLAGS  += -Wl,--wrap=fsFsDeleteDirectory -Wl,--wrap=fsFsDeleteDirectoryRecursively
LDFLAGS  += -Wl,--wrap=fsFsCleanDirectoryRecursively -Wl,--wrap=fsFsRenameDirectory
# the calls that end the process without an error screen, logged in source/loader/rd_exitlog.c
LDFLAGS  += -Wl,--wrap=abort -Wl,--wrap=exit -Wl,--wrap=_exit -Wl,--wrap=raise

# mesa GLES3 + EGL + nouveau (force the GLES path); libnx for window/HID/audio; zlib.
ifneq ($(FFMPEG_PREFIX),)
# The offline H.264/AAC build in tools/build_switch_ffmpeg.sh needs
# neither libdav1d nor BZip2. Link exactly the requested FFmpeg archives.
FFMPEG := $(addprefix $(FFMPEG_PREFIX)/lib/lib,avformat.a avcodec.a swscale.a swresample.a avutil.a)
else
FFMPEG := -lavformat -lavcodec -lswscale -lswresample -lavutil -ldav1d -lbz2
endif
# Optional switch-mesa build with GL program binaries. Unity owns the
# application cache and recompiles from source on a miss.
ifneq ($(MESA_PREFIX),)
MESA := $(addprefix $(MESA_PREFIX)/lib/lib,GLESv2.a EGL.a glapi.a)
else
MESA := -lGLESv2 -lEGL -lglapi
endif
LIBS := $(FFMPEG) $(MESA) $(PODS_LIBS) -ldrm_nouveau -lpng -lz $(if $(BUNKER),-lturbojpeg) -lnx -lm

LIBDIRS := $(FFMPEG_PREFIX) $(MESA_PREFIX) $(PORTLIBS) $(LIBNX)

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT  := $(CURDIR)/$(TARGET)
export TOPDIR  := $(CURDIR)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

ifneq ($(BUNKER),)
export VPATH   += $(BUNKER_CORE)
endif
export LD := $(CXX)
export OFILES  := $(SFILES:.s=.o) $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(BUNKER_OFILES) $(SERVER_OBJECT)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-isystem $(dir)/include) \
                  -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

.PHONY: all clean
all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
$(BUILD):
	@mkdir -p $@
clean:
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf
else
DEPENDS := $(OFILES:.o=.d)
NROFLAGS := --icon=$(APP_ICON) --nacp=$(OUTPUT).nacp
all : $(OUTPUT).nro
$(OUTPUT).nro : $(OUTPUT).elf $(OUTPUT).nacp
ifneq ($(FFMPEG_PREFIX),)
$(OUTPUT).elf: $(FFMPEG)
endif
ifneq ($(MESA_PREFIX),)
$(OUTPUT).elf: $(MESA)
nx_shader_cache.o nx_programs.o: $(wildcard $(MESA_PREFIX)/maxwell-cache-id)
endif
$(OUTPUT).elf : $(OFILES)
# main.c logs __DATE__/__TIME__ as the build stamp -- rebuild it whenever
# any other object changes, so debug.log always identifies the exact build.
main.o : $(filter-out main.o,$(OFILES))
ifneq ($(BUNKER_SERVER),)
# Isolate CPython's Unix headers and compatibility definitions from the
# Android loader and from Mesa. Keep only compiled code in the NRO.
nx_pods_python.o nx_pods_module.o: CFLAGS += -isystem $(PYTHON_PREFIX)/include -Wno-unused-parameter -Wno-missing-prototypes -Wno-missing-field-initializers
nx_pods_module.o: $(TOPDIR)/tools/pods/module.c
	$(CC) -MMD -MP -MF $(@:.o=.d) $(CFLAGS) -c $< -o $@
$(OUTPUT).elf: $(filter %.a,$(PODS_LIBS))
NROFLAGS += --romfsdir=$(PYTHON_PREFIX)/rom
$(OUTPUT).nacp: $(PYTHON_PREFIX)/rom/player.txt
$(OUTPUT).nro: $(PYTHON_PREFIX)/rom/packages.bin $(PYTHON_PREFIX)/rom/stdlib.zip \
               $(PYTHON_PREFIX)/rom/$(REGION).gles $(PYTHON_PREFIX)/rom/web.zip \
               $(PYTHON_PREFIX)/rom/bunker.txt $(PYTHON_PREFIX)/rom/player.txt \
               $(PYTHON_PREFIX)/rom/cacert.pem
nxgo_image.o: $(BUNKER_SERVER) $(TOPDIR)/source/server/nxgo_image.S
	$(CC) $(ASFLAGS) -x assembler-with-cpp -DNXGO_SERVER='"$<"' -c $(TOPDIR)/source/server/nxgo_image.S -o $@
endif
-include $(DEPENDS)
ifneq ($(BUNKER),)
# rebuilt when the stand-in header or the flags change
$(BUNKER_OFILES): $(TOPDIR)/bunker_compat/bunker_nx_compat.h $(TOPDIR)/Makefile

# Keep the page helpers running, including while the controller is idle.
# Only their global searches change. See nier_bunker_nx.c for the scopes.
bunker_nx_button.c: $(BUNKER_CORE)/bunker_button.c bunker_nx_filter.h $(TOPDIR)/Makefile
	@grep -Fxc '#include "in_game_filter.h"' $< | grep -qx 1 || { echo "bunker_button.c: include changed"; exit 1; }
	@sed 's/"in_game_filter.h"/"bunker_nx_filter.h"/' $< > $@

bunker_nx_filter.h: $(BUNKER_CORE)/in_game_filter.h $(TOPDIR)/Makefile
	@grep -Fc 'void *result = filter_invoke(search_ui.find,' $< | grep -qx 1 || { echo "in_game_filter.h: lookup changed"; exit 1; }
	@sed 's/void \*result = filter_invoke(search_ui.find,/void *result; if (!bunker_nx_page(klass, search_ui.summons, search_ui.quests, \&result)) result = filter_invoke(search_ui.find,/' $< > $@

bunker_nx_dots.c: $(BUNKER_CORE)/notice_dots.c $(TOPDIR)/Makefile
	@grep -Fc 'void *found = call(m_find,' $< | grep -qx 1 || { echo "notice_dots.c: lookup changed"; exit 1; }
	@sed 's/void \*found = call(m_find,/void *found; if (!bunker_nx_indicators(type, \&found)) found = call(m_find,/' $< > $@

nier_bunker_core.o: bunker_nx_controller.h
bunker_nx_controller.h: $(BUNKER_CORE)/controller_actions.c $(TOPDIR)/Makefile
	@grep -Fc 'if (type) invoke(klass("UnityEngine","Object"), NULL, "FindObjectsOfType"' $< | grep -qx 1 || { echo "controller_actions.c: lookup changed"; exit 1; }
	@sed 's/if (type) invoke(klass("UnityEngine","Object"), NULL, "FindObjectsOfType"/if (type \&\& !(looking \&\& bunker_nx_controls(name, type, \&result))) invoke(klass("UnityEngine","Object"), NULL, "FindObjectsOfType"/' $< > $@

bunker_display_patch.c: $(BUNKER_CORE)/display_patch.c $(TOPDIR)/source/game/nier_bunker_tail.inc $(TOPDIR)/Makefile
	@grep -c 'volatile uint32_t \*)address = value;' $< | grep -qx 1 || { echo "display_patch.c: write_word changed"; exit 1; }
	@grep -c 'at\[0\] = 0x58000050u;' $< | grep -qx 1 || { echo "display_patch.c: hook changed"; exit 1; }
	@grep -c 'if (!java || !game_process) return;' $< | grep -qx 1 || { echo "display_patch.c: open_bunker changed"; exit 1; }
	@sed -e 's|\*(volatile uint32_t \*)address = value;|if (bunker_nx_poke(address, \&value, 4)) return -1;|' \
	     -e 's|at\[0\] = 0x58000050u;.*|{ uint32_t w[4] = {0x58000050u, 0xd61f0200u, (uint32_t)(uintptr_t)target, (uint32_t)((uint64_t)(uintptr_t)target >> 32)}; if (bunker_nx_poke(at, w, 16)) return -1; }|' \
	     -e 's|if (!java \|\| !game_process) return;|{ extern void nier_bunker_open(void); nier_bunker_open(); return; }|' \
	     -e '/at\[1\] = 0xd61f0200u;/d' -e '/volatile uint64_t \*)&at\[2\]/d' $< > $@
	@cat $(TOPDIR)/source/game/nier_bunker_tail.inc >> $@
endif
endif
endif
